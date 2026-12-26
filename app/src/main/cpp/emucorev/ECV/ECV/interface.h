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

#include <util/exit_code.h>
#include <util/fs.h>

#include <functional>
#include <string>
#include <vector>

struct AppLaunchRequest;
struct EmuEnvState;

ExitCode load_app(int32_t &main_module_id, EmuEnvState &emuenv);
ExitCode load_app(int32_t &main_module_id, EmuEnvState &emuenv, const AppLaunchRequest &launch_request);

/**
 * Switch the running game's frame-rate mode live: 0 = its own rate, 30 or 60. Restores the bytes of the previous
 * frame-rate patch first. Returns 0 (own rate), 1 (patch), 2 (vblank hack), 3 (presentation cap), -1 (no game).
 */
int set_frame_rate_mode(EmuEnvState &emuenv, int target);
// A quick load has put the memory of the save back, patched for the mode that was on then: the mode chosen now is applied again.
void frame_rate_after_load(EmuEnvState &emuenv);
ExitCode run_app(EmuEnvState &emuenv, int32_t main_module_id);
ExitCode run_app(EmuEnvState &emuenv, int32_t main_module_id, const AppLaunchRequest &launch_request);
void toggle_texture_replacement(EmuEnvState &emuenv);
void take_screenshot(EmuEnvState &emuenv);
// Captures the current frame; on success returns true and sets saved_file to the written image.
// `taken` runs as soon as the picture and everything else that is needed of the session has been copied: writing the file takes long
bool take_screenshot(EmuEnvState &emuenv, fs::path &saved_file, const std::function<void()> &taken = {});
