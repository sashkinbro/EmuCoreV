// Host regression tests for the production wait queue; no emulator or device required.
#include <kernel/thread/wait.h>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <cassert>
#include <iostream>

// The queue only depends on this boundary of ThreadState. Simulate its wake transport,
// while exercising the production queue and deadline/result helpers directly.
struct ThreadState {
    int priority = 100;
    std::mutex mutex;
    std::condition_variable cv;
    bool pending = false;
    bool exiting = false;
    std::function<void()> on_wait;
    WaitResult wait(WaitTarget, Deadline deadline, bool) {
        if (on_wait) on_wait();
        std::unique_lock lock(mutex);
        if (!cv.wait_until(lock, deadline, [&] { return pending || exiting; }))
            return SCE_KERNEL_ERROR_WAIT_TIMEOUT;
        if (exiting) return std::unexpected{ThreadExiting{}};
        pending = false;
        return SCE_KERNEL_OK;
    }
    void wake(bool = false, bool = false) { std::lock_guard lock(mutex); pending = true; cv.notify_all(); }
};
#include <kernel/thread/wait_queue.h>
std::shared_ptr<void> take_restored_wait_node(const ThreadStatePtr &, WaitTarget) { return {}; }
std::shared_ptr<WaitContinuation> get_wait_continuation(const ThreadStatePtr &) { return {}; }
using namespace std::chrono_literals;

int main() {
    auto thread = std::make_shared<ThreadState>();
    std::mutex mutex;
    std::unique_lock lock(mutex);
    WaitQueue<int> queue;
    auto result = queue.wait(lock, thread, {}, 7, std::chrono::steady_clock::now()+2ms, false);
    assert(result && *result == SCE_KERNEL_ERROR_WAIT_TIMEOUT);
    assert(queue.empty());
    // a short time is as long as the shortest sleep of a console, none at all is none, and what is left counts from what was asked for
    const auto took = [&](SceUInt32 &time) {
        const Deadline deadline = deadline_from(&time), begin = std::chrono::steady_clock::now();
        const auto r = queue.wait(lock, thread, {}, 7, deadline, false);
        writeback_timeout(&time, deadline);
        assert(r && queue.empty());
        return std::pair{*r, std::chrono::steady_clock::now() - begin};
    };
    for (const SceUInt32 asked : {60u, 100u, 200u}) {
        bool as_long_as_a_sleep = false; // (a time that is over before the wait begins is none, and the PC may do something else meanwhile)
        for (int i = 0; i < 50 && !as_long_as_a_sleep; i++) {
            SceUInt32 time = asked;
            const auto [r, spent] = took(time);
            assert(r == SCE_KERNEL_ERROR_WAIT_TIMEOUT && time == 0);
            as_long_as_a_sleep = spent >= 200us;
        }
        assert(as_long_as_a_sleep);
    }
    assert(expiry_of(Deadline{}) == Deadline{});
    assert(expiry_of(Deadline::max()) == Deadline::max());
    const Deadline now = std::chrono::steady_clock::now();
    assert(expiry_of(now) == now && expiry_of(now + 1h) == now + 1h);
    const Deadline soon = std::chrono::steady_clock::now() + 100us, until = expiry_of(soon);
    assert(until == soon || until - soon >= 100us);
    {
        SceUInt32 time = 900000;
        thread->pending = true; // woken at once
        thread->on_wait = [&] { std::lock_guard guard(mutex); if (queue.front()) queue.wake(*queue.front()); };
        const auto [r, spent] = took(time);
        assert(r == SCE_KERNEL_OK && time > 700000 && time <= 900000);
        thread->on_wait = {};
        thread->pending = false;
    }
    thread->exiting = true;
    result = queue.wait(lock, thread, {}, 7, Deadline::max(), false);
    assert(!result && queue.empty());
    thread->exiting = false;
    thread->on_wait = [&] {
        std::lock_guard guard(mutex);
        assert(queue.front()->entry == 7);
        queue.wake(*queue.front(), SCE_KERNEL_ERROR_WAIT_CANCEL);
    };
    result = queue.wait(lock, thread, {}, 7, Deadline::max(), false);
    assert(result && *result == SCE_KERNEL_ERROR_WAIT_CANCEL && queue.empty());
    thread->on_wait = {};
    WaitQueue<int> ordered(SCE_KERNEL_ATTR_TH_PRIO);
    auto high = std::make_shared<ThreadState>(); high->priority = 70;
    WaitQueue<int>::Waiter low{.thread=thread, .priority=100, .entry=1};
    WaitQueue<int>::Waiter first{.thread=high, .priority=70, .entry=2};
    WaitQueue<int>::Waiter second{.thread=high, .priority=70, .entry=3};
    ordered.push(low); ordered.push(first); ordered.push(second);
    assert(ordered.front()->entry == 2); ordered.wake(*ordered.front());
    assert(ordered.front()->entry == 3); ordered.wake(*ordered.front());
    assert(ordered.front()->entry == 1); ordered.wake(*ordered.front());
    assert(ordered.empty());
    std::cout << "WaitQueue timeout, exiting cleanup, handover and priority/FIFO tests passed\n";
}
