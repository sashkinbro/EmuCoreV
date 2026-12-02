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

#pragma once

#include <emuenv/state.h>
#include <renderer/state.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <optional>

namespace app {

enum class AppSessionPhase {
    Idle,
    Launching,
    Running,
    Stopping
};

enum class AppSessionPauseReason : uint32_t {
    None = 0,
    User = 1u << 0,
    Menu = 1u << 1,
    Background = 1u << 2,
    SaveState = 1u << 3,
    // Not a pause: the guest runs, but its clocks are held back, inputs dropped and audio muted until a loaded state's
    // first frames need nothing more to be prepared.
    LoadWarmup = 1u << 4,
};

enum class AppSessionStopReason {
    UserRequest,
    Relaunch,
    FrontendShutdown,
    LaunchFailure
};

class AppSessionController {
public:
    explicit AppSessionController(EmuEnvState &emuenv);

    bool has_active_session() const;
    bool is_running() const;
    bool is_paused() const;
    uint32_t pause_reasons() const { return active_pause_reasons.load(std::memory_order_acquire); }

    bool begin_launch(const AppLaunchRequest &launch_request, bool update_last_time_used = true);
    bool initialize_renderer(renderer::FrameHost &frame);
    bool initialize_runtime();
    bool load_and_run(bool restore_state = false);
    bool set_pause_reason(AppSessionPauseReason reason, bool enabled);
    bool set_input_intercepted(bool enabled);
    bool set_save_state_draining(bool enabled);
    void stop(AppSessionStopReason reason = AppSessionStopReason::UserRequest);

private:
    void apply_runtime_state_locked();
    void set_phase(AppSessionPhase next_phase);
    void reset_session_tracking();

    EmuEnvState &emuenv;
    mutable std::mutex mutex;
    std::atomic<AppSessionPhase> current_phase{ AppSessionPhase::Idle };
    std::optional<std::reference_wrapper<renderer::FrameHost>> frame_host;
    AppLaunchRequest active_launch_request;
    std::atomic<uint32_t> active_pause_reasons{ 0 };
    bool warm_applied = false;
    float warm_saved_volume = 1.0f;
    bool renderer_initialized = false;
    bool runtime_initialized = false;
    bool input_intercepted = false;
    bool save_state_draining = false;
};

const char *to_string(AppSessionPhase phase);
uint32_t to_pause_mask(AppSessionPauseReason reason);

} // namespace app
