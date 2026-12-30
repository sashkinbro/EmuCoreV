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

#include <renderer/gpu_event.h>
#include <renderer/vulkan/types.h>

#include <renderer/vulkan/functions.h>
#include <renderer/vulkan/context_snapshot.h>
#include <renderer/vulkan/depth_clear.h>
#include <renderer/vulkan/gxm_to_vulkan.h>
#include <renderer/vulkan/render_pass_sync.h>
#include <renderer/vulkan/render_pass_policy.h>
#include <renderer/vulkan/state.h>
#include <renderer/vulkan/surface_sync.h>

#include <cpu/functions.h>
#include <gxm/functions.h>
#include <mem/functions.h>
#include <renderer/functions.h>

#include <util/log.h>
#include <util/overloaded.h>
#include <renderer/vulkan/gpu_resource_cleanup.h>

#if ECV_ORACLE
#include <ecv_frame_capture.h> // oracle: GXM frame capture (debug builds only)
#include <ecv_read_watch.h> // oracle: guest memory read/write watch (debug builds only)
#endif
#if ECV_LAB_PROF
#include <ecv_prof.h> // lab recorder (debug builds and the host replay only)
#endif

#ifdef __ANDROID__
#include <pthread.h>
#endif

#include <algorithm>
#include <limits>
#include <memory>
#include <shared_mutex>

#if ECV_ORACLE
#include <ecv_gpu_trace.h>
#include <thread>
#include <android/log.h>
#include <sys/system_properties.h>
#endif

namespace renderer::vulkan {

// The GPU has finished the scene: add the slot results up per entry and write the entries into the guest buffer.
// The same path with and without memory mapping (no copy into mapped memory is needed).
static void resolve_visibility(const MemState &mem, VisibilityResolve &resolve) {
    resolve.staging.invalidate();
    const auto values = visibility::resolve(resolve.activations, static_cast<const uint32_t *>(resolve.staging.mapped_data), resolve.assumed_visible);
    {
        const std::shared_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);
        renderer::vulkan::surface_sync_internal_write = true;
        for (const visibility::EntryValue &v : values) {
            const uint64_t address = static_cast<uint64_t>(resolve.address) + static_cast<uint64_t>(v.entry) * sizeof(uint32_t);
            if (address + sizeof(uint32_t) > std::numeric_limits<Address>::max() || !is_valid_addr_range(mem, static_cast<Address>(address), static_cast<Address>(address + sizeof(uint32_t))))
                continue;
            *Ptr<uint32_t>(static_cast<Address>(address)).get(mem) = v.value;
#if ECV_ORACLE
            ecv::oracle::rw::on_resolve(static_cast<uint32_t>(address), v.value, v.entry);
#endif
        }
        renderer::vulkan::surface_sync_internal_write = false;
    }
    resolve.staging.destroy();
}

void VKContext::wait_thread_function(const MemState &mem) {
    const ActiveGpuRequestReader active_reader(state.gpu_request_reader_count);
    brings_pictures = true;
#ifdef __ANDROID__
    pthread_setname_np(pthread_self(), "ecv-gpu-wait");
#endif
    // The game waits for what it tells, and copies out of the memory of the GPU are fifteen times slower on a small core of a T820
    keep_this_thread_on_fast_cores();
    try {
        wait_thread_body(mem);
    } catch (const vk::DeviceLostError &e) {
        // Nothing submitted can complete any more. Never signal syncs/notifications as done:
        // abort the queues so every waiter is released instead.
        state.signal_fatal_error(std::string("GPU wait thread: ") + e.what(), true);
        new_frame_condv.notify_all();
    } catch (const std::exception &e) {
        state.signal_fatal_error(std::string("GPU wait thread: ") + e.what());
        new_frame_condv.notify_all();
    } catch (...) {
        state.signal_fatal_error("GPU wait thread: unknown exception");
        new_frame_condv.notify_all();
    }
}

void VKContext::wait_thread_body(const MemState &mem) {
    // try to wait for multiple fences at the same time if possible
    std::vector<vk::Fence> fences;
    // timeline tracking: the highest value requested since the last wait (one semaphore wait replaces the whole fence list)
    uint64_t timeline_target = 0;
    bool timeline_mixed = false;
    int64_t first_submitted_ns = 0; // of the fences that are waited for
    std::optional<DisplayReleaseRequest> on_screen; // the picture the work to come may stand behind

    auto let_go_of_picture = [&]() {
        if (on_screen)
            on_screen->slots->let_go(on_screen->index);
        on_screen.reset();
    };
    // Work that stands behind a picture the display still shows is not at work yet: whichever comes first ends this wait. A fence that is
    // signalled already says nothing about when it was, the time is then counted as before. With a timeline the submits have fences too.
    auto wait_for_picture = [&]() {
        const std::array<vk::Fence, 2> either{ on_screen->fence, fences.front() };
        if (either[1] && state.device.getFenceStatus(on_screen->fence) == vk::Result::eNotReady) {
            vk::Result result;
            do {
                result = state.device.waitForFences(either, VK_FALSE, 100'000'000ULL);
            } while (result == vk::Result::eTimeout && !state.request_queue.is_aborted());
            if (result == vk::Result::eSuccess && state.device.getFenceStatus(fences.front()) == vk::Result::eNotReady)
                state.gpu_busy.DisplayReleased(adpf::MonotonicNs());
        }
        let_go_of_picture();
    };

    auto wait_for_fences = [&]() {
        if (on_screen && !fences.empty())
            wait_for_picture();
        while (!fences.empty()) {
            // timeout so we can check for shutdown
            vk::Result result;
#if ECV_LAB_PROF
            ecv::oracle::prof::st::ev(ecv::oracle::prof::st::WT_WAIT_BEGIN, timeline_target, fences.size());
#endif
            if (timeline_target != 0 && state.submit_timeline) {
                const vk::SemaphoreWaitInfo wait_info{ .semaphoreCount = 1, .pSemaphores = &state.submit_timeline, .pValues = &timeline_target };
                result = state.device.waitSemaphoresKHR(wait_info, 100'000'000ULL);
            } else {
                result = state.device.waitForFences(fences, VK_TRUE, 100'000'000ULL);
            }
            if (result == vk::Result::eSuccess) {
#if ECV_LAB_PROF
                ecv::oracle::prof::st::ev(ecv::oracle::prof::st::WT_FENCE_DONE, timeline_target, fences.size());
#endif
                state.gpu_busy.Done(first_submitted_ns, adpf::MonotonicNs());
                // don't reset them
                fences.clear();
                timeline_target = 0;
                timeline_mixed = false;
                break;
            }
            if (result == vk::Result::eTimeout) {
                if (state.request_queue.is_aborted()) {
                    fences.clear();
                    timeline_target = 0;
                    timeline_mixed = false;
                    break;
                }
                continue;
            }
            // Any other result means the GPU work is in an unknown state. Do not fall through and
            // let the caller signal syncs/notifications as completed: unwind to wait_thread_function.
            LOG_ERROR("Could not wait for fences: {}", vk::to_string(result));
            fences.clear();
            timeline_target = 0;
            timeline_mixed = false;
            throw vk::SystemError(vk::make_error_code(result), "waitForFences");
        }
    };

    while (true) {
        auto wait_request = state.request_queue.pop();

        if (!wait_request) {
            let_go_of_picture();
            break;
        }

        std::visit(overloaded{
                       [&](FenceWaitRequest &request) {
                           if (fences.empty())
                               first_submitted_ns = request.submitted_ns;
                           fences.push_back(request.fence);
                           // a request without a value (early submits) forces the fence wait for the whole list
                           if (request.timeline_value == 0)
                               timeline_target = 0, timeline_mixed = true;
                           else if (!timeline_mixed)
                               timeline_target = std::max(timeline_target, request.timeline_value);
                       },
                       [&](DisplayReleaseRequest &request) {
                           wait_for_fences(); // what was submitted before it did not stand behind it
                           let_go_of_picture();
                           on_screen = request;
                       },
                       [&](NotificationRequest &request) {
                           if (request.notifications[0].address || request.notifications[1].address) {
                               wait_for_fences();

                               const std::shared_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);
                               // same as in handle_sync_surface_data
                               std::unique_lock<std::mutex> lock(state.notification_mutex);

                               write_notification_value(mem, request.notifications[0]);
                               write_notification_value(mem, request.notifications[1]);

                               // unlocking before a notify should be faster
                               lock.unlock();
                               state.notification_written();
                           }
                       },
                       [&](FrameDoneRequest &request) {
                           wait_for_fences();

                           // don't reset them, the reset will be done in the new_frame function
                           // and these fences can still be waited for during texture uploading
                           std::unique_lock<std::mutex> lock(new_frame_mutex);
                           last_frame_waited = request.frame_timestamp;
                           lock.unlock();
                           new_frame_condv.notify_one();
                       },
                       [&](BufferSyncRequest &request) {
                           wait_for_fences();
                           const std::shared_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);
                           // a row request copies row_count rows of row_bytes; a plain one is a single row of `size` bytes
                           const bool rows = request.row_stride != 0;
                           const auto row_span = rows ? surface_sync_rows_span(request.row_stride, request.row_bytes, request.row_count)
                                                      : std::optional<size_t>{ request.size };
                           if (!row_span || *row_span != request.size) {
                               LOG_ERROR("Invalid row layout in Buffer Sync request at {}", log_hex(request.location));
                               return;
                           }
                           if (state.mapping_method != MappingMethod::DoubleBuffer) {
                               // zero copy: the GPU wrote guest RAM itself. What the double buffer's forward copy does to the write traps
                               // (texture cache, surface cache) happens here without the copy: they see an emulator write of the range
                               renderer::vulkan::surface_sync_internal_write = true;
#if ECV_ORACLE
                               ecv::oracle::fcap::note_memory_write(request.location, request.size, true);
#endif
                               notify_external_write(this->mem, request.location, request.size);
                               renderer::vulkan::surface_sync_internal_write = false;
                               return;
                           }
                           if (request.left_on_gpu) {
                               state.guest_forward.leave(request.location, request.location, request.size);
                               return;
                           }
                           // where the guest reads it: later, if at all
                           const uint8_t *const mirror = state.mirror_of(request.location, request.size);
                           const GuestForward::Rows drawn = rows ? GuestForward::Rows{ mirror, request.location, request.row_stride, request.row_bytes, request.row_count }
                                                                 : GuestForward::Rows{ mirror, request.location, request.size, request.size, 1 };
                           if (mirror && state.guest_forward.defer(drawn)) {
#if ECV_ORACLE
                               if (const GuestForward::Counters counters = state.guest_forward.counters(); counters.pictures % 1024 == 0)
                                   __android_log_print(ANDROID_LOG_INFO, "GUESTFWD", "pictures %llu, touched pieces %llu (last %08X), KB copied after a touch %llu, at once %llu; KB of new surfaces from the GPU %llu, the CPU %llu",
                                       static_cast<unsigned long long>(counters.pictures), static_cast<unsigned long long>(counters.touched), counters.last_touch,
                                       static_cast<unsigned long long>(counters.bytes_touched / 1024), static_cast<unsigned long long>(counters.bytes_at_once / 1024),
                                       static_cast<unsigned long long>(state.surface_cache.content_from_gpu / 1024), static_cast<unsigned long long>(state.surface_cache.content_from_cpu / 1024));
#endif
                               return;
                           }
                           renderer::vulkan::surface_sync_internal_write = true;
#if ECV_ORACLE
                           ecv::oracle::fcap::note_memory_write(request.location, request.size, true);
#endif
                           // each part from the mirror of the mapping that holds it (a surface can span adjacent mappings)
                           const uint64_t copied = rows
                               ? state.copy_mirrors_to_guest(mem, request.location, request.row_stride, request.row_bytes, request.row_count)
                               : state.copy_mirrors_to_guest(mem, request.location, request.size, request.size, 1);
#if ECV_ORACLE
                           if (!rows && copied == request.size && ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_UB_CHECK))
                               ecv::oracle::gpu::vis_synced(request.location, reinterpret_cast<const uint32_t *>(Ptr<void>(request.location).get(mem)), request.size / 4);
#endif
#if ECV_ORACLE
                           // again once the bytes are there: a capture that read the range while this copy ran saw half of it
                           ecv::oracle::fcap::note_memory_write(request.location, request.size, true);
#endif
                           renderer::vulkan::surface_sync_internal_write = false;
                           const uint64_t expected = rows ? static_cast<uint64_t>(request.row_bytes) * request.row_count : request.size;
                           if (copied != expected)
                               LOG_WARN_ONCE("Buffer Sync request at {}: {} of its {} bytes are not in mapped memory", log_hex(request.location),
                                   expected - copied, expected);
                       },
                       [&](VisibilityResolveRequest &request) {
                           wait_for_fences();
                           resolve_visibility(mem, *request.resolve);
                       },
                       [&](PostSurfaceSyncRequest &request) {
                           wait_for_fences();
                           const std::shared_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);
                           if (state.surface_cache.defer_post_surface_sync(request.job))
                               return;
                           renderer::vulkan::surface_sync_internal_write = true;
#if ECV_ORACLE
                           ecv::oracle::fcap::note_memory_write(request.job.address, request.job.total_bytes, true);
#endif
                           state.surface_cache.perform_post_surface_sync(mem, request.job);
                           renderer::vulkan::surface_sync_internal_write = false;
                       },
                       [&](SyncSignalRequest &request) {
                           wait_for_fences();

                           const std::shared_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);
                           renderer::subject_done(request.sync, request.timestamp);
