// B151: per-process state must not leak from one emulator session into the next one in the
// same host process (game A closed to the library, game B started; or an exec switch).
// Host tests for the header-only pieces of that teardown.

#include <cpu/owner_lock.h>
#include <io/async_io.h>
#include <kernel/clock_spin.h>
#include <kernel/process_clock_pause.h>
#include <ngs/param_lock.h>
#include <ngs/update_admission.h>
#include <power_battery.h>

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

using namespace std::chrono_literals;

namespace {

// KernelState::process_time_us() with an injectable clock.
uint64_t process_time(ProcessClockPause &pause, uint64_t now) {
    return now - pause.effective_start(now);
}

} // namespace

TEST(SessionLifecycle, ClockPausedAtStopFreezesNextProcessWithoutReset) {
    // Session A: menu pause at t=1000, then the game is quit from the menu (no unpause).
    ProcessClockPause pause;
    pause.set_paused(true, 1000);
    ASSERT_TRUE(pause.paused());

    // Session B without the reset: its clock is stuck (the B151 hang on the first image).
    pause.restore_start(5000, 6000);
    const uint64_t t1 = process_time(pause, 6000);
    const uint64_t t2 = process_time(pause, 9000);
    EXPECT_EQ(t1, t2) << "a stale pause_start freezes the next process clock";
}

TEST(SessionLifecycle, ClockResetStartsNextProcessRunning) {
    ProcessClockPause pause;
    pause.set_paused(true, 1000);

    pause.reset(5000);
    EXPECT_FALSE(pause.paused());
    EXPECT_EQ(process_time(pause, 6000), 1000u);
    EXPECT_EQ(process_time(pause, 9000), 4000u);

    // Pausing still works in the new process.
    pause.set_paused(true, 9000);
    EXPECT_EQ(process_time(pause, 12000), 4000u);
    pause.set_paused(false, 12000);
    EXPECT_EQ(process_time(pause, 13000), 5000u);
}

TEST(SessionLifecycle, ClockRestoreAndWarmupPreserveElapsedTime) {
    ProcessClockPause pause;
    pause.reset(7000);
    pause.set_paused(true, 9000);
    pause.restore_start(15500, 20000);
    EXPECT_EQ(process_time(pause, 23000), 4500u);
    pause.advance(1667);
    EXPECT_EQ(process_time(pause, 23000), 6167u);
    pause.set_paused(false, 24000);
    EXPECT_EQ(process_time(pause, 24000), 6167u);
    EXPECT_EQ(process_time(pause, 24500), 6667u);
}

TEST(SessionLifecycle, NgsParamLockHeldAtTeardownDoesNotBlockNextProcess) {
    ngs::system_param_lock_clear_all();
    int system_storage = 0; // the next process maps its system at the same host address
    const void *system = &system_storage;
    std::mutex m;
    std::condition_variable cv;
    {
        std::unique_lock lk(m);
        ngs::param_lock_acquire(ngs::system_param_lock(system), lk, cv, /*thread*/ 7, [] { return false; }, [] {});
    }
    // Session ends while thread 7 holds the lock (it is torn down, never unlocks).
    EXPECT_TRUE(ngs::system_param_lock(system).blocks(/*update thread*/ 3));

    ngs::system_param_lock_clear_all(); // ngs::deinit
    EXPECT_EQ(ngs::system_param_lock_entry_count(), 0u);
    EXPECT_FALSE(ngs::system_param_lock(system).blocks(3)) << "the next process's update would wait forever";

    // The update of the next process proceeds without blocking.
    std::unique_lock lk(m);
    bool blocked = false;
    ngs::param_lock_wait_for_update(ngs::system_param_lock(system), lk, cv, 3, [&] { blocked = true; });
    EXPECT_FALSE(blocked);
    ngs::system_param_lock_clear_all();
}

