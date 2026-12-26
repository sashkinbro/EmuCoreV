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

#include <mcl/stdint.hpp>

// The operand of the opcodes HostVector1, HostVector2 and HostVector3: one Advanced SIMD instruction of ARM64 that does what one of the guest does,
// with its three register fields zero, and what the backend has to know about it. An instruction for D registers clears the upper half of its result.
namespace Dynarmic::IR::HostVector {

// Of this operand of the opcode only the lower half is read
constexpr u64 ReadsLower(size_t arg) {
    return u64{1} << (32 + arg);
}
constexpr u64 saturates = u64{1} << 36;    // may set FPSR.QC
constexpr u64 standard_fp = u64{1} << 37;  // floating point in the standard mode of Advanced SIMD; may set the exception flags
constexpr u64 clears_upper = u64{1} << 38;  // the result is a D register: its upper half comes out as zero

// These have no field for a third register: the first of two operands is the destination
constexpr bool IsAccumulatingShift(u64 instruction) {
    return (instruction & 0x9F80'0400) == 0x0F00'0400 || (instruction & 0xDF80'0400) == 0x5F00'0400;
}

}  // namespace Dynarmic::IR::HostVector