#if ECV_LAB_PROF
                           ecv::oracle::prof::st::ev(ecv::oracle::prof::st::WT_SYNC_SIGNAL, reinterpret_cast<uint64_t>(request.sync), request.timestamp);
#endif
                       },
                       [&](CallbackRequest &request) {
                           if (request.wait_for_gpu)
                               wait_for_fences();
                           if (request.callback) {
                               (*request.callback)();
                               delete request.callback;
                           }
                       } },
            *wait_request);
    }
}

// GXM mask bit: the context's mask image covers the framebuffer of the scene (grown when a larger framebuffer is bound)
static void ensure_mask_image(VKContext &context) {
    if (!context.state.features.use_mask_bit)
        return;
    const uint32_t width = std::max<uint32_t>(context.current_fb_width, 1);
    const uint32_t height = std::max<uint32_t>(context.current_fb_height, 1);
    if (context.mask_image && context.mask_image->width >= width && context.mask_image->height >= height)
        return;
    uint32_t new_width = width, new_height = height;
    if (context.mask_image) {
        new_width = std::max(new_width, context.mask_image->width);
        new_height = std::max(new_height, context.mask_image->height);
        context.state.frame().destroy_queue.add_image(*context.mask_image);
        context.mask_image.reset();
    }
    auto image = std::make_unique<vkutil::Image>(new_width, new_height, vk::Format::eR8G8B8A8Unorm);
    image->init_image(vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferDst);
    // General for its whole life (storage image, cleared in place)
    image->transition_to(context.render_cmd, vkutil::ImageLayout::StorageImage);
    context.mask_image = std::move(image);
    // a new image holds no mask yet
    context.mask_initialised = false;
}

static void configure_context_scene(VKContext &context, MemState &mem, VKRenderTarget *rt,
    const FeatureState &features, const VKContextSnapshot *resume) {
    const bool restoring = resume != nullptr;
    context.scene_writes.begin_scene();
    // sceGxmBeginSceneEx (scene_depth_stencil_load): what this scene loads when that is another surface's content
    const Address ds_load_source = restoring ? 0 : context.pending_ds_load_source;
    const bool ds_load_none = !restoring && context.pending_ds_load_none;
    context.pending_ds_load_source = 0;
    context.pending_ds_load_none = false;
    if (!restoring) {
        context.state.surface_cache.resolve_ds_scene_end(context.scene_wrote_depth);
        context.scene_wrote_depth = false;
        context.scene_has_drawn = false;

        context.rendered_rect_x0 = INT32_MAX;
        context.rendered_rect_y0 = INT32_MAX;
        context.rendered_rect_x1 = 0;
        context.rendered_rect_y1 = 0;
        context.draw_rect_x0 = INT32_MAX;
        context.draw_rect_y0 = INT32_MAX;
        context.draw_rect_x1 = 0;
        context.draw_rect_y1 = 0;
    } else {
        context.scene_wrote_depth = resume->scene_wrote_depth;
        context.scene_has_drawn = resume->scene_has_drawn;
        context.is_first_scene_draw = resume->is_first_scene_draw;
        context.surface_downscale = resume->surface_downscale;
        context.viewport = vk::Viewport{
            .x = resume->viewport_x,
            .y = resume->viewport_y,
            .width = resume->viewport_width,
            .height = resume->viewport_height,
            .minDepth = resume->viewport_min_depth,
            .maxDepth = resume->viewport_max_depth,
        };
        context.scissor = vk::Rect2D{
            .offset = { resume->scissor_x, resume->scissor_y },
            .extent = { resume->scissor_width, resume->scissor_height },
        };
        context.last_macroblock_x = resume->last_macroblock_x;
        context.last_macroblock_y = resume->last_macroblock_y;
        context.ignore_macroblock = resume->ignore_macroblock;
        context.rendered_rect_x0 = resume->rendered_rect_x0;
        context.rendered_rect_y0 = resume->rendered_rect_y0;
        context.rendered_rect_x1 = resume->rendered_rect_x1;
        context.rendered_rect_y1 = resume->rendered_rect_y1;
        context.draw_rect_x0 = resume->draw_rect_x0;
        context.draw_rect_y0 = resume->draw_rect_y0;
        context.draw_rect_x1 = resume->draw_rect_x1;
        context.draw_rect_y1 = resume->draw_rect_y1;
    }

    context.render_target = rt;
    context.current_render_target = rt;
    if (!restoring)
        context.scene_timestamp++;
    context.state.texture_cache.current_scene_timestamp = context.scene_timestamp;
    context.state.buffer_trapping.copies.begin_scene();
#if ECV_ORACLE
    ecv::oracle::gpu::scene_begin(context.scene_timestamp);
#endif

    SceGxmColorSurface *color_surface_fin = &context.record.color_surface;
    // set these values for the pipeline cache
    context.record.color_base_format = gxm::get_base_format(color_surface_fin->colorFormat);
    // the gamma bit only means something on the formats colourmodel::gamma_applies names
    context.record.is_gamma_corrected = static_cast<bool>(color_surface_fin->gamma) && colourmodel::gamma_applies(context.record.color_base_format);
    const auto colour_entry = context.state.colour_entry(context.record.color_base_format);
    vk::Format vk_format = colour_entry ? colour_entry->format : color::translate_surface_format(context.record.color_base_format);

    if (context.record.is_gamma_corrected && vk_format == vk::Format::eR8G8B8A8Unorm) {
        vk_format = vk::Format::eR8G8B8A8Srgb;
    }

    if (color_surface_fin->data.address() == 0) {
        color_surface_fin = nullptr;

        // set back default values
        vk_format = vk::Format::eR8G8B8A8Unorm;
        context.record.color_surface.downscale = rt && static_cast<bool>(rt->multisample_mode);
        context.record.is_gamma_corrected = false;
        context.record.is_maskupdate = false;
        context.record.color_base_format = SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8;
    }
    context.current_color_format = vk_format;

    bool msaa_expanded = false;
    if (rt) {
        rt->width = rt->base_width;
        rt->height = rt->base_height;
        if (rt->multisample_mode && !context.record.color_surface.downscale) {
            // using MSAA without downscaling, emulate this as best as we can by multiplying the width and height of the render target by 2
            rt->width *= 2;
            rt->height *= 2;
            msaa_expanded = true;
        }
    }

    constexpr bool apply_color_surface_downscale = true;
    context.surface_downscale = 1.0f;
    if (apply_color_surface_downscale && color_surface_fin != nullptr
        && context.record.color_surface.downscale && !msaa_expanded
        && color_surface_fin->width > 0 && color_surface_fin->height > 0) {
        const float res_multiplier = context.state.res_multiplier;
        const uint32_t color_width_scaled = static_cast<uint32_t>(color_surface_fin->width * res_multiplier);
        const uint32_t color_height_scaled = static_cast<uint32_t>(color_surface_fin->height * res_multiplier);
        if (rt && color_width_scaled > 0 && color_height_scaled > 0
            && rt->base_width >= color_width_scaled * 2
            && rt->base_height >= color_height_scaled * 2) {
            context.surface_downscale = 0.5f;
            rt->width /= 2;
            rt->height /= 2;
            LOG_INFO_ONCE("Colour surface downscale: rendering a {}x{} target at the surface's {}x{} scale "
                          "(guest {}x{}, res_multiplier {})",
                rt->base_width, rt->base_height, color_width_scaled, color_height_scaled,
                color_surface_fin->width, color_surface_fin->height, res_multiplier);
        }
    }

    constexpr bool log_gxm_scene_state = false; // ~600 lines/sec - only for guest-state investigations
    context.gxmscene_viewport_logged = false;
    if constexpr (log_gxm_scene_state) {
        const SceGxmColorSurface &cs = context.record.color_surface;
        const SceGxmDepthStencilSurface &ds = context.record.depth_stencil_surface;
        LOG_INFO("[GXMSCENE] rt base={}x{} msaa={} -> extent={}x{} expanded={} | color addr=0x{:08X} "
                 "{}x{} stride={} downscale={} gamma={} disabled={} fmt=0x{:08X} type={} | "
                 "ds depth=0x{:08X} stencil=0x{:08X} force_load={} force_store={} | res_mult={}",
            rt->base_width, rt->base_height, static_cast<int>(rt->multisample_mode),
            rt->width, rt->height, msaa_expanded,
            cs.data.address(), cs.width, cs.height, cs.strideInPixels,
            static_cast<uint32_t>(cs.downscale), static_cast<uint32_t>(cs.gamma),
            static_cast<uint32_t>(cs.disabled), static_cast<uint32_t>(cs.colorFormat),
            static_cast<int>(cs.surfaceType),
            ds.depth_data.address(), ds.stencil_data.address(),
            ds.force_load, ds.force_store, context.state.res_multiplier);
    }

    SceGxmDepthStencilSurface *ds_surface_fin = &context.record.depth_stencil_surface;
    // if the depth-stencil buffer is not backed by memory, use the transient attachment instead.
    // Was the Android build that added the changes:
    // || (!ds_surface_fin->force_load && !ds_surface_fin->force_store)) {
    if (!ds_surface_fin->depth_data && !ds_surface_fin->stencil_data) {
        ds_surface_fin = nullptr;
    }

    // P5 depth/stencil model: host format and aspects of this scene's depth/stencil attachment (also read by the bias, which is
    // set when recording starts, so this must come before start_recording)
    {
        namespace dsm = dsmodel;
        const dsm::DsClass ds_cls = ds_surface_fin ? dsm::ds_class(ds_surface_fin->get_format()) : dsm::DsClass::S8D24;
        context.ds_host_format = ds_surface_fin ? context.state.ds_format_for(ds_cls) : context.state.deep_stencil_use;
        // the tile hardware always depth/stencil-tests on chip, the surface format only says what is stored: both tests stay on
        // whenever the host format has the aspect (only a device with no stencil format loses the stencil test)
        context.ds_depth_test = dsm::host_has_depth(context.ds_host_format);
        context.ds_stencil_test = dsm::host_has_stencil(context.ds_host_format);
        context.ds_bias_units_scale = dsm::depth_bias_units_scale(ds_cls, context.ds_host_format);
        context.face_plan = dsm::FacePlan::Front;
        context.split_pipeline = nullptr;
    }

    VKState &state = context.state;
    state.surface_cache.set_render_target(rt);

    // A transfer or a depth copy recorded since the last scene comes before everything of this one, also before the casts and
    // uploads that go into the prerender commands: those are submitted first within a segment, so this scene gets its own.
    if (context.is_recording && context.holds_between_scenes_work) {
        const SceGxmNotification nothing{};
        context.stop_recording(nothing, nothing, false);
    }
    context.between_scenes = false;
    if (!context.is_recording)
        context.start_recording(!restoring);

    bool force_load = context.record.depth_stencil_surface.force_load;
    bool force_store = context.record.depth_stencil_surface.force_store;
    if (ds_surface_fin == nullptr) {
        // no memory backing the depth stencil
        force_load = false;
        force_store = false;
    }
    if (ds_load_none)
        force_load = false;
    // GXM force_store controls write-back to the depth surface memory, not whether the buffer keeps its contents. The store is derived
    // (render_pass_policy.h): dropped only when the depth is provably dead. A scene may restart its pass and LOAD what the first instance
    // stored (mid-scene flush, casts, fbfetch restarts, depth transfers), and that is not known when the scene begins, so today the
    // answer is always "store" unless a producer of "this scene cannot restart" exists.
#if ECV_ORACLE
    bool oracle_depth_valid = true;
#endif
    bool depth_load = restoring ? true : force_load;
    bool stencil_load = restoring ? true : force_load;
    if (!restoring && ds_surface_fin != nullptr) {
        constexpr bool use_ds_depth_validity = true;
        const bool game_stores = context.record.depth_stencil_surface.force_store;
        const bool depth_content_valid = state.surface_cache.begin_ds_scene_depth_check(*ds_surface_fin, game_stores, context.record.color_surface.data.address());
#if ECV_ORACLE
        oracle_depth_valid = depth_content_valid;
#endif
        if (use_ds_depth_validity && game_stores && !depth_content_valid)
            depth_load = false;
    }
    const bool color_may_have_raw = context.record.color_base_format == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16 && color_surface_fin != nullptr
        && state.features.preserve_f16_nan_as_u16;
    const bool color_has_raw = color_may_have_raw
        && state.surface_cache.choose_raw_copy(*color_surface_fin, scene_blends_ahead(context, context.scene_ahead_first, context.scene_ahead_last, mem));
    context.scene_ahead_first = context.scene_ahead_last = nullptr;
    context.raw_dropped = color_may_have_raw && !color_has_raw;
    if (context.raw_dropped)
        LOG_INFO_ONCE("F16 surface {}x{}: drawn without its second copy as whole numbers (something is blended into it)", color_surface_fin->width, color_surface_fin->height);
    // what the pass instances of this scene begin with; the store and a content-based load are decided when an instance ends (emit_pass)
    context.dyn_pass.has_raw = color_has_raw && vk_format == vk::Format::eR16G16B16A16Sfloat;
    context.dyn_pass.depth_load = depth_load;
    context.dyn_pass.stencil_load = stencil_load;
    context.dyn_pass.guest_store = ds_surface_fin != nullptr && context.record.depth_stencil_surface.force_store;
    context.interlock_pass_active = false;
    // B140: decide whether the scene is rasterised with real multisampling before the framebuffer is built
    MsaaPlan msaa_plan;
    context.ms_scene = MsaaScene{};
    if (!restoring) {
        msaa_plan = msaa::plan(context, *rt, restoring, color_surface_fin != nullptr, vk_format, color_has_raw, msaa_expanded,
            ds_surface_fin, depth_load, context.record.depth_stencil_surface.force_load, context.record.depth_stencil_surface.force_store);
        // a multisampled scene never reads the sample rate copy of the depth/stencil surface
        state.surface_cache.msaa_skip_ds_resample = msaa_plan.use;
    }
    // the pass pipelines and secondary command buffers are created against (any compatible variant)
    context.current_render_pass = state.use_dynamic_rendering ? vk::RenderPass{}
        : context.state.pipeline_cache.retrieve_render_pass(vk_format, true, true, true, color_surface_fin == nullptr, false, color_has_raw, context.ds_host_format);
    context.scene_pass_starts = 0;
    context.scene_depth_unbacked = ds_surface_fin == nullptr;
    if (!restoring) {
        vkutil::sync::stats().scenes++;
        if (context.scene_depth_unbacked)
            vkutil::sync::stats().scenes_depth_unbacked++;
    }
#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::scene_cfg(restoring, context.record.depth_stencil_surface.force_load, context.record.depth_stencil_surface.force_store,
            oracle_depth_valid, depth_load, stencil_load, ds_surface_fin ? ds_surface_fin->depth_data.address() : 0,
            ds_surface_fin ? ds_surface_fin->stencil_data.address() : 0, reinterpret_cast<uint64_t>(static_cast<VkRenderPass>(context.current_render_pass)));
