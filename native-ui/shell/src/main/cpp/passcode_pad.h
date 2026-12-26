// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// The passcode dialog of the screen lock: a question, four fields and the number pad of the system keyboard, then the
// answer as a message with OK. Pictures are those of auth_plugin.rco and ime_plugin.rco, positions were measured on a real
// console. The host knows the passcode; this only collects four digits.

#include "app_screen.h"
#include "focus_frame.h"

#include <android/keycodes.h>
#include <functional>
#include <string>

namespace shell_passcode {

constexpr std::uint32_t kTextImage = 46040u;    // the question or the message
constexpr std::uint32_t kButtonImage = 46041u;  // "OK"
constexpr std::uint32_t kLockBackground = 0xb9529bafu;

class Pad {
public:
    std::function<void(const char*, const std::string&)> on_action;  // passcode_digits, passcode_ok, passcode_cancel
    std::function<void(int)> on_sound;

    bool active() const noexcept { return state_ != State::closed; }
    /** Over the lock screen: its own background, no Home behind it. */
    bool on_lock() const noexcept { return on_lock_; }

    void ask(float width, float height, bool on_lock) {
        if (!active()) { time_ = 0.f; keys_ = 0.f; grown_ = 0.f; }
        on_lock_ = on_lock;
        closing_ = false;
        state_ = State::ask;
        digits_.clear();
        waiting_ = false;
        set_text(width, height);
    }
    void message(float width, float height, bool on_lock) {
        if (!active()) { time_ = 0.f; keys_ = 0.f; grown_ = 1.f; }
        on_lock_ = on_lock;
        closing_ = false;
        state_ = State::message;
        press_ = -1;
        set_text(width, height);
    }
    void close() {
        if (!active() || closing_) return;
        closing_ = true;
        press_ = -1;
        time_ = 0.f;
    }
    void cancel() {
        if (!active() || closing_) return;
        if (state_ == State::message) return confirm();
        if (on_sound) on_sound(2);
        if (on_action) on_action("passcode_cancel", {});
    }

    void step(float dt) {
        if (!active()) return;
        time_ += dt;
        const auto move = [dt](float& v, bool on, float seconds) { v = std::clamp(v + (on ? dt : -dt) / seconds, 0.f, 1.f); };
        // PROVISIONAL times; that the pad goes down fading and the window grows is seen on the console.
        move(keys_, state_ == State::ask && !closing_, .25f);
        move(grown_, state_ == State::message, .25f);
        text_a_ = std::min(1.f, text_a_ + dt / .25f);
        focus_time_ = std::fmod(focus_time_ + dt, 4.f / 3.f);
        if (closing_ && time_ >= kCloseSeconds) { state_ = State::closed; closing_ = false; }
    }

    // The window opens and closes as every dialog of the system does (see home_dialog_visual).
    bool opening() const noexcept { return !closing_; }
    float time() const noexcept { return time_; }

    struct Visual { float dim = 1.f, alpha = 1.f, content = 1.f, scale = 1.f; };

