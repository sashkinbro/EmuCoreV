// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

// Where the picture of the game stands on the screen. One place for the picture itself, for every screen filter and for
// the touches, so that a finger always meets what it points at. Header only: tested on the PC (screen_area_tests.cpp).

#include <string_view>

namespace renderer::screen_area {

inline constexpr float VITA = 960.f / 544.f;
inline constexpr float FILL = 0.f; // no proportions of its own: the whole screen

// The names stand in config.yml (aspect-ratio) and in the profiles of the games; AspectRatio.kt has the same list.
struct Choice {
    std::string_view name;
    float ratio;
};
inline constexpr Choice CHOICES[] = {
    { "auto", VITA },
    { "4-3", 4.f / 3.f },
    { "16-9", 16.f / 9.f },
    { "10-7", 10.f / 7.f },
    { "21-9", 21.f / 9.f },
    { "20-9", 20.f / 9.f },
    { "19.5-9", 19.5f / 9.f },
    { "stretch", FILL },
};

// An unknown name is the picture as the console shows it.
constexpr float ratio_of(std::string_view name) {
    for (const auto &choice : CHOICES)
        if (choice.name == name)
            return choice.ratio;
    return VITA;
}

struct Area {
    float x = 0.f;
    float y = 0.f;
    float width = 0.f;
    float height = 0.f;
};

// The largest area of these proportions that the screen has room for, in its middle.
constexpr Area area_of(float screen_width, float screen_height, float ratio) {
    if (!(screen_width > 0.f) || !(screen_height > 0.f))
        return {};
    if (!(ratio > 0.f))
        return { 0.f, 0.f, screen_width, screen_height };
    if (screen_width / screen_height > ratio) {
        const float width = screen_height * ratio;
        return { (screen_width - width) / 2.f, 0.f, width, screen_height };
    }
    const float height = screen_width / ratio;
    return { 0.f, (screen_height - height) / 2.f, screen_width, height };
}

} // namespace renderer::screen_area
