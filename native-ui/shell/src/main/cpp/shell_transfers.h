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
// Guest (PKGj) downloads and installs as the PS Vita shell presents them: the notification list
// entries, the notification orb state and the Home bubble of a title being downloaded/installed.
// Pure data and layout, no Android or GL dependencies (tests/shell_transfers_test.cpp).
//
// Firmware sources (3.74; vs0:vsh/shell/indicator_plugin.rco unless stated, RCO dumps under
// artifacts/rco-dump):
// - Notification list, template 7b4f51c1: 30% black dim plane (style 9e4c88b9), the callout plane
//   80a00d66 with texture fec9dfd8 (the balloon with the tail, the same as the "There are no
//   notifications." balloon) holding list_view bcae5ee5, 398 px wide.
// - List entry, template 7678de85: list_item with a button (bg e1e2f764, glow a753c6d6, both 3x3
//   div); texts c225a584 (font 24, word wrap, ellipsis) and 863b712c (font 16, 2 lines, pitch 19);
//   progressbar 2fd67bcb, 314 x 12, style db7e2ecd: base 53e25bfa, bar_back 3315b17b, bar_fore
//   301ef5d2 tinted (0.6, 1, 0, 1), signal a9315c75 (signal_anim=1), glow e3367205 tinted
//   (0.8, 1, 0.5, 1), additive, scale 2.5. The bar textures live in the PAF common resource:
//   36x14 (signal 64x14, glow 64x32), div_mode 3x1, margin_h = margin_v = 1.
// - Entry icons: 64x64 textures bb2891ac (download) and 7fe74d8e (application).
// - Orb: 6821404a idle, e062c41f the lit orb (same 120x110 frame), 94de0b89 its glow.
// - Strings: 3daa9cbd "Waiting to download...", 02139f28 "Downloading...", b29438d3 "Paused",
//   501258e7 "Waiting to install...", 2a862367 "Installing...", 36328571 "Installation complete.",
//   77f396a2 "Could not install.", 8973c036 "Do you want to cancel this download?",
//   1f2827c8 "%1 Minutes Left", 95954687 "%1 Seconds Left" (also in download_plugin);
//   download_plugin d09e6f9d "Could not download." (its first line); location_plugin Yes / No.
//
// - A failed or pending install is installed by selecting its notification: topmenu_plugin /
//   applauncher_plugin bb293247, c1223b2b, c29f0c5c ("You can install the application by selecting
//   the notification for this application in the notification list.") - hence Action::retry.
// - No firmware string formats a download speed or a byte count (none in any of the 18 RCOs'
//   string tables): the entry shows no speed; the "done / total" size line is PROVISIONAL.
//
// Not in the RCO (placed by indicator_plugin / SceShell code that is not traced yet) and therefore
// PROVISIONAL: the entry height and the icon/text/bar placement inside an entry, the number of
// entries shown before the list scrolls, the bar's default 3x1 div ratio, the signal sweep period,
// the cancel confirmation layout and the bar drawn over a Home bubble.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace shell_transfers {

// Same order as the host's GuestTransferPhase / ShellTransfer.Phase ordinals.
enum class Phase : int {
    queued = 0,
    downloading,
    paused,
    download_failed,
    downloaded,
    installing,
    installed,
    install_failed,
};
inline constexpr int kPhaseCount = 8;
inline constexpr std::size_t kMaxEntries = 64;

inline std::optional<Phase> phase_from_int(int value) {
    if (value < 0 || value >= kPhaseCount) return std::nullopt;
    return static_cast<Phase>(value);
}

// Still in progress: the Home bubble shows the transfer and the orb stays lit for it.
inline bool is_active(Phase p) {
    return p == Phase::queued || p == Phase::downloading || p == Phase::paused
        || p == Phase::downloaded || p == Phase::installing;
}
// The firmware asks "Do you want to cancel this download?" for these.
inline bool can_cancel(Phase p) {
    return p == Phase::queued || p == Phase::downloading || p == Phase::paused;
}
// Finished or failed entries leave the list when selected.
inline bool can_dismiss(Phase p) {
    return p == Phase::download_failed || p == Phase::downloaded || p == Phase::installed
        || p == Phase::install_failed;
}
// Entries that carry the progress bar.
inline bool shows_bar(Phase p) {
    return p == Phase::downloading || p == Phase::paused || p == Phase::installing;
}

