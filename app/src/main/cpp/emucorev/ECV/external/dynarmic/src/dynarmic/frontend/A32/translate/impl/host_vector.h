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

#include "dynarmic/frontend/A32/translate/impl/a32_translate_impl.h"
#include "dynarmic/ir/host_vector.h"

// Advanced SIMD instructions that ARM64 has as well: one for one (TranslationOptions::host_vector)
namespace Dynarmic::A32 {

constexpr u32 host_q = u32{1} << 30;

inline bool IsUpperHalf(ExtReg reg) {
    return IsDoubleExtReg(reg) && RegNumber(reg) % 2 != 0;
}

inline ExtReg QuadOf(ExtReg reg) {
    return static_cast<ExtReg>(static_cast<size_t>(ExtReg::Q0) + RegNumber(reg) / 2);
}

inline u64 HostSize(u64 instruction, bool Q) {
    return instruction | (Q ? u64{host_q} : IR::HostVector::clears_upper | IR::HostVector::ReadsLower(0) | IR::HostVector::ReadsLower(1));
}

// All registers are of one size. accumulate: the destination is an operand, too
inline bool HostSame(TranslatorVisitor& v, u64 instruction, bool Q, ExtReg d, ExtReg n, ExtReg m, bool accumulate = false) {
    const IR::U128 reg_n = v.ir.GetVector(n), reg_m = v.ir.GetVector(m);
    if (Q) {
        instruction |= host_q;
    } else {
        instruction |= IR::HostVector::clears_upper | IR::HostVector::ReadsLower(0) | IR::HostVector::ReadsLower(1) | (accumulate ? IR::HostVector::ReadsLower(2) : 0);
    }
    v.ir.SetVector(d, accumulate ? v.ir.HostVector(instruction, v.ir.GetVector(d), reg_n, reg_m) : v.ir.HostVector(instruction, reg_n, reg_m));
    return true;
}

inline bool HostSame(TranslatorVisitor& v, u64 instruction, bool Q, ExtReg d, ExtReg m, bool accumulate = false) {
    const IR::U128 reg_m = v.ir.GetVector(m);
    if (Q) {
        instruction |= host_q;
    } else {
        instruction |= IR::HostVector::clears_upper | IR::HostVector::ReadsLower(0) | (accumulate ? IR::HostVector::ReadsLower(1) : 0);
    }
    v.ir.SetVector(d, accumulate ? v.ir.HostVector(instruction, v.ir.GetVector(d), reg_m) : v.ir.HostVector(instruction, reg_m));
    return true;
}

// Q from two D. The upper halves of two registers have instructions of their own ("SADDL2").
inline bool HostLong(TranslatorVisitor& v, u64 instruction, ExtReg d, ExtReg n, ExtReg m, bool accumulate = false) {
    const bool upper = IsUpperHalf(n) && IsUpperHalf(m);
    const IR::U128 reg_n = v.ir.GetVector(upper ? QuadOf(n) : n), reg_m = v.ir.GetVector(upper ? QuadOf(m) : m);
    const size_t first = accumulate ? 1 : 0;
    instruction |= upper ? host_q : IR::HostVector::ReadsLower(first) | IR::HostVector::ReadsLower(first + 1);
    v.ir.SetVector(d, accumulate ? v.ir.HostVector(instruction, v.ir.GetVector(d), reg_n, reg_m) : v.ir.HostVector(instruction, reg_n, reg_m));
    return true;
}

// Q from D
inline bool HostLong(TranslatorVisitor& v, u64 instruction, ExtReg d, ExtReg m) {
    const bool upper = IsUpperHalf(m);
    instruction |= upper ? host_q : IR::HostVector::ReadsLower(0);
    v.ir.SetVector(d, v.ir.HostVector(instruction, v.ir.GetVector(upper ? QuadOf(m) : m)));
    return true;
}

// Q from Q and D
inline bool HostWide(TranslatorVisitor& v, u64 instruction, ExtReg d, ExtReg n, ExtReg m) {
    const bool upper = IsUpperHalf(m);
    instruction |= upper ? host_q : IR::HostVector::ReadsLower(1);
    const IR::U128 reg_n = v.ir.GetVector(n);
    v.ir.SetVector(d, v.ir.HostVector(instruction, reg_n, v.ir.GetVector(upper ? QuadOf(m) : m)));
    return true;
}

// D from Q
inline bool HostNarrow(TranslatorVisitor& v, u64 instruction, ExtReg d, ExtReg m) {
    v.ir.SetVector(d, v.ir.HostVector(IR::HostVector::clears_upper | instruction, v.ir.GetVector(m)));
    return true;
}

}  // namespace Dynarmic::A32
