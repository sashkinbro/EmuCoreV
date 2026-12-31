// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/vulkan/piece_copies.h>

#include <gtest/gtest.h>

#include <map>
#include <random>
#include <vector>

using renderer::vulkan::PieceCopies;

namespace {
constexpr uint32_t base = 0x64003000; // the mapped memory does not begin with a piece

struct Memory {
    std::vector<uint8_t> guest = std::vector<uint8_t>((2 << 20) + 0x5000), mirror = std::vector<uint8_t>(guest.size(), 0xEE);
    PieceCopies pieces;
    struct Watch {
        uint32_t size;
        PieceCopies::Written written;
    };
    std::map<uint32_t, Watch> watches;
    uint32_t scene = 1;
    uint64_t copied = 0;
    uint32_t closed = 0;

    void bring(const uint32_t offset, const uint32_t size, const bool stored = false) {
        const PieceCopies::Mapped mapped{ base, base + guest.size(), guest.data(), mirror.data() };
        copied += pieces.bring(base + offset, size, stored, mapped, scene, [&](const uint32_t address, const uint32_t bytes, const PieceCopies::Written &written) {
            ASSERT_GE(address, base);
            ASSERT_LE(uint64_t{ address } + bytes, base + guest.size());
            watches[address] = { bytes, written };
            closed++;
        });
    }
    void game_writes(const uint32_t offset, const uint8_t value) {
        guest[offset] = value;
        auto watch = watches.upper_bound(base + offset);
        if (watch == watches.begin())
            return;
        --watch;
        if (base + offset < uint64_t{ watch->first } + watch->second.size) {
            *watch->second.written = true;
            watches.erase(watch);
        }
    }
    bool same(const uint32_t offset, const uint32_t size) const { return std::equal(guest.begin() + offset, guest.begin() + offset + size, mirror.begin() + offset); }
};
} // namespace

TEST(PieceCopies, EverySceneFindsWhatTheGameHasWritten) {
    std::mt19937 random(7);
    Memory memory;
    for (int round = 0; round < 3000; round++) {
        memory.scene++;
        for (int i = random() % 4; i > 0; i--)
            memory.game_writes(random() % memory.guest.size(), static_cast<uint8_t>(random()));
        if (round % 700 == 699) { // the memory leaves the GPU and comes back
            memory.pieces.forget(base, base + memory.guest.size());
            memory.watches.clear();
            std::fill(memory.mirror.begin(), memory.mirror.end(), uint8_t{ 0xEE });
        }
        for (int i = 0; i < 4; i++) {
            const uint32_t offset = random() % memory.guest.size() & ~15u, size = std::min<uint32_t>(random() % 400000 + 1, static_cast<uint32_t>(memory.guest.size()) - offset);
            memory.bring(offset, size, random() % 3 == 0);
            ASSERT_TRUE(memory.same(offset, size)) << round << ": " << offset << " " << size;
            ASSERT_TRUE(memory.pieces.holds(base + offset, size));
        }
    }
}

// Ukiyo no Roushi: 128 KiB declared for each character, the results of one lie in the reach of the next
TEST(PieceCopies, WhatTheGpuHasStoredIsNotCopiedOver) {
    Memory memory;
    constexpr uint32_t declared = 0x20000, step = 0x3480;
    for (int frame = 0; frame < 3; frame++) {
        memory.scene++;
        for (uint32_t i = 0; i < 40; i++)
            memory.bring(i * step, declared, true);
        for (uint32_t i = 0; i < 40; i++)
            std::fill_n(memory.mirror.begin() + i * step, step, static_cast<uint8_t>(100 + i)); // the GPU
        memory.scene++;
        for (uint32_t i = 0; i < 40; i++) { // read as vertices
            ASSERT_TRUE(memory.pieces.holds(base + i * step, step));
            memory.bring(i * step, step);
            ASSERT_EQ(memory.mirror[i * step], 100 + i);
            ASSERT_EQ(memory.mirror[i * step + step - 1], 100 + i);
        }
    }
    // all of them share one copy, made once
    EXPECT_LE(memory.copied, 40 * step + declared + 2 * PieceCopies::page_size);
}

