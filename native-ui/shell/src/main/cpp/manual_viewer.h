// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The electronic manual of a game (sce_sys/manual/NNN.png), drawn as the Vita's own viewer (NPXS10027) draws it: pages
// side by side, a toolbar that a tap shows and hides, one or two pages at a time, a page slider, zoom on a double tap or a
// pinch. Positions are those of game_manual_plugin.rco, motion was measured on a real console. The host decodes the pages.

#include "app_screen.h"

namespace shell_manual {

constexpr std::uint32_t kPageImage = 46020u;    // kSlots pictures, page i in slot i % kSlots
constexpr int kSlots = 6;
constexpr std::uint32_t kLabelImage = 46030u;   // "3 / 16", 24 px, on the toolbar
constexpr std::uint32_t kBubbleImage = 46031u;  // the same, 28 px, over the slider

class Viewer {
public:
    std::function<void(int)> on_page;    // the host decodes this page and answers with page_ready()
    std::function<void(int)> on_label;   // the host draws "page / count"
    std::function<void(int)> on_sound;
    std::function<void()> on_closed;

    bool active() const noexcept { return count_ > 0; }
    bool covers_display() const noexcept { return active() && !closing_ && open_ >= 1.f; }

    void open(int count) {
        *this = Viewer(std::move(on_page), std::move(on_label), std::move(on_sound), std::move(on_closed));
        count_ = std::max(count, 0);
        if (count_) { request(); show_label(); }
    }
    void close() { if (active()) closing_ = true; }

    void page_ready(int page, float width, float height) {
        if (page < 0 || page >= count_ || width <= 0.f || height <= 0.f) return;
        slots_[std::size_t(page % kSlots)] = {page, width, height};
    }
    void label_ready(float width, float bubble_width) { label_w_ = width; bubble_w_ = bubble_width; }

    void step(float dt) {
        if (!active()) return;
        // PROVISIONAL: opened and closed like the shell's own applications.
        open_ = std::clamp(open_ + (closing_ ? -dt / .25f : dt / .3f), 0.f, 1.f);
        if (closing_ && open_ <= 0.f) {
            count_ = 0;
            if (on_closed) on_closed();
            return;
        }
        if (tap_wait_ > 0.f && (tap_wait_ -= dt) <= 0.f) {
            if (slider_) slider_ = false;
            else bars_ = !bars_;
        }
        const auto fade = [&](float& v, bool on) { v = std::clamp(v + (on ? dt : -dt) / kBarSeconds, 0.f, 1.f); };
        fade(bar_a_, bars_);
        fade(slider_a_, slider_);
        for (auto& g : glow_) g = std::max(0.f, g - dt / kGlowSeconds);
        if (pressed_ >= 0 && pressed_ < int(glow_.size())) glow_[std::size_t(pressed_)] = 1.f;
        if (move_ < kMoveSeconds) {
            move_ = std::min(move_ + dt, kMoveSeconds);
            pos_ = target_ - (target_ - from_) * std::pow(1.f - move_ / kMoveSeconds, 3.57f);
        }
        if (zoom_time_ < kZoomSeconds) {
            zoom_time_ = std::min(zoom_time_ + dt, kZoomSeconds);
            const float k = 1.f - std::pow(1.f - zoom_time_ / kZoomSeconds, 3.f);
            zoom_ = zoom_from_ + (zoom_to_ - zoom_from_) * k;
            pan_x_ = pan_from_[0] + (pan_to_[0] - pan_from_[0]) * k;
            pan_y_ = pan_from_[1] + (pan_to_[1] - pan_from_[1]) * k;
        }
    }

