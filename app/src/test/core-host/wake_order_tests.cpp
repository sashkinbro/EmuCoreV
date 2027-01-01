// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// Sly 2 stood still for good at random (0.3.8): the system put the woken thread on the processor of its waker, which then stood for
// milliseconds between "draw a frame" and "nothing is drawn yet". A model of one waker that runs, stands or is gone.
// Its picture blinked as the camera turned: a helper without a processor was not ready when its starter had finished. A model of both.
#include <kernel/thread/wake_order.h>

#include <gtest/gtest.h>

#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

using namespace std::chrono_literals;

namespace {
struct World {
    std::chrono::nanoseconds now = 1s, ran = 5ms, slept = 0ns;
    bool runs = false; // the waker has a processor
    bool follows = true; // it gets one as soon as this thread steps aside
    bool gone = false;
    bool wants_it = false; // it is in the queue for a processor
    int reads = 0, questions = 0;
    std::function<void()> after_pause;
    void pass(std::chrono::nanoseconds time, bool aside) {
        now += time;
        if (runs || (aside && follows))
            ran += time;
    }
};
World *world = nullptr;
struct Host {
    static wake_order::Clock::time_point now() { return wake_order::Clock::time_point(std::chrono::duration_cast<wake_order::Clock::duration>(world->now)); }
    static void sleep(std::chrono::microseconds time) {
        world->slept += time;
        world->pass(time, true);
        if (world->after_pause)
            world->after_pause();
    }
    static int64_t processor_time(int32_t) {
        ++world->reads;
        world->pass(200ns, false);
        return world->gone ? -1 : world->ran.count();
    }
    static wake_order::Place place(int32_t) {
        ++world->questions;
        return { 0, world->wants_it };
    }
};

struct WakeOrder : testing::Test {
    World w;
    std::shared_ptr<wake_order::Progress> waker = std::make_shared<wake_order::Progress>();
    wake_order::Waker<Host> woken;
    void SetUp() override {
        world = &w;
        waker->clock = 1;
        for (int i = 0; i < 7; i++)
            waker->call_done();
        woken.note(waker);
    }
};
} // namespace

TEST_F(WakeOrder, TheWokenThreadStepsAsideForAWakerWithoutAProcessor) {
    w.after_pause = [&] { // now it runs: its call of the wake is over and so is the one after it
        waker->call_done();
        waker->call_done();
    };
    woken.look();
    EXPECT_EQ(w.slept, 50us);
    EXPECT_FALSE(woken.waits_for_it());
}

TEST_F(WakeOrder, AWakerThatOnlyComputesIsLetGoOnForAMomentAndNotUntilItsNextCall) {
    woken.look();
    EXPECT_GE(w.slept, 300us);
    EXPECT_LE(w.slept, 400us);
    EXPECT_FALSE(woken.waits_for_it());
}

TEST_F(WakeOrder, NobodyWaitsForAWakerThatRuns) {
    w.runs = true;
    woken.look();
    EXPECT_EQ(w.slept, 0us);
    EXPECT_TRUE(woken.waits_for_it()) << "it can still lose its processor";
    const int reads = w.reads;
    woken.look();
    EXPECT_EQ(w.reads, reads) << "every call of the game would ask the system";
    w.pass(300us, false);
    woken.look();
    EXPECT_FALSE(woken.waits_for_it());
    EXPECT_EQ(w.slept, 0us);
}

TEST_F(WakeOrder, AWakerThatLosesItsProcessorLaterIsSeenAtTheNextCall) {
    w.runs = true;
    woken.look();
    w.runs = false;
    w.pass(2ms, false); // the whole work of the woken thread
    w.after_pause = [&] { waker->leaves_core(); };
    woken.look(); // before it says "done"
    EXPECT_EQ(w.slept, 50us);
    EXPECT_FALSE(woken.waits_for_it());
}