// The game goes on writing its own data beside the vertices, in the same page: both have to stay
TEST(PieceCopies, AWriteOfTheGameBesideStoredBytesLeavesThem) {
    Memory memory;
    memory.bring(0x1000, 0x3000, true);
    std::fill_n(memory.mirror.begin() + 0x1800, 0x1000, uint8_t{ 77 }); // the GPU
    memory.game_writes(0x1010, 5);
    memory.game_writes(0x2FF0, 6);
    memory.scene++;
    memory.bring(0x1800, 0x1000);
    memory.bring(0x1000, 0x3000, true);
    EXPECT_EQ(memory.mirror[0x1010], 5);
    EXPECT_EQ(memory.mirror[0x2FF0], 6);
    for (uint32_t i = 0x1800; i < 0x2800; i++)
        ASSERT_EQ(memory.mirror[i], 77) << i;
    // and where the game does write over them, its bytes count
    memory.game_writes(0x1900, 9);
    memory.scene++;
    memory.bring(0x1800, 0x1000);
    EXPECT_EQ(memory.mirror[0x1900], 9);
    EXPECT_EQ(memory.mirror[0x1910], 77);
}

// A buffer that was only read first, then stored to
TEST(PieceCopies, APageIsStoredToOnlyLater) {
    Memory memory;
    memory.bring(0, 0x8000);
    memory.game_writes(0x2000, 3);
    memory.scene++;
    memory.bring(0, 0x8000, true);
    EXPECT_TRUE(memory.same(0, 0x8000));
    memory.mirror[0x4000] = 88; // the GPU
    memory.game_writes(0x2000, 4);
    memory.scene++;
    memory.bring(0, 0x8000);
    EXPECT_EQ(memory.mirror[0x2000], 4);
    EXPECT_EQ(memory.mirror[0x4000], 88);
}

// Killzone declares 17 MiB: a write of the game must not bring all of it over again
TEST(PieceCopies, OneWriteCopiesOnePiece) {
    Memory memory;
    const uint32_t all = static_cast<uint32_t>(memory.guest.size());
    memory.bring(0, all);
    EXPECT_EQ(memory.copied, all);
    memory.copied = 0;
    memory.closed = 0;
    memory.scene++;
    memory.bring(0, all);
    EXPECT_EQ(memory.copied, 0u);
    EXPECT_EQ(memory.closed, 0u);
    memory.game_writes(700000, 1);
    memory.scene++;
    memory.bring(0, all);
    EXPECT_EQ(memory.copied, PieceCopies::piece_size);
    EXPECT_EQ(memory.closed, 1u);
    EXPECT_TRUE(memory.same(0, all));
    EXPECT_FALSE(memory.pieces.holds(base + all, 16));
    memory.pieces.forget(base, base + 1);
    EXPECT_FALSE(memory.pieces.holds(base, 16));
}

// Killzone reads its scene (960x544, 8 bytes a point) as memory: four buffers, a row apart, each as long as all that follows. Only the first
// began where the picture begins; the others were taken for memory of the game, and the picture went to the guest and back every frame
TEST(PieceCopies, ABufferThatBeginsInAPictureLeavesItToTheGpu) {
    constexpr uint32_t picture = 0x664F8000, row = 960 * 8, end = picture + row * 544, next = 0x66AF2000;
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t address = picture + row * i, size = 0x788000 - row * i;
        const auto reach = PieceCopies::picture_reach(address, size, end, next);
        EXPECT_EQ(address + reach.picture, end) << i;
        EXPECT_EQ(end + reach.behind, next) << i; // the memory behind it is the game's, but not the next picture
    }
}

TEST(PieceCopies, WhatLiesBehindAPicture) {
    // the buffer ends inside the picture
    auto reach = PieceCopies::picture_reach(0x1000, 0x20000, 0x40000, 0x50000);
    EXPECT_EQ(reach.picture, 0x20000u);
    EXPECT_EQ(reach.behind, 0u);
    // it ends before the next one
    reach = PieceCopies::picture_reach(0x1000, 0x42000, 0x40000, 0x50000);
    EXPECT_EQ(reach.picture, 0x3F000u);
    EXPECT_EQ(reach.behind, 0x3000u);
    // another picture begins right there, or no other follows
    EXPECT_EQ(PieceCopies::picture_reach(0x1000, 0x90000, 0x40000, 0x40000).behind, 0u);
    EXPECT_EQ(PieceCopies::picture_reach(0x1000, 0x90000, 0x40000, 0xFFFFFFFF).behind, 0x51000u);
    // no picture there
    EXPECT_EQ(PieceCopies::picture_reach(0x40000, 0x90000, 0x40000, 0x50000).picture, 0u);
    EXPECT_EQ(PieceCopies::picture_reach(0x40000, 0x90000, 0, 0x50000).picture, 0u);
}