// Fill of the bar, 0..1; negative when the download size is unknown (empty bar, signal only).
inline float bar_fraction(Phase p, std::int64_t bytes_done, std::int64_t bytes_total, int install_percent) {
    switch (p) {
    case Phase::downloading:
    case Phase::paused:
        if (bytes_total <= 0) return -1.f;
        return std::clamp(static_cast<float>(static_cast<double>(std::max<std::int64_t>(bytes_done, 0))
            / static_cast<double>(bytes_total)), 0.f, 1.f);
    case Phase::installing:
        return static_cast<float>(std::clamp(install_percent, 0, 100)) / 100.f;
    case Phase::downloaded:
    case Phase::installed:
        return 1.f;
    default:
        return 0.f;
    }
}

struct Entry {
    std::string key;
    std::string title_id;
    Phase phase = Phase::queued;
    float fraction = 0.f;
    std::uint32_t text_image_id = 0; // host raster: title and status lines
    std::uint32_t icon_image_id = 0; // host raster of the title's icon0, 0 until known
    bool retryable = false;          // failed install whose package is kept
};

// What selecting an entry does.
enum class Action { none, confirm_cancel, dismiss, retry };
inline Action select_action(const Entry& e) {
    if (can_cancel(e.phase)) return Action::confirm_cancel;
    if (e.phase == Phase::install_failed && e.retryable) return Action::retry;
    if (can_dismiss(e.phase)) return Action::dismiss;
    return Action::none;
}

// "%1 Minutes Left" from a minute on, "%1 Seconds Left" below (PROVISIONAL: the firmware switch
// point and rounding are not traced; rounded up so the count never reads 0 while bytes remain).
// Returns {value, minutes?}; value < 0 when there is nothing to show.
struct TimeLeft { long long value = -1; bool minutes = false; };
inline TimeLeft time_left(long long eta_seconds) {
    if (eta_seconds < 0) return {};
    if (eta_seconds < 60) return {std::max(eta_seconds, 1LL), false};
    return {(eta_seconds + 59) / 60, true};
}

