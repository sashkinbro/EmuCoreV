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

// Host stand-ins for the guest-memory helpers and scheduler hooks the NGS setup and update code calls. The benchmark keeps guest memory in one
// flat host buffer (MemState::memory, no page table) of ngs_bench_guest_bytes bytes.
#include <mem/functions.h>
#include <mem/state.h>

extern const unsigned ngs_bench_guest_bytes;

bool is_valid_addr(const MemState &state, Address addr) {
    return addr != 0 && addr < ngs_bench_guest_bytes;
}

Address host_to_guest(const MemState &state, const void *host) {
    return static_cast<Address>(reinterpret_cast<const uint8_t *>(host) - state.memory.get());
}

// The flat buffer never moves, so there is nothing to keep in the arena.
void pin_to_arena(const MemState &, Address, uint32_t) {}
void unpin_from_arena(const MemState &, Address, uint32_t) {}

// Only called while an update waits for a guest-held NGS lock; the benchmark has no guest threads.
void guest_sched_release_for_block();
void guest_sched_release_for_block() {}
