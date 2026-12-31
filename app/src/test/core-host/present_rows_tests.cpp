// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// Reality Fighters declares a surface larger than the memory it gave it. The rows were brought as far as the memory goes, and then the
// colours of ALL rows were put in order: behind the end of the memory, where the emulator crashed.

#include <gtest/gtest.h>
#include <renderer/present_rows.h>

#include <algorithm>
#include <cstdint>
#include <vector>

using renderer::for_present_rows;
using renderer::present_bytes;

namespace {
constexpr uint64_t kFirst = 0x65000000;

struct Surface {
    uint32_t stride, row_bytes, rows;
    uint64_t memory; // bytes from kFirst on that the game owns
    int fetches = 0;
    std::vector<int> brought, ordered; // how often each byte was

    void write_back() {
        brought.assign(static_cast<size_t>(stride) * rows, 0);
        ordered = brought;
        for_present_rows(
            rows, row_bytes,
            [&](const uint32_t row, const uint32_t count) {
                ++fetches;
                uint64_t got = 0;
                for (uint32_t i = row; i < row + count; ++i)
                    for (uint64_t at = uint64_t{ i } * stride; at < uint64_t{ i } * stride + row_bytes && at < memory; ++at, ++got)
                        brought[at] = 1; // bringing it again gives the raw bytes again
                return got;
            },
            [&](const uint32_t row, const uint32_t bytes) {
                for (uint64_t at = uint64_t{ row } * stride; at < uint64_t{ row } * stride + bytes; ++at)
                    ++ordered[at];
            });
    }
};
} // namespace

TEST(PresentRows, ASurfaceWithAllItsMemoryIsBroughtAtOnce) {
    Surface s{ 2560, 2400, 360, 2560 * 360 };
    s.write_back();
    EXPECT_EQ(s.fetches, 1);
    EXPECT_EQ(s.ordered, s.brought);
    EXPECT_EQ(std::count(s.ordered.begin(), s.ordered.end(), 1), 2400 * 360);
}

TEST(PresentRows, NothingBehindTheEndOfTheMemoryIsTouched) {
    for (const uint64_t memory : { uint64_t{ 0 }, uint64_t{ 0x1000 }, uint64_t{ 0x80000 }, uint64_t{ 2560 * 100 }, uint64_t{ 2560 * 100 + 1024 } }) {
        Surface s{ 2560, 2400, 360, memory };
        s.write_back();
        EXPECT_EQ(s.ordered, s.brought) << memory << ": what was brought is put in order once, nothing else";
        for (size_t at = memory; at < s.ordered.size(); ++at)
            ASSERT_EQ(s.ordered[at], 0) << memory << ' ' << at;
    }
}

TEST(PresentRows, BytesUpToTheFirstMissingPage) {
    const uint64_t end = kFirst + 0x3000;
    const auto valid = [&](const uint64_t from, const uint64_t to) { return from >= kFirst && to <= end; };
    EXPECT_EQ(present_bytes(kFirst, 0x3000, valid), 0x3000u);
    EXPECT_EQ(present_bytes(kFirst + 0x10, 0x100, valid), 0x100u);
    EXPECT_EQ(present_bytes(kFirst + 0x10, 0x8000, valid), 0x3000u - 0x10);
    EXPECT_EQ(present_bytes(end, 0x1000, valid), 0u);
}