    void draw(emucorev::paf::SpriteRenderer& sprites, const shell_app::Canvas& c) {
        if (!active()) return;
        const float e = 1.f - std::pow(1.f - open_, 3.f), s = .94f + .06f * e;
        sprites.begin(c.cw, c.ch);
        sprites.draw(0, 0.f, 0.f, c.cw, c.ch, {0.f, 0.f, 0.f, e});
        sprites.set_origin(c.cx0, c.cy0);
        const float share = page_share();
        for (int i = std::max(0, int(std::floor(pos_)) - 1); i < std::min(count_, int(std::floor(pos_)) + 4); ++i) {
            const auto& slot = slots_[std::size_t(i % kSlots)];
            if (slot.page != i) continue;
            // As wide as its share of the screen; a page of another shape keeps it.
            const float fit = std::min(kW * share / slot.width, kH / slot.height) * zoom_ * s;
            const float w = slot.width * fit, h = slot.height * fit;
            const float cx = view_x((float(i) - pos_ + .5f) * kW * share), cy = kH * .5f * zoom_ + pan_y_;
            const float x = (cx - 480.f) * s + 480.f - w * .5f, y = (cy - 272.f) * s + 272.f - h * .5f;
            if (x > c.cw - c.cx0 || x + w < -c.cx0) continue;
            sprites.draw(kPageImage + std::uint32_t(i % kSlots), x, y, w, h, {1.f, 1.f, 1.f, e});
        }
        const float bar = bar_a_ * e;
        if (bar <= 0.f) return;
        sprites.draw(0, -c.cx0, kBarTop, c.cw, c.ch - c.cy0 - kBarTop, {.2f, .2f, .2f, .8f * bar});
        const float tools = bar * (1.f - slider_a_);
        if (tools > 0.f) {
            const std::array<float, 4> tint{1.f, 1.f, 1.f, tools};
            if (page() > 0) button(sprites, 0x37a70a94u, 0, tools);
            stretch(sprites, 0x9800b842u, 480.f - 80.f, kBarY - 30.f, 160.f, 60.f, 100.f, 60.f, 48.f, 48.f, tint);
            if (glow_[1] > 0.f) {
                sprites.set_additive_blend(true);
                stretch(sprites, 0x88312addu, 480.f - 77.f, kBarY - 27.f, 154.f, 54.f, 64.f, 64.f, 30.f, 30.f,
                    {1.f, 1.f, 1.f, tools * glow_[1]});
                sprites.set_additive_blend(false);
            }
            if (label_w_ > 0.f) sprites.draw(kLabelImage, 480.f - label_w_ * .5f, kBarY - 20.f, label_w_, 40.f, tint);
            button(sprites, 0x3afadf3au, 2, tools);
            if (page() < last()) button(sprites, 0xb8fceba3u, 3, tools);
        }
        const float slide = bar * slider_a_;
        if (slide > 0.f && last() > 0) {
            const std::array<float, 4> tint{.8f, .8f, .8f, slide};
            stretch(sprites, 0x7faeb297u, kSlideLeft, kBarY - 4.f, kSlideW, 8.f, 16.f, 8.f, 7.f, 7.f, tint);
            const float x = knob_x();
            sprites.draw(0xe1377ed4u, x - 32.f, kBarY - 32.f, 64.f, 64.f, tint);
            const float w = std::max(bubble_w_ + 74.f, 96.f), top = 382.f;
            const std::array<float, 4> white{1.f, 1.f, 1.f, slide};
            // Left corner, body, tail, body, right corner of the 96 px picture.
            constexpr float side = 31.f, tail = 32.f, uw = 1.f / 96.f;
            const float body = (w - 2.f * side - tail) * .5f, left = x - w * .5f;
            sprites.draw_patch(0xfa867cf0u, left, top, side, 96.f, 0.f, 0.f, side * uw, 1.f, white);
            sprites.draw_patch(0xfa867cf0u, left + side, top, body, 96.f, side * uw, 0.f, uw, 1.f, white);
            sprites.draw_patch(0xfa867cf0u, x - tail * .5f, top, tail, 96.f, tail * uw, 0.f, tail * uw, 1.f, white);
            sprites.draw_patch(0xfa867cf0u, x + tail * .5f, top, body, 96.f, 64.f * uw, 0.f, uw, 1.f, white);
            sprites.draw_patch(0xfa867cf0u, left + w - side, top, side, 96.f, 1.f - side * uw, 0.f, side * uw, 1.f, white);
            if (bubble_w_ > 0.f) sprites.draw(kBubbleImage, x - bubble_w_ * .5f, 412.f - 20.f, bubble_w_, 40.f, white);
        }
    }

