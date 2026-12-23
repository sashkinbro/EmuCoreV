// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <util/serial_worker.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <thread>
#include <vector>

TEST(SerialWorker, JobsRunInOrderOnAnotherThreadAndAllBeforeTheEnd) {
    std::vector<int> order;
    std::thread::id where;
    {
        SerialWorker worker;
        for (int i = 0; i < 100; i++)
            worker.post([&, i] { order.push_back(i); where = std::this_thread::get_id(); });
    }
    ASSERT_EQ(order.size(), 100u);
    for (int i = 0; i < 100; i++)
        EXPECT_EQ(order[i], i);
    EXPECT_NE(where, std::this_thread::get_id());
}

TEST(SerialWorker, PostingDoesNotWaitForASlowJob) {
    SerialWorker worker;
    std::promise<void> go;
    std::atomic<bool> ran{ false };
    worker.post([&, wait = go.get_future().share()] { wait.wait(); ran = true; });
    worker.post([] {});
    EXPECT_FALSE(ran);
    go.set_value();
    worker.finish();
    EXPECT_TRUE(ran);
}

// An audio port closes through the worker, and its last owner may be a job of the worker itself.
TEST(SerialWorker, AJobMayPostAndReleaseTheLastOwner) {
    const auto worker = std::make_shared<SerialWorker>();
    int released = 0;
    std::shared_ptr<int> port(new int(1), [worker, &released](int *p) { worker->post([p, &released] { delete p; released++; }); });
    worker->post([port] {});
    port.reset();
    worker->finish();
    EXPECT_EQ(released, 1);
}

TEST(SerialWorker, AfterTheEndJobsRunOnTheCaller) {
    SerialWorker unused;
    unused.finish();
    std::thread::id where;
    unused.post([&] { where = std::this_thread::get_id(); });
    EXPECT_EQ(where, std::this_thread::get_id());
}
