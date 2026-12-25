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

#include "../SceRtc/SceRtc.h"
#include <kernel/state.h>
#include <module/module.h>

#include <rtc/rtc.h>
#include <rtc/rtc_text.h>

#include <algorithm>
#include <chrono>

#include <util/tracy.h>
TRACY_MODULE_NAME(SceRtcUser);

static rtc_text::Civil civil_of(const SceDateTime &t) {
    return { t.year, t.month, t.day, t.hour, t.minute, t.second, t.microsecond };
}

static int rtc_ret(std::uint32_t err) {
    return static_cast<int>(err);
}

EXPORT(int, sceRtcCheckValid, const SceDateTime *pTime) {
    TRACY_FUNC(sceRtcCheckValid, pTime);
    if (pTime == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }
    if (const auto error = rtc_text::check_valid(civil_of(*pTime)))
        return RET_ERROR(static_cast<int>(error));
    return 0;
}

EXPORT(int, sceRtcCompareTick, const SceRtcTick *tick1, const SceRtcTick *tick2) {
    TRACY_FUNC(sceRtcCompareTick, tick1->tick, tick2->tick);
    return (tick1->tick < tick2->tick) ? -1 : ((tick1->tick > tick2->tick) ? 1 : 0);
}

EXPORT(int, sceRtcConvertLocalTimeToUtc, const SceRtcTick *pLocalTime, SceRtcTick *pUtc) {
    TRACY_FUNC(sceRtcConvertLocalTimeToUtc, pLocalTime, pUtc);
    return CALL_EXPORT(_sceRtcConvertLocalTimeToUtc, pLocalTime, pUtc);
}

EXPORT(int, sceRtcConvertUtcToLocalTime, const SceRtcTick *pUtc, SceRtcTick *pLocalTime) {
    TRACY_FUNC(sceRtcConvertUtcToLocalTime, pUtc, pLocalTime);
    return CALL_EXPORT(_sceRtcConvertUtcToLocalTime, pUtc, pLocalTime);
}

EXPORT(int, sceRtcFormatRFC2822, char *pszDateTime, const SceRtcTick *utc, int iTimeZoneMinutes) {
    TRACY_FUNC(sceRtcFormatRFC2822, pszDateTime, utc, iTimeZoneMinutes);
    if (!pszDateTime || !utc)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    return rtc_ret(rtc_text::format_rfc2822(pszDateTime, utc->tick, iTimeZoneMinutes));
}

EXPORT(int, sceRtcFormatRFC2822LocalTime, char *pszDateTime, const SceRtcTick *utc) {
    TRACY_FUNC(sceRtcFormatRFC2822LocalTime, pszDateTime, utc);
    if (!pszDateTime)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    return rtc_ret(rtc_text::format_rfc2822(pszDateTime, utc ? utc->tick : rtc_get_ticks(emuenv.kernel.base_tick.tick), rtc_local_offset_minutes()));
}

EXPORT(int, sceRtcFormatRFC3339, char *pszDateTime, const SceRtcTick *utc, int iTimeZoneMinutes) {
    TRACY_FUNC(sceRtcFormatRFC3339, pszDateTime, utc, iTimeZoneMinutes);
    if (!pszDateTime || !utc)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    return rtc_ret(rtc_text::format_rfc3339(pszDateTime, utc->tick, iTimeZoneMinutes));
}

EXPORT(int, sceRtcFormatRFC3339LocalTime, char *pszDateTime, const SceRtcTick *utc) {
    TRACY_FUNC(sceRtcFormatRFC3339LocalTime, pszDateTime, utc);
    if (!pszDateTime || !utc)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    return rtc_ret(rtc_text::format_rfc3339(pszDateTime, utc->tick, rtc_local_offset_minutes()));
}

EXPORT(int, sceRtcGetCurrentClock, SceDateTime *datePtr, int iTimeZone) {
    TRACY_FUNC(sceRtcGetCurrentClock, datePtr, iTimeZone);
    return CALL_EXPORT(_sceRtcGetCurrentClock, datePtr, iTimeZone);
}

