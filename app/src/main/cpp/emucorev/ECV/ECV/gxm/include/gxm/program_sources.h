// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <mem/util.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace gxm {

// The copies of guest shader programs that are in use. Programs made from the same bytes at the same address share one copy; a copy goes away
// with its last user.
class ProgramSources {
public:
    using Source = std::shared_ptr<const std::vector<uint8_t>>;

    explicit ProgramSources(uint64_t max_total)
        : max_total(max_total) {}

    // Null if all the copies together would become larger than the limit
    Source get(Address address, const uint8_t *bytes, uint32_t size) {
        const std::lock_guard lock(mutex);
        const auto [first, last] = sources.equal_range(address);
        for (auto it = first; it != last;) {
            const Source source = it->second.lock();
            if (!source) {
                it = sources.erase(it);
                continue;
            }
            if (source->size() == size && std::memcmp(source->data(), bytes, size) == 0)
                return source;
            ++it;
        }
        if (total->load(std::memory_order_relaxed) + size > max_total)
            return {};

        if (sources.size() >= clean_at) {
            std::erase_if(sources, [](const auto &entry) { return entry.second.expired(); });
            clean_at = sources.size() * 2 + 256;
        }
        total->fetch_add(size, std::memory_order_relaxed);
        const Source source(new std::vector<uint8_t>(bytes, bytes + size), [total = total](const std::vector<uint8_t> *gone) {
            total->fetch_sub(gone->size(), std::memory_order_relaxed);
            delete gone;
        });
        sources.emplace(address, source);
        return source;
    }

private:
    const uint64_t max_total;
    std::mutex mutex;
    std::unordered_multimap<Address, std::weak_ptr<const std::vector<uint8_t>>> sources;
    size_t clean_at = 256;
    // outlives this object: a copy may be freed later
    std::shared_ptr<std::atomic<uint64_t>> total = std::make_shared<std::atomic<uint64_t>>(0);
};

} // namespace gxm
