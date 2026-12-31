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

#include <algorithm>
#include <cstdint>

/**
 * May the next scene be drawn into a picture although the display queue has not let go of it?
 * A scene names a sync object, and on the console the drawing waits until the picture is no longer on the screen. What our screen shows
 * is a copy, made as soon as the picture was drawn when the order of the pictures is known ahead (display/functions.h, predict_next_image).
 * Once the picture after this one is shown nobody looks at this one any more. Waiting for the queue then only makes the preparation of
 * the scene and the work of the GPU take turns: Sly 2 on an Adreno 610 spent a third of every frame that way.
 * It is wrong too: only the pixels wait on the console, the vertices are read as soon as the scene is given to the GPU. Nun Attack writes
 * the vertices of every frame to one buffer and goes on when the queue has room; read after the wait, they were those of the next frame.
 * Render thread only.
 */
class FreePicture {
public:
    static constexpr int kSure = 4; // pictures shown ahead in a row before the order is trusted

    /** The game queued a picture: its address when it is shown ahead of the queue, 0 when it is shown at the flip. */
    void queued(const uint32_t shown_ahead) {
        in_a_row_ = shown_ahead ? std::min(in_a_row_ + 1, kSure) : 0;
        shown_ = shown_ahead;
    }

    /** `target`: where the scene draws, `on_screen`: the picture the screen shows from now on (a wrong guess changes it). */
    bool is_free(const uint32_t target, const uint32_t on_screen) const {
        return target && in_a_row_ >= kSure && target != shown_ && on_screen == shown_;
    }

private:
    uint32_t shown_ = 0;
    int in_a_row_ = 0;
};
