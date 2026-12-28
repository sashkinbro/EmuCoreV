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

#include <mem/block.h>
#include <mem/util.h>

#include <functional>
#include <string>

struct MemState;

typedef std::function<bool(uint8_t *addr, bool write)> AccessViolationHandler;

constexpr Address user_main_memory_start = 0x80000000U;

// Permission when protecting a memory range
// Note: WriteOnly is actually not supported (ReadWrite used instead)
enum struct MemPerm {
    None = 0,
    ReadOnly = 1 << 0,
    WriteOnly = 1 << 1,
    ReadWrite = ReadOnly | WriteOnly
};

constexpr MemPerm most_restrictive_perm(MemPerm a, MemPerm b) {
    if (a == MemPerm::None || b == MemPerm::None)
        return MemPerm::None;
    if (a == MemPerm::ReadOnly || b == MemPerm::ReadOnly)
        return MemPerm::ReadOnly;
    if (a == MemPerm::WriteOnly || b == MemPerm::WriteOnly)
        return MemPerm::WriteOnly;
    return MemPerm::ReadWrite;
}

bool init(MemState &state, const bool use_page_table);
void deinit_mem(MemState &state);
Address alloc(MemState &state, uint32_t size, const char *name, Address start_addr = user_main_memory_start);
Address alloc_aligned(MemState &state, uint32_t size, const char *name, unsigned int alignment, Address start_addr = user_main_memory_start);
void protect_inner(MemState &state, Address addr, uint32_t size, const MemPerm perm);
void unprotect_inner(MemState &state, Address addr, uint32_t size);
bool add_protect(MemState &state, Address addr, const uint32_t size, const MemPerm perm, const ProtectCallback &callback, std::weak_ptr<void> owner = {},
    std::function<void()> own_write = {});
// Closes whole host pages, at most max_closed_size of them, for reads and writes. `touched` comes with the first access, while they are
// still closed for everybody; then they open again (or to what the segments of add_protect allow).
constexpr uint32_t max_closed_size = 0x10000;
void close_pages(MemState &state, Address addr, uint32_t size, ProtectCallback touched, std::weak_ptr<void> owner);
// Writes into guest pages whatever their protection is, which stays as it is: nobody gets to see half of it. Not on every host, ask before.
bool can_write_closed_pages();
void write_closed_pages(MemState &state, Address addr, const uint8_t *src, uint32_t size);
void read_closed_pages(MemState &state, Address addr, uint8_t *dst, uint32_t size);
void open_access_parent_protect_segment(MemState &state, Address addr);
void close_access_parent_protect_segment(MemState &state, Address addr);
void add_external_mapping(MemState &mem, Address addr, uint32_t size, uint8_t *addr_ptr);
void remove_external_mapping(MemState &mem, uint8_t *addr_ptr, uint32_t size);
// Host objects that keep raw host pointers to guest memory (NGS systems, racks and voices are constructed in place) must live in the
// linear arena: a GPU mapping of a range containing them moves the bytes to the mapped buffer and zeroes the arena, so every pointer
// taken before the mapping reads zeros. Pinned pages are moved back to the arena if they are mapped and skipped by later mappings.
// Reference counted; free() of a page drops its pins.
// (const: the HLE state that owns these objects only has the const view of guest memory, like Ptr::get)
void pin_to_arena(const MemState &mem, Address addr, uint32_t size);
void unpin_from_arena(const MemState &mem, Address addr, uint32_t size);
bool is_protecting(MemState &state, Address addr, MemPerm *perm = nullptr);
// current release epoch, and whether any of [begin, end) was freed after `epoch` was read
uint64_t release_epoch_now(const MemState &state);
bool released_since(const MemState &state, Address begin, Address end, uint64_t epoch);
bool is_valid_addr(const MemState &state, Address addr);
// Memory that only changes together with an invalidation of the JIT (MemState::constant_ranges)
void add_constant_range(MemState &state, Address start, uint32_t size);
void remove_constant_range(MemState &state, Address start);
void clear_constant_ranges(MemState &state);
bool is_constant(const MemState &state, Address addr);
bool is_valid_addr_synced(MemState &state, Address addr);
Address host_to_guest(const MemState &state, const void *host);
bool is_valid_addr_range(const MemState &state, Address start, Address end);
bool debug_safe_copy_guest(const MemState &state, Address addr, void *dst, uint32_t size);
bool debug_safe_write_guest(MemState &state, Address addr, const void *src, uint32_t size);
bool handle_access_violation(MemState &state, uint8_t *addr, bool write) noexcept;
#ifndef _WIN32
// Dynarmic::FaultHook: a data access to a guest page that is only write/read-protected for the renderer. True: open now, retry.
bool resolve_guest_access_fault(int sig, void *info, void *context) noexcept;
#endif
bool test_arm64_atomics_on(void *ptr);
// Start-up probe of a host page (zero-copy mapping self-test): a read of a PROT_NONE page and a write to a read-only page fault at
// the accessed address, the write does not land, and the page works again once unprotected. False when the probe could not run.
bool probe_host_page_traps(uint8_t *page, size_t page_size, bool &read_trap, bool &write_trap);
// The GPU wrote [addr, addr + size) of guest RAM directly (zero-copy mapping): the protected segments overlapping it get the write
// fault a CPU write would have raised (texture/surface write traps), then open. Callers set the surface cache's internal-write flag.
// Closed pages (close_pages) stay closed.
void notify_external_write(MemState &state, Address addr, uint32_t size);
void set_fault_context_provider(std::string (*provider)());
void memcpy_to_guest(MemState &mem, Address dst, const void *src, uint32_t size);
void memcpy_from_guest(MemState &mem, void *dst, Address src, uint32_t size);
// Memory of the program, placed as the console places it (mem/guest_layout.h). at_end: at the end of the lowest hole that fits.
Address alloc_program(MemState &state, uint32_t size, const char *name, uint32_t alignment = 0, bool at_end = false);
// Makes two blocks of one, the first is one page. Returns the second.
Address split_first_page(MemState &state, Address address);
Block alloc_block(MemState &mem, uint32_t size, const char *name, Address start_addr = user_main_memory_start);
Address alloc_at(MemState &state, Address address, uint32_t size, const char *name);
Address try_alloc_at(MemState &state, Address address, uint32_t size, const char *name);
void free(MemState &state, Address address);
uint32_t mem_available(MemState &state);
const char *mem_name(Address address, MemState &state);
