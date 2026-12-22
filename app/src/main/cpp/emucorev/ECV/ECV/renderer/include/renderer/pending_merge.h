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

// Worker caches waiting to be merged into the main driver cache (no emulator dependencies, unit tested on the host).
// The merge needs the main cache for itself while every compile holds it shared, so a thread that must not wait only merges
// when nobody uses the cache. Otherwise everything stays recorded here, the worker caches keep their content (and collect
// more), and the next attempt merges all of it. Not synchronised: the owner of the worker caches guards it.

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <shared_mutex>
#include <unordered_set>
#include <vector>

namespace renderer {

class PendingMerge {
public:
    // worker cache `slot` holds the driver data of pipeline `key`
    void add(size_t slot, uint64_t key) {
        if (slot >= dirty.size())
            dirty.resize(slot + 1, false);
        dirty[slot] = true;
        keys.insert(key);
    }

    bool empty() const { return keys.empty(); }
    // the driver data of this pipeline is not in the main cache yet
    bool contains(uint64_t key) const { return keys.contains(key); }

    // merge(slots) runs with cache_mutex held exclusively. wait: block until the cache is free, else give up when it is in use.
    // Returns false when it gave up; then, and when merge throws, everything is still pending.
    template <typename Merge>
    bool run(std::shared_mutex &cache_mutex, bool wait, Merge &&merge) {
        if (empty())
            return true;
        std::unique_lock<std::shared_mutex> lock(cache_mutex, std::defer_lock);
        if (wait)
            lock.lock();
        else if (!lock.try_lock())
            return false;
        std::vector<size_t> slots;
        for (size_t i = 0; i < dirty.size(); i++)
            if (dirty[i])
                slots.push_back(i);
        merge(slots);
        clear();
        return true;
    }

    void clear() {
        dirty.clear();
        keys.clear();
    }

private:
    std::vector<bool> dirty;
    std::unordered_set<uint64_t> keys;
};

} // namespace renderer
