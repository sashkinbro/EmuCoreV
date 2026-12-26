// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
// SPDX-License-Identifier: GPL-2.0-or-later
#include <emucorev/paf/page_stack.h>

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
}  // namespace

int main() try {
    // A page in front of the viewer is where it was laid out.
    const auto flat = page_door_point(page_door_behind(0.f), 171.f, 216.f);
    near(flat.x, 171.f, 0.f, "flat x");
    near(flat.y, 216.f, 0.f, "flat y");
    if (!page_door_behind(0.f).flat() || !page_door_ahead(0.f).flat() || page_door_behind(1.f).flat())
        throw std::runtime_error("flat()");
    // The page left behind, read off a real Vita's Settings: icon and arrow of the second row, icon of the third.
    const auto behind = page_door_behind(1.f);
    near(page_door_point(behind, 171.f, 216.f).x, 25.5f, 2.f, "icon x");
    near(page_door_point(behind, 171.f, 216.f).y, 229.3f, 1.5f, "icon y");
    near(page_door_point(behind, 171.f, 296.f).y, 290.2f, 1.5f, "next icon y");
    near(page_door_point(behind, 802.f, 216.f).x, 170.3f, 3.f, "arrow x");
    near(page_door_point(behind, 802.f, 216.f).y, 243.f, 2.f, "arrow y");
    // The turn at the frames 50 .. 400 ms after the touch (the change began 34 ms after it).
    const float seen[][2] = {{50, .125f}, {100, .432f}, {150, .650f}, {200, .798f}, {250, .893f}, {300, .947f}, {400, .989f}};
    for (const auto& [ms, turn] : seen) near(page_change((ms - 34.f) * .001f).turn, turn, .02f, "turn");
    near(page_change(.166f).alpha_behind, .645f, .02f, "old page at 200 ms");
    near(page_change(.216f).alpha_ahead, .499f, .03f, "new page at 250 ms");
    near(page_change(.316f).alpha_ahead, .785f, .03f, "new page at 350 ms");
    near(page_change(.116f).header * kPageHeaderTravel, 233.f, 3.f, "title at 150 ms");
    const auto start = page_change(0.f), end = page_change(kPageDoorSeconds);
    near(end.alpha_behind, kPageBehindAlpha, 1.e-6f, "old page at rest");
    near(end.alpha_ahead, 1.f, 1.e-6f, "new page at rest");
    if (start.turn != 0.f || start.alpha_behind != 1.f || start.alpha_ahead != 0.f || start.header != 0.f
        || end.turn != 1.f || end.header != 1.f)
        throw std::runtime_error("ends of the change");
    // The far side of a page that is still coming is behind the viewer: never a division by zero.
    for (int i = 0; i <= 1000; ++i)
        for (const float x : {0.f, 480.f, 960.f})
            if (!std::isfinite(page_door_point(page_door_ahead(float(i) * .001f), x, 0.f).x)) throw std::runtime_error("finite");
    std::puts("PASS page_stack_test");
    return 0;
} catch (const std::exception& e) {
    std::printf("FAIL %s\n", e.what());
    return 1;
}
