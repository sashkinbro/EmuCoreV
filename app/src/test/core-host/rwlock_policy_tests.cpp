// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

// The reader-writer lock step by step as a real console answered it.

#include <gtest/gtest.h>

#include <kernel/rwlock_policy.h>

#include <algorithm>
#include <vector>

namespace {
using A = RWLockAnswer;

struct Sim {
    RWLockCore<int> core;
    bool recursive_attr = false;
    struct Waiter {
        int thread;
        bool is_write;
    };
    std::vector<Waiter> queue;
    std::vector<int> woken;

    void serve() {
        RWLockCore<int>::Pass pass;
        std::erase_if(queue, [&](const Waiter &waiter) {
            const bool served = core.serve(pass, waiter.thread, waiter.is_write);
            if (served)
                woken.push_back(waiter.thread);
            return served;
        });
    }
    A lock(int thread, bool is_write, bool waits = true) {
        const bool writer_waits = std::ranges::any_of(queue, &Waiter::is_write);
        const A answer = core.lock_as(thread, is_write, recursive_attr, writer_waits);
        if (answer == A::Wait && waits)
            queue.push_back({ thread, is_write });
        return answer;
    }
    A read(int thread, bool waits = true) { return lock(thread, false, waits); }
    A write(int thread, bool waits = true) { return lock(thread, true, waits); }
    A unlock(int thread, bool is_write) {
        const A answer = core.unlock_as(thread, is_write);
        if (answer == A::Done)
            serve();
        return answer;
    }
    A unread(int thread) { return unlock(thread, false); }
    A unwrite(int thread) { return unlock(thread, true); }
    void give_up(int thread) {
        std::erase_if(queue, [&](const Waiter &waiter) { return waiter.thread == thread; });
        serve();
    }
    bool is_woken(int thread) const { return std::ranges::find(woken, thread) != woken.end(); }
};

TEST(RWLock, OneThreadReadsAndWrites) {
    for (const bool recursive : { false, true }) {
        Sim s{ .recursive_attr = recursive };
        EXPECT_EQ(s.unread(1), A::NoReader);
        EXPECT_EQ(s.unwrite(1), A::NotTheWriter);
        EXPECT_EQ(s.read(1), A::Done);
        EXPECT_EQ(s.read(1), A::Done);
        EXPECT_EQ(s.write(1, false), A::Wait); // it waits for its own reads, also with the attribute
        EXPECT_EQ(s.unwrite(1), A::NotTheWriter);
        EXPECT_EQ(s.unread(1), A::Done);
        EXPECT_EQ(s.unread(1), A::Done);
        EXPECT_EQ(s.unread(1), A::NoReader);
        EXPECT_EQ(s.write(1), A::Done);
        EXPECT_EQ(s.write(1), recursive ? A::Done : A::WriteAgain);
        EXPECT_EQ(s.read(1), A::ReadInWrite);
        EXPECT_EQ(s.unread(1), A::ReadBackInWrite);
        if (recursive)
            EXPECT_EQ(s.unwrite(1), A::Done);
        EXPECT_EQ(s.core.state(), RWLockState::WriteLocked);
        EXPECT_EQ(s.unwrite(1), A::Done);
        EXPECT_EQ(s.unwrite(1), A::NotTheWriter);
        EXPECT_EQ(s.core.state(), RWLockState::Unlocked);
    }
}

TEST(RWLock, AnotherThreadWhileItIsWritten) {
    Sim s;
    EXPECT_EQ(s.write(1), A::Done);
    EXPECT_EQ(s.read(2, false), A::Wait);
    EXPECT_EQ(s.write(2, false), A::Wait);
    EXPECT_EQ(s.unread(2), A::ReadBackInWrite);
    EXPECT_EQ(s.unwrite(2), A::NotTheWriter);
}

TEST(RWLock, ReadersHaveNoNames) {
    Sim s;
    EXPECT_EQ(s.read(1), A::Done);
    EXPECT_EQ(s.read(2), A::Done);
    EXPECT_EQ(s.unread(2), A::Done);
    EXPECT_EQ(s.unread(2), A::Done); // gives back what thread 1 took
    EXPECT_EQ(s.unread(1), A::NoReader);
}

TEST(RWLock, AWaitingWriterHoldsBackEveryReader) {
    for (const bool recursive : { false, true }) {
        Sim s{ .recursive_attr = recursive };
        EXPECT_EQ(s.read(1), A::Done);
        EXPECT_EQ(s.write(2), A::Wait);
        EXPECT_EQ(s.read(3), A::Wait);
        EXPECT_EQ(s.read(1, false), A::Wait); // also the one that reads already
        EXPECT_EQ(s.unread(1), A::Done);
        EXPECT_TRUE(s.is_woken(2));
        EXPECT_FALSE(s.is_woken(3));
        EXPECT_EQ(s.unwrite(2), A::Done);
        EXPECT_TRUE(s.is_woken(3));
    }
}

TEST(RWLock, AWriterThatGivesUpLetsTheReadersGoOn) {
    Sim s;
    EXPECT_EQ(s.read(1), A::Done);
    EXPECT_EQ(s.write(2), A::Wait);
    EXPECT_EQ(s.read(3), A::Wait);
    s.give_up(2);
    EXPECT_TRUE(s.is_woken(3));
    EXPECT_EQ(s.core.readers, 2);
}

// Tearaway (PCSA00144), "Resource Loading": the writer reads while others wait
TEST(RWLock, TheQueueIsServedInItsOrder) {
    Sim s;
    EXPECT_EQ(s.write(148), A::Done);
    EXPECT_EQ(s.read(8), A::Wait);
    EXPECT_EQ(s.read(145), A::Wait);
    EXPECT_EQ(s.write(149), A::Wait);
    EXPECT_EQ(s.read(148), A::ReadInWrite);
    EXPECT_EQ(s.unread(148), A::ReadBackInWrite);
    EXPECT_TRUE(s.woken.empty());
    EXPECT_EQ(s.unwrite(148), A::Done);
    EXPECT_EQ(s.woken, (std::vector<int>{ 8, 145 }));
    EXPECT_EQ(s.unread(8), A::Done);
    EXPECT_FALSE(s.is_woken(149));
    EXPECT_EQ(s.unread(145), A::Done);
    EXPECT_TRUE(s.is_woken(149));
    EXPECT_EQ(s.core.state(), RWLockState::WriteLocked);
}

TEST(RWLock, CountsInTheSaveState) {
    EXPECT_EQ(rwlock_loaded_writes(rwlock_saved_writes(2), RWLockState::WriteLocked), 2);
    EXPECT_EQ(rwlock_loaded_writes(3, RWLockState::WriteLocked), 3); // the oldest states
    EXPECT_EQ(rwlock_loaded_writes(3, RWLockState::ReadLocked), 0);
}

} // namespace