TEST_F(WakeOrder, AWakerThatHasGoneOnOrWaitsCostsNothing) {
    waker->call_done();
    waker->call_done();
    woken.look();
    EXPECT_FALSE(woken.waits_for_it());
    woken.note(waker);
    waker->leaves_core();
    woken.look();
    EXPECT_FALSE(woken.waits_for_it());
    EXPECT_EQ(w.reads, 0);
    EXPECT_EQ(w.slept, 0us);
}

TEST_F(WakeOrder, TheCallThatWokeSomebodyIsNotYetGoingOn) {
    waker->call_done();
    woken.look();
    EXPECT_GT(w.slept, 0us);
}

TEST_F(WakeOrder, AWakerThatNeverComesBackCostsAFewMillisecondsOnce) {
    w.follows = false;
    woken.look();
    EXPECT_GE(w.slept, 3ms);
    EXPECT_LE(w.slept, 5ms);
    woken.look();
    EXPECT_LE(w.slept, 5ms);
    EXPECT_FALSE(woken.waits_for_it());
    EXPECT_EQ(w.questions, 1) << "the system is asked at the end only";
}

// Programs in the background hold the processor for longer than that: the signal would be lost after all.
TEST_F(WakeOrder, AWakerInTheQueueForAProcessorIsWaitedForMuchLonger) {
    w.follows = false;
    w.wants_it = true;
    w.after_pause = [&] {
        if (w.slept == 30ms)
            waker->leaves_core();
    };
    woken.look();
    EXPECT_EQ(w.slept, 30ms);
    EXPECT_FALSE(woken.waits_for_it());
    w.after_pause = nullptr;
    woken.note(waker);
    woken.look();
    EXPECT_GE(w.slept, 30ms + 50ms);
    EXPECT_LE(w.slept, 30ms + 70ms) << "but not for good";
    EXPECT_FALSE(woken.waits_for_it());
}

// The first time the next instructions of the waker have to be translated; on a slow processor that alone takes longer than 0.1 ms.
TEST_F(WakeOrder, TimeTheJitNeedsForTheCodeOfTheWakerDoesNotCount) {
    waker->new_code = 1;
    w.after_pause = [&] {
        if (w.slept == 1ms)
            waker->new_code = 2;
        if (w.slept == 1050us)
            waker->call_done();
        if (w.slept == 1100us)
            waker->call_done();
    };
    woken.look();
    EXPECT_EQ(w.slept, 1100us);
    EXPECT_FALSE(woken.waits_for_it());
}

TEST_F(WakeOrder, CodeWithoutAnEndCostsAFewMillisecondsOnce) {
    w.after_pause = [&] { ++waker->new_code; };
    woken.look();
    EXPECT_LE(w.slept, 4100us);
    EXPECT_FALSE(woken.waits_for_it());
}

// It was still busy as the other one said "go on": nobody has woken it, and the order is the same.
TEST_F(WakeOrder, WhoTakesWhatIsReadyLooksAfterTheGiver) {
    waker->leaves_core();
    woken.look();
    ASSERT_FALSE(woken.waits_for_it());
    const auto self = std::make_shared<wake_order::Progress>();
    wake_order::Giver giver;
    woken.takes_from(giver, self);
    EXPECT_FALSE(woken.waits_for_it()) << "ready from the beginning";
    giver.is(waker);
    waker->call_done(); // the giving itself
    woken.takes_from(giver, self);
    ASSERT_TRUE(woken.waits_for_it());
    w.after_pause = [&] { waker->call_done(); };
    woken.look();
    EXPECT_EQ(w.slept, 50us);
    EXPECT_FALSE(woken.waits_for_it());
    woken.takes_from(giver, self); // it is long past it
    EXPECT_FALSE(woken.waits_for_it());
    giver.is(self);
    woken.takes_from(giver, self);
    EXPECT_FALSE(woken.waits_for_it()) << "its own";
    giver.is(nullptr); // the emulator itself
    woken.takes_from(giver, self);
    EXPECT_FALSE(woken.waits_for_it());
}

TEST_F(WakeOrder, AThreadThatIsGoneIsNotWaitedFor) {
    w.gone = true;
    woken.look();
    EXPECT_EQ(w.slept, 0us);
    EXPECT_FALSE(woken.waits_for_it());
    waker.reset();
    woken.look();
}

