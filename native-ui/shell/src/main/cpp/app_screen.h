// SPDX-FileCopyrightText: 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// Native host for full-screen shell applications (Trophy Collection, Settings,
// Quick Saves). The host (Kotlin) lays out and rasterizes every row and the
// header at 1x; this renderer owns what the PAF list widgets own on the Vita:
// the page stack and its transitions, list scrolling with inertia and
// overscroll, touch/key focus, the plate/glow button planes and the corner
// back button. All coordinates are in the original 960x544 content space.

#include "focus_frame.h"

#include <emucorev/paf/page_stack.h>
#include <emucorev/paf/sprite_renderer.h>

#include <GLES3/gl32.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace shell_app {

struct Row {
    std::uint32_t image = 0;       // host raster, drawn at (0,0,w,h) in the row
    std::uint32_t plate = 0;       // button bg plane (stretched like PAF planeobj)
    std::uint32_t glow = 0;        // additive focus/press plane
    float x = 0.f, width = 960.f;  // row placement inside the list
    float height = 80.f;
    float image_width = 0.f, image_height = 0.f;
    bool selectable = true;
    // A PAF slidebar row (value 0..1), negative = none. Its value changes are reported as
    // on_row(kSliderRowBase - permille).
    float slider = -1.f;
    // Centre of the "?" button of a row that explains itself, from the row's left end; 0 = none.
    float help = 0.f;
    // Stands beside the previous row (picture tiles).
    bool same_line = false;
    // The part that takes the key focus and the press glow (x, y, w, h in the row): the check box of a check box row, the
    // frame of a tile, a button. No width: the whole row, with the focus band.
    std::array<float, 4> focus{};
    // Pressing it takes its tick away (another sound).
    bool checked = false;
};

// on_row codes besides row indices: the options corner button (or triangle) and slider values.
constexpr int kOptionsRow = -2;
constexpr int kSliderRowBase = -1000;
// The "?" button of a row: kHelpRowBase - row.
constexpr int kHelpRowBase = -5000;

struct Page {
    std::string app;
    int key = 0;
    std::uint32_t background = 0;
    std::uint32_t header = 0;
    std::array<float, 4> header_rect{};  // x, y, w, h
    std::array<float, 4> list_rect{0.f, 96.f, 960.f, 384.f};
    std::vector<Row> rows;
    // The page has an options corner button (paf common style d7220c5c, bottom right, triangle).
    bool options = false;
    std::array<float, 4> corner_color{0.16f, 0.15f, 0.22f, 0.8f};
    int focus = -1;
    float scroll = 0.f;
    float velocity = 0.f;
    float row_top(int index) const noexcept {
        float y = 0.f;
        for (int i = 1; i <= index && i < int(rows.size()); ++i) y += step_down(i);
        return y;
    }
    // From the top of the row before to the top of row i.
    float step_down(int i) const noexcept {
        return i <= 0 || rows[std::size_t(i)].same_line ? 0.f : rows[std::size_t(i) - 1].height;
    }
    float content_height() const noexcept { return rows.empty() ? 0.f : row_top(int(rows.size()) - 1) + rows.back().height; }
    float max_scroll() const noexcept { return std::max(0.f, content_height() - list_rect[3]); }
};

// restore: the application comes back where it was (the shell returned from a game started
// from it); the page replaces the stack and is shown without an opening animation.
enum class Transition { none = 0, push = 1, pop = 2, replace = 3, open = 4, restore = 5 };

struct Canvas {
    float cw = 960.f, ch = 544.f, cx0 = 0.f, cy0 = 0.f;
    float edge_left = 0.f, edge_bottom = 544.f;
    float ss = 1.f;  // framebuffer pixels per canvas unit (scissor rectangles)
};

class AppScreen {
public:
    std::function<void(const std::string&, int, int)> on_row;   // app, page key, row
    std::function<void(const std::string&, int)> on_back;       // app, page key
    std::function<void(int)> on_sound;
    // x, top, height, view, total, scroll, alpha: the shell's scroll bar.
    std::function<void(float, float, float, float, float, float, float)> draw_scroll_bar;
    std::uint32_t back_icon = 0;       // corner_button corner_obj (352ffde1)
    std::uint32_t back_bg = 0;         // corner_button bg_obj (fb2979d5)
    std::uint32_t back_gloss = 0;      // corner_button highlight_obj (c903feec): the glass highlight, always shown
    std::uint32_t back_highlight = 0;  // the glow while pressed (60a6dc16)
    std::uint32_t options_icon = 0;    // options corner_button corner_obj (4fdb2f08)
    std::uint32_t slider_base = 0;     // the bar of a slidebar row (53e25bfa); plate and glow of the row are its knob
    std::uint32_t help_glow = 0;       // the "?" button while pressed (e4c0127d)

    bool active() const noexcept { return (!pages_.empty() && !suspended_) || closing_ > 0.f; }
    // The application runs behind its LiveArea (PS button): its pages wait, nothing of it is drawn or gets input.
    bool suspended() const noexcept { return suspended_ && !pages_.empty(); }
    void suspend() {
        if (pages_.empty() || suspended_) return;
        settle();
        closing_page_ = pages_.back();
        closing_ = 1.f;
        suspended_ = true;
    }
    void resume() {
        if (!suspended_) return;
        suspended_ = false;
        closing_ = 0.f;
        open_ = 0.f;
    }
    bool visible() const noexcept { return active(); }
    const std::string& app() const noexcept { static const std::string none; return pages_.empty() ? none : pages_.back().app; }
    int page_key() const noexcept { return pages_.empty() ? 0 : pages_.back().key; }