struct Rect {
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

// Firmware sizes.
inline constexpr float kListWidth = 398.f;  // list_view bcae5ee5
inline constexpr float kBarWidth = 314.f;   // progressbar 2fd67bcb
inline constexpr float kBarHeight = 12.f;
inline constexpr float kIconSize = 64.f;    // bb2891ac / 7fe74d8e
inline constexpr float kBarTexWidth = 36.f, kBarTexHeight = 14.f;

// PROVISIONAL entry layout: the text column and the bar share the 314 px column at the list's right
// edge, the icon is centred in the 84 px left of it.
inline constexpr float kEntryHeight = 96.f;
inline constexpr float kTextX = kListWidth - kBarWidth;
inline constexpr float kIconX = (kTextX - kIconSize) * .5f;
inline constexpr float kIconY = (kEntryHeight - kIconSize) * .5f;
// The text raster is narrower than the bar so that the numbers (size, time left) stay inside the card.
inline constexpr float kTextWidth = kBarWidth - 16.f;
inline constexpr float kTextY = 6.f;   // title centred 14 px into the raster, status lines (pitch 19) at 37 and 56
inline constexpr float kTextHeight = 64.f;
inline constexpr float kBarY = 74.f;
inline constexpr std::size_t kVisibleEntries = 4;
inline constexpr float kListPadding = 14.f;     // inside the balloon body, above and below the list
inline constexpr float kSignalPeriod = 1.5f;    // seconds per signal sweep

inline float viewport_height(std::size_t count) {
    return static_cast<float>(std::min(count, kVisibleEntries)) * kEntryHeight;
}
inline float max_scroll(std::size_t count) {
    return std::max(0.f, static_cast<float>(count) * kEntryHeight - viewport_height(count));
}
// Entry under a point given relative to the list viewport's top-left corner; -1 for none.
inline int entry_at(float local_x, float local_y, float scroll, std::size_t count) {
    if (local_x < 0.f || local_x >= kListWidth || local_y < 0.f || local_y >= viewport_height(count)) return -1;
    const int index = static_cast<int>(std::floor((local_y + scroll) / kEntryHeight));
    return index >= 0 && static_cast<std::size_t>(index) < count ? index : -1;
}
inline Rect icon_rect(float entry_x, float entry_y) { return {entry_x + kIconX, entry_y + kIconY, kIconSize, kIconSize}; }
inline Rect text_rect(float entry_x, float entry_y) { return {entry_x + kTextX, entry_y + kTextY, kTextWidth, kTextHeight}; }
inline Rect bar_rect(float entry_x, float entry_y) { return {entry_x + kTextX, entry_y + kBarY, kBarWidth, kBarHeight}; }

// The fore plane never gets narrower than its two caps (3x1 div), and is absent at zero.
inline Rect bar_fill(const Rect& bar, float fraction) {
    if (!(fraction > 0.f)) return {bar.x, bar.y, 0.f, bar.h};
    const float w = std::clamp(bar.w * std::min(fraction, 1.f), bar.h, bar.w);
    return {bar.x, bar.y, w, bar.h};
}
// Centre x of the signal glint sweeping across the filled part (the whole bar when the size is unknown).
inline float signal_x(const Rect& bar, float fraction, float seconds) {
    const float span = fraction < 0.f ? bar.w : bar_fill(bar, fraction).w;
    const float t = std::fmod(std::max(seconds, 0.f), kSignalPeriod) / kSignalPeriod;
    return bar.x + span * t;
}

// PROVISIONAL bar across the lower part of a Home bubble (138 px), above the title label.
inline constexpr float kBubbleBarWidth = 96.f, kBubbleBarOffsetY = 38.f;
inline Rect bubble_bar_rect(float bubble_cx, float bubble_cy) {
    return {bubble_cx - kBubbleBarWidth * .5f, bubble_cy + kBubbleBarOffsetY, kBubbleBarWidth, kBarHeight};
}

// PROVISIONAL cancel confirmation inside the balloon: message, then No / Yes side by side.
inline constexpr float kConfirmMessageHeight = 72.f;
inline constexpr float kConfirmButtonWidth = 170.f, kConfirmButtonHeight = 48.f, kConfirmGap = 18.f;
inline float confirm_height() { return kConfirmMessageHeight + kConfirmButtonHeight + 10.f; }
inline Rect confirm_button(int index) {   // 0 = Yes (left), 1 = No (right)
    const float total = kConfirmButtonWidth * 2.f + kConfirmGap;
    const float x0 = (kListWidth - total) * .5f;
    return {x0 + static_cast<float>(index) * (kConfirmButtonWidth + kConfirmGap), kConfirmMessageHeight,
        kConfirmButtonWidth, kConfirmButtonHeight};
}
inline int confirm_button_at(float local_x, float local_y) {
    for (int i = 0; i < 2; ++i) if (confirm_button(i).contains(local_x, local_y)) return i;
    return -1;
}

// PROVISIONAL (a request beyond the firmware): the Clear All button under the list, the swipe-away of a card.
inline constexpr float kClearAreaHeight = 46.f, kClearButtonWidth = 250.f, kClearButtonHeight = 36.f;
inline constexpr float kSwipeDistance = 110.f;     // dragged this far sideways, a card leaves
inline constexpr float kRemoveSeconds = 0.22f;     // slide out, the rest pulls up from 0.1 s
inline Rect clear_button(float list_x, float list_y, float content_h) {
    return {list_x + (kListWidth - kClearButtonWidth) * .5f, list_y + content_h + 6.f, kClearButtonWidth, kClearButtonHeight};
}

// Orb: lit while an entry reached a state the user has not seen in the list yet.
inline std::string seen_token(const Entry& e) { return e.key + '#' + std::to_string(static_cast<int>(e.phase)); }
inline bool needs_attention(const std::vector<Entry>& entries, const std::unordered_set<std::string>& seen) {
    return std::any_of(entries.begin(), entries.end(),
        [&](const Entry& e) { return !seen.contains(seen_token(e)); });
}
inline void mark_seen(const std::vector<Entry>& entries, std::unordered_set<std::string>& seen) {
    seen.clear(); // entries that left the list are forgotten
    for (const auto& e : entries) seen.insert(seen_token(e));
}

} // namespace shell_transfers