// Every way a thread of the game wakes another one, and every way back into the game.
// Whoever makes an object ready is remembered, whoever takes from it at once looks after that one: each way in and out.
TEST(WakeOrderInTheKernel, ObjectsRememberWhoMadeThemReady) {
    std::ifstream file(ECV_CORE_ROOT "/kernel/src/sync_primitives.cpp");
    std::stringstream text;
    text << file.rdbuf();
    const std::string all = text.str();
    const auto count = [&](const std::string &what) {
        int n = 0;
        for (size_t at = all.find(what); at != std::string::npos; at = all.find(what, at + 1))
            ++n;
        return n;
    };
    EXPECT_EQ(count("made_ready(*semaphore);"), 2) << "signal, and inside the JIT";
    EXPECT_EQ(count("takes_at_once(*semaphore, "), 3) << "wait before and after its lock, and inside the JIT";
    EXPECT_EQ(count("made_ready(*event);"), 3) << "event flag, inside the JIT, event";
    EXPECT_EQ(count("takes_at_once(*event, "), 3);
    EXPECT_EQ(count("made_ready(*msgpipe);"), 1);
    EXPECT_EQ(count("takes_at_once(*msgpipe, "), 1);
}

TEST(WakeOrderInTheKernel, WakersAreNotedAndLookedAfter) {
    const auto text = [](const char *name) {
        std::ifstream file(std::string(ECV_CORE_ROOT "/kernel/src/") + name);
        std::stringstream all;
        all << file.rdbuf();
        EXPECT_GT(all.str().size(), 1000u) << name;
        return all.str();
    };
    const auto count = [](const std::string &in, const std::string &what) {
        int n = 0;
        for (size_t at = in.find(what); at != std::string::npos; at = in.find(what, at + 1))
            ++n;
        return n;
    };
    const std::string thread = text("thread.cpp"), wait = text("thread_wait.cpp");
    EXPECT_EQ(count(wait, "note_waker();"), 2) << "wake, notify_callbacks";
    EXPECT_EQ(count(thread, "    note_waker();"), 1) << "start";
    EXPECT_EQ(count(thread, "sched_acquire(priority, affinity_mask);\n                waker.look();"), 1) << "before guest code";
    EXPECT_EQ(count(thread, "  keep_order([&]"), 2) << "before an import, before one without leaving the JIT";
    EXPECT_EQ(count(thread, "become_ready();\n    note_helper();"), 1) << "start";
    EXPECT_EQ(count(wait, "become_ready();\n            note_helper();"), 1) << "wake";
    EXPECT_EQ(count(thread, "helpers.catch_up(*progress);"), 1);
    EXPECT_EQ(count(thread, "helpers.waited_for(g_tls_guest_thread->progress, *progress);"), 1) << "whoever ends its wait";
    EXPECT_EQ(count(thread, "progress->call_done();"), 2);
}

namespace {
// Two threads: the starter runs all the time, the helper as the test says.
struct Pair {
    std::chrono::nanoseconds now = 1s, own = 3ms, its = 7ms, slept = 0ns;
    double helper_gets = 1; // part of the time it has a processor
    bool wants_it = true;
    int processor = 5, own_processor = 5;
    std::vector<int> speeds;
    int questions = 0;
    std::function<void()> after_pause;
    void pass(std::chrono::nanoseconds time, bool aside = false) {
        now += time;
        if (!aside)
            own += time;
        its += std::chrono::nanoseconds(static_cast<int64_t>(time.count() * helper_gets));
    }
};
Pair *both = nullptr;
struct PairHost {
    static wake_order::Clock::time_point now() { return wake_order::Clock::time_point(std::chrono::duration_cast<wake_order::Clock::duration>(both->now)); }
    static void sleep(std::chrono::microseconds time) {
        both->slept += time;
        both->pass(time, true);
        if (both->after_pause)
            both->after_pause();
    }
    static int64_t processor_time(int32_t clock) { return clock == 1 ? both->own.count() : clock == 2 ? both->its.count() : -1; }
    static wake_order::Place place(int32_t) {
        ++both->questions;
        both->pass(20us);
        return { both->processor, both->wants_it };
    }
    static int own_processor() { return both->own_processor; }
    static const std::vector<int> &speeds() { return both->speeds; }
};

struct HelperOrder : testing::Test {
    Pair p;
    wake_order::Progress self;
    std::shared_ptr<wake_order::Progress> helper = std::make_shared<wake_order::Progress>();
    wake_order::Helpers<PairHost> helpers;
    void SetUp() override {
        both = &p;
        self.clock = 1;
        helper->clock = 2;
        helpers.note(self, helper);
    }
};
} // namespace

