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

#include <rtc/rtc.h>

#include <rtc/rtc_text.h>

#include <util/safe_time.h>

#include <ctime>

static std::uint64_t rtc_ticks_since_epoch() {
    const auto now = std::chrono::high_resolution_clock::now();
    const auto now_timepoint = std::chrono::time_point_cast<VitaClocks>(now);
    return now_timepoint.time_since_epoch().count();
}

std::uint64_t rtc_base_ticks() {
    return RTC_OFFSET + std::time(nullptr) * VITA_CLOCKS_PER_SEC - rtc_ticks_since_epoch();
}

std::uint64_t rtc_get_ticks(uint64_t base_ticks) {
    return base_ticks + rtc_ticks_since_epoch();
}

int rtc_local_offset_minutes() {
    const std::time_t now = std::time(nullptr);
    tm local = {};
    SAFE_LOCALTIME(&now, &local);
    const std::int64_t seconds = rtc_text::days_from_civil(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday) * 86400
        + local.tm_hour * 3600 + local.tm_min * 60 + local.tm_sec;
    return static_cast<int>((seconds - static_cast<std::int64_t>(now)) / 60);
}

// Plain arithmetic: the functions of the host keep one result for all threads and change its time zone on the way.
void __RtcTicksToPspTime(SceDateTime *t, std::uint64_t ticks) {
    const rtc_text::Civil c = rtc_text::civil_from_ticks(ticks);
    t->year = static_cast<unsigned short>(c.year);
    t->month = static_cast<unsigned short>(c.month);
    t->day = static_cast<unsigned short>(c.day);
    t->hour = static_cast<unsigned short>(c.hour);
    t->minute = static_cast<unsigned short>(c.minute);
    t->second = static_cast<unsigned short>(c.second);
    t->microsecond = c.microsecond;
}

std::uint64_t __RtcPspTimeToTicks(const SceDateTime *pt) {
    return rtc_text::ticks_from_civil({ pt->year, pt->month, pt->day, pt->hour, pt->minute, pt->second, pt->microsecond });
}
