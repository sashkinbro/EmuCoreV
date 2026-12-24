/* This file is part of the dynarmic project.
 * Copyright (c) 2021 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <array>

#include <mcl/stdint.hpp>

#include "dynarmic/frontend/A32/a32_location_descriptor.h"
#include "dynarmic/interface/versioned_monitor.h"
#include "dynarmic/ir/location_descriptor.h"

namespace Dynarmic::A32 {
struct UserCallbacks;
struct UserConfig;
}  // namespace Dynarmic::A32

namespace Dynarmic::Backend::Arm64 {

class ThreadCode;

struct A32JitState {
    u32 cpsr_nzcv = 0;
    u32 cpsr_q = 0;
    u32 cpsr_jaifm = 0;
    u32 cpsr_ge = 0;

    u32 fpsr = 0;
    u32 fpsr_nzcv = 0;

    std::array<u32, 16> regs{};

    u32 upper_location_descriptor;

    alignas(16) std::array<u32, 64> ext_regs{};

    // The exclusive monitor (versioned_monitor.h); the emitted code reaches all of it with load and store pairs
    VersionedMonitor::Reservation exclusive{};
    const void* exclusive_counters = nullptr;

    // The code is the same for all threads: this is what it needs to know of the one it runs for
    A32::UserCallbacks* callbacks = nullptr;
    const A32::UserConfig* conf = nullptr;
    const void* coprocessor_data = nullptr;
    ThreadCode* thread_code = nullptr;
    void* fast_dispatch_table = nullptr;
    std::array<const void*, 2> code_tables{};  // CodeTable, of all threads: one for each mode
    void* return_stack = nullptr;

    u32 Cpsr() const;
    void SetCpsr(u32 cpsr);

    u32 Fpscr() const;
    void SetFpscr(u32 fpscr);

    IR::LocationDescriptor GetLocationDescriptor() const {
        return IR::LocationDescriptor{regs[15] | (static_cast<u64>(upper_location_descriptor) << 32)};
    }
};

}  // namespace Dynarmic::Backend::Arm64