TEST_F(HelperOrder, AHelperWithoutAProcessorComesLevelBeforeDoneIsSaid) {
    p.helper_gets = 0;
    p.pass(2ms); // its starter has worked so long
    p.helper_gets = 1;
    helpers.catch_up(self);
    EXPECT_GE(p.slept, 1500us);
    EXPECT_LE(p.slept, 1800us);
    EXPECT_TRUE(helpers.any()) << "it may fall behind again";
}

TEST_F(HelperOrder, AHelperThatIsReadyIsNotWaitedForAnyLonger) {
    p.helper_gets = 0;
    p.pass(2ms);
    p.helper_gets = 1;
    p.after_pause = [&] {
        if (p.slept >= 200us)
            helper->leaves_core();
    };
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 200us);
    EXPECT_FALSE(helpers.any());
}

TEST_F(HelperOrder, AHelperThatWorksAsFastCostsNothing) {
    for (int i = 0; i < 40; i++) {
        p.pass(250us);
        helpers.catch_up(self);
    }
    EXPECT_EQ(p.slept, 0us);
    EXPECT_EQ(p.questions, 0) << "a question costs 20 us";
}

TEST_F(HelperOrder, AHelperOnASlowProcessorIsBehindAsWell) {
    p.speeds = { 379, 867, 867, 867, 867, 1024 };
    p.processor = 0;
    p.pass(3ms); // both had a processor all the time
    helpers.catch_up(self);
    EXPECT_GE(p.slept, 2500us); // 1.6 ms of work at 0.37 of the speed, and the questions cost a part of the 4 ms
    EXPECT_LE(p.slept, 4100us);
}

// Both have worked as long, but the processor of the helper was slower than anybody knows. The starter waits for it every time: it may as
// well do so before it says "done".
TEST_F(HelperOrder, AHelperItsStarterWaitsForEveryTimeMayFinish) {
    p.pass(2ms);
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 0us) << "nobody has waited for it yet";
    helpers.waited_for(helper, self);
    helper->leaves_core();
    helpers.note(self, helper);
    p.pass(2ms);
    p.after_pause = [&] {
        if (p.slept == 1ms)
            helper->leaves_core();
    };
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 1ms);
    EXPECT_EQ(p.questions, 0);
}

TEST_F(HelperOrder, TwiceTheTimeOfItsStarterIsEnough) {
    helpers.waited_for(helper, self);
    helpers.note(self, helper);
    p.pass(1ms);
    helpers.catch_up(self);
    EXPECT_GE(p.slept, 950us);
    EXPECT_LE(p.slept, 1050us);
}

// One after the other is started: the first one is not waited for before the second one begins.
TEST_F(HelperOrder, WhoStartsSeveralDoesNotWaitInBetween) {
    helpers.waited_for(helper, self);
    helpers.note(self, helper);
    p.pass(200us);
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 0us);
}

TEST_F(HelperOrder, AHelperNobodyWaitsForAnyLongerIsOneOfTheOthersAgain) {
    helpers.waited_for(helper, self);
    for (int i = 0; i < 5; i++) {
        helper->leaves_core();
        helpers.note(self, helper);
    }
    p.pass(2ms);
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 0us);
    // and another thread in its place begins anew
    helpers.waited_for(helper, self);
    for (int i = 0; i < 4; i++) {
        const auto other = std::make_shared<wake_order::Progress>();
        other->clock = 2;
        helpers.note(self, other);
    }
    p.pass(2ms);
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 0us);
}

