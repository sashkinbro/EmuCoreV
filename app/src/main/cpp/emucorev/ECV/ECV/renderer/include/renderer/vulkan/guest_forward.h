// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// What the GPU has drawn lies in a mirror of the guest's memory. The guest sees it there only once it has been copied, and most of these
// pictures the CPU never looks at. So the guest's pages are closed instead, and the copy is made when somebody touches them. A picture that is
// touched every time is copied right away, as closing its pages would only cost faults.

#include <mem/functions.h>
#include <mem/util.h>
#include <util/align.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace renderer::vulkan {

class GuestForward {
public:
    struct Rows {
        const uint8_t *source = nullptr;
        Address first = 0;
        uint32_t stride = 0;
        uint32_t row_bytes = 0;
        uint32_t count = 0;

        uint64_t end() const { return static_cast<uint64_t>(first) + static_cast<uint64_t>(count - 1) * stride + row_bytes; }
        bool operator==(const Rows &) const = default;
    };

    struct Host {
        uint32_t page_size = 4096;
        // closes the pages for reads and writes; the callback comes with the first of them, while they are still closed for everybody
        std::function<bool(Address begin, uint32_t size, ProtectCallback touched, std::weak_ptr<void> owner)> close;
        // tells those who keep something made of these bytes that they are different now
        std::function<void(Address begin, uint32_t size)> tell;
        // writes into closed pages
        std::function<void(Address to, const uint8_t *from, uint32_t size)> write;
    };

    struct Counters {
        uint64_t deferred = 0, touched = 0, copied = 0;
    };

    void start(Host new_host) {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        shared->host = std::move(new_host);
        shared->running = true;
    }

    bool started() const {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        return shared->running;
    }

    // The GPU has finished these rows. Those who watch them are told once a read would already give the new picture.
    // False: the caller has to copy them now.
    bool defer(const Rows &rows) {
        if (!remember(rows))
            return false;
        shared->host.tell(rows.first, static_cast<uint32_t>(rows.end() - rows.first));
        return true;
    }

    // The mirror of this part goes away: whatever waits is copied
    void finish(uint64_t begin, uint64_t end) {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        std::erase_if(shared->ranges, [&](const std::shared_ptr<Range> &range) {
            if (range->begin >= end || range->end <= begin)
                return false;
            shared->copy(*range);
            return true;
        });
    }

    // The end of the renderer: the mirrors are gone and nobody waits for a picture any more
    void forget() {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        shared->ranges.clear();
    }

    Counters counters() const {
        const std::lock_guard<std::mutex> lock(shared->mutex);
        return shared->counters;
    }

    static constexpr size_t max_ranges = 64;
    static constexpr size_t max_pending = 16;
    static constexpr uint32_t touches_to_give_up = 2;
    static constexpr uint32_t scenes_to_copy = 120;

private:
    struct Range {
        Address begin = 0, end = 0;
        bool closed = false;
        std::vector<Rows> pending;
        uint32_t touched_in_a_row = 0;
        uint32_t copy_at_once = 0;
    };

    struct Shared {
        mutable std::mutex mutex;
        bool running = false;
        Host host;
        std::vector<std::shared_ptr<Range>> ranges;
        Counters counters;

        void copy(Range &range) {
            for (const Rows &rows : range.pending) {
                if (rows.stride == rows.row_bytes) {
                    host.write(rows.first, rows.source, rows.row_bytes * rows.count);
                } else {
                    for (uint32_t row = 0; row < rows.count; row++)
                        host.write(rows.first + row * rows.stride, rows.source + static_cast<size_t>(row) * rows.stride, rows.row_bytes);
                }
                counters.copied++;
            }
            range.pending.clear();
        }

        void open(Range &range) {
            if (!range.closed)
                return;
            copy(range);
            range.closed = false;
            range.touched_in_a_row++;
            counters.touched++;
        }
    };

    bool remember(const Rows &rows) {
        if (rows.count == 0 || rows.row_bytes == 0 || rows.end() > UINT32_MAX)
            return false;

        std::shared_ptr<Range> range;
        {
            const std::lock_guard<std::mutex> lock(shared->mutex);
            if (!shared->running)
                return false;
            range = find_or_add(rows);
            if (!range)
                return false;
            if (range->closed) {
                // nobody has looked since the last time
                range->touched_in_a_row = 0;
                if (std::find(range->pending.begin(), range->pending.end(), rows) == range->pending.end()) {
                    if (range->pending.size() == max_pending)
                        shared->copy(*range);
                    range->pending.push_back(rows);
                }
                shared->counters.deferred++;
                return true;
            }
            if (range->copy_at_once > 0) {
                range->copy_at_once--;
                return false;
            }
            if (range->touched_in_a_row >= touches_to_give_up) {
                // one try from time to time finds out when that has changed
                range->touched_in_a_row = touches_to_give_up - 1;
                range->copy_at_once = scenes_to_copy;
                return false;
            }
            range->pending.assign(1, rows);
            range->closed = true;
            shared->counters.deferred++;
        }
        // Not under the lock: a fault holds the one of the memory when it comes here. Until the pages are closed the guest sees what was there
        // before, which is right, as it has not been told yet that the GPU is ready.
        const bool closed = shared->host.close(range->begin, range->end - range->begin,
            [state = std::weak_ptr<Shared>(shared), weak = std::weak_ptr<Range>(range)](Address, bool) {
                const auto shared = state.lock();
                const auto range = weak.lock();
                if (shared && range) {
                    const std::lock_guard<std::mutex> lock(shared->mutex);
                    shared->open(*range);
                }
                return true;
            },
            range);
        if (closed)
            return true;
        const std::lock_guard<std::mutex> lock(shared->mutex);
        range->pending.clear();
        range->closed = false;
        return false;
    }

    std::shared_ptr<Range> find_or_add(const Rows &rows) {
        const Address begin = align_down(rows.first, shared->host.page_size);
        const uint64_t end = (rows.end() + shared->host.page_size - 1) / shared->host.page_size * shared->host.page_size;
        if (end > UINT32_MAX)
            return nullptr;
        std::vector<std::shared_ptr<Range>> &ranges = shared->ranges;
        for (const auto &range : ranges) {
            if (range->begin <= begin && end <= range->end)
                return range;
        }
        if (ranges.size() == max_ranges) {
            // an open one has nothing to copy
            const auto unused = std::find_if(ranges.begin(), ranges.end(), [](const auto &range) { return !range->closed; });
            if (unused == ranges.end())
                return nullptr;
            ranges.erase(unused);
        }
        ranges.push_back(std::make_shared<Range>(Range{ begin, static_cast<Address>(end) }));
        return ranges.back();
    }

    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
};

} // namespace renderer::vulkan
