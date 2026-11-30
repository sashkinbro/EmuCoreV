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

// B158: a surface write-back into mapped memory is split by the mappings that hold the surface (surface_sync.h). One buffer copy
// past the end of the first mapping's buffer was a GPU write outside the buffer (VUID-vkCmdCopyImageToBuffer-pRegions-00183).
#include <renderer/vulkan/surface_sync.h>

#include <gtest/gtest.h>

#include <vector>

using namespace renderer::vulkan;

namespace {
struct Mappings {
    std::vector<GuestSpan> spans; // sorted, non-overlapping
    std::optional<GuestSpan> at(uint64_t a) const {
        for (const GuestSpan &s : spans)
            if (a >= s.start && a < s.end)
                return s;
        return std::nullopt;
    }
    std::optional<uint64_t> next(uint64_t a) const {
        for (const GuestSpan &s : spans)
            if (s.start > a)
                return s.start;
        return std::nullopt;
    }
    std::vector<WritebackPiece> split(uint64_t base, uint64_t pitch, uint32_t texel, uint32_t x, uint32_t y, uint32_t w, uint32_t h) const {
        return split_writeback_by_mapping(base, pitch, texel, x, y, w, h, [this](uint64_t a) { return at(a); }, [this](uint64_t a) { return next(a); });
    }
};

uint64_t texels(const std::vector<WritebackPiece> &pieces) {
    uint64_t n = 0;
    for (const WritebackPiece &p : pieces)
        n += static_cast<uint64_t>(p.width) * p.height;
    return n;
}

// every texel of every piece lies inside the piece's mapping
void expect_inside(const std::vector<WritebackPiece> &pieces, uint64_t base, uint64_t pitch, uint32_t texel) {
    for (const WritebackPiece &p : pieces) {
        const uint64_t first = base + p.y * pitch + static_cast<uint64_t>(p.x) * texel;
        const uint64_t last_end = base + (p.y + p.height - 1) * pitch + static_cast<uint64_t>(p.x + p.width) * texel;
        EXPECT_GE(first, p.mapping.start);
        EXPECT_LE(last_end, p.mapping.end);
    }
}
} // namespace

TEST(SurfaceWritebackSplit, WholeSurfaceInOneMappingIsOnePiece) {
    const Mappings m{ { { 0x80000000, 0x80400000 } } };
    const auto pieces = m.split(0x80100000, 960 * 4, 4, 0, 0, 960, 544);
    ASSERT_EQ(pieces.size(), 1u);
    EXPECT_EQ(pieces[0].height, 544u);
    EXPECT_EQ(texels(pieces), 960u * 544u);
}

TEST(SurfaceWritebackSplit, SurfaceRunningPastItsMappingKeepsOnlyTheMappedRows) {
    // Uncharted menu replay: 720x408 R32G32 surface starting 4416 bytes before the mapping's end
    const uint64_t pitch = 720 * 8;
    const Mappings m{ { { 0x81000000, 0x81000000 + 2457600 } } };
    const uint64_t base = 0x81000000 + 2453184;
    const auto pieces = m.split(base, pitch, 8, 0, 0, 720, 408);
    expect_inside(pieces, base, pitch, 8);
    EXPECT_EQ(texels(pieces), 4416u / 8u); // the part of row 0 that is mapped
}

TEST(SurfaceWritebackSplit, AdjacentMappingsCoverEveryTexel) {
    const uint64_t pitch = 1024 * 4;
    const uint64_t base = 0x82000000;
    // boundary inside row 100, at texel 300
    const uint64_t boundary = base + 100 * pitch + 300 * 4;
    const Mappings m{ { { base - 0x1000, boundary }, { boundary, base + 0x400000 } } };
    const auto pieces = m.split(base, pitch, 4, 16, 8, 900, 200);
    expect_inside(pieces, base, pitch, 4);
    EXPECT_EQ(texels(pieces), 900u * 200u);
    // rows 8..99 in the first mapping, row 100 split in two, rows 101..207 in the second
    ASSERT_EQ(pieces.size(), 4u);
    EXPECT_EQ(pieces[0].height, 92u);
    EXPECT_EQ(pieces[1].y, 100u);
    EXPECT_EQ(pieces[1].width, 300u - 16u);
    EXPECT_EQ(pieces[2].x, 300u);
    EXPECT_EQ(pieces[2].width, 916u - 300u);
    EXPECT_EQ(pieces[3].y, 101u);
}

TEST(SurfaceWritebackSplit, GapBetweenMappingsIsSkipped) {
    const uint64_t pitch = 256 * 4;
    const uint64_t base = 0x83000000;
    // rows 10..19 are not mapped
    const Mappings m{ { { base, base + 10 * pitch }, { base + 20 * pitch, base + 64 * pitch } } };
    const auto pieces = m.split(base, pitch, 4, 0, 0, 256, 64);
    expect_inside(pieces, base, pitch, 4);
    EXPECT_EQ(texels(pieces), 256u * 54u);
}

TEST(SurfaceWritebackSplit, MappedPartsOfARange) {
    const Mappings m{ { { 100, 200 }, { 300, 400 } } };
    std::vector<std::pair<uint64_t, uint64_t>> parts;
    for_each_mapped_part(
        150, 200, [&](uint64_t a) { return m.at(a); }, [&](uint64_t a) { return m.next(a); },
        [&](const GuestSpan &, uint64_t part, uint64_t bytes) { parts.push_back({ part, bytes }); });
    ASSERT_EQ(parts.size(), 2u);
    EXPECT_EQ(parts[0], (std::pair<uint64_t, uint64_t>{ 150, 50 }));
    EXPECT_EQ(parts[1], (std::pair<uint64_t, uint64_t>{ 300, 50 }));
}
