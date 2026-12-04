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

namespace host_power {

enum class State {
    Unknown,
    OnBattery,
    NoBattery,
    Charging,
    Charged,
};

struct Info {
    State state = State::Unknown;
    int seconds = -1; // remaining time, -1 when unknown (Android does not report it)
    int percent = -1; // charge level 0..100, -1 when unknown
};

Info query();

#ifdef __ANDROID__
void set_android_battery(bool present, int plugged, int status, int level, int scale);
#endif

} // namespace host_power
