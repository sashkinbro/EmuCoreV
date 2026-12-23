/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <array>

#include <mcl/stdint.hpp>

namespace Dynarmic::Backend::Arm64 {

#ifdef _MSC_VER
#    pragma warning(push)
#    pragma warning(disable : 4324)  // Structure was padded due to alignment specifier
#endif

constexpr size_t SpillCount = 64;

// Return stack: every guest call pushes {value of its LR, host address behind its BL}, a guest return pops one entry and returns to that
// host address with RET when LR matches, so the return prediction of the host works for the guest. Xrsb points behind the last entry.
// Below its base lies an entry that never matches: a return
// without a call ends there and takes the way of a return that does not match, which puts the pointer right again.
struct alignas(16) RSBEntry {
    u64 guest_lr;
    u64 code_ptr;
};

// Behind the last entry comes memory that faults: starting anew when the stack is full costs the calls nothing. Whole pages of any size.
constexpr size_t RSBSize = 16 * 1024;
constexpr size_t RSBCount = RSBSize / sizeof(RSBEntry);

struct alignas(16) StackLayout {
    std::array<std::array<u64, 2>, SpillCount> spill;

    u64 rsb_base;
    u64 entry_point;

    s64 cycles_to_run;

    u32 save_host_fpcr;

    bool check_bit;
};

#ifdef _MSC_VER
#    pragma warning(pop)
#endif

static_assert(sizeof(StackLayout) % 16 == 0);

}  // namespace Dynarmic::Backend::Arm64
