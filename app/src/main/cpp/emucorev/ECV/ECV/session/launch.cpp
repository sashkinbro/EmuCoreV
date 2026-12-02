// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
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

#include "session.h"
#include <util/host_clock.h>

#include "ime_control.h"
#include "touch_commands.h"
#include "virtual_pad.h"

#include <app/functions.h>
#include <audio/state.h>
#include <config/settings.h>
#include <ctrl/functions.h>
#include <dialog/state.h>
#include <emucorev/live_resolution.h>
#include <emucorev/savestate/operation_mutex.h>
#include <emucorev/savestate/savestate.h>
#include <emucorev/savestate/session_pause.h>
#include <ime/functions.h>
#include <hostio/hostio.h>
#include <ime/keyboard.h>
#include <interface.h>
#include <io/state.h>
#include <motion/event_handler.h>
#include <motion/functions.h>
#include <native_library_runtime.h>
#include <renderer/functions.h>
#include <renderer/state.h>
#include <renderer/vulkan/screen_renderer.h>
#include <touch/functions.h>
#include <util/log.h>
#include <util/string_utils.h>

#if ECV_ORACLE
#include <ecv_lab.h> // oracle: lab launch hooks (debug builds only)
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <optional>
#include <utility>

namespace {

void reset_session_audio(EmuEnvState &emuenv) {
    if (!emuenv.audio.adapter)
        return;

    LOG_DEBUG("Resetting the audio backend after the session shutdown");
    const std::lock_guard lock(emuenv.audio.mutex);
    emuenv.audio.adapter.reset();
}

// Android key codes of the keys that edit the guest's text field.
constexpr int android_key_enter = 66;
constexpr int android_key_del = 67;
constexpr int android_key_dpad_left = 21;
constexpr int android_key_dpad_right = 22;
constexpr int android_key_escape = 111;
constexpr int android_key_numpad_enter = 160;

bool handle_ime_keydown(EmuEnvState &emuenv, int android_key) {
    if (!is_any_ime_active(emuenv))
        return false;

    auto &ime = emuenv.ime;

    switch (android_key) {
    case android_key_del: {
        {
            std::lock_guard<std::mutex> lock(ime.mutex);
            ime_backspace(ime);
        }
        ime::notify_ime_state_changed();
        return true;
    }

    case android_key_enter:
    case android_key_numpad_enter:
        if (is_ime_dialog_active(emuenv)) {
            submit_current_ime(emuenv, false);
            ime::set_keyboard_active(false);
        } else {
            // Hardware Enter is an editor action. Android Done separately
            // finishes the keyboard through the keyboard completion event.
            submit_current_ime(emuenv, false);
        }
        return true;

    case android_key_escape:
        if (dismiss_current_ime(emuenv))
            ime::set_keyboard_active(false);
        return true;

    case android_key_dpad_left: {
        {
            std::lock_guard<std::mutex> lock(ime.mutex);
            ime_cursor_left(ime);
        }
        ime::notify_ime_state_changed();
        return true;
    }

    case android_key_dpad_right: {
        {
            std::lock_guard<std::mutex> lock(ime.mutex);
            ime_cursor_right(ime);
        }
        ime::notify_ime_state_changed();
        return true;
    }

    default:
        return false;
    }
}

void handle_ime_text_editing(EmuEnvState &emuenv, const char *text) {
    if (!is_any_ime_active(emuenv))
        return;

    {
        std::lock_guard<std::mutex> lock(emuenv.ime.mutex);
        ime_set_preedit(emuenv.ime, string_utils::utf8_to_utf16(text ? text : ""));
    }
    ime::notify_ime_state_changed();
}

void handle_ime_text_input(EmuEnvState &emuenv, const char *text) {
    if (!is_any_ime_active(emuenv) || !text || text[0] == '\0')
        return;

    std::string filtered_text;
    filtered_text.reserve(std::strlen(text));
    bool multiline;
    {
        std::lock_guard<std::recursive_mutex> dialog_lock(emuenv.common_dialog.mutex);
        std::lock_guard<std::mutex> ime_lock(emuenv.ime.mutex);
        multiline = is_ime_dialog_active(emuenv) ? emuenv.common_dialog.ime.multiline
            : (emuenv.ime.param.option & SCE_IME_OPTION_MULTILINE) != 0;
    }
    for (const char *ch = text; *ch != '\0'; ++ch) {
        if (*ch != '\r' && (*ch != '\n' || multiline))
            filtered_text.push_back(*ch);
    }

    if (filtered_text.empty())
        return;

    {
        std::lock_guard<std::mutex> lock(emuenv.ime.mutex);
        ime_commit_text(emuenv.ime, string_utils::utf8_to_utf16(filtered_text));
    }
    ime::notify_ime_state_changed();
}

// The shell's SurfaceView as the renderer's window.
class HostFrameHost final : public renderer::FrameHost {
public:
    renderer::DisplayHandle handle() const override {
        return renderer::AndroidDisplayHandle{ hostio::window_acquire() };
    }

