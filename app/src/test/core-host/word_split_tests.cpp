// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

// A surface of 64 bit points read as a picture of 32 bits is written by a shader instead of two copies through a buffer: the words must be the ones the console's memory has there.
#include <renderer/vulkan/word_split.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <random>
#include <vector>

using renderer::vulkan::WordOrder;
using renderer::vulkan::WordSplit;

namespace {
WordSplit split(uint32_t width, uint32_t height, uint32_t store_width, uint32_t store_height, uint32_t pitch, uint32_t half, WordOrder order) {
    return { .out_width = width, .out_height = height, .store_width = store_width, .store_height = store_height, .ratio = 2, .half_index = half, .order = order, .store_pitch = pitch };
}
} // namespace

TEST(WordSplit, TheWordsLieAsInTheMemoryOfTheConsole) {
    std::mt19937 random(64);
    for (int round = 0; round < 300; round++) {
        const uint32_t pitch = 8 + random() % 90, store_width = pitch - (round % 3 ? 0 : random() % 5), height = 1 + random() % 20;
        std::vector<uint32_t> memory(size_t{ pitch } * height * 2 + 2);
        for (auto &word : memory)
            word = random();
        for (const uint32_t half : { 0u, 1u }) {
            const uint32_t width = round % 2 ? pitch * 2 : 1 + random() % (pitch * 2);
            const auto words = split(width, height, store_width, height, pitch, half, WordOrder::AsInMemory);
            for (uint32_t y = 0; y < height; y++) {
                for (uint32_t x = 0; x < width; x++) {
                    const size_t place = size_t{ y } * pitch * 2 + half + x; // the texture begins at word `half` and has the rows of the surface
                    if (place / 2 % pitch >= store_width || place / 2 >= size_t{ pitch } * height)
                        continue; // behind the end of a row or of the surface: nothing was drawn there
                    const auto word = words.at(x, y);
                    ASSERT_LT(word.x, store_width);
                    ASSERT_LT(word.y, height);
                    ASSERT_EQ(memory[(size_t{ word.y } * pitch + word.x) * 2 + word.index], memory[place]) << x << "," << y << " half " << half;
                }
            }
        }
    }
}

TEST(WordSplit, NothingOutsideTheSurfaceIsRead) {
    for (const WordOrder order : { WordOrder::OneHalf, WordOrder::Pairs, WordOrder::AsInMemory }) {
        for (const uint32_t half : { 0u, 1u }) {
            const auto words = split(40, 12, 17, 9, 19, half, order);
            for (uint32_t y = 0; y < 12; y++) {
                for (uint32_t x = 0; x < 40; x++) {
                    const auto word = words.at(x, y);
                    ASSERT_LT(word.x, 17u);
                    ASSERT_LT(word.y, 9u);
                    ASSERT_LT(word.index, 2u);
                }
            }
        }
    }
}

TEST(WordSplit, AScaledPictureHasOneWordPerViewOrBothSideBySide) {
    const auto low = split(20, 4, 10, 4, 10, 0, WordOrder::OneHalf), high = split(20, 4, 10, 4, 10, 1, WordOrder::OneHalf), both = split(20, 4, 10, 4, 10, 0, WordOrder::Pairs);
    for (uint32_t x = 0; x < 20; x++) {
        EXPECT_EQ(low.at(x, 2).index, 0u);
        EXPECT_EQ(high.at(x, 2).index, 1u);
        EXPECT_EQ(both.at(x, 2).index, x % 2);
        for (const auto &words : { low, high, both }) {
            EXPECT_EQ(words.at(x, 2).x, x / 2);
            EXPECT_EQ(words.at(x, 2).y, 2u);
        }
    }
}
