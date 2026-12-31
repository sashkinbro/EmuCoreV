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

#pragma once

#include <kernel/types.h>

#include <kernel/kernel_arith.h>

#include <algorithm>
#include <chrono>
#include <expected>

// Returned instead of a result when the waiting thread exits or is being deleted. The guest never sees it.
struct ThreadExiting {};

// Result of a wait: a guest return code, or ThreadExiting.
using WaitResult = std::expected<SceInt32, ThreadExiting>;

using Deadline = std::chrono::steady_clock::time_point;

// What a waiting thread is blocked on, as sceKernelGetThreadInfo reports it.
struct WaitTarget {
    // One of SCE_KERNEL_WAITTYPE_*, or 0 if not waiting
    SceUInt32 type = 0;
    // UID of the object waited on, or 0 if there is none
    SceUID id = 0;
};

// Converts a guest timeout in microseconds into a deadline. A null timeout waits forever.
inline Deadline deadline_from(const SceUInt32 *timeout) {
    if (!timeout)
        return Deadline::max();
    return std::chrono::steady_clock::now() + std::chrono::microseconds(*timeout);
}

// When a wait that begins now and has a deadline really gives up: never sooner than the shortest sleep there is, unless it has no time at all.
// What is left of the time (writeback_timeout) counts to the deadline itself all the same (measured, program twin65).
inline Deadline expiry_of(Deadline deadline) {
    if (deadline == Deadline::max())
        return deadline;
    const Deadline now = std::chrono::steady_clock::now();
    return deadline <= now ? deadline : std::max(deadline, now + std::chrono::microseconds(kernel_arith::MIN_THREAD_DELAY_US));
}

// Writes the time left before the deadline back to a guest timeout.
inline void writeback_timeout(SceUInt32 *timeout, Deadline deadline) {
    if (!timeout || deadline == Deadline::max())
        return;
    const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now()).count();
    *timeout = left > 0 ? static_cast<SceUInt32>(left) : 0;
}

// Turns a wait result into the value returned to the guest.
// ThreadExiting becomes SCE_KERNEL_OK, which the guest never sees: after the HLE call returns,
// run_loop sees the exit or delete request and stops the thread before the next guest instruction.
inline SceInt32 guest_result(WaitResult r) {
    return r.value_or(SCE_KERNEL_OK);
}
