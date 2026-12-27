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
#include <utility>

namespace renderer {

// Where the commands of an immediate context live. One thread of the guest records them, the render thread gives them back in the same order,
// so both only count. A frame of a heavy game is many thousands of commands: more than fit into the ring memory the game gives to GXM, and
// memory from the heap for each of them (taken in one thread, given back in another) costs more than to record it.
// A game whose frame does not fit gets a ring twice as large behind the full one, which goes away once its last command came back: Jak and
// Daxter had taken every command behind the first 16384 from the heap, all over the memory.
class CommandRing {
public:
    static constexpr size_t first_capacity = 1 << 14;
    static constexpr size_t max_capacity = 1 << 17;

    CommandRing()
        : front(new Ring(first_capacity))
        , back(front) {}
    ~CommandRing() {
        while (front)
            delete std::exchange(front, front->behind.load(std::memory_order_acquire));
    }
    CommandRing(const CommandRing &) = delete;
    CommandRing &operator=(const CommandRing &) = delete;

    // nullptr: all of them are in use and no larger ring is allowed
    Command *allocate() {
        if (Command *const command = back->allocate())
            return command;
        if (back->capacity >= max_capacity)
            return nullptr;
        Ring *const larger = new Ring(back->capacity * 2);
        back->behind.store(larger, std::memory_order_release); // nobody takes from the full one any more
        back = larger;
        return back->allocate();
    }

    // This one is free again. For one thread at a time.
    void release(const Command *command) {
        Ring *ring = front;
        while (!ring->holds(command))
            ring = ring->behind.load(std::memory_order_acquire);
        ring->released.store(ring->released.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        // Relaxed: an acquiring load right behind a releasing store makes the core wait for that store, here once per command.
        while (Ring *const behind = front->behind.load(std::memory_order_relaxed)) {
            std::atomic_thread_fence(std::memory_order_acquire);
            if (front->released.load(std::memory_order_relaxed) != front->next)
                break;
            delete std::exchange(front, behind);
        }
    }

    // how many the ring in use holds
    size_t capacity() const { return back->capacity; }

private:
    static constexpr size_t cache_line = 64;
    static_assert(sizeof(Command) == cache_line);
    struct alignas(cache_line) Slot {
        uint8_t bytes[sizeof(Command)];
    };

    struct Ring {
        explicit Ring(const size_t size)
            : capacity(size)
            , slots(std::make_unique<Slot[]>(size)) {}

        Command *allocate() {
            if (next - known_released == capacity) {
                known_released = released.load(std::memory_order_acquire);
                if (next - known_released == capacity)
                    return nullptr;
            }
            return new (slots[next++ % capacity].bytes) Command;
        }

        bool holds(const Command *command) const {
            return reinterpret_cast<uintptr_t>(command) - reinterpret_cast<uintptr_t>(slots.get()) < capacity * sizeof(Slot);
        }

        const size_t capacity; // a power of two
        const std::unique_ptr<Slot[]> slots;
        alignas(cache_line) size_t next = 0; // the recording thread; final once there is a ring behind
        size_t known_released = 0;
        alignas(cache_line) std::atomic<size_t> released{ 0 };
        std::atomic<Ring *> behind{ nullptr };
    };

    alignas(cache_line) Ring *front; // the thread that gives them back
    alignas(cache_line) Ring *back; // the thread that records
};

// The next commands were most likely recorded right behind this one, by another core
inline void prefetch_commands_behind(const Command *cmd) {
    __builtin_prefetch(cmd + 8);
}

} // namespace renderer
