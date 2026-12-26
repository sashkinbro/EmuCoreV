// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#include <emucorev/paf/page_index.h>

#include <algorithm>
#include <cmath>

namespace emucorev::paf {
namespace {

constexpr float kFirst = 144.f, kPitch = 136.f;              // nothing raised
constexpr float kFirstBeside = 118.5f, kPitchBeside = 118.f;  // beside a raised page
constexpr float kPitchRaised = 251.f;
constexpr float kScale = .9778f, kScaleRaised = 1.05f;
constexpr float kYaw = .425f;
constexpr float kSheetLeft = 60.f;
constexpr float kHomeRest = -60.f;  // Home has its icon in the middle of a place that starts left of the screen

float smooth(float t) noexcept {
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
float mix(float a, float b, float t) noexcept { return a + (b - a) * t; }

} // namespace

void PageIndex::open() noexcept {
    open_ = true;
    raised_ = -1;
}

void PageIndex::close() noexcept { open_ = false; }

void PageIndex::reset() noexcept {
    open_ = false;
    time_ = 0.f;
    raised_ = -1;
    pop_ = {};
}

void PageIndex::step(float seconds) noexcept {
    if (!(seconds > 0.f)) return;
    const float dt = std::min(seconds, .1f);
    time_ = std::clamp(time_ + (open_ ? dt : -dt) / kMoveSeconds, 0.f, 1.f);
    // The chosen page stays forward while the pages turn back.
    for (int i = 0; i < kSlots; ++i)
        pop_[std::size_t(i)] = std::clamp(pop_[std::size_t(i)] + (i == raised_ ? dt : -dt) / kPopSeconds, 0.f, 1.f);
    if (!active()) reset();
}

float PageIndex::progress() const noexcept { return smooth(time_); }
float PageIndex::content_alpha() const noexcept { return 1.f - std::clamp((time_ - .08f) / .42f, 0.f, 1.f); }
float PageIndex::label_alpha() const noexcept {
    return std::clamp(open_ ? time_ / .65f : (time_ - .5f) / .4f, 0.f, 1.f);
}

float PageIndex::slot_left(int slot) const noexcept { return left_ + place(slot) * spread_; }

float PageIndex::place(int slot) const noexcept {
    if (slot <= 0) return 0.f;
    float raised = 0.f;
    for (const float p : pop_) raised += smooth(p);
    raised = std::min(raised, 1.f);
    const auto width = [&](int i) {
        const float beside = mix(i ? kPitch : kFirst, i ? kPitchBeside : kFirstBeside, raised);
        return beside + (kPitchRaised - kPitchBeside) * smooth(pop_[std::size_t(i)]);
    };
    float left = 0.f;
    for (int i = 0; i < slot; ++i) left += i < kSlots ? width(i) : kPitch;
    return left;
}

PageIndexPose PageIndex::pose(int slot, float pager) const noexcept {
    const float e = progress();
    const float rest = (slot ? kSheetLeft : kHomeRest) + (float(slot) - pager) * page_;
    const float forward = slot >= 0 && slot < kSlots ? smooth(pop_[std::size_t(slot)]) : 0.f;
    return {mix(rest, slot_left(slot), e), mix(1.f, mix(kScale, kScaleRaised, forward), e), kYaw * e};
}

int PageIndex::slot_at(float x, int pages) const noexcept {
    if (x >= slot_left(pages)) return -1;
    for (int i = std::min(pages, kSlots) - 1; i > 0; --i)
        if (x >= slot_left(i)) return i;
    return 0;
}

} // namespace emucorev::paf
