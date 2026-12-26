// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <emucorev/paf/livearea_sheet.h>

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
void require(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}
} // namespace

int main() {
    using namespace emucorev::paf;
    try {
        LiveAreaDeck deck;
        require(deck.is_home_active() && !deck.is_livearea_visible(), "Starts on Home");
        require(std::abs(kLiveAreaFoldFraction - 0.15f) < 1e-6f
            && std::abs(kLiveAreaCornerAspect - 0.80f) < 1e-6f,
            "Exact paf.elf PageTurn corner defaults");

        require(deck.open_or_focus("PCSE00089", 0, 251.0f, 130.0f), "Opens new LiveArea tab");
        require(deck.tab_count() == 1 && deck.is_livearea_visible(), "Tab active and visible");
        require(deck.is_open_anim_active() && deck.is_open_bubble_visible(), "Bubble spin starts active");
        const auto run = [&](int frames) { for (int i = 0; i < frames; ++i) deck.step(1.0f / 60.0f); };
        require(!deck.is_opening_sheet_visible() && deck.is_home_visible(), "First Home leaves, the page waits");

        // ~100 ms: Home is two thirds on its way out, the bubble almost on its place.
        run(6);
        require(std::abs(deck.home_offset_x() + 640.0f) < 1.0f, "Home leaves to the left at a constant speed");
        require(deck.open_bubble_pos().x < 260.0f && deck.open_bubble_alpha() == 1.0f, "The bubble does not follow Home");

        // ~200 ms: its back is seen, more than twice as large and further from the middle than on Home.
        run(6);
        require(!deck.is_home_visible() && deck.open_bubble_spin_y_rad() > 2.8f && deck.open_bubble_spin_y_rad() < 3.6f,
            "The bubble shows its back");
        require(deck.open_bubble_scale() > 1.9f && deck.open_bubble_pos().x < 200.0f, "The bubble comes towards the viewer");

        // ~500 ms: the page grows out of the middle under the fading bubble, its pictures are still missing.
        run(18);
        require(deck.is_opening_sheet_visible() && std::abs(deck.sheet_open_scale() - 0.45f) < 0.06f, "The page grows");
        require(deck.open_bubble_alpha() < 0.85f && deck.sheet_gate_alpha() == 0.0f, "The bubble fades before the gate comes");

        // ~750 ms: a little past its size, the gate half there; the pictures come after 900 ms.
        run(15);
        require(deck.sheet_open_scale() > 1.09f && deck.sheet_gate_alpha() > 0.5f && deck.sheet_frames_alpha() == 0.0f,
            "The page grows past its size");
        run(15);
        require(deck.sheet_gate_alpha() == 1.0f && deck.sheet_frames_alpha() > 0.2f && deck.sheet_frames_scale() < 0.95f,
            "The pictures grow last");

        // Finish the opening (1.35 s).
        run(24);
        require(!deck.is_open_anim_active(), "Open animation finishes cleanly");
        require(std::abs(deck.sheet_open_scale() - 1.0f) < 1e-4f, "Zoom settles at 1.0");
        require(std::abs(deck.tab_offset_x(0)) < 1e-4f, "Sheet centered at x=0");

        require(deck.slide_to_home(), "Slide back to Home");
        require(deck.is_home_active() && deck.tab_count() == 1, "Tab remains minimized in deck");
        for (int i = 0; i < 40; ++i) deck.step(1.0f / 60.0f);
        require(!deck.is_livearea_visible(), "Sheet slid offscreen after settle");
        require(std::abs(deck.home_offset_x()) < 1e-4f, "Home centered after slide");

        // Open a second app: inserted at index 0 right next to Home, pushing previous tab to index 1.
        require(deck.open_or_focus("PCSE00291", 1, 480.0f, 130.0f), "Opens second LiveArea tab");
        require(deck.tab_count() == 2 && deck.tabs()[0].title_id == "PCSE00291"
            && deck.tabs()[1].title_id == "PCSE00089", "Newest tab inserted at index 0");
        for (int i = 0; i < 90; ++i) deck.step(1.0f / 60.0f);
        require(deck.slide_right() && deck.active_tab_index() == 1, "Slide right to older tab");
        for (int i = 0; i < 40; ++i) deck.step(1.0f / 60.0f);
        require(std::abs(deck.tab_offset_x(1)) < 1e-4f, "Older tab centered after slide_right");

        require(deck.slide_to_tab(0), "Slide back to newest tab");
        require(deck.is_livearea_visible() && deck.tab_offset_x(0) < -900.0f, "Tab 0 starts off left");
        for (int i = 0; i < 40; ++i) deck.step(1.0f / 60.0f);
        require(std::abs(deck.tab_offset_x(0)) < 1e-4f, "Tab 0 glided back to center");

        require(deck.begin_peel_drag(875.0f, 70.0f), "Top-right corner hit-test succeeds");
        require(deck.update_peel_drag(835.0f, 110.0f), "Drag updates fold point");
        require(deck.end_peel_drag(false) == LiveAreaPeelEndResult::returned, "Short drag returns");
        for (int i = 0; i < 40; ++i) deck.step(1.0f / 60.0f);
        require(deck.displayed_tab()->peel_state == LiveAreaPeelState::rest, "Returned to rest");

        require(deck.begin_peel_drag(875.0f, 70.0f), "Corner hit-test for full peel");
        require(deck.update_peel_drag(420.0f, 380.0f), "Long diagonal drag");
        require(deck.end_peel_drag(false) == LiveAreaPeelEndResult::started_close, "Long drag starts peel close");
        {
            // The next page to the left comes in 430 ms after the release and is there 350 ms later; the chip shrinks first.
            LiveAreaDeck closing = deck;
            const int tabs = closing.tab_count();
            for (int i = 0; i < 25; ++i) closing.step(1.0f / 60.0f);
            require(closing.tab_count() == tabs && closing.closed_chip_scale() == 0.0f, "Nothing comes in at 415 ms");
            for (int i = 0; i < 4; ++i) closing.step(1.0f / 60.0f);
            require(closing.tab_count() == tabs - 1 && closing.closed_chip_scale() > 0.1f && closing.closed_chip_scale() < 0.9f,
                "The chip of the closed page shrinks");
            const float left = std::abs(closing.home_offset_x() + float(closing.active_tab_index() + 1) * 960.0f);
            require(left > 480.0f && left < 960.0f, "The page to the left is coming in");
            for (int i = 0; i < 20; ++i) closing.step(1.0f / 60.0f);
            require(std::abs(closing.home_offset_x() + float(closing.active_tab_index() + 1) * 960.0f) < 0.5f
                && closing.closed_chip_scale() == 0.0f, "The page to the left is in its place");
        }
        // Peel completes at 0.50s (30 frames), leaving gap so tab 1 doesn't pop while sliding to Home!
        for (int i = 0; i < 31; ++i) deck.step(1.0f / 60.0f);
        require(deck.tab_count() == 1 && deck.is_home_active(), "Peel removes tab and sets Home active");
        require(deck.tab_offset_x(0) >= 900.0f, "Remaining tab stays offscreen right during Home return slide");
        for (int i = 0; i < 40; ++i) deck.step(1.0f / 60.0f);
        require(std::abs(deck.home_offset_x()) < 1e-4f, "Home glided cleanly to center");
        require(std::abs(deck.tab_offset_x(0) - 960.0f) < 1e-4f, "Remaining tab settles at +960");

        std::cout << "PASS livearea_sheet_test\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