    // Where a popup list of the top page points (content coordinates): the value end of a row
    // (PROVISIONAL) or the options corner button (kOptionsRow). False when there is no such anchor.
    bool anchor(int row, float& x, float& y) const noexcept {
        if (pages_.empty()) return false;
        const auto& p = pages_.back();
        if (row == kOptionsRow) {
            if (!p.options) return false;
            x = options_x_ + 45.f;
            y = back_y_ + 45.f;
            return true;
        }
        if (row < 0 || row >= int(p.rows.size())) return false;
        const auto& r = p.rows[std::size_t(row)];
        x = p.list_rect[0] + r.x + r.width - 46.f;
        y = std::clamp(p.list_rect[1] - p.scroll + p.row_top(row) + r.height * .5f, p.list_rect[1],
            p.list_rect[1] + p.list_rect[3]);
        return true;
    }

    // True while the application covers the whole display (opened, not closing): the shell
    // below it (wave, Home, LiveArea) is not drawn, as on the Vita where the application owns
    // the screen under the status bar.
    bool covers_display() const noexcept {
        return !pages_.empty() && !suspended_ && closing_ <= 0.f && open_ >= 1.f;
    }

    // A list panel is open at [row]: the other rows and the corner buttons step back (0..1).
    void set_dim(int row, float amount) noexcept { dim_row_ = row; dim_ = amount; }

    // How much of the display the application takes while it opens (0..1) and gives back while it closes.
    float cover() const noexcept { return closing_ > 0.f ? ease(closing_) : pages_.empty() || suspended_ ? 0.f : ease(open_); }

    // Finishes running animations (the session is carried over a lost surface).
    void settle() noexcept {
        open_ = 1.f;
        change_ = Change::none;
        leaving_.clear();
        if (closing_ > 0.f) { closing_ = 0.f; closing_page_ = Page{}; }
        dragging_ = moved_ = back_pressed_ = false;
        press_row_ = release_row_ = -1;
        release_glow_ = 0.f;
        for (auto& p : pages_) p.velocity = 0.f;
    }

    void show(Page page, Transition transition) {
        if (transition == Transition::restore) {
            if (page.focus >= 0 && page.focus < int(page.rows.size())) {
                // Keep the focused row (the save that was loaded) in view.
                const float top = page.row_top(page.focus);
                const float bottom = top + page.rows[std::size_t(page.focus)].height;
                if (bottom > page.scroll + page.list_rect[3]) page.scroll = bottom - page.list_rect[3];
                page.scroll = std::clamp(page.scroll, 0.f, page.max_scroll());
            }
            pages_.clear();
            suspended_ = false;
            pages_.push_back(std::move(page));
            settle();
            return;
        }
        if (transition == Transition::open || pages_.empty()) {
            pages_.clear();
            suspended_ = false;
            leaving_.clear();
            pages_.push_back(std::move(page));
            open_ = 0.f;
            closing_ = 0.f;
            change_ = Change::none;
            return;
        }
        if (transition == Transition::replace) {
            // Keep the list position when a page refreshes itself in place.
            auto& current = pages_.back();
            if (current.key == page.key) {
                page.scroll = std::min(current.scroll, page.max_scroll());
                if (page.focus < 0) page.focus = current.focus;
            }
            current = std::move(page);
            return;
        }
        leaving_.clear();
        if (transition == Transition::pop) leaving_ = {pages_.back()};
        if (transition == Transition::pop && pages_.size() > 1) pages_.pop_back();
        if (transition == Transition::pop) {
            if (!pages_.empty() && pages_.back().key == page.key) {
                page.scroll = std::min(pages_.back().scroll, page.max_scroll());
                if (page.focus < 0) page.focus = pages_.back().focus;
                pages_.back() = std::move(page);
            } else {
                pages_.back() = std::move(page);
            }
        } else {
            pages_.push_back(std::move(page));
        }
        change_ = transition == Transition::pop ? Change::back : Change::forth;
        change_time_ = 0.f;
        opened_row_ = std::exchange(release_row_, -1);
        release_glow_ = 0.f;
    }

    // Begins the way back to the page behind with the pictures it already has; the host's fresh ones follow as a
    // replacement. False when that page is not there (the session was restored on a deeper page).
    bool return_to_previous(int key) {
        if (pages_.size() < 2 || pages_[pages_.size() - 2].key != key) return false;
        show(Page(pages_[pages_.size() - 2]), Transition::pop);
        return true;
    }

    void close() {
        if (pages_.empty()) return;
        if (std::exchange(suspended_, false)) { pages_.clear(); leaving_.clear(); return; }
        closing_page_ = pages_.back();
        pages_.clear();
        leaving_.clear();
        change_ = Change::none;
        closing_ = 1.f;
    }

    void step(float dt) {
        // PROVISIONAL: the 300 ms zoom of an application that opens.
        if (open_ < 1.f) open_ = std::min(1.f, open_ + dt / 0.3f);
        if (change_ != Change::none) {
            change_time_ += dt;
            if (change_time_ >= kLeaveSeconds) leaving_.clear();
            if (change_time_ >= emucorev::paf::kPageDoorSeconds) change_ = Change::none;
        }
        if (closing_ > 0.f) closing_ = std::max(0.f, closing_ - dt / 0.25f);
        if (pages_.empty()) return;
        auto& p = pages_.back();
        if (!dragging_) {
            p.scroll += p.velocity * dt;
            p.velocity *= std::pow(0.02f, dt);  // ~98% velocity loss per second
            if (std::abs(p.velocity) < 4.f) p.velocity = 0.f;
            const float max = p.max_scroll();
            if (p.scroll < 0.f) { p.scroll += (0.f - p.scroll) * std::min(1.f, dt * 14.f); p.velocity *= 0.5f; }
            if (p.scroll > max) { p.scroll += (max - p.scroll) * std::min(1.f, dt * 14.f); p.velocity *= 0.5f; }
        }
        focus_time_ += dt;
        bar_time_ = dragging_ || std::abs(p.velocity) > 1.f ? 0.f : bar_time_ + dt;
        if (press_row_ >= 0) press_time_ += dt;
        if (release_glow_ > 0.f) release_glow_ = std::max(0.f, release_glow_ - dt);
    }

