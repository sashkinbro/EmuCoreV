// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <algorithm>

namespace renderer {

// How the depth part of a GXM viewport (window depth = offset + scale * z / w) reaches the host. Measured on a console (2026-12-23,
// depth memory read back): it draws exactly -w <= z <= w, whatever the viewport says, and a window depth below 0 becomes 0 at the
// vertices. The host clips 0 <= z <= w. A viewport that keeps the whole range inside 0..1 (nearly every game: 0.5, 0.5) is therefore
// given to the rasteriser: the shader writes (z + w) / 2, the host clips where the console does and its viewport makes the depth.
// Any other viewport (0, 1: depth 0 at z = 0, everything before it drawn with depth 0) is applied by the vertex shader.
struct DepthWindow {
    float shader_offset;
    float shader_scale;
    float min_depth;
    float max_depth;

    // the rasteriser clips where the console clips
    bool native_clip = false;
};

inline DepthWindow depth_window(float offset, float scale) {
    constexpr float slack = 1e-5f; // 0.502 + 0.498 is a little more than 1
    const float at_near = offset - scale;
    const float at_far = offset + scale;
    const auto [low, high] = std::minmax(at_near, at_far);
    const bool inside = low >= -slack && high <= 1.0f + slack;
    // the whole range falls on one end
    const bool flat_end = low >= 1.0f || high <= 0.0f;
    if (inside || flat_end)
        return { 0.5f, 0.5f, std::clamp(at_near, 0.0f, 1.0f), std::clamp(at_far, 0.0f, 1.0f), true };
    return { offset, scale, 0.0f, 1.0f, false };
}

// Whether the rasteriser has to clamp the depth, which turns its own clipping in depth off and leaves it all to the clip distances of the
// vertex shader. Only where the rasteriser would clip somewhere else than the console. Not needed is not wanted: with it on, a quad
// that crosses the eye plane and lies nearer than the near plane, of which nothing may be seen, covered the lower half of the screen of
// an Adreno 610 (pause menu of The Amazing Spider-Man).
// flat: the viewport is off, the shader brings the depth into the range itself and nothing is clipped.
inline bool depth_clamp_needed(bool flat, float offset, float scale) {
    return !flat && !depth_window(offset, scale).native_clip;
}

} // namespace renderer
