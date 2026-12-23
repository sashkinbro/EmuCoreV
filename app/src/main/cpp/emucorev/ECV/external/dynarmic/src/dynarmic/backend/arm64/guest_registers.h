/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include <cstddef>

#include <mcl/stdint.hpp>
#include <oaknut/oaknut.hpp>

#include "dynarmic/backend/arm64/a32_jitstate.h"
#include "dynarmic/backend/arm64/abi.h"

namespace Dynarmic::Backend::Arm64 {

// R0-R12, SP and LR of the guest live in fixed host registers for as long as generated code runs: X7-X15 and X19-X24. A32JitState::regs
// is right only while C++ code runs: everything that leaves generated code stores them first and loads them again behind it.
constexpr int guest_register_count = 15;
constexpr int guest_registers_caller_saved = 9;

constexpr int HostRegisterOfGuest(size_t guest_reg) {
    return static_cast<int>(guest_reg < guest_registers_caller_saved ? guest_reg + 7 : guest_reg - guest_registers_caller_saved + 19);
}

// If the 4 GiB of the guest are aligned to 4 GiB, the upper half of the host register of SP always holds the upper half of their address. So
// it is SP for everything that looks at the W register, and a host pointer to the stack for everything that needs one.
constexpr int host_stack_pointer = HostRegisterOfGuest(13);

inline void EmitMakeStackPointer(oaknut::CodeGenerator& code) {
    code.ADD(oaknut::XReg{host_stack_pointer}, Xfastmem, oaknut::WReg{host_stack_pointer}, oaknut::AddSubExt::UXTW);
}

constexpr bool HoldsGuestRegister(int host_reg) {
    return (host_reg >= 7 && host_reg <= 15) || (host_reg >= 19 && host_reg <= 24);
}

// Q0-Q15 of the guest, and so all of S0-S31 and D0-D31, live in V16-V31 in the same way.
constexpr int guest_vector_count = 16;

constexpr int HostVectorOfGuest(size_t guest_reg) {
    return static_cast<int>(guest_reg) + 16;
}

constexpr bool HoldsGuestVector(int host_reg) {
    return host_reg >= 16;
}

namespace detail {
template<bool store>
void MoveGuestVectors(oaknut::CodeGenerator& code) {
    for (size_t i = 0; i < guest_vector_count; i += 2) {
        const oaknut::QReg a{HostVectorOfGuest(i)}, b{HostVectorOfGuest(i + 1)};
        const size_t offset = offsetof(A32JitState, ext_regs) + i * 16;
        if constexpr (store) {
            code.STP(a, b, Xstate, offset);
        } else {
            code.LDP(a, b, Xstate, offset);
        }
    }
}

template<bool store>
void MoveGuestRegisters(oaknut::CodeGenerator& code, size_t count) {
    const auto offset = [](size_t i) { return offsetof(A32JitState, regs) + i * sizeof(u32); };
    size_t i = 0;
    for (; i + 1 < count; i += 2) {
        const oaknut::WReg a{HostRegisterOfGuest(i)}, b{HostRegisterOfGuest(i + 1)};
        if constexpr (store) {
            code.STP(a, b, Xstate, offset(i));
        } else {
            code.LDP(a, b, Xstate, offset(i));
        }
    }
    if (i < count) {
        const oaknut::WReg a{HostRegisterOfGuest(i)};
        if constexpr (store) {
            code.STR(a, Xstate, offset(i));
        } else {
            code.LDR(a, Xstate, offset(i));
        }
    }
}
}  // namespace detail

inline void EmitStoreGuestRegisters(oaknut::CodeGenerator& code) {
    detail::MoveGuestRegisters<true>(code, guest_register_count);
    detail::MoveGuestVectors<true>(code);
}

inline void EmitLoadGuestRegisters(oaknut::CodeGenerator& code, bool sp_is_pointer) {
    detail::MoveGuestRegisters<false>(code, guest_register_count);
    detail::MoveGuestVectors<false>(code);
    if (sp_is_pointer) {
        EmitMakeStackPointer(code);
    }
}

// Behind a call of a function that does not change the state of the guest
inline void EmitReloadGuestRegisters(oaknut::CodeGenerator& code) {
    detail::MoveGuestRegisters<false>(code, guest_registers_caller_saved);
    detail::MoveGuestVectors<false>(code);
}

}  // namespace Dynarmic::Backend::Arm64
