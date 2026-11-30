// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <vector>

namespace renderer::vulkan {

struct SurfaceRect {
    int32_t x0;
    int32_t y0;
    int32_t x1;
    int32_t y1;

    bool operator==(const SurfaceRect &) const = default;
};

inline bool surface_partial_writeback_eligible(
    const bool linear,
    const bool needs_copy_buffer,
    const bool covers_surface,
    const bool identity_swizzle) {
    return linear && !needs_copy_buffer && !covers_surface && identity_swizzle;
}

inline std::optional<SurfaceRect> intersect_surface_rects(
    SurfaceRect sync_rect,
    SurfaceRect scene_rect,
    const int32_t surface_width,
    const int32_t surface_height) {
    if (surface_width <= 0 || surface_height <= 0 ||
        sync_rect.x1 <= sync_rect.x0 || sync_rect.y1 <= sync_rect.y0 ||
        scene_rect.x1 <= scene_rect.x0 || scene_rect.y1 <= scene_rect.y0)
        return std::nullopt;

    const SurfaceRect bounds{ 0, 0, surface_width, surface_height };
    const int32_t x0 = std::max({ sync_rect.x0, scene_rect.x0, bounds.x0 });
    const int32_t y0 = std::max({ sync_rect.y0, scene_rect.y0, bounds.y0 });
    const int32_t x1 = std::min({ sync_rect.x1, scene_rect.x1, bounds.x1 });
    const int32_t y1 = std::min({ sync_rect.y1, scene_rect.y1, bounds.y1 });
    if (x1 <= x0 || y1 <= y0)
        return std::nullopt;
    return SurfaceRect{ x0, y0, x1, y1 };
}

inline std::optional<size_t> surface_sync_rows_span(
    const size_t row_stride,
    const size_t row_bytes,
    const size_t row_count) {
    if (row_count == 0 || row_bytes == 0)
        return size_t{ 0 };
    if (row_stride < row_bytes)
        return std::nullopt;
    const size_t rows_before_last = row_count - 1;
    if (rows_before_last > (std::numeric_limits<size_t>::max() - row_bytes) / row_stride)
        return std::nullopt;
    return rows_before_last * row_stride + row_bytes;
}

inline bool copy_surface_sync_rows(
    uint8_t *destination,
    const size_t destination_size,
    const uint8_t *source,
    const size_t source_size,
    const size_t row_stride,
    const size_t row_bytes,
    const size_t row_count) {
    const auto span = surface_sync_rows_span(row_stride, row_bytes, row_count);
    if (!span || *span > destination_size || *span > source_size)
        return false;
    if (*span == 0)
        return true;
    if (!destination || !source)
        return false;

    for (size_t row = 0; row < row_count; row++) {
        std::memcpy(destination + row * row_stride, source + row * row_stride, row_bytes);
    }
    return true;
}

// The guest address range [start, end) of one memory mapping (sceGxmMapMemory).
struct GuestSpan {
    uint64_t start;
    uint64_t end;
};

// Calls fn(mapping, part_start, part_bytes) for every part of [address, address + size) that lies inside a mapping, in address
// order. mapping_at(a) returns the mapping containing a (std::optional<GuestSpan>), next_mapping_start(a) the start of the first
// mapping above a (std::optional<uint64_t>). Bytes no mapping covers are skipped: they are not GPU-visible memory.
template <typename MappingAt, typename NextMappingStart, typename Fn>
void for_each_mapped_part(const uint64_t address, const uint64_t size, MappingAt &&mapping_at, NextMappingStart &&next_mapping_start, Fn &&fn) {
    const uint64_t end = address + size;
    uint64_t a = address;
    while (a < end) {
        if (const std::optional<GuestSpan> m = mapping_at(a)) {
            const uint64_t part_end = std::min(end, m->end);
            fn(*m, a, part_end - a);
            a = part_end;
            continue;
        }
        const std::optional<uint64_t> next = next_mapping_start(a);
        if (!next || *next >= end)
            return;
        a = *next;
    }
}

// One rectangle of a surface write-back that lies inside a single mapping.
struct WritebackPiece {
    GuestSpan mapping;
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
};

// Splits the write-back of the texel rect (x0, y0, width, height) of a linear surface at `base` (row pitch `pitch` bytes, `texel`
// bytes per texel) into rectangles that each lie inside one mapping: a surface can span adjacent mappings, and one buffer copy
// past its mapping's end writes outside the buffer. Whole rows inside a mapping are one piece; a row that crosses a mapping
// boundary is split by columns. Texels no mapping covers (or that a mapping boundary cuts) are left out.
template <typename MappingAt, typename NextMappingStart>
std::vector<WritebackPiece> split_writeback_by_mapping(const uint64_t base, const uint64_t pitch, const uint32_t texel, const uint32_t x0,
    const uint32_t y0, const uint32_t width, const uint32_t height, MappingAt &&mapping_at, NextMappingStart &&next_mapping_start) {
    std::vector<WritebackPiece> pieces;
    const uint64_t row_bytes = static_cast<uint64_t>(width) * texel;
    if (texel == 0 || width == 0 || height == 0 || pitch < row_bytes)
        return pieces;
    const uint64_t y_end = static_cast<uint64_t>(y0) + height;
    uint64_t y = y0;
    while (y < y_end) {
        const uint64_t row_start = base + y * pitch + static_cast<uint64_t>(x0) * texel;
        const std::optional<GuestSpan> m = mapping_at(row_start);
        if (m && row_start + row_bytes <= m->end) {
            // rows y, y + 1, ... while the last byte of the row is inside the mapping
            const uint64_t rows = std::min(y_end - y, (m->end - row_start - row_bytes) / pitch + 1);
            pieces.push_back({ *m, x0, static_cast<uint32_t>(y), width, static_cast<uint32_t>(rows) });
            y += rows;
            continue;
        }
        for_each_mapped_part(row_start, row_bytes, mapping_at, next_mapping_start, [&](const GuestSpan &span, uint64_t part, uint64_t bytes) {
            // whole texels of the part only
            const uint64_t first_texel = (part - row_start + texel - 1) / texel;
            const uint64_t end_texel = (part + bytes - row_start) / texel;
            if (end_texel > first_texel)
                pieces.push_back({ span, static_cast<uint32_t>(x0 + first_texel), static_cast<uint32_t>(y), static_cast<uint32_t>(end_texel - first_texel), 1 });
        });
        y++;
    }
    return pieces;
}

} // namespace renderer::vulkan
