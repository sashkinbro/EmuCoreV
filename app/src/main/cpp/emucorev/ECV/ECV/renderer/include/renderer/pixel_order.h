// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>

namespace renderer {

/**
 * Where the pixels of a colour surface lie that is not stored row by row: along a Z-curve (swizzled) or in tiles of 32x32, the same places a
 * texture of that kind is read from (texture/format.cpp). The memory is taken in chunks, each of them a square of the picture.
 */
class PixelOrder {
public:
    static constexpr uint32_t kSide = 32;

    PixelOrder(const bool swizzled, const uint32_t width, const uint32_t height)
        : swizzled_(swizzled)
        , width_(width)
        , height_(height)
        , side_(swizzled ? std::min({ kSide, width, height }) : kSide) {}

    /** Not for pictures with memory beside them: what is there is not known. */
    static bool known(const bool swizzled, const uint32_t width, const uint32_t height, const uint32_t pixels_per_row) {
        if (width == 0 || height == 0 || width != pixels_per_row)
            return false;
        return swizzled ? std::has_single_bit(width) && std::has_single_bit(height) : width % kSide == 0 && height % kSide == 0;
    }

    uint32_t side() const { return side_; }
    uint32_t chunk_pixels() const { return side_ * side_; }
    uint32_t chunks() const { return width_ * height_ / chunk_pixels(); }

    /** The left upper pixel of a chunk. */
    std::array<uint32_t, 2> corner(const uint32_t chunk) const {
        if (!swizzled_)
            return { chunk % (width_ / kSide) * kSide, chunk / (width_ / kSide) * kSide };
        const uint32_t pixel = chunk * chunk_pixels(), shorter = std::min(width_, height_);
        const uint32_t bits = std::bit_width(shorter) - 1, along = (pixel >> (2 * bits)) << bits;
        const uint32_t x = every_other_bit(pixel >> 1) & (shorter - 1), y = every_other_bit(pixel) & (shorter - 1);
        return width_ >= height_ ? std::array{ x | along, y } : std::array{ x, y | along };
    }

    /** One row of a chunk, `bytes` for each pixel, to its places in the chunk. */
    void place_row(uint8_t *const chunk, const uint32_t row, const uint8_t *const pixels, const uint32_t bytes) const {
        if (!swizzled_) {
            std::memcpy(chunk + static_cast<size_t>(row) * kSide * bytes, pixels, static_cast<size_t>(kSide) * bytes);
            return;
        }
        switch (bytes) {
        case 1: return place<1>(chunk, row, pixels);
        case 2: return place<2>(chunk, row, pixels);
        case 4: return place<4>(chunk, row, pixels);
        case 8: return place<8>(chunk, row, pixels);
        default: break;
        }
    }

private:
    static constexpr uint32_t every_other_bit(uint32_t v) {
        v &= 0x55555555;
        v = (v | (v >> 1)) & 0x33333333;
        v = (v | (v >> 2)) & 0x0f0f0f0f;
        v = (v | (v >> 4)) & 0x00ff00ff;
        return (v | (v >> 8)) & 0x0000ffff;
    }

    static constexpr std::array<uint16_t, kSide> kSpread = [] {
        std::array<uint16_t, kSide> spread{};
        for (uint32_t i = 0; i < kSide; ++i)
            for (uint32_t bit = 0; bit < 5; ++bit)
                spread[i] |= static_cast<uint16_t>((i >> bit & 1) << (2 * bit));
        return spread;
    }();

    template <uint32_t Bytes>
    void place(uint8_t *const chunk, const uint32_t row, const uint8_t *const pixels) const {
        for (uint32_t x = 0; x < side_; ++x)
            std::memcpy(chunk + static_cast<size_t>(kSpread[x] << 1 | kSpread[row]) * Bytes, pixels + static_cast<size_t>(x) * Bytes, Bytes);
    }

    bool swizzled_;
    uint32_t width_, height_, side_;
};

} // namespace renderer