    int drawable_width() const override {
        if (!renderer::vulkan::has_android_surface())
            return 0;
        return hostio::window_width();
    }

    int drawable_height() const override {
        if (!renderer::vulkan::has_android_surface())
            return 0;
        return hostio::window_height();
    }

    std::vector<std::string> font_dirs() const override {
        return { "/system/fonts/" };
    }
};

} // namespace

namespace ecv {

int Session::run(const LaunchArgs &args, SessionHost &host) {
    const std::string &title_id = args.title_id;
    std::string load_state_path = args.load_state_path;

    if (title_id.empty()) {
        LOG_ERROR("No title ID provided");
        return -1;
    }

    auto *emuenv = emuenv_.get();
    auto *session_controller = controller_.get();
    if (!emuenv) {
        LOG_ERROR("Emulator not initialized");
        return -1;
    }
    if (!session_controller) {
        LOG_ERROR("App session controller is unavailable");
        return -1;
    }

    active_host_ = &host;
    struct HostReset {
        SessionHost *&slot;
        ~HostReset() { slot = nullptr; }
    } host_reset{ active_host_ };

    // Quit requests belong to this run: accepted from here, dropped with whatever is queued when it returns.
    hostio::open_quit_scope();
    struct QuitScope {
        ~QuitScope() { hostio::close_quit_scope(); }
    } quit_scope;

    AppLaunchRequest launch_request{
        .app_path = title_id,
    };
    int exit_code = 0;
    bool relaunch_requested = false;

    do {
        relaunch_requested = false;

        HostFrameHost frame_host;
        std::optional<AppLaunchRequest> pending_launch_request;
        std::unique_lock startup_state_operation(emucorev::savestate::save_state_operation_mutex(), std::defer_lock);

        const auto cleanup_launch = [&](const app::AppSessionStopReason reason) {
            // A background JNI Save/Load owns live runtime pointers through
            // completion. Startup Load failure already holds this mutex here.
            std::unique_lock cleanup_operation(emucorev::savestate::save_state_operation_mutex(), std::defer_lock);
            if (!startup_state_operation.owns_lock())
                cleanup_operation.lock();
            detach_overlay_virtual_controller();
            session_controller->stop(reason);
            reset_session_audio(*emuenv);

            hostio::sensors_stop();

            // No gamepad handle may outlive the launch into the next one, also when this
            // launch failed before the runtime existed (B151).
            emuenv->ctrl.reset_runtime();
        };

        LOG_INFO("Booting game '{}'", launch_request.app_path);

        hostio::clear_events();

        refresh_controllers(emuenv->ctrl, *emuenv);

        if (const int rotation = host.display_rotation(); rotation >= 0)
            set_display_rotation(emuenv->motion, rotation);

        if (!session_controller->begin_launch(launch_request, launch_request.reason != AppLaunchReason::LoadExec)) {
            LOG_ERROR("Could not find app '{}' in apps list.", launch_request.app_path);
            exit_code = -1;
            cleanup_launch(app::AppSessionStopReason::LaunchFailure);
            break;
        }
        host.on_game_started(launch_request.app_path);

        const bool has_launch_state = !load_state_path.empty();
        float configured_resolution = 0.0f;
        if (has_launch_state) {
            startup_state_operation.lock();
            // The save is restored at its own resolution (its surfaces need it); the configured one
            // is switched to live right after the restore.
            configured_resolution = emuenv->cfg.current_config.resolution_multiplier;
            const auto config_result = emucorev::savestate::prepare_launch_gpu_config(*emuenv, load_state_path);
            if (!config_result.ok()) {
#if ECV_ORACLE
                ecv::oracle::lab::restore_finished(false, 0.0);
#endif
                LOG_ERROR("Failed to prepare launch save state: {}", config_result.error);
                host.on_save_state_load_error(config_result.error);
                exit_code = -1;
                cleanup_launch(app::AppSessionStopReason::LaunchFailure);
                break;
            }
        }

        if (!session_controller->initialize_renderer(frame_host)) {
            LOG_ERROR("Failed to initialise renderer.");
            exit_code = -1;
            cleanup_launch(app::AppSessionStopReason::LaunchFailure);
            break;
        }

        if (!session_controller->initialize_runtime()) {
            LOG_ERROR("Failed late initialisation.");
            exit_code = -1;
            cleanup_launch(app::AppSessionStopReason::LaunchFailure);
            break;
        }

        if (!session_controller->load_and_run(!load_state_path.empty())) {
            LOG_ERROR("Failed to load or start the app session.");
            exit_code = -1;
            cleanup_launch(app::AppSessionStopReason::LaunchFailure);
            break;
        }

        if (!load_state_path.empty()) {
            const auto requested_state_path = std::exchange(load_state_path, {});
            emucorev::savestate::ScopedSaveStatePause pause(session_controller);
            if (!pause) {
                const std::string error = "Could not pause the session to load the save state";
                LOG_ERROR("{}", error);
                host.on_save_state_load_error(error);
                exit_code = -1;
                cleanup_launch(app::AppSessionStopReason::LaunchFailure);
                break;
            }
            const float restore_resolution = emuenv->renderer->res_multiplier;
            if (restore_resolution > emucorev::live_resolution::max_supported_multiplier(*emuenv)) {
                // Refuse up front instead of failing half way through the restore.
                const std::string error = fmt::format("save state needs {}x internal resolution, above this device's limit",
                    restore_resolution);
                LOG_ERROR("{}", error);
                host.on_save_state_load_error(error);
                exit_code = -1;
                cleanup_launch(app::AppSessionStopReason::LaunchFailure);
                break;
            }
            LOG_INFO("Applying launch save state {}", requested_state_path);
            register_state_frame_readiness(*emuenv->renderer);
#if ECV_ORACLE
            const auto lab_load_start = std::chrono::steady_clock::now();
#endif
            const auto state_result = emucorev::savestate::load_state(*emuenv, requested_state_path, true,
                [&host](float progress, const char *stage) {
                    // One bar for the whole load: the restore of the state is the first part of it, the warm-up of the first frames
                    // reports absolute values (stage "warmup", see LaunchStateLoadingState.PROGRESS_MARKS).
                    constexpr float restore_share = 0.35f;
                    host.on_launch_state_progress(std::strcmp(stage, "warmup") == 0 ? progress : progress * restore_share, true);
                });
#if ECV_ORACLE
            ecv::oracle::lab::restore_finished(state_result.ok(),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - lab_load_start).count());
#endif
            if (state_result.ok()) {
                LOG_INFO("Loaded save state from {}", requested_state_path);
                if (configured_resolution > 0.0f && configured_resolution != restore_resolution) {
                    // The user's per-game resolution wins; the restore resolution was only needed for the surfaces.
                    std::string resolution_error;
                    const auto switched = emucorev::live_resolution::apply(*emuenv, configured_resolution, resolution_error);
                    if (switched != emucorev::live_resolution::Result::Applied
                        && switched != emucorev::live_resolution::Result::Unchanged)
                        LOG_WARN("Staying at the save's {}x: cannot switch to the configured {}x: {}",
                            restore_resolution, configured_resolution, resolution_error);
                }
            } else {
                LOG_ERROR("Failed to load save state {}: {}", requested_state_path, state_result.error);
                host.on_save_state_load_error(state_result.error);
                exit_code = -1;
                cleanup_launch(app::AppSessionStopReason::LaunchFailure);
                break;
            }
        }

        if (startup_state_operation.owns_lock()) {
            // The pause scope has released restored threads/audio before input
            // and the game surface are exposed to the frontend again.
            // The successful first restored presentation completes the visual
            // loading state after guest/runtime pause reasons have been released.
            startup_state_operation.unlock();
        }

        if (auto request = emuenv->take_app_launch_request())
            pending_launch_request = std::move(request);

        LOG_INFO("Game started: {} ({})", emuenv->current_app_title, launch_request.app_path);
        app::LaunchRuntimeMetrics runtime_metrics{};

        bool running = !pending_launch_request.has_value();

        const auto dispatch = [&](const hostio::Event &event) {
            switch (event.type) {
            case hostio::EventType::Quit:
                running = false;
                break;

            case hostio::EventType::Wake:
                break;

            case hostio::EventType::ImeKey:
                handle_ime_keydown(*emuenv, event.code);
                break;

            case hostio::EventType::ImeCompletion:
                if (submit_current_ime(*emuenv))
                    ime::set_keyboard_active(false);
                break;

            case hostio::EventType::ImeEditing:
                handle_ime_text_editing(*emuenv, event.text.c_str());
                break;

            case hostio::EventType::ImeText:
                handle_ime_text_input(*emuenv, event.text.c_str());
                break;

            case hostio::EventType::Finger: {
                // Restore clears physical contacts while owning this same
                // mutex. Event polling must stay outside the lock.
                const std::lock_guard input_operation(emucorev::savestate::save_state_operation_mutex());
                hostio::TouchFingerEvent finger = event.finger;
                handle_touch_event(emuenv->touch, finger);
                auto &mouse = emuenv->ctrl.overlay_mouse;
                mouse.x.store(finger.x * 960.f, std::memory_order_relaxed);
                mouse.y.store(finger.y * 544.f, std::memory_order_relaxed);
                mouse.pressed.store(finger.type != hostio::FINGER_UP && finger.type != hostio::FINGER_CANCELED, std::memory_order_relaxed);
                break;
            }

            case hostio::EventType::PadAdded:
                refresh_controllers(emuenv->ctrl, *emuenv);
                break;

            case hostio::EventType::PadRemoved: {
                {
                    const std::lock_guard input_operation(emucorev::savestate::save_state_operation_mutex());
                    release_touchpad_device(emuenv->touch, static_cast<uint32_t>(event.pad));
                }
                refresh_controllers(emuenv->ctrl, *emuenv);
                break;
            }

            case hostio::EventType::PadButtonDown:
                if (event.code == hostio::BUTTON_GUIDE)
                    host.on_open_pause_menu();
                latch_gamepad_button(emuenv->ctrl, event.pad, static_cast<uint8_t>(event.code));
                break;

            case hostio::EventType::Sensor: {
                const std::lock_guard input_operation(emucorev::savestate::save_state_operation_mutex());
                handle_motion_event(*emuenv, event.sensor);
                break;
            }
            }
        };

        while (running) {
            apply_pending_touch_commands();
            hostio::Event pending;
            while (hostio::wait_event(pending, std::chrono::milliseconds(0)))
                dispatch(pending);

            if (!pending_launch_request) {
                if (auto request = emuenv->take_app_launch_request()) {
                    pending_launch_request = std::move(request);
                    running = false;
                }
            }

            if (!is_native_library(launch_request) || !session_controller->is_paused())
                app::update_runtime_metrics(*emuenv, runtime_metrics);

            if (!session_controller->is_running())
                running = false;

            if (running) {
                hostio::Event event;
                if (is_native_library(launch_request) && session_controller->is_paused()) {
                    // Foreground/quit events wake the resident shell without a
                    // 60 Hz host polling loop while the game is active.
                    if (hostio::wait_event(event, std::chrono::hours(1)))
                        dispatch(event);
                } else if (hostio::wait_event(event, std::chrono::milliseconds(16))) {
                    dispatch(event);
                }
            }
        }

        LOG_INFO("Shutting down game");

        if (pending_launch_request) {
            launch_request = std::move(*pending_launch_request);
            relaunch_requested = true;
            LOG_INFO("Relaunching in-process with self '{}'", launch_request.self_path);
        }

        cleanup_launch(relaunch_requested
                ? app::AppSessionStopReason::Relaunch
                : app::AppSessionStopReason::UserRequest);
    } while (relaunch_requested);

    return exit_code;
}

} // namespace ecv
