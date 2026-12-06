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

#include <renderer/program_source.h>
#include <array>
#include <chrono>
#include <cpu/functions.h>
#include <gxm/types.h>
#include <renderer/commands.h>
#include <renderer/driver_functions.h>
#include <renderer/state.h>
#include <renderer/types.h>



#include <renderer/vulkan/functions.h>
#include <renderer/vulkan/pipeline_fast_key.h>
#include <renderer/vulkan/state.h>
#include <renderer/vulkan/types.h>

#include <util/align.h>
#include <util/log.h>
#include <util/tracy.h>

#include <config/state.h>

namespace renderer {
COMMAND_SET_STATE(region_clip) {
    TRACY_FUNC_COMMANDS_SET_STATE(region_clip);
    render_context->record.region_clip_mode = helper.pop<SceGxmRegionClipMode>();

    // see COMMAND_SET_STATE(viewport) for an explanation
    uint32_t factor = 1;
    const bool has_msaa = (render_context->current_render_target && render_context->current_render_target->multisample_mode);
    const bool has_downscale = render_context->record.color_surface.downscale;
    if (has_msaa && !has_downscale)
        factor = 2;
    else if (!has_msaa && has_downscale)
        factor = 1;

    const uint32_t xMin = helper.pop<uint32_t>() * factor;
    const uint32_t xMax = helper.pop<uint32_t>() * factor;
    const uint32_t yMin = helper.pop<uint32_t>() * factor;
    const uint32_t yMax = helper.pop<uint32_t>() * factor;

    render_context->record.region_clip_min.x = static_cast<SceInt>(align_down(xMin, SCE_GXM_TILE_SIZEX));
    render_context->record.region_clip_min.y = static_cast<SceInt>(align_down(yMin, SCE_GXM_TILE_SIZEY));
    // borders are inclusive
    render_context->record.region_clip_max.x = static_cast<SceInt>(align(xMax, SCE_GXM_TILE_SIZEX)) - 1;
    render_context->record.region_clip_max.y = static_cast<SceInt>(align(yMax, SCE_GXM_TILE_SIZEY)) - 1;

    vulkan::sync_clipping(*static_cast<vulkan::VKContext *>(render_context));
}

// A guest program struct can go stale after a save-state load: the memory may
// have been freed and reused, leaving garbage in the struct. Validate the
// fields the renderer is about to dereference.
static bool is_sane_fragment_program(const MemState &mem, const SceGxmFragmentProgram *program) {
    if (!program || !program->renderer_data)
        return false;
    const uint32_t refs = program->reference_count.load();
    if (refs == 0)
        return false;
    const SceGxmProgram *gxp = renderer::get_program(*program, mem);
    return gxp && gxp->magic == 0x00505847; // "GXP\0"
}

static bool is_sane_vertex_program(const MemState &mem, const SceGxmVertexProgram *program) {
    if (!program || !program->renderer_data)
        return false;
    const uint32_t refs = program->reference_count.load();
    if (refs == 0)
        return false;
    const SceGxmProgram *gxp = renderer::get_program(*program, mem);
    return gxp && gxp->magic == 0x00505847 && gxp->is_vertex();
}

COMMAND_SET_STATE(program) {
    TRACY_FUNC_COMMANDS_SET_STATE(program);
    const Ptr<void> program = helper.pop<Ptr<void>>();
    const bool is_fragment = helper.pop<bool>();
    auto &vk_context = *reinterpret_cast<vulkan::VKContext *>(render_context);
    bool changed = false;

    if (is_fragment) {
        const Ptr<SceGxmFragmentProgram> next_program = program.cast<SceGxmFragmentProgram>();
        const SceGxmFragmentProgram *gxm_program = next_program.get(mem);
        if (!is_sane_fragment_program(mem, gxm_program)) {
            LOG_CRITICAL_ONCE("Rejected invalid fragment program {:#x}", program.address());
            return;
        }
        const Sha256Hash &next_hash = gxm_program->renderer_data->hash;
        const bool next_maskupdate = gxm_program->is_maskupdate;
        const uint64_t next_blending_hash = reinterpret_cast<const vulkan::VKFragmentProgram *>(gxm_program->renderer_data.get())->blending_hash;
        changed = (render_context->record.fragment_program != next_program)
            || (render_context->record.fragment_program_hash != next_hash)
            || (render_context->record.is_maskupdate != next_maskupdate)
            || (vk_context.last_fragment_blending_hash != next_blending_hash);
        render_context->record.fragment_program = next_program;
        render_context->record.fragment_program_hash = next_hash;
        render_context->record.is_maskupdate = next_maskupdate;
        vk_context.last_fragment_blending_hash = next_blending_hash;

    } else {
        const Ptr<SceGxmVertexProgram> next_program = program.cast<SceGxmVertexProgram>();
        const SceGxmVertexProgram *gxm_program = next_program.get(mem);
        if (!is_sane_vertex_program(mem, gxm_program)) {
            LOG_CRITICAL_ONCE("Rejected invalid vertex program {:#x}", program.address());
            return;
        }
        const Sha256Hash &next_hash = gxm_program->renderer_data->hash;
        changed = (render_context->record.vertex_program != next_program)
            || (render_context->record.vertex_program_hash != next_hash)
            || (vk_context.last_vertex_program_key_hash != gxm_program->key_hash);
        render_context->record.vertex_program = next_program;
        render_context->record.vertex_program_hash = next_hash;
        vk_context.last_vertex_program_key_hash = gxm_program->key_hash;
    }

    if (changed)
        vulkan::refresh_pipeline(vk_context);
}

COMMAND_SET_STATE(uniform_buffer) {
    TRACY_FUNC_COMMANDS_SET_STATE(uniform_buffer);
    const Ptr<uint8_t> data = helper.pop<const Ptr<uint8_t>>();
    const bool is_vertex = helper.pop<bool>();
    const int block_num = helper.pop<int>();
    const std::uint32_t size = helper.pop<std::uint32_t>();

    ShaderProgram *program = nullptr;
    if (is_vertex) {
        const SceGxmVertexProgram *gxm_program = render_context->record.vertex_program.get(mem);
        if (gxm_program)
            program = reinterpret_cast<ShaderProgram *>(gxm_program->renderer_data.get());
    } else {
        const SceGxmFragmentProgram *gxm_program = render_context->record.fragment_program.get(mem);
        if (gxm_program)
            program = reinterpret_cast<ShaderProgram *>(gxm_program->renderer_data.get());
    }
    if (!program || !data)
        return;

    vulkan::set_uniform_buffer(*reinterpret_cast<vulkan::VKContext *>(render_context), mem, program, is_vertex, block_num, size, data);

    const auto offset = program->uniform_buffer_data_offsets.at(block_num);
    if (offset != static_cast<uint32_t>(-1) && config.log_active_shaders && spdlog::should_log(spdlog::level::debug)) {
        const int base_binding_ubo_relative = is_vertex ? 0 : (SCE_GXM_REAL_MAX_UNIFORM_BUFFER + 1);

        std::vector<uint8_t> my_data(data.get(mem), data.get(mem) + size);
        render_context->ubo_data[base_binding_ubo_relative + block_num] = std::move(my_data);
    }
}

COMMAND_SET_STATE(viewport) {
    TRACY_FUNC_COMMANDS_SET_STATE(viewport);
    const bool flat = helper.pop<bool>();
    render_context->record.viewport_flat = flat;

    const float previous_flip_y = render_context->record.viewport_flip[1];
    if (!flat) {
        // if we use msaa without downscaling the texture or the opposite, the surface size will differ from the expected
        // one by a factor of 2, one way or an other
        float factor = 1.0f;
        const bool has_msaa = (render_context->current_render_target && render_context->current_render_target->multisample_mode);
        const bool has_downscale = render_context->record.color_surface.downscale;
        if (has_msaa && !has_downscale)
            factor = 2.0f;
        else if (!has_msaa && has_downscale)
            factor = 1.0f;

        const float xOffset = helper.pop<float>() * factor;
        const float yOffset = helper.pop<float>() * factor;
        const float zOffset = helper.pop<float>();
        const float xScale = helper.pop<float>() * factor;
        const float yScale = helper.pop<float>() * factor;
        const float zScale = helper.pop<float>();

        const float ymin = yOffset + yScale;
        const float ymax = yOffset - yScale - 1;

        render_context->record.viewport_flip[0] = 1.0f;
        render_context->record.viewport_flip[1] = (ymin < ymax) ? -1.0f : 1.0f;
        render_context->record.viewport_flip[2] = 1.0f;
        render_context->record.viewport_flip[3] = 1.0f;
        render_context->record.z_offset = zOffset;
        render_context->record.z_scale = zScale;

        vulkan::sync_viewport_real(*reinterpret_cast<vulkan::VKContext *>(render_context), xOffset, yOffset, zOffset, xScale, yScale, zScale);
    } else {
        render_context->record.viewport_flip[0] = 1.0f;
        render_context->record.viewport_flip[1] = -1.0f;
        render_context->record.viewport_flip[2] = 1.0f;
        render_context->record.viewport_flip[3] = 1.0f;
        render_context->record.z_offset = 0.0f;
        render_context->record.z_scale = 1.0f;

        vulkan::sync_viewport_flat(*reinterpret_cast<vulkan::VKContext *>(render_context));
    }

    if (previous_flip_y != render_context->record.viewport_flip[1]) {
        // We need to sync again state that uses the flip
        vulkan::sync_clipping(*reinterpret_cast<vulkan::VKContext *>(render_context));
    }
}

COMMAND_SET_STATE(depth_bias) {
    TRACY_FUNC_COMMANDS_SET_STATE(depth_bias);
    const bool is_front = helper.pop<bool>();
    const int factor = helper.pop<int>();
    const int unit = helper.pop<int>();

    // the record keeps the front values (they are part of a save state), the back values are kept by the Vulkan context:
    // a call for one face must never overwrite the other face
    if (is_front) {
        render_context->record.depth_bias_unit = unit;
        render_context->record.depth_bias_slope = factor;
    }

    vulkan::VKContext &vk_context = *reinterpret_cast<vulkan::VKContext *>(render_context);
    const bool bias_changed = vk_context.depth_bias.face(!is_front) != vulkan::dsmodel::DepthBias{ factor, unit };
    vk_context.depth_bias.set(is_front, factor, unit);
    // the bias of the face a draw uses is set at the draw (split draws change it per face)
    vulkan::sync_depth_bias(vk_context);
    // with two-sided on, differing face biases change how draws are split
    if (bias_changed && render_context->record.two_sided == SCE_GXM_TWO_SIDED_ENABLED)
        vulkan::refresh_pipeline(vk_context);
}

COMMAND_SET_STATE(depth_func) {
    TRACY_FUNC_COMMANDS_SET_STATE(depth_func);
    const bool is_front = helper.pop<bool>();
    const SceGxmDepthFunc depth_func = helper.pop<SceGxmDepthFunc>();

    if (vulkan::assign_changed(is_front ? render_context->record.front_depth_func : render_context->record.back_depth_func, depth_func)) {
        auto &vk_context = *reinterpret_cast<vulkan::VKContext *>(render_context);
        if (!vk_context.state.eds_has_depth() || render_context->record.two_sided == SCE_GXM_TWO_SIDED_ENABLED)
            vulkan::refresh_pipeline(vk_context);
    }
}

COMMAND_SET_STATE(depth_write_enable) {
    TRACY_FUNC_COMMANDS_SET_STATE(depth_write_enable);
    const bool is_front = helper.pop<bool>();
    const SceGxmDepthWriteMode mode = helper.pop<SceGxmDepthWriteMode>();

    if (vulkan::assign_changed(is_front ? render_context->record.front_depth_write_mode : render_context->record.back_depth_write_mode, mode)) {
        auto &vk_context = *reinterpret_cast<vulkan::VKContext *>(render_context);
        if (!vk_context.state.eds_has_depth() || render_context->record.two_sided == SCE_GXM_TWO_SIDED_ENABLED)
            vulkan::refresh_pipeline(vk_context);
    }
}

COMMAND_SET_STATE(polygon_mode) {
    TRACY_FUNC_COMMANDS_SET_STATE(polygon_mode);
    const bool is_front = helper.pop<bool>();
    const SceGxmPolygonMode mode = helper.pop<SceGxmPolygonMode>();
    if (vulkan::assign_changed(is_front ? render_context->record.front_polygon_mode : render_context->record.back_polygon_mode, mode))
        vulkan::refresh_pipeline(*reinterpret_cast<vulkan::VKContext *>(render_context));
}

COMMAND_SET_STATE(point_line_width) {
    TRACY_FUNC_COMMANDS_SET_STATE(point_line_width);
    const bool is_front = helper.pop<bool>();
    const std::uint32_t width = helper.pop<std::uint32_t>();
    if (is_front)
        render_context->record.line_width = width;

    vulkan::sync_point_line_width(*reinterpret_cast<vulkan::VKContext *>(render_context), is_front);
}

COMMAND_SET_STATE(stencil_func) {
    TRACY_FUNC_COMMANDS_SET_STATE(stencil_func);
    // Is this the pain that driver guys have to suffer?
    const bool is_front = helper.pop<bool>();
    GxmStencilStateOp &stencil_state_op = is_front ? render_context->record.front_stencil_state_op : render_context->record.back_stencil_state_op;
    GxmStencilStateValues &stencil_state_vals = is_front ? render_context->record.front_stencil_state_values : render_context->record.back_stencil_state_values;

    bool op_changed = vulkan::assign_changed(stencil_state_op.func, helper.pop<SceGxmStencilFunc>());
    op_changed |= vulkan::assign_changed(stencil_state_op.stencil_fail, helper.pop<SceGxmStencilOp>());
    op_changed |= vulkan::assign_changed(stencil_state_op.depth_fail, helper.pop<SceGxmStencilOp>());
    op_changed |= vulkan::assign_changed(stencil_state_op.depth_pass, helper.pop<SceGxmStencilOp>());
    stencil_state_vals.compare_mask = helper.pop<std::uint8_t>();
    stencil_state_vals.write_mask = helper.pop<std::uint8_t>();

    if (render_context->record.is_maskupdate) {
        if (stencil_state_op.func == SCE_GXM_STENCIL_FUNC_NEVER) {
            render_context->record.writing_mask = 0.0f;
        } else if (stencil_state_op.func == SCE_GXM_STENCIL_FUNC_ALWAYS) {
            render_context->record.writing_mask = 1.0f;
        } else {
            assert(false);
        }
        return;
    }

    auto &vk_context = dynamic_cast<vulkan::VKContext &>(*render_context);
    if (op_changed && !vk_context.state.eds_has_stencil())
        vulkan::refresh_pipeline(vk_context);
    vulkan::sync_stencil_func(vk_context, !is_front);
}

COMMAND_SET_STATE(stencil_ref) {
    TRACY_FUNC_COMMANDS_SET_STATE(stencil_ref);
    const bool is_front = helper.pop<bool>();
    const uint8_t sref = helper.pop<const unsigned char>();

    GxmStencilStateOp &stencil_state_op = is_front ? render_context->record.front_stencil_state_op : render_context->record.back_stencil_state_op;
    GxmStencilStateValues &stencil_state_vals = is_front ? render_context->record.front_stencil_state_values : render_context->record.back_stencil_state_values;

    stencil_state_vals.ref = sref;

    vulkan::sync_stencil_func(dynamic_cast<vulkan::VKContext &>(*render_context), !is_front);
}

COMMAND_SET_STATE(texture) {
    TRACY_FUNC_COMMANDS_SET_STATE(texture);
    const std::uint32_t texture_index = helper.pop<std::uint32_t>();
    SceGxmTexture texture = helper.pop<SceGxmTexture>();

    vulkan::sync_texture(*reinterpret_cast<vulkan::VKContext *>(render_context), mem, texture_index, texture,
        config);
}

COMMAND_SET_STATE(mte_control) {
    TRACY_FUNC_COMMANDS_SET_STATE(mte_control);
    const bool w_clamp = helper.pop<uint8_t>() != 0;
    render_context->record.w_buffer = helper.pop<uint8_t>() != 0;
    render_context->record.front_line_fill_last_pixel = helper.pop<uint8_t>() != 0;
    render_context->record.back_line_fill_last_pixel = helper.pop<uint8_t>() != 0;
    render_context->w_clamp_value = helper.pop<float>();
    // the W clamp is a clip plane of the vertex stage (a uniform of every draw), it does not change the pipeline
    render_context->record.w_clamp_off = !w_clamp;
}

COMMAND_SET_STATE(two_sided) {
    TRACY_FUNC_COMMANDS_SET_STATE(two_sided);
    const SceGxmTwoSidedMode two_sided = helper.pop<SceGxmTwoSidedMode>();
    if (vulkan::assign_changed(render_context->record.two_sided, two_sided))
        vulkan::refresh_pipeline(*reinterpret_cast<vulkan::VKContext *>(render_context));
    vulkan::sync_stencil_func(dynamic_cast<vulkan::VKContext &>(*render_context), false);
    // this second call is useless if two_sided is disabled
    vulkan::sync_stencil_func(dynamic_cast<vulkan::VKContext &>(*render_context), true);
}

COMMAND_SET_STATE(cull_mode) {
    TRACY_FUNC_COMMANDS_SET_STATE(cull_mode);
    if (vulkan::assign_changed(render_context->record.cull_mode, helper.pop<SceGxmCullMode>())) {
        auto &vk_context = *reinterpret_cast<vulkan::VKContext *>(render_context);
        if (!vk_context.state.use_extended_dynamic_state || render_context->record.two_sided == SCE_GXM_TWO_SIDED_ENABLED)
            vulkan::refresh_pipeline(vk_context);
    }
}

COMMAND_SET_STATE(vertex_stream) {
    TRACY_FUNC_COMMANDS_SET_STATE(vertex_stream);
    const Ptr<const uint8_t> stream_data = helper.pop<Ptr<const uint8_t>>();
    const std::size_t stream_index = helper.pop<std::size_t>();
    const std::size_t stream_data_length = helper.pop<std::size_t>();

    renderer::GXMStreamInfo &info = render_context->record.vertex_streams[stream_index];
    info.data = stream_data;
    info.size = stream_data_length;
}

COMMAND_SET_STATE(fragment_program_enable) {
    TRACY_FUNC_COMMANDS_SET_STATE(fragment_program_enable);
    const bool is_front = helper.pop<bool>();
    const SceGxmFragmentProgramMode mode = helper.pop<SceGxmFragmentProgramMode>();

    if (vulkan::assign_changed(is_front ? render_context->record.front_side_fragment_program_mode : render_context->record.back_side_fragment_program_mode, mode))
        vulkan::refresh_pipeline(*reinterpret_cast<vulkan::VKContext *>(render_context));
}

COMMAND_SET_STATE(visibility_buffer) {
    TRACY_FUNC_COMMANDS_SET_STATE(visibility_buffer);
    const Ptr<uint32_t> buffer = helper.pop<Ptr<uint32_t>>();
    const uint32_t stride = helper.pop<uint32_t>();

    vulkan::sync_visibility_buffer(*reinterpret_cast<vulkan::VKContext *>(render_context), buffer, stride);
}

COMMAND_SET_STATE(visibility_index) {
    TRACY_FUNC_COMMANDS_SET_STATE(visibility_index);
    const uint32_t index = helper.pop<uint32_t>();
    const bool enable = helper.pop<bool>();
    const bool is_increment = helper.pop<bool>();

    vulkan::sync_visibility_index(*reinterpret_cast<vulkan::VKContext *>(render_context), enable, index, is_increment);
}

COMMAND_SET_STATE(visibility_index_back) {
    TRACY_FUNC_COMMANDS_SET_STATE(visibility_index_back);
    const uint32_t index = helper.pop<uint32_t>();
    const bool enable = helper.pop<bool>();
    const bool is_increment = helper.pop<bool>();

    vulkan::sync_visibility_index_back(*reinterpret_cast<vulkan::VKContext *>(render_context), enable, index, is_increment);
}

COMMAND(handle_set_state) {
    // TRACY_FUNC_COMMANDS(handle_set_state); All set state commands have tracy so kinda redundant
    renderer::GXMState gxm_state_to_set = helper.pop<renderer::GXMState>();
    using StateChangeHandlerFunc = decltype(cmd_set_state_region_clip);

    static const std::map<renderer::GXMState, StateChangeHandlerFunc *> handlers = {
        { GXMState::RegionClip, cmd_set_state_region_clip },
        { GXMState::Program, cmd_set_state_program },
        { GXMState::Viewport, cmd_set_state_viewport },
        { GXMState::DepthBias, cmd_set_state_depth_bias },
        { GXMState::DepthFunc, cmd_set_state_depth_func },
        { GXMState::DepthWriteEnable, cmd_set_state_depth_write_enable },
        { GXMState::PolygonMode, cmd_set_state_polygon_mode },
        { GXMState::PointLineWidth, cmd_set_state_point_line_width },
        { GXMState::StencilFunc, cmd_set_state_stencil_func },
        { GXMState::Texture, cmd_set_state_texture },
        { GXMState::StencilRef, cmd_set_state_stencil_ref },
        { GXMState::TwoSided, cmd_set_state_two_sided },
        { GXMState::CullMode, cmd_set_state_cull_mode },
        { GXMState::VertexStream, cmd_set_state_vertex_stream },
        { GXMState::UniformBuffer, cmd_set_state_uniform_buffer },
        { GXMState::FragmentProgramEnable, cmd_set_state_fragment_program_enable },
        { GXMState::MteControl, cmd_set_state_mte_control },
        { GXMState::VisibilityBuffer, cmd_set_state_visibility_buffer },
        { GXMState::VisibilityIndex, cmd_set_state_visibility_index },
        { GXMState::VisibilityIndexBack, cmd_set_state_visibility_index_back }
    };

    static const std::array<StateChangeHandlerFunc *, static_cast<size_t>(GXMState::TotalState)> handler_table = [&]() {
        std::array<StateChangeHandlerFunc *, static_cast<size_t>(GXMState::TotalState)> table{};
        for (const auto &[state, fn] : handlers)
            table[static_cast<size_t>(state)] = fn;
        return table;
    }();

    const size_t state_index = static_cast<size_t>(gxm_state_to_set);
    StateChangeHandlerFunc *fn = state_index < handler_table.size() ? handler_table[state_index] : nullptr;

    if (fn) {
        fn(renderer, mem, config, helper, render_context);
    } else {
        LOG_ERROR("Unknown state set command {}", static_cast<uint16_t>(gxm_state_to_set));
    }
}
} // namespace renderer