    void touch_down(float x, float y) {
        down_ = true;
        moved_ = pinched_ = false;
        start_ = last_ = {x, y};
        speed_ = 0.f;
        pressed_ = bars_ && y >= kBarTop && !slider_ ? button_at(x) : -1;
        // The slider also takes the strip above it: at the very edge of the screen a drag is a gesture of the phone.
        on_bar_ = bars_ && y >= (slider_ ? kSliderTop : kBarTop);
        if (on_bar_ && slider_) slide_to(x);
        drag_from_ = pos_;
        if (!on_bar_) move_ = kMoveSeconds;
    }
    void touch_move(float x, float y, float dt) {
        if (!down_ || pinched_) return;
        const float dx = x - last_[0], dy = y - last_[1];
        if (!moved_ && std::hypot(x - start_[0], y - start_[1]) > 12.f) { moved_ = true; if (!on_bar_) pressed_ = -1; }
        last_ = {x, y};
        if (on_bar_) {
            if (slider_) slide_to(x);
            else if (pressed_ >= 0 && (y < kBarTop || button_at(x) != pressed_)) pressed_ = -1;
            return;
        }
        if (!moved_) return;
        if (zoom_ > 1.f) {
            pan_x_ += dx;
            pan_y_ += dy;
            clamp_pan();
            return;
        }
        const float width = kW * page_share();
        speed_ = speed_ * .5f - dx / width / dt * .5f;
        // Past the first and the last page the finger pulls half as far.
        const bool outside = pos_ < 0.f || pos_ > float(last());
        pos_ -= dx / width * (outside ? .5f : 1.f);
        request();
    }
    void touch_up(float x, float y, bool canceled) {
        if (!std::exchange(down_, false)) return;
        const int button = std::exchange(pressed_, -1);
        if (pinched_) { if (zoom_ < 1.05f) zoom_to(1.f, 480.f, 272.f); return; }
        if (on_bar_) {
            if (canceled || button < 0 || y < kBarTop || button_at(x) != button) return;
            activate(button);
            return;
        }
        if (moved_) {
            if (zoom_ > 1.f) return;
            // A flick turns the page, a slow drag needs half of it.
            const int from = int(std::lround(drag_from_));
            int next = int(std::lround(pos_));
            if (!canceled && next == from && std::abs(speed_) > .6f) next += speed_ > 0.f ? 1 : -1;
            go(next);
            return;
        }
        if (canceled) return;
        if (tap_wait_ > 0.f && std::hypot(x - tap_[0], y - tap_[1]) < 60.f) {
            tap_wait_ = 0.f;
            if (zoom_ > 1.f) zoom_to(1.f, x, y);
            else zoom_to(kMaxZoom, x, y);
            return;
        }
        // One tap shows or hides the toolbar, but only once it cannot become a double tap.
        tap_ = {x, y};
        tap_wait_ = kDoubleTapSeconds;
    }
    // Two fingers: their middle and the distance between them.
    void pinch(float x, float y, float distance, bool begin) {
        if (distance < 1.f) return;
        if (begin || !pinched_) {
            pinched_ = down_ = true;
            pressed_ = -1;
            tap_wait_ = 0.f;
            zoom_time_ = kZoomSeconds;
            go(int(std::lround(pos_)));
            pinch_ = {x, y, distance};
            return;
        }
        const float zoom = std::clamp(zoom_ * distance / pinch_[2], 1.f, kMaxZoom), k = zoom / zoom_;
        pan_x_ = x - (pinch_[0] - pan_x_) * k;
        pan_y_ = y - (pinch_[1] - pan_y_) * k;
        zoom_ = zoom;
        clamp_pan();
        pinch_ = {x, y, distance};
    }

    void turn(int pages) {
        const int next = std::clamp(page() + pages, 0, last());
        if (next == page()) return;
        if (on_sound) on_sound(3);
        go(next);
    }
    void toggle_two_pages() { activate(2); }
    void toggle_bars() { bars_ = !bars_; slider_ = false; }

private:
    static constexpr float kW = 960.f, kH = 544.f, kBarTop = 480.f, kSliderTop = 400.f, kBarY = 512.f;
    static constexpr float kSlideLeft = 78.f, kSlideW = 804.f, kMaxZoom = 3.f;
    static constexpr float kMoveSeconds = .5f, kBarSeconds = .1f, kDoubleTapSeconds = .25f;
    static constexpr float kZoomSeconds = .3f, kGlowSeconds = .2f;  // PROVISIONAL
    struct Slot { int page = -1; float width = 0.f, height = 0.f; };

    Viewer(std::function<void(int)> page, std::function<void(int)> label, std::function<void(int)> sound,
        std::function<void()> closed)
        : on_page(std::move(page)), on_label(std::move(label)), on_sound(std::move(sound)), on_closed(std::move(closed)) {}

