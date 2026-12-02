// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// A quit request ends the launch it was made for and no later one: the second game started in the same
// process right after the first was exited from the game menu must not find a quit left over from the first.

#include <hostio/hostio.h>

#include <gtest/gtest.h>

#include <chrono>

using namespace std::chrono_literals;

namespace {

size_t drain() {
    size_t count = 0;
    hostio::Event event;
    while (hostio::wait_event(event, 0ms))
        ++count;
    return count;
}

} // namespace

TEST(HostioQuitScope, QuitWithoutRunIsRefusedAndNotQueued) {
    hostio::close_quit_scope();
    EXPECT_FALSE(hostio::request_quit());
    EXPECT_EQ(drain(), 0u);
}

TEST(HostioQuitScope, QuitDuringRunIsDeliveredOnce) {
    hostio::open_quit_scope();
    EXPECT_TRUE(hostio::request_quit());
    hostio::Event event;
    ASSERT_TRUE(hostio::wait_event(event, 0ms));
    EXPECT_EQ(event.type, hostio::EventType::Quit);
    EXPECT_FALSE(hostio::wait_event(event, 0ms));
    hostio::close_quit_scope();
}

TEST(HostioQuitScope, SecondQuitOfTheEndedRunDoesNotReachTheNextRun) {
    // The loop took the first quit and left; the second one (or a late one) is still queued.
    hostio::open_quit_scope();
    EXPECT_TRUE(hostio::request_quit());
    EXPECT_TRUE(hostio::request_quit());
    hostio::Event event;
    ASSERT_TRUE(hostio::wait_event(event, 0ms));
    hostio::close_quit_scope();

    // A quit that arrives after the run ended has nothing to end.
    EXPECT_FALSE(hostio::request_quit());

    // The next run starts clean: its launch loop must not see any quit.
    hostio::open_quit_scope();
    hostio::clear_events();
    EXPECT_FALSE(hostio::wait_event(event, 0ms));
    hostio::close_quit_scope();
}

TEST(HostioQuitScope, QuitBeforeTheLaunchLoopStillEndsThisRun) {
    hostio::open_quit_scope();
    EXPECT_TRUE(hostio::request_quit());
    hostio::clear_events(); // what a launch does first
    hostio::Event event;
    ASSERT_TRUE(hostio::wait_event(event, 0ms));
    EXPECT_EQ(event.type, hostio::EventType::Quit);
    hostio::close_quit_scope();
}

TEST(HostioQuitScope, ClosingTheScopeDropsOtherQueuedEvents) {
    hostio::open_quit_scope();
    hostio::Event wake;
    wake.type = hostio::EventType::Wake;
    hostio::post(wake);
    hostio::close_quit_scope();
    EXPECT_EQ(drain(), 0u);
}
