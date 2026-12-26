// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstdint>
#include <utility>

#include <emucorev/paf/bubble_motion.h>

namespace emucorev::paf {

inline constexpr float kHomeLogicalWidth = 960.0f;
inline constexpr float kHomeLogicalHeight = 544.0f;
inline constexpr float kHomeStatusBarHeight = 32.0f;
inline constexpr float kHomeScrollCenterX = 480.0f;
inline constexpr float kHomeScrollCenterY = 288.0f;
inline constexpr float kHomePageHeight = 512.0f;
inline constexpr float kHomeBubbleSize = 138.0f;
inline constexpr float kHomeFocusRingSize = 207.0f; // 138 + 69 (shell.elf 0x810d4134)
inline constexpr int kHomeSlotsPerPage = 10;

struct HomeSlotOffset {
    float dx; // +right from scroll container center
    float dy; // +up in PAF coordinate space (subtract from center Y for screen Y)
};

enum class HomeGridLayout {
    home,
    folder,
};

enum class HomeDpadDirection {
    left,
    right,
    up,
    down,
};

struct HomeScreenPoint {
    float x;
    float y;
};

// Reconstructed 10-slot 3-4-3 bubble tables from shell.elf (0x810d4190 / 0x810bb6f8).
const std::array<HomeSlotOffset, kHomeSlotsPerPage>& home_slot_offsets(HomeGridLayout layout) noexcept;

HomeScreenPoint home_slot_screen_position(int page, int slot, float scroll_y,
    HomeGridLayout layout = HomeGridLayout::home) noexcept;

// Computes the nearest occupied (page, slot) target for 4-way DPAD navigation across
// the 3-4-3 honeycomb and vertical pages.
std::pair<int, int> home_dpad_neighbor(int page, int slot, int item_count, int page_count,
    HomeDpadDirection direction, HomeGridLayout layout = HomeGridLayout::home) noexcept;

// Per-bubble 60Hz scroll spring (shell.elf FUN_810ccdfe).
struct HomeBubbleFloatState {
    float spring_x = 0.0f;
    float spring_y = 0.0f;
    float vel_x = 0.0f;
    float vel_y = 0.0f;
    float prev_scroll_y = 0.0f;
    float press_scale = 1.0f;
    std::uint32_t seed = 0;
};

HomeBubbleFloatState make_bubble_float_state(int page, int slot, float initial_scroll_y = 0.0f) noexcept;

void step_bubble_float(HomeBubbleFloatState& state, float dt_seconds, float scroll_y, bool is_pressed) noexcept;

HomeScreenPoint bubble_float_offset(const HomeBubbleFloatState& state) noexcept;

// The bubbles of a Home page do not float one by one: the whole page turns slowly on the shell's wobble basis
// (bubble_wobble_basis, one turn in 12.57 s) and is seen in perspective, so one side comes nearer and grows while
// the other recedes. The titles stay. Fitted to 9 frames of a real Vita (61 bubbles, 1.3 px rms).
struct HomeTiltedPoint {
    float x;
    float y;
    float scale; // of the bubble itself
};
// A bubble in front of the page (depth) moves along the turned page's own axis.
HomeTiltedPoint tilt_home_point(HomeScreenPoint point, float page_center_y, const BubbleBasis& basis,
    float depth = 0.0f) noexcept;

// A bubble's own depth in front of the page: how far it moves off the centre of view and grows.
HomeTiltedPoint raise_home_point(HomeTiltedPoint point, float depth) noexcept;

// The bubble of a title that was just installed: it fades in on its slot with its title, leaps towards the viewer and
// settles; the title stays on the slot. The order and the height of the leap are measured on 12 frames of a real Vita.
// PROVISIONAL: the time scale is that of the shell's bubble spring (FUN_810ccdfe: velocity x0.95 and offset x0.90 per
// 1/60 s), the frames could not be timed better than 0.2 s.
struct HomeArrival {
    float depth;
    float alpha;
};
inline constexpr float kHomeArrivalSeconds = 1.8f;
HomeArrival home_arrival(float seconds) noexcept;

// The bubbles of the page when Home comes up after the lock screen (shell.elf FUN_810cdb32): each flies from the
// viewer (z 1000) to its slot in 500 ms on curve 0x20 (it overshoots by a tenth), after its slot's delay of
// {6,1,7,5,0,2,8,4,3,9} x 25 ms; title and bubble together. The eye is 1075 away (label sizes of 8 frames of a real
// Vita, within 1 %); the depth returned is for raise_home_point / tilt_home_point, kHomeEnterHidden or more: not yet seen.
inline constexpr float kHomeEnterSeconds = 0.725f;
inline constexpr float kHomeEnterHidden = 840.0f;
float home_enter_depth(int slot, float seconds) noexcept;

// The rest of that change, seconds since Home came up (fitted to 24 frames of a real Vita): the wave comes out of
// black in 500 ms (sine in and out), the clock and the battery make room for the notification orb in 200 ms.
float home_enter_background(float seconds) noexcept;
float home_enter_status(float seconds) noexcept;

// The lock screen after the page was released far enough: it comes nearer (scale) while the page turns over, then goes
// black; Home comes up after kLockExitSeconds. Seconds since the release, fitted to the same frames.
struct LockExit {
    float scale;
    float light;
};
inline constexpr float kLockExitSeconds = 0.6f;
LockExit lock_exit(float seconds) noexcept;

// Vertical multi-page ScrollView model for PS Vita LiveArea Home (page height = 512 px, snap power = 25).
class HomeVerticalScroll {
public:
    static constexpr float kSnapPower = 25.0f;
    static constexpr float kOverscrollElasticity = 0.35f;
    static constexpr float kFlickVelocityThreshold = 180.0f;

    void set_page_count(int page_count) noexcept;
    [[nodiscard]] int page_count() const noexcept { return page_count_; }
    [[nodiscard]] int current_page() const noexcept { return current_page_; }
    [[nodiscard]] float scroll_y() const noexcept { return scroll_y_; }
    [[nodiscard]] float velocity_y() const noexcept { return velocity_y_; }
    [[nodiscard]] bool is_dragging() const noexcept { return dragging_; }
    [[nodiscard]] bool is_settling() const noexcept;

    void begin_drag() noexcept;
    void drag_by(float finger_delta_y, float dt_seconds) noexcept;
    // Ends pointer drag; returns the newly targeted page index.
    int end_drag() noexcept;
    void snap_to_page(int page) noexcept;
    void jump_to_page(int page) noexcept;
    void step(float dt_seconds) noexcept;

private:
    float min_scroll_y() const noexcept { return 0.0f; }
    float max_scroll_y() const noexcept;

    int page_count_ = 1;
    int current_page_ = 0;
    float scroll_y_ = 0.0f;
    float target_y_ = 0.0f;
    float velocity_y_ = 0.0f;
    bool dragging_ = false;
};

} // namespace emucorev::paf
