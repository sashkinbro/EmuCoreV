// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <emucorev/paf/home_layout.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void require_near(float actual, float expected, float eps, const char* message) {
    if (std::abs(actual - expected) > eps) {
        std::cerr << message << " actual=" << actual << " expected=" << expected << '\n';
        throw std::runtime_error(message);
    }
}

} // namespace

int main() {
    using namespace emucorev::paf;
    try {
        // Exact shell.elf 10-slot Home coordinates (0x810d4190).
        const auto p0 = home_slot_screen_position(0, 0, 0.0f);
        require_near(p0.x, 251.0f, 1.0e-4f, "Home slot 0 X");
        require_near(p0.y, 130.0f, 1.0e-4f, "Home slot 0 Y");

        const auto p1 = home_slot_screen_position(0, 1, 0.0f);
        require_near(p1.x, 480.0f, 1.0e-4f, "Home slot 1 X");
        require_near(p1.y, 130.0f, 1.0e-4f, "Home slot 1 Y");

        const auto p3 = home_slot_screen_position(0, 3, 0.0f);
        require_near(p3.x, 144.0f, 1.0e-4f, "Home slot 3 X");
        require_near(p3.y, 284.0f, 1.0e-4f, "Home slot 3 Y");

        const auto p6 = home_slot_screen_position(0, 6, 0.0f);
        require_near(p6.x, 816.0f, 1.0e-4f, "Home slot 6 X");
        require_near(p6.y, 284.0f, 1.0e-4f, "Home slot 6 Y");

        const auto p7 = home_slot_screen_position(0, 7, 0.0f);
        require_near(p7.x, 251.0f, 1.0e-4f, "Home slot 7 X");
        require_near(p7.y, 438.0f, 1.0e-4f, "Home slot 7 Y");

        // Second page sits 512 px below page 0 when scroll_y == 0, and aligns when scroll_y == 512.
        const auto p1_s0_unscrolled = home_slot_screen_position(1, 0, 0.0f);
        require_near(p1_s0_unscrolled.y, 130.0f + 512.0f, 1.0e-4f, "Page 1 slot 0 unscrolled Y");
        const auto p1_s0_scrolled = home_slot_screen_position(1, 0, 512.0f);
        require_near(p1_s0_scrolled.x, 251.0f, 1.0e-4f, "Page 1 slot 0 scrolled X");
        require_near(p1_s0_scrolled.y, 130.0f, 1.0e-4f, "Page 1 slot 0 scrolled Y");

        // Folder offsets (0x810bb69a).
        const auto f4 = home_slot_screen_position(0, 4, 0.0f, HomeGridLayout::folder);
        require_near(f4.x, 380.0f, 1.0e-4f, "Folder slot 4 X");
        require_near(f4.y, 304.0f, 1.0e-4f, "Folder slot 4 Y");

        // DPAD 4-way navigation across rows, sparse last page, and vertical page boundaries.
        require(home_dpad_neighbor(0, 0, 14, 2, HomeDpadDirection::right) == std::pair{0, 1},
            "Right within row 0");
        require(home_dpad_neighbor(0, 0, 14, 2, HomeDpadDirection::down) == std::pair{0, 3},
            "Down from row 0 slot 0 hits nearest slot 3");
        require(home_dpad_neighbor(0, 7, 14, 2, HomeDpadDirection::down) == std::pair{1, 0},
            "Down from row 2 crosses to page 1 row 0");
        require(home_dpad_neighbor(1, 0, 14, 2, HomeDpadDirection::up) == std::pair{0, 7},
            "Up from page 1 row 0 returns to page 0 row 2");
        require(home_dpad_neighbor(1, 1, 14, 2, HomeDpadDirection::down) == std::pair{1, 3},
            "Down on sparse 4-item page lands on row 1 slot 3 without stepping out of range");

        // The page's slow turn, against bubbles measured on a real Vita (slot, phase, x, y, diameter; 135.4 px at rest). The heights read
        // from the frames scatter by up to 3.5 px here, the other values by less.
        struct Seen { int slot; float phase_deg, x, y, d; };
        for (const auto& v : {Seen{3, 12, 163.2f, 281.1f, 125.7f}, Seen{9, 12, 714.2f, 442.2f, 141.5f},
                 Seen{3, 201, 131.8f, 282.8f, 146.5f}, Seen{8, 75, 479.3f, 432.9f, 133.5f},
                 Seen{6, 136, 803.5f, 276.5f, 127.0f}, Seen{6, 32, 827.5f, 287.5f, 144.0f}}) {
            const float phase = v.phase_deg * 0.01745329252f;
            const auto p = tilt_home_point(home_slot_screen_position(0, v.slot, 0.0f), kHomeScrollCenterY,
                bubble_wobble_basis(std::cos(phase), std::sin(phase), 1.0f));
            require(std::abs(p.x - v.x) < 2.5f && std::abs(p.y - v.y) < 4.0f
                && std::abs(p.scale * 135.4f - v.d) < 3.0f, "The page turns as on the Vita");
        }
        const auto still = tilt_home_point({709.0f, 438.0f}, kHomeScrollCenterY, bubble_wobble_basis(1.0f, 0.0f, 0.0f));
        require(std::abs(still.x - 709.0f) < 0.01f && std::abs(still.y - 438.0f) < 0.01f && still.scale == 1.0f,
            "Without the turn a bubble is on its slot");

        // 60Hz spring impulse damping; at rest the spring does not move the bubble.
        auto float_state = make_bubble_float_state(0, 4, 0.0f);
        for (int i = 0; i < 60; ++i) step_bubble_float(float_state, 1.0f / 60.0f, 0.0f, false);
        require(bubble_float_offset(float_state).x == 0.0f, "A bubble at rest has no spring offset");

        step_bubble_float(float_state, 1.0f / 60.0f, 20.0f, false);
        require(std::abs(float_state.vel_y) > 0.1f, "Scroll motion should inject vertical bubble spring velocity");
        for (int i = 0; i < 180; ++i) {
            step_bubble_float(float_state, 1.0f / 60.0f, 20.0f, false);
        }
        require(std::abs(float_state.spring_y) < 0.25f, "Bubble spring offset must settle smoothly back to rest");

        // A new title's bubble: in from nothing on its slot, a leap towards the viewer, back to rest without a jump.
        require(home_arrival(0.0f).alpha == 0.0f && home_arrival(0.0f).depth == 0.0f, "The arrival starts invisible");
        require(home_arrival(0.05f).depth == 0.0f, "The bubble fades in on its slot first");
        float highest = 0.0f, last = 0.0f;
        for (int i = 0; i <= 120; ++i) {
            const auto a = home_arrival(static_cast<float>(i) / 60.0f);
            require(a.alpha >= 0.0f && a.alpha <= 1.0f && a.depth >= 0.0f, "Arrival values out of range");
            require(std::abs(a.depth - last) < 40.0f, "The arrival must not jump between frames");
            highest = std::max(highest, last = a.depth);
        }
        require_near(highest, 180.0f, 1.0f, "Height of the leap");
        require(last == 0.0f && home_arrival(2.0f).alpha == 1.0f, "The arrival ends at rest");
        // Real Vita, frame at 150 ms: slot 9 at rest (712, 440), seen at (745.5, 464.5) with 158 px instead of 140.
        const auto raised = raise_home_point({712.0f, 440.0f, 1.0f}, 126.0f);
        require_near(raised.x, 745.5f, 1.5f, "Raised bubble x");
        require_near(raised.y, 464.5f, 1.5f, "Raised bubble y");
        require_near(raised.scale * 140.0f, 158.0f, 3.0f, "Raised bubble size");

        // Home after the lock screen, against the title sizes of a real Vita (Home came up 0.61 s after the release).
        require_near(raise_home_point({0.f, 0.f, 1.f}, home_enter_depth(4, 0.09f)).scale, 1.459f, 0.03f, "Title at 700 ms");
        require_near(raise_home_point({0.f, 0.f, 1.f}, home_enter_depth(4, 0.14f)).scale, 1.105f, 0.03f, "Title at 750 ms");
        require_near(raise_home_point({0.f, 0.f, 1.f}, home_enter_depth(4, 0.29f)).scale, 0.916f, 0.01f, "Title at 900 ms");
        require_near(raise_home_point({0.f, 0.f, 1.f}, home_enter_depth(6, 0.49f)).scale, 0.914f, 0.01f, "Late title");
        for (int slot = 0; slot < kHomeSlotsPerPage; ++slot) {
            require(home_enter_depth(slot, 0.0f) > kHomeEnterHidden, "A bubble starts at the viewer");
            require(home_enter_depth(slot, kHomeEnterSeconds) == 0.0f, "A bubble ends on its slot");
            require(std::abs(home_enter_depth(slot, kHomeEnterSeconds - 0.001f)) < 1.0f, "The end does not jump");
        }
        require_near(home_enter_background(0.18f), 0.289f, 0.03f, "Wave at 800 ms");
        require_near(home_enter_status(0.09f), 0.72f, 0.05f, "Status bar at 700 ms");
        require_near(lock_exit(0.2f).scale, 1.048f, 0.01f, "Lock screen at 200 ms");
        require_near(lock_exit(0.35f).light, 0.52f, 0.09f, "Lock screen light at 350 ms");
        require(lock_exit(0.0f).scale == 1.0f && lock_exit(0.0f).light == 1.0f, "The exit starts at rest");
        require(lock_exit(kLockExitSeconds).light == 0.0f, "The exit ends in black");
        // Real Vita at 700 ms: the bubbles leave their titles sideways, along the axis of the turned page.
        const auto basis = bubble_wobble_basis(std::cos(0.733f), std::sin(0.733f), 1.0f);
        const auto slot = home_slot_screen_position(0, 4, 0.0f);
        const auto flying = tilt_home_point(slot, kHomeScrollCenterY, basis, home_enter_depth(4, 0.09f));
        require_near(flying.x, 254.4f, 8.0f, "Flying bubble x");
        require_near(flying.y, 344.6f, 8.0f, "Flying bubble y");
        require_near(flying.scale, 1.338f, 0.08f, "Flying bubble size");

        // HomeVerticalScroll drag flick & rubber-band snap.
        HomeVerticalScroll scroll;
        scroll.set_page_count(3);
        scroll.begin_drag();
        scroll.drag_by(-160.0f, 0.12f); // Upward swipe (-1333 px/s finger -> +1333 px/s scroll)
        require(scroll.scroll_y() > 100.0f, "Upward swipe increases vertical scroll");
        const int target_page = scroll.end_drag();
        require(target_page == 1, "Upward flick should target page 1");
        for (int i = 0; i < 60; ++i) {
            scroll.step(1.0f / 60.0f);
        }
        require_near(scroll.scroll_y(), 512.0f, 0.25f, "Scroll must settle at 512 px for page 1");

        // Overscroll above page 0 should apply rubber-band elasticity and snap back to 0.
        scroll.jump_to_page(0);
        scroll.begin_drag();
        scroll.drag_by(200.0f, 0.5f);
        require(scroll.scroll_y() < 0.0f && scroll.scroll_y() > -120.0f,
            "Overscroll past top applies elastic resistance");
        require(scroll.end_drag() == 0, "Releasing top overscroll clamps to page 0");

        std::cout << "PASS home_layout_test\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