// The frame of Sly 2: "done" is said several times, the last time just before the starter waits for its helper.
struct HelperOrderLastCall : HelperOrder {
    std::chrono::nanoseconds needs = 0ns; // what the helper has still to do
    void frame(std::chrono::nanoseconds work_of_helper, std::chrono::nanoseconds after_last, bool waits = true) {
        helpers.note(self, helper);
        needs = work_of_helper;
        p.after_pause = [this] { done_yet(); };
        for (int i = 0; i < 3; i++) {
            pass(1ms);
            at_call[i] = p.slept;
            helpers.catch_up(self);
            at_call[i] = p.slept - at_call[i];
        }
        pass(after_last);
        if (!waits)
            return;
        while (!ready) // the wait of the game
            pass(50us, true);
        helpers.waited_for(helper, self);
    }
    void pass(std::chrono::nanoseconds time, bool aside = false) {
        p.pass(time, aside);
        done_yet();
    }
    void done_yet() {
        if (!ready && p.its - began >= needs) {
            ready = true;
            helper->leaves_core();
        }
    }
    void begin() {
        ready = false;
        began = p.its;
    }
    bool ready = false;
    std::chrono::nanoseconds began = 0ns;
    std::array<std::chrono::nanoseconds, 3> at_call{};
};

TEST_F(HelperOrderLastCall, ThereItMayFinishWhateverItTakes) {
    for (int i = 0; i < 30; i++) {
        begin();
        frame(9ms, 300us);
    }
    EXPECT_TRUE(ready);
    EXPECT_GE(at_call[2], 2ms) << "the last call is the one that matters";
    EXPECT_LE(at_call[0] + at_call[1], 2200us) << "and the others take no more than their share";
}

TEST_F(HelperOrderLastCall, AStarterWithWorkOfItsOwnGoesOnWithIt) {
    std::chrono::nanoseconds most = 0ns;
    for (int i = 0; i < 30; i++) {
        begin();
        frame(9ms, 4ms);
        most = std::max(most, at_call[2]);
    }
    EXPECT_LE(most, 4200us) << "never more than any other call";
    const auto begun = p.slept;
    for (int i = 0; i < 100; i++) {
        begin();
        frame(9ms, 4ms);
    }
    EXPECT_LE(p.slept - begun, 100 * 9ms / 12);
}

TEST_F(HelperOrderLastCall, OneThatIsNotReadyThereIsLeftAloneForALongTime) {
    for (int i = 0; i < 3; i++) {
        begin();
        frame(5ms, 300us);
    }
    const auto before = p.slept;
    for (int i = 0; i < 50; i++) { // it says "done" and goes on and on
        helpers.note(self, helper);
        p.after_pause = nullptr;
        for (int k = 0; k < 3; k++) {
            p.pass(1ms);
            helpers.catch_up(self);
        }
        helpers.waited_for(helper, self);
    }
    EXPECT_GE(p.slept - before, 8ms);
    EXPECT_LE(p.slept - before, 8ms + 4ms + 50 * 3ms / 12);
}

TEST_F(HelperOrderLastCall, OneItDoesNotWaitForAnyLongerIsNotWaitedForThereEither) {
    for (int i = 0; i < 3; i++) {
        begin();
        frame(5ms, 300us);
    }
    const auto before = p.slept;
    for (int i = 0; i < 100; i++) {
        begin();
        frame(7ms, 300us, false);
    }
    EXPECT_LE(p.slept - before, 8ms + 4ms + 100 * 3300us / 12);
}

TEST_F(HelperOrder, OnProcessorsThatAreNotAlikeALevelHelperIsLeftAlone) {
    p.speeds = { 379, 867, 867, 867, 867, 1024 };
    p.pass(3ms);
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 0us);
    EXPECT_EQ(p.questions, 1);
    p.own_processor = 0; // the starter itself is the slow one
    p.helper_gets = 0.5;
    p.pass(3ms);
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 0us);
}

