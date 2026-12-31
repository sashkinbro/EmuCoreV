// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <bit>
#include <cstdint>
#include <optional>
#include <vector>

namespace renderer::vulkan {

// The points of a swizzled picture lie along a Z-curve (texture/format.cpp). So a smaller picture that begins somewhere in the memory of a
// larger one is made of squares of it. MLB 14 draws its crowd into a picture of 256x256, lays a surface of 1024x512 over the same memory and
// draws the smaller levels there, each on the spot where the texture has it.

struct PictureSize {
    uint32_t width = 0, height = 0;
    bool operator==(const PictureSize &) const = default;
    uint32_t points() const { return width * height; }
};

struct SwizzledPart {
    struct Place {
        uint32_t x, y; // in the larger picture
        uint32_t part_x, part_y;
    };
    PictureSize piece; // the size of each
    std::vector<Place> places;

    // the rectangle of the larger picture they lie in
    uint32_t x0() const { return std::ranges::min(places, {}, &Place::x).x; }
    uint32_t y0() const { return std::ranges::min(places, {}, &Place::y).y; }
    uint32_t x1() const { return std::ranges::max(places, {}, &Place::x).x + piece.width; }
    uint32_t y1() const { return std::ranges::max(places, {}, &Place::y).y + piece.height; }
};

struct PicturePoint {
    uint32_t x, y;
};

// The point that is stored at `index`
constexpr PicturePoint swizzled_point(const uint32_t index, const PictureSize size) {
    const uint32_t shorter = std::min(size.width, size.height), bits = std::bit_width(shorter) - 1;
    uint32_t x = 0, y = 0;
    for (uint32_t bit = 0; bit < bits; bit++) {
        y |= (index >> (2 * bit) & 1) << bit;
        x |= (index >> (2 * bit + 1) & 1) << bit;
    }
    const uint32_t along = (index >> (2 * bits)) << bits;
    return size.width >= size.height ? PicturePoint{ x | along, y } : PicturePoint{ x, y | along };
}

// Where the picture `part` lies that begins `first` points behind the beginning of `whole`. Nothing: it is not in there, or no such squares.
inline std::optional<SwizzledPart> swizzled_part(const PictureSize whole, const uint32_t first, const PictureSize part) {
    constexpr uint32_t most_places = 64;
    if (!std::has_single_bit(whole.width) || !std::has_single_bit(whole.height) || !std::has_single_bit(part.width) || !std::has_single_bit(part.height))
        return std::nullopt;
    if (uint64_t{ first } + part.points() > whole.points())
        return std::nullopt;
    if (part == whole)
        return SwizzledPart{ part, { { 0, 0, 0, 0 } } };
    const uint32_t side = std::min({ whole.width, whole.height, part.width, part.height }), points = side * side;
    if (first % points != 0 || part.points() / points > most_places)
        return std::nullopt;
    SwizzledPart result{ { side, side }, {} };
    for (uint32_t index = 0; index < part.points(); index += points) {
        const PicturePoint there = swizzled_point(first + index, whole), here = swizzled_point(index, part);
        result.places.push_back({ there.x, there.y, here.x, here.y });
    }
    return result;
}

// The levels of a texture that begins `first` points into `whole`, one behind the other in memory, as many of them as lie in it
inline std::vector<SwizzledPart> swizzled_levels(const PictureSize whole, uint32_t first, PictureSize level, const uint32_t count) {
    std::vector<SwizzledPart> levels;
    while (levels.size() < count) {
        std::optional<SwizzledPart> part = swizzled_part(whole, first, level);
        if (!part)
            break;
        levels.push_back(std::move(*part));
        first += level.points();
        if (level.points() == 1)
            break;
        level = { std::max(level.width / 2, 1u), std::max(level.height / 2, 1u) };
    }
    return levels;
}

// One picture as wide as the surface: its rows are rows of the surface, and nothing else is known about the rest of the memory. Dead or Alive 5
// draws the lower half of a shadow map while it reads the upper one.
constexpr bool is_plain_part(const PictureSize whole, const PictureSize part, const size_t levels) {
    return levels == 1 && part.width == whole.width;
}

} // namespace renderer::vulkan
