// EmuCoreV: rasteriser odds and ends of the Vulkan renderer (P15).
//
// Pure logic, no Vulkan calls, so that it can be unit tested on the host:
//  - region clip: which pixels of the target a mode and an area leave
//  - what a primitive becomes under a polygon mode
//  - the point size register: the size of a point whose vertex shader writes no PSIZE, clamped to the device range
//  - point sprite texture coordinate modes of the polygon mode
//  - wide lines without the wideLines feature: the line is repeated shifted by sub-pixel steps (a brush)
#pragma once

#include <gxm/types.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace renderer::vulkan::raster {

struct Rect {
    int32_t x = 0;
    int32_t y = 0;
    uint32_t w = 0;
    uint32_t h = 0;
    bool operator==(const Rect &) const = default;
};

// What sceGxmSetRegionClip leaves of the target. Measured on the console (lab program rclip, with and without
// antialiasing): NONE leaves everything, every other mode, ALL and INSIDE too, leaves the area, and the area is made of
// whole tiles of 32x32 pixels: the tile of the first pixel to the tile of the last one. Ridge Racer draws its menus under
// INSIDE with the area of the whole screen.
constexpr int32_t CLIP_TILE = 32, CLIP_LAST = 4095; // no target is wider or higher
inline Rect region_clip(const SceGxmRegionClipMode mode, const int32_t x_min, const int32_t y_min, const int32_t x_max, const int32_t y_max, const uint32_t target_w, const uint32_t target_h) {
    if (mode == SCE_GXM_REGION_CLIP_NONE)
        return { 0, 0, target_w, target_h };
    const int32_t x = std::max(x_min, 0) & ~(CLIP_TILE - 1), y = std::max(y_min, 0) & ~(CLIP_TILE - 1);
    const int32_t w = (std::min(x_max, CLIP_LAST) | (CLIP_TILE - 1)) + 1 - x, h = (std::min(y_max, CLIP_LAST) | (CLIP_TILE - 1)) + 1 - y;
    if (w <= 0 || h <= 0)
        return {};
    return { x, y, static_cast<uint32_t>(w), static_cast<uint32_t>(h) };
}

// What the tile engine makes of the corners of one primitive. Measured on the console (lab programs lines, lines2): the
// polygon mode names the object, the primitive only says which corners belong together, and an object that needs more
// corners than the primitive has is not drawn. So lines appear only under LINE, points only under the POINT modes and only
// if the vertex program writes their size. A triangle becomes under LINE the line of its first two corners, under POINT the
// point of its first one, under TRIANGLE_POINT three points as wide as the point width register says.
enum class Object { Nothing, Triangle, Line, Point, Outline, Corners };
inline Object object_of(const SceGxmPrimitiveType primitive, const SceGxmPolygonMode mode, const bool writes_point_size) {
    const int corners = primitive == SCE_GXM_PRIMITIVE_POINTS ? 1 : primitive == SCE_GXM_PRIMITIVE_LINES ? 2 : 3;
    switch (mode) {
    case SCE_GXM_POLYGON_MODE_LINE: return corners >= 2 ? Object::Line : Object::Nothing;
    case SCE_GXM_POLYGON_MODE_POINT_10UV:
    case SCE_GXM_POLYGON_MODE_POINT:
    case SCE_GXM_POLYGON_MODE_POINT_01UV: return writes_point_size ? Object::Point : Object::Nothing;
    case SCE_GXM_POLYGON_MODE_TRIANGLE_LINE: return corners == 3 ? Object::Outline : Object::Nothing;
    case SCE_GXM_POLYGON_MODE_TRIANGLE_POINT: return corners == 3 ? Object::Corners : Object::Nothing;
    default: return corners == 3 ? Object::Triangle : Object::Nothing;
    }
}

// The point size of a point whose vertex program writes no PSIZE: the point width register in pixels. Without largePoints
// the device only guarantees 1.0.
inline float point_size(const uint32_t width_register, const float res_multiplier, const bool large_points, const float max_point_size) {
    const float wanted = static_cast<float>(std::max<uint32_t>(width_register, 1)) * res_multiplier;
    const float limit = large_points ? std::max(max_point_size, 1.0f) : 1.0f;
    return std::clamp(wanted, 1.0f, limit);
}

// Point sprite coordinates: PROVISIONAL reading of the mode names (the first digit is where U starts, the second where V
// starts): POINT_10UV runs U from 1 to 0, POINT_01UV runs V from 1 to 0, every other mode keeps the host (0, 0) at the top left.
struct PointUvFlip {
    bool flip_u = false;
    bool flip_v = false;
    bool operator==(const PointUvFlip &) const = default;
};
inline PointUvFlip point_uv_flip(const SceGxmPolygonMode mode) {
    switch (mode) {
    case SCE_GXM_POLYGON_MODE_POINT_10UV: return { true, false };
    case SCE_GXM_POLYGON_MODE_POINT_01UV: return { false, true };
    default: return {};
    }
}

// Wide lines without the wideLines feature: a line of `width` pixels is repeated at these viewport offsets (in pixels).
// The brush is a cross (the offsets along x and along y); wider than max_brush_width is clamped. Width <= 1: one draw.
constexpr float max_brush_width = 8.0f;
struct Offset {
    float x;
    float y;
    bool operator==(const Offset &) const = default;
};
inline std::vector<Offset> line_brush(float width) {
    std::vector<Offset> offsets{ { 0.0f, 0.0f } };
    width = std::min(width, max_brush_width);
    const int steps = static_cast<int>(width + 0.5f);
    if (steps <= 1)
        return offsets;
    offsets.clear();
    const float first = -static_cast<float>(steps - 1) * 0.5f;
    for (int i = 0; i < steps; i++)
        offsets.push_back({ 0.0f, first + static_cast<float>(i) }); // across a horizontal line
    for (int i = 0; i < steps; i++) {
        const float o = first + static_cast<float>(i);
        if (o != 0.0f || steps % 2 == 0)
            offsets.push_back({ o, 0.0f }); // across a vertical line (the centre repeats the first set for odd widths)
    }
    return offsets;
}

} // namespace renderer::vulkan::raster