TEST_F(HelperOrder, AHelperThatSleepsOrWaitsIsNotWaitedFor) {
    p.helper_gets = 0;
    p.wants_it = false; // for a file, a lock of ours
    p.pass(2ms);
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 0us);
    p.wants_it = true;
    helper->begins_anew(); // the game itself made it wait
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 0us);
    EXPECT_FALSE(helpers.any());
}

TEST_F(HelperOrder, WorkOfManyFramesIsNotAPartOfThisOne) {
    p.helper_gets = 0;
    p.pass(150ms);
    helpers.catch_up(self);
    EXPECT_EQ(p.slept, 0us);
    EXPECT_FALSE(helpers.any());
}

// Whatever happens: no more than 4 ms at once and a sixteenth of the time.
TEST_F(HelperOrder, AHelperThatNeverGetsAProcessorTakesASmallPartOfTheTimeOnly) {
    p.helper_gets = 0;
    const auto begin = p.now;
    std::chrono::nanoseconds most = 0ns;
    for (int i = 0; i < 2000; i++) {
        helpers.note(self, helper);
        p.pass(500us);
        const auto before = p.now;
        helpers.catch_up(self);
        most = std::max(most, p.now - before);
    }
    const std::chrono::nanoseconds all = p.now - begin, work = 2000 * 500us;
    EXPECT_LE(most, 4200us);
    EXPECT_LE(all - work, 4ms + all / 14);
    EXPECT_GE(all - work, all / 40);
}

TEST_F(HelperOrder, SeveralHelpersAndMoreThanThereIsRoomFor) {
    std::vector<std::shared_ptr<wake_order::Progress>> others;
    for (int i = 0; i < 9; i++) {
        others.push_back(std::make_shared<wake_order::Progress>());
        others.back()->clock = 2;
        helpers.note(self, others.back());
        p.pass(1us);
    }
    p.helper_gets = 0;
    p.pass(1ms);
    p.helper_gets = 1;
    for (int i = 5; i < 8; i++)
        others[i]->leaves_core();
    helpers.catch_up(self); // the last one is still at work
    EXPECT_GT(p.slept, 500us);
    EXPECT_TRUE(helpers.any());
    others.back()->leaves_core();
    helpers.catch_up(self);
    EXPECT_FALSE(helpers.any());
}

TEST_F(HelperOrder, ANewThreadAndOneThatIsGoneAreNoReasonToWait) {
    helper->clock = 3; // gone
    p.helper_gets = 0;
    p.pass(2ms);
    helpers.catch_up(self);
    EXPECT_FALSE(helpers.any());
    helper->clock = 0; // has not run yet
    helpers.note(self, helper);
    EXPECT_FALSE(helpers.any());
    EXPECT_EQ(p.slept, 0us);
}

TEST(HelperOrderNames, TheCallsThatSayDone) {
    std::ifstream file(ECV_CORE_ROOT "/nids/include/nids/nids.inc");
    std::string line;
    int found = 0, lines = 0;
    while (std::getline(file, line)) {
        ++lines;
        const size_t open = line.find("NID(sceKernel"), comma = line.find(", 0x");
        if (open == std::string::npos || comma == std::string::npos)
            continue;
        const std::string name = line.substr(open + 13, comma - open - 13);
        const bool says = wake_order::says_done(static_cast<uint32_t>(std::stoul(line.substr(comma + 4), nullptr, 16)));
        found += says;
        if (says)
            EXPECT_TRUE(name.starts_with("Signal") || name.starts_with("Set") || name.starts_with("Pulse") || name.starts_with("Send") || name.starts_with("TrySend")) << name;
        for (const char *must : { "SignalSema", "SetEventFlag", "SignalCond", "SignalCondAll", "SignalLwCond", "SignalLwCondAll" })
            if (name == must)
                EXPECT_TRUE(says) << name;
    }
    EXPECT_GT(lines, 1000);
    EXPECT_EQ(found, 13);
}