#endif
    if (context.state.features.support_shader_interlock && !state.use_dynamic_rendering)
        // also retrieve / create the shader interlock pass
        context.current_shader_interlock_pass = context.state.pipeline_cache.retrieve_render_pass(vk_format, true, true, true, color_surface_fin == nullptr, true, false, context.ds_host_format);

    Framebuffer &framebuffer = state.surface_cache.retrieve_framebuffer_handle(mem, color_surface_fin, ds_surface_fin, context.current_render_pass, context.current_shader_interlock_pass, context.current_color_view, context.current_ds_view);
    context.current_framebuffer = framebuffer.standard;
    context.current_shader_interlock_framebuffer = framebuffer.shader_interlock;
    context.current_color_base_image = framebuffer.base_image;
    context.current_ds_image = framebuffer.ds_image;
    context.current_color_loaded = color_surface_fin != nullptr;
    context.current_fb_width = framebuffer.width;
    context.current_fb_height = framebuffer.height;
    context.current_color_raw_view = framebuffer.raw_image ? framebuffer.raw_image->view : state.default_raw_image.view;
    context.current_color_raw_image = framebuffer.raw_image;
    context.shell_fetch_snapshot = framebuffer.shell_fetch_snapshot.get();
    state.surface_cache.msaa_skip_ds_resample = false;
    // GXM mask bit: every scene starts with the background mask of its depth/stencil surface (set when no surface is bound); the
    // mask is not stored, a continued scene (save state) starts from the background mask as well
    context.mask_background = ds_surface_fin == nullptr || ds_surface_fin->mask != 0;
    context.mask_active = !context.mask_background;
    context.mask_initialised = false;
    context.record.mask_test = false;
    ensure_mask_image(context);
    // sceGxmBeginSceneEx: the scene's surface did not exist before this scene, it is loaded from the load surface now
    if (ds_load_source != 0 && ds_surface_fin != nullptr && ds_surface_fin->depth_data
        && state.surface_cache.try_transfer_depth_gpu(ds_load_source, ds_surface_fin->depth_data.address(), 0xFFFF, 0xFFFF)) {
        context.dyn_pass.depth_load = true;
        context.dyn_pass.stencil_load = true;
    }
    if (msaa_plan.use)
        msaa::activate(context, msaa_plan, context.current_color_view, context.current_ds_view, framebuffer.width, framebuffer.height);
    else if (!restoring)
        msaa::note_single_sample_scene(context, ds_surface_fin);

    // make sure we are not keeping any texture from the previous pass
    // (textures can be still bound even though they are not used)
    context.last_vert_texture_count = ~0;
    context.last_frag_texture_count = ~0;
    for (int i = 0; i < 16; i++) {
        context.vertex_textures[i].sampler = nullptr;
        context.fragment_textures[i].sampler = nullptr;
    }

    if (!restoring) {
        context.is_first_scene_draw = true;
        context.last_macroblock_x = ~0;
        context.last_macroblock_y = ~0;
        context.ignore_macroblock = false;
    } else {
        // A new command buffer has no bound pipeline or framebuffer-fetch pass.
        context.last_draw_was_framebuffer_fetch = false;
        context.refresh_pipeline = true;
        context.current_pipeline = nullptr;
        context.split_pipeline = nullptr;
        context.curr_vert_ublock.changed = true;
        context.curr_frag_ublock.changed = true;

        if (resume->visibility_buffer_address)
            sync_visibility_buffer(context, Ptr<uint32_t>(resume->visibility_buffer_address), resume->visibility_stride);
        else
            sync_visibility_buffer(context, Ptr<uint32_t>(0), 0);
        sync_visibility_index(context, resume->visibility_query_index >= 0,
            resume->visibility_query_index >= 0 ? static_cast<uint32_t>(resume->visibility_query_index) : 0,
            resume->visibility_query_increment);
        sync_visibility_index_back(context, resume->visibility_back_query_index >= 0,
            resume->visibility_back_query_index >= 0 ? static_cast<uint32_t>(resume->visibility_back_query_index) : 0,
            resume->visibility_back_query_increment);
    }
}

void set_context(VKContext &context, MemState &mem, VKRenderTarget *rt, const FeatureState &features) {
    configure_context_scene(context, mem, rt, features, nullptr);
}

void scene_depth_stencil_load(VKContext &context, Address load_depth, Address store_depth) {
    // Runs before the SetContext of a sceGxmBeginSceneEx scene whose load and store surfaces differ. The hardware loads the
    // tiles from the load surface and stores them into the store surface: the scene is bound to the store surface, which first
    // receives the load surface's content. Depth surface content lives in the surface cache (a surface without an entry was
    // never written and holds its initial content).
    context.pending_ds_load_source = 0;
    context.pending_ds_load_none = false;
    VKSurfaceCache &cache = context.state.surface_cache;
    if (!load_depth || !cache.has_depth_surface(load_depth)) {
        context.pending_ds_load_none = true;
        return;
    }
    if (!store_depth) {
        // a stencil-only store surface: stencil content of the load surface is not copied
        context.pending_ds_load_none = true;
        return;
    }
    if (!cache.has_depth_surface(store_depth)) {
        // created by the scene's SetContext: copied there
        context.pending_ds_load_source = load_depth;
        return;
    }
    if (!cache.try_transfer_depth_gpu(load_depth, store_depth, 0xFFFF, 0xFFFF)) {
        LOG_WARN_ONCE("sceGxmBeginSceneEx: load surface 0x{:08X} cannot be copied into store surface 0x{:08X} (different host format)", load_depth, store_depth);
        context.pending_ds_load_none = true;
    }
}

bool restore_context_scene_checkpoint(VKContext &context, MemState &mem, VKRenderTarget *rt,
    const VKContextSnapshot &snapshot, const FeatureState &features, std::string &error) {
    if (!snapshot.recording_open || !rt || context.is_recording || context.in_renderpass
        || context.is_in_query || !context.cmdbuffers_to_submit.empty()) {
        error = "Vulkan context is not ready for an empty scene continuation";
        return false;
    }
    configure_context_scene(context, mem, rt, features, &snapshot);
    return context.is_recording && !context.in_renderpass;
}

void VKContext::begin_next_prerender() {
    FrameObject &frame = state.frame();
    if (frame.split_cursor == frame.split_cmds.size()) {
        vk::CommandBufferAllocateInfo info{ .commandPool = frame.prerender_pool, .commandBufferCount = 1 };
        frame.split_cmds.push_back(state.device.allocateCommandBuffers(info)[0]);
    }
    prerender_cmd = frame.split_cmds[frame.split_cursor++];
    prerender_cmd.begin(vk::CommandBufferBeginInfo{ .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit });
}

#if ECV_LAB_PROF
// lab (setprop debug.ecv.crumb 1): every command buffer goes to the GPU alone and is waited for, so that a lost device names the work that lost it
static bool crumbs_wanted() {
#ifdef __ANDROID__
    static const bool wanted = [] {
        char text[PROP_VALUE_MAX] = {};
        return __system_property_get("debug.ecv.crumb", text) > 0 && text[0] == '1';
    }();
    return wanted;
#else
    return false;
#endif
}

static void crumb_wait(VKState &state, const char *where, uint64_t scene, size_t part, size_t parts) {
    if (!crumbs_wanted())
        return;
    try {
        state.general_queue.waitIdle();
    } catch (const vk::DeviceLostError &) {
#if ECV_ORACLE
        ecv::oracle::gpu::flush_now();
#endif
        std::string ranges;
        for (const auto &[start, mapping] : state.mapped_memories)
            ranges += fmt::format(" 0x{:X}..0x{:X}", start, start + mapping.size);
        LOG_ERROR("CRUMB mapped{}", ranges);
        LOG_ERROR("CRUMB the GPU was lost by {} of scene {}, command buffer {} of {}", where, scene, part, parts);
        throw;
    }
}

// all but the last one, which goes the usual way
static size_t crumb_submit(VKState &state, std::vector<vk::CommandBuffer> &cmds, const char *where, uint64_t scene) {
    const size_t parts = cmds.size();
    if (!crumbs_wanted())
        return parts;
    crumb_wait(state, "work submitted elsewhere, before", scene, 0, parts);
    for (size_t i = 0; i + 1 < parts; i++) {
        vk::SubmitInfo one{};
        one.setCommandBuffers(cmds[i]);
        state.general_queue.submit(one, nullptr);
        crumb_wait(state, where, scene, i + 1, parts);
    }
    if (parts > 1)
        cmds.erase(cmds.begin(), cmds.end() - 1);
    return parts;
}
#endif

void VKContext::end_prerender() {
    if (vertices_computed) {
        namespace sync = vkutil::sync;
        sync::Batch after;
        after.global(sync::S::eComputeShader, sync::A::eShaderWrite, sync::S::eVertexInput | sync::S::eVertexShader | sync::S::eFragmentShader | sync::S::eComputeShader | sync::S::eTransfer,
            sync::A::eVertexAttributeRead | sync::A::eIndexRead | sync::A::eShaderRead | sync::A::eShaderWrite | sync::A::eTransferRead);
        after.flush(prerender_cmd);
        vertices_computed = false;
    }
    prerender_cmd.end();
}

void VKContext::split_prerender() {
    if (!is_recording || !prerender_cmd)
        return;

    end_prerender();
    cmdbuffers_to_submit.push_back(prerender_cmd);
#if ECV_LAB_PROF
    const size_t crumb_parts = crumb_submit(state, cmdbuffers_to_submit, "split_prerender", scene_timestamp);
#endif
    vk::SubmitInfo submit_info{};
    submit_info.setCommandBuffers(cmdbuffers_to_submit);
    uint64_t timeline_value = 0;
    vk::TimelineSemaphoreSubmitInfo timeline_info{};
    if (state.submit_timeline) {
        timeline_value = ++state.submit_counter;
        timeline_info.signalSemaphoreValueCount = 1;
        timeline_info.pSignalSemaphoreValues = &timeline_value;
        submit_info.pNext = &timeline_info;
        submit_info.signalSemaphoreCount = 1;
        submit_info.pSignalSemaphores = &state.submit_timeline;
    }
    try {
        state.general_queue.submit(submit_info, nullptr);
    } catch (const vk::DeviceLostError &) {
        state.log_device_fault();
        throw;
    }
#if ECV_LAB_PROF
    crumb_wait(state, "split_prerender", scene_timestamp, crumb_parts, crumb_parts);
#endif
    state.wait_submit_if_backpressure(timeline_value);
    state.decode_cost.on_submit(cmdbuffers_to_submit, timeline_value);
    cmdbuffers_to_submit.clear();
    if (timeline_value != 0)
        state.texture_cache.stamp_staging(timeline_value);
    prerender_decode_bytes = 0;

    begin_next_prerender();
}

void VKContext::start_recording(bool first_in_scene) {
    if (is_recording) {
        LOG_ERROR("Attempt to start recording while already recording");
        return;
    }

    if (render_target == nullptr) {
        LOG_ERROR("Recording started without a set command buffer");
        return;
    }

    const std::size_t frame_idx = static_cast<std::size_t>(state.current_frame_idx);
    FrameObject &frame = state.frame();
    if (render_target->scene_counter.acquire(frame_idx, frame.pool_epoch) >= render_target->planned_scenes[frame_idx]) {
        LOG_WARN_ONCE("Render Target is using more scenes per frame than what was planned!");
        render_target->planned_scenes[frame_idx]++;

        // we only use one fence per scene anyway
        vk::FenceCreateInfo fence_info{};
        // make sure the next fence used is the one we created (but only if this is the first recording of the scene)
        auto fence_insert_it = render_target->fences.begin() + render_target->fence_idx;
        if (!first_in_scene)
            fence_insert_it++;
        render_target->fences.insert(fence_insert_it, state.device.createFence(fence_info));
    }

    if (next_fence == nullptr) {
        next_fence = render_target->fences[render_target->fence_idx];
        // only increase the fence index if we used the previous one
        render_target->fence_idx = (render_target->fence_idx + 1) % render_target->fences.size();
    }

    if (frame.scene_cursor == frame.scene_cmds.size()) {
        const auto allocate = [&](const vk::CommandPool pool) {
            return state.device.allocateCommandBuffers(vk::CommandBufferAllocateInfo{ .commandPool = pool, .commandBufferCount = 1 })[0];
        };
        frame.scene_cmds.push_back({ .render = allocate(frame.render_pool), .prerender = allocate(frame.prerender_pool) });
    }
    render_cmd = frame.scene_cmds[frame.scene_cursor].render;
    prerender_cmd = frame.scene_cmds[frame.scene_cursor].prerender;
    frame.scene_cursor++;

    vk::CommandBufferBeginInfo begin_info{
        .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit
    };
    render_cmd.begin(begin_info);
    prerender_cmd.begin(begin_info);

    is_recording = true;
    holds_between_scenes_work = false;

    // set all the dynamic state here
    render_cmd.setViewport(0, viewport);
    render_cmd.setScissor(0, scissor);
    // a new command buffer has no bias or extended dynamic state set
    applied_bias_valid = false;
    applied_eds.valid = false;
    bound_descriptors_valid = false;
    sync_depth_bias(*this);
    sync_point_line_width(*this, true);
    sync_stencil_func(*this, false);
    if (record.two_sided == SCE_GXM_TWO_SIDED_ENABLED) {
        sync_stencil_func(*this, true);
    }
}

