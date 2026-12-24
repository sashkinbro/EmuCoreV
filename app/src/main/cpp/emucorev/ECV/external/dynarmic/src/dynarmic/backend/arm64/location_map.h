// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <new>
#include <utility>

namespace Dynarmic::Backend::Arm64 {

// A map for hundreds of thousands of guest locations that never stops to rearrange itself: all threads of the guest wait while it is changed,
// and a table that doubles its size takes a tenth of a second for that. Values stay where they are until they are erased.
template<typename T>
class LocationMap {
public:
    LocationMap()
            : heads(static_cast<std::uint32_t*>(std::calloc(bucket_count, sizeof(std::uint32_t)))) {
        if (!heads) {
            throw std::bad_alloc();
        }
    }

    T* Find(std::uint64_t location) {
        for (std::uint32_t i = heads[Bucket(location)]; i != 0; i = nodes[i - 1].next) {
            if (nodes[i - 1].location == location) {
                return &nodes[i - 1].value;
            }
        }
        return nullptr;
    }

    // The value there is already, or the new one; true if it is new
    std::pair<T*, bool> Insert(std::uint64_t location, const T& value) {
        if (T* const found = Find(location)) {
            return {found, false};
        }
        std::uint32_t& head = heads[Bucket(location)];
        std::uint32_t i = free;
        if (i != 0) {
            free = nodes[i - 1].next;
            nodes[i - 1] = {location, head, value};
        } else {
            nodes.push_back({location, head, value});
            i = static_cast<std::uint32_t>(nodes.size());
        }
        head = i;
        count++;
        return {&nodes[i - 1].value, true};
    }

    bool Erase(std::uint64_t location) {
        for (std::uint32_t* from = &heads[Bucket(location)]; *from != 0; from = &nodes[*from - 1].next) {
            const std::uint32_t i = *from;
            if (nodes[i - 1].location == location) {
                *from = nodes[i - 1].next;
                nodes[i - 1].next = free;
                free = i;
                count--;
                return true;
            }
        }
        return false;
    }

    void Clear() {
        std::memset(heads.get(), 0, bucket_count * sizeof(std::uint32_t));
        nodes.clear();
        free = 0;
        count = 0;
    }

    std::size_t Size() const { return count; }

private:
    static constexpr int bucket_bits = 18;
    static constexpr std::size_t bucket_count = std::size_t{1} << bucket_bits;
    static std::size_t Bucket(std::uint64_t location) {
        return static_cast<std::size_t>((location * 0x9E37'79B9'7F4A'7C15) >> (64 - bucket_bits));
    }

    struct Node {
        std::uint64_t location;
        std::uint32_t next;  // index + 1; also of the free ones
        T value;
    };
    struct Free {
        void operator()(void* p) const { std::free(p); }
    };
    std::unique_ptr<std::uint32_t[], Free> heads;  // index + 1. Pages that are never used take no memory.
    std::deque<Node> nodes;
    std::uint32_t free = 0;
    std::size_t count = 0;
};

}  // namespace Dynarmic::Backend::Arm64
