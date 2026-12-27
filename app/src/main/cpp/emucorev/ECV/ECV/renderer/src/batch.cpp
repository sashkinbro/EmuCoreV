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

#include <array>
#include <cpu/functions.h>
#include <renderer/commands.h>
#include <renderer/driver_functions.h>
#include <renderer/functions.h>
#include <renderer/pipeline_prewarm.h>
#include <renderer/state.h>
#include <renderer/types.h>
#include <renderer/shaders.h>

#include <renderer/vulkan/functions.h>
#include <renderer/vulkan/types.h>

#include <config/state.h>
#include <display/state.h>
#include <gxm/functions.h>
#include <gxm/state.h>
#include <functional>
#include <overlay/display_manager.h>
#include <overlay/shader_precompile_progress.h>
#include <util/frame_pacing.h>
#include <renderer/android_adpf.h>
#include <util/log.h>
#if ECV_ORACLE && defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

#if ECV_ORACLE
#include <ecv_frame_capture.h> // oracle: GXM frame capture (debug builds only)
#include <ecv_lab.h> // oracle: lab launch perf hooks (debug builds only)
#include <ecv_read_watch.h> // oracle: guest memory read/write watch (debug builds only)
#endif
#if ECV_LAB_PROF
#include <cstring>
#include <ecv_prof.h> // lab recorder: per-frame work counters / provenance (debug builds and the host replay only)
#endif

#include <exception>
#include <memory>
#include <string>
#include <thread>

#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#endif

struct FeatureState;