// we only need one descriptor per scene, so this does not need to be too big
static constexpr uint32_t DESCRIPTOR_PACK_SIZE = 16;

static vk::DescriptorSet retrieve_color_descriptor(VKState &state, FrameDescriptor &frame_descriptor) {
#if ECV_ORACLE
    if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_FRESH_RTSET)) {
        // debug A/B: a never-reused set for every render pass (pools are leaked until shutdown)
        const uint32_t per_set = state.features.preserve_f16_nan_as_u16 ? 2 : 1;
        std::vector<vk::DescriptorPoolSize> sizes{ { vk::DescriptorType::eInputAttachment, per_set }, { vk::DescriptorType::eStorageImage, per_set + 1 } };
        vk::DescriptorPoolCreateInfo info{ .maxSets = 1 };
        info.setPoolSizes(sizes);
        vk::DescriptorPool pool = state.device.createDescriptorPool(info);
        state.frame_descriptor_pools.push_back(pool);
        vk::DescriptorSetAllocateInfo alloc{ .descriptorPool = pool };
        alloc.setSetLayouts(state.pipeline_cache.attachments_layout);
        return state.device.allocateDescriptorSets(alloc)[0];
    }
#endif
    if (frame_descriptor.descriptors_idx < frame_descriptor.sets.size())
        return frame_descriptor.sets[frame_descriptor.descriptors_idx++];

    // we have no more frame descriptor available, create a bunch of new one for this specific layout
    // the type depends on the way we read it; each set holds the color attachment (binding 0)
    const uint32_t attachment_images_per_set = state.features.preserve_f16_nan_as_u16 ? 2 : 1;
    uint32_t storage_images_per_set = state.features.support_shader_interlock ? attachment_images_per_set : 0;
    if (state.features.use_mask_bit)
        storage_images_per_set++;


    std::vector<vk::DescriptorPoolSize> pool_sizes;
    if (!state.features.support_shader_interlock)
        pool_sizes.push_back({ vk::DescriptorType::eInputAttachment, attachment_images_per_set * DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING });
    if (storage_images_per_set > 0)
        pool_sizes.push_back({ vk::DescriptorType::eStorageImage, storage_images_per_set * DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING });

    vk::DescriptorPoolCreateInfo descriptor_pool_info{
        .maxSets = DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING
    };
    descriptor_pool_info.setPoolSizes(pool_sizes);

    vk::DescriptorPool descriptor_pool = state.device.createDescriptorPool(descriptor_pool_info);
    state.frame_descriptor_pools.push_back(descriptor_pool);

    // allocate all the descriptor sets
    const vk::DescriptorSetLayout set_layout = state.pipeline_cache.attachments_layout;
    std::vector<vk::DescriptorSetLayout> layouts(DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING, set_layout);
    vk::DescriptorSetAllocateInfo descr_set_info{
        .descriptorPool = descriptor_pool
    };
    descr_set_info.setSetLayouts(layouts);
    auto descriptor_sets = state.device.allocateDescriptorSets(descr_set_info);

    // distribute them among all frames
    for (int frame_idx = 0; frame_idx < MAX_FRAMES_RENDERING; frame_idx++) {
        FrameDescriptor &frame_descr = state.frames[frame_idx].color_descriptor;

        // insert DESCRIPTOR_PACK_SIZE in each frame descriptor
        auto descr_it = descriptor_sets.begin() + frame_idx * DESCRIPTOR_PACK_SIZE;
        frame_descr.sets.insert(frame_descr.sets.end(), descr_it, descr_it + DESCRIPTOR_PACK_SIZE);
    }

    return frame_descriptor.sets[frame_descriptor.descriptors_idx++];
}

void VKContext::start_render_pass(bool create_descriptor_set) {
    if (in_renderpass) {
        LOG_ERROR("Starting render pass while already in render pass");
        return;
    }

    if (!is_recording)
        start_recording();

    curr_renderpass_info = vk::RenderPassBeginInfo{};

    // (what it really loads and stores is cut down to what it draws when it is emitted)
    curr_renderpass_info.renderArea = vk::Rect2D{
        .offset = { 0, 0 },
        .extent = { render_target->width, render_target->height }
    };

    if (current_fb_width != 0) {
        const uint32_t max_w = current_fb_width - std::min<uint32_t>(current_fb_width, static_cast<uint32_t>(curr_renderpass_info.renderArea.offset.x));
        const uint32_t max_h = current_fb_height - std::min<uint32_t>(current_fb_height, static_cast<uint32_t>(curr_renderpass_info.renderArea.offset.y));
        curr_renderpass_info.renderArea.extent.width = std::min(curr_renderpass_info.renderArea.extent.width, max_w);
        curr_renderpass_info.renderArea.extent.height = std::min(curr_renderpass_info.renderArea.extent.height, max_h);
    }

    // only the depth-stencil attachment may be clear if not force loaded. It can sit at attachment index 1 or 2 (raw u16 attachment present) so provide the value at both
    const vk::ClearDepthStencilValue ds_clear{
        .depth = normalized_depth_clear(record.depth_stencil_surface.background_depth),
        .stencil = record.depth_stencil_surface.stencil
    };
    pass_area = curr_renderpass_info.renderArea;
    scene_writes.begin_pass();
    pass_ds_clear = ds_clear;
    begin_deferred_pass();
#if ECV_LAB_PROF
    if (ecv::oracle::prof::on())
        ecv::oracle::prof::pass_begin(reinterpret_cast<uint64_t>(static_cast<VkCommandBuffer>(primary_cmd)),
            reinterpret_cast<uint64_t>(static_cast<VkCommandBuffer>(pass_secondary)), scene_pass_starts == 0, record.color_surface.data.address(),
            record.depth_stencil_surface.depth_data.address());
#endif
    if (++scene_pass_starts == 2) {
        vkutil::sync::stats().scenes_restarted++;
        if (scene_depth_unbacked)
            vkutil::sync::stats().scenes_unbacked_restarted++;
    }
    last_draw_was_framebuffer_fetch = false;
    in_renderpass = true;

    if (!create_descriptor_set)
        return;

    // update the rendertarget descriptor set
    rendertarget_set = retrieve_color_descriptor(state, state.frame().color_descriptor);

    // update descriptor set for the whole scene with the color attachment
    vk::DescriptorImageInfo descr_color_info{
        .sampler = nullptr,
        .imageView = msaa::fetch_color_view(*this),
        .imageLayout = vk::ImageLayout::eGeneral,
    };
    // the SceShell glow reads a snapshot of a single sample attachment; a multisampled scene reads its multisampled attachment per sample
    if (shell_fetch_snapshot && !ms_scene.active)
        descr_color_info.imageView = shell_fetch_snapshot->view;

    const vk::DescriptorType input_type = state.features.support_shader_interlock ? vk::DescriptorType::eStorageImage : vk::DescriptorType::eInputAttachment;
    vk::WriteDescriptorSet write_descr{
        .dstSet = rendertarget_set,
        .dstBinding = 0,
        .dstArrayElement = 0,
        .descriptorType = input_type,
    };
    write_descr.setImageInfo(descr_color_info);

    if (state.features.use_mask_bit && mask_image) {
        // GXM mask bit (set 1 binding 1 of every fragment shader)
        const vk::DescriptorImageInfo descr_mask_info{
            .sampler = nullptr,
            .imageView = mask_image->view,
            .imageLayout = vk::ImageLayout::eGeneral,
        };
        vk::WriteDescriptorSet write_mask{
            .dstSet = rendertarget_set,
            .dstBinding = 1,
            .dstArrayElement = 0,
            .descriptorType = vk::DescriptorType::eStorageImage,
        };
        write_mask.setImageInfo(descr_mask_info);
        state.device.updateDescriptorSets(write_mask, {});
    }

    if (state.features.preserve_f16_nan_as_u16) {
        vk::DescriptorImageInfo descr_raw_info{
            .sampler = nullptr,
            .imageView = msaa::fetch_raw_view(*this) ? msaa::fetch_raw_view(*this) : state.default_raw_image.view,
            .imageLayout = vk::ImageLayout::eGeneral,
        };
        vk::WriteDescriptorSet write_raw_descr{
            .dstSet = rendertarget_set,
            .dstBinding = 2,
            .dstArrayElement = 0,
            .descriptorType = input_type,
        };
        write_raw_descr.setImageInfo(descr_raw_info);
        std::array<vk::WriteDescriptorSet, 2> writes = { write_descr, write_raw_descr };
        state.device.updateDescriptorSets(writes, {});
    } else {
        state.device.updateDescriptorSets(write_descr, {});
    }
}

// ---- deferred pass recording -----------------------------------------------------------------------------------------------
// The draws of a pass instance are recorded into a SECONDARY command buffer; the instance itself (vkCmdBeginRenderPass / vkCmdBeginRendering)
// is emitted when it ENDS, so its load/store ops are chosen with the whole instance known:
//   * the last instance of a scene whose depth has no guest surface behind it does not store the depth (it is dead: the next scene clears it),
//   * an attachment whose content is known (tracked content state) is CLEARed instead of LOADed, a discarded one is not loaded at all.
// Everything that used to be a render pass dependency or a layout transition of the VkRenderPass path is a tracker barrier here (dynamic
// rendering) or is still covered by the pass' external dependencies (VkRenderPass path), see render_pass_sync.h.
// A driver that does not execute secondary command buffers (VKState::secondary_passes) gets the draws in a primary one that begins and ends the
// instance itself; emit_pass then only puts the barriers in front of it and behind it.

// All of one level: what the driver executes does not change while it is loaded.
vk::CommandBuffer VKContext::next_pass_buffer() {
    FrameObject &frame = state.frame();
    if (frame.secondary_cursor == frame.secondary_cmds.size()) {
        const vk::CommandBufferAllocateInfo alloc{ .commandPool = frame.render_pool,
            .level = state.secondary_passes ? vk::CommandBufferLevel::eSecondary : vk::CommandBufferLevel::ePrimary, .commandBufferCount = 1 };
        frame.secondary_cmds.push_back(state.device.allocateCommandBuffers(alloc)[0]);
    }
    return frame.secondary_cmds[frame.secondary_cursor++];
}

void VKContext::begin_deferred_pass() {
    pass_secondary = next_pass_buffer();
    instance_draws = 0;
    instance_queries = 0;
    instance_vertex_textures = false;
    inst_rect = {};
    inst_ds_clear_rect = {};
    inst_depth_overwritten = inst_stencil_overwritten = false;
    // the ops this instance begins with: later changes of dyn_pass (the "load from now on" upgrades done right after the first draw) are for the NEXT instance
    inst_pass = dyn_pass;

    vk::CommandBufferInheritanceInfo inherit{};
    vk::CommandBufferInheritanceRenderingInfo inherit_rendering{};
    std::array<vk::Format, 2> color_formats{ current_color_format, vk::Format::eR16G16B16A16Uint };
    if (state.use_dynamic_rendering) {
        const vk::Format ds_format = current_ds_image ? current_ds_image->format : ds_host_format;
        inherit_rendering.colorAttachmentCount = dyn_pass.has_raw ? 2u : 1u;
        inherit_rendering.pColorAttachmentFormats = color_formats.data();
        inherit_rendering.depthAttachmentFormat = vkutil::format_has_depth(ds_format) ? ds_format : vk::Format::eUndefined;
        inherit_rendering.stencilAttachmentFormat = vkutil::format_has_stencil(ds_format) ? ds_format : vk::Format::eUndefined;
        inherit_rendering.rasterizationSamples = ms_scene.active ? ms_scene.samples : vk::SampleCountFlagBits::e1;
        inherit.pNext = &inherit_rendering;
    } else {
        // any compatible pass: load/store ops and layouts do not take part in render pass compatibility
        inherit.renderPass = interlock_pass_active ? current_shader_interlock_pass : current_render_pass;
        inherit.subpass = 0;
        // a multisampled instance creates its framebuffer when it is emitted (its depth/stencil image is chosen then)
        inherit.framebuffer = ms_scene.active ? vk::Framebuffer{} : (interlock_pass_active ? current_shader_interlock_framebuffer : current_framebuffer);
    }
    const vk::CommandBufferBeginInfo begin_info{
        .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit | vk::CommandBufferUsageFlagBits::eRenderPassContinue,
        .pInheritanceInfo = &inherit
    };
    primary_cmd = render_cmd;
    render_cmd = pass_secondary;
    if (state.secondary_passes) {
        pass_secondary.begin(begin_info);
    } else {
        pass_secondary.begin(vk::CommandBufferBeginInfo{ .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit });
        inst_plan = plan_pass(false, nullptr);
        record_pass_begin(pass_secondary, inst_plan, false);
    }

    // a secondary command buffer inherits no dynamic state, no bound pipeline and no bound descriptors: same list as a fresh scene command buffer
    render_cmd.setViewport(0, viewport);
    render_cmd.setScissor(0, scissor);
    applied_bias_valid = false;
    sync_depth_bias(*this);
    sync_point_line_width(*this, true);
    sync_stencil_func(*this, false);
    if (record.two_sided == SCE_GXM_TWO_SIDED_ENABLED)
        sync_stencil_func(*this, true);
    last_vert_texture_count = ~0;
    last_frag_texture_count = ~0;
    curr_vert_ublock.changed = true;
    curr_frag_ublock.changed = true;
    refresh_pipeline = true;
    current_pipeline = nullptr;
    split_pipeline = nullptr;
    applied_eds.valid = false;
    // B140: the first draw of a multisampled instance copies the surface into every sample
    msaa::begin_instance(*this);
    bound_descriptors_valid = false;
}

