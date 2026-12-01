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

// Default uniform ring reuse of an immediate context (gxm/ring_reuse.h): which scene a reservation waits for, the self-overflow
// segment split, numbering after a state load, and the guest wait / renderer release handshake.

#include <gxm/ring_reuse.h>

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

using gxm::ContextRingReuse;
using gxm::RingReservation;

TEST(RingReuse, FirstLapNeverWaits) {
    ContextRingReuse c;
    c.begin_scene(0);
    EXPECT_EQ(c.reserve(c.vertex, 0, 64, 0).wait_for, 0u);
    EXPECT_EQ(c.reserve(c.vertex, 64, 128, 0).wait_for, 0u);
    c.begin_scene(0);
    EXPECT_EQ(c.reserve(c.vertex, 128, 256, 0).wait_for, 0u);
}

TEST(RingReuse, SecondLapWaitsForTheNewestUnreleasedSceneOfTheBytes) {
    ContextRingReuse c;
    c.begin_scene(0); // 1
    c.reserve(c.fragment, 0, 100, 0);
    c.begin_scene(0); // 2
    c.reserve(c.fragment, 100, 200, 0);
    c.begin_scene(0); // 3: wrapped
    RingReservation r = c.reserve(c.fragment, 0, 150, 0);
    EXPECT_EQ(r.wait_for, 2u);
    EXPECT_EQ(r.ended_segment, 0u);
    // once scene 2 is released the bytes are free; scene 3's own use does not block a disjoint range
    EXPECT_EQ(c.reserve(c.fragment, 150, 200, 2).wait_for, 0u);
}

TEST(RingReuse, ReleasedScenesArePruned) {
    ContextRingReuse c;
    c.begin_scene(0);
    c.reserve(c.vertex, 0, 64, 0);
    c.begin_scene(0);
    c.reserve(c.vertex, 64, 128, 0);
    EXPECT_EQ(c.vertex.size(), 2u);
    c.begin_scene(1);
    c.reserve(c.vertex, 128, 192, 1);
    EXPECT_EQ(c.vertex.size(), 2u); // scene 1 dropped, 2 and 3 remain
    EXPECT_EQ(c.vertex.blocking_scene(0, 64, 1), 0u);
}

TEST(RingReuse, VertexAndFragmentRingsAreSeparate) {
    ContextRingReuse c;
    c.begin_scene(0);
    c.reserve(c.vertex, 0, 64, 0);
    c.begin_scene(0);
    EXPECT_EQ(c.reserve(c.fragment, 0, 64, 0).wait_for, 0u);
    EXPECT_EQ(c.reserve(c.vertex, 0, 64, 0).wait_for, 1u);
}

TEST(RingReuse, SceneOverflowingIntoItsOwnBytesEndsASegment) {
    ContextRingReuse c;
    EXPECT_EQ(c.begin_scene(0), 1u);
    c.reserve(c.vertex, 0, 512, 0);
    c.reserve(c.vertex, 512, 1024, 0);
    const RingReservation r = c.reserve(c.vertex, 0, 256, 0); // wrapped inside the scene
    EXPECT_EQ(r.ended_segment, 1u);
    EXPECT_EQ(r.wait_for, 1u);
    EXPECT_EQ(c.segment, 2u);
    // the rest of the scene is segment 2: once segment 1 is released its later reservations of segment-1 bytes are free
    EXPECT_EQ(c.reserve(c.vertex, 256, 512, 1).wait_for, 0u);
    // and the bytes the scene took again belong to segment 2: the next lap waits for 2, not 1
    EXPECT_EQ(c.reserve(c.vertex, 0, 64, 1).ended_segment, 2u);
}

TEST(RingReuse, SameBytesWithoutAWrapAreNotAnOverflow) {
    ContextRingReuse c;
    c.begin_scene(0);
    c.reserve(c.vertex, 0, 320, 0, false);
    // an abandoned reservation: the ring hands the same bytes out again, the open scene does not wait for itself
    const RingReservation r = c.reserve(c.vertex, 0, 320, 0, false);
    EXPECT_EQ(r.wait_for, 0u);
    EXPECT_EQ(r.ended_segment, 0u);
    EXPECT_EQ(c.segment, 1u);
    // but a scene still in flight keeps blocking, wrapped or not
    c.begin_scene(0); // 2
    EXPECT_EQ(c.reserve(c.vertex, 0, 320, 0, false).wait_for, 1u);
}

TEST(RingReuse, NoSceneBegunMeansNothingTracked) {
    ContextRingReuse c; // a context restored from a save state before its next sceGxmBeginScene
    const RingReservation r = c.reserve(c.vertex, 0, 64, 0);
    EXPECT_EQ(r.wait_for, 0u);
    EXPECT_EQ(c.vertex.size(), 0u);
}

TEST(RingReuse, NewSegmentsStayAboveWhatTheRendererReleased) {
    ContextRingReuse c;
    EXPECT_EQ(c.begin_scene(500), 501u); // a renderer context that outlived the load
    c.reserve(c.vertex, 0, 64, 500);
    EXPECT_EQ(c.begin_scene(500), 502u);
    EXPECT_EQ(c.reserve(c.vertex, 0, 64, 500).wait_for, 501u);
}

TEST(RingReuse, ReleaseWakesTheArmedWaiterAndNeverGoesBackwards) {
    gxm::RingRelease ring;
    int wakes = 0;
    EXPECT_FALSE(gxm::ring_segment_released_or_arm(ring, 2, [&] { ++wakes; }));
    gxm::release_ring_segment(ring, 1);
    EXPECT_EQ(wakes, 1); // woken, checks again: 1 < 2, stays armed
    EXPECT_FALSE(gxm::ring_segment_released_or_arm(ring, 2, [&] { ++wakes; }));
    gxm::release_ring_segment(ring, 2);
    EXPECT_EQ(wakes, 2);
    EXPECT_TRUE(gxm::ring_segment_released_or_arm(ring, 2, [&] { ++wakes; }));
    gxm::ring_segment_disarm(ring);
    gxm::release_ring_segment(ring, 1);
    EXPECT_EQ(ring.released.load(), 2u);
    EXPECT_EQ(wakes, 2); // disarmed: nobody to wake
}

TEST(RingReuse, ReleaseFromAnotherThreadEndsTheWait) {
    gxm::RingRelease ring;
    std::mutex mutex;
    std::condition_variable cv;
    bool woken = false;
    const auto wake = [&] {
        const std::lock_guard<std::mutex> lock(mutex);
        woken = true;
        cv.notify_all();
    };
    std::thread renderer([&] {
        for (uint64_t id = 1; id <= 3; ++id) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            gxm::release_ring_segment(ring, id);
        }
    });
    // the guest loop of SceGxm wait_ring_release, with a condition variable for the kernel wait
    while (!gxm::ring_segment_released_or_arm(ring, 3, wake)) {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [&] { return woken; });
        woken = false;
    }
    gxm::ring_segment_disarm(ring);
    EXPECT_GE(ring.released.load(), 3u);
    renderer.join();
}