TEST(SessionLifecycle, OwnerLockReleasedByDestroyedOwnerFromAnotherThread) {
    OwnerLock lock;
    int cpu_a = 0, cpu_b = 0;
    std::thread guest([&] {
        ASSERT_TRUE(lock.acquire(&cpu_a, 1s));
        ASSERT_TRUE(lock.acquire(&cpu_a, 1s)); // recursive
        // thread exits while holding the lock (process exit tears it down)
    });
    guest.join();
    EXPECT_TRUE(lock.held());

    // The owner's CPU is destroyed on the teardown thread, not the thread that locked.
    lock.release_all(&cpu_a);
    EXPECT_FALSE(lock.held());

    // Next session: acquired at once, no timeout.
    const auto t0 = std::chrono::steady_clock::now();
    EXPECT_TRUE(lock.acquire(&cpu_b, 5s));
    EXPECT_LT(std::chrono::steady_clock::now() - t0, 1s);
    EXPECT_TRUE(lock.release(&cpu_b));
    EXPECT_FALSE(lock.held());
}

TEST(SessionLifecycle, OwnerLockSemantics) {
    OwnerLock lock;
    int a = 0, b = 0;
    EXPECT_FALSE(lock.release(&a)) << "unbalanced unlock is refused";
    ASSERT_TRUE(lock.acquire(&a, 1s));
    EXPECT_FALSE(lock.acquire(&b, 20ms)) << "another owner times out";
    EXPECT_FALSE(lock.release(&b));
    lock.release_all(&b); // not the owner: no effect
    EXPECT_TRUE(lock.held());

    std::thread waiter([&] { EXPECT_TRUE(lock.acquire(&b, 5s)); lock.release(&b); });
    std::this_thread::sleep_for(20ms);
    EXPECT_TRUE(lock.release(&a));
    waiter.join();
    EXPECT_FALSE(lock.held());
}

TEST(SessionLifecycle, PowerCallbackRegistryIsPerProcess) {
    power_battery::CallbackRegistry registry;
    registry.bind_process(0);
    EXPECT_EQ(registry.add(5), power_battery::CallbackRegistry::Ok);
    EXPECT_EQ(registry.add(5), power_battery::CallbackRegistry::AlreadyRegistered);

    // Next guest process (kernel process epoch advanced), UIDs restart: same id registers again.
    registry.bind_process(1);
    EXPECT_EQ(registry.size(), 0u);
    EXPECT_EQ(registry.add(5), power_battery::CallbackRegistry::Ok);
    registry.bind_process(1); // same process: kept
    EXPECT_TRUE(registry.contains(5));
}

// Two guest processes back to back on the same IOState: fd numbers restart (io_deinit resets
// next_fd), so an async result game A never collected sits on game B's first fds.
TEST(SessionLifecycle, AsyncIoResultOfPreviousProcessReachesNextProcessWithoutClear) {
    async_io::AsyncOpTable table;
    // Game A: async read on fd 3 still parked when the game is closed.
    table.push(3, 0x20000);

    // Game B (no teardown clear): opens fd 3, submits a 16-byte async read, collects it.
    table.push(3, 16);
    int64_t res = 0;
    ASSERT_TRUE(table.pop(3, res));
    EXPECT_EQ(res, 0x20000) << "game B receives game A's stale result";
}

TEST(SessionLifecycle, AsyncIoTeardownClearStartsNextProcessClean) {
    async_io::AsyncOpTable table;
    async_io::PriorityTable priorities;
    table.push(3, 0x20000);
    table.push(3, 0);
    table.push(7, -1);
    priorities.set(3, 5);
    priorities.set_process_default(9);
    priorities.set_thread_default(4);

    EXPECT_EQ(table.clear(), 3u); // io_deinit
    priorities.clear();

    int64_t res = 0;
    EXPECT_FALSE(table.pop(3, res));
    EXPECT_EQ(table.pending(7), 0u);
    table.push(3, 16);
    ASSERT_TRUE(table.pop(3, res));
    EXPECT_EQ(res, 16);
    EXPECT_EQ(priorities.get(3), async_io::DEFAULT_PRIORITY);
    EXPECT_EQ(priorities.process_default(), async_io::DEFAULT_PRIORITY);
    EXPECT_EQ(priorities.thread_default(), async_io::DEFAULT_PRIORITY);
    EXPECT_EQ(table.clear(), 0u);
}