#if ECV_LAB_PROF
// Lab tiler emulation (host replay: ECV_PROF_POISON_DONTCARE=1): a tiled GPU really drops an attachment whose store op is DONT_CARE (and
// loads garbage for a DONT_CARE load); lavapipe keeps the bytes, so a wrong "dead" verdict of the content tracker is invisible on the host.
// Here a dropped depth/stencil store overwrites the image with a poison value right after the instance, so every later read of it shows.
static void poison_dropped_ds(VKContext &context, vkutil::Image *img, vk::Format format) {
    if (!img || !img->image)
        return;
    namespace sync = vkutil::sync;
    const vk::ImageSubresourceRange range = vkutil::aspect_clamped_range(format, vkutil::ds_subresource_range);
    sync::Batch b;
    b.use_image(img->sync, img->image, range, sync::S::eTransfer, sync::A::eTransferWrite, vk::ImageLayout::eTransferDstOptimal, true);
    b.flush(context.render_cmd);
    context.render_cmd.clearDepthStencilImage(img->image, vk::ImageLayout::eTransferDstOptimal, vk::ClearDepthStencilValue{ 0.0f, 0x5A }, range);
}
#endif

// The ops of a pass instance from what the tracker knows about its attachments. written_ds: the instance has ended, this is what it can have
// written to depth/stencil. Null: it only begins, and the ops must hold for anything it may still draw.
VKContext::PassPlan VKContext::plan_pass(const bool scene_end, const vkutil::sync::IRect *written_ds) const {
    namespace sync = vkutil::sync;
    const bool known_draws = written_ds != nullptr;
    sync::IRect ds_written = known_draws ? *written_ds : sync::IRect{};
    PassPlan plan;
    const sync::IRect area_rect{ pass_area.offset.x, pass_area.offset.y, pass_area.offset.x + static_cast<int32_t>(pass_area.extent.width),
        pass_area.offset.y + static_cast<int32_t>(pass_area.extent.height) };
    plan.store = derive_depth_store({ inst_pass.guest_store, !scene_depth_unbacked, !(known_draws && scene_end) });
    plan.depth_load = inst_pass.depth_load;
    plan.stencil_load = inst_pass.stencil_load;
    // retired by coverage: a full-area clear before the first draw makes the loaded content dead, the clear itself (recorded in the instance) provides the values
    if (known_draws && plan.depth_load && inst_depth_overwritten) {
        plan.depth_load = false;
        sync::stats().loads_retired++;
    }
    if (known_draws && plan.stencil_load && inst_stencil_overwritten) {
        plan.stencil_load = false;
        sync::stats().loads_retired++;
    }
    const auto choose = [&](const vkutil::Image *img) {
        const sync::LoadChoice c = sync::derive_load_in_area(img->sync, area_rect, true);
        (c == sync::LoadChoice::Clear ? sync::stats().loads_to_clear : c == sync::LoadChoice::DontCare ? sync::stats().loads_to_dontcare : sync::stats().loads_kept)++;
        return c;
    };
    // depth and stencil share one content state: only an instance that loads both can be rewritten
    if (plan.depth_load && plan.stencil_load && current_ds_image && current_ds_image->image)
        plan.ds_choice = choose(current_ds_image);
    const sync::ClearValue ds_cleared = current_ds_image ? current_ds_image->sync.cleared_to : sync::ClearValue{};
    plan.ds_clear = pass_ds_clear;
    if (plan.ds_choice == sync::LoadChoice::Clear)
        plan.ds_clear = vk::ClearDepthStencilValue{ ds_cleared.depth, ds_cleared.stencil };
    // the load op of the pass gives the area another value than the one the image is known to be cleared to
    plan.new_ds_value = (!inst_pass.depth_load && plan.ds_clear.depth != ds_cleared.depth) || (!inst_pass.stencil_load && plan.ds_clear.stencil != ds_cleared.stencil);
    if (plan.new_ds_value)
        ds_written.add(area_rect);
    if (plan.ds_choice != sync::LoadChoice::Load)
        plan.depth_load = plan.stencil_load = false; // CLEAR (VkRenderPass: the variant that clears) / DONT_CARE (dynamic rendering, below)
    // The pass covers only what it writes: a tiled GPU loads and stores nothing around it. Not when it is the pass that gives the whole area its
    // depth/stencil value. An attachment known to be cleared keeps its value around the pass, unless a store of it was dropped.
    const bool ds_gets_value = current_ds_image && current_ds_image->image && plan.ds_choice != sync::LoadChoice::DontCare && !(plan.depth_load && plan.stencil_load)
        && (plan.ds_choice != sync::LoadChoice::Clear || current_ds_image->sync.store_dropped);
    const bool whole_area = !known_draws || ms_scene.active || interlock_pass_active || ds_gets_value;
    const sync::IRect covered = whole_area ? area_rect : sync::pass_area_for(area_rect, ds_written);
    plan.covered_area = vk::Rect2D{ { covered.x0, covered.y0 }, { static_cast<uint32_t>(covered.x1 - covered.x0), static_cast<uint32_t>(covered.y1 - covered.y0) } };
    if (state.use_dynamic_rendering) {
        if (!current_color_loaded)
            plan.color_choice = sync::LoadChoice::DontCare;
        else if (current_color_base_image && current_color_base_image->image)
            plan.color_choice = choose(current_color_base_image);
        if (inst_pass.has_raw && current_color_raw_image && current_color_raw_image->image)
            plan.raw_choice = choose(current_color_raw_image);
        if (current_color_base_image)
            plan.color_cleared = current_color_base_image->sync.cleared_to;
    }
    return plan;
}

// vkCmdBeginRenderPass / vkCmdBeginRendering of a single sample pass instance; the barriers of its attachments are recorded by emit_pass
void VKContext::record_pass_begin(const vk::CommandBuffer cmd, const PassPlan &plan, const bool secondary) {
    namespace sync = vkutil::sync;
    if (!state.use_dynamic_rendering) {
        vk::RenderPass pass;
        vk::Framebuffer framebuffer;
        if (interlock_pass_active) {
            pass = current_shader_interlock_pass;
            framebuffer = current_shader_interlock_framebuffer;
        } else {
            // the attachments the framebuffer has, not the ones the format could have (raw_copy_policy.h)
            pass = state.pipeline_cache.retrieve_render_pass(current_color_format, plan.depth_load, plan.stencil_load, plan.store, !record.color_surface.data, false,
                current_color_raw_image != nullptr, ds_host_format);
            framebuffer = current_framebuffer;
        }
        std::array<vk::ClearValue, 3> clear_values{};
        clear_values[1].depthStencil = plan.ds_clear;
        clear_values[2].depthStencil = plan.ds_clear;
        vk::RenderPassBeginInfo info{ .renderPass = pass, .framebuffer = framebuffer, .renderArea = plan.covered_area };
        // only the depth/stencil attachment (index 1, or 2 behind the raw alias) can clear; the interlock pass only loads
        const uint32_t ds_index = current_color_raw_image ? 2U : 1U;
        const bool ds_clears = !interlock_pass_active && !(plan.depth_load && plan.stencil_load);
        info.setClearValues(clear_values);
        info.clearValueCount = ds_clears ? ds_index + 1 : 0;
        cmd.beginRenderPass(info, secondary ? vk::SubpassContents::eSecondaryCommandBuffers : vk::SubpassContents::eInline);
        return;
    }

    const vk::Format ds_format = current_ds_image ? current_ds_image->format : vk::Format::eUndefined;
    const bool ds_has_stencil = vkutil::format_has_stencil(ds_format);
    const bool ds_has_depth = vkutil::format_has_depth(ds_format);
    std::array<vk::RenderingAttachmentInfo, 2> colors{};
    colors[0] = vk::RenderingAttachmentInfo{
        .imageView = current_color_view,
        .imageLayout = vk::ImageLayout::eGeneral,
        .loadOp = plan.color_choice == sync::LoadChoice::Load ? vk::AttachmentLoadOp::eLoad
            : plan.color_choice == sync::LoadChoice::Clear     ? vk::AttachmentLoadOp::eClear
                                                          : vk::AttachmentLoadOp::eDontCare,
        .storeOp = current_color_loaded ? vk::AttachmentStoreOp::eStore : vk::AttachmentStoreOp::eDontCare,
    };
    colors[0].clearValue.color = vk::ClearColorValue(std::array<float, 4>{ plan.color_cleared.color[0], plan.color_cleared.color[1], plan.color_cleared.color[2], plan.color_cleared.color[3] });
    colors[1] = vk::RenderingAttachmentInfo{
        .imageView = current_color_raw_view,
        .imageLayout = vk::ImageLayout::eGeneral,
        .loadOp = plan.raw_choice == sync::LoadChoice::Load ? vk::AttachmentLoadOp::eLoad
            : plan.raw_choice == sync::LoadChoice::Clear     ? vk::AttachmentLoadOp::eClear
                                                        : vk::AttachmentLoadOp::eDontCare,
        .storeOp = vk::AttachmentStoreOp::eStore,
    };
    colors[1].clearValue.color.setUint32({ 0, 0, 0, 0 });
    const vk::AttachmentStoreOp store_op = plan.store ? vk::AttachmentStoreOp::eStore : vk::AttachmentStoreOp::eDontCare;
    const auto ds_load_op = [&](bool wants_load) {
        if ((plan.ds_choice == sync::LoadChoice::DontCare))
            return vk::AttachmentLoadOp::eDontCare;
        return wants_load ? vk::AttachmentLoadOp::eLoad : vk::AttachmentLoadOp::eClear;
    };
#if ECV_LAB_PROF
    // tiler emulation (see poison_dropped_ds): a DONT_CARE colour load reads garbage on a tiler; make it a magenta clear
    if (ecv::oracle::prof::poison_dont_care() && colors[0].loadOp == vk::AttachmentLoadOp::eDontCare) {
        colors[0].loadOp = vk::AttachmentLoadOp::eClear;
        colors[0].clearValue.color = vk::ClearColorValue(std::array<float, 4>{ 1.0f, 0.0f, 1.0f, 1.0f });
    }
#endif
    vk::RenderingAttachmentInfo depth{
        .imageView = current_ds_view,
        .imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
        .loadOp = ds_load_op(plan.depth_load),
        .storeOp = store_op,
    };
    depth.clearValue.depthStencil = plan.ds_clear;
    vk::RenderingAttachmentInfo stencil{
        .imageView = current_ds_view,
        .imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
        .loadOp = ds_load_op(plan.stencil_load),
        .storeOp = store_op,
    };
    stencil.clearValue.depthStencil = plan.ds_clear;
#if ECV_LAB_PROF
    if (ecv::oracle::prof::poison_dont_care() && (plan.ds_choice == sync::LoadChoice::DontCare)) {
        depth.loadOp = stencil.loadOp = vk::AttachmentLoadOp::eClear;
        depth.clearValue.depthStencil = stencil.clearValue.depthStencil = vk::ClearDepthStencilValue{ 0.0f, 0x5A };
    }
#endif

    vk::RenderingInfo rendering{
        .flags = secondary ? vk::RenderingFlags{ vk::RenderingFlagBits::eContentsSecondaryCommandBuffers } : vk::RenderingFlags{},
        .renderArea = plan.covered_area,
        .layerCount = 1,
        .colorAttachmentCount = inst_pass.has_raw ? 2u : 1u,
        .pColorAttachments = colors.data(),
        .pDepthAttachment = ds_has_depth ? &depth : nullptr,
        .pStencilAttachment = ds_has_stencil ? &stencil : nullptr,
    };
    cmd.beginRenderingKHR(rendering);
}

void VKContext::record_pass_end(const vk::CommandBuffer cmd) {
    if (state.use_dynamic_rendering)
        cmd.endRenderingKHR();
    else
        cmd.endRenderPass();
}

