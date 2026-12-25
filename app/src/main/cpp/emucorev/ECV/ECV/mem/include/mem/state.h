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

#include <mem/allocator.h>
#include <mem/arena_pins.h>
#include <mem/functions.h>
#include <mem/util.h>

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <vector>

struct AllocMemPage {
    uint32_t allocated : 4;
    uint32_t size : 28;
};

static_assert(sizeof(AllocMemPage) == 4);

typedef uint8_t *PagePtr;
typedef std::unique_ptr<uint8_t[], std::function<void(uint8_t *)>> Memory;
typedef std::unique_ptr<AllocMemPage[]> AllocPageTable;
typedef std::unique_ptr<PagePtr[]> PageTable;
typedef std::map<int, std::string> PageNameMap;

struct ProtectBlockInfo {
    uint32_t size = 0;
    ProtectCallback callback;
    std::weak_ptr<void> owner;
    bool has_owner = false;
    // Set: what the emulator itself writes (notify_external_write) is only reported here and the watch goes on. Not set: it is a write like
    // any other, `callback` gets it and the watch ends.
    std::function<void()> own_write;
};

// Pages whose bytes follow only when they are touched (close_pages). Apart from the segments above, which grow together where they
// overlap and open as a whole: here a touch opens one small piece.
struct ClosedPages {
    uint32_t size = 0;
    ProtectCallback touched;
    std::weak_ptr<void> owner;
};

struct ProtectSegmentInfo {
    std::vector<ProtectBlockInfo> blocks;
    uint32_t size = 0;
    MemPerm perm = MemPerm::None;
    size_t prune_threshold = 64;

    explicit ProtectSegmentInfo() = default;
    explicit ProtectSegmentInfo(uint32_t size, MemPerm perm)
        : size(size)
        , perm(perm) {
    }
};

typedef std::map<Address, ProtectSegmentInfo, std::greater<>> ProtectSegmentTrees;

struct MemExternalMapping {
    Address address;
    uint32_t size;
};

struct MemState {
    std::mutex generation_mutex;
    std::mutex protect_mutex;

    uint32_t host_page_size = 0;
    // keep freed guest pages committed instead of decommitting
    bool preserve_freed_pages = false;
    Memory memory;
    AllocPageTable alloc_table;
    BitmapAllocator allocator;
    ProtectSegmentTrees protect_tree;
    std::multimap<Address, ClosedPages> closed_pages; // may overlap; under protect_mutex
    // Asked before a closed page opens for whoever touches it: are its bytes there? With `may_wait` it comes without a lock and can wait for
    // them; false then: it has given up, the page opens as it is. The pointer is under protect_mutex.
    std::shared_ptr<const std::function<bool(Address, bool may_wait)>> before_open;

    // Release tracking for caches that trust write traps (a trap cannot see its memory being freed and
    // reallocated): free() stamps the 64 KiB granules of the released region with a new epoch.
    static constexpr uint32_t release_granule_shift = 16;
    std::atomic<uint64_t> release_epoch{ 0 };
    std::array<std::atomic<uint64_t>, (1ull << 32 >> release_granule_shift)> release_stamp{};

    PageNameMap page_name_map;

    bool use_page_table = false;
    PageTable page_table;
    std::map<uint64_t, MemExternalMapping, std::greater<>> external_mapping;
    mutable std::mutex external_mapping_mutex;
    mutable std::shared_mutex external_transition_mutex;
    // Code segments of the loaded modules (first address, one past the last): the game cannot write there, and whoever else does
    // invalidates the JIT there.
    std::map<Address, Address> constant_ranges;
    mutable std::shared_mutex constant_ranges_mutex;
    // 4 KiB guest pages (reference counted) that stay in the linear arena whatever the GPU mapping does, see pin_to_arena.
    mem_pins::ArenaPins arena_pins;
};