EXPORT(int, sceRtcGetCurrentClockLocalTime, SceDateTime *datePtr) {
    TRACY_FUNC(sceRtcGetCurrentClockLocalTime, datePtr);
    return CALL_EXPORT(_sceRtcGetCurrentClockLocalTime, datePtr);
}

EXPORT(int, sceRtcGetCurrentAdNetworkTick) {
    TRACY_FUNC(sceRtcGetCurrentAdNetworkTick);
    return UNIMPLEMENTED();
}

EXPORT(int, sceRtcGetCurrentNetworkTick, SceRtcTick *tick) {
    TRACY_FUNC(sceRtcGetCurrentNetworkTick, tick);
    return CALL_EXPORT(_sceRtcGetCurrentNetworkTick, tick);
}

EXPORT(int, sceRtcGetCurrentDebugNetworkTick) {
    TRACY_FUNC(sceRtcGetCurrentDebugNetworkTick);
    return UNIMPLEMENTED();
}

EXPORT(int, sceRtcGetCurrentTick, SceRtcTick *tick) {
    TRACY_FUNC(sceRtcGetCurrentTick, tick);
    return CALL_EXPORT(_sceRtcGetCurrentTick, tick);
}

EXPORT(int, sceRtcGetCurrentGpsTick) {
    TRACY_FUNC(sceRtcGetCurrentGpsTick);
    return UNIMPLEMENTED();
}

EXPORT(int, sceRtcGetCurrentRetainedNetworkTick) {
    TRACY_FUNC(sceRtcGetCurrentRetainedNetworkTick);
    return UNIMPLEMENTED();
}

EXPORT(int, sceRtcGetDayOfWeek, int year, int month, int day) {
    TRACY_FUNC(sceRtcGetDayOfWeek, year, month, day);
    if (year < 1)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_YEAR);
    if (month < 1 || month > 12)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_MONTH);
    if (day < 1 || day > rtc_text::days_in_month(year, month))
        return RET_ERROR(SCE_RTC_ERROR_INVALID_DAY);

    // https://en.wikipedia.org/wiki/Determination_of_the_day_of_the_week#Implementation-dependent_methods
    day += month < 3 ? year-- : year - 2;
    int weekday = (23 * month / 9 + day + 4 + year / 4 - year / 100 + year / 400) % 7;
    return weekday;
}

// Not in the vitasdk headers: the (year, month, day) signature and the 1-based result mirror
// sceRtcGetDayOfWeek and are provisional.
EXPORT(int, sceRtcGetDayOfYear, int year, int month, int day) {
    TRACY_FUNC(sceRtcGetDayOfYear, year, month, day);
    if (year < 1)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_YEAR);
    if (month < 1 || month > 12)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_MONTH);
    if (day < 1 || day > rtc_text::days_in_month(year, month))
        return RET_ERROR(SCE_RTC_ERROR_INVALID_DAY);
    return rtc_text::day_of_year(year, month, day);
}

EXPORT(int, sceRtcGetDaysInMonth, int year, int month) {
    TRACY_FUNC(sceRtcGetDaysInMonth, year, month);
    if (year < 1)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_YEAR);
    if (month < 1 || month > 12)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_MONTH);
    return rtc_text::days_in_month(year, month);
}

EXPORT(int, sceRtcGetDosTime, const SceDateTime *datePtr, uint32_t *dosTimePtr) {
    TRACY_FUNC(sceRtcGetDosTime, datePtr, dosTimePtr);
    if (!datePtr || !dosTimePtr)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    if (const auto error = rtc_text::check_valid(civil_of(*datePtr)))
        return RET_ERROR(static_cast<int>(error));
    if (datePtr->year < 1980 || datePtr->year > 2107) {
        *dosTimePtr = datePtr->year < 1980 ? 0 : 0xFF9FBF7D;
        return RET_ERROR(SCE_RTC_ERROR_INVALID_YEAR);
    }
    const uint32_t date = (datePtr->year - 1980u) << 9 | static_cast<uint32_t>(datePtr->month) << 5 | datePtr->day;
    const uint32_t time = static_cast<uint32_t>(datePtr->hour) << 11 | static_cast<uint32_t>(datePtr->minute) << 5 | datePtr->second >> 1;
    *dosTimePtr = date << 16 | time;
    return 0;
}

