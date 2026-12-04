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
#include <util/host_power.h>

#ifdef __ANDROID__
#include <algorithm>
#include <atomic>
#include <cstdint>
#endif

namespace host_power {

#ifdef __ANDROID__
namespace {
constexpr uint32_t percent_mask = 0xff;
constexpr int state_shift = 8;
// A single update keeps the charging state and charge level from the same Android broadcast together.
std::atomic<uint32_t> battery{};
}

void set_android_battery(bool present, int plugged, int status, int level, int scale) {
    constexpr int battery_status_full = 5;
    State state = State::Unknown;
    if (!present)
        state = State::NoBattery;
    else if (plugged > 0)
        state = status == battery_status_full ? State::Charged : State::Charging;
    else if (plugged == 0)
        state = State::OnBattery;

    const auto percent = present && level >= 0 && scale > 0 ? std::min(level, scale) * int64_t{ 100 } / scale : -1;
    battery.store((static_cast<uint32_t>(state) << state_shift) | static_cast<uint32_t>(percent + 1), std::memory_order_relaxed);
}
#endif

Info query() {
#ifdef __ANDROID__
    const uint32_t snapshot = battery.load(std::memory_order_relaxed);
    return { .state = static_cast<State>(snapshot >> state_shift), .percent = static_cast<int>(snapshot & percent_mask) - 1 };
#else
    return {};
#endif
}

} // namespace host_power