TEST(SessionLifecycle, NgsUpdateLeaseLeakedByPreviousProcessIsDropped) {
    ngs::UpdateAdmission admission;
    // Game A: a guest thread torn down inside sceNgsSystemUpdate / a rack release wait never
    // returns its leases (simulated by leaking them).
    auto *update = new ngs::UpdateAdmission::UpdateLease(admission.try_enter_update());
    auto *wait = new ngs::UpdateAdmission::WaitLease(admission.track_wait(ngs::UpdateAdmission::WaitKind::RackRelease));
    ASSERT_TRUE(*update);
    EXPECT_EQ(admission.active_update_count(), 1u);

    // Without the reset the next process's save cannot drain.
    {
        ngs::UpdateAdmission::SnapshotLease lease;
        EXPECT_EQ(admission.close_and_drain(20ms, lease), ngs::UpdateAdmission::DrainStatus::timed_out);
    }

    EXPECT_EQ(admission.reset_for_new_process(), 2u); // ngs::deinit
    EXPECT_EQ(admission.active_update_count(), 0u);
    EXPECT_EQ(admission.active_wait_count(ngs::UpdateAdmission::WaitKind::RackRelease), 0u);
    {
        ngs::UpdateAdmission::SnapshotLease lease;
        EXPECT_EQ(admission.close_and_drain(1s, lease), ngs::UpdateAdmission::DrainStatus::drained);
    }
    // Updates are admitted again after the snapshot lease is gone.
    EXPECT_TRUE(admission.try_enter_update());

    // A stale lease released after the reset neither underflows nor blocks.
    delete wait;
    delete update;
    EXPECT_EQ(admission.active_update_count(), 0u);
    EXPECT_EQ(admission.active_wait_count(ngs::UpdateAdmission::WaitKind::RackRelease), 0u);
}

// A thread that only waits for a moment sleeps between its questions; one that works while it watches the clock never does
TEST(ClockSpin, OnlyAThreadThatDoesNothingElseSleeps) {
    ClockSpin waiting;
    uint64_t now = 1000000;
    int slept = 0;
    for (int call = 0; call < 20000; call++) {
        now += call % 8 == 0; // eight questions in a microsecond
        if (waiting.asked(now)) {
            slept++;
            now += 60;
            waiting.slept(now);
        }
    }
    EXPECT_GT(slept, 1000);

    // Behind a sleep the core is cold: a few slow questions do not make it start from the beginning, which would be 512 questions per sleep
    ClockSpin cold;
    int questions = 0;
    slept = 0;
    for (int since = 0; questions < 20000; questions++) {
        now += since < 4 ? 5 : since % 4 == 0;
        since++;
        if (cold.asked(now)) {
            slept++;
            now += 110;
            cold.slept(now);
            since = 0;
        }
    }
    EXPECT_GT(slept, 800);
    // work behind the wait: the next question comes late, and it takes the whole way to be held again
    now += 40;
    EXPECT_FALSE(cold.asked(now));
    for (int call = 0; call < 500; call++)
        EXPECT_FALSE(cold.asked(now));

    ClockSpin working;
    for (int call = 0; call < 20000; call++) {
        now += 2;
        EXPECT_FALSE(working.asked(now));
    }
    ClockSpin timing_small_steps; // two questions around each piece of work
    for (int call = 0; call < 20000; call++) {
        now += call % 2 ? 0 : 5;
        EXPECT_FALSE(timing_small_steps.asked(now));
    }
}
