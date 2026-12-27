// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/release_slots.h>

#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

namespace {
using Slots = renderer::ReleaseSlots<4>;
const auto never = [](size_t) { return false; };
const auto always = [](size_t) { return true; };
} // namespace

TEST(ReleaseSlots, AFreshSlotNeedsNoReset) {
    Slots slots;
    for (size_t i = 0; i < 4; ++i) {
        const auto slot = slots.take(never);
        ASSERT_TRUE(slot);
        EXPECT_EQ(slot->index, i);
        EXPECT_FALSE(slot->used);
        slots.arm(slot->index);
    }
    EXPECT_FALSE(slots.take(always)) << "all four are being looked at";
}

TEST(ReleaseSlots, ASlotComesBackOnlySignalledAndLetGo) {
    Slots slots;
    for (int i = 0; i < 4; ++i)
        slots.arm(slots.take(never)->index);
    slots.let_go(2);
    EXPECT_FALSE(slots.take(never)) << "its fence is still on the way: it must not be reset";
    const auto slot = slots.take(always);
    ASSERT_TRUE(slot);
    EXPECT_EQ(slot->index, 2u);
    EXPECT_TRUE(slot->used);
}

TEST(ReleaseSlots, ASlotThatWasNotHandedOverIsFresh) {
    Slots slots;
    const auto first = slots.take(never); // the display gave no picture: not armed
    ASSERT_TRUE(first);
    for (int i = 0; i < 4; ++i) {
        const auto slot = slots.take(never);
        ASSERT_TRUE(slot);
        EXPECT_FALSE(slot->used);
    }
}

TEST(ReleaseSlots, TwoThreadsNeverTouchOneFenceTogether) {
    Slots slots;
    std::array<std::atomic<int>, 4> looked_at{};
    std::atomic<int> queue[64];
    for (auto &q : queue)
        q = -1;
    std::atomic<bool> bad{ false };
    constexpr int frames = 200000;
    std::thread waiter([&] {
        for (int n = 0; n < frames; ++n) {
            int slot;
            while ((slot = queue[n % 64].exchange(-1)) == -1)
                std::this_thread::yield();
            if (slot == -2)
                continue;
            looked_at[slot] = 1;
            looked_at[slot] = 0;
            slots.let_go(slot);
        }
    });
    int without = 0;
    for (int n = 0; n < frames; ++n) {
        const auto slot = slots.take(always);
        if (slot && looked_at[slot->index] != 0)
            bad = true;
        if (slot)
            slots.arm(slot->index);
        else
            without++;
        while (queue[n % 64] != -1)
            std::this_thread::yield();
        queue[n % 64] = slot ? static_cast<int>(slot->index) : -2;
    }
    waiter.join();
    EXPECT_FALSE(bad);
    EXPECT_LT(without, frames);
}
