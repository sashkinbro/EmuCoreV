// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include <atomic>

#include <gxm/types.h>
#include <renderer/commands.h>
#include <renderer/driver_functions.h>
#include <renderer/state.h>
#include <renderer/types.h>

#include <renderer/gl/functions.h>
#include <renderer/gl/state.h>
#include <renderer/vulkan/functions.h>
#include <renderer/vulkan/state.h>

#include <gxm/functions.h>
#include <kernel/state.h>
#include <renderer/functions.h>
#include <util/align.h>

#include <chrono>
#include <exception>
#include <util/log.h>
#include <util/tracy.h>

#if ECV_ORACLE
#include <ecv_frame_capture.h> // oracle: GXM frame capture (debug builds only)
#endif

namespace renderer {

static void layout_ssbo_offset_from_uniform_buffer_sizes(UniformBufferSizes &sizes, UniformBufferSizes &offsets, std::size_t &total_hold) {
    std::uint32_t last_offset = 0;

    for (std::size_t i = 0; i < sizes.size(); i++) {
        if (sizes[i] != 0) {
            // Round to vec4 unit
            offsets[i] = last_offset;
            last_offset += align(sizes[i], 4);
        } else {
            offsets[i] = static_cast<std::uint32_t>(-1);
        }
    }

    total_hold = static_cast<std::size_t>(last_offset);
}

COMMAND(handle_create_context) {
    TRACY_FUNC_COMMANDS(handle_create_context);
    std::unique_ptr<Context> *ctx = helper.pop<std::unique_ptr<Context> *>();
    bool result = false;

    switch (renderer.current_backend) {
    case Backend::OpenGL: {
        result = gl::create(*ctx);
        break;
    }

    case Backend::Vulkan: {
        result = vulkan::create(dynamic_cast<vulkan::VKState &>(renderer), *ctx, mem);
        break;
    }

    default: {
        REPORT_MISSING(renderer.current_backend);
        break;
    }
    }

    renderer.context = ctx->get();

    // fill with default values
    renderer.context->shader_hints = {
        .attributes = nullptr,
        .color_format = SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR
    };
    std::fill_n(renderer.context->shader_hints.vertex_textures, SCE_GXM_MAX_TEXTURE_UNITS, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
    std::fill_n(renderer.context->shader_hints.fragment_textures, SCE_GXM_MAX_TEXTURE_UNITS, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);

    complete_command(renderer, helper, result);
}

COMMAND(handle_destroy_context) {
    TRACY_FUNC_COMMANDS(handle_destroy_context);
    std::unique_ptr<Context> *ctx = helper.pop<std::unique_ptr<Context> *>();

    if (renderer.context == ctx->get())
        renderer.context = nullptr;
    ctx->reset();

    complete_command(renderer, helper, 0);
}

COMMAND(handle_create_render_target) {
    TRACY_FUNC_COMMANDS(handle_create_render_target);
    std::unique_ptr<RenderTarget> *render_target = helper.pop<std::unique_ptr<RenderTarget> *>();
    SceGxmRenderTargetParams *params = helper.pop<SceGxmRenderTargetParams *>();

    bool result = false;

    switch (renderer.current_backend) {
    case Backend::OpenGL:
        result = gl::create(dynamic_cast<gl::GLState &>(renderer), *render_target, *params, features);
        break;

    case Backend::Vulkan:
        result = vulkan::create(dynamic_cast<vulkan::VKState &>(renderer), *render_target, *params, features);
        break;

    default:
        REPORT_MISSING(renderer.current_backend);
        break;
    }
    (*render_target)->multisample_mode = params->multisampleMode;
    (*render_target)->has_macroblock_sync = (params->flags & SCE_GXM_RENDER_TARGET_MACROTILE_SYNC);
    if ((*render_target)->has_macroblock_sync) {
        // there are between 1 and 4 macroblocks in the x and y direction
        uint16_t nb_macroblocks_x = (params->flags >> 8) & 0b111;
        uint16_t nb_macroblocks_y = (params->flags >> 12) & 0b111;

        // the width and height should be multiple of 128
        (*render_target)->macroblock_width = static_cast<uint16_t>((params->width / nb_macroblocks_x) * renderer.res_multiplier);
        (*render_target)->macroblock_height = static_cast<uint16_t>((params->height / nb_macroblocks_y) * renderer.res_multiplier);
    }

    complete_command(renderer, helper, result);
}

COMMAND(handle_destroy_render_target) {
    TRACY_FUNC_COMMANDS(handle_destroy_render_target);
    std::unique_ptr<RenderTarget> *render_target = helper.pop<std::unique_ptr<RenderTarget> *>();

    switch (renderer.current_backend) {
    case Backend::OpenGL:
        break;

    case Backend::Vulkan:
        vulkan::destroy(dynamic_cast<vulkan::VKState &>(renderer), *render_target);
        break;

    default:
        REPORT_MISSING(renderer.current_backend);
        break;
    }

    render_target->reset();

    complete_command(renderer, helper, 0);
}

inline constexpr bool enable_world_stop_for_transitions = true;

struct WorldStopScope {
    KernelState *kernel = nullptr;
    WorldStopScope(renderer::State &renderer, MemState &mem, SceUID except_thread, Address addr, uint32_t size) {
        if (!enable_world_stop_for_transitions || !mem.use_page_table || !renderer.kernel)
            return;
        kernel = renderer.kernel;
        kernel->stop_world(except_thread, std::chrono::milliseconds(50));
    }
    ~WorldStopScope() {
        if (kernel) {
            kernel->resume_world();
        }
    }
};

inline constexpr bool DEFER_IDENTICAL_REMAP = true;
bool has_pending_deferred_unmap(const State &state) {
    return state.pending_deferred_unmap.load(std::memory_order_acquire);
}

static void note_memory_transition(renderer::State &renderer, const char *kind, Address addr, uint32_t size) {
    renderer.last_mem_transition_epoch_ms.store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(), std::memory_order_relaxed);
}

static void flush_deferred_unmap(renderer::State &renderer, MemState &mem, SceUID caller_thread) {
    if (!renderer.deferred_unmap_addr)
        return;
    const Address flush_addr = renderer.deferred_unmap_addr;
    renderer.deferred_unmap_addr = 0;
    renderer.pending_deferred_unmap.store(false, std::memory_order_release);
    const WorldStopScope world_stop(renderer, mem, caller_thread, flush_addr, 0);
    if (renderer.current_backend == Backend::Vulkan)
        dynamic_cast<vulkan::VKState &>(renderer).unmap_memory(mem, Ptr<void>(flush_addr));
}

COMMAND(handle_memory_map) {
    TRACY_FUNC_COMMANDS(handle_memory_map);
    const Ptr<void> addr = helper.pop<Ptr<void>>();
    const uint32_t size = helper.pop<uint32_t>();
    const SceUID caller_thread = static_cast<SceUID>(helper.pop<uint32_t>());

    note_memory_transition(renderer, "map", addr.address(), size);

    if (DEFER_IDENTICAL_REMAP && renderer.current_backend == Backend::Vulkan && renderer.deferred_unmap_addr) {
        auto &vk = dynamic_cast<vulkan::VKState &>(renderer);
        const auto ite = vk.mapped_memories.find(addr.address());
        if (renderer.deferred_unmap_addr == addr.address() && ite != vk.mapped_memories.end() && ite->second.size == size) {
            renderer.deferred_unmap_addr = 0;
            renderer.pending_deferred_unmap.store(false, std::memory_order_release);
            static uint64_t revived = 0;
            if (((++revived) % 1024) == 1)
                LOG_INFO("[NBCACHE] identical remap collapsed to a no-op ({} so far)", revived);
            complete_command(renderer, helper, 0);
            return;
        }
        flush_deferred_unmap(renderer, mem, caller_thread);
    }

    {
        const WorldStopScope world_stop(renderer, mem, caller_thread, addr.address(), size);

        if (renderer.current_backend == Backend::Vulkan) {
            dynamic_cast<vulkan::VKState &>(renderer).map_memory(mem, addr, size);
        }
    }

    complete_command(renderer, helper, 0);
}

COMMAND(handle_memory_unmap) {
    TRACY_FUNC_COMMANDS(handle_memory_unmap);

    const Ptr<void> addr = helper.pop<Ptr<void>>();
    const SceUID caller_thread = static_cast<SceUID>(helper.pop<uint32_t>());

    note_memory_transition(renderer, "unmap", addr.address(), 0);

    if (DEFER_IDENTICAL_REMAP && renderer.current_backend == Backend::Vulkan
        && dynamic_cast<vulkan::VKState &>(renderer).mapped_memories.contains(addr.address())) {
        flush_deferred_unmap(renderer, mem, caller_thread);
        renderer.deferred_unmap_addr = addr.address();
        renderer.pending_deferred_unmap.store(true, std::memory_order_release);
        complete_command(renderer, helper, 0);
        return;
    }

    {
        const WorldStopScope world_stop(renderer, mem, caller_thread, addr.address(), 0);

        if (renderer.current_backend == Backend::Vulkan) {
            dynamic_cast<vulkan::VKState &>(renderer).unmap_memory(mem, addr);
        }
    }

    complete_command(renderer, helper, 0);
}

COMMAND(handle_memory_unmap_flush) {
    TRACY_FUNC_COMMANDS(handle_memory_unmap_flush);
    const SceUID caller_thread = static_cast<SceUID>(helper.pop<uint32_t>());
    flush_deferred_unmap(renderer, mem, caller_thread);
    complete_command(renderer, helper, 0);
}

// Client
bool create(std::unique_ptr<FragmentProgram> &fp, State &state, const SceGxmProgram &program, const SceGxmBlendInfo *blend, GXPPtrMap &gxp_ptr_map) {
    switch (state.current_backend) {
    case Backend::OpenGL:
        gl::create(fp, dynamic_cast<gl::GLState &>(state), program, blend);
        break;

    case Backend::Vulkan:
        vulkan::create(fp, dynamic_cast<vulkan::VKState &>(state), program, blend);
        break;

    default:
        REPORT_MISSING(state.current_backend);
        return false;
    }

    // Try to hash this shader
    fp->hash = sha256(&program, program.size);
#if ECV_ORACLE
    ecv::oracle::fcap::note_fragment_program(fp.get(), blend);
#endif
    gxp_ptr_map.emplace(fp->hash, &program);

    fp->buffer_count = shader::usse::get_uniform_buffer_sizes(program, fp->uniform_buffer_sizes);
    layout_ssbo_offset_from_uniform_buffer_sizes(fp->uniform_buffer_sizes, fp->uniform_buffer_data_offsets, fp->max_total_uniform_buffer_storage);
    fp->dynamic_uniform_buffers = shader::usse::get_dynamic_uniform_buffers(program);
    fp->textures_used = gxp::get_textures_used(program);
    fp->texture_count = std::bit_width(fp->textures_used.to_ulong());

    return true;
}

template <typename Program>
static void prewarm_call(State &state, Program &program, bool created) {
    if (state.current_backend != Backend::Vulkan)
        return;
    auto &cache = dynamic_cast<vulkan::VKState &>(state).pipeline_cache;
    if (created)
        cache.prewarm_program_created(program);
    else
        cache.prewarm_program_released(program);
}

void prewarm_program_created(State &state, SceGxmVertexProgram &program) {
    prewarm_call(state, program, true);
}

void prewarm_program_created(State &state, SceGxmFragmentProgram &program) {
    prewarm_call(state, program, true);
}

void prewarm_program_released(State &state, SceGxmVertexProgram &program) {
    prewarm_call(state, program, false);
}

void prewarm_program_released(State &state, SceGxmFragmentProgram &program) {
    prewarm_call(state, program, false);
}

void prewarm_forget_programs(State &state) {
    if (state.current_backend == Backend::Vulkan)
        dynamic_cast<vulkan::VKState &>(state).pipeline_cache.prewarm_forget_programs();
}

bool create(std::unique_ptr<VertexProgram> &vp, State &state, const SceGxmProgram &program, GXPPtrMap &gxp_ptr_map, const std::vector<SceGxmVertexAttribute> &attributes) {
    switch (state.current_backend) {
    case Backend::OpenGL:
        gl::create(vp, dynamic_cast<gl::GLState &>(state), program);
        break;

    case Backend::Vulkan:
        vulkan::create(vp, dynamic_cast<vulkan::VKState &>(state), program);
        break;

    default:
        REPORT_MISSING(state.current_backend);
        return false;
    }

    // Hash this shader
    vp->hash = sha256(&program, program.size);
    gxp_ptr_map.emplace(vp->hash, &program);

    vp->buffer_count = shader::usse::get_uniform_buffer_sizes(program, vp->uniform_buffer_sizes);
    shader::usse::get_attribute_informations(program, vp->attribute_infos);
    layout_ssbo_offset_from_uniform_buffer_sizes(vp->uniform_buffer_sizes, vp->uniform_buffer_data_offsets, vp->max_total_uniform_buffer_storage);
    vp->dynamic_uniform_buffers = shader::usse::get_dynamic_uniform_buffers(program);
    vp->textures_used = gxp::get_textures_used(program);
    vp->texture_count = std::bit_width(vp->textures_used.to_ulong());

    if (vp->attribute_infos.empty()) {
        // Insert some symbols here
        if (program.primary_reg_count != 0) {
            for (size_t i = 0; i < attributes.size(); i++) {
                vp->attribute_infos.emplace(attributes[i].regIndex, shader::usse::AttributeInformation(static_cast<uint16_t>(i), SCE_GXM_PARAMETER_TYPE_F32, 1, false, false, false));
            }
        }
    }

    return true;
}

void create(SceGxmSyncObject *sync, State &state) {
    // Set as if the last display was already done
    sync->last_display = 0;
    sync->timestamp_current = 0;
    sync->timestamp_ahead = 0;
    sync->being_deleted = false;
}

void destroy(SceGxmSyncObject *sync, State &state, std::function<void()> dealloc) {
    if (dealloc && state.current_backend == Backend::Vulkan && state.features.enable_memory_mapping) {
        auto *vk_state = static_cast<vulkan::VKState *>(&state);
        vk_state->request_queue.push(vulkan::CallbackRequest{
            new vulkan::CallbackRequestFunction(std::move(dealloc)) });
    } else if (dealloc) {
        dealloc();
    }
}

bool init(FrameHost &frame, std::unique_ptr<State> &state, Backend backend, const Config &config, const Root &root_paths) {
    try {
        switch (backend) {
        case Backend::OpenGL:
            state = std::make_unique<gl::GLState>();
            state->frame = &frame;
            state->init_paths(root_paths);
            if (!gl::create(state, config))
                return false;
            break;

        case Backend::Vulkan:
            state = std::make_unique<vulkan::VKState>(config.current_config.gpu_idx);
            state->frame = &frame;
            state->set_vsync_state(config.current_config.v_sync); // picks the swapchain present mode
            state->init_paths(root_paths);
            if (!vulkan::create(state, config))
                return false;
            break;

        default:
            LOG_ERROR("Cannot create a renderer with unsupported backend {}.", static_cast<int>(backend));
            return false;
        }

        state->current_backend = backend;

        // Can change this
        state->command_buffer_queue.maxPendingCount_ = 30;

        return true;
    } catch (const std::exception &error) {
        // Keep the partially initialized state alive for the session controller's cleanup.
        LOG_ERROR("Renderer initialization failed: {}", error.what());
        return false;
    }
}
} // namespace renderer