    template <class Frame, class Label>
    void draw(emucorev::paf::SpriteRenderer& sprites, const shell_app::Canvas& c, const Visual& v, Frame&& frame,
        Label&& label) {
        if (!active()) return;
        sprites.begin(c.cw, c.ch);
        sprites.set_origin(c.cx0, c.cy0);
        if (on_lock_) sprites.draw(kLockBackground, -c.cx0, -c.cy0, c.cw, c.ch, {1.f, 1.f, 1.f, v.dim});
        sprites.draw(0, -c.cx0, -c.cy0, c.cw, c.ch, {0.f, 0.f, 0.f, .3f * v.dim});
        sprites.begin(c.cw / v.scale, c.ch / v.scale);
        sprites.set_origin(c.cx0 / v.scale + 480.f * (1.f / v.scale - 1.f), c.cy0 / v.scale + 272.f * (1.f / v.scale - 1.f));
        const float g = 1.f - (1.f - grown_) * (1.f - grown_);
        const float top = kTop - (text_h_ > 50.f ? 10.f * (1.f - g) : 0.f);
        frame(kLeft, top, kWidth, kAskHeight + (kMessageHeight - kAskHeight) * g, v.alpha);
        const float a = v.alpha * v.content, ask = a * (1.f - g);
        const float text_y = state_ == State::message ? kMessageTextY : kAskTextY;
        if (text_w_ > 0.f)
            sprites.draw(kTextImage, std::round(480.f - text_w_ * .5f), std::round(text_y - text_h_ * .5f), text_w_, text_h_,
                {1.f, 1.f, 1.f, a * text_a_});
        for (int i = 0; i < kDigits && ask > 0.f; ++i) {
            const float x = kFieldX + kFieldStep * float(i);
            nine(sprites, kField, x, kFieldY, 120.f, 47.f, 56.f, 56.f, 18.f, 18.f, {1.f, 1.f, 1.f, ask});
            if (std::size_t(i) < digits_.size()) sprites.draw(kStar, x + 42.f, kFieldY + 5.f, 36.f, 36.f, {1.f, 1.f, 1.f, ask});
        }
        if (state_ == State::message && g > 0.f) {
            nine(sprites, button_bg, kButtonX - 7.f, kButtonY - 7.f, kButtonW + 14.f, kButtonH + 14.f, 100.f, 60.f, 49.f, 29.f,
                {1.f, 1.f, 1.f, a * g});
            if (press_ == kOk || pad_focus_) {
                sprites.set_additive_blend(true);
                nine(sprites, button_glow, kButtonX - 7.f, kButtonY - 7.f, kButtonW + 14.f, kButtonH + 14.f, 100.f, 60.f, 49.f, 29.f, {1.f, 1.f, 1.f, a * g});
                sprites.set_additive_blend(false);
            }
            label(kButtonImage, kButtonX, kButtonY, kButtonW, kButtonH, a * g);
        }
        draw_keys(sprites, c, v.alpha);
    }

    void hide_focus() { pad_focus_ = false; }
    void touch_down(float x, float y, const shell_app::Canvas& c) { pad_focus_ = false; press_ = closing_ ? -1 : target(x, y, c); }
    void touch_move(float x, float y, const shell_app::Canvas& c) {
        if (press_ < 0) return;
        const int now = target(x, y, c);
        press_ = now >= 0 ? now : kNowhere;
    }
    void touch_up(bool canceled) {
        const int key = std::exchange(press_, -1);
        if (!canceled && key >= 0 && key != kNowhere) activate(key);
    }

    /** A button of the gamepad or a key of a keyboard; the console's pad has the same places. */
    void key(int code) {
        if (closing_) return;
        if (code == AKEYCODE_BACK || code == AKEYCODE_BUTTON_B || code == AKEYCODE_ESCAPE) return cancel();
        const bool enter = code == AKEYCODE_BUTTON_A || code == AKEYCODE_DPAD_CENTER || code == AKEYCODE_ENTER
            || code == AKEYCODE_NUMPAD_ENTER;
        if (state_ == State::message) { if (enter) confirm(); return; }
        if (code >= AKEYCODE_0 && code <= AKEYCODE_9) return digit(code - AKEYCODE_0);
        if (code >= AKEYCODE_NUMPAD_0 && code <= AKEYCODE_NUMPAD_9) return digit(code - AKEYCODE_NUMPAD_0);
        if (code == AKEYCODE_DEL || code == AKEYCODE_BUTTON_X) return activate(kDelete);
        int dx = 0, dy = 0;
        if (code == AKEYCODE_DPAD_LEFT) dx = -1;
        else if (code == AKEYCODE_DPAD_RIGHT) dx = 1;
        else if (code == AKEYCODE_DPAD_UP) dy = -1;
        else if (code == AKEYCODE_DPAD_DOWN) dy = 1;
        else if (enter) { if (pad_focus_) activate(focus_); else pad_focus_ = true; return; }
        else return;
        if (!std::exchange(pad_focus_, true)) return;
        const int column = std::clamp(focus_ % 3 + dx, 0, 2), row = std::clamp(focus_ / 3 + dy, 0, 3);
        if (row * 3 + column != focus_ && on_sound) on_sound(3);
        focus_ = row * 3 + column;
        focus_time_ = 0.f;
    }

