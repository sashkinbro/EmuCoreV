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
    std::vector<uint8_t> mirror, memory;
    struct Trap {
        Address begin, end;
        ProtectCallback touched;
        std::weak_ptr<void> owner;
    };
    std::recursive_mutex mutex;
    std::vector<Trap> traps;
    int closed_times = 0;
    int told = 0;
    bool read_when_told = false;
    uint8_t seen = 0;
    GuestForward forward;

    explicit Guest(size_t size = 0x10000)
        : mirror(size)
        , memory(size) {
        forward.start({ 4096,
            [this](Address begin, uint32_t size, ProtectCallback touched, std::weak_ptr<void> owner) {
                const std::lock_guard<std::recursive_mutex> lock(mutex);
                closed_times++;
                traps.push_back({ begin, begin + size, std::move(touched), std::move(owner) });
            },
            [this](Address begin, uint32_t) {
                told++;
                // whoever is told may look at once
                if (read_when_told)
                    seen = touch(begin);
            },
            [this](Address to, const uint8_t *from, uint32_t size) { std::memcpy(&memory[to - base], from, size); },
            [this](Address from, uint8_t *to, uint32_t size) { std::memcpy(to, &memory[from - base], size); } });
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
    EXPECT_EQ(guest.forward.counters().bytes_touched, 0u);
    EXPECT_EQ(guest.closed_times, 1);
    EXPECT_EQ(guest.touch(0x11800), 50); // what the GPU has drawn last
    EXPECT_EQ(guest.forward.counters().bytes_touched, 0x2000u);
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
    for (uint32_t i = 0; i < 3 * GuestForward::max_pending; i++) {
        EXPECT_EQ(guest.touch(0x12000 + i * 0x40), 6);
        EXPECT_EQ(guest.touch(0x12020 + i * 0x40), 5);
    }
}

TEST(GuestForward, APictureThatIsAlwaysReadIsCopiedAtOnce) {
    Guest guest;
    const auto rows = guest.rows(0x11000, 0x1000, 0x1000, 1);
    for (int frame = 0; frame < 1000; frame++) {
        guest.draw(static_cast<uint8_t>(frame));
        ASSERT_TRUE(guest.forward.defer(rows));
        ASSERT_EQ(guest.touch(0x11000), static_cast<uint8_t>(frame));
    }
    EXPECT_LE(guest.forward.counters().touched, 12u);
    // nobody reads it any more: found out by itself
    const uint64_t before = guest.forward.counters().bytes_at_once;
    for (int frame = 0; frame < 1000; frame++)
        guest.forward.defer(rows);
    EXPECT_LE(guest.forward.counters().bytes_at_once - before, (GuestForward::scenes_to_copy + 1) * 0x1000);
}

TEST(GuestForward, OnlyThePieceThatIsReadIsCopied) {
    Guest guest(0x60000);
    // it begins and ends inside a page, whose other part the guest uses all the time
    const auto rows = guest.rows(0x10800, 0x40000, 0x40000, 1);
    for (int frame = 1; frame <= 300; frame++) {
        guest.draw(static_cast<uint8_t>(frame));
        ASSERT_TRUE(guest.forward.defer(rows));
        guest.touch(0x10010, true) = 55;
        ASSERT_EQ(guest.touch(0x10800), static_cast<uint8_t>(frame));
    }
    EXPECT_EQ(guest.memory[0x10], 55);
    const auto counters = guest.forward.counters();
    EXPECT_LE(counters.bytes_touched + counters.bytes_at_once, 300u * 0x800);
    for (Address at = 0x10800; at < 0x50800; at += 0x400)
        ASSERT_EQ(guest.touch(at), static_cast<uint8_t>(300)) << std::hex << at;
    EXPECT_EQ(guest.memory[0x40800], 0);
}

