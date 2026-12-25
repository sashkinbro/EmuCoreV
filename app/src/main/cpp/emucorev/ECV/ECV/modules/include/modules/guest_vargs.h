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

#include <modules/guest_format.h>

#include <cpu/state.h>
#include <mem/ptr.h>
#include <module/vargs.h>

// The values of a call with a variable number of them, for guest_format.
struct GuestVargs {
    CPUState &cpu;
    MemState &mem;
    module::vargs &args;
    uint32_t word() { return args.next<uint32_t>(cpu, mem); }
    uint64_t dword() { return args.next<uint64_t>(cpu, mem); }
    double real() { return args.next<double>(cpu, mem); }
    const char *text(const uint32_t address) const { return Ptr<const char>(address).get(mem); }
};