void VKContext::emit_pass(bool scene_end) {
    namespace sync = vkutil::sync;
    // B140: the surface the instance's seed samples is copied just before the instance (outside a render pass)
    if (ms_scene.active)
        msaa::record_copies(*this);
    // ---- pass scheduling: an instance that draws nothing, clears nothing and has no query changes nothing when it loads what it stores ----
    // (restarts for a copy / split / flush often begin an instance and end it again before its first draw: begin + end would cost a full load and store of the target)
    if (instance_draws == 0 && instance_queries == 0 && !inst_depth_overwritten && !inst_stencil_overwritten && inst_pass.depth_load && inst_pass.stencil_load
        && current_color_loaded && !interlock_pass_active && !ms_scene.active) {
        sync::stats().passes_elided++;
#if ECV_LAB_PROF
        ecv::oracle::prof::pass_elided();
#endif
        return;
    }
    if (instance_vertex_textures)
        vertex_texture_barrier(render_cmd);
    const sync::IRect area_rect{ pass_area.offset.x, pass_area.offset.y, pass_area.offset.x + static_cast<int32_t>(pass_area.extent.width),
        pass_area.offset.y + static_cast<int32_t>(pass_area.extent.height) };
    // everything this instance can have written: its draws, in depth/stencil what it cleared as well
    const sync::IRect written = inst_rect;
    sync::IRect ds_written = written;
    ds_written.add(inst_ds_clear_rect);
    if (inst_depth_overwritten || inst_stencil_overwritten)
        ds_written.add(area_rect);
    // content states before the begin barriers mark the attachments dirty
    const sync::State color_before = current_color_base_image ? current_color_base_image->sync : sync::State{};
    const sync::State raw_before = current_color_raw_image ? current_color_raw_image->sync : sync::State{};
    const sync::State ds_before = current_ds_image ? current_ds_image->sync : sync::State{};
    struct KeepCleared {
        VKContext &c;
        const sync::State &color, &raw, &ds;
        const sync::IRect &written, &ds_written;
        bool disarm = false;
        ~KeepCleared() {
            if (disarm)
                return;
            if (c.current_color_base_image)
                sync::keep_cleared_after_pass_begin(c.current_color_base_image->sync, color, written);
            if (c.current_color_raw_image)
                sync::keep_cleared_after_pass_begin(c.current_color_raw_image->sync, raw, written);
            if (c.current_ds_image)
                sync::keep_cleared_after_pass_begin(c.current_ds_image->sync, ds, ds_written);
            if (c.current_color_base_image && !c.interlock_pass_active)
                c.state.surface_cache.note_pass_write(*c.current_color_base_image, color.content_id, c.current_color_raw_image, raw.content_id, written);
        }
    } keep_cleared{ *this, color_before, raw_before, ds_before, written, ds_written };
    // a multisampled instance renders into its own MS attachments and resolves: the tracked surface images are only written by the resolve, so their
    // Cleared content is not kept (conservative: Dirty after the pass)
    if (ms_scene.active)
        keep_cleared.disarm = true;
    // ---- the final ops of this instance ----
    const PassPlan plan = state.secondary_passes ? plan_pass(scene_end, &ds_written) : inst_plan;
    if (plan.new_ds_value)
        ds_written.add(area_rect);
    const bool store = plan.store;
    if (!store)
        sync::stats().depth_stores_dropped++;
    const bool depth_load = plan.depth_load;
    const bool stencil_load = plan.stencil_load;
    // a multisampled instance resolves into the single sample depth/stencil (content outside the render area survives): tracked as kept
    const bool ds_loaded = ms_scene.active || depth_load || stencil_load;
    const bool ds_gets_value = current_ds_image && current_ds_image->image && plan.ds_choice != sync::LoadChoice::DontCare && !(depth_load && stencil_load)
        && (plan.ds_choice != sync::LoadChoice::Clear || current_ds_image->sync.store_dropped);
    const vk::ClearDepthStencilValue ds_clear = plan.ds_clear;
    const vk::Rect2D covered_area = plan.covered_area;
    if (current_ds_image && !store)
        current_ds_image->sync.store_dropped = true;
    else if (ds_gets_value && !interlock_pass_active && !depth_load && !stencil_load && area_rect.x0 <= 0 && area_rect.y0 <= 0
        && area_rect.x1 >= static_cast<int32_t>(current_ds_image->width) && area_rect.y1 >= static_cast<int32_t>(current_ds_image->height))
        current_ds_image->sync.store_dropped = false;

#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::rp_begin(reinterpret_cast<uint64_t>(static_cast<VkRenderPass>(current_render_pass)),
            reinterpret_cast<uint64_t>(static_cast<VkFramebuffer>(current_framebuffer)), is_first_scene_draw, pass_area.offset.x, pass_area.offset.y,
            pass_area.extent.width, pass_area.extent.height);
    // oracle A/B (dbg-full-barrier): the tracker widens every barrier to ALL_COMMANDS and adds one global barrier here
    vkutil::sync::config().full_barrier = ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_FULL_BARRIER);
    vkutil::sync::debug_full_barrier(render_cmd);
#endif

    const auto run_pass = [&](const PassPlan &pass_plan) {
        if (state.secondary_passes) {
            record_pass_begin(render_cmd, pass_plan, true);
            render_cmd.executeCommands(pass_secondary);
            record_pass_end(render_cmd);
            return;
        }
        // the pass is a command buffer of its own: it goes between what was recorded before it and what comes after it
        render_cmd.end();
        scene_parts.push_back(render_cmd);
        scene_parts.push_back(pass_secondary);
        render_cmd = next_pass_buffer();
        render_cmd.begin(vk::CommandBufferBeginInfo{ .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit });
    };

    if (!state.use_dynamic_rendering) {
        // sync tracker: the pass' external dependencies cover the tracked state of the attachments, else an explicit barrier first
        sync::Batch pass_batch;
        const auto begin_attachment = [&](vkutil::Image *img, PassAttachment kind, bool loaded, const vk::ImageSubresourceRange &range) {
            if (!img || !img->image)
                return;
            const sync::PassCoverage cov = pass_coverage(kind, loaded);
            if (loaded && img->sync.layout == vk::ImageLayout::eUndefined) {
                // never seen by the tracker: the pass runs on these without a barrier, adopt the layout it expects instead of an UNDEFINED -> X transition that would drop the content
                LOG_WARN_ONCE("Render pass attachment with untracked layout: adopting the pass' initial layout");
                img->sync.layout = cov.initial_layout;
            }
            sync::Barrier b;
            const sync::UseResult r = sync::track_pass_begin(img->sync, cov, b);
            if (r.barrier) {
                sync::stats().pass_explicit++;
                pass_batch.explicit_image(img->image, range, b);
            } else {
                sync::stats().pass_covered++;
            }
        };
        begin_attachment(current_color_base_image, PassAttachment::Color, current_color_loaded, vkutil::color_subresource_range);
        begin_attachment(current_color_raw_image, PassAttachment::ColorRaw, true, vkutil::color_subresource_range);
        begin_attachment(current_ds_image, PassAttachment::DepthStencil, ds_loaded,
            vkutil::aspect_clamped_range(current_ds_image ? current_ds_image->format : vk::Format::eUndefined, vkutil::ds_subresource_range));
        pass_batch.flush(render_cmd);

#if ECV_LAB_PROF
        if (ecv::oracle::prof::on()) {
            const bool has_ds = current_ds_image && current_ds_image->image;
            const bool ds_clears = !interlock_pass_active && !(depth_load && stencil_load);
            const uint32_t ops = (current_color_loaded ? 0u : 2u) | (1u << 2) | ((ds_clears ? 1u : 0u) << 3) | ((store ? 1u : 0u) << 5) | ((has_ds ? 1u : 0u) << 6)
                | ((ms_scene.active ? 1u : 0u) << 7) | ((interlock_pass_active ? 1u : 0u) << 8) | ((scene_end ? 1u : 0u) << 9);
            ecv::oracle::prof::pass_emit_begin(reinterpret_cast<uint64_t>(static_cast<VkCommandBuffer>(render_cmd)), ops, covered_area.offset.x, covered_area.offset.y,
                covered_area.extent.width, covered_area.extent.height, 0, 0);
        }
#endif
        if (ms_scene.active) {
            msaa::record_render_pass(*this, MsaaInstance{ !scene_end, inst_pass.guest_store, ds_clear, pass_area });
        } else {
            run_pass(plan);
        }
#if ECV_LAB_PROF
        ecv::oracle::prof::pass_emit_end(reinterpret_cast<uint64_t>(static_cast<VkCommandBuffer>(render_cmd)), instance_draws, 0);
#endif

        // sync tracker: what the pass wrote and what its outgoing dependency made visible
        if (current_color_base_image && current_color_base_image->image)
            note_pass_end(current_color_base_image->sync, PassAttachment::Color);
        if (current_color_raw_image && current_color_raw_image->image)
            note_pass_end(current_color_raw_image->sync, PassAttachment::ColorRaw);
        if (current_ds_image && current_ds_image->image)
            note_pass_end(current_ds_image->sync, PassAttachment::DepthStencil);
#if ECV_LAB_PROF
        if (!store && ecv::oracle::prof::poison_dont_care())
            poison_dropped_ds(*this, current_ds_image, current_ds_image ? current_ds_image->format : vk::Format::eUndefined);
#endif
        return;
    }

    // ---- dynamic rendering: attachments to attachment use (tracker), begin, execute, end, attachments back to their sampling state ----
    const sync::Stage color_stages = sync::S::eColorAttachmentOutput | sync::S::eFragmentShader;
    const sync::Access color_access = sync::A::eColorAttachmentRead | sync::A::eColorAttachmentWrite | sync::A::eInputAttachmentRead;
    const sync::Stage ds_stages = sync::S::eEarlyFragmentTests | sync::S::eLateFragmentTests;
    const sync::Access ds_access = sync::A::eDepthStencilAttachmentRead | sync::A::eDepthStencilAttachmentWrite;

    const sync::LoadChoice color_choice = plan.color_choice;
    const sync::LoadChoice raw_choice = plan.raw_choice;

    sync::Batch batch;
    const auto prepare = [&](vkutil::Image *img, sync::Stage stages, sync::Access access, vk::ImageLayout layout, bool loaded, const vk::ImageSubresourceRange &range) {
        if (!img || !img->image)
            return;
        if (loaded && img->sync.layout == vk::ImageLayout::eUndefined) {
            // never seen by the tracker: keep their content, assume the layout the sampling code leaves them in
            LOG_WARN_ONCE("Dynamic rendering attachment with untracked layout: assuming the layout the sampling code leaves it in");
            img->sync.layout = layout == vk::ImageLayout::eDepthStencilAttachmentOptimal ? vk::ImageLayout::eDepthStencilReadOnlyOptimal : layout;
        }
        batch.use_image(img->sync, img->image, range, stages, access, layout, !loaded);
    };
    prepare(current_color_base_image, color_stages, color_access, vk::ImageLayout::eGeneral, ms_scene.active || color_choice == sync::LoadChoice::Load, vkutil::color_subresource_range);
    if (inst_pass.has_raw)
        prepare(current_color_raw_image, color_stages, color_access, vk::ImageLayout::eGeneral, ms_scene.active || raw_choice == sync::LoadChoice::Load, vkutil::color_subresource_range);
    const vk::Format ds_format = current_ds_image ? current_ds_image->format : vk::Format::eUndefined;
    const bool ds_has_stencil = vkutil::format_has_stencil(ds_format);
    const bool ds_has_depth = vkutil::format_has_depth(ds_format);
    // A multisampled instance renders into its own MS depth/stencil and RESOLVES into this image at vkCmdEndRendering. Resolves are writes of the
    // COLOR_ATTACHMENT_OUTPUT stage with COLOR_ATTACHMENT_WRITE access, also for depth/stencil (Vulkan spec, dynamic rendering resolve operations):
    // the transition into the attachment layout must make it available to that stage, and the tracked last write must name it so the barrier after
    // the pass waits for the resolve (sync validation: WRITE_AFTER_WRITE of the resolve vs both layout transitions).
    const sync::Stage ds_target_stages = ms_scene.active ? ds_stages | sync::S::eColorAttachmentOutput : ds_stages;
    const sync::Access ds_target_access = ms_scene.active ? ds_access | sync::A::eColorAttachmentWrite : ds_access;
    prepare(current_ds_image, ds_target_stages, ds_target_access, vk::ImageLayout::eDepthStencilAttachmentOptimal, ds_loaded,
        vkutil::aspect_clamped_range(ds_format, vkutil::ds_subresource_range));
    batch.flush(render_cmd);

#if ECV_LAB_PROF
    if (ecv::oracle::prof::on()) {
        const auto op_bits = [](sync::LoadChoice c) { return c == sync::LoadChoice::Load ? 0u : c == sync::LoadChoice::Clear ? 1u : 2u; };
        const bool has_ds = ds_has_depth || ds_has_stencil;
        const uint32_t ds_op = plan.ds_choice == sync::LoadChoice::DontCare ? 2u : (ds_has_depth ? depth_load : stencil_load) ? 0u : 1u;
        const uint32_t ops = op_bits(color_choice) | ((current_color_loaded ? 1u : 0u) << 2)
            | (ds_op << 3) | ((store ? 1u : 0u) << 5) | ((has_ds ? 1u : 0u) << 6)
            | ((ms_scene.active ? 1u : 0u) << 7) | ((interlock_pass_active ? 1u : 0u) << 8) | ((scene_end ? 1u : 0u) << 9);
        ecv::oracle::prof::pass_emit_begin(reinterpret_cast<uint64_t>(static_cast<VkCommandBuffer>(render_cmd)), ops, covered_area.offset.x, covered_area.offset.y,
            covered_area.extent.width, covered_area.extent.height, 0, 0);
    }
#endif
    if (ms_scene.active) {
        msaa::record_rendering(*this, MsaaInstance{ !scene_end, inst_pass.guest_store, ds_clear, pass_area });
    } else {
        run_pass(plan);
    }
#if ECV_LAB_PROF
    ecv::oracle::prof::pass_emit_end(reinterpret_cast<uint64_t>(static_cast<VkCommandBuffer>(render_cmd)), instance_draws, 0);
