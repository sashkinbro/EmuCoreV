// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// Host tests for the worker that picks the busiest threads for the ADPF hint session.
#include <renderer/android_adpf.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <stdexcept>
#include <thread>

using renderer::adpf::BusyThreadScan;
using Tids = std::vector<int32_t>;

namespace {
template <typename F>
bool scan_wait_until(F condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!condition()) {
        if (std::chrono::steady_clock::now() > deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

std::optional<Tids> take_result(BusyThreadScan &scan) {
    std::optional<Tids> result;
    scan_wait_until([&] { return (result = scan.Take()).has_value(); });
    return result;
}

// Thread 1 is the render thread; by the n-th read thread 2 has used 10 * n ticks, 3 has 50 * n and 4 has n.
struct FakeProc {
    std::atomic<int> reads{ 0 };
    BusyThreadScan::Ticks read() {
        const uint64_t n = reads.load() + 1;
        BusyThreadScan::Ticks ticks{ { 1, 100 * n }, { 2, 10 * n }, { 3, 50 * n }, { 4, n } };
        ++reads;
        return ticks;
    }
};
} // namespace

TEST(AdpfThreadScan, FirstRequestOnlyStoresTheTicks) {
    FakeProc proc;
    BusyThreadScan scan([&] { return proc.read(); });
    EXPECT_FALSE(scan.Take());
    scan.Request(1, 4, 10);
    ASSERT_TRUE(scan_wait_until([&] { return proc.reads == 1; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_FALSE(scan.Take());
    scan.Request(1, 4, 10);
    EXPECT_EQ(take_result(scan), (Tids{ 3, 2 }));
    EXPECT_FALSE(scan.Take()); // each result is handed out once
    EXPECT_EQ(proc.reads, 2); // and nothing runs without a request
}

TEST(AdpfThreadScan, RequestDoesNotWaitForTheReader) {
    std::promise<void> gate;
    std::shared_future<void> open = gate.get_future().share();
    const std::thread::id caller = std::this_thread::get_id();
    std::atomic<bool> on_caller{ false }, set_up{ false };
    BusyThreadScan scan(
        [&] {
            if (std::this_thread::get_id() == caller)
                on_caller = true;
            open.wait();
            return BusyThreadScan::Ticks{};
        },
        [&] { set_up = true; });
    scan.Request(1, 4, 10); // would hang here if it read on this thread
    EXPECT_FALSE(scan.Take());
    scan.Cancel();
    gate.set_value();
    EXPECT_TRUE(scan_wait_until([&] { return set_up.load(); }));
    EXPECT_FALSE(on_caller);
}

TEST(AdpfThreadScan, CancelDropsTheScanInProgressAndTheStoredTicks) {
    FakeProc proc;
    std::atomic<bool> hold{ false }, reading{ false };
    BusyThreadScan scan([&] {
        reading = true;
        while (hold)
            std::this_thread::yield();
        return proc.read();
    });
    scan.Request(1, 4, 10);
    ASSERT_TRUE(scan_wait_until([&] { return proc.reads == 1; }));
    hold = true;
    reading = false;
    scan.Request(1, 4, 10);
    ASSERT_TRUE(scan_wait_until([&] { return reading.load(); }));
    scan.Cancel();
    hold = false;
    ASSERT_TRUE(scan_wait_until([&] { return proc.reads == 2; }));
    // the next request starts over: ticks only, no result
    scan.Request(1, 4, 10);
    ASSERT_TRUE(scan_wait_until([&] { return proc.reads == 3; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_FALSE(scan.Take());
    scan.Request(1, 4, 10);
    EXPECT_EQ(take_result(scan), (Tids{ 3, 2 }));
}

TEST(AdpfThreadScan, FailedReadLeavesTheWorkerRunning) {
    FakeProc proc;
    std::atomic<bool> fail{ true };
    std::atomic<int> failures{ 0 };
    BusyThreadScan scan([&] {
        if (fail) {
            ++failures;
            throw std::runtime_error("read");
        }
        return proc.read();
    });
    scan.Request(1, 4, 10);
    ASSERT_TRUE(scan_wait_until([&] { return failures == 1; }));
    fail = false;
    scan.Request(1, 4, 10);
    EXPECT_EQ(take_result(scan), Tids{}); // nothing to compare with
    scan.Request(1, 4, 10);
    EXPECT_EQ(take_result(scan), (Tids{ 3, 2 }));
}

TEST(AdpfThreadScan, DestructorEndsAnIdleOrBusyWorker) {
    for (int i = 0; i < 200; ++i) {
        FakeProc proc;
        BusyThreadScan scan([&] { return proc.read(); });
        if (i % 4 != 0)
            scan.Request(1, 4, 10);
        if (i % 4 == 2)
            scan.Cancel();
    }
}

TEST(AdpfGpuBusyTime, OverlappingWorkCountsOnce) {
    renderer::adpf::GpuBusyTime gpu;
    gpu.Done(1000, 4000); // 3000
    gpu.Done(2000, 6000); // waited for the first one until 4000: 2000
    gpu.Done(9000, 9500); // the GPU slept from 6000 to 9000: 500
    EXPECT_EQ(gpu.Take(), 5500);
    EXPECT_EQ(gpu.Take(), 0);
    gpu.Done(9100, 9400); // nothing new
    gpu.Done(9200, 9600);
    EXPECT_EQ(gpu.Take(), 100);
}

TEST(AdpfGpuBusyTime, WaitingForTheDisplayIsNotWork) {
    renderer::adpf::GpuBusyTime gpu;
    gpu.Done(1000, 2000); // 1000
    gpu.DisplayReleased(16000); // the next work was handed over at 3000 and stood behind the picture on the screen
    gpu.Done(3000, 17500);
    EXPECT_EQ(gpu.Take(), 2500);
}

TEST(AdpfGpuBusyTime, APictureGivenBackEarlyChangesNothing) {
    renderer::adpf::GpuBusyTime gpu;
    gpu.Done(1000, 9000);
    gpu.DisplayReleased(5000); // while the work before was still running
    gpu.Done(8000, 12000);
    EXPECT_EQ(gpu.Take(), 11000);
}