namespace renderer {
Command *generic_command_allocate() {
    return new Command;
}

void generic_command_free(Command *cmd) {
    delete cmd;
}

void complete_command(State &state, CommandHelper &helper, const int code) {
    if (helper.cmd->completion_id) {
        complete_finish_command(state, helper.cmd->completion_id, code);
        return;
    }
    auto lock = std::unique_lock(state.command_finish_one_mutex);
    helper.complete(code);
    state.command_finish_one.notify_all();
}

bool is_cmd_ready(MemState &mem, CommandList &command_list) {
    // we check if the cmd starts with a WaitSyncObject and if this is the case if it is ready
    if (!command_list.first || command_list.first->opcode != CommandOpcode::WaitSyncObject)
        return true;

    SceGxmSyncObject *sync = reinterpret_cast<Ptr<SceGxmSyncObject> *>(&command_list.first->data[0])->get(mem);
    const uint32_t timestamp = *reinterpret_cast<uint32_t *>(&command_list.first->data[sizeof(uint32_t)]);

    return sync->timestamp_current >= timestamp;
}

/// The scene behind the wait at the start of the list draws into a picture nobody looks at any more (free_picture.h).
static bool waits_for_free_picture(const renderer::State &state, const CommandList &command_list) {
    if (!state.picture_is_free || !command_list.first || command_list.first == command_list.last)
        return false;
    Command *scene = command_list.first->next;
    if (scene && scene->opcode == CommandOpcode::SceneDepthStencilLoad && scene != command_list.last)
        scene = scene->next;
    if (!scene || scene->opcode != CommandOpcode::SetContext)
        return false; // a transfer writes the memory itself
    CommandHelper helper(scene);
    helper.pop<RenderTarget *>();
    const auto *color_surface = helper.pop<SceGxmColorSurface *>();
    return color_surface && !color_surface->disabled && state.picture_is_free(color_surface->data.address());
}

static bool can_go_on(const renderer::State &state, MemState &mem, CommandList &command_list) {
    return is_cmd_ready(mem, command_list) || waits_for_free_picture(state, command_list);
}

static renderer::SyncWaitResult wait_cmd(MemState &mem, CommandList &command_list) {
    // we assume here that the cmd starts with a WaitSyncObject

    SceGxmSyncObject *sync = reinterpret_cast<Ptr<SceGxmSyncObject> *>(&command_list.first->data[0])->get(mem);
    const uint32_t timestamp = *reinterpret_cast<uint32_t *>(&command_list.first->data[sizeof(uint32_t)]);

    // wait 500 micro seconds and then return in case should_display is set to true
    return renderer::wishlist(sync, timestamp, 500);
}

bool process_batch_until_wait(renderer::State &state, const FeatureState &features, MemState &mem, Config &config, CommandList &command_list) {
    using CommandHandlerFunc = decltype(cmd_handle_set_context);

    const static std::map<CommandOpcode, CommandHandlerFunc *> handlers = {
        { CommandOpcode::SetContext, cmd_handle_set_context },
        { CommandOpcode::SyncSurfaceData, cmd_handle_sync_surface_data },
        { CommandOpcode::MidSceneFlush, cmd_handle_mid_scene_flush },
        { CommandOpcode::RingSegmentEnd, cmd_handle_ring_segment_end },
        { CommandOpcode::SceneDepthStencilLoad, cmd_handle_scene_depth_stencil_load },
        { CommandOpcode::CreateContext, cmd_handle_create_context },
        { CommandOpcode::CreateRenderTarget, cmd_handle_create_render_target },
        { CommandOpcode::MemoryMap, cmd_handle_memory_map },
        { CommandOpcode::MemoryUnmap, cmd_handle_memory_unmap },
        { CommandOpcode::MemoryUnmapFlush, cmd_handle_memory_unmap_flush },
        { CommandOpcode::Draw, cmd_handle_draw },
        { CommandOpcode::TransferCopy, cmd_handle_transfer_copy },
        { CommandOpcode::TransferDownscale, cmd_handle_transfer_downscale },
        { CommandOpcode::TransferFill, cmd_handle_transfer_fill },
        { CommandOpcode::Nop, cmd_handle_nop },
        { CommandOpcode::SetState, cmd_handle_set_state },
        { CommandOpcode::SignalSyncObject, cmd_handle_signal_sync_object },
        { CommandOpcode::WaitSyncObject, cmd_handle_wait_sync_object },
        { CommandOpcode::SignalNotification, cmd_handle_notification },
        { CommandOpcode::SetScreenFilter, cmd_handle_set_screen_filter },
        { CommandOpcode::NewFrame, cmd_new_frame },
        { CommandOpcode::DestroyRenderTarget, cmd_handle_destroy_render_target },
        { CommandOpcode::DestroyContext, cmd_handle_destroy_context }
    };

    if (command_list.context)
        state.context = command_list.context;

    Command *cmd = command_list.first;
    if (auto *vk_ctx = dynamic_cast<vulkan::VKContext *>(command_list.context); vk_ctx && cmd && cmd->opcode != CommandOpcode::SetContext)
        vulkan::precompile_scene_pipelines(*vk_ctx, cmd, command_list.last, mem);

    // Take a batch, and execute it. Hope it's not too large
    do {
        if (cmd == nullptr) {
            break;
        }

        static const std::array<CommandHandlerFunc *, 32> handler_table = [&]() {
            std::array<CommandHandlerFunc *, 32> table{};
            for (const auto &[op, fn] : handlers)
                if (static_cast<size_t>(op) < table.size())
                    table[static_cast<size_t>(op)] = fn;
            return table;
        }();

        // A display callback may fulfill this sync after the renderer is
        // frozen. Keep the exact remaining chain instead of blocking the host
        // stack inside wishlist; already executed commands stay consumed.
        bool nothing_to_wait_for = false;
        if (cmd->opcode == CommandOpcode::WaitSyncObject) {
            CommandList remaining{cmd, command_list.last, command_list.context};
            if (!is_cmd_ready(mem, remaining)) {
                if (!waits_for_free_picture(state, remaining))
                    return false;
                nothing_to_wait_for = true;
            }
        }
        const size_t op_index = static_cast<size_t>(cmd->opcode);
        CommandHandlerFunc *handler_fn = op_index < handler_table.size() ? handler_table[op_index] : nullptr;
        if (!handler_fn) {
            LOG_ERROR("Unimplemented command opcode {}", static_cast<int>(cmd->opcode));
        } else {
            CommandHelper helper(cmd);
#if ECV_ORACLE
            ecv::oracle::fcap::before_command(state, mem, command_list, *cmd);
#endif
#if ECV_LAB_PROF
            namespace prof = ecv::oracle::prof;
            const uint64_t prof_t0 = prof::on() ? prof::now_ns() : 0;
            prof::Counter prof_group = prof::C_cmd_ns_other;
            if (prof_t0) {
                switch (cmd->opcode) {
                case CommandOpcode::Draw: prof_group = prof::C_cmd_ns_draw; break;
                case CommandOpcode::SetState: {
                    uint16_t state_id = 0;
                    std::memcpy(&state_id, cmd->data, sizeof(state_id));
                    prof_group = state_id == static_cast<uint16_t>(GXMState::Texture) ? prof::C_cmd_ns_texture : prof::C_cmd_ns_state;
                    break;
                }
                case CommandOpcode::CreateContext:
                case CommandOpcode::CreateRenderTarget:
                case CommandOpcode::SetContext: prof_group = prof::C_cmd_ns_context; break;
                case CommandOpcode::TransferCopy:
                case CommandOpcode::TransferDownscale:
                case CommandOpcode::TransferFill: prof_group = prof::C_cmd_ns_transfer; break;
                case CommandOpcode::SyncSurfaceData:
                case CommandOpcode::MidSceneFlush:
                case CommandOpcode::SignalSyncObject:
                case CommandOpcode::WaitSyncObject:
                case CommandOpcode::SignalNotification: prof_group = prof::C_cmd_ns_sync; break;
                default: break;
                }
            }
#endif
            if (cmd->opcode != CommandOpcode::Draw && cmd->opcode != CommandOpcode::SetState)
                ++state.other_commands;
            const bool begins_scene = cmd->opcode == CommandOpcode::SetContext && cmd != command_list.last && cmd->next;
            if (begins_scene) {
                if (auto *vk_ctx = dynamic_cast<vulkan::VKContext *>(command_list.context)) {
                    vk_ctx->scene_ahead_first = cmd->next;
                    vk_ctx->scene_ahead_last = command_list.last;
                }
            }
            if (!nothing_to_wait_for)
                handler_fn(state, mem, config, helper, features, command_list.context);
            if (begins_scene) {
                if (auto *vk_ctx = dynamic_cast<vulkan::VKContext *>(command_list.context))
                    vulkan::precompile_scene_pipelines(*vk_ctx, cmd->next, command_list.last, mem);
            }
#if ECV_LAB_PROF
            if (prof_t0) {
                prof::g_ctr[prof_group].fetch_add(prof::now_ns() - prof_t0, std::memory_order_relaxed);
                prof::count(prof::C_commands);
            }
#endif
#if ECV_ORACLE
            ecv::oracle::fcap::after_command(state, mem, command_list, *cmd);
#endif
        }

        state.progress_counter.store(state.progress_counter.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);

        Command *last_cmd = cmd;
        cmd = cmd == command_list.last ? nullptr : cmd->next;
        command_list.first = cmd;

        if (command_list.context) {
            command_list.context->free_func(last_cmd);
        } else {
            generic_command_free(last_cmd);
        }
    } while (true);
    command_list.last = nullptr;
    return true;
}

bool process_batches(renderer::State &state, const FeatureState &features, MemState &mem, Config &config, int64_t max_wait_ms) {
    auto max_time = duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count() + max_wait_ms;

    state.fetch_asked_pictures();
    while (!state.should_display) {
        state.fetch_asked_pictures();
        if (state.shell_suspended.load(std::memory_order_relaxed))
            return false;
        if (state.render_abort.load(std::memory_order_relaxed))
            return false;

        // something on top of the picture changed and the game shows nothing
        if (state.repeat_pace.due(std::chrono::steady_clock::now()))
            return true;

        // Wait up to 1 ms for a batch. A new batch, request_display() and request_repeat() end the wait early.
#if ECV_LAB_PROF
        const uint64_t prof_wait_t0 = !state.active_batch && ecv::oracle::prof::on() ? ecv::oracle::prof::now_ns() : 0;
#endif
        auto cmd_list = state.active_batch ? std::make_unique<CommandList>(*state.active_batch)
                                           : state.command_buffer_queue.top(1000);
#if ECV_LAB_PROF
        if (prof_wait_t0)
            ecv::oracle::prof::g_ctr[ecv::oracle::prof::C_batch_wait_ns].fetch_add(ecv::oracle::prof::now_ns() - prof_wait_t0, std::memory_order_relaxed);
#endif

#if ECV_LAB_PROF
        static thread_local bool st_waiting = false;
        if (cmd_list && !st_waiting && !can_go_on(state, mem, *cmd_list)) {
            st_waiting = true;
            ecv::oracle::prof::st::ev(ecv::oracle::prof::st::RT_WAITSYNC_BEGIN, reinterpret_cast<Ptr<SceGxmSyncObject> *>(&cmd_list->first->data[0])->address(),
                *reinterpret_cast<uint32_t *>(&cmd_list->first->data[sizeof(uint32_t)]));
        }
#endif
        if (!cmd_list || !can_go_on(state, mem, *cmd_list)) {
            // beginning of the game or homebrew not using gxm
            if (state.context == nullptr)
                return true;

            renderer::SyncWaitResult wait_result = renderer::SyncWaitResult::TimedOut;
            if (cmd_list)
                wait_result = wait_cmd(mem, *cmd_list);
            if (!cmd_list || wait_result != renderer::SyncWaitResult::Ready) {
                if (wait_result == renderer::SyncWaitResult::Shutdown)
                    return false;

                if (state.repeat_pace.due(std::chrono::steady_clock::now()))
                    return true;

                auto curr_time = duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                if (curr_time >= max_time)
                    // display a frame even though the game is not diplaying anything
                    return true;

                // this mean the command is still not ready, check if we can display it again
                continue;
            }
        }

#if ECV_LAB_PROF
        if (st_waiting) {
            st_waiting = false;
            ecv::oracle::prof::st::ev(ecv::oracle::prof::st::RT_WAITSYNC_END);
        }
#endif
        if (!state.active_batch) {
            state.command_buffer_queue.pop();
            state.active_batch = *cmd_list;
        }
        // The rest of the batch waits for the game. The render loop passes its boundary (a save state may wait for it) and comes back;
        // the picture on the screen is the same, showing it again would only cost the GPU a full copy and a place in the screen's queue.
        if (!process_batch_until_wait(state, features, mem, config, *state.active_batch))
            return state.should_display;
        state.active_batch.reset();
    }
    return true;
}

void reset_command_list(CommandList &command_list) {
    command_list.first = nullptr;
    command_list.last = nullptr;
}

static void render_loop_body(renderer::State &state, DisplayState &display, GxmState &gxm, MemState &mem, Config &config) {
    if (state.precompile_requested) {
        auto progress_overlay = state.overlay_manager
            ? state.overlay_manager->create<overlay::shader_precompile_progress>()
            : std::shared_ptr<overlay::shader_precompile_progress>();

        if (progress_overlay && !state.precompile_bg_path.empty()) {
            auto bg = std::make_unique<overlay::image_info>(state.precompile_bg_path);
            if (bg->get_data())
                progress_overlay->set_background_image(std::move(bg));
        }

        const int shaders = static_cast<int>(state.precompile_queue.size());
        PreparationProgress progress(shaders, state.precompile_pipelines);
        const int total = progress.total();
        state.precompile_total = total;
        auto last_overlay_present = std::chrono::steady_clock::now() - std::chrono::milliseconds(50);

        for (int i = 0; i < shaders && !state.render_abort.load(std::memory_order_relaxed); ++i) {
            if (!state.set_current())
                break;

            state.precompile_shader(state.precompile_queue[i]);
            const int done = progress.update(i + 1, prewarm_outstanding(state));
            state.precompile_progress = done;

            if (progress_overlay) {
                const auto now = std::chrono::steady_clock::now();
                if (done == total || now - last_overlay_present >= std::chrono::milliseconds(50)) {
                    progress_overlay->set_progress(done, total);
                    state.render_frame(display, gxm, mem);
                    state.swap_window();
                    last_overlay_present = now;
                }
            }
        }

        // The prewarm threads make the pipelines; nobody waits longer than for the ones on their way. With a cache the driver still
        // accepts that is a moment, and no progress is shown for it.
        const auto pipelines_since = std::chrono::steady_clock::now();
        while (!state.render_abort.load(std::memory_order_relaxed)) {
            const int done = progress.update(shaders, prewarm_outstanding(state));
            state.precompile_progress = done;
            if (done >= total)
                break;
            const auto now = std::chrono::steady_clock::now();
            if (progress_overlay && now - pipelines_since >= std::chrono::milliseconds(300) && now - last_overlay_present >= std::chrono::milliseconds(50)) {
                if (!state.set_current())
                    break;
                progress_overlay->set_progress(done, total);
                state.render_frame(display, gxm, mem);
                state.swap_window();
                last_overlay_present = now;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }

        state.precompile_queue.clear();
        shader_cache_end_warmup(state);
        log_shader_cache_summary("pre-warm done");

        if (progress_overlay) {
            if (!state.set_current()) {
                state.done_current();
                return;
            }
            progress_overlay->set_background_only();
            state.render_frame(display, gxm, mem);
            state.swap_window();
        }

        state.precompile_complete.store(true, std::memory_order_release);
    }

    if (!state.precompile_requested
        && state.overlay_manager
        && !state.precompile_bg_path.empty()) {
        auto loading = state.overlay_manager->create<overlay::shader_precompile_progress>();
        if (loading) {
            if (!state.set_current()) {
                state.done_current();
                return;
            }
            auto bg = std::make_unique<overlay::image_info>(state.precompile_bg_path);
            if (bg->get_data())
                loading->set_background_image(std::move(bg));
            loading->set_background_only();
            state.render_frame(display, gxm, mem);
            state.swap_window();
        }
    }
    auto next_presentation = std::chrono::steady_clock::now();
    int previous_frame_limit = 0;
    bool pause_seen = false;
    // ADPF hint session for the render thread and the busiest guest threads; closed while paused.
    adpf::RenderLoopHint performance_hint;
#if ECV_ORACLE
    bool uncapped_presented_once = false;
    auto next_uncapped_present = std::chrono::steady_clock::now();
#endif
#ifndef NDEBUG
    // debug builds only: present-to-present interval histogram, logged every 5 s (ECVPACE)
    frame_pacing::IntervalHistogram present_histogram;
    auto last_present = std::chrono::steady_clock::time_point{};
    auto present_histogram_start = std::chrono::steady_clock::now();
#endif
    while (!state.render_abort.load(std::memory_order_relaxed)) {
        {
            std::unique_lock lock(state.shell_suspend_mutex);
            state.shell_suspend_changed.wait(lock, [&] {
                return state.render_abort.load(std::memory_order_relaxed)
                    || !state.shell_suspended.load(std::memory_order_relaxed);
            });
        }
        state.snapshot_gate.boundary(true);
        if (state.render_abort.load(std::memory_order_relaxed))
            break;
#ifdef TRACY_ENABLE
        ZoneScopedN("Game rendering");
#endif
        if (!state.set_current())
            break;

        // between batches, with the backend context current
        state.service_render_thread_task();
        pause_seen = state.paused.load(std::memory_order_relaxed) && (pause_seen || state.game_paused());
#if ECV_ORACLE
        ecv::oracle::fcap::poll();
#endif
#if ECV_LAB_PROF
        ecv::oracle::prof::poll();
#endif

        const bool show_picture = process_batches(state, state.features, mem, config, 500);

        if (state.shell_suspended.load(std::memory_order_relaxed)) {
            performance_hint.Pause();
            continue;
        }

        if (state.render_abort.load(std::memory_order_relaxed))
            break;
        if (!show_picture)
            continue;

        if (state.overlay_manager) {
            auto precompile = state.overlay_manager->get<overlay::shader_precompile_progress>();
            if (precompile) {
                DisplayFrameInfo peek;
                {
                    std::lock_guard<std::mutex> guard(display.display_info_mutex);
                    peek = display.next_rendered_frame;
                }
                if (peek.base) {
                    state.overlay_manager->remove<overlay::shader_precompile_progress>();
                }
            }
        }

        int frame_limit = state.frame_limit.load(std::memory_order_relaxed);
#if ECV_ORACLE
        const bool lab_uncapped = ecv::oracle::lab::uncapped_mode();
        if (lab_uncapped)
            frame_limit = 0;
#endif
        const auto now = std::chrono::steady_clock::now();
        if (frame_limit != previous_frame_limit) {
            previous_frame_limit = frame_limit;
            next_presentation = now;
        }
        bool should_present = frame_limit <= 0 || now >= next_presentation;
        state.repeat_pace.showing(now, state.should_display.load(std::memory_order_relaxed));
#if ECV_ORACLE
        if (lab_uncapped && state.is_present_blocking()) {
            // SurfaceFlinger FIFO blocks at panel refresh when every guest flip presents; throttle display presents to ~30 Hz
            // while letting every guest frame execute and count toward uncapped performance telemetry.
            should_present = !uncapped_presented_once || now >= next_uncapped_present;
            if (should_present) {
                uncapped_presented_once = true;
                next_uncapped_present = now + std::chrono::milliseconds(33);
            }
        }
#endif
        if (should_present) {
#if ECV_LAB_PROF
            {
                const ecv::oracle::prof::Timer prof_timer(ecv::oracle::prof::C_render_frame_ns);
                state.render_frame(display, gxm, mem);
            }
            {
                const ecv::oracle::prof::Timer prof_timer(ecv::oracle::prof::C_present_ns);
                state.swap_window();
            }
#else
            state.render_frame(display, gxm, mem);
            state.swap_window();
#endif
#ifndef NDEBUG
            {
                const auto presented = std::chrono::steady_clock::now();
                if (last_present != std::chrono::steady_clock::time_point{})
                    present_histogram.add(std::chrono::duration<double, std::milli>(presented - last_present).count());
                last_present = presented;
                if (presented - present_histogram_start >= std::chrono::seconds(5)) {
                    LOG_INFO("ECVPACE present {}", present_histogram.format());
                    present_histogram.clear();
                    present_histogram_start = presented;
                }
            }
#endif
#if ECV_ORACLE
            ecv::oracle::lab::frame_presented();
#endif
            state.repeat_pace.shown(std::chrono::steady_clock::now());
            state.presented_frames.fetch_add(1, std::memory_order_relaxed);
            if (frame_limit > 0) {
                const auto interval = std::chrono::nanoseconds(1'000'000'000LL / frame_limit);
                next_presentation += interval;
                if (next_presentation + interval < now)
                    next_presentation = now + interval;
            }
        } else {
            // Consume this Vita display tick without presenting it. This limits
            // output FPS without changing emulated vblank timing or game speed.
            state.should_display = false;
#if ECV_ORACLE
            if (lab_uncapped && uncapped_presented_once)
                ecv::oracle::lab::frame_presented();
#endif
        }
        const int64_t gpu_busy_ns = state.gpu_busy.Take();
#if ECV_ORACLE
        ecv::oracle::lab::gpu_time(gpu_busy_ns);
#endif
        if (state.android_menu_paused.load(std::memory_order_relaxed))
            performance_hint.Pause();
        else
            performance_hint.Frame(adpf::MonotonicNs(), adpf::TargetFrameNs(display.refresh_hz, frame_limit, display.flip_pace.vblanks()), gpu_busy_ns);
#if ECV_ORACLE
        ecv::oracle::fcap::frame_end(state, display, mem);
        ecv::oracle::rw::on_render_frame();
#endif
#if ECV_LAB_PROF
        if (ecv::oracle::prof::armed_or_recording()) {
            uint32_t prof_displayed = 0;
            {
                std::lock_guard<std::mutex> guard(display.display_info_mutex);
                prof_displayed = display.next_rendered_frame.base.address();
            }
            bool prof_presented = should_present;
#if ECV_ORACLE
            if (lab_uncapped && uncapped_presented_once)
                prof_presented = true;
#endif
            ecv::oracle::prof::frame_end(prof_displayed, prof_presented);
        }
#endif

#ifdef TRACY_ENABLE
        FrameMark;
#endif
    }

    performance_hint.Pause();
    state.done_current();
}

// Backend calls (vk::DeviceLostError, ...) throw. An exception escaping a std::thread is std::terminate,
// so contain it here, report it once and wind the session down like a shutdown.
static void render_loop(renderer::State &state, DisplayState &display, GxmState &gxm, MemState &mem, Config &config) {
    std::string error;
    bool device_lost = false;
    try {
        render_loop_body(state, display, gxm, mem, config);
        return;
    } catch (const vk::DeviceLostError &e) {
        device_lost = true;
        error = std::string("render thread: ") + e.what();
    } catch (const std::exception &e) {
        error = std::string("render thread: ") + e.what();
    } catch (...) {
        error = "render thread: unknown exception";
    }

    state.signal_fatal_error(error, device_lost);
    try {
        state.done_current();
    } catch (...) {
    }
}

void start_render_thread(State &state, DisplayState &display, GxmState &gxm, MemState &mem, Config &config) {
    state.snapshot_gate.reset();
#if ECV_ORACLE
    ecv::oracle::fcap::bind(state, display, mem, config);
#endif
    state.render_abort = false;
    state.fatal_error_raised = false;
    state.device_lost = false;
    {
        const std::lock_guard<std::mutex> lock(state.fatal_error_mutex);
        state.fatal_error_message.clear();
    }
    state.fatal_abort_hook = [&display, &gxm]() {
        display.abort = true;
        gxm.display_queue.abort();
        gxm::invalidate_sync_objects(gxm);
    };
    state.free_picture = {};
    state.picture_is_free = [&state, &display](const Address target) {
#if ECV_ORACLE && defined(__ANDROID__)
        // lab: `setprop debug.ecv.ahead 0` always waits for the display queue, `2` never, otherwise only a game that is late does not wait
        static int calls = 0, lab_way = 1;
        if (calls++ % 64 == 0) {
            char text[PROP_VALUE_MAX] = {};
            lab_way = __system_property_get("debug.ecv.ahead", text) > 0 ? text[0] - '0' : 1;
        }
        if (lab_way == 0)
            return false;
        const bool late = lab_way == 2 || display.late_flips.late();
#else
        const bool late = display.late_flips.late();
#endif
        if (!late)
            return false;
        const std::lock_guard<std::mutex> guard(display.display_info_mutex);
        return state.free_picture.is_free(target, display.next_rendered_frame.base.address());
    };
    state.frame_read_hook = [&gxm]() {
        gxm.unread_frames.done();
        gxm.display_queue.notify_changes();
    };
    state.render_thread = std::make_unique<std::thread>(render_loop, std::ref(state), std::ref(display), std::ref(gxm), std::ref(mem), std::ref(config));
}

void discard_pending_batches(State &state) {
    const auto discard = [](CommandList list) {
        auto *command = list.first;
        while (command) {
            auto *next = command == list.last ? nullptr : command->next;
            if (!(command->flags & Command::FLAG_NO_FREE)) {
                destroy_command_payload(*command);
                if (list.context) list.context->free_func(command); else generic_command_free(command);
            }
            command = next;
        }
    };
    if (state.active_batch) discard(*state.active_batch);
    state.active_batch.reset();
    for (const auto &batch : state.command_buffer_queue.snapshot_items()) discard(batch);
    state.command_buffer_queue.reset();
    for (const auto &batch : state.snapshot_pending_batches) discard(batch);
    state.snapshot_pending_batches.clear();
}

void stop_render_thread(State &state) {
    state.restore_presentation.cancel();
    abort_finish_operations(state);
    state.render_abort = true;
    state.set_shell_suspended(false);
    state.snapshot_gate.stop();
    state.command_buffer_queue.abort();
    // guest threads blocked in notification / finish waits must see render_abort
    state.wake_all_waiters();
    if (state.render_thread && state.render_thread->joinable())
        state.render_thread->join();
    state.render_thread.reset();
    state.fatal_abort_hook = nullptr;
    state.frame_read_hook = nullptr;
    state.picture_is_free = nullptr;
    discard_pending_batches(state);
}

} // namespace renderer