#endif

    const sync::Stage sampled = sync::S::eFragmentShader | sync::S::eTransfer;
    const sync::Access readable = sync::A::eShaderRead | sync::A::eTransferRead | sync::A::eInputAttachmentRead;
    sync::Batch after;
    const auto finish = [&](vkutil::Image *img, vk::ImageLayout layout, const vk::ImageSubresourceRange &range) {
        if (img && img->image)
            after.use_image(img->sync, img->image, range, sampled, readable, layout, false);
    };
    finish(current_color_base_image, vk::ImageLayout::eGeneral, vkutil::color_subresource_range);
    if (inst_pass.has_raw)
        finish(current_color_raw_image, vk::ImageLayout::eGeneral, vkutil::color_subresource_range);
    finish(current_ds_image, vk::ImageLayout::eDepthStencilReadOnlyOptimal, vkutil::aspect_clamped_range(ds_format, vkutil::ds_subresource_range));
    after.flush(render_cmd);
#if ECV_LAB_PROF
    if (!store && ecv::oracle::prof::poison_dont_care())
        poison_dropped_ds(*this, current_ds_image, ds_format);
#endif
}

void VKContext::stop_render_pass(bool scene_end) {
    if (!in_renderpass) {
        LOG_ERROR("Stopping render pass while not in render pass");
        return;
    }

    // do this before ending the secondary command buffer
    if (is_in_query) {
        render_cmd.endQuery(current_visibility_buffer->query_pool, running_query_slot);
        is_in_query = false;
    }

#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::rp_end();
#endif
#if ECV_LAB_PROF
    ecv::oracle::prof::pass_secondary_end(reinterpret_cast<uint64_t>(static_cast<VkCommandBuffer>(pass_secondary)));
#endif
    if (!state.secondary_passes)
        record_pass_end(pass_secondary);
    pass_secondary.end();
    render_cmd = primary_cmd;
    emit_pass(scene_end);
    prev_draw_fbfetch = false;
    in_renderpass = false;
    bound_descriptors_valid = false;
}

void VKContext::abandon_empty_recording() {
    if (!is_recording)
        return;
    if (in_renderpass)
        stop_render_pass();
    state.decode_cost.discard(prerender_cmd);
    end_prerender();
    render_cmd.end();
    scene_parts.clear();
    prerender_cmd = nullptr;
    render_cmd = nullptr;
    is_recording = false;
    bound_descriptors_valid = false;
}

void VKContext::stop_recording(const SceGxmNotification &notif1, const SceGxmNotification &notif2, bool submit, bool scene_end) {
    if (!is_recording) {
        LOG_ERROR("Stopping recording while not recording");
        return;
    }

#if ECV_ORACLE
    ecv::oracle::gpu::rp_reason("stop_recording");
#endif
    if (in_renderpass)
        stop_render_pass(scene_end);

    // the visibility queries of this scene: reset before the render pass, copy the slots to a host readable buffer at its end
    if (visibility_max_used_idx != -1) {
        for (auto &[address, vb] : visibility_buffers) {
            if (vb.scene.empty())
                continue;
            const uint32_t slots = vb.scene.slots();
            auto resolve = std::make_shared<VisibilityResolve>();
            resolve->address = vb.address;
            resolve->activations = std::move(vb.scene.activations);
            vb.scene.activations.clear();
            resolve->assumed_visible = std::move(vb.scene.assumed_visible);
            vb.scene.assumed_visible.clear();
            if (slots > 0) {
                resolve->staging.size = static_cast<vk::DeviceSize>(slots) * sizeof(uint32_t);
                resolve->staging.init_buffer(vk::BufferUsageFlagBits::eTransferDst, vkutil::vma_readback_alloc);

                prerender_cmd.resetQueryPool(vb.query_pool, 0, slots);
                // TODO: this will be wrong with upscaling enabled and precise mode set
                render_cmd.copyQueryPoolResults(vb.query_pool, 0, slots, resolve->staging.buffer, 0, sizeof(uint32_t), vk::QueryResultFlagBits::eWait);
            }
            pending_visibility.push_back(std::move(resolve));
        }
        visibility_max_used_idx = -1;
    }

    if (!state.features.enable_memory_mapping && !pending_buffer_stores.empty()) {
        // shader stores into the storage-buffer copy of the guest buffers become visible to the host read after the fence
        vkutil::sync::Batch batch;
        batch.global(vkutil::sync::S::eVertexShader | vkutil::sync::S::eFragmentShader, vkutil::sync::A::eShaderWrite,
            vkutil::sync::S::eHost, vkutil::sync::A::eHostRead);
        batch.flush(render_cmd);
    }

    // remember which part of the colour surface this scene's draws could have touched (for write-back bounds)
    if (!between_scenes)
        state.surface_cache.note_scene_draw_rect(draw_rect_x0, draw_rect_y0, draw_rect_x1, draw_rect_y1);
    ColorSurfaceCacheInfo *surface_info = nullptr;
    if (state.features.enable_memory_mapping && submit && !between_scenes)
        surface_info = state.surface_cache.perform_surface_sync();

    if (state.features.enable_memory_mapping && submit) {
        // device writes into mapped guest memory (surface write-backs, shader stores, transfers) -> host reads after the fence:
        // a fence wait alone does not make device writes visible to the host. With the zero-copy mapping the host read is the guest CPU
        // itself; with the double buffer it is the mirror -> guest forward. A barrier covers everything submitted before it on the queue.
        vkutil::sync::Batch batch;
        batch.global(vkutil::sync::S::eAllCommands, vkutil::sync::A::eMemoryWrite, vkutil::sync::S::eHost, vkutil::sync::A::eHostRead);
        batch.flush(render_cmd);
    }

    end_prerender();
    render_cmd.end();
#if ECV_ORACLE
    if (submit)
        ecv::oracle::gpu::mirror_verify_at_submit();
    if (submit)
        ecv::oracle::gpu::dbg_stall_once(ecv::oracle::gpu::DBG_STALL_SUBMIT, "before submit");
#endif

    // the prerender cmd must be submitted before the render cmd, the pipeline barriers do the rest
    cmdbuffers_to_submit.push_back(prerender_cmd);
    cmdbuffers_to_submit.insert(cmdbuffers_to_submit.end(), scene_parts.begin(), scene_parts.end());
    scene_parts.clear();
    cmdbuffers_to_submit.push_back(render_cmd);
    prerender_decode_bytes = 0;

    render_cmd = nullptr;
    prerender_cmd = nullptr;
    is_recording = false;

    if (!submit)
        return;

    if (!between_scenes && render_target->multisample_mode && !record.color_surface.downscale) {
        // revert changes made in set_context
        render_target->width /= 2;
        render_target->height /= 2;
    }

    vk::Fence fence = next_fence;
    next_fence = nullptr;

#if ECV_LAB_PROF
    const size_t crumb_parts = crumb_submit(state, cmdbuffers_to_submit, "stop_recording", scene_timestamp);
#endif
    vk::SubmitInfo submit_info{};
    submit_info.setCommandBuffers(cmdbuffers_to_submit);
    // timeline submit tracking: this submit also signals the next value; the fence stays for the per-scene recycling
    uint64_t timeline_value = 0;
    vk::TimelineSemaphoreSubmitInfo timeline_info{};
    if (state.submit_timeline) {
        timeline_value = ++state.submit_counter;
        timeline_info.signalSemaphoreValueCount = 1;
        timeline_info.pSignalSemaphoreValues = &timeline_value;
        submit_info.pNext = &timeline_info;
        submit_info.signalSemaphoreCount = 1;
        submit_info.pSignalSemaphores = &state.submit_timeline;
        state.frame().rendered_timeline_value = timeline_value;
    }
#if ECV_ORACLE
    if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_IDLE_SUBMIT))
        state.general_queue.waitIdle();
#endif

#if ECV_LAB_PROF
    {
        static const bool exp_presleep = ecv::oracle::prof::st::exp_flag(state.vita_fs_path.string(), "presleep");
        if (exp_presleep && ecv::oracle::prof::on())
            std::this_thread::sleep_for(std::chrono::milliseconds(9));
    }
    ecv::oracle::prof::st::ev(ecv::oracle::prof::st::RT_SUBMIT, timeline_value, cmdbuffers_to_submit.size());
#endif
    try {
#if ECV_LAB_PROF
        const ecv::oracle::prof::Timer prof_timer(ecv::oracle::prof::C_submit_ns);
        ecv::oracle::prof::count(ecv::oracle::prof::C_submits);
#endif
        state.general_queue.submit(submit_info, fence);
    } catch (const vk::DeviceLostError &) {
        state.log_device_fault();
        throw;
    }
#if ECV_LAB_PROF
    crumb_wait(state, "stop_recording", scene_timestamp, crumb_parts, crumb_parts);
#endif
    state.wait_submit_if_backpressure(timeline_value);
    state.decode_cost.on_submit(cmdbuffers_to_submit, timeline_value);
    cmdbuffers_to_submit.clear();
    transfer_unsubmitted = false;
    state.frame().rendered_fences.push_back(fence);
    // texture images dropped since the previous submit are freed once this submit completed (texture_memory.h)
    if (timeline_value != 0) {
        state.texture_cache.on_scene_submitted(timeline_value);
        // the ring content written so far is read by this submit (or one before it)
        for (vkutil::HostRingBuffer *ring : host_ring_buffers())
            ring->mark_submitted(timeline_value);
    }

    if (!state.features.enable_memory_mapping && (!pending_visibility.empty() || !pending_buffer_stores.empty())) {
        // no wait thread without memory mapping: wait for this scene and write the entries and the stored bytes right here
#if ECV_LAB_PROF
        const uint64_t prof_wait_t0 = ecv::oracle::prof::on() ? ecv::oracle::prof::now_ns() : 0;
#endif
        const vk::Result wait_result = state.device.waitForFences(fence, VK_TRUE, std::numeric_limits<uint64_t>::max());
#if ECV_LAB_PROF
        if (prof_wait_t0)
            ecv::oracle::prof::g_ctr[ecv::oracle::prof::C_fence_wait_ns].fetch_add(ecv::oracle::prof::now_ns() - prof_wait_t0, std::memory_order_relaxed);
#endif
        if (wait_result == vk::Result::eSuccess) {
            for (auto &resolve : pending_visibility)
                resolve_visibility(mem, *resolve);
            apply_buffer_stores(mem);
        } else {
            for (auto &resolve : pending_visibility)
                resolve->staging.destroy();
        }
        pending_visibility.clear();
        pending_buffer_stores.clear();
    }

    if (state.features.enable_memory_mapping) {
        // send it to the wait queue
        state.request_queue.push(FenceWaitRequest{ fence, timeline_value, adpf::MonotonicNs() });

        for (auto &resolve : pending_visibility)
            state.request_queue.push(VisibilityResolveRequest{ std::move(resolve) });
        pending_visibility.clear();

        {
            // the guest-memory side of the GPU write-backs, behind this submit's fence (the transfers recorded since the last submit
            // first, then this scene's surface): the double buffer forwards its mirror to guest RAM, the zero-copy mapping only tells
            // the write traps (the GPU wrote guest RAM itself)
            for (const BufferSyncRequest &request : pending_buffer_syncs)
                state.request_queue.push(request);
            pending_buffer_syncs.clear();
            if (surface_info && surface_info->need_buffer_sync) {
                if (const auto request = make_buffer_sync_request(*surface_info))
                    state.request_queue.push(*request);
            }
        }

        // U2F10F10F10/SE5M9M9M9 guest write-back is throttled so run it after the notifications
        const bool post_sync_after_notifications = surface_info && surface_info->need_post_surface_sync && (surface_info->format == SCE_GXM_COLOR_BASE_FORMAT_U2F10F10F10 || surface_info->format == SCE_GXM_COLOR_BASE_FORMAT_SE5M9M9M9);

        if (surface_info && surface_info->need_post_surface_sync && !post_sync_after_notifications) {
            state.request_queue.push(PostSurfaceSyncRequest{ make_post_surface_sync(*surface_info) });
        }
        state.surface_cache.tell_arrived();

        if (notif1.address || notif2.address) {
            NotificationRequest request = {
                .notifications = { notif1, notif2 },
            };
            state.request_queue.push(request);
        }

        if (post_sync_after_notifications) {
            state.request_queue.push(PostSurfaceSyncRequest{ make_post_surface_sync(*surface_info) });
        }
    }
}

void VKContext::collect_buffer_stores(MemState &mem) {
    if (draw_store_blocks.empty())
        return;
    uint8_t stages = state.pipeline_cache.pipeline_buffer_stores(current_pipeline);
    if (split_pipeline)
        stages |= state.pipeline_cache.pipeline_buffer_stores(split_pipeline);
    if (stages != 0) {
        for (buffer_store::Block block : draw_store_blocks) {
            if (!(stages & block.stage))
                continue;
            const vkutil::HostRingBuffer &ring = block.stage == buffer_store::Vertex ? vertex_uniform_stream_ring_buffer : fragment_uniform_stream_ring_buffer;
            block.ring_offset += ring.data_offset;
            block.ring_wraps = ring.wrap_count();
            PendingBufferStore pending;
            pending.block = block;
            if (is_valid_addr_range(mem, block.guest_address, block.guest_address + block.size)) {
                const uint8_t *guest = Ptr<uint8_t>(block.guest_address).get(mem);
                pending.before.assign(guest, guest + block.size);
                pending_buffer_stores.push_back(std::move(pending));
            }
        }
    }
    draw_store_blocks.clear();
}