EXPORT(int, sceRtcGetLastAdjustedTick) {
    TRACY_FUNC(sceRtcGetLastAdjustedTick);
    return UNIMPLEMENTED();
}

EXPORT(int, sceRtcGetLastReincarnatedTick) {
    TRACY_FUNC(sceRtcGetLastReincarnatedTick);
    return UNIMPLEMENTED();
}

EXPORT(int, sceRtcGetTick, SceDateTime *datePtr, SceRtcTick *pTick) {
    TRACY_FUNC(sceRtcGetTick, datePtr, pTick);
    if (datePtr == nullptr || pTick == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    std::uint64_t ticks = 0;
    if (const auto error = rtc_text::to_ticks(civil_of(*datePtr), ticks))
        return RET_ERROR(static_cast<int>(error));
    pTick->tick = ticks;
    return 0;
}

EXPORT(unsigned int, sceRtcGetTickResolution) {
    TRACY_FUNC(sceRtcGetTickResolution);
    return VITA_CLOCKS_PER_SEC;
}

EXPORT(int, sceRtcGetTime_t, SceDateTime *datePtr, uint32_t *timePtr) {
    TRACY_FUNC(sceRtcGetTime_t, datePtr, timePtr);
    if (datePtr == nullptr || timePtr == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    if (const auto error = rtc_text::to_unix32(civil_of(*datePtr), *timePtr))
        return RET_ERROR(static_cast<int>(error));
    return 0;
}

EXPORT(int, sceRtcGetTime64_t, SceDateTime *datePtr, uint64_t *timePtr) {
    TRACY_FUNC(sceRtcGetTime64_t, datePtr, timePtr);
    if (datePtr == nullptr || timePtr == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    if (const auto error = rtc_text::to_unix64(civil_of(*datePtr), *timePtr))
        return RET_ERROR(static_cast<int>(error));
    return 0;
}

EXPORT(int, sceRtcGetWin32FileTime, const SceDateTime *datePtr, SceUInt64 *win32TimePtr) {
    TRACY_FUNC(sceRtcGetWin32FileTime, datePtr, win32TimePtr);
    if (!datePtr || !win32TimePtr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    std::uint64_t time = *win32TimePtr;
    const auto error = rtc_text::to_filetime(civil_of(*datePtr), time);
    *win32TimePtr = time;
    return error ? RET_ERROR(static_cast<int>(error)) : 0;
}

EXPORT(int, sceRtcIsLeapYear, int year) {
    TRACY_FUNC(sceRtcIsLeapYear, year);
    if (year < 1) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_YEAR);
    }

    if ((year % 400 == 0) || (year % 100 != 0 && year % 4 == 0)) {
        return 1;
    }
    return 0;
}

EXPORT(int, sceRtcParseDateTime, SceRtcTick *utc, const char *pszDateTime) {
    TRACY_FUNC(sceRtcParseDateTime, utc, pszDateTime);
    if (!utc || !pszDateTime)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    std::uint64_t ticks = 0;
    const int ret = rtc_ret(rtc_text::parse_datetime(pszDateTime, ticks));
    if (ret == 0)
        utc->tick = ticks;
    return ret;
}

EXPORT(int, sceRtcParseRFC3339, SceRtcTick *utc, const char *pszDateTime) {
    TRACY_FUNC(sceRtcParseRFC3339, utc, pszDateTime);
    if (!utc || !pszDateTime)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    std::uint64_t ticks = 0;
    const int ret = rtc_ret(rtc_text::parse_iso(pszDateTime, true, ticks));
    if (ret == 0)
        utc->tick = ticks;
    return ret;
}

EXPORT(int, sceRtcSetDosTime, SceDateTime *datePtr, unsigned int uiDosTime) {
    TRACY_FUNC(sceRtcSetDosTime, datePtr, uiDosTime);
    if (!datePtr)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    rtc_text::Civil c;
    if (const auto err = rtc_text::civil_from_dos(uiDosTime, c))
        return RET_ERROR(static_cast<int>(err));
    datePtr->year = static_cast<unsigned short>(c.year);
    datePtr->month = static_cast<unsigned short>(c.month);
    datePtr->day = static_cast<unsigned short>(c.day);
    datePtr->hour = static_cast<unsigned short>(c.hour);
    datePtr->minute = static_cast<unsigned short>(c.minute);
    datePtr->second = static_cast<unsigned short>(c.second);
    datePtr->microsecond = 0;
    return 0;
}

EXPORT(int, sceRtcSetTick, SceDateTime *datePtr, const SceRtcTick *pTick) {
    TRACY_FUNC(sceRtcSetTick, datePtr, pTick);
    if (datePtr == nullptr || pTick == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    __RtcTicksToPspTime(datePtr, pTick->tick);
    return 0;
}

EXPORT(int, sceRtcSetTime64_t, SceDateTime *datePtr, uint64_t iTime) {
    TRACY_FUNC(sceRtcSetTime64_t, datePtr, iTime);
    if (datePtr == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    uint64_t ticks = RTC_OFFSET + static_cast<uint64_t>(iTime) * VITA_CLOCKS_PER_SEC;
    __RtcTicksToPspTime(datePtr, ticks);
    return 0;
}

EXPORT(int, sceRtcSetTime_t, SceDateTime *datePtr, uint32_t iTime) {
    TRACY_FUNC(sceRtcSetTime_t, datePtr, iTime);
    if (datePtr == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    uint64_t ticks = RTC_OFFSET + static_cast<uint64_t>(iTime) * VITA_CLOCKS_PER_SEC;
    __RtcTicksToPspTime(datePtr, ticks);
    return 0;
}

EXPORT(int, sceRtcSetWin32FileTime, SceDateTime *datePtr, SceUInt64 win32Time) {
    TRACY_FUNC(sceRtcSetWin32FileTime, datePtr, win32Time);
    if (!datePtr)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    rtc_text::Civil c;
    if (const auto err = rtc_text::civil_from_filetime(win32Time, c))
        return RET_ERROR(static_cast<int>(err));
    datePtr->year = static_cast<unsigned short>(c.year);
    datePtr->month = static_cast<unsigned short>(c.month);
    datePtr->day = static_cast<unsigned short>(c.day);
    datePtr->hour = static_cast<unsigned short>(c.hour);
    datePtr->minute = static_cast<unsigned short>(c.minute);
    datePtr->second = static_cast<unsigned short>(c.second);
    datePtr->microsecond = c.microsecond;
    return 0;
}

EXPORT(int, sceRtcTickAddDays, SceRtcTick *pTick0, const SceRtcTick *pTick1, SceInt lAdd) {
    TRACY_FUNC(sceRtcTickAddDays, pTick0, pTick1, lAdd);
    if (pTick0 == nullptr || pTick1 == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    pTick0->tick = pTick1->tick + lAdd * (VITA_CLOCKS_PER_SEC * 86400ull);
    return 0;
}

EXPORT(int, sceRtcTickAddHours, SceRtcTick *pTick0, const SceRtcTick *pTick1, SceInt lAdd) {
    TRACY_FUNC(sceRtcTickAddHours, pTick0, pTick1, lAdd);
    if (pTick0 == nullptr || pTick1 == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    pTick0->tick = pTick1->tick + lAdd * (VITA_CLOCKS_PER_SEC * 3600ull);
    return 0;
}

EXPORT(int, sceRtcTickAddMicroseconds, SceRtcTick *pTick0, const SceRtcTick *pTick1, SceLong64 lAdd) {
    TRACY_FUNC(sceRtcTickAddMicroseconds, pTick0, pTick1, lAdd);
    if (pTick0 == nullptr || pTick1 == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    pTick0->tick = pTick1->tick + lAdd;
    return 0;
}

EXPORT(int, sceRtcTickAddMinutes, SceRtcTick *pTick0, const SceRtcTick *pTick1, SceLong64 lAdd) {
    TRACY_FUNC(sceRtcTickAddMinutes, pTick0, pTick1, lAdd);
    if (pTick0 == nullptr || pTick1 == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    pTick0->tick = pTick1->tick + lAdd * (VITA_CLOCKS_PER_SEC * 60);
    return 0;
}

EXPORT(int, sceRtcTickAddMonths, SceRtcTick *pTick0, const SceRtcTick *pTick1, SceInt iAdd) {
    TRACY_FUNC(sceRtcTickAddMonths, pTick0, pTick1, iAdd);
    if (pTick0 == nullptr || pTick1 == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }
    SceDateTime t{};
    __RtcTicksToPspTime(&t, pTick1->tick);
    if (t.day == 0) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_VALUE);
    }
    int months = t.year * 12 + t.month - 1 + iAdd;
    t.year = months / 12;
    t.month = months % 12 + 1;
    if (t.year == 0)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_YEAR);
    auto days_in_month = CALL_EXPORT(sceRtcGetDaysInMonth, t.year, t.month);
    t.day = std::min<decltype(t.day)>(t.day, days_in_month);
    pTick0->tick = __RtcPspTimeToTicks(&t);
    return 0;
}

EXPORT(int, sceRtcTickAddSeconds, SceRtcTick *pTick0, const SceRtcTick *pTick1, SceLong64 lAdd) {
    TRACY_FUNC(sceRtcTickAddSeconds, pTick0, pTick1, lAdd);
    if (pTick0 == nullptr || pTick1 == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    pTick0->tick = pTick1->tick + lAdd * VITA_CLOCKS_PER_SEC;
    return 0;
}

EXPORT(int, sceRtcTickAddTicks, SceRtcTick *pTick0, const SceRtcTick *pTick1, SceLong64 lAdd) {
    TRACY_FUNC(sceRtcTickAddTicks, pTick0, pTick1, lAdd);
    if (pTick0 == nullptr || pTick1 == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    pTick0->tick = pTick1->tick + lAdd;
    return 0;
}

EXPORT(int, sceRtcTickAddWeeks, SceRtcTick *pTick0, const SceRtcTick *pTick1, SceInt lAdd) {
    TRACY_FUNC(sceRtcTickAddWeeks, pTick0, pTick1, lAdd);
    if (pTick0 == nullptr || pTick1 == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }

    pTick0->tick = pTick1->tick + lAdd * (VITA_CLOCKS_PER_SEC * 604800ull);
    return 0;
}

EXPORT(int, sceRtcTickAddYears, SceRtcTick *pTick0, const SceRtcTick *pTick1, SceInt iAdd) {
    TRACY_FUNC(sceRtcTickAddYears, pTick0, pTick1, iAdd);
    if (pTick0 == nullptr || pTick1 == nullptr) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_POINTER);
    }
    SceDateTime t{};
    __RtcTicksToPspTime(&t, pTick1->tick);
    if (t.day == 0) {
        return RET_ERROR(SCE_RTC_ERROR_INVALID_VALUE);
    }
    t.year += iAdd;
    if (t.year == 0)
        return RET_ERROR(SCE_RTC_ERROR_INVALID_YEAR);
    int days_in_month = CALL_EXPORT(sceRtcGetDaysInMonth, t.year, t.month);
    if (t.day > days_in_month)
        t.day = days_in_month;
    pTick0->tick = __RtcPspTimeToTicks(&t);
    return 0;
}