    float page_share() const noexcept { return two_ ? .5f : 1.f; }
    int last() const noexcept { return std::max(0, count_ - (two_ ? 2 : 1)); }
    int page() const noexcept { return std::clamp(int(std::lround(target_)), 0, last()); }
    float view_x(float x) const noexcept { return x * zoom_ + pan_x_; }
    float knob_x() const noexcept { return kSlideLeft + kSlideW * float(page()) / float(std::max(1, last())); }
    int button_at(float x) const noexcept {
        if (x < 80.f) return page() > 0 ? 0 : -1;
        if (std::abs(x - 480.f) <= 80.f) return 1;
        if (std::abs(x - 842.f) <= 42.f) return 2;
        return x > 884.f && page() < last() ? 3 : -1;
    }
    void activate(int button) {
        if (button == 0 || button == 3) return turn(button ? 1 : -1);
        if (on_sound) on_sound(1);
        if (button == 1) { slider_ = last() > 0; return; }
        const int current = page();
        two_ = !two_ && count_ > 1;
        zoom_ = 1.f;
        pan_x_ = pan_y_ = 0.f;
        zoom_time_ = kZoomSeconds;
        target_ = pos_ = float(std::min(current, last()));
        move_ = kMoveSeconds;
        request();
        show_label();
    }
    void slide_to(float x) {
        const int next = std::clamp(int(std::lround((x - kSlideLeft) / kSlideW * float(last()))), 0, last());
        if (next == page()) return;
        reset_zoom();
        target_ = pos_ = float(next);
        move_ = kMoveSeconds;
        request();
        show_label();
    }
    void go(int next) {
        next = std::clamp(next, 0, last());
        if (float(next) == pos_ && float(next) == target_) return;
        const bool changed = next != page();
        if (changed) reset_zoom();
        from_ = pos_;
        target_ = float(next);
        move_ = 0.f;
        request();
        if (changed) show_label();
    }
    void reset_zoom() { zoom_ = 1.f; pan_x_ = pan_y_ = 0.f; zoom_time_ = kZoomSeconds; }
    void clamp_pan() {
        pan_x_ = std::clamp(pan_x_, kW * (1.f - zoom_), 0.f);
        pan_y_ = std::clamp(pan_y_, kH * (1.f - zoom_), 0.f);
    }
    // The point that was tapped comes to the middle of the screen as far as the page reaches.
    void zoom_to(float zoom, float x, float y) {
        zoom_from_ = zoom_;
        zoom_to_ = zoom;
        pan_from_ = {pan_x_, pan_y_};
        pan_to_ = {std::clamp(kW * .5f - (x - pan_x_) / zoom_ * zoom, kW * (1.f - zoom), 0.f),
            std::clamp(kH * .5f - (y - pan_y_) / zoom_ * zoom, kH * (1.f - zoom), 0.f)};
        zoom_time_ = 0.f;
    }
    // The pages on the screen and their neighbours; those further away give up their slot.
    void request() {
        const int first = std::clamp(int(std::floor(std::min(pos_, target_))), 0, std::max(0, count_ - 1));
        for (const int base : {page(), first})
            for (int i = std::max(0, base - 1); i < std::min(count_, base + 4); ++i) {
                auto& wanted = wanted_[std::size_t(i % kSlots)];
                if (wanted == i || (base != page() && std::abs(wanted - page()) <= 2)) continue;
                wanted = i;
                if (on_page) on_page(i);
            }
    }
    void show_label() { if (on_label) on_label(page()); }

    void button(emucorev::paf::SpriteRenderer& sprites, std::uint32_t image, int index, float a) {
        constexpr std::array<float, 4> centre{34.f, 480.f, 842.f, 926.f};
        const float x = centre[std::size_t(index)];
        sprites.draw(image, x - 30.f, kBarY - 30.f, 60.f, 60.f, {1.f, 1.f, 1.f, a});
        if (glow_[std::size_t(index)] <= 0.f) return;
        sprites.set_additive_blend(true);
        sprites.draw(0x88312addu, x - 25.f, kBarY - 27.f, 50.f, 54.f, {1.f, 1.f, 1.f, a * glow_[std::size_t(index)]});
        sprites.set_additive_blend(false);
    }
    // A picture whose ends keep their width, the middle column is stretched.
    static void stretch(emucorev::paf::SpriteRenderer& sprites, std::uint32_t image, float x, float y, float w, float h,
        float tex_w, float, float left, float right, std::array<float, 4> tint) {
        const float ul = left / tex_w, ur = right / tex_w;
        sprites.draw_patch(image, x, y, left, h, 0.f, 0.f, ul, 1.f, tint);
        sprites.draw_patch(image, x + left, y, w - left - right, h, ul, 0.f, 1.f - ul - ur, 1.f, tint);
        sprites.draw_patch(image, x + w - right, y, right, h, 1.f - ur, 0.f, ur, 1.f, tint);
    }

    int count_ = 0;
    bool closing_ = false, two_ = false, bars_ = true, slider_ = false;
    float open_ = 0.f, bar_a_ = 1.f, slider_a_ = 0.f, label_w_ = 0.f, bubble_w_ = 0.f;
    float pos_ = 0.f, target_ = 0.f, from_ = 0.f, move_ = kMoveSeconds;
    float zoom_ = 1.f, pan_x_ = 0.f, pan_y_ = 0.f;
    float zoom_from_ = 1.f, zoom_to_ = 1.f, zoom_time_ = kZoomSeconds;
    std::array<float, 2> pan_from_{}, pan_to_{};
    std::array<Slot, kSlots> slots_{};
    std::array<int, kSlots> wanted_{-1, -1, -1, -1, -1, -1};
    std::array<float, 4> glow_{};
    bool down_ = false, moved_ = false, pinched_ = false, on_bar_ = false;
    int pressed_ = -1;
    float tap_wait_ = 0.f, speed_ = 0.f, drag_from_ = 0.f;
    std::array<float, 2> start_{}, last_{}, tap_{};
    std::array<float, 3> pinch_{};

public:
    Viewer() = default;
};

}  // namespace shell_manual
