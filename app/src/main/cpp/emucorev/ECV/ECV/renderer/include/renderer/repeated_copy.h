// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// Copies of guest memory that a game makes again and again although neither side has changed (a stored picture that is put back every
// frame). After such a copy both sides are watched: as long as nobody writes there, the next one has nothing to do.

#include <mem/util.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace renderer {

class RepeatedCopies {
public:
    // Below that a copy costs less than to watch it
    static constexpr uint32_t min_size = 256 * 1024;
    static constexpr size_t max_known = 8;
    static constexpr uint32_t failures_to_give_up = 2;
    static constexpr uint32_t copies_until_next_try = 120;

    // Both sides still hold what this copy would write
    bool is_done(const Address from, const Address to, const uint32_t size) {
        Known *const known = find(from, to, size);
        if (!known || !known->changed || known->changed->load(std::memory_order_acquire))
            return false;
        known->failures = 0;
        known->used = ++now;
        return true;
    }

    // The copy has just been made. watch(first, size, changed): sets `changed` at the first write there, whoever does it;
    // same(): whether both sides are equal, asked once they are watched, as somebody may have written before.
    template <typename Watch, typename Same>
    void made(const Address from, const Address to, const uint32_t size, Watch &&watch, Same &&same) {
        if (size < min_size || (from < static_cast<uint64_t>(to) + size && to < static_cast<uint64_t>(from) + size))
            return;
        Known *known = find(from, to, size);
        if (!known) {
            // the first time says nothing
            if (all.size() == max_known) {
                size_t oldest = 0;
                for (size_t i = 1; i < all.size(); i++) {
                    if (all[i].used < all[oldest].used)
                        oldest = i;
                }
                all.erase(all.begin() + oldest);
            }
            all.push_back({ from, to, size });
            all.back().used = ++now;
            return;
        }
        known->used = ++now;
        if (known->wait > 0) {
            known->wait--;
            return;
        }
        if (known->changed && ++known->failures >= failures_to_give_up) {
            known->failures = failures_to_give_up - 1;
            known->wait = copies_until_next_try;
            known->changed.reset();
            return;
        }
        known->changed = std::make_shared<std::atomic<bool>>(false);
        watch(from, size, known->changed);
        watch(to, size, known->changed);
        if (!same())
            known->changed->store(true, std::memory_order_release);
    }

private:
    struct Known {
        Address from = 0, to = 0;
        uint32_t size = 0;
        std::shared_ptr<std::atomic<bool>> changed; // null: not watched
        uint32_t failures = 0;                      // in a row
        uint32_t wait = 0;                          // copies until it is watched again
        uint64_t used = 0;
    };

    Known *find(const Address from, const Address to, const uint32_t size) {
        for (Known &known : all) {
            if (known.from == from && known.to == to && known.size == size)
                return &known;
        }
        return nullptr;
    }

    std::vector<Known> all;
    uint64_t now = 0;
};

} // namespace renderer
