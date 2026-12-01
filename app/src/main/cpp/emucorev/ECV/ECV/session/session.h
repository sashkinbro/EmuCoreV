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

#pragma once

// The direct core API: one Session owns the emulated environment and the app session controller.
// The Android shell (JNI) calls it directly; nothing here depends on JNI.

#include <app/functions.h>
#include <app/session_controller.h>
#include <emuenv/state.h>
#include <util/fs.h>

#include <cstdint>
#include <memory>
#include <string>

namespace ecv {

// Callbacks from a running launch into the app shell. They are called from the emulation thread.
class SessionHost {
public:
    virtual ~SessionHost() = default;

    // Progress of a launch-time save state restore (0..1).
    virtual void on_launch_state_progress(float progress, bool active) = 0;
    virtual void on_save_state_load_error(const std::string &reason) = 0;
    // The first presented frame after a restore; returns false when the shell cannot be reached yet (the core retries).
    virtual bool on_state_frame(uint64_t generation, bool ready) = 0;
    virtual void on_open_pause_menu() = 0;
    virtual void on_game_started(const std::string &title_id) = 0;
    // Surface rotation as Surface.ROTATION_*; negative when unknown.
    virtual int display_rotation() = 0;
};

struct LaunchArgs {
    std::string title_id;
    std::string load_state_path; // optional: a save state applied before the first frame
};

class Session {
public:
    static Session &get();

    // Creates the environment under storage_path / vita_path; idempotent.
    bool init(const fs::path &storage_path, const fs::path &vita_path);
    bool initialized() const { return emuenv_ != nullptr; }

    EmuEnvState *emuenv() const { return emuenv_.get(); }
    app::AppSessionController *controller() const { return controller_.get(); }
    Root &root() { return root_; }

    // Runs one launch (and every in-process relaunch it requests) to completion on the calling thread.
    // Returns 0 on a clean end, negative on failure.
    int run(const LaunchArgs &args, SessionHost &host);

    // Asks the running launch to end; false when no launch is active.
    bool request_stop();

    // The app is in the background: the audio output stops, and plays again when it returns.
    void set_background(bool background);

    // Wires the renderer's restore-presentation callback to the active launch's host.
    void register_state_frame_readiness(renderer::State &state);

private:
    Session() = default;

    std::unique_ptr<EmuEnvState> emuenv_;
    std::unique_ptr<app::AppSessionController> controller_;
    Root root_;
    SessionHost *active_host_ = nullptr;
};

inline Session &session() {
    return Session::get();
}

} // namespace ecv
