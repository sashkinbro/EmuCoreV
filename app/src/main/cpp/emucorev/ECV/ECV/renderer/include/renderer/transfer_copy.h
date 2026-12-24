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

#pragma once

// The copy of sceGxmTransferCopy between two images of one format (no emulator dependencies, unit tested on the host).

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace renderer::transfer {

enum class Layout {
    linear,
    tiled, // tiles of 32x32 pixels
    swizzled,
};

enum class ColorKey {
    none,
    pass, // only the pixels of this colour are copied
    reject, // all but them
};

struct CopyImage {
    uint8_t *base;
    Layout layout;
    int64_t stride; // bytes
    uint32_t x, y;
    uint32_t width, height; // of the whole image, for swizzled ones
};

constexpr uint32_t spread_bits(uint32_t value) {
    uint32_t result = 0;
    for (uint32_t bit = 0; bit < 16; bit++)
        result |= ((value >> bit) & 1) << (2 * bit);
    return result;
}

// Where the pixels lie. In every layout the offset of a pixel is that of its row plus that of its column.
struct PixelPlaces {
    std::vector<int64_t> rows, columns;

    PixelPlaces(const CopyImage &image, uint32_t copy_width, uint32_t copy_height, uint32_t pixel_bytes)
        : rows(copy_height)
        , columns(copy_width) {
        const int64_t bytes = pixel_bytes;
        const int64_t tiles_per_row = image.stride / bytes / 32;
        const uint32_t square = std::bit_width(std::max(1u, std::min(image.width & 0xFFFF, image.height & 0xFFFF))) - 1;
        for (uint32_t i = 0; i < copy_height; i++) {
            const uint32_t y = image.y + i;
            if (image.layout == Layout::linear)
                rows[i] = y * image.stride;
            else if (image.layout == Layout::tiled)
                rows[i] = (tiles_per_row * (y / 32) * 1024 + (y % 32) * 32) * bytes;
            else
                rows[i] = static_cast<int64_t>((((y & 0xFFFF) >> square) << (2 * square)) | spread_bits(y & ((1u << square) - 1))) * bytes;
        }
        for (uint32_t i = 0; i < copy_width; i++) {
            const uint32_t x = image.x + i;
            if (image.layout == Layout::linear)
                columns[i] = x * bytes;
            else if (image.layout == Layout::tiled)
                columns[i] = (static_cast<int64_t>(x / 32) * 1024 + x % 32) * bytes;
            else
                columns[i] = static_cast<int64_t>((((x & 0xFFFF) >> square) << (2 * square)) | (spread_bits(x & ((1u << square) - 1)) << 1)) * bytes;
        }
    }
};

namespace detail {

    // The first and the last offset of all pixels
    inline std::pair<int64_t, int64_t> range_of(const PixelPlaces &places) {
        const auto [row_min, row_max] = std::minmax_element(places.rows.begin(), places.rows.end());
        const auto [column_min, column_max] = std::minmax_element(places.columns.begin(), places.columns.end());
        return { *row_min + *column_min, *row_max + *column_max };
    }

    template <typename T>
    void copy_each(const uint8_t *src, const PixelPlaces &from, uint8_t *dst, const PixelPlaces &to) {
        const int64_t *const from_columns = from.columns.data();
        const int64_t *const to_columns = to.columns.data();
        const size_t width = from.columns.size();
        for (size_t y = 0; y < from.rows.size(); y++) {
            const uint8_t *const src_row = src + from.rows[y];
            uint8_t *const dst_row = dst + to.rows[y];
            for (size_t x = 0; x < width; x++) {
                T value;
                std::memcpy(&value, src_row + from_columns[x], sizeof(T));
                std::memcpy(dst_row + to_columns[x], &value, sizeof(T));
            }
        }
    }

    template <typename T>
    void copy_keyed(const uint8_t *src, const PixelPlaces &from, uint8_t *dst, const PixelPlaces &to, bool wanted, uint32_t key_value, uint32_t key_mask) {
        for (size_t y = 0; y < from.rows.size(); y++) {
            const uint8_t *const src_row = src + from.rows[y];
            uint8_t *const dst_row = dst + to.rows[y];
            for (size_t x = 0; x < from.columns.size(); x++) {
                T value;
                std::memcpy(&value, src_row + from.columns[x], sizeof(T));
                if (((value & key_mask) == key_value) == wanted)
                    std::memcpy(dst_row + to.columns[x], &value, sizeof(T));
            }
        }
    }

    // Pixels that follow each other in both images go in one piece
    inline void copy_runs(const uint8_t *src, const PixelPlaces &from, uint8_t *dst, const PixelPlaces &to, uint32_t pixel_bytes) {
        struct Run {
            int64_t src, dst;
            size_t bytes;
        };
        std::vector<Run> runs;
        for (size_t x = 0; x < from.columns.size(); x++) {
            if (!runs.empty() && from.columns[x] == runs.back().src + static_cast<int64_t>(runs.back().bytes) && to.columns[x] == runs.back().dst + static_cast<int64_t>(runs.back().bytes))
                runs.back().bytes += pixel_bytes;
            else
                runs.push_back({ from.columns[x], to.columns[x], pixel_bytes });
        }
        if (runs.size() * 4 > from.columns.size()) {
            switch (pixel_bytes) {
            case 1: return copy_each<uint8_t>(src, from, dst, to);
            case 2: return copy_each<uint16_t>(src, from, dst, to);
            case 4: return copy_each<uint32_t>(src, from, dst, to);
            case 8: return copy_each<uint64_t>(src, from, dst, to);
            default: break;
            }
        }
        for (size_t y = 0; y < from.rows.size(); y++) {
            const uint8_t *const src_row = src + from.rows[y];
            uint8_t *const dst_row = dst + to.rows[y];
            for (const Run &run : runs)
                std::memcpy(dst_row + run.dst, src_row + run.src, run.bytes);
        }
    }

} // namespace detail

// Copies width x height pixels of 1, 2, 3, 4, 8 or 16 bytes. The images may overlap: the source is read as it was before the copy.
// Colour keys are for pixels of 1, 2, 4 and 8 bytes; pixels of other sizes are always copied.
inline void copy_pixels(const CopyImage &src, const CopyImage &dst, uint32_t width, uint32_t height, uint32_t pixel_bytes,
    ColorKey key = ColorKey::none, uint32_t key_value = 0, uint32_t key_mask = 0) {
    if (width == 0 || height == 0 || pixel_bytes == 0)
        return;
    const int64_t row_bytes = static_cast<int64_t>(width) * pixel_bytes;
    if (key == ColorKey::none && src.layout == Layout::linear && dst.layout == Layout::linear && src.stride == row_bytes && dst.stride == row_bytes) {
        std::memmove(dst.base + dst.y * dst.stride + static_cast<int64_t>(dst.x) * pixel_bytes,
            src.base + src.y * src.stride + static_cast<int64_t>(src.x) * pixel_bytes, static_cast<size_t>(row_bytes) * height);
        return;
    }

    PixelPlaces from(src, width, height, pixel_bytes);
    const PixelPlaces to(dst, width, height, pixel_bytes);
    const uint8_t *src_base = src.base;

    const auto [src_first, src_last] = detail::range_of(from);
    const auto [dst_first, dst_last] = detail::range_of(to);
    const auto src_address = reinterpret_cast<uintptr_t>(src.base), dst_address = reinterpret_cast<uintptr_t>(dst.base);
    std::vector<uint8_t> before;
    if (src_address + src_first < dst_address + dst_last + pixel_bytes && dst_address + dst_first < src_address + src_last + pixel_bytes) {
        before.resize(static_cast<size_t>(row_bytes) * height);
        const PixelPlaces packed({ before.data(), Layout::linear, row_bytes, 0, 0, width, height }, width, height, pixel_bytes);
        detail::copy_runs(src.base, from, before.data(), packed, pixel_bytes);
        from = packed;
        src_base = before.data();
    }

    if (key != ColorKey::none) {
        const bool wanted = key == ColorKey::pass;
        switch (pixel_bytes) {
        case 1: return detail::copy_keyed<uint8_t>(src_base, from, dst.base, to, wanted, key_value, key_mask);
        case 2: return detail::copy_keyed<uint16_t>(src_base, from, dst.base, to, wanted, key_value, key_mask);
        case 4: return detail::copy_keyed<uint32_t>(src_base, from, dst.base, to, wanted, key_value, key_mask);
        case 8: return detail::copy_keyed<uint64_t>(src_base, from, dst.base, to, wanted, key_value, key_mask);
        default: break;
        }
    }
    detail::copy_runs(src_base, from, dst.base, to, pixel_bytes);
}

} // namespace renderer::transfer