    // Shared pictures of the system's dialog button.
    std::uint32_t button_bg = 0, button_glow = 0;

private:
    enum class State { closed, ask, message };
    static constexpr int kDigits = 4, kHide = 9, kDelete = 11, kOk = 12, kNowhere = 99;
    static constexpr float kCloseSeconds = .4f;
    static constexpr float kLeft = 100.f, kTop = 52.f, kWidth = 760.f, kAskHeight = 230.f, kMessageHeight = 440.f;
    static constexpr float kAskTextY = 100.f, kMessageTextY = 241.f;
    static constexpr float kFieldX = 225.f, kFieldStep = 130.f, kFieldY = 141.f;
    static constexpr float kButtonX = 320.f, kButtonY = 422.f, kButtonW = 320.f, kButtonH = 46.f;
    // The pad: 253 px high with its shadow, 3 x 4 keys of 313 x 58 (3 px of each side are shadow).
    static constexpr float kPadTop = 291.f, kPadHeight = 253.f, kKeyX = 9.f, kKeyY = 305.f, kKeyStepX = 314.f, kKeyStepY = 58.f;
    static constexpr float kKeyW = 313.f, kKeyH = 58.f;
    static constexpr std::uint32_t kField = 0xc0375024u, kStar = 0xd155cab6u, kPadImage = 0x4bdaa672u;
    static constexpr std::uint32_t kKeyWhite = 0x1cebb6f5u, kKeyBlack = 0xa5e52b9cu, kKeyViolet = 0x26ab1f0du;
    static constexpr std::uint32_t kKeyRing = 0xc4c098e0u, kBalloon = 0x1583cfc3u;
    struct Glyph { std::uint32_t id; float w, h; };
    static constexpr std::array<Glyph, 10> kGlyphs{{{0x2bec6256u, 46.f, 62.f}, {0x9f349c1au, 34.f, 58.f}, {0xc7fe4d54u, 42.f, 62.f},
        {0xf43ea615u, 44.f, 66.f}, {0xd56c716au, 48.f, 58.f}, {0xa6caecc6u, 44.f, 60.f}, {0x4c875163u, 46.f, 62.f},
        {0x968627a0u, 44.f, 58.f}, {0x505fe64eu, 48.f, 62.f}, {0x3ace341cu, 48.f, 62.f}}};

    void set_text(float width, float height) { text_w_ = width; text_h_ = height; text_a_ = 0.f; }
    static int digit_of(int key) noexcept { return key < 9 ? key + 1 : key == 10 ? 0 : -1; }
    // The pad stands at the bottom of a screen that is higher than the console's.
    static float pad_shift(const shell_app::Canvas& c) noexcept { return c.ch - c.cy0 - 544.f; }
    int target(float x, float y, const shell_app::Canvas& c) const {
        if (state_ == State::message)
            return x >= kButtonX && x < kButtonX + kButtonW && y >= kButtonY && y < kButtonY + kButtonH ? kOk : -1;
        const float row = (y - kKeyY - pad_shift(c)) / kKeyStepY;
        if (keys_ < 1.f || row < -.1f) return -1;
        const int column = std::clamp(int(std::floor((x - kKeyX) / kKeyStepX)), 0, 2);
        return std::clamp(int(row), 0, 3) * 3 + column;
    }
    void digit(int value) {
        if (waiting_ || state_ != State::ask) return;
        digits_.push_back(char('0' + value));
        if (digits_.size() < std::size_t(kDigits)) return;
        waiting_ = true;  // until the host answers
        if (on_action) on_action("passcode_digits", digits_);
    }
    void confirm() {
        if (on_sound) on_sound(1);
        if (on_action) on_action("passcode_ok", {});
    }
    void activate(int key) {
        if (key == kOk) return confirm();
        if (key == kHide) return cancel();
        if (key == kDelete) { if (!waiting_ && !digits_.empty()) digits_.pop_back(); return; }
        digit(digit_of(key));
    }

