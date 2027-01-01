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

// Frame generation without a GPU: the modes, when a frame is made and when it is shown, the scene rules and the list of passes.
// The shaders themselves: app/src/test/host/run_frame_gen_tests.py.

#include <gtest/gtest.h>

#include <renderer/frame_gen_model.h>

#include <set>

using namespace renderer::frame_gen;

namespace {

constexpr int64_t ms = 1'000'000;
constexpr int64_t at30 = 33'333'333, at60 = 16'666'667;

// the plan of the last of `frames` frames, `interval` apart, on a screen of `hz`
Plan steady(int64_t interval, int hz, int frames = 5) {
    Pacer pacer;
    Plan plan;
    for (int i = 0; i < frames; i++)
        plan = pacer.on_frame(1000 * ms + i * interval, hz * 1000);
    return plan;
}

} // namespace

TEST(FrameGenMode, NamesOfTheSettings) {
    EXPECT_EQ(mode_from_name("off"), Mode::Off);
    EXPECT_EQ(mode_from_name("performance"), Mode::Performance);
    EXPECT_EQ(mode_from_name("quality"), Mode::Quality);
    EXPECT_EQ(mode_from_name(""), Mode::Off);
    EXPECT_EQ(mode_from_name("x3"), Mode::Off);
}

TEST(FrameGenPacer, ThirtyFramesOnAnyUsualScreen) {
    for (const int hz : { 60, 90, 120, 144 }) {
        const Plan plan = steady(at30, hz);
        EXPECT_TRUE(plan.generate) << hz;
        EXPECT_EQ(plan.delay_ns, at30 / 2 - 2 * ms) << hz;
    }
}

namespace {
// The steps between pictures on the screen that are not as long as the others, in a thousand frames that come and are drawn unevenly.
// `timed`: the screen was told when to show them; else the generated one is seen when it is drawn and the real one delay_ns after it was sent.
int uneven_steps(int hz, int64_t interval, bool timed, int64_t drawing = 3 * ms) {
    const int64_t refresh = 1'000'000'000LL / hz;
    Pacer pacer;
    Lead lead;
    uint32_t seed = 1;
    const auto any = [&](int64_t below) { return static_cast<int64_t>((seed = seed * 1664525u + 1013904223u) >> 8) % below; };
    int64_t last = 0;
    int uneven = 0;
    const int64_t step = (interval + refresh / 2) / refresh / 2; // refreshes for a picture
    for (int i = 0; i < 1000; i++) {
        const int64_t now = 1000 * ms + i * interval + any(3 * ms);
        const Plan plan = pacer.on_frame(now, hz * 1000, 0, lead.get());
        if (!plan.generate)
            continue;
        const int64_t drawn = now + drawing + any(6 * ms), sent = now + 1 * ms;
        int64_t middle = drawn, real = std::max(drawn, sent + plan.delay_ns);
        if (timed) {
            middle = std::max(middle, plan.middle_at_ns);
            real = std::max(real, plan.real_at_ns);
            lead.shown(plan.middle_at_ns, (middle + refresh - 1) / refresh * refresh, std::max<int64_t>(0, plan.middle_at_ns - drawn), refresh);
        }
        for (const int64_t at : { middle, real }) {
            const int64_t shown = (at + refresh - 1) / refresh;
            uneven += last && shown - last != step;
            last = shown;
        }
    }
    return uneven;
}
} // namespace

