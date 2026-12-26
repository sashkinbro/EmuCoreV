// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#include <emucorev/paf/page_stack.h>

#include <algorithm>
#include <cmath>

namespace emucorev::paf {
namespace {
constexpr float kEye = 1021.0f, kHinge = -480.0f, kCenterX = 480.0f, kCenterY = 272.0f;

PageDoor door(float angle, float shift_x, float shift_z) noexcept {
    const float c = std::cos(angle), s = std::sin(angle);
    return {shift_x + kHinge * (1.0f - c), (shift_z - kHinge * s) / kEye, c, s / kEye};
}
}  // namespace

PageDoor page_door_behind(float amount) noexcept {
    return amount <= 0.0f ? PageDoor{} : door(1.5707963f * amount, -117.0f * amount, 148.0f * amount);
}

PageDoor page_door_ahead(float amount) noexcept {
    return amount <= 0.0f ? PageDoor{} : door(-1.5707963f * amount, 960.0f * amount, -327.0f * amount);
}

PageDoorPoint page_door_point(const PageDoor& d, float x, float y) noexcept {
    const float px = x - kCenterX;
    float w = 1.0f + d.depth + d.sine * px;
    if (std::abs(w) < 1.0e-3f) w = w < 0.0f ? -1.0e-3f : 1.0e-3f;
    return {kCenterX + (d.x + d.cosine * px) / w, kCenterY + (y - kCenterY) / w, w};
}

PageChange page_change(float seconds) noexcept {
    const float left = 1.0f - std::clamp(seconds / kPageDoorSeconds, 0.0f, 1.0f);
    const float fade = std::clamp(seconds / 0.4f, 0.0f, 1.0f);
    // Measured every 50 ms from 16 ms on; the new page starts later than an even fade.
    constexpr std::array<float, 9> kAhead{0.0f, 0.01f, 0.08f, 0.23f, 0.43f, 0.60f, 0.74f, 0.87f, 1.0f};
    const float at = fade * 8.0f;
    const int i = std::min(static_cast<int>(at), 7);
    return {1.0f - left * left * left * left * left, 1.0f + (kPageBehindAlpha - 1.0f) * fade,
        kAhead[i] + (kAhead[i + 1] - kAhead[i]) * (at - static_cast<float>(i)), std::clamp(seconds / 0.2f, 0.0f, 1.0f)};
}

}  // namespace emucorev::paf
