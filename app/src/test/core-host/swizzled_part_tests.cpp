// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// The stands of MLB 14 were empty: the game draws the levels of a swizzled texture through a larger swizzled surface at the same address.
// The squares taken out of that surface must be the ones the console's memory has for the texture.

#include <gtest/gtest.h>
#include <renderer/functions.h>
#include <renderer/vulkan/swizzled_part.h>

#include <cstdint>
#include <cstring>
#include <vector>

using renderer::vulkan::PictureSize;
using renderer::vulkan::swizzled_levels;
using renderer::vulkan::swizzled_part;
using renderer::vulkan::SwizzledPart;

namespace {
// memory whose points hold their own number, seen as a picture
std::vector<uint32_t> picture_at(const uint32_t first, const PictureSize size) {
    std::vector<uint32_t> memory(size.points()), rows(size.points());
    for (uint32_t i = 0; i < size.points(); i++)
        memory[i] = first + i;
    renderer::texture::swizzled_texture_to_linear_texture(reinterpret_cast<uint8_t *>(rows.data()), reinterpret_cast<const uint8_t *>(memory.data()), static_cast<uint16_t>(size.width), static_cast<uint16_t>(size.height), 32);
    return rows;
}

void expect_same_memory(const std::vector<uint32_t> &all, const PictureSize whole, const uint32_t first, const PictureSize size, const SwizzledPart &part) {
    const std::vector<uint32_t> expected = picture_at(first, size);
    std::vector<uint32_t> made(size.points(), ~0u);
    for (const SwizzledPart::Place &place : part.places)
        for (uint32_t y = 0; y < part.piece.height; y++)
            for (uint32_t x = 0; x < part.piece.width; x++) {
                ASSERT_LT(place.x + x, whole.width);
                ASSERT_LT(place.y + y, whole.height);
                made[(place.part_y + y) * size.width + place.part_x + x] = all[(place.y + y) * whole.width + place.x + x];
            }
    EXPECT_EQ(made, expected) << size.width << 'x' << size.height << " at " << first << " of " << whole.width << 'x' << whole.height;
}
} // namespace

TEST(SwizzledPart, ThePointsAreTheOnesOfTheMemory) {
    int found = 0;
    for (const PictureSize whole : { PictureSize{ 1024, 512 }, { 512, 1024 }, { 256, 256 }, { 64, 512 }, { 512, 32 } }) {
        const std::vector<uint32_t> all = picture_at(0, whole);
        for (const PictureSize size : { PictureSize{ 256, 256 }, { 128, 128 }, { 128, 64 }, { 64, 128 }, { 256, 32 }, { 16, 16 }, { 1, 1 } })
            for (uint32_t first = 0; first + size.points() <= whole.points(); first += size.points() * (size.points() < 1024 ? 997 : 1))
                if (const auto part = swizzled_part(whole, first, size)) {
                    found++;
                    expect_same_memory(all, whole, first, size, *part);
                }
    }
    EXPECT_GT(found, 200);
}

TEST(SwizzledPart, TheLevelsOfTheCrowd) {
    const PictureSize whole{ 1024, 512 };
    const std::vector<SwizzledPart> levels = swizzled_levels(whole, 0, { 256, 256 }, 5);
    ASSERT_EQ(levels.size(), 5u);
    const std::vector<uint32_t> all = picture_at(0, whole);
    uint32_t first = 0;
    for (uint32_t level = 0; level < 5; level++) {
        const PictureSize size{ 256u >> level, 256u >> level };
        EXPECT_EQ(levels[level].places.size(), 1u);
        expect_same_memory(all, whole, first, size, levels[level]);
        first += size.points();
    }
    EXPECT_EQ(first * 8, 698368u) << "the bytes behind them belong to other pictures";
    EXPECT_EQ(levels[1].places[0].x, 0u);
    EXPECT_EQ(levels[1].places[0].y, 256u);
}

TEST(SwizzledPart, LevelsThatDoNotLieInTheSurfaceAreLeftOut) {
    EXPECT_EQ(swizzled_levels({ 256, 256 }, 0, { 256, 256 }, 5).size(), 1u);
    EXPECT_EQ(swizzled_levels({ 16, 16 }, 0, { 8, 8 }, 10).size(), 4u) << "ends with the level of one point";
}

TEST(SwizzledPart, HalfOfAShadowMapIsNoTextureWithLevels) {
    EXPECT_TRUE(renderer::vulkan::is_plain_part({ 128, 256 }, { 128, 128 }, swizzled_levels({ 128, 256 }, 0, { 128, 128 }, 1).size()));
    EXPECT_FALSE(renderer::vulkan::is_plain_part({ 128, 256 }, { 128, 128 }, swizzled_levels({ 128, 256 }, 0, { 128, 128 }, 4).size()));
    EXPECT_FALSE(renderer::vulkan::is_plain_part({ 1024, 512 }, { 256, 256 }, 1));
}

// MLB 14 while a match loads: the crowd is drawn into 256x256, then its levels into a surface of 512x1024 that reads the first one, and all of
// them are read later. The picture of the scoreboard is loaded right behind the levels: it was lost when the surface was written into memory.
TEST(SwizzledPart, WhatLiesBehindTheLevelsStays) {
    using enum renderer::vulkan::SwizzledUse;
    using renderer::vulkan::may_write_whole;
    const PictureSize whole{ 512, 1024 }, first_level{ 256, 256 };
    const auto use = [&](uint32_t levels, bool while_drawn) {
        return renderer::vulkan::swizzled_use(whole, first_level, swizzled_levels(whole, 0, first_level, levels).size(), while_drawn);
    };
    ASSERT_EQ(use(1, true), MaybeLevels) << "the scene that makes the levels";
    EXPECT_FALSE(may_write_whole(MaybeLevels, false)) << "nobody has asked, and it may be mostly the memory of others";
    EXPECT_TRUE(may_write_whole(MaybeLevels, true));
    ASSERT_EQ(use(5, false), Levels) << "the scene that shows the crowd draws into another surface";
    EXPECT_FALSE(may_write_whole(Levels, false));
    EXPECT_FALSE(may_write_whole(Levels, true));
    // others are written as before
    EXPECT_EQ(use(1, false), Unknown);
    EXPECT_EQ(renderer::vulkan::swizzled_use({ 128, 256 }, { 128, 128 }, 1, true), OnePicture);
    EXPECT_EQ(renderer::vulkan::swizzled_use(first_level, first_level, 1, true), OnePicture);
    EXPECT_TRUE(may_write_whole(Unknown, false));
    EXPECT_TRUE(may_write_whole(OnePicture, false));
}

TEST(SwizzledPart, NothingWhereThereAreNoSquares) {
    EXPECT_FALSE(swizzled_part({ 960, 544 }, 0, { 256, 256 }));
    EXPECT_FALSE(swizzled_part({ 256, 256 }, 0, { 200, 256 }));
    EXPECT_FALSE(swizzled_part({ 256, 256 }, 1, { 128, 128 })) << "begins inside a square";
    EXPECT_FALSE(swizzled_part({ 256, 256 }, 49152, { 256, 128 })) << "runs past the end";
    EXPECT_FALSE(swizzled_part({ 1024, 1 }, 0, { 512, 1 })) << "too many pieces";
}
