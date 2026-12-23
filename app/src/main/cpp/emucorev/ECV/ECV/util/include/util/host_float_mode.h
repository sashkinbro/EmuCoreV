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

#include <cstdint>

// The JIT runs with the guest's rounding and flush modes. A host function called from there that computes with floats does it like
// everywhere else, with the host's.
struct HostFloatMode {
#if defined(__aarch64__)
    uint64_t guest;
    HostFloatMode() {
        __asm__ __volatile__("mrs %0, fpcr" : "=r"(guest));
        if (guest != 0)
            __asm__ __volatile__("msr fpcr, xzr");
    }
    ~HostFloatMode() {
        if (guest != 0)
            __asm__ __volatile__("msr fpcr, %0" : : "r"(guest));
    }
#else
    HostFloatMode() {}
    ~HostFloatMode() {}
#endif
};
