// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include <renderer/vulkan/guest_forward.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>

using renderer::vulkan::GuestForward;

namespace {

// A guest whose pages are closed one range at a time, with the lock that the real memory holds while a fault is served
struct Guest {
    static constexpr Address base = 0x10000;
    std::vector<uint8_t> mirror = std::vector<uint8_t>(0x10000), memory = std::vector<uint8_t>(0x10000);
    struct Trap {
        Address begin, end;
        ProtectCallback touched;
        std::weak_ptr<void> owner;
    };
    std::recursive_mutex mutex;
    std::vector<Trap> traps;
    int closed_times = 0;
    bool can_close = true;
    int told = 0;
    bool read_when_told = false;
    uint8_t seen = 0;
    GuestForward forward;

    Guest() {
        forward.start({ 4096,
            [this](Address begin, uint32_t size, ProtectCallback touched, std::weak_ptr<void> owner) {
                const std::lock_guard<std::recursive_mutex> lock(mutex);
                if (!can_close)
                    return false;
                closed_times++;
                traps.push_back({ begin, begin + size, std::move(touched), std::move(owner) });
                return true;
            },
            [this](Address begin, uint32_t) {
                told++;
                // whoever is told may look at once
                if (read_when_told)
                    seen = touch(begin);
            },
            [this](Address to, const uint8_t *from, uint32_t size) { std::memcpy(&memory[to - base], from, size); } });
    }

    GuestForward::Rows rows(Address first, uint32_t stride, uint32_t row_bytes, uint32_t count) const {
        return { &mirror[first - base], first, stride, row_bytes, count };
    }

    uint8_t &touch(Address address, bool write = false) {
        const std::lock_guard<std::recursive_mutex> lock(mutex);
        for (size_t i = 0; i < traps.size();) {
            if (traps[i].begin <= address && address < traps[i].end) {
                if (!traps[i].owner.expired())
                    traps[i].touched(address, write);
                traps.erase(traps.begin() + i);
            } else {
                i++;
            }
        }
        return memory[address - base];
    }

    void draw(uint8_t value) { std::fill(mirror.begin(), mirror.end(), value); }
};

} // namespace

TEST(GuestForward, NothingIsCopiedUntilSomebodyLooks) {
    Guest guest;
    for (uint8_t frame = 1; frame <= 50; frame++) {
        guest.draw(frame);
        ASSERT_TRUE(guest.forward.defer(guest.rows(0x11000, 0x2000, 0x2000, 1)));
    }
    EXPECT_EQ(guest.forward.counters().copied, 0u);
    EXPECT_EQ(guest.closed_times, 1);
    EXPECT_EQ(guest.touch(0x11800), 50); // what the GPU has drawn last
    EXPECT_EQ(guest.forward.counters().copied, 1u);
    EXPECT_EQ(guest.memory[0x0FFF], 0);
    EXPECT_EQ(guest.memory[0x3000], 0);
}

TEST(GuestForward, AWriteOfTheGuestStaysOnTopOfThePicture) {
    Guest guest;
    guest.draw(7);
    ASSERT_TRUE(guest.forward.defer(guest.rows(0x11000, 0x1000, 0x1000, 1)));
    guest.touch(0x11010, true) = 99;
    EXPECT_EQ(guest.touch(0x11010), 99);
    EXPECT_EQ(guest.touch(0x11011), 7);
    guest.forward.finish(0, UINT64_MAX);
    EXPECT_EQ(guest.memory[0x1010], 99);
}

TEST(GuestForward, PaddingBetweenTheRowsBelongsToTheGuest) {
    Guest guest;
    std::fill(guest.memory.begin(), guest.memory.end(), 3);
    guest.draw(8);
    ASSERT_TRUE(guest.forward.defer(guest.rows(0x11100, 0x100, 0x40, 4)));
    guest.touch(0x11000);
    EXPECT_EQ(guest.memory[0x10FF], 3);
    for (uint32_t row = 0; row < 4; row++) {
        EXPECT_EQ(guest.memory[0x1100 + row * 0x100], 8);
        EXPECT_EQ(guest.memory[0x113F + row * 0x100], 8);
        EXPECT_EQ(guest.memory[0x1140 + row * 0x100], 3);
    }
    EXPECT_EQ(guest.memory[0x1500], 3);
}