    // The two pictures of the key focus, from the screenshots of a real Vita: what it takes from the picture behind
    // and the cyan light it adds. 240 x 80, stretched to the row.
    static void upload_focus(emucorev::paf::SpriteRenderer& sprites) {
        static constexpr std::array<float, 16> ramp{0.f, .06f, .11f, .18f, .24f, .32f, .42f, .52f, .65f, .75f, .83f, .90f,
            .96f, .99f, 1.f, 1.f};  // every 16 px of 960
        static constexpr std::array<std::array<float, 3>, 28> rows{{  // every 3 px: darkening, green, blue
            {.500f, 160, 280}, {.454f, 135, 252}, {.384f, 120, 224}, {.300f, 103, 192}, {.222f, 91, 166}, {.154f, 77, 142},
            {.108f, 68, 124}, {.080f, 62, 110}, {.055f, 55, 100}, {.036f, 50, 92}, {.032f, 49, 89}, {.040f, 50, 89},
            {.046f, 50, 89}, {.046f, 50, 89}, {.046f, 50, 89}, {.046f, 50, 89}, {.046f, 50, 89}, {.046f, 50, 90},
            {.046f, 53, 97}, {.054f, 55, 101}, {.088f, 63, 114}, {.132f, 73, 133}, {.180f, 84, 156}, {.246f, 96, 178},
            {.320f, 113, 206}, {.370f, 122, 233}, {.434f, 139, 265}, {.450f, 145, 280}}};
        constexpr unsigned w = 240, h = 80;
        std::vector<std::uint8_t> shade(w * h * 4), light(w * h * 4);
        const auto byte = [](float v) { return std::uint8_t(std::clamp(v, 0.f, 255.f) + .5f); };
        for (unsigned y = 0; y < h; ++y) {
            const float v = float(y) / 3.f;
            const auto i = std::min<std::size_t>(std::size_t(v), rows.size() - 2);
            const float t = v - float(i);
            const auto at = [&](int n) { return rows[i][std::size_t(n)] * (1.f - t) + rows[i + 1][std::size_t(n)] * t; };
            for (unsigned x = 0; x < w; ++x) {
                const float u = std::min(float(x) + .5f, float(w) - float(x) - .5f) * 4.f / 16.f;
                const auto j = std::min<std::size_t>(std::size_t(u), ramp.size() - 2);
                const float edge = std::min(1.f, ramp[j] + (ramp[j + 1] - ramp[j]) * std::min(1.f, u - float(j)));
                auto* s = &shade[(y * w + x) * 4];
                auto* l = &light[(y * w + x) * 4];
                s[3] = byte(at(0) * edge * 255.f);
                l[1] = byte(at(1) / at(2) * 255.f);
                l[2] = 255;
                l[3] = byte(at(2) * edge);
            }
        }
        sprites.upload(kFocusShade, w, h, shade);
        sprites.upload(kFocusLight, w, h, light);
        upload_focus_frame(sprites);
        shell_focus::upload(sprites);
    }

