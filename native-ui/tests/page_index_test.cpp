// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#include <emucorev/paf/livearea_sheet.h>
#include <emucorev/paf/page_index.h>

#include <cmath>
#include <cstdio>
#include <stdexcept>

using namespace emucorev::paf;

namespace {
void near(float actual, float expected, float tolerance, const char* what) {
    if (std::abs(actual - expected) <= tolerance) return;
    std::printf("%s actual=%g expected=%g\n", what, actual, expected);
    throw std::runtime_error(what);
}
void require(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }
void run(PageIndex& index, int ms) { for (int i = 0; i < ms; ++i) index.step(.001f); }
// Where a point of a sheet is seen; u, v from its upper left corner.
struct Seen { float x, y; };
Seen seen(const PageIndexPose& at, float u, float v) {
    const float z = 960.f * (1.f - 1.f / at.scale) - u * std::sin(at.yaw);
    const float s = 960.f / (960.f - z);
    return {480.f + ((at.left - 480.f) / at.scale + u * std::cos(at.yaw)) * s, 272.f + (22.f - 250.f + v) * s};
}
}  // namespace

int main() try {
    PageIndex index;
    require(!index.active() && !index.is_open(), "closed at first");
    near(index.pose(1, 1.f).left, 60.f, 0.f, "the page in the pager");
    // Opened from the second LiveArea: left edges of that page and of the next one on frames of a real Vita, 28 ms after
    // the press the pages began to move.
    index.open();
    const float frames[][3] = {{100, 91, 0}, {150, 145, 788}, {200, 214, 606}, {250, 260, 480}, {300, 278, 418}};
    int now = 28;
    for (const auto& f : frames) {
        run(index, int(f[0]) - now);
        now = int(f[0]);
        near(index.pose(2, 2.f).left, f[1], 22.f, "opening, the page");
        if (f[2] > 0.f) near(index.pose(3, 2.f).left, f[2], 85.f, "opening, the next page");
    }
    run(index, 100);
    near(index.progress(), 1.f, 0.f, "open");
    near(index.content_alpha(), 0.f, 0.f, "no gate");
    near(index.label_alpha(), 1.f, 0.f, "titles");
    const float left[] = {0, 144, 280, 416, 552, 688, 824};
    for (int i = 0; i < PageIndex::kSlots; ++i) near(index.pose(i, 2.f).left, left[i], .1f, "place");
    const auto page = index.pose(2, 2.f);
    near(seen(page, 0.f, 0.f).y, 49.1f, .5f, "upper left corner");
    near(seen(page, 840.f, 250.f).x, 885.5f, 1.5f, "right edge");
    near(seen(page, 156.f, 0.f).y - seen(page, 0.f, 0.f).y, (seen(page, 156.f, 0.f).x - 280.f) * .0925f, .8f, "slope");
    require(index.slot_at(100.f, 3) == 0 && index.slot_at(200.f, 3) == 1 && index.slot_at(300.f, 3) == 2
        && index.slot_at(500.f, 3) == -1, "places under a finger");
    // One raised: the others make room.
    index.raise(2);
    run(index, 150);
    const float beside[] = {0, 118.4f, 236.5f, 487.f, 606.f, 723.f, 841.f};
    for (int i = 0; i < PageIndex::kSlots; ++i) near(index.pose(i, 2.f).left, beside[i], 1.5f, "place beside a raised page");
    near(seen(index.pose(2, 2.f), 0.f, 0.f).y, 32.6f, 1.f, "raised corner");
    index.raise(0);
    run(index, 150);
    near(index.pose(1, 2.f).left, 252.f, 1.5f, "beside Home");
    // The chosen page opens and stays raised until it is there.
    index.raise(2);
    run(index, 150);
    index.close();
    run(index, 100);
    near(index.pose(2, 2.f).left, 196.f, 14.f, "closing, the page");
    near(index.pose(3, 2.f).left, 608.f, 40.f, "closing, the next page");
    run(index, 400);
    require(!index.active() && index.raised() < 0, "closed");
    // A wider display spreads the places and keeps the pager's own distance.
    index.layout(-120.f, 1200.f, 1200.f);
    index.open();
    run(index, 400);
    near(index.pose(1, 1.f).left, -120.f + 180.f, .1f, "wide place");
    near(index.pose(0, 1.f).left, -120.f, .1f, "wide Home");

    LiveAreaDeck deck;
    deck.restore({{"A", 0}, {"B", 1}}, 0);
    deck.jump_to(2);
    require(deck.active_tab_index() == 1 && deck.pager_position() == 2.f, "jump");
    deck.jump_to(0);
    require(deck.is_home_active() && deck.pager_position() == 0.f, "jump home");
    std::puts("page_index ok");
    return 0;
} catch (const std::exception& error) {
    std::printf("page_index failed: %s\n", error.what());
    return 1;
}