TEST(GuestForward, PartsOfOnePictureAreAllCopied) {
    Guest guest;
    guest.draw(5);
    ASSERT_TRUE(guest.forward.defer(guest.rows(0x12000, 0x4000, 0x4000, 1)));
    guest.touch(0x12000);
    guest.draw(6);
    // more parts than are remembered
    for (uint32_t i = 0; i < 3 * GuestForward::max_pending; i++)
        ASSERT_TRUE(guest.forward.defer(guest.rows(0x12000 + i * 0x40, 0x20, 0x20, 1)));
    EXPECT_EQ(guest.closed_times, 2);
    guest.touch(0x15000);
    for (uint32_t i = 0; i < 3 * GuestForward::max_pending; i++) {
        EXPECT_EQ(guest.memory[0x2000 + i * 0x40], 6);
        EXPECT_EQ(guest.memory[0x2020 + i * 0x40], 5);
    }
}

TEST(GuestForward, APictureThatIsAlwaysReadIsCopiedAtOnce) {
    Guest guest;
    const auto rows = guest.rows(0x11000, 0x1000, 0x1000, 1);
    int deferred = 0;
    for (int frame = 0; frame < 1000; frame++) {
        deferred += guest.forward.defer(rows);
        guest.touch(0x11000);
    }
    EXPECT_LE(deferred, 12);
    // nobody reads it any more: found out by itself
    int copied = 0;
    for (int frame = 0; frame < 1000; frame++)
        copied += !guest.forward.defer(rows);
    EXPECT_LE(copied, static_cast<int>(GuestForward::scenes_to_copy) + 1);
}

TEST(GuestForward, WhatWaitsIsCopiedBeforeTheMirrorGoes) {
    Guest guest;
    guest.draw(4);
    ASSERT_TRUE(guest.forward.defer(guest.rows(0x11000, 0x1000, 0x1000, 1)));
    ASSERT_TRUE(guest.forward.defer(guest.rows(0x14000, 0x1000, 0x1000, 1)));
    guest.forward.finish(0x11000, 0x12000);
    EXPECT_EQ(guest.memory[0x1000], 4);
    EXPECT_EQ(guest.memory[0x4000], 0);
    guest.draw(9);
    guest.touch(0x11000); // the old trap is still there and must not copy again
    EXPECT_EQ(guest.memory[0x1000], 4);
    EXPECT_EQ(guest.touch(0x14000), 9);
}

TEST(GuestForward, WatchersAreToldEveryTimeAndSeeTheNewPicture) {
    Guest guest;
    const auto rows = guest.rows(0x11000, 0x1000, 0x1000, 1);
    guest.draw(1);
    ASSERT_TRUE(guest.forward.defer(rows));
    guest.draw(2);
    ASSERT_TRUE(guest.forward.defer(rows));
    EXPECT_EQ(guest.told, 2);
    guest.read_when_told = true;
    guest.draw(3);
    ASSERT_TRUE(guest.forward.defer(rows));
    EXPECT_EQ(guest.seen, 3);
    guest.draw(4);
    ASSERT_TRUE(guest.forward.defer(rows)); // closed again first
    EXPECT_EQ(guest.seen, 4);
}

TEST(GuestForward, NothingIsWrittenAfterTheEnd) {
    Guest guest;
    guest.draw(4);
    ASSERT_TRUE(guest.forward.defer(guest.rows(0x11000, 0x1000, 0x1000, 1)));
    guest.forward.forget();
    EXPECT_EQ(guest.touch(0x11000), 0);
}

TEST(GuestForward, WithoutClosedPagesTheCallerCopies) {
    Guest guest;
    guest.can_close = false;
    EXPECT_FALSE(guest.forward.defer(guest.rows(0x11000, 0x1000, 0x1000, 1)));
    guest.can_close = true;
    EXPECT_TRUE(guest.forward.defer(guest.rows(0x11000, 0x1000, 0x1000, 1)));
    GuestForward never_started;
    EXPECT_FALSE(never_started.defer(guest.rows(0x11000, 0x1000, 0x1000, 1)));
}

TEST(GuestForward, ReaderAndGpuAtTheSameTime) {
    Guest guest;
    const auto rows = guest.rows(0x11000, 0x1000, 0x1000, 1);
    std::atomic<bool> stop{ false };
    std::thread reader([&] {
        while (!stop)
            guest.touch(0x11000);
    });
    for (int frame = 0; frame < 20000; frame++)
        guest.forward.defer(rows);
    stop = true;
    reader.join();
    guest.draw(77);
    if (guest.forward.defer(rows))
        EXPECT_EQ(guest.touch(0x11000), 77);
}
