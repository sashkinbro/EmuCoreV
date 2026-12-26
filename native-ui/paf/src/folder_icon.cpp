// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#include <emucorev/paf/folder_icon.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace emucorev::paf {
namespace {

// The bubble shows the middle 94 % of its icon image across its diameter (opaque_bubble_vertex_shader, uv).
constexpr float kDiameter = 0.94f * static_cast<float>(kFolderIconSize);
constexpr float kColumn = 0.326f * kDiameter, kRow = 0.275f * kDiameter, kRadius = 0.122f * kDiameter;
constexpr float kRim = 0.035f * kRadius * 2.f; // the light edge of a disc

// Average of the source pixels under one output pixel [u0, u1) x [v0, v1) (pixel units), colours weighted by alpha.
std::array<float, 4> sample_box(const FolderIconImage& image, float u0, float v0, float u1, float v1) {
    const auto clamp_x = [&](float v) { return std::clamp(static_cast<int>(v), 0, static_cast<int>(image.width) - 1); };
    const auto clamp_y = [&](float v) { return std::clamp(static_cast<int>(v), 0, static_cast<int>(image.height) - 1); };
    std::array<float, 4> sum{};
    float weight = 0.f;
    for (int y = clamp_y(std::floor(v0)); y <= clamp_y(std::ceil(v1) - 1.f); ++y)
        for (int x = clamp_x(std::floor(u0)); x <= clamp_x(std::ceil(u1) - 1.f); ++x) {
            const float w = std::max(0.f, std::min(u1, float(x + 1)) - std::max(u0, float(x)))
                * std::max(0.f, std::min(v1, float(y + 1)) - std::max(v0, float(y)));
            const auto* p = image.rgba.data() + (static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4;
            const float a = static_cast<float>(p[3]) / 255.f * w;
            for (std::size_t c = 0; c < 3; ++c) sum[c] += static_cast<float>(p[c]) * a;
            sum[3] += a;
            weight += w;
        }
    if (sum[3] <= 0.f || weight <= 0.f) return {};
    return {sum[0] / sum[3], sum[1] / sum[3], sum[2] / sum[3], sum[3] / weight};
}

} // namespace

std::vector<std::uint8_t> compose_folder_icon(std::span<const FolderIconImage> icons) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(kFolderIconSize) * kFolderIconSize * 4, 0);
    constexpr float middle = static_cast<float>(kFolderIconSize) * 0.5f;
    for (std::size_t slot = 0; slot < std::min<std::size_t>(icons.size(), 10); ++slot) {
        const auto& icon = icons[slot];
        if (!icon.width || !icon.height || icon.rgba.size() < static_cast<std::size_t>(icon.width) * icon.height * 4) continue;
        const int row = slot < 3 ? 0 : slot < 7 ? 1 : 2;
        const float column = row == 0 ? float(slot) - 1.f : row == 1 ? float(slot) - 4.5f : float(slot) - 8.f;
        const float cx = middle + column * kColumn, cy = middle + float(row - 1) * kRow;
        const float left = cx - kRadius, top = cy - kRadius;
        const float to_u = float(icon.width) / (2.f * kRadius), to_v = float(icon.height) / (2.f * kRadius);
        constexpr int last = static_cast<int>(kFolderIconSize) - 1;
        for (int y = std::max(0, int(top)); y <= std::min(last, int(cy + kRadius) + 1); ++y)
            for (int x = std::max(0, int(left)); x <= std::min(last, int(cx + kRadius) + 1); ++x) {
                const float distance = std::hypot(float(x) + .5f - cx, float(y) + .5f - cy);
                const float cover = std::clamp(kRadius - distance + .5f, 0.f, 1.f);
                if (cover <= 0.f) continue;
                auto color = sample_box(icon, (float(x) - left) * to_u, (float(y) - top) * to_v,
                    (float(x + 1) - left) * to_u, (float(y + 1) - top) * to_v);
                const float rim = 0.35f * std::clamp((distance - (kRadius - kRim)) / kRim, 0.f, 1.f);
                auto* p = out.data() + (static_cast<std::size_t>(y) * kFolderIconSize + static_cast<std::size_t>(x)) * 4;
                for (std::size_t c = 0; c < 3; ++c)
                    p[c] = static_cast<std::uint8_t>(std::lround(color[c] + (255.f - color[c]) * rim));
                p[3] = static_cast<std::uint8_t>(std::lround(color[3] * cover * 255.f));
            }
    }
    // The edge of a disc is filtered against its neighbours: give the transparent ones around it its colour, not black.
    const auto at = [&](int x, int y) { return out.data() + (static_cast<std::size_t>(y) * kFolderIconSize + static_cast<std::size_t>(x)) * 4; };
    const std::vector<std::uint8_t> before = out;
    constexpr int size = static_cast<int>(kFolderIconSize);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            if (at(x, y)[3]) continue;
            for (const auto& [dx, dy] : {std::array{1, 0}, std::array{-1, 0}, std::array{0, 1}, std::array{0, -1}}) {
                const int nx = x + dx, ny = y + dy;
                if (nx < 0 || ny < 0 || nx >= size || ny >= size) continue;
                const auto* n = before.data() + (static_cast<std::size_t>(ny) * kFolderIconSize + static_cast<std::size_t>(nx)) * 4;
                if (!n[3]) continue;
                std::copy_n(n, 3, at(x, y));
                break;
            }
        }
    return out;
}

} // namespace emucorev::paf