void VKContext::apply_buffer_stores(MemState &mem) {
    std::vector<uint8_t> after;
    for (const PendingBufferStore &pending : pending_buffer_stores) {
        const buffer_store::Block &block = pending.block;
        vkutil::HostRingBuffer &ring = block.stage == buffer_store::Vertex ? vertex_uniform_stream_ring_buffer : fragment_uniform_stream_ring_buffer;
        if (!buffer_store::range_in_buffer(ring.buffer_bytes(), block.ring_offset, block.size)
            || !buffer_store::ring_data_intact(block.ring_wraps, block.ring_offset, block.size, ring.wrap_count(), ring.cursor_bytes())) {
            LOG_WARN_ONCE("A shader store into guest buffer 0x{:08X} was lost: the stream ring buffer was reused before the scene finished", block.guest_address);
            continue;
        }
        after.resize(block.size);
        ring.read_back(block.ring_offset, block.size, after.data());
        for (const buffer_store::Run &run : buffer_store::changed_runs(pending.before.data(), after.data(), block.size)) {
            const Address address = block.guest_address + run.offset;
            if (!is_valid_addr_range(mem, address, address + run.length))
                continue;
            memcpy(Ptr<uint8_t>(address).get(mem), after.data() + run.offset, run.length);
        }
    }
}

void VKContext::submit_between_scenes() {
    if (!between_scenes || !is_recording)
        return;
    const SceGxmNotification nothing{};
    stop_recording(nothing, nothing, true);
}

std::optional<BufferSyncRequest> VKContext::make_buffer_sync_request(const ColorSurfaceCacheInfo &info) {
    if (info.left_on_gpu)
        return BufferSyncRequest{ .location = info.data.address(), .size = static_cast<uint32_t>(info.total_bytes), .left_on_gpu = true };
    const bool partial_sync = info.partial_write_back
        || info.post_sync_x0 != 0 || info.post_sync_y0 != 0
        || info.post_sync_width < info.original_width
        || info.post_sync_height < info.original_height;
    const uint32_t bpp = gxm::bits_per_pixel(info.format) / 8;
    const uint32_t row_stride_bytes = info.stride_bytes;
    const bool padded_rows = !info.need_post_surface_sync && bpp != 0 && info.original_width != 0
        && static_cast<uint64_t>(info.original_width) * bpp < row_stride_bytes;
    // The image-to-buffer copy only writes the texels in each row. The guest's padding bytes can
    // be newer than the mirror and copying them also consumes read bandwidth on uncached memory.
    if (partial_sync || padded_rows) {
        const int32_t x0 = partial_sync ? info.post_sync_x0 : 0;
        const int32_t y0 = partial_sync ? info.post_sync_y0 : 0;
        const uint32_t width = partial_sync ? info.post_sync_width : info.original_width;
        const uint32_t height = partial_sync ? info.post_sync_height : info.original_height;
        const bool rect_in_bounds = bpp != 0 && x0 >= 0 && y0 >= 0
            && static_cast<uint32_t>(x0) <= info.original_width
            && static_cast<uint32_t>(y0) <= info.original_height
            && width <= info.original_width - static_cast<uint32_t>(x0)
            && height <= info.original_height - static_cast<uint32_t>(y0);
        const uint64_t row_bytes64 = static_cast<uint64_t>(width) * bpp;
        const uint64_t column_offset = static_cast<uint64_t>(x0) * bpp;
        const bool row_in_bounds = column_offset <= row_stride_bytes
            && row_bytes64 <= row_stride_bytes - column_offset;
        const uint64_t address_offset = static_cast<uint64_t>(y0) * row_stride_bytes + column_offset;
        const uint64_t address64 = static_cast<uint64_t>(info.data.address()) + address_offset;
        const auto span = rect_in_bounds && row_in_bounds && row_bytes64 <= std::numeric_limits<uint32_t>::max()
            ? surface_sync_rows_span(row_stride_bytes, static_cast<size_t>(row_bytes64), height)
            : std::optional<size_t>{};
        if (span && *span > 0 && *span <= std::numeric_limits<uint32_t>::max()
            && address64 <= std::numeric_limits<Address>::max()) {
            return BufferSyncRequest{
                static_cast<Address>(address64),
                static_cast<uint32_t>(*span),
                row_stride_bytes,
                static_cast<uint32_t>(row_bytes64),
                height };
        }
        LOG_ERROR("Skipping invalid strided surface buffer sync");
        return std::nullopt;
    }
    return BufferSyncRequest{ info.data.address(), static_cast<uint32_t>(info.total_bytes) };
}

void VKContext::enter_macroblock() {
    if (!render_target || !render_target->has_macroblock_sync)
        return;

    // a scissor larger than a macroblock: the draws of this scene are not sorted by macroblocks
    if (scissor.extent.width > render_target->macroblock_width || scissor.extent.height > render_target->macroblock_height)
        ignore_macroblock = true;

    last_macroblock_x = static_cast<uint16_t>(scissor.offset.x / render_target->macroblock_width);
    last_macroblock_y = static_cast<uint16_t>(scissor.offset.y / render_target->macroblock_height);
}

uint32_t VKContext::current_macroblock() const {
    return ignore_macroblock ? SceneWrites::no_block : (static_cast<uint32_t>(last_macroblock_y) << 16 | last_macroblock_x);
}

void VKContext::note_macroblock_draw(const vkutil::sync::IRect &area) {
    if (!render_target->has_macroblock_sync)
        return;

    scene_writes.add(area, current_macroblock());

    vkutil::sync::IRect block{ 0, 0, static_cast<int32_t>(render_target->width), static_cast<int32_t>(render_target->height) };
    if (!ignore_macroblock) {
        block.x0 = last_macroblock_x * render_target->macroblock_width;
        block.y0 = last_macroblock_y * render_target->macroblock_height;
        block.x1 = std::min(block.x1, block.x0 + render_target->macroblock_width);
        block.y1 = std::min(block.y1, block.y0 + render_target->macroblock_height);
    }
    if (current_fb_width != 0) {
        block.x1 = std::min(block.x1, static_cast<int32_t>(current_fb_width));
        block.y1 = std::min(block.y1, static_cast<int32_t>(current_fb_height));
    }
    rendered_rect_x0 = std::min(rendered_rect_x0, block.x0);
    rendered_rect_y0 = std::min(rendered_rect_y0, block.y0);
    rendered_rect_x1 = std::max(rendered_rect_x1, block.x1);
    rendered_rect_y1 = std::max(rendered_rect_y1, block.y1);
}

void VKContext::finish_drawn_macroblocks() {
    if (!in_renderpass)
        return;
#if ECV_ORACLE
    ecv::oracle::gpu::rp_reason("macroblock_change");
#endif
#if ECV_LAB_PROF
    ecv::oracle::prof::pass_reason(ecv::oracle::prof::PR_MACROBLOCK);
#endif
    const SceGxmNotification empty_notification{};
    stop_recording(empty_notification, empty_notification, false);
    start_recording();
    scene_timestamp++;
}

void reset_frame_commands(const vk::Device device, FrameCommands &commands) {
    device.resetCommandPool(commands.prerender_pool);
    device.resetCommandPool(commands.render_pool);
    commands.scene_cursor = 0;
    commands.secondary_cursor = 0;
    commands.split_cursor = 0;
}

void new_frame(VKContext &context) {
    // the command buffers and the fence of a recording belong to the frame it was opened in
    context.submit_between_scenes();
    context.state.surface_cache.sync_owed_surfaces(context, false);

    if (context.state.features.enable_memory_mapping) {
        FrameDoneRequest request = { context.frame_timestamp };
        context.state.request_queue.push(request);

        context.state.surface_cache.clear_surfaces_changed();
    }

    context.frame_timestamp++;
#if ECV_ORACLE
    ecv::oracle::gpu::frame_begin(context.frame_timestamp, context.state.vita_fs_path.c_str());
    {
        // debug A/B: a ~75 ms renderer-thread stall at the frame boundary once per second
        static std::chrono::steady_clock::time_point oracle_next_stall{};
        const auto now = std::chrono::steady_clock::now();
        if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_STALL_FRAME) && now >= oracle_next_stall) {
            oracle_next_stall = now + std::chrono::milliseconds(1050);
            std::this_thread::sleep_for(std::chrono::milliseconds(75));
        }
        // debug A/B: keep the GPU at most one frame behind the renderer
        if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_FRAME_SYNC))
            context.state.general_queue.waitIdle();
        static bool oracle_logged_mapping = false;
        if (!oracle_logged_mapping) {
            oracle_logged_mapping = true;
            __android_log_print(ANDROID_LOG_WARN, "GPUTRACE", "memory mapping enabled=%d method=%d", context.state.features.enable_memory_mapping,
                static_cast<int>(context.state.mapping_method));
        }
    }
#endif
    context.state.buffer_trapping.copies.begin_frame();
    context.state.frame_epoch++;
    context.state.current_frame_idx = context.frame_timestamp % MAX_FRAMES_RENDERING;

    vk::Device device = context.state.device;
    FrameObject &frame = context.state.frame();

    // wait on all fences still present to make sure
    if (!frame.rendered_fences.empty()) {
#if ECV_LAB_PROF
        const ecv::oracle::prof::Timer prof_timer(ecv::oracle::prof::C_fence_wait_ns);
#endif
        // wait for the fences, then reset them

        if (context.state.features.enable_memory_mapping) {
            // this will underflow for the first MAX_FRAMES_RENDERING frames
            // but that's not an issue as frame.rendered_fences will be empty
            uint64_t previous_frame_timestamp = context.frame_timestamp - MAX_FRAMES_RENDERING;

            // the wait is done by the wait thread
            // abort paths (shutdown or fatal GPU error) must release this wait: the wait thread may be gone
#if ECV_LAB_PROF
            ecv::oracle::prof::st::ev(ecv::oracle::prof::st::RT_NEWFRAME_BEGIN, context.frame_timestamp, context.last_frame_waited);
#endif
            std::unique_lock<std::mutex> lock(context.new_frame_mutex);
            const auto frame_done_or_abort = [&]() {
                return context.last_frame_waited >= previous_frame_timestamp
                    || context.state.request_queue.is_aborted()
                    || context.state.render_abort.load(std::memory_order_relaxed);
            };
            // the bounded wait also covers an abort flag set without a notification
            while (!context.new_frame_condv.wait_for(lock, std::chrono::milliseconds(50), frame_done_or_abort)) {
            }
#if ECV_LAB_PROF
            ecv::oracle::prof::st::ev(ecv::oracle::prof::st::RT_NEWFRAME_END, context.frame_timestamp, context.last_frame_waited);
#endif
            if (context.last_frame_waited < previous_frame_timestamp) {
                // aborted before the GPU finished: leave the fences/pools alone, the session is stopping
                return;
            }
        } else {
            // bounded wait so shutdown or a fatal error is noticed; device loss throws and is
            // handled by the render thread
            vk::Result result;
            do {
                result = device.waitForFences(frame.rendered_fences, VK_TRUE, 100'000'000ULL);
                if (result == vk::Result::eTimeout && context.state.render_abort.load(std::memory_order_relaxed))
                    return;
            } while (result == vk::Result::eTimeout);
            if (result != vk::Result::eSuccess) {
                LOG_ERROR("Could not wait for fences: {}", vk::to_string(result));
                context.state.signal_fatal_error("waitForFences failed: " + vk::to_string(result));
                return;
            }
        }

        // timeline tracking: the semaphore value can be reached a moment before the same submit's fence is signalled, and a fence must be
        // signalled before it is reset. Bounded like the waits above.
        if (context.state.submit_timeline) {
            vk::Result fence_result;
            do {
                fence_result = device.waitForFences(frame.rendered_fences, VK_TRUE, 100'000'000ULL);
                if (fence_result == vk::Result::eTimeout && context.state.render_abort.load(std::memory_order_relaxed))
                    return;
            } while (fence_result == vk::Result::eTimeout);
            frame.rendered_timeline_value = 0;
        }
        // reset the fences in both case (the wait thread does not do that as they can still be used)
        device.resetFences(frame.rendered_fences);
        frame.rendered_fences.clear();
    }

    // the GPU is done with everything that was recorded for this frame slot
    FrameCommands &commands = frame;
    commands = context.state.frame_commands.exchange(std::move(commands));

    // set the position in the used descriptor queue back to the beginning
    for (int i = 0; i < 16; i++) {
        frame.vert_descriptors[i].begin_round();
        frame.frag_descriptors[i].begin_round();
    }
    frame.color_descriptor.descriptors_idx = 0;
    msaa::begin_frame(context.state, static_cast<int>(&frame - context.state.frames.data()));

    // deferred destruction of the objects
    frame.destroy_queue.destroy_objects();
    // texture images whose last submit completed (bounded per call: no destruction hitch)
    context.state.texture_cache.collect_retired();
    context.state.texture_cache.log_memory_state();

    context.last_vert_texture_count = ~0;
    context.last_frag_texture_count = ~0;

    frame.pool_epoch = context.state.frame_epoch;
}

void submit_recorded_transfers(VKState &state) {
    if (state.context == nullptr)
        return;
    VKContext &context = *static_cast<VKContext *>(state.context);
    state.surface_cache.submit_recorded_transfers(context);
}

void submit_everything_recorded(VKState &state) {
    submit_recorded_transfers(state);
    if (state.context != nullptr)
        state.surface_cache.sync_owed_surfaces(*static_cast<VKContext *>(state.context), true);
}

void signal_sync_object(VKState &state, SceGxmSyncObject *sync_object, uint32_t timestamp) {
    assert(state.features.enable_memory_mapping);

    SyncSignalRequest request{
        .sync = sync_object,
        .timestamp = timestamp
    };
    state.request_queue.push(request);
}

} // namespace renderer::vulkan
