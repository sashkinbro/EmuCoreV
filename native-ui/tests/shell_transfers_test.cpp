// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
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

#include "../shell/src/main/cpp/shell_transfers.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}
bool near(float a, float b) { return std::abs(a - b) < 1e-4f; }
} // namespace

int main() {
    using namespace shell_transfers;
    try {
        require(phase_from_int(0) == Phase::queued && phase_from_int(7) == Phase::install_failed,
            "Phase ordinals follow the host enum");
        require(!phase_from_int(-1) && !phase_from_int(kPhaseCount), "Out of range phase is rejected");

        require(is_active(Phase::queued) && is_active(Phase::downloading) && is_active(Phase::paused)
            && is_active(Phase::downloaded) && is_active(Phase::installing), "In-progress phases are active");
        require(!is_active(Phase::installed) && !is_active(Phase::download_failed)
            && !is_active(Phase::install_failed), "Finished phases are not active");
        for (int i = 0; i < kPhaseCount; ++i) {
            const auto p = *phase_from_int(i);
            require(!(can_cancel(p) && can_dismiss(p)), "An entry is either cancelled or dismissed");
        }
        require(can_cancel(Phase::downloading) && !can_cancel(Phase::installing), "Only downloads cancel");
        require(shows_bar(Phase::downloading) && shows_bar(Phase::installing) && !shows_bar(Phase::queued)
            && !shows_bar(Phase::installed), "Bar only while bytes or install progress move");

        require(near(bar_fraction(Phase::downloading, 25, 100, 0), .25f), "Download fraction");
        require(bar_fraction(Phase::downloading, 25, -1, 0) < 0.f, "Unknown size gives no fill");
        require(near(bar_fraction(Phase::downloading, 300, 100, 0), 1.f), "Fraction clamps at 1");
        require(near(bar_fraction(Phase::downloading, -5, 100, 0), 0.f), "Negative bytes clamp at 0");
        require(near(bar_fraction(Phase::installing, 0, 0, 60), .6f), "Install percent");
        require(near(bar_fraction(Phase::installing, 0, 0, 140), 1.f), "Install percent clamps");
        // 4 GiB-class sizes stay exact enough (64-bit byte counts).
        require(near(bar_fraction(Phase::paused, 3'000'000'000LL, 6'000'000'000LL, 0), .5f), "Large sizes");

        require(near(viewport_height(0), 0.f) && near(viewport_height(2), 2 * kEntryHeight)
            && near(viewport_height(9), 446.f) && near(viewport_height(9, 46.f), 400.f), "Five rows less 4 px at most");
        require(near(max_scroll(3), 0.f) && near(max_scroll(6), 6 * kEntryHeight - 446.f), "Scroll range");
        require(entry_at(10.f, 5.f, 0.f, 3) == 0 && entry_at(10.f, kEntryHeight + 1.f, 0.f, 3) == 1,
            "Entry hit test");
        require(entry_at(10.f, 5.f, kEntryHeight, 6) == 1, "Hit test follows the scroll");
        require(entry_at(-1.f, 5.f, 0.f, 3) == -1 && entry_at(kListWidth, 5.f, 0.f, 3) == -1
            && entry_at(10.f, viewport_height(3), 0.f, 3) == -1, "Outside the list is no entry");

        const auto icon = icon_rect(0.f, 0.f);
        require(icon.x + icon.w < kTextX && icon.y > 0.f && icon.y + icon.h < kEntryHeight, "The icon stands left of the text");
        const auto bar = bar_rect(100.f, 200.f);
        require(near(bar.w, 606.f) && near(bar.h, 12.f) && near(bar.x, 185.f) && near(bar.y, 245.f), "Bar rect");
        require(near(bar_fill(bar, 0.f).w, 0.f) && near(bar_fill(bar, -1.f).w, 0.f), "Empty fill");
        require(near(bar_fill(bar, .5f).w, 303.f), "Half fill");
        require(near(bar_fill(bar, .001f).w, bar.h), "Fill keeps its caps");
        require(near(bar_fill(bar, 2.f).w, bar.w), "Fill never exceeds the bar");
        require(near(signal_x(bar, .5f, 0.f), bar.x) && near(signal_x(bar, .5f, kSignalPeriod * .5f), bar.x + 151.5f),
            "Signal sweeps the filled part");
        require(near(signal_x(bar, -1.f, kSignalPeriod * .5f), bar.x + 303.f), "Unknown size sweeps the whole bar");

        const auto bubble = bubble_bar_rect(480.f, 272.f);
        require(near(bubble.x + bubble.w * .5f, 480.f) && bubble.y > 272.f && bubble.y + bubble.h < 272.f + 69.f,
            "Bubble bar is centred inside the bubble's lower half");

        require(confirm_button_at(confirm_button(0).x + 1.f, confirm_button(0).y + 1.f) == 0
            && confirm_button_at(confirm_button(1).x + 1.f, confirm_button(1).y + 1.f) == 1
            && confirm_button_at(1.f, 1.f) == -1, "Confirmation buttons");
        require(confirm_button(1).x + confirm_button(1).w <= kConfirmWidth, "Buttons fit the question");

        Entry e{"k", "PCSE00001", Phase::downloading, .5f, 0};
        require(select_action(e) == Action::confirm_cancel, "A download asks to cancel");
        e.phase = Phase::installing;
        require(select_action(e) == Action::none, "An install in progress has no action");
        e.phase = Phase::install_failed;
        require(select_action(e) == Action::dismiss, "A failed install without its package leaves the list");
        e.retryable = true;
        require(select_action(e) == Action::retry, "A failed install with its package installs again");
        e.phase = Phase::download_failed;
        require(select_action(e) == Action::dismiss, "Retry is only for installs");
        e.phase = Phase::installed;
        require(select_action(e) == Action::dismiss, "Installed leaves the list");

        require(time_left(-1).value < 0, "Unknown time shows nothing");
        require(time_left(0).value == 1 && !time_left(0).minutes, "Never 0 seconds while bytes remain");
        require(time_left(59).value == 59 && !time_left(59).minutes, "Seconds below a minute");
        require(time_left(60).value == 1 && time_left(60).minutes, "One minute");
        require(time_left(61).value == 2 && time_left(61).minutes, "Minutes round up");
        require(time_left(7200).value == 120, "Long downloads stay in minutes");

        std::vector<Entry> entries{{"1", "PCSE00001", Phase::downloading, .2f, 0}};
        std::unordered_set<std::string> seen;
        require(needs_attention(entries, seen), "New entry lights the orb");
        std::unordered_set<std::string> fresh;
        collect_new(entries, seen, fresh);
        require(fresh.size() == entries.size(), "What was not seen is drawn as new");
        mark_seen(entries, seen);
        require(!needs_attention(entries, seen), "Seen entry does not");
        entries[0].fraction = .8f;
        require(!needs_attention(entries, seen), "Progress alone does not light the orb");
        entries[0].phase = Phase::installed;
        require(needs_attention(entries, seen), "A new phase lights it again");
        mark_seen({}, seen);
        require(seen.empty(), "Forgotten when the list is empty");
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
    std::cout << "PASS shell_transfers\n";
    return 0;
}