    void draw_keys(emucorev::paf::SpriteRenderer& sprites, const shell_app::Canvas& c, float alpha) {
        if (keys_ <= 0.f) return;
        const float k = 1.f - keys_, down = pad_shift(c) + kPadHeight * k * k, a = alpha * (1.f - .6f * k);
        const std::array<float, 4> white{1.f, 1.f, 1.f, a};
        // Its first and last tenth keep their height.
        sprites.draw_patch(kPadImage, -c.cx0, kPadTop + down, c.cw, kPadHeight, 0.f, 0.f, 1.f, 1.f, white);
        for (int i = 0; i < 12; ++i) {
            const float x = kKeyX + kKeyStepX * float(i % 3), y = kKeyY + kKeyStepY * float(i / 3) + down;
            const float cx = x + kKeyW * .5f, cy = y + kKeyH * .5f;
            nine(sprites, i == kHide ? kKeyBlack : i == kDelete ? kKeyViolet : kKeyWhite, x, y, kKeyW, kKeyH, 46.f, 58.f, 22.f, 0.f, white);
            if (pad_focus_ && focus_ == i) {
                const float pulse = shell_focus::pulse(focus_time_ + 1.f / 3.f);  // starts bright
                nine(sprites, kKeyRing, x, y, kKeyW, kKeyH, 36.f, 58.f, 17.f, 0.f, {.25f, .85f, 1.f, a * pulse});
            }
            if (i == kHide) sprites.draw(0xb1b8e234u, cx - 14.f, cy - 17.f, 28.f, 34.f, white);
            else if (i == kDelete) sprites.draw(0xffa22400u, cx - 25.f, cy - 13.f, 50.f, 26.f, white);
            else {
                const auto& glyph = kGlyphs[std::size_t(digit_of(i))];
                sprites.draw(glyph.id, cx - glyph.w * .25f, cy - glyph.h * .25f, glyph.w * .5f, glyph.h * .5f, {1.f, 1.f, 1.f, a * .7f});
            }
        }
        if (press_ < 0 || press_ >= 12 || digit_of(press_) < 0) return;
        const float x = kKeyX + kKeyStepX * float(press_ % 3) + 83.f, y = kKeyY + kKeyStepY * float(press_ / 3) + down - 165.f;
        sprites.draw(kBalloon, x, y, 148.f, 174.f, white);
        const auto& glyph = kGlyphs[std::size_t(digit_of(press_))];
        sprites.draw(glyph.id, x + 74.f - glyph.w * .5f, y + 67.f - glyph.h * .5f, glyph.w, glyph.h, white);
    }

    // Corners keep their size, everything between them is stretched; no upper and lower edge with margin_y 0.
    static void nine(emucorev::paf::SpriteRenderer& sprites, std::uint32_t image, float x, float y, float w, float h,
        float tex_w, float tex_h, float mx, float my, std::array<float, 4> tint) {
        const float bx = std::min(mx, w * .5f), by = std::min(my, h * .5f), u = bx / tex_w, v = by / tex_h;
        const std::array<float, 3> xs{x, x + bx, x + w - bx}, ws{bx, w - 2.f * bx, bx}, us{0.f, u, 1.f - u}, uw{u, 1.f - 2.f * u, u};
        const std::array<float, 3> ys{y, y + by, y + h - by}, hs{by, h - 2.f * by, by}, vs{0.f, v, 1.f - v}, vh{v, 1.f - 2.f * v, v};
        for (std::size_t r = 0; r < 3; ++r)
            for (std::size_t i = 0; i < 3; ++i)
                if (ws[i] > 0.f && hs[r] > 0.f) sprites.draw_patch(image, xs[i], ys[r], ws[i], hs[r], us[i], vs[r], uw[i], vh[r], tint);
    }

    State state_ = State::closed;
    bool closing_ = false, on_lock_ = false, waiting_ = false, pad_focus_ = false;
    std::string digits_;
    float time_ = 0.f, keys_ = 0.f, grown_ = 0.f, text_a_ = 0.f, focus_time_ = 0.f, text_w_ = 0.f, text_h_ = 0.f;
    int press_ = -1, focus_ = 4;
};

}  // namespace shell_passcode
