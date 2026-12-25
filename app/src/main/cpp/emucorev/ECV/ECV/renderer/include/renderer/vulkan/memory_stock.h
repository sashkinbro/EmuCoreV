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

// Memory blocks kept ready, so that the thread that draws does not wait for the driver.
//
// The kernel clears every page it gives: a block of 256 MB stands for 50-150 ms, one of 32 MB for 6-12. Images and buffers are cut out of
// blocks (VMA), and the one that finds the last block full pays for the next. Here a helper thread takes the next block of a kind as soon as
// the one before is in use, and gives the blocks back that are no longer needed.
// Pure logic: how a block is taken from and given to the driver comes from outside (memory_stock_tests.cpp).

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace renderer::vulkan {

struct MemoryKind {
    uint32_t type = 0;
    uint32_t flags = 0;
    uint64_t size = 0;
    bool operator==(const MemoryKind &) const = default;
};

// Bytes of an ordinary block. What is larger than half of it gets memory of its own, so the blocks grow with the surfaces of a scaled picture.
constexpr uint64_t memory_block_bytes(const float res_multiplier) {
    constexpr uint64_t mib = 1024 * 1024;
    return res_multiplier <= 1.0f ? 32 * mib : res_multiplier <= 2.0f ? 64 * mib : 128 * mib;
}

template <typename Memory>
class MemoryStock {
public:
    using Take = std::function<bool(const MemoryKind &, Memory &)>;
    using GiveBack = std::function<void(const Memory &)>;

    MemoryStock() = default;
    MemoryStock(const MemoryStock &) = delete;
    MemoryStock &operator=(const MemoryStock &) = delete;
    ~MemoryStock() { stop(); }

    // on_thread runs first on the helper thread (its name and priority)
    void start(const uint64_t block_bytes, Take take, GiveBack give_back, std::function<void()> on_thread = {}) {
        stop();
        block_bytes_ = block_bytes;
        take_ = std::move(take);
        give_back_ = std::move(give_back);
        stopping_ = false;
        thread_ = std::thread([this, on_thread = std::move(on_thread)] {
            if (on_thread)
                on_thread();
            run();
        });
    }

    // Gives everything back that nobody uses. Blocks in use can still be released: the caller then does it itself.
    void stop() {
        {
            const std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_all();
        if (thread_.joinable())
            thread_.join();
        for (const Shelf &shelf : shelves_) {
            if (shelf.ready)
                give_back_(shelf.block);
        }
        for (const Memory &block : unwanted_)
            give_back_(block);
        shelves_.clear();
        unwanted_.clear();
        in_use_.clear();
    }

    // A block of this kind that is ready. false: the caller takes one from the driver and tells about it (taken).
    bool pick(const MemoryKind &kind, Memory &block) {
        bool found = false;
        {
            const std::lock_guard lock(mutex_);
            // blocks double until they have their full size: the first full one is prepared while the half one is taken
            if (stopping_ || (kind.size != block_bytes_ && kind.size * 2 != block_bytes_))
                return false;
            Shelf &shelf = shelf_of({ kind.type, kind.flags, block_bytes_ });
            if (shelf.ready && kind.size == block_bytes_) {
                block = shelf.block;
                shelf.ready = false;
                in_use_.push_back(block);
                found = true;
            }
            shelf.wanted = true;
        }
        wake_.notify_one();
        return found;
    }

    void taken(const MemoryKind &kind, const Memory &block) {
        const std::lock_guard lock(mutex_);
        if (!stopping_ && kind.size == block_bytes_)
            in_use_.push_back(block);
    }

    // true: the helper gives it back. false: not one of the full blocks, the caller does it.
    bool release(const Memory &block) {
        {
            const std::lock_guard lock(mutex_);
            const auto it = std::find(in_use_.begin(), in_use_.end(), block);
            if (stopping_ || it == in_use_.end())
                return false;
            *it = in_use_.back();
            in_use_.pop_back();
            unwanted_.push_back(block);
        }
        wake_.notify_one();
        return true;
    }

private:
    struct Shelf {
        MemoryKind kind;
        Memory block{};
        bool ready = false;
        bool wanted = false;
    };

    Shelf &shelf_of(const MemoryKind &kind) {
        for (Shelf &shelf : shelves_) {
            if (shelf.kind == kind)
                return shelf;
        }
        return shelves_.emplace_back(Shelf{ .kind = kind });
    }

    void run() {
        std::unique_lock lock(mutex_);
        while (!stopping_) {
            if (!unwanted_.empty()) {
                const Memory block = unwanted_.back();
                unwanted_.pop_back();
                lock.unlock();
                give_back_(block);
                lock.lock();
                continue;
            }
            const auto next = std::find_if(shelves_.begin(), shelves_.end(), [](const Shelf &shelf) { return shelf.wanted; });
            if (next == shelves_.end()) {
                wake_.wait(lock);
                continue;
            }
            next->wanted = false; // no memory: tried again when the next block is asked for
            if (next->ready)
                continue;
            const MemoryKind kind = next->kind;
            lock.unlock();
            Memory block{};
            const bool taken = take_(kind, block);
            lock.lock();
            if (taken) {
                Shelf &shelf = shelf_of(kind); // the shelves may have moved
                shelf.block = block;
                shelf.ready = true;
            }
        }
    }

    uint64_t block_bytes_ = 0;
    Take take_;
    GiveBack give_back_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::thread thread_;
    std::vector<Shelf> shelves_;
    std::vector<Memory> in_use_;
    std::vector<Memory> unwanted_;
    bool stopping_ = true;
};

} // namespace renderer::vulkan
