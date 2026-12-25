// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include <renderer/shared_memory_read.h>

#include <vector>

namespace {
std::vector<uint8_t> numbers(const size_t size) {
    std::vector<uint8_t> bytes(size);
    for (size_t i = 0; i < size; i++)
        bytes[i] = static_cast<uint8_t>(i * 7 + (i >> 8) * 13 + 1);
    return bytes;
}
} // namespace

TEST(SharedMemoryRead, CopiesEveryLengthFromEveryPlaceInALine) {
    const std::vector<uint8_t> source = numbers(1024);
    for (size_t from = 0; from < 70; from++) {
        for (size_t size : { size_t{ 0 }, size_t{ 1 }, size_t{ 63 }, size_t{ 64 }, size_t{ 65 }, size_t{ 127 }, size_t{ 200 }, size_t{ 640 } }) {
            for (size_t to = 0; to < 17; to += 4) {
                std::vector<uint8_t> target(1024, 0xEE);
                renderer::copy_from_shared(target.data() + 32 + to, source.data() + from, size);
                for (size_t i = 0; i < target.size(); i++)
                    ASSERT_EQ(target[i], i >= 32 + to && i < 32 + to + size ? source[from + i - 32 - to] : 0xEE) << from << " " << size << " " << to << " " << i;
            }
        }
    }
}

TEST(SharedMemoryRead, PiecesFollowEachOtherAndHoldTheSource) {
    const std::vector<uint8_t> source = numbers(200'000);
    for (const size_t from : { size_t{ 0 }, size_t{ 1 }, size_t{ 60 } }) {
        for (const size_t size : { size_t{ 0 }, size_t{ 1 }, size_t{ 32 * 1024 }, size_t{ 32 * 1024 + 1 }, size_t{ 150'001 } }) {
            std::vector<uint8_t> target(size);
            size_t expected = 0;
            renderer::for_shared_pieces(source.data() + from, size, [&](const size_t at, const uint8_t *piece, const size_t bytes) {
                EXPECT_EQ(at, expected);
                EXPECT_GT(bytes, 0u);
                std::memcpy(target.data() + at, piece, bytes);
                expected += bytes;
            });
            EXPECT_EQ(expected, size);
            EXPECT_TRUE(std::equal(target.begin(), target.end(), source.begin() + static_cast<std::ptrdiff_t>(from)));
        }
    }
}
