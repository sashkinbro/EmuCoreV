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

// Reuse of an immediate context's default uniform rings (sceGxmReserve{Vertex,Fragment}DefaultUniformBuffer).
//
// The GPU reads a default uniform buffer when it executes the scene, not when the draw is issued. A ring allocation may therefore
// only reuse bytes once every scene that was given them has been executed; until then the reservation waits, as the Vita's driver
// does with its rings. This tracker remembers which scene each part of the ring was given to (in issue order, so the oldest parts
// come first) and answers which scene a new allocation has to wait for. Pure logic: the HLE supplies the scene numbers and the
// renderer publishes the highest scene whose ring data is no longer needed (RingRelease, renderer::Context::ring_release).
//
// "Scene" here is a ring segment: a whole scene, or the part of a scene issued before the scene's own reservations ran into its
// own bytes (an overflow of the ring inside one scene). Such a scene cannot wait for itself: the HLE ends the segment, submits
// what was issued so far (the renderer flushes it to the GPU as a mid-scene flush) and waits for that part instead.
//
// When a segment is released depends on how the GPU reads uniforms (renderer RingSegmentEnd): with memory mapping (double buffer
// mirror or zero-copy native buffer) the GPU reads guest bytes / their per-address mirror when it executes, so a segment is
// released after the GPU completed it; without mapping the renderer copies the uniforms of each draw when it records it, so a
// segment is released once it is recorded.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>

namespace gxm {

class RingReuse {
public:
    struct Use {
        uint64_t scene; // 1-based scene number of the context (sceGxmBeginScene order)
        uint32_t begin; // byte offsets in the ring, [begin, end)
        uint32_t end;
    };

    // The newest scene still in flight (number > released) that was given any byte of [begin, end); 0 when the bytes are free.
    // `ignore_scene` (0: none): uses of that scene do not count.
    uint64_t blocking_scene(uint32_t begin, uint32_t end, uint64_t released, uint64_t ignore_scene = 0) const {
        uint64_t blocking = 0;
        for (const Use &use : uses) {
            if (use.scene <= released || use.scene == ignore_scene || use.end <= begin || end <= use.begin)
                continue;
            if (use.scene > blocking)
                blocking = use.scene;
        }
        return blocking;
    }

    // [begin, end) was given to `scene`
    void note(uint32_t begin, uint32_t end, uint64_t scene) {
        if (end <= begin)
            return;
        if (!uses.empty() && uses.back().scene == scene && uses.back().end == begin) {
            uses.back().end = end;
            return;
        }
        uses.push_back({ scene, begin, end });
    }

    // forget the parts of scenes that are released (they are the oldest: uses are in issue order)
    void prune(uint64_t released) {
        while (!uses.empty() && uses.front().scene <= released)
            uses.pop_front();
    }

    void clear() {
        uses.clear();
    }

    size_t size() const {
        return uses.size();
    }

private:
    std::deque<Use> uses;
};

// What a reservation has to do before the guest may write the bytes it gets.
struct RingReservation {
    uint64_t wait_for = 0; // block until this segment is released (0: the bytes are free)
    uint64_t ended_segment = 0; // the open scene overflowed into its own bytes: end this segment (flush + submit) first
};

// The two default uniform rings of one immediate context and its segment numbering.
struct ContextRingReuse {
    uint64_t segment = 0; // the open scene's current segment (0: no scene begun since the context was created / a state was loaded)
    RingReuse vertex;
    RingReuse fragment;

    // sceGxmBeginScene: a new segment. Never at or below what the renderer already released (a renderer context that outlived a
    // state load), so a new segment is never taken for released.
    uint64_t begin_scene(uint64_t released) {
        segment = std::max(segment, released) + 1;
        return segment;
    }

    // a reservation of [begin, end) in one ring of the open scene; notes the range for the segment that will use it.
    // `wrapped`: the ring cursor wrapped for this reservation. Without a wrap the open segment's own bytes are not a conflict: the
    // guest abandoned a reservation (a program change, a user buffer) and the ring hands the same bytes out again.
    RingReservation reserve(RingReuse &ring, uint32_t begin, uint32_t end, uint64_t released, bool wrapped = true) {
        RingReservation result;
        if (segment == 0 || end <= begin)
            return result;
        ring.prune(released);
        result.wait_for = ring.blocking_scene(begin, end, released, wrapped ? 0 : segment);
        if (result.wait_for >= segment) {
            // the open scene's own bytes: what it issued so far becomes its own segment, the rest of the scene the next one
            result.wait_for = segment;
            result.ended_segment = segment;
            ++segment;
        }
        ring.note(begin, end, segment);
        return result;
    }

    void clear() {
        vertex.clear();
        fragment.clear();
    }
};

// What the renderer publishes for one immediate context: the highest released segment, and how to wake the guest thread waiting
// for a release (a GXM context is used by one thread at a time, so there is at most one). Shared by the HLE and the renderer
// context, so a release still pending on the GPU wait thread outlives a destroyed context.
struct RingRelease {
    std::atomic<uint64_t> released{ 0 };
    std::mutex mutex;
    std::function<void()> wake_waiter;
};

// Renderer side: every segment up to `id` is no longer read; wakes the waiting guest thread.
inline void release_ring_segment(RingRelease &ring, uint64_t id) {
    std::function<void()> wake;
    {
        const std::lock_guard<std::mutex> lock(ring.mutex);
        uint64_t current = ring.released.load(std::memory_order_relaxed);
        while (current < id && !ring.released.compare_exchange_weak(current, id, std::memory_order_release, std::memory_order_relaxed)) {
        }
        wake = ring.wake_waiter;
    }
    if (wake)
        wake();
}

// Guest side: true when `id` is already released; otherwise installs `wake` (called by the next release) and returns false.
// The waiter then blocks in its kernel wait (a wake that lands before it blocks is kept by the kernel) and checks again.
inline bool ring_segment_released_or_arm(RingRelease &ring, uint64_t id, std::function<void()> wake) {
    const std::lock_guard<std::mutex> lock(ring.mutex);
    if (ring.released.load(std::memory_order_acquire) >= id)
        return true;
    ring.wake_waiter = std::move(wake);
    return false;
}

inline void ring_segment_disarm(RingRelease &ring) {
    const std::lock_guard<std::mutex> lock(ring.mutex);
    ring.wake_waiter = nullptr;
}

} // namespace gxm
