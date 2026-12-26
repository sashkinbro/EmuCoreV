// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>

namespace emucorev::paf {

// The page stack of a full-screen shell application (Settings of a real Vita, fitted to 12 frames of the change to a
// deeper page and to the page at rest): every page is a door hinged at the left edge of the screen. The page left behind
// turns away to the left by 90 degrees and stays there, faint; the new one comes in from the right, turned by -90.
struct PageDoor {
    float x = 0.0f, depth = 0.0f;       // of the page's centre; depth in units of the eye's distance, away is positive
    float cosine = 1.0f, sine = 0.0f;   // of the turn; sine in units of the eye's distance per pixel
    bool flat() const noexcept { return x == 0.0f && depth == 0.0f && sine == 0.0f; }
};
PageDoor page_door_behind(float amount) noexcept;  // 0 = in front of the viewer, 1 = the page left behind
PageDoor page_door_ahead(float amount) noexcept;   // 0 = in front of the viewer, 1 = not there yet

struct PageDoorPoint {
    float x, y;  // on the 960x544 screen
    float w;     // distance from the eye, 1 = the screen; negative behind the viewer
};
PageDoorPoint page_door_point(const PageDoor& door, float x, float y) noexcept;

// Seconds since the change began.
inline constexpr float kPageDoorSeconds = 0.6f;
inline constexpr float kPageBehindAlpha = 0.15f;
inline constexpr float kPageHeaderTravel = 400.0f;
struct PageChange {
    float turn;          // 0..1, both doors
    float alpha_behind;  // of the page left behind: 1 -> kPageBehindAlpha
    float alpha_ahead;   // of the new page
    float header;        // 0..1: titles move by kPageHeaderTravel to the left and fade, evenly
};
PageChange page_change(float seconds) noexcept;

}  // namespace emucorev::paf
