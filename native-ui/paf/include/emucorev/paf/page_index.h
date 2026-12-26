// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>

namespace emucorev::paf {

// The index of the open pages: the PS button on a LiveArea turns every open page to the side and lays them out next to each
// other, Home first; free places are pale sheets. Places and times are measured on real Vita frames.
// Slot 0 is Home, slot n the n-th LiveArea. x is on the 960 px screen; a wider display begins left of it (layout()).
struct PageIndexPose {
    float left = 0.f;   // where the left edge of the sheet is seen
    float scale = 1.f;  // size of that edge
    float yaw = 0.f;    // the right edge goes away from the viewer, radians
};

class PageIndex {
public:
    static constexpr int kSlots = 7;
    static constexpr float kIconCentreX = 60.f;  // from the left edge of a slot
    static constexpr float kIconCentreY = 120.f;
    static constexpr float kIconSize = 78.f;
    static constexpr float kTitleTop = 174.f;    // titles run downwards from here
    static constexpr float kPopSeconds = .1f;
    static constexpr float kMoveSeconds = .28f;

    // Where the places begin, over how many pixels they are spread, and the distance of two pages of the pager.
    void layout(float left, float width, float page) noexcept { left_ = left; spread_ = width / 960.f; page_ = page; }

    void open() noexcept;
    // Turns the pages back; the pager stands on the page that was chosen already.
    void close() noexcept;
    void reset() noexcept;
    void step(float seconds) noexcept;

    [[nodiscard]] bool is_open() const noexcept { return open_; }
    [[nodiscard]] bool active() const noexcept { return open_ || time_ > 0.f; }
    // 0 the pager, 1 the index.
    [[nodiscard]] float progress() const noexcept;
    // The gate, texts and buttons of a LiveArea leave its sheet; icon and title of the index appear.
    [[nodiscard]] float content_alpha() const noexcept;
    [[nodiscard]] float label_alpha() const noexcept;

    // The slot under the finger or the key focus comes forward; -1 none.
    void raise(int slot) noexcept { raised_ = slot; }
    [[nodiscard]] int raised() const noexcept { return raised_; }

    [[nodiscard]] float slot_left(int slot) const noexcept;
    // pager: the page the deck stands on (0 Home), as LiveAreaDeck::pager_position().
    [[nodiscard]] PageIndexPose pose(int slot, float pager) const noexcept;
    // The slot at a screen position, of the `pages` open ones (Home counted); -1 on a free sheet.
    [[nodiscard]] int slot_at(float x, int pages) const noexcept;

private:
    [[nodiscard]] float place(int slot) const noexcept;

    float left_ = 0.f, spread_ = 1.f, page_ = 960.f;
    bool open_ = false;
    float time_ = 0.f;  // 0..1
    int raised_ = -1;
    std::array<float, kSlots> pop_{};
};

} // namespace emucorev::paf