// Measured on the tablet, 1 Jan 2027: of 420 pictures of Uncharted 78 stood one refresh of 120 Hz and 76 stood three
TEST(FrameGenPacer, OnAFastScreenThePicturesStandEquallyLong) {
    const int64_t at30_of_120 = 4 * (1'000'000'000LL / 120);
    EXPECT_GT(uneven_steps(120, at30_of_120, false), 400);
    EXPECT_LT(uneven_steps(120, at30_of_120, true), 60);
    // the GPU needs 14..20 ms more after the frame is handed over: the time it gets grows until it is enough
    EXPECT_LT(uneven_steps(120, at30_of_120, true, 14 * ms), 120);
    EXPECT_LT(uneven_steps(240, 8 * (1'000'000'000LL / 240), true), 200);
}

TEST(FrameGenPacer, TimesAreGivenOnlyWhereThereIsAChoice) {
    EXPECT_EQ(steady(at30, 60).real_at_ns, 0); // one refresh for each picture
    EXPECT_EQ(steady(at60, 120).real_at_ns, 0);
    const Plan plan = steady(at30, 120, 50);
    const int64_t now = 1000 * ms + 49 * at30;
    EXPECT_GT(plan.middle_at_ns, now + 5 * ms);
    EXPECT_LT(plan.middle_at_ns, now + 15 * ms); // and not much later than it can be drawn
    EXPECT_NEAR(static_cast<double>(plan.real_at_ns - plan.middle_at_ns), at30 / 2.0, 1e5);
}

TEST(FrameGenPacer, AGameThatStumblesStartsANewLine) {
    Pacer pacer;
    int64_t t = 1000 * ms;
    for (int i = 0; i < 20; i++)
        pacer.on_frame(t += at30, 120000);
    pacer.on_frame(t += 3 * at30, 120000);
    Plan plan;
    for (int i = 0; i < 4; i++)
        plan = pacer.on_frame(t += at30, 120000);
    EXPECT_TRUE(plan.generate);
    EXPECT_GT(plan.middle_at_ns, t);
    EXPECT_LT(plan.middle_at_ns, t + 15 * ms);
}

TEST(FrameGenPacer, SixtyFramesNeedAScreenTwiceAsFast) {
    EXPECT_FALSE(steady(at60, 60).analyse); // costs nothing
    EXPECT_FALSE(steady(at60, 90).analyse);
    EXPECT_TRUE(steady(at60, 120).generate);
}

TEST(FrameGenPacer, NeedsThreeFramesToStart) {
    EXPECT_FALSE(steady(at30, 60, 1).analyse);
    EXPECT_FALSE(steady(at30, 60, 2).analyse);
    EXPECT_TRUE(steady(at30, 60, 3).analyse);
    EXPECT_FALSE(steady(at30, 60, 3).generate); // nothing kept before it
    EXPECT_TRUE(steady(at30, 60, 4).generate);
}

TEST(FrameGenPacer, ALateFrameIsNotFilledIn) {
    Pacer pacer;
    int64_t t = 1000 * ms;
    for (int i = 0; i < 4; i++)
        pacer.on_frame(t += at30, 60000);
    const Plan late = pacer.on_frame(t += 2 * at30, 60000);
    EXPECT_TRUE(late.analyse);
    EXPECT_FALSE(late.generate);
    // one missed vblank of a 30 fps game is not late
    EXPECT_TRUE(pacer.on_frame(t += at30, 60000).generate);
    EXPECT_TRUE(pacer.on_frame(t += 3 * at60, 60000).generate);
}

TEST(FrameGenPacer, VerySlowAndUnknownScreenDoNothing) {
    EXPECT_FALSE(steady(100 * ms, 60).analyse);
    EXPECT_FALSE(steady(at30, 0).analyse);
}

TEST(FrameGenPacer, ResetForgets) {
    Pacer pacer;
    for (int i = 0; i < 5; i++)
        pacer.on_frame(1000 * ms + i * at30, 60000);
    pacer.reset();
    EXPECT_FALSE(pacer.on_frame(1000 * ms + 5 * at30, 60000).analyse);
}

namespace {
// seconds of a game whose frame takes `alone` without and `with` with frame generation; the share of its frames that were worked on
float guarded(Guard &guard, int64_t &t, int seconds, int64_t alone, int64_t with) {
    int frames = 0, worked = 0;
    bool on = false;
    for (const int64_t end = t + seconds * 1000 * ms; t < end; frames++) {
        t += on ? with : alone;
        on = guard.allow(t, true);
        worked += on;
    }
    return float(worked) / frames;
}
} // namespace

TEST(FrameGenGuard, StaysWithAGameThatKeepsItsRate) {
    Guard guard;
    int64_t t = 1000 * ms;
    EXPECT_GT(guarded(guard, t, 60, at30, at30), 0.97f);
    // a little slower is no reason either
    EXPECT_GT(guarded(guard, t, 60, at30, at30 + 2 * ms), 0.97f);
}

TEST(FrameGenGuard, DoesNotTakeFramesFromTheGame) {
    Guard guard;
    int64_t t = 1000 * ms;
    EXPECT_LT(guarded(guard, t, 120, 37 * ms, 47 * ms), 0.1f);
    // and comes back when the scene gets lighter
    guarded(guard, t, 35, at30, at30);
    EXPECT_FLOAT_EQ(guarded(guard, t, 20, at30, at30), 1.f);
}

TEST(FrameGenGuard, ASceneThatIsSlowByItselfDoesNotEndIt) {
    Guard guard;
    int64_t t = 1000 * ms;
    guarded(guard, t, 20, at30, at30);
    guarded(guard, t, 6, 50 * ms, 50 * ms);
    EXPECT_FLOAT_EQ(guarded(guard, t, 30, 50 * ms, 50 * ms), 1.f);
}

TEST(FrameGenGuard, LoadingSaysNothing) {
    Guard guard;
    int64_t t = 1000 * ms;
    guarded(guard, t, 5, at30, at30);
    for (int i = 0; i < 40; i++)
        EXPECT_TRUE(guard.allow(t += 400 * ms, i % 12 != 11));
}

TEST(FrameGenGuard, AMenuAtSixtyDoesNotCountAgainstTheGameAtThirty) {
    Guard guard;
    int64_t t = 1000 * ms;
    for (int round = 0; round < 8; round++) {
        for (int i = 0; i < 300; i++) // the menu, on a screen of 60 Hz
            guard.allow(t += at60, false);
        EXPECT_FALSE(guard.allow(t += at60, false));
        guarded(guard, t, 1, at30, at30);
        EXPECT_FLOAT_EQ(guarded(guard, t, 10, at30, at30), 1.f) << round;
    }
    // a hitch is no menu
    EXPECT_TRUE(guard.allow(t += 50 * ms, true));
    EXPECT_TRUE(guard.allow(t += at60, false));
    EXPECT_TRUE(guard.allow(t += at30, false));
    EXPECT_TRUE(guard.allow(t += at30, true));
}

// A scene of Urban Trial at 30 with room to spare, with the hitches of its loading (recorded on a device): it has to go on
TEST(FrameGenGuard, AHitchIsNoRate) {
    Guard guard;
    int64_t t = 1000 * ms;
    for (int i = 0; i <= Guard::window; i++)
        guard.allow(t += at30, true);
    for (int i = 0; i < 20 * Guard::window; i++)
        ASSERT_TRUE(guard.allow(t += i % Guard::window == 5 ? 140 * ms : i % Guard::window == 6 ? 100 * ms : at30, true)) << i;
    // every fourth frame a refresh late is one
    for (int i = 0; i < 2 * Guard::window; i++)
        guard.allow(t += i % 3 ? at30 : 50 * ms, true);
    EXPECT_FALSE(guard.allow(t += at30, true));
}

// The screen takes as many pictures as it has refreshes. Behind, one made frame is left out and the next one comes again.
TEST(FrameGenPacer, AScreenThatIsBehindCatchesUp) {
    Pacer pacer;
    int64_t t = 1000 * ms;
    for (int i = 0; i < 4; i++)
        pacer.on_frame(t += at30, 60'000);
    EXPECT_TRUE(pacer.on_frame(t += at30, 60'000, 1 * ms).generate);
    const Plan behind = pacer.on_frame(t += at30, 60'000, 12 * ms);
    EXPECT_FALSE(behind.generate);
    EXPECT_TRUE(behind.analyse);
    EXPECT_TRUE(pacer.on_frame(t += at30, 60'000).generate);
}

TEST(FrameGenScene, UnchangedCutMotion) {
    Stats s = fresh_stats();
    EXPECT_EQ(s.total, 60u * 34u);
    EXPECT_EQ(s.blocks, 8u * 5u);
    EXPECT_EQ(classify(s), Scene::Unchanged);
    s.changed = 2;
    EXPECT_EQ(classify(s), Scene::Unchanged);
    s.changed = 300;
    EXPECT_EQ(classify(s), Scene::Motion);
    s.unmatched = s.blocks * 2 / 5;
    EXPECT_EQ(classify(s), Scene::Motion);
    s.unmatched = s.blocks * 2 / 5 + 1;
    EXPECT_EQ(classify(s), Scene::Cut);
    // the blocks found something, but it fits too few cells of the picture
    s.unmatched = 0;
    EXPECT_EQ(s.cells, 120u * 68u);
    s.poor = s.cells * 2 / 5;
    EXPECT_EQ(classify(s), Scene::Motion);
    s.poor = s.cells * 2 / 5 + 1;
    EXPECT_EQ(classify(s), Scene::Cut);
}

TEST(FrameGenSizes, PictureIsLimited) {
    EXPECT_EQ(picture_size({ 960, 544 }), (Size{ 960, 544 }));
    EXPECT_EQ(picture_size({ 1920, 1088 }), (Size{ 1920, 1088 }));
    EXPECT_EQ(picture_size({ 3840, 2176 }), (Size{ 1920, 1088 }));
}

TEST(FrameGenPasses, EveryImageUsedExistsAndIsWrittenBeforeItIsRead) {
    for (const Mode mode : { Mode::Performance, Mode::Quality }) {
        for (const uint32_t current : { 0u, 1u }) {
            const PassList list = passes(mode, { 960, 544 }, current, true);
            ASSERT_LE(list.count, max_passes);
            std::set<int> written{ source_image };
            // what the frame before left
            for (uint32_t level = 0; level < level_count; level++)
                written.insert(luma_image + (1 - current) * level_count + level);
            written.insert(colour_image + 1 - current);
            for (uint32_t n = 0; n < list.count; n++) {
                const Pass &pass = list.pass[n];
                for (const int image : pass.read)
                    if (image >= 0)
                        EXPECT_TRUE(written.count(image)) << "pass " << n << " image " << image;
                if (pass.write >= 0) {
                    EXPECT_GT(image_shape({ 960, 544 }, pass.write).size.width, 0u);
                    written.insert(pass.write);
                }
            }
            EXPECT_EQ(list.pass[list.count - 1].write, middle_image);
        }
        // only looking: copy, the pyramid and the counts
        EXPECT_EQ(passes(mode, { 960, 544 }, 0, false).count, 2 + level_count);
    }
}
