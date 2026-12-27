// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <optional>
#include <utility>

namespace renderer {

/**
 * Fences that tell when the display gives a picture back. A frame drawn into a picture that is still on the screen stands in the queue of
 * the GPU until then, and every later one behind it: the GPU does nothing in that time, it must not be counted as its work.
 *
 * The render thread takes a slot, hands its fence over with the request for a picture and arms it. The thread that waits for the GPU looks
 * at the fence and lets go of it, signalled or not. A slot is taken again only when nobody looks at it and its fence has been signalled.
 */
template <size_t N>
class ReleaseSlots {
public:
    struct Slot {
        size_t index;
        bool used; // its fence has been signalled and must be reset
    };

    /** Render thread. [signalled](index): the fence of an armed slot has been signalled. None free: this frame goes without. */
    template <typename Signalled>
    std::optional<Slot> take(Signalled &&signalled) {
        for (size_t n = 0; n < N; n++) {
            const size_t i = (next_ + n) % N;
            if (watched_[i].load(std::memory_order_acquire) || (armed_[i] && !signalled(i)))
                continue;
            next_ = (i + 1) % N;
            return Slot{ i, std::exchange(armed_[i], false) };
        }
        return std::nullopt;
    }
    /** Render thread: the fence is on its way to be signalled, and the waiting thread is about to hear of it. */
    void arm(size_t index) {
        armed_[index] = true;
        watched_[index].store(true, std::memory_order_release);
    }
    /** Waiting thread (or whoever drops the request unread): does not touch the fence any more. */
    void let_go(size_t index) { watched_[index].store(false, std::memory_order_release); }

private:
    std::array<bool, N> armed_{}; // render thread only
    std::array<std::atomic<bool>, N> watched_{};
    size_t next_ = 0;
};

} // namespace renderer