    // The focus of a tile, a button and a check box, from the same screenshots: the frame is darkened, then a cyan line
    // runs along it and a flat light fills it. Every value is one pixel further in, the seventh is the outermost of the
    // widget. 64 x 64 with the widget at 8..56, drawn as nine parts.
    static void upload_focus_frame(emucorev::paf::SpriteRenderer& sprites) {
        static constexpr std::array<std::array<float, 3>, 17> ring{{  // darkening, green, blue
            {0.f, 2, 8}, {0.f, 2, 10}, {0.f, 4, 18}, {0.f, 8, 40}, {0.f, 18, 88}, {.6f, 165, 255}, {.6f, 155, 255},
            {.6f, 134, 255}, {.6f, 152, 255}, {.6f, 189, 255}, {.13f, 68, 174}, {.09f, 56, 124}, {0.f, 49, 105}, {0.f, 44, 88},
            {0.f, 41, 80}, {0.f, 41, 76}, {0.f, 40, 74}}};
        constexpr int size = 64;
        constexpr float edge = 8.f, radius = 8.f;
        std::vector<std::uint8_t> shade(size * size * 4), light(size * size * 4);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const float dx = std::min(float(x) + .5f, float(size - x) - .5f) - edge;
                const float dy = std::min(float(y) + .5f, float(size - y) - .5f) - edge;
                const bool corner = dx < radius && dy < radius;
                const float in = corner ? radius - std::hypot(radius - dx, radius - dy) : std::min(dx, dy);
                const float at = in + 5.5f;
                if (at < -.5f) continue;
                const float v = std::clamp(at, 0.f, float(ring.size() - 1));
                const auto i = std::min(std::size_t(v), ring.size() - 2);
                const float t = v - float(i), fade = std::min(1.f, at + .5f);
                const auto mix = [&](std::size_t n) { return ring[i][n] * (1.f - t) + ring[i + 1][n] * t; };
                auto* s = &shade[std::size_t(y * size + x) * 4];
                auto* l = &light[std::size_t(y * size + x) * 4];
                s[3] = std::uint8_t(mix(0) * 255.f + .5f);
                l[1] = std::uint8_t(mix(1) / mix(2) * 255.f + .5f);
                l[2] = 255;
                l[3] = std::uint8_t(mix(2) * fade + .5f);
            }
        sprites.upload(kFrameShade, size, size, shade);
        sprites.upload(kFrameLight, size, size, light);
    }

    void draw(emucorev::paf::SpriteRenderer& sprites, const Canvas& c) {
        if ((pages_.empty() || suspended_) && closing_ <= 0.f) return;
        sprites.begin(c.cw, c.ch);
        sprites.set_origin(c.cx0, c.cy0);
        const float e = ease(open_);
        if (closing_ > 0.f) {
            const float k = ease(closing_);
            const float scale = 0.94f + 0.06f * k;
            draw_background(sprites, c, closing_page_, k, scale);
            draw_header(sprites, closing_page_, 0.f, k, scale);
            draw_content(sprites, c, closing_page_, k, scale, {}, 1.f);
            draw_corners(sprites, c, closing_page_, k);
            return;
        }
        const float scale = 0.94f + 0.06f * e;
        draw_background(sprites, c, pages_.back(), e, scale);
        // The page this one was opened from stays at the left, turned away (page_stack.h, as on a real Vita). Going back it
        // turns to the front again while the page that is left only fades.
        using namespace emucorev::paf;
        const auto behind = pages_.size() > 1 ? &pages_[pages_.size() - 2] : nullptr;
        const auto change = page_change(change_ == Change::none ? kPageDoorSeconds : change_time_);
        if (change_ == Change::back) {
            // PROVISIONAL: how the page behind the returning one appears (going forth it is gone at once, real Vita).
            if (behind) draw_content(sprites, c, *behind, e, scale, page_door_behind(1.f), kPageBehindAlpha * change.header);
            if (!leaving_.empty()) {
                const float left = std::max(0.f, 1.f - change_time_ / kLeaveSeconds);
                draw_header(sprites, leaving_.front(), kPageHeaderTravel * change.header, e * left, scale);
                draw_content(sprites, c, leaving_.front(), e, scale, {}, left);
            }
            draw_header(sprites, pages_.back(), -kPageHeaderTravel * (1.f - change.header), e * change.header, scale);
            draw_content(sprites, c, pages_.back(), e, scale, page_door_behind(1.f - change.turn),
                1.f + kPageBehindAlpha - change.alpha_behind);
        } else {
            if (behind) {
                draw_header(sprites, *behind, -kPageHeaderTravel * change.header, e * (1.f - change.header), scale);
                // A page without a picture (black) hides the one it came from.
                draw_content(sprites, c, *behind, e, scale, page_door_behind(change.turn),
                    change.alpha_behind * (pages_.back().background ? 1.f : 1.f - change.header));
            }
            draw_header(sprites, pages_.back(), kPageHeaderTravel * (1.f - change.header), e * change.header, scale);
            draw_content(sprites, c, pages_.back(), e, scale, page_door_ahead(1.f - change.turn), change.alpha_ahead);
        }
        draw_corners(sprites, c, pages_.back(), e);
    }

    // ----- input (content coordinates) -----
    bool touch_down(float x, float y) {
        if (pages_.empty() || suspended_ || changing()) return true;
        down_x_ = x; down_y_ = y; last_y_ = y;
        dragging_ = false;
        moved_ = false;
        auto& p = pages_.back();
        p.velocity = 0.f;
        back_pressed_ = in_back(x, y);
        options_pressed_ = !back_pressed_ && p.options && in_options(x, y);
        help_row_ = back_pressed_ || options_pressed_ ? -1 : help_at(x, y);
        press_row_ = back_pressed_ || options_pressed_ || help_row_ >= 0 ? -1 : row_at(x, y);
        press_time_ = 0.f;
        slide_row_ = -1;
        if (press_row_ >= 0 && p.rows[std::size_t(press_row_)].slider >= 0.f) {
            const int row = std::exchange(press_row_, -1);
            const float middle = p.list_rect[1] - p.scroll + p.row_top(row) + p.rows[std::size_t(row)].height * .5f;
            if (std::abs(y - middle) <= kSliderTouch) {
                slide_row_ = row;
                slide_to(p, x);
            }
        }
        return true;
    }
    bool touch_move(float x, float y, float dt) {
        if (pages_.empty() || suspended_) return true;
        auto& p = pages_.back();
        if (slide_row_ >= 0) { slide_to(p, x); last_y_ = y; return true; }
        if (!moved_ && std::hypot(x - down_x_, y - down_y_) > 14.f) {
            moved_ = true;
            dragging_ = true;
            press_row_ = help_row_ = -1;
            back_pressed_ = false;
        }
        if (dragging_) {
            const float dy = y - last_y_;
            float next = p.scroll - dy;
            const float max = p.max_scroll();
            if (next < 0.f || next > max) next = p.scroll - dy * 0.4f;  // rubber band
            p.scroll = next;
            if (dt > 0.f) p.velocity = p.velocity * 0.6f + (-dy / dt) * 0.4f;
        }
        last_y_ = y;
        return true;
    }
    bool touch_up(float x, float y, bool canceled) {
        if (pages_.empty() || suspended_) return true;
        auto& p = pages_.back();
        if (slide_row_ >= 0) {
            if (!canceled) slide_to(p, x);
            slide_row_ = -1;
        } else if (!canceled && !moved_) {
            if (back_pressed_ && in_back(x, y)) {
                if (on_sound) on_sound(7);
                if (on_back) on_back(p.app, p.key);
            } else if (options_pressed_ && in_options(x, y)) {
                if (on_sound) on_sound(1);
                if (on_row) on_row(p.app, p.key, kOptionsRow);
            } else if (help_row_ >= 0 && help_at(x, y) == help_row_) {
                p.focus = -1;
                open_help(p, help_row_);
            } else if (press_row_ >= 0 && row_at(x, y) == press_row_) {
                // Touch hides the key focus cursor; it only lights while pressed.
                p.focus = -1;
                release_row_ = press_row_;
                release_glow_ = 0.18f;
                if (on_sound) on_sound(p.rows[std::size_t(press_row_)].checked ? 2 : 1);
                if (on_row) on_row(p.app, p.key, press_row_);
            }
        }
        dragging_ = false;
        press_row_ = help_row_ = -1;
        back_pressed_ = options_pressed_ = false;
        return true;
    }

    // Left / right on a focused slider row moves it a tenth (PROVISIONAL step); triangle opens the
    // options of a page that has them. False when the key is not used.
    bool extra_key(bool left, bool right, bool options) {
        if (pages_.empty() || suspended_ || changing()) return false;
        auto& p = pages_.back();
        if (options) {
            if (!p.options) return false;
            if (on_sound) on_sound(1);
            if (on_row) on_row(p.app, p.key, kOptionsRow);
            return true;
        }
        if ((left || right) && p.focus < 0 && std::any_of(p.rows.begin(), p.rows.end(), [](const Row& r) { return r.same_line; }))
            return focus_row(p, first_selectable(p));
        if (p.focus < 0 || p.focus >= int(p.rows.size())) return false;
        // The tile beside this one.
        if (left && p.rows[std::size_t(p.focus)].same_line) return focus_row(p, p.focus - 1);
        if (right && p.focus + 1 < int(p.rows.size()) && p.rows[std::size_t(p.focus) + 1].same_line)
            return focus_row(p, p.focus + 1);
        // The "?" of the focused row is one step to the right of the row itself.
        if (p.rows[std::size_t(p.focus)].help > 0.f && (left || right)) {
            if (right != help_focus_ && on_sound) on_sound(3);
            help_focus_ = right;
            return true;
        }
        if (p.rows[std::size_t(p.focus)].slider < 0.f) return false;
        auto& r = p.rows[std::size_t(p.focus)];
        set_slider(p, r, std::clamp(r.slider + (right ? .1f : left ? -.1f : 0.f), 0.f, 1.f));
        return true;
    }

    // The focus goes after a while without a key and comes back with the next one, which does nothing else.
    void hide_focus() noexcept { focus_shown_ = false; }
    bool reveal_focus() noexcept { return !std::exchange(focus_shown_, true) && !pages_.empty() && pages_.back().focus >= 0; }

    // A remote always sees where it is, from the first row on.
    void show_focus() {
        focus_shown_ = true;
        if (!pages_.empty() && !suspended_ && !changing() && pages_.back().focus < 0) pages_.back().focus = first_selectable(pages_.back());
    }
    bool has_options() const noexcept { return !pages_.empty() && !suspended_ && pages_.back().options; }

    bool key(int code_up, int code_down, int code_ok, int code_back, int key) {
        if (pages_.empty() || suspended_ || changing()) return true;
        auto& p = pages_.back();
        // The nearest row above or below; among tiles the one that stands closest to this one.
        auto move = [&](int dir) {
            if (p.focus < 0) { focus_row(p, first_selectable(p)); return; }
            const auto centre = [&](const Row& r) { return r.x + r.width * .5f; };
            const float from = p.row_top(p.focus), x = centre(p.rows[std::size_t(p.focus)]);
            int best = -1;
            float down = 0.f, aside = 0.f, top = 0.f;
            for (int i = 0; i < int(p.rows.size()); ++i) {
                top += p.step_down(i);
                const auto& r = p.rows[std::size_t(i)];
                const float dy = (top - from) * float(dir), dx = std::abs(centre(r) - x);
                if (!r.selectable || dy <= 0.f || (best >= 0 && (dy > down || (dy == down && dx >= aside)))) continue;
                best = i; down = dy; aside = dx;
            }
            focus_row(p, best);
        };
        if (key == code_up) move(-1);
        else if (key == code_down) move(1);
        else if (key == code_ok) {
            if (help_focused(p, p.focus)) { open_help(p, p.focus); return true; }
            if (p.focus >= 0 && p.focus < int(p.rows.size()) && p.rows[std::size_t(p.focus)].selectable) {
                if (on_sound) on_sound(p.rows[std::size_t(p.focus)].checked ? 2 : 1);
                if (on_row) on_row(p.app, p.key, p.focus);
            }
        } else if (key == code_back) {
            if (on_sound) on_sound(7);
            if (on_back) on_back(p.app, p.key);
        } else return false;
        return true;
    }

