// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <renderer/commands.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>

namespace renderer {

// Where the commands of an immediate context live. One thread of the guest records them, the render thread gives them back in the same order,
// so both only count. A frame of a heavy game is many thousands of commands: more than fit into the ring memory the game gives to GXM, and
// memory from the heap for each of them (taken in one thread, given back in another) costs more than to record it.
class CommandRing {
public:
    static constexpr size_t capacity = 1 << 14;

    CommandRing()
        : slots(std::make_unique<Slot[]>(capacity)) {}

    // nullptr: all of them are in use
    Command *allocate() {
        if (next - known_released == capacity) {
            known_released = released.load(std::memory_order_acquire);
            if (next - known_released == capacity)
                return nullptr;
        }
        return new (slots[next++ % capacity].bytes) Command;
    }

    // The oldest one is free again. For one thread at a time.
    void release() {
        released.store(released.load(std::memory_order_relaxed) + 1, std::memory_order_release);
    }

private:
    static constexpr size_t cache_line = 64;
    static_assert(sizeof(Command) == cache_line);
    struct alignas(cache_line) Slot {
        uint8_t bytes[sizeof(Command)];
    };

    const std::unique_ptr<Slot[]> slots;
    alignas(cache_line) size_t next = 0;
    size_t known_released = 0;
    alignas(cache_line) std::atomic<size_t> released{ 0 };
};

// The next commands were most likely recorded right behind this one, by another core
inline void prefetch_commands_behind(const Command *cmd) {
    __builtin_prefetch(cmd + 8);
}

} // namespace renderer