TEST(GuestForward, PiecesOfRowsWithPaddingAreCopiedExactly) {
    Guest guest(0x60000);
    std::fill(guest.memory.begin(), guest.memory.end(), 3);
    guest.draw(8);
    const auto rows = guest.rows(0x10340, 0x700, 0x560, 140);
    ASSERT_TRUE(guest.forward.defer(rows));
    for (Address at = rows.end(); at-- > rows.first;) {
        const bool inside = (at - rows.first) % rows.stride < rows.row_bytes;
        ASSERT_EQ(guest.touch(at), inside ? 8 : 3) << std::hex << at;
    }
    EXPECT_EQ(guest.forward.counters().bytes_touched, 0x560u * 140);
}

TEST(GuestForward, TwoPicturesInTheSamePiece) {
    Guest guest(0x60000);
    guest.draw(1);
    ASSERT_TRUE(guest.forward.defer(guest.rows(0x20000, 0x8000, 0x8000, 1)));
    ASSERT_TRUE(guest.forward.defer(guest.rows(0x20000, 0x10000, 0x10000, 1)));
    guest.draw(2);
    EXPECT_EQ(guest.touch(0x2C000), 2);
    EXPECT_EQ(guest.touch(0x20000), 2);
    guest.touch(0x20010, true) = 9;
    guest.draw(3);
    EXPECT_EQ(guest.touch(0x20010), 9);
}

// The host keeps two bytes for each byte of the guest here
TEST(GuestForward, RowsThatHaveToBeMadeAreMadeWhenSomebodyLooks) {
    Guest guest(0x40000);
    auto host = std::make_shared<std::vector<uint8_t>>(0x40000 * 2);
    const std::weak_ptr<std::vector<uint8_t>> alive = host;
    constexpr uint32_t stride = 3840, row_bytes = 3800, count = 60;
    for (size_t i = 0; i < host->size(); i++)
        (*host)[i] = static_cast<uint8_t>(i / 2 * 7 + 1);
    uint32_t made = 0;
    GuestForward::Rows rows{ host->data(), Guest::base + 512, stride, row_bytes, count };
    rows.make = std::make_shared<const GuestForward::Make>([host, &made](uint8_t *to, uint32_t first, uint32_t n) {
        made += n;
        for (uint32_t i = 0; i < n * stride; i++)
            to[i] = (*host)[(first * stride + i) * 2];
    });
    host.reset();
    ASSERT_TRUE(guest.forward.defer(rows));
    EXPECT_TRUE(guest.forward.defer(rows));
    rows.make.reset();
    EXPECT_EQ(made, 0u);
    EXPECT_FALSE(alive.expired());

    guest.touch(Guest::base + 512 + 20 * stride);
    EXPECT_LE(made, 0x10000 / stride + 2);
    for (uint32_t at = Guest::base; at < Guest::base + 0x40000; at += 0x1000)
        guest.touch(at);
    for (uint32_t row = 0; row < count; row++)
        for (uint32_t i = 0; i < stride; i++)
            ASSERT_EQ(guest.memory[512 + row * stride + i], i < row_bytes ? static_cast<uint8_t>((row * stride + i) * 7 + 1) : 0) << row << ' ' << i;
    EXPECT_TRUE(alive.expired());
}

TEST(GuestForward, TheNewestOfTwoSourcesStays) {
    Guest guest;
    std::vector<uint8_t> first(0x2000, 1), second(0x2000, 2);
    for (const uint32_t row_bytes : { 0x1000u, 0xFF0u }) {
        const GuestForward::Rows a{ first.data(), Guest::base, 0x1000, row_bytes, 2 }, b{ second.data(), Guest::base, 0x1000, row_bytes, 2 };
        guest.forward.defer(a);
        guest.forward.defer(b);
        guest.forward.defer(a);
        EXPECT_EQ(guest.touch(Guest::base), 1);
        EXPECT_EQ(guest.memory[0x1000], 1);
        guest.forward.defer(a);
        guest.forward.defer(a);
    }
}

