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

// Reference-counted set of 4 KiB guest pages that must stay in the linear arena when the GPU maps the memory around them
// (pin_to_arena in mem/functions.h). Header-only and free of emulator types so it is covered by the core host tests.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace mem_pins {

constexpr uint32_t page_size = 4096;

class ArenaPins {
public:
    // Pins every page touched by [addr, addr + size).
    void add(uint32_t addr, uint32_t size) {
        if (size == 0)
            return;
        const std::lock_guard<std::mutex> lock(mutex_);
        for (uint32_t page = addr / page_size; page <= last_page(addr, size); page++)
            pages_[page]++;
    }

    // Drops one reference of every page touched by [addr, addr + size); pages never pinned are ignored.
    void remove(uint32_t addr, uint32_t size) {
        if (size == 0)
            return;
        const std::lock_guard<std::mutex> lock(mutex_);
        for (uint32_t page = addr / page_size; page <= last_page(addr, size); page++) {
            const auto it = pages_.find(page);
            if (it != pages_.end() && --it->second == 0)
                pages_.erase(it);
        }
    }

    // The memory was freed: whatever pinned it is gone, whatever reference count it had.
    void erase_pages(uint32_t first_page, uint32_t count) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (pages_.empty())
            return;
        for (uint32_t i = 0; i < count; i++)
            pages_.erase(first_page + i);
    }

    bool contains(uint32_t page) const {
        const std::lock_guard<std::mutex> lock(mutex_);
        return !pages_.empty() && pages_.contains(page);
    }

    // Calls fn(address, size) for each maximal run of the pages of [addr, addr + size) that is not pinned.
    template <class Fn>
    void for_each_unpinned_run(uint32_t addr, uint32_t size, Fn &&fn) const {
        uint64_t run_start = addr;
        const uint64_t end = uint64_t{ addr } + size;
        for (uint64_t cur = addr; cur < end; cur += page_size) {
            if (contains(static_cast<uint32_t>(cur / page_size))) {
                if (cur > run_start)
                    fn(static_cast<uint32_t>(run_start), static_cast<uint32_t>(cur - run_start));
                run_start = cur + page_size;
            }
        }
        if (end > run_start)
            fn(static_cast<uint32_t>(run_start), static_cast<uint32_t>(end - run_start));
    }

    // Copies guest bytes [address, address + size) into out the way the guest sees them. mapped_source(page_address) returns the
    // host copy of that page held by a GPU mapping, or null. Pinned pages are authoritative in the arena (the mapped copy is
    // stale), so they are read from there whatever the mapping says.
    template <class MappedSource>
    void read_guest_bytes(const uint8_t *arena, uint32_t address, uint8_t *out, size_t size, MappedSource &&mapped_source) const {
        size_t done = 0;
        while (done < size) {
            const uint32_t current = address + static_cast<uint32_t>(done);
            const size_t chunk = std::min<size_t>(size - done, page_size - (current & (page_size - 1)));
            const uint8_t *source = contains(current / page_size) ? nullptr : mapped_source(current);
            std::memcpy(out + done, source ? source : arena + current, chunk);
            done += chunk;
        }
    }

private:
    static uint32_t last_page(uint32_t addr, uint32_t size) {
        return static_cast<uint32_t>((uint64_t{ addr } + size - 1) / page_size);
    }

    mutable std::mutex mutex_;
    std::unordered_map<uint32_t, uint32_t> pages_;
};

} // namespace mem_pins
