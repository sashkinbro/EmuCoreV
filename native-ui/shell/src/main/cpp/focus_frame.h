// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The key focus of buttons, check boxes and round controls: the firmware keeps a mask per shape (a line, a glow outside
// of it, a fill) and tints it; here the mask is a profile over the distance from the edge, and the tint was measured on
// a PS Vita: out = background * (1 - shade) + light.
#pragma once

#include "emucorev/paf/sprite_renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace shell_focus {

struct Mask { float fill, glow, line; };  // 0..255

// From the outermost pixel inwards; the widget's edge is before the entry kFrameEdge / kRingEdge.
inline constexpr std::array<Mask, 18> kFrameMask{{{0, 0, 0}, {1, 5, 1}, {1, 9, 1}, {0, 19, 0}, {1, 41, 0}, {1, 91, 0},
    {99, 0, 254}, {97, 0, 255}, {86, 0, 254}, {97, 0, 255}, {202, 0, 255}, {45, 133, 4}, {43, 68, 1}, {43, 31, 1}, {43, 14, 0},
    {43, 6, 0}, {43, 3, 0}, {43, 2, 0}}};
inline constexpr std::array<Mask, 28> kRingMask{{{0, 0, 0}, {0, 0, 0}, {1, 1, 0}, {1, 6, 1}, {1, 10, 1}, {1, 17, 0}, {1, 33, 1},
    {1, 62, 0}, {96, 3, 245}, {99, 0, 254}, {95, 0, 255}, {89, 0, 255}, {111, 0, 254}, {216, 0, 255}, {100, 54, 42}, {63, 47, 1},
    {61, 25, 0}, {59, 13, 1}, {57, 8, 0}, {56, 5, 0}, {54, 2, 1}, {52, 0, 0}, {50, 0, 0}, {48, 0, 0}, {47, 0, 0}, {46, 0, 0},
    {45, 0, 0}, {44, 0, 0}}};
inline constexpr float kFrameEdge = 6.f, kFrameRadius = 12.f;

inline constexpr std::uint32_t kFrameShade = 0xf0c50005u, kFrameLight = 0xf0c50006u;
inline constexpr std::uint32_t kRingShade = 0xf0c50007u, kRingLight = 0xf0c50008u;

// Strength of the focus `seconds` into its pulse, .1 .. 1 as seen on a PS Vita.
inline float pulse(float seconds) { return .55f + .45f * std::sin(seconds * 4.71238898f); }
// Left alone for this long the focus goes; the next key only brings it back (real Vita).
inline constexpr float kIdleSeconds = 10.f;

namespace detail {

// `depth` of a pixel: how many mask entries it lies inwards.
template <typename Depth>
void upload(emucorev::paf::SpriteRenderer& sprites, std::uint32_t shade_id, std::uint32_t light_id, int size,
    std::span<const Mask> mask, Depth depth) {
    std::vector<std::uint8_t> shade(std::size_t(size * size) * 4, 0), light(std::size_t(size * size) * 4, 0);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float at = std::clamp(depth(float(x) + .5f, float(y) + .5f) - .5f, 0.f, float(mask.size() - 1));
            const auto i = std::min(std::size_t(at), mask.size() - 2);
            const float t = at - float(i);
            const auto mix = [&](float Mask::*part) { return mask[i].*part * (1.f - t) + mask[i + 1].*part * t; };
            const float fill = mix(&Mask::fill), glow = mix(&Mask::glow), line = mix(&Mask::line);
            const float green = std::min(255.f, 1.32f * fill + .7f * glow + .256f * line);
            const float blue = std::min(255.f, 1.72f * fill + .88f * glow + .35f * line);
            const std::size_t p = std::size_t(y * size + x) * 4;
            shade[p + 3] = std::uint8_t(.6f * line + .5f);
            if (blue < 1.f) continue;
            light[p + 1] = std::uint8_t(green / blue * 255.f + .5f);
            light[p + 2] = 255;
            light[p + 3] = std::uint8_t(blue + .5f);
        }
    sprites.upload(shade_id, size, size, shade);
    sprites.upload(light_id, size, size, light);
}

}  // namespace detail

inline constexpr int kFrameSize = 64;  // the widget at 8..56
inline constexpr float kFrameCorner = 24.f, kFramePad = 8.f;

inline void upload(emucorev::paf::SpriteRenderer& sprites) {
    detail::upload(sprites, kFrameShade, kFrameLight, kFrameSize, kFrameMask, [](float x, float y) {
        const float dx = std::min(x, float(kFrameSize) - x) - kFramePad, dy = std::min(y, float(kFrameSize) - y) - kFramePad;
        const float in = dx < kFrameRadius && dy < kFrameRadius
            ? kFrameRadius - std::hypot(kFrameRadius - dx, kFrameRadius - dy) : std::min(dx, dy);
        return in + kFrameEdge;
    });
    detail::upload(sprites, kRingShade, kRingLight, 96, kRingMask,
        [](float x, float y) { return 48.f - std::hypot(x - 48.f, y - 48.f); });
}

// Around a rectangle, over what it holds.
inline void draw_frame(emucorev::paf::SpriteRenderer& sprites, float x, float y, float w, float h, float strength) {
    const auto nine = [&](std::uint32_t id) {
        const std::array<float, 4> tint{1.f, 1.f, 1.f, strength};
        const float ox = x - kFramePad, oy = y - kFramePad, ow = w + 2.f * kFramePad, oh = h + 2.f * kFramePad;
        const float cw = std::min(kFrameCorner, ow * .5f), ch = std::min(kFrameCorner, oh * .5f);
        const float u = cw / float(kFrameSize), v = ch / float(kFrameSize);
        const std::array<float, 3> xs{ox, ox + cw, ox + ow - cw}, ws{cw, ow - 2.f * cw, cw}, us{0.f, u, 1.f - u}, uw{u, 1.f - 2.f * u, u};
        const std::array<float, 3> ys{oy, oy + ch, oy + oh - ch}, hs{ch, oh - 2.f * ch, ch}, vs{0.f, v, 1.f - v}, vh{v, 1.f - 2.f * v, v};
        for (std::size_t r = 0; r < 3; ++r)
            for (std::size_t c = 0; c < 3; ++c)
                if (ws[c] > 0.f && hs[r] > 0.f)
                    sprites.draw_patch(id, xs[c], ys[r], ws[c], hs[r], us[c], vs[r], uw[c], vh[r], tint);
    };
    nine(kFrameShade);
    sprites.set_additive_blend(true);
    nine(kFrameLight);
    sprites.set_additive_blend(false);
}

// Around something round; the ring itself has five sixths of `size`.
inline void draw_ring(emucorev::paf::SpriteRenderer& sprites, float cx, float cy, float size, float strength) {
    const std::array<float, 4> tint{1.f, 1.f, 1.f, strength};
    sprites.draw(kRingShade, cx - size * .5f, cy - size * .5f, size, size, tint);
    sprites.set_additive_blend(true);
    sprites.draw(kRingLight, cx - size * .5f, cy - size * .5f, size, size, tint);
    sprites.set_additive_blend(false);
}

}  // namespace shell_focus