TEST(GuestForward, KnowsWhereTheMirrorIsRight) {
    using Parts = std::vector<std::pair<uint64_t, uint64_t>>;
    Guest guest(0x80000);
    constexpr uint32_t first = Guest::base + 0xEC0, end = first + 0x60000;
    // two pictures of one buffer, the second one is half as large
    guest.forward.defer(guest.rows(first, 0x1000, 0x1000, 0x60));
    guest.forward.defer(guest.rows(first, 0x1000, 0x1000, 0x30));
    EXPECT_EQ(guest.forward.untouched(first, end), (Parts{ { first, end } }));
    EXPECT_EQ(guest.forward.untouched(first + 0x30000, end), (Parts{ { first + 0x30000, end } }));
    EXPECT_EQ(guest.forward.untouched(first - 1, end + 0x10000), (Parts{ { first, end } }));
    // somebody writes in between
    guest.touch(Guest::base + 0x45000, true);
    EXPECT_EQ(guest.forward.untouched(first, end), (Parts{ { first, Guest::base + 0x40000 }, { Guest::base + 0x50000, end } }));
    // bytes that are made are not in the mirror; the piece they lie in is copied before, so that they come on top
    GuestForward::Rows made = guest.rows(Guest::base + 0x20000, 0x1000, 0x1000, 4);
    made.make = std::make_shared<const GuestForward::Make>([](uint8_t *to, uint32_t, uint32_t count) { std::memset(to, 5, count * 0x1000); });
    guest.forward.defer(made);
    EXPECT_EQ(guest.forward.untouched(first, end), (Parts{ { first, Guest::base + 0x20000 }, { Guest::base + 0x30000, Guest::base + 0x40000 }, { Guest::base + 0x50000, end } }));
}

TEST(GuestForward, ReadingForTheEmulatorOpensNothing) {
    Guest guest(0x80000);
    std::fill(guest.memory.begin(), guest.memory.end(), 3);
    constexpr uint32_t first = Guest::base + 0xEC0, size = 0x40000;
    guest.draw(7);
    guest.forward.defer(guest.rows(first + 0x100, 0x1000, 0x1000, 0x30));
    guest.touch(Guest::base + 0x15000, true) = 9; // this piece is the guest's again
    GuestForward::Rows made = guest.rows(Guest::base + 0x20000, 0x1000, 0x800, 4);
    made.make = std::make_shared<const GuestForward::Make>([](uint8_t *to, uint32_t, uint32_t count) { std::memset(to, 5, count * 0x1000); });
    guest.forward.defer(made);
    const auto before = guest.forward.counters();
    std::vector<uint8_t> seen(size);
    guest.forward.read(first, size, &guest.memory[first - Guest::base], seen.data());
    EXPECT_EQ(guest.forward.counters().touched, before.touched);
    EXPECT_EQ(guest.forward.counters().bytes_touched, before.bytes_touched);
    EXPECT_EQ(seen[0xFF], 3);
    // the same as if the guest looks
    for (uint32_t at = first; at < first + size; at++)
        ASSERT_EQ(guest.touch(at), seen[at - first]) << std::hex << at;
    EXPECT_EQ(seen[Guest::base + 0x15000 - first], 9);
    EXPECT_EQ(seen[Guest::base + 0x20000 - first], 5);
    EXPECT_EQ(seen[Guest::base + 0x20800 - first], 7);
}

TEST(GuestForward, MadeRowsKeepTheirPlaceInTheOrder) {
    for (const bool made_last : { true, false }) {
        Guest guest(0x20000);
        guest.draw(1);
        GuestForward::Rows large = guest.rows(Guest::base, 0x1000, 0x1000, 0x10), small = guest.rows(Guest::base, 0x1000, 0x1000, 2);
        small.count = 1;
        small.row_bytes = 0x900; // its page is a piece of its own
        small.make = std::make_shared<const GuestForward::Make>([](uint8_t *to, uint32_t, uint32_t count) { std::memset(to, 5, count * 0x1000); });
        guest.forward.defer(made_last ? large : small);
        guest.forward.defer(made_last ? small : large);
        guest.touch(Guest::base + 0x100);
        EXPECT_EQ(guest.memory[0x100], made_last ? 5 : 1);
        EXPECT_EQ(guest.touch(Guest::base + 0x950), 1);
        EXPECT_EQ(guest.touch(Guest::base + 0x5000), 1);
    }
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
