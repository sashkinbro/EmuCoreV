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

#include <emucorev/savestate/savestate.h>

#include <chrono>

namespace emucorev::savestate {

// A game can be stopped in the middle of something a state cannot hold: inside a callback of its own that the emulator called, or while a
// thread is being made. Such a save is refused and the state of before stays. The moment passes within a few milliseconds, so the game runs
// on for that long and the save is made then.
constexpr int GOOD_MOMENT_TRIES = 12;
constexpr std::chrono::milliseconds GOOD_MOMENT_BUDGET{ 4000 }; // no further try after it: something really does not stop

constexpr bool worth_another_try(const Status status) {
    return status == Status::InternalError; // everything else (no space, no session) stays as it is
}

// How long the game runs before the given try. The steps differ, a game that does the same thing every frame is not met at the same place.
constexpr std::chrono::milliseconds run_before_try(const int attempt) {
    return std::chrono::milliseconds(attempt == 0 ? 0 : 2 + attempt * 5);
}

// attempt(run_first) makes one save and lets the game run for `run_first` before it; now() is the clock
template <typename Attempt, typename Now>
Result save_at_a_good_moment(Attempt &&attempt, Now &&now) {
    const auto until = now() + GOOD_MOMENT_BUDGET;
    for (int i = 0;; i++) {
        Result result = attempt(run_before_try(i));
        if (result.ok() || !worth_another_try(result.status) || i + 1 >= GOOD_MOMENT_TRIES || now() >= until)
            return result;
    }
}

} // namespace emucorev::savestate
