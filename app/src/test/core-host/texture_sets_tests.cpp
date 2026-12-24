// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// Descriptor sets that keep their textures (renderer/vulkan/texture_sets.h): a set comes back only for the very same live textures, and is
// written only when the frame slot that owns it does not use it.
#include <renderer/vulkan/texture_sets.h>

#include <gtest/gtest.h>

#include <map>
#include <memory>
#include <random>
#include <set>

using namespace renderer::vulkan;

namespace {
struct Bench {
    std::unique_ptr<HandleGenerations> handles = std::make_unique<HandleGenerations>();
    TextureSets<int> sets;
    uint32_t width;
    int next = 1;
    explicit Bench(uint32_t width)
        : width(width) {}
    TextureSets<int>::Result get(const std::vector<BoundTexture> &t) {
        TextureSets<int>::Result r;
        if (!sets.find(t.data(), r)) {
            int more[8];
            for (int &m : more)
                m = next++;
            sets.add(more, 8, width);
            EXPECT_TRUE(sets.find(t.data(), r));
        }
        return r;
    }
    BoundTexture texture(uint64_t view, uint64_t sampler = 0x5000, uint32_t layout = 1) { return { sampler, view, layout, *handles }; }
};
} // namespace

TEST(TextureSets, TheSameTexturesGetTheirSetBackInThisFrameAndInLaterOnes) {
    Bench b(2);
    const auto a = b.get({ b.texture(0x1000), b.texture(0x2000) });
    EXPECT_TRUE(a.write);
    const auto other = b.get({ b.texture(0x2000), b.texture(0x1000) }); // the order counts
    EXPECT_TRUE(other.write);
    EXPECT_NE(other.set, a.set);
    const auto again = b.get({ b.texture(0x1000), b.texture(0x2000) });
    EXPECT_FALSE(again.write);
    EXPECT_EQ(again.set, a.set);
    b.sets.begin_round();
    const auto later = b.get({ b.texture(0x1000), b.texture(0x2000) });
    EXPECT_FALSE(later.write);
    EXPECT_EQ(later.set, a.set);
    EXPECT_TRUE(b.get({ b.texture(0x1000, 0x5001), b.texture(0x2000) }).write); // another sampler
    EXPECT_TRUE(b.get({ b.texture(0x1000, 0x5000, 2), b.texture(0x2000) }).write); // another layout
}

TEST(TextureSets, ANewTextureWithTheHandleOfADestroyedOneIsWritten) {
    Bench b(1);
    const auto a = b.get({ b.texture(0x1000) });
    b.handles->destroyed(0x1000);
    const auto fresh = b.get({ b.texture(0x1000) });
    EXPECT_TRUE(fresh.write);
    EXPECT_NE(fresh.set, a.set); // the old set may be bound in this frame
    b.handles->destroyed(0x5000); // the sampler
    EXPECT_TRUE(b.get({ b.texture(0x1000) }).write);
}

TEST(TextureSets, SetsNobodyAsksForAreTakenAgainInsteadOfGrowing) {
    Bench b(1);
    for (uint64_t frame = 0; frame < 200; frame++) {
        for (uint64_t i = 0; i < 5; i++)
            EXPECT_TRUE(b.get({ b.texture(0x100000 + frame * 0x1000 + i * 0x10) }).write);
        b.sets.begin_round();
    }
    EXPECT_LE(b.sets.size(), 48u);
}

TEST(TextureSets, AgainstAPlainModel) {
    std::mt19937 rnd(7);
    for (const uint32_t width : { 1u, 3u, 16u }) {
        Bench b(width);
        std::map<int, std::vector<std::pair<uint64_t, uint32_t>>> holds; // set -> (view, life of the view) written into it
        std::vector<uint32_t> life(400, 0);
        std::set<int> used; // handed out in this round
        size_t writes = 0, asked = 0;
        for (int round = 0; round < 300; round++) {
            const uint32_t base = round / 40 * 30;
            for (int draw = 0; draw < 60; draw++) {
                std::vector<BoundTexture> t;
                std::vector<std::pair<uint64_t, uint32_t>> want;
                const uint32_t first = base + rnd() % 50;
                for (uint32_t i = 0; i < width; i++) {
                    const uint32_t v = (first + i) % 400;
                    t.push_back(b.texture(0x10000 + v * 0x40));
                    want.push_back({ v, life[v] });
                }
                const auto r = b.get(t);
                asked++;
                if (r.write) {
                    EXPECT_EQ(used.count(r.set), 0u); // never written while the frame uses it
                    holds[r.set] = want;
                    writes++;
                } else {
                    ASSERT_EQ(holds[r.set], want);
                }
                used.insert(r.set);
                if (rnd() % 50 == 0) {
                    const uint32_t v = base + rnd() % 50;
                    b.handles->destroyed(0x10000 + v * 0x40);
                    life[v]++;
                }
            }
            b.sets.begin_round();
            used.clear();
        }
        EXPECT_LT(writes * 4, asked);
    }
}