private:
    static float ease(float t) noexcept { return 1.f - (1.f - t) * (1.f - t); }
    static int first_selectable(const Page& p) noexcept {
        for (int i = 0; i < int(p.rows.size()); ++i) if (p.rows[std::size_t(i)].selectable) return i;
        return -1;
    }
    // The key focus goes to this row, which comes into view.
    bool focus_row(Page& p, int i) {
        if (i < 0 || i >= int(p.rows.size()) || !p.rows[std::size_t(i)].selectable) return true;
        p.focus = i;
        help_focus_ = false;
        const float top = p.row_top(i), bottom = top + p.rows[std::size_t(i)].height;
        if (top < p.scroll) p.scroll = top;
        if (bottom > p.scroll + p.list_rect[3]) p.scroll = bottom - p.list_rect[3];
        if (on_sound) on_sound(3);
        return true;
    }

    bool in_back(float x, float y) const noexcept {
        return x < back_x_ + 90.f && y > back_y_;
    }
    bool in_options(float x, float y) const noexcept {
        return x > options_x_ && y > back_y_;
    }
    // The slidebar of sound_settings (style 80ab5016): 520 x 12, the knob with a glow twice its size.
    static constexpr float kSliderWidth = 520.f, kSliderHeight = 12.f, kKnobSize = 64.f, kSliderTouch = 60.f;
    float slider_left(const Page& p, const Row& r) const noexcept {
        return p.list_rect[0] + r.x + (r.width - kSliderWidth) * .5f;
    }
    void set_slider(Page& p, Row& r, float value) {
        if (std::abs(value - r.slider) < 0.001f) return;
        r.slider = value;
        if (on_row) on_row(p.app, p.key, kSliderRowBase - int(std::lround(value * 1000.f)));
    }
    void slide_to(Page& p, float x) {
        if (slide_row_ < 0 || slide_row_ >= int(p.rows.size())) return;
        auto& r = p.rows[std::size_t(slide_row_)];
        set_slider(p, r, std::clamp((x - slider_left(p, r)) / kSliderWidth, 0.f, 1.f));
    }

    static constexpr float kHelpSize = 64.f, kHelpRing = 57.f;
    bool help_focused(const Page& p, int row) const noexcept {
        return help_focus_ && row >= 0 && row == p.focus && row < int(p.rows.size()) && p.rows[std::size_t(row)].help > 0.f;
    }
    void open_help(const Page& p, int row) {
        if (on_sound) on_sound(1);
        if (on_row) on_row(p.app, p.key, kHelpRowBase - row);
    }
    int help_at(float x, float y) const noexcept {
        const auto& p = pages_.back();
        const auto& l = p.list_rect;
        if (y < l[1] || y > l[1] + l[3]) return -1;
        float top = l[1] - p.scroll;
        for (int i = 0; i < int(p.rows.size()); ++i) {
            const auto& r = p.rows[std::size_t(i)];
            top += p.step_down(i);
            if (r.help > 0.f && y >= top && y < top + r.height && std::abs(x - l[0] - r.x - r.help) <= kHelpSize * .5f) return i;
        }
        return -1;
    }

    int row_at(float x, float y) const noexcept {
        const auto& p = pages_.back();
        const auto& l = p.list_rect;
        if (y < l[1] || y > l[1] + l[3]) return -1;
        float top = l[1] - p.scroll;
        for (int i = 0; i < int(p.rows.size()); ++i) {
            const auto& r = p.rows[std::size_t(i)];
            top += p.step_down(i);
            if (y >= top && y < top + r.height && x >= l[0] + r.x && x < l[0] + r.x + r.width)
                return r.selectable ? i : -1;
        }
        return -1;
    }

    void draw_background(emucorev::paf::SpriteRenderer& sprites, const Canvas& c, const Page& p, float alpha, float scale) {
        // Cover the adaptive canvas with a uniform scale (never stretched).
        const float s = std::max(c.cw / 960.f, c.ch / 544.f) * (2.f - scale);
        const float w = 960.f * s, h = 544.f * s;
        // Without the background image (no resource pack entry) the page is still an opaque
        // full-screen application: the shell below must never show through (B159).
        // A page with no picture is black (the notices on a real Vita).
        if (!p.background || !sprites.draw(p.background, 480.f - w * .5f, 272.f - h * .5f, w, h, {1.f, 1.f, 1.f, alpha}))
            sprites.draw(0, 480.f - w * .5f, 272.f - h * .5f, w, h, {0.f, 0.f, 0.f, alpha});
    }

    void draw_header(emucorev::paf::SpriteRenderer& sprites, const Page& p, float offset_x, float alpha, float scale) {
        if (!p.header || alpha <= 0.f) return;
        const auto& r = p.header_rect;
        sprites.draw(p.header, 480.f + (r[0] + offset_x - 480.f) * scale, 272.f + (r[1] - 272.f) * scale, r[2] * scale,
            r[3] * scale, {1.f, 1.f, 1.f, alpha});
    }

    // The rows of a page, turned like its door.
    void draw_content(emucorev::paf::SpriteRenderer& sprites, const Canvas& c, const Page& p, float page_alpha, float scale,
        const emucorev::paf::PageDoor& door, float list_alpha) {
        const float la = page_alpha * list_alpha;
        if (la <= 0.f) return;
        const bool flat = door.flat();
        auto sx = [&](float x) { return 480.f + (x - 480.f) * scale; };
        auto sy = [&](float y) { return 272.f + (y - 272.f) * scale; };
        const auto patch = [&](std::uint32_t id, float x, float y, float w, float h, float u, float v, float uw, float vh,
            const std::array<float, 4>& tint) {
            if (flat) { sprites.draw_patch(id, sx(x), sy(y), w * scale, h * scale, u, v, uw, vh, tint); return; }
            std::array<std::array<float, 2>, 4> at{};
            std::array<float, 4> distance{};
            for (int i = 0; i < 4; ++i) {
                const auto q = emucorev::paf::page_door_point(door, x + (i & 1 ? w : 0.f), y + (i & 2 ? h : 0.f));
                at[std::size_t(i)] = {sx(q.x), sy(q.y)};
                distance[std::size_t(i)] = q.w;
            }
            sprites.draw_quad(id, at, {{{u, v}, {u + uw, v}, {u, v + vh}, {u + uw, v + vh}}}, tint, distance);
        };
        const auto picture = [&](std::uint32_t id, float x, float y, float w, float h, const std::array<float, 4>& tint) {
            patch(id, x, y, w, h, 0.f, 0.f, 1.f, 1.f, tint);
        };
        // Nine parts: the corners keep their size (px on the screen, uv in the picture).
        const auto nine = [&](std::uint32_t id, float x, float y, float w, float h, float corner, float cu, float cv,
            const std::array<float, 4>& tint) {
            const float px = std::min({corner, w * .5f, h * .5f});
            const std::array<float, 4> xs{x, x + px, x + w - px, x + w}, ys{y, y + px, y + h - px, y + h};
            const std::array<float, 4> us{0.f, cu, 1.f - cu, 1.f}, vs{0.f, cv, 1.f - cv, 1.f};
            for (std::size_t i = 0; i < 3; ++i)
                for (std::size_t j = 0; j < 3; ++j)
                    if (xs[i + 1] > xs[i] && ys[j + 1] > ys[j])
                        patch(id, xs[i], ys[j], xs[i + 1] - xs[i], ys[j + 1] - ys[j], us[i], vs[j], us[i + 1] - us[i],
                            vs[j + 1] - vs[j], tint);
        };
        // Clip rows to the list viewport (framebuffer is the canvas at 1x); a turned page to the same band of the screen.
        const auto& l = p.list_rect;
        const float clip_top = sy(l[1]), clip_bottom = sy(l[1] + l[3]);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, GLint(std::floor(c.ch - (clip_bottom + c.cy0)) * c.ss), GLsizei(c.cw * c.ss),
            GLsizei(std::ceil(clip_bottom - clip_top) * c.ss));
        // A turned page is further away: more of its rows fit into the band.
        const float reach = flat ? 2.f : l[3];
        const bool front = !pages_.empty() && &p == &pages_.back();
        float top = l[1] - p.scroll;
        for (int i = 0; i < int(p.rows.size()); ++i) {
            const auto& r = p.rows[std::size_t(i)];
            top += p.step_down(i);
            const float y = top;
            if (y + r.height < l[1] - reach || y > l[1] + l[3] + reach) continue;
            const float x = l[0] + r.x;
            const float ra = la * (front && i != dim_row_ ? 1.f - .4f * dim_ : 1.f);
            const std::array<float, 4> rtint{1.f, 1.f, 1.f, ra};
            if (r.plate && r.slider < 0.f) picture(r.plate, x, y, r.width, r.height, rtint);
            const bool pressed = front
                && ((i == press_row_ && press_time_ > 0.03f) || (i == release_row_ && release_glow_ > 0.f));
            // The row that opened the page in front still glows while its own page turns away (real Vita).
            const float opened = !front && change_ == Change::forth && i == opened_row_
                ? std::max(0.f, 1.f - change_time_ / kOpenedGlowSeconds) : 0.f;
            const bool help_focus = front && focus_shown_ && help_focused(p, i) && change_ == Change::none && dim_ <= 0.f;
            const bool focused = !help_focus && front && focus_shown_ && i == p.focus && change_ == Change::none && dim_ <= 0.f;
            if (r.image && r.focus[2] > 0.f)  // the focus and the glow lie over the picture
                picture(r.image, x, y, r.image_width, r.image_height, rtint);
            if (r.slider >= 0.f) {
                // The knob carries the focus.
            } else if (focused && r.selectable && r.focus[2] > 0.f) {
                const float k = la * shell_focus::pulse(focus_time_);
                const auto& f = r.focus;
                nine(kFrameShade, x + f[0] - 8.f, y + f[1] - 8.f, f[2] + 16.f, f[3] + 16.f, 24.f, .375f, .375f, {1.f, 1.f, 1.f, k});
                sprites.set_additive_blend(true);
                nine(kFrameLight, x + f[0] - 8.f, y + f[1] - 8.f, f[2] + 16.f, f[3] + 16.f, 24.f, .375f, .375f, {1.f, 1.f, 1.f, k});
                sprites.set_additive_blend(false);
            } else if (focused && r.selectable) {
                // Key focus (real Vita): a pulsing cyan band that reaches 60 px past the row on both sides.
                const float k = la * shell_focus::pulse(focus_time_);
                picture(kFocusShade, x - 60.f, y, r.width + 120.f, r.height, {1.f, 1.f, 1.f, k});
                sprites.set_additive_blend(true);
                picture(kFocusLight, x - 60.f, y, r.width + 120.f, r.height, {1.f, 1.f, 1.f, k});
                sprites.set_additive_blend(false);
            }
            if (r.glow && r.slider < 0.f && (pressed || opened > 0.f)) {
                const std::array<float, 4> tint{1.f, 1.f, 1.f, la * (pressed ? 1.f : opened)};
                const auto& f = r.focus;
                sprites.set_additive_blend(true);
                if (f[2] <= 0.f) picture(r.glow, x, y, r.width, r.height, tint);
                else if (f[2] < 100.f)  // a check box: ad721c77, 64 x 64
                    picture(r.glow, x + f[0] - 9.f, y + f[1] - 9.f, f[2] + 18.f, f[3] + 18.f, tint);
                else if (f[3] < 100.f)  // a button: 9b7bed4b, 100 x 60
                    nine(r.glow, x + f[0] - 7.f, y + f[1] - 7.f, f[2] + 14.f, f[3] + 14.f, 24.f, .24f, .4f, tint);
                else  // a tile: ecb8eaa5, 92 x 92, its corners are .45 of it
                    nine(r.glow, x + f[0] - 6.f, y + f[1] - 6.f, f[2] + 12.f, f[3] + 12.f, 41.4f, .45f, .45f, tint);
                sprites.set_additive_blend(false);
            }
            if (r.image && r.focus[2] <= 0.f)
                picture(r.image, x, y, r.image_width > 0.f ? r.image_width : r.width,
                    r.image_height > 0.f ? r.image_height : r.height, rtint);
            if (r.help > 0.f && help_glow && (help_focus || (front && i == help_row_))) {
                if (help_focus) {
                    shell_focus::draw_ring(sprites, x + r.help, y + r.height * .5f, kHelpRing,
                        ra * shell_focus::pulse(focus_time_));
                } else {
                    sprites.set_additive_blend(true);
                    picture(help_glow, x + r.help - kHelpSize * .5f, y + (r.height - kHelpSize) * .5f, kHelpSize, kHelpSize,
                        {1.f, 1.f, 1.f, ra});
                    sprites.set_additive_blend(false);
                }
            }
            if (r.slider >= 0.f) {
                const float bx = slider_left(p, r), by = y + (r.height - kSliderHeight) * .5f;
                const float kx = bx + kSliderWidth * r.slider, ky = by + kSliderHeight * .5f;
                if (slider_base) nine(slider_base, bx, by, kSliderWidth, kSliderHeight, 6.f, .2f, .5f, rtint);
                if (r.plate) picture(r.plate, kx - kKnobSize * .5f, ky - kKnobSize * .5f, kKnobSize, kKnobSize, rtint);
                if (r.glow && i == slide_row_) {
                    sprites.set_additive_blend(true);
                    picture(r.glow, kx - kKnobSize * .5f, ky - kKnobSize * .5f, kKnobSize, kKnobSize, {1.f, 1.f, 1.f, ra});
                    sprites.set_additive_blend(false);
                } else if (focused) {
                    shell_focus::draw_ring(sprites, kx, ky, kKnobSize, ra * shell_focus::pulse(focus_time_));
                }
            }
        }
        glDisable(GL_SCISSOR_TEST);
        // The scroll bar shows while the list moves and fades at once when it rests (real Vita).
        if (front && change_ == Change::none && draw_scroll_bar && p.max_scroll() > 1.f)
            draw_scroll_bar(l[0] + l[2] - 17.f, l[1] + 5.f, l[3] - 9.f, l[3], p.content_height(), p.scroll,
                la * std::clamp((kBarSeconds - bar_time_) / kBarFadeSeconds, 0.f, 1.f));
    }

    void draw_corners(emucorev::paf::SpriteRenderer& sprites, const Canvas& c, const Page& p, float alpha) {
        // Corner back button (paf-common style 35ca8ee7, layout_type 2): a
        // 90x90 quarter plane flush with the bottom-left corner, tinted
        // (0.16, 0.15, 0.22, 0.8), with the 64x64 arrow offset (-13, -11).
        alpha *= 1.f - .7f * dim_;
        auto corner = p.corner_color;
        corner[3] *= alpha;
        back_x_ = -c.cx0;
        back_y_ = 544.f + c.cy0 - 90.f;
        if (back_bg) sprites.draw(back_bg, back_x_, back_y_, 90.f, 90.f, corner);
        if (back_gloss) sprites.draw(back_gloss, back_x_, back_y_, 90.f, 90.f, {1.f, 1.f, 1.f, alpha});
        if (back_pressed_ && back_highlight)
            sprites.draw(back_highlight, back_x_, back_y_, 90.f, 90.f, {1.f, 1.f, 1.f, alpha});
        if (back_icon) sprites.draw(back_icon, back_x_ + 45.f - 13.f - 32.f, back_y_ + 45.f + 11.f - 32.f,
            64.f, 64.f, {1.f, 1.f, 1.f, alpha});
        // Options corner button (paf common style d7220c5c, layout_type 3): the same quarter plane
        // mirrored into the bottom-right corner, the 64x64 options icon 4fdb2f08 offset (13, -11).
        options_x_ = 960.f + c.cx0 - 90.f;
        if (p.options) {
            if (back_bg) sprites.draw_patch(back_bg, options_x_, back_y_, 90.f, 90.f, 1.f, 0.f, -1.f, 1.f,
                corner);
            if (back_gloss) sprites.draw_patch(back_gloss, options_x_, back_y_, 90.f, 90.f, 1.f, 0.f, -1.f, 1.f,
                {1.f, 1.f, 1.f, alpha});
            if (options_pressed_ && back_highlight)
                sprites.draw_patch(back_highlight, options_x_, back_y_, 90.f, 90.f, 1.f, 0.f, -1.f, 1.f,
                    {1.f, 1.f, 1.f, alpha});
            if (options_icon) sprites.draw(options_icon, options_x_ + 45.f + 13.f - 32.f,
                back_y_ + 45.f + 11.f - 32.f, 64.f, 64.f, {1.f, 1.f, 1.f, alpha});
        }
    }

    std::vector<Page> pages_;
    std::vector<Page> leaving_;  // the page that was closed, while it fades
    enum class Change { none, forth, back };
    Change change_ = Change::none;
    float change_time_ = 0.f;
    int opened_row_ = -1;
    static constexpr float kOpenedGlowSeconds = 0.4f;  // PROVISIONAL: bright at 250 ms, gone at 450 ms
    static constexpr float kLeaveSeconds = 0.2f;
    // Input waits until the page in front has nearly arrived, not for the slow end of its turn.
    bool changing() const noexcept { return change_ != Change::none && change_time_ < 0.25f; }
    Page closing_page_;
    float open_ = 1.f, closing_ = 0.f;
    bool suspended_ = false;
    bool dragging_ = false, moved_ = false, back_pressed_ = false;
    float down_x_ = 0.f, down_y_ = 0.f, last_y_ = 0.f, press_time_ = 0.f;
    int press_row_ = -1;
    int release_row_ = -1;
    int help_row_ = -1;         // the row whose "?" is pressed
    bool focus_shown_ = true;
    bool help_focus_ = false;   // the keys are on the "?" of the focused row
    float release_glow_ = 0.f;
    static constexpr std::uint32_t kFocusShade = 0xf0c50001u, kFocusLight = 0xf0c50002u;
    static constexpr std::uint32_t kFrameShade = 0xf0c50003u, kFrameLight = 0xf0c50004u;
    static constexpr float kBarSeconds = .25f, kBarFadeSeconds = .12f;
    float focus_time_ = 0.f;
    int dim_row_ = -1;
    float dim_ = 0.f;
    float bar_time_ = 1.f;  // since the list last moved
    mutable float back_x_ = 0.f, back_y_ = 480.f, options_x_ = 870.f;
    bool options_pressed_ = false;
    int slide_row_ = -1;
};

}  // namespace shell_app
