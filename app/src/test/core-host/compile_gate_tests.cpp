#include <stdexcept>
#include <string>
#include <gtest/gtest.h>

#include <renderer/compile_gate.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

using Gate = renderer::CompileGate<int>;

namespace {
void wait_until(std::atomic<int> &counter, int expected) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (counter.load() != expected && std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();
}
} // namespace

TEST(CompileGate, FirstCallerOwnsThenResultIsShared) {
    Gate gate;
    int out = 0;
    EXPECT_FALSE(gate.try_get(out));
    EXPECT_EQ(gate.acquire().status, Gate::Status::Owner);
    gate.finish(42);
    const auto again = gate.acquire();
    EXPECT_EQ(again.status, Gate::Status::Ready);
    EXPECT_EQ(again.value, 42);
    EXPECT_TRUE(gate.try_get(out));
    EXPECT_EQ(out, 42);
}

TEST(CompileGate, WaitersReceiveTheOwnerResult) {
    Gate gate;
    ASSERT_EQ(gate.acquire().status, Gate::Status::Owner);

    std::atomic<int> arrived{ 0 }, ready{ 0 }, wrong{ 0 };
    std::vector<std::thread> waiters;
    for (int i = 0; i < 6; ++i) {
        waiters.emplace_back([&]() {
            ++arrived;
            const auto r = gate.acquire();
            if (r.status == Gate::Status::Ready && r.value == 7)
                ++ready;
            else
                ++wrong;
        });
    }
    wait_until(arrived, 6);
    // give the waiters time to block, they must not complete before finish()
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_EQ(ready.load(), 0);

    gate.finish(7);
    for (auto &t : waiters)
        t.join();
    EXPECT_EQ(ready.load(), 6);
    EXPECT_EQ(wrong.load(), 0);
}

TEST(CompileGate, PermanentFailureWakesWaitersAndLaterCallers) {
    Gate gate;
    ASSERT_EQ(gate.acquire().status, Gate::Status::Owner);

    std::atomic<int> arrived{ 0 }, failed{ 0 };
    std::vector<std::thread> waiters;
    for (int i = 0; i < 4; ++i) {
        waiters.emplace_back([&]() {
            ++arrived;
            if (gate.acquire().status == Gate::Status::Failed)
                ++failed;
        });
    }
    wait_until(arrived, 4);
    gate.fail(true);
    for (auto &t : waiters)
        t.join();
    EXPECT_EQ(failed.load(), 4);
    EXPECT_EQ(gate.acquire().status, Gate::Status::Failed);
}

TEST(CompileGate, TransientFailureLetsAWaiterRetry) {
    Gate gate;
    ASSERT_EQ(gate.acquire().status, Gate::Status::Owner);

    std::atomic<int> arrived{ 0 }, owners{ 0 }, ready{ 0 };
    std::vector<std::thread> waiters;
    for (int i = 0; i < 3; ++i) {
        waiters.emplace_back([&]() {
            ++arrived;
            const auto r = gate.acquire();
            if (r.status == Gate::Status::Owner) {
                ++owners;
                gate.finish(9);
            } else if (r.status == Gate::Status::Ready && r.value == 9) {
                ++ready;
            }
        });
    }
    wait_until(arrived, 3);
    gate.fail(false);
    for (auto &t : waiters)
        t.join();
    // exactly one waiter retried and compiled, the others got its result
    EXPECT_EQ(owners.load(), 1);
    EXPECT_EQ(ready.load(), 2);
}

TEST(CompileGate, OnWaitRunsOnlyWhenTheCallerBlocks) {
    Gate gate;
    std::atomic<int> waits{ 0 };
    const auto on_wait = [&](uint64_t owner) {
        EXPECT_EQ(owner, 11u);
        ++waits;
    };
    ASSERT_EQ(gate.acquire(11, on_wait).status, Gate::Status::Owner);
    EXPECT_EQ(waits.load(), 0);
    std::thread waiter([&] { EXPECT_EQ(gate.acquire(12, on_wait).value, 5); });
    wait_until(waits, 1);
    gate.finish(5);
    waiter.join();
    const int blocked = waits.load();
    EXPECT_GE(blocked, 1);
    EXPECT_EQ(gate.acquire(12, on_wait).value, 5);
    EXPECT_EQ(waits.load(), blocked);
}

TEST(CompileGate, AWaiterLearnsTheNewOwnerAfterATransientFailure) {
    Gate gate;
    std::atomic<uint64_t> seen{ 0 };
    std::atomic<int> blocked{ 0 }, retrying{ 0 };
    ASSERT_EQ(gate.acquire(1, [](uint64_t) {}).status, Gate::Status::Owner);
    std::atomic<bool> release{ false };
    std::vector<std::thread> waiters;
    for (uint64_t id : { 2, 3 }) {
        waiters.emplace_back([&, id] {
            const auto r = gate.acquire(id, [&](uint64_t owner) {
                seen = owner;
                ++blocked;
            });
            if (r.status == Gate::Status::Owner) {
                ++retrying;
                while (!release)
                    std::this_thread::yield();
                gate.finish(static_cast<int>(id));
            }
        });
    }
    wait_until(blocked, 2);
    EXPECT_EQ(seen.load(), 1u);
    gate.fail(false);
    wait_until(retrying, 1);
    wait_until(blocked, 3); // the other one goes back to waiting, now for the thread that retries
    const uint64_t owner = seen.load();
    EXPECT_TRUE(owner == 2 || owner == 3);
    release = true;
    for (auto &t : waiters)
        t.join();
    int value = 0;
    EXPECT_TRUE(gate.try_get(value));
    EXPECT_EQ(static_cast<uint64_t>(value), owner);
}

// The shaders of the last session are loaded by the render thread while the prewarm threads make pipelines with the same ones.
TEST(CompileGate, AShaderWantedByManyThreadsIsMadeOnce) {
    for (int round = 0; round < 200; round++) {
        renderer::CompileGate<int> gate;
        std::atomic<int> made{ 0 }, wrong{ 0 };
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; t++) {
            threads.emplace_back([&] {
                const auto acquired = gate.acquire();
                const int value = acquired.status == renderer::CompileGate<int>::Status::Owner
                    ? renderer::fill_gate(gate, [&] { return 41 + ++made; }, [](const std::exception &) {})
                    : acquired.value;
                wrong += value != 42;
            });
        }
        for (auto &t : threads)
            t.join();
        ASSERT_EQ(made, 1);
        ASSERT_EQ(wrong, 0);
    }
}

TEST(CompileGate, AFailedOrThrowingLoadNeverLocksTheOthersOut) {
    renderer::CompileGate<int> gate;
    ASSERT_EQ(gate.acquire().status, renderer::CompileGate<int>::Status::Owner);
    EXPECT_EQ(renderer::fill_gate(gate, [] { return 0; }, [](const std::exception &) {}), 0);
    ASSERT_EQ(gate.acquire().status, renderer::CompileGate<int>::Status::Owner) << "the next one tries again";
    std::string told;
    EXPECT_EQ(renderer::fill_gate(gate, []() -> int { throw std::runtime_error("no memory"); }, [&](const std::exception &e) { told = e.what(); }), 0);
    EXPECT_EQ(told, "no memory");
    ASSERT_EQ(gate.acquire().status, renderer::CompileGate<int>::Status::Owner);
    EXPECT_EQ(renderer::fill_gate(gate, [] { return 7; }, [](const std::exception &) {}), 7);
    EXPECT_EQ(gate.acquire().value, 7);
}
