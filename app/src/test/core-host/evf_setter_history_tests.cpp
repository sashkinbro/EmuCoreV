// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// The event flag setter history and its per-thread fast path.
#include <kernel/evf_setter_history.h>

#include <gtest/gtest.h>

#include <thread>
#include <vector>

TEST(EvfSetterHistory, RecordsEverySetterOncePerFlag) {
    EventFlagSetterHistory history;
    history.record(5, 10);
    history.record(5, 10);
    history.record(5, 11);
    history.record(6, 10);
    const auto map = history.snapshot();
    ASSERT_EQ(map.size(), 2u);
    EXPECT_EQ(map.at(5), (std::set<int32_t>{ 10, 11 }));
    EXPECT_EQ(map.at(6), (std::set<int32_t>{ 10 }));
}

TEST(EvfSetterHistory, NonPositiveThreadsAreIgnored) {
    EventFlagSetterHistory history;
    history.record(5, 0);
    history.record(5, -3);
    EXPECT_TRUE(history.snapshot().empty());
}

TEST(EvfSetterHistory, ClearForgetsPairsTheFastPathRemembered) {
    EventFlagSetterHistory history;
    history.record(5, 10);
    history.clear();
    EXPECT_TRUE(history.snapshot().empty());
    history.record(5, 10); // the same pair again right after the clear must be recorded again
    EXPECT_EQ(history.snapshot().at(5), (std::set<int32_t>{ 10 }));
}

TEST(EvfSetterHistory, FastPathListIsPerHistoryInstance) {
    EventFlagSetterHistory first;
    EventFlagSetterHistory second;
    first.record(5, 10);
    second.record(5, 10); // not skipped because the first one saw it
    EXPECT_EQ(second.snapshot().at(5), (std::set<int32_t>{ 10 }));
}

TEST(EvfSetterHistory, MoreThanTheRememberedPairsStillRecordsAll) {
    EventFlagSetterHistory history;
    for (int32_t evf = 1; evf <= 20; evf++)
        history.record(evf, 7);
    for (int32_t evf = 1; evf <= 20; evf++)
        history.record(evf, 7);
    const auto map = history.snapshot();
    EXPECT_EQ(map.size(), 20u);
}

TEST(EvfSetterHistory, ThreadsRecordConcurrently) {
    EventFlagSetterHistory history;
    std::vector<std::thread> threads;
    for (int32_t t = 1; t <= 4; t++)
        threads.emplace_back([&history, t] {
            for (int i = 0; i < 1000; i++)
                history.record(100 + (i % 3), t);
        });
    for (auto &t : threads)
        t.join();
    const auto map = history.snapshot();
    ASSERT_EQ(map.size(), 3u);
    for (const auto &[evf, setters] : map)
        EXPECT_EQ(setters.size(), 4u);
}
