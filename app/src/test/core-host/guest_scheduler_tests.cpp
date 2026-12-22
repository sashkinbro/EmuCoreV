// Guest thread scheduler (kernel/guest_scheduler.h): the production model, driven by host threads.

#include <kernel/guest_scheduler.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

using namespace guest_sched;

namespace {

struct FakeCpu {
    std::atomic<int> stops{ 0 };
};

void fake_stop(void *cpu) {
    static_cast<FakeCpu *>(cpu)->stops.fetch_add(1);
}

bool wait_until(const std::function<bool()> &predicate) {
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (Clock::now() < deadline) {
        if (predicate())
            return true;
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return predicate();
}

Timing no_min_slice() {
    Timing t;
    t.min_slice = std::chrono::microseconds(0);
    return t;
}

// Every user core held by an idle "holder" so later arrivals have to queue.
struct FullMachine {
    Scheduler &sched;
    std::array<FakeCpu, USER_CORES> cpus;
    std::array<int, USER_CORES> core{};
    explicit FullMachine(Scheduler &s, int priority = 100)
        : sched(s) {
        for (int i = 0; i < USER_CORES; i++)
            core[i] = sched.acquire(&cpus[i], priority, ALL_USER_CORES, Requeue::Back);
    }
};

// Queues a waiter on its own thread and records the order cores are handed out.
struct Recorder {
    std::mutex mutex;
    std::vector<int> order;
    std::vector<std::thread> threads;
    std::vector<std::unique_ptr<FakeCpu>> cpus;

    void queue(Scheduler &sched, int tag, int priority, uint32_t cores = ALL_USER_CORES, Requeue where = Requeue::Back) {
        const int before = sched.waiting();
        cpus.push_back(std::make_unique<FakeCpu>());
        FakeCpu *cpu = cpus.back().get();
        threads.emplace_back([&sched, this, tag, priority, cores, where, cpu] {
            const int core = sched.acquire(cpu, priority, cores, where);
            {
                const std::lock_guard<std::mutex> lock(mutex);
                order.push_back(tag);
            }
            sched.release(core);
        });
        // queue strictly one after the other: FIFO order is the arrival order
        ASSERT_TRUE(wait_until([&] { return sched.waiting() == before + 1; }));
    }

    void join() {
        for (auto &t : threads)
            t.join();
    }
};

} // namespace

TEST(GuestScheduler, AffinityMaskMapsToUserCores) {
    EXPECT_EQ(user_cores_of(0), 0x7u);       // SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT
    EXPECT_EQ(user_cores_of(0x10000), 0x1u); // SCE_KERNEL_CPU_MASK_USER_0
    EXPECT_EQ(user_cores_of(0x40000), 0x4u); // SCE_KERNEL_CPU_MASK_USER_2
    EXPECT_EQ(user_cores_of(0x70000), 0x7u); // SCE_KERNEL_CPU_MASK_USER_ALL
    EXPECT_EQ(user_cores_of(0x80000), 0x0u); // system core only: not scheduled here
}

TEST(GuestScheduler, ThreeCoresRunInParallel) {
    Scheduler sched(fake_stop);
    FullMachine machine(sched);
    EXPECT_EQ(sched.running(), 3);
    EXPECT_EQ(sched.waiting(), 0);
    for (int i = 0; i < USER_CORES; i++)
        sched.release(machine.core[i]);
    EXPECT_EQ(sched.running(), 0);
}

TEST(GuestScheduler, FreedCoreGoesToHighestPriorityThenFifo) {
    Scheduler sched(fake_stop);
    FullMachine machine(sched, 10);
    Recorder rec;
    rec.queue(sched, 1, 120);
    rec.queue(sched, 2, 64);
    rec.queue(sched, 3, 120);
    rec.queue(sched, 4, 64);
    rec.queue(sched, 5, 191);
    // one core: the waiters run one after the other, in scheduling order
    sched.release(machine.core[0]);
    rec.join();
    EXPECT_EQ(rec.order, (std::vector<int>{ 2, 4, 1, 3, 5 }));
    sched.release(machine.core[1]);
    sched.release(machine.core[2]);
}

TEST(GuestScheduler, PreemptedThreadKeepsItsPlaceAheadOfLaterArrivals) {
    Scheduler sched(fake_stop, no_min_slice());
    FullMachine machine(sched, 100);
    // a higher-priority thread wakes up: exactly one holder is asked to stop
    FakeCpu high;
    std::atomic<int> high_core{ -1 };
    std::thread waker([&] { high_core = sched.acquire(&high, 50, ALL_USER_CORES, Requeue::Back); });
    ASSERT_TRUE(wait_until([&] { return machine.cpus[0].stops + machine.cpus[1].stops + machine.cpus[2].stops > 0; }));
    int victim = -1;
    for (int i = 0; i < USER_CORES; i++)
        if (machine.cpus[i].stops > 0)
            victim = victim < 0 ? i : 99;
    ASSERT_GE(victim, 0);
    ASSERT_NE(victim, 99) << "one waiter preempted more than one holder";

    // the victim notices at its next yield point that it is outranked, and goes to the front
    Requeue where = Requeue::Back;
    const auto now = Clock::now();
    ASSERT_TRUE(sched.should_yield(machine.core[victim], 100, now, now, where));
    EXPECT_EQ(where, Requeue::Front);
    // a holder on another core is not outranked by anybody once the waiter got its core
    sched.release(machine.core[victim]);
    waker.join();
    EXPECT_EQ(high_core.load(), machine.core[victim]);

    Recorder rec;
    rec.queue(sched, 1, 100); // became ready after the preemption
    rec.queue(sched, 0, 100, ALL_USER_CORES, Requeue::Front); // the preempted thread re-enters
    sched.release(high_core);
    ASSERT_TRUE(wait_until([&] { return sched.waiting() == 0; }));
    rec.join();
    EXPECT_EQ(rec.order, (std::vector<int>{ 0, 1 }));
    for (int i = 0; i < USER_CORES; i++)
        if (i != victim)
            sched.release(machine.core[i]);
}

TEST(GuestScheduler, LowerPriorityWaiterNeverPreempts) {
    Scheduler sched(fake_stop, no_min_slice());
    FullMachine machine(sched, 64);
    Recorder rec;
    rec.queue(sched, 1, 160);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    for (const FakeCpu &cpu : machine.cpus)
        EXPECT_EQ(cpu.stops.load(), 0);
    Requeue where = Requeue::Back;
    const auto start = Clock::now() - std::chrono::seconds(1);
    EXPECT_FALSE(sched.should_yield(machine.core[0], 64, start, Clock::now(), where));
    sched.release(machine.core[0]);
    rec.join();
    sched.release(machine.core[1]);
    sched.release(machine.core[2]);
}

TEST(GuestScheduler, EqualPriorityRotatesOnlyAfterTheTimeslice) {
    Timing timing;
    Scheduler sched(fake_stop, timing);
    FullMachine machine(sched, 100);
    Recorder rec;
    rec.queue(sched, 1, 100);
    Requeue where = Requeue::Front;
    const auto start = Clock::now();
    EXPECT_FALSE(sched.should_yield(machine.core[0], 100, start, start, where));
    EXPECT_FALSE(sched.may_have_to_yield(machine.core[0], 100, Clock::now() + std::chrono::seconds(1)));
    EXPECT_TRUE(sched.may_have_to_yield(machine.core[0], 100, start - timing.timeslice));
    EXPECT_TRUE(sched.should_yield(machine.core[0], 100, start, start + timing.timeslice, where));
    EXPECT_EQ(where, Requeue::Back);
    // equal priority never preempts
    for (const FakeCpu &cpu : machine.cpus)
        EXPECT_EQ(cpu.stops.load(), 0);
    sched.release(machine.core[0]);
    rec.join();
    sched.release(machine.core[1]);
    sched.release(machine.core[2]);
}

TEST(GuestScheduler, AffinityRestrictsCoresAndPreemption) {
    Scheduler sched(fake_stop, no_min_slice());
    FullMachine machine(sched, 100);
    // a thread pinned to core 2 only competes for core 2
    Recorder rec;
    rec.queue(sched, 1, 50, 1u << 2);
    ASSERT_TRUE(wait_until([&] { return machine.cpus[2].stops > 0; }));
    EXPECT_EQ(machine.cpus[0].stops.load(), 0);
    EXPECT_EQ(machine.cpus[1].stops.load(), 0);
    Requeue where = Requeue::Back;
    const auto now = Clock::now();
    EXPECT_FALSE(sched.should_yield(machine.core[0], 100, now, now, where));
    // the holders of the other cores do not even look at the queue
    EXPECT_FALSE(sched.may_have_to_yield(machine.core[0], 100, now - std::chrono::seconds(1)));
    EXPECT_FALSE(sched.may_have_to_yield(machine.core[1], 100, now - std::chrono::seconds(1)));
    EXPECT_TRUE(sched.may_have_to_yield(machine.core[2], 100, now));
    // freeing another core does not let it run
    sched.release(machine.core[0]);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_EQ(sched.waiting(), 1);
    // a default-affinity thread takes the free core
    FakeCpu other;
    const int other_core = sched.acquire(&other, 150, ALL_USER_CORES, Requeue::Back);
    EXPECT_EQ(other_core, 0);
    sched.release(machine.core[2]);
    rec.join();
    sched.release(other_core);
    sched.release(machine.core[1]);
}

TEST(GuestScheduler, ResetAndForgetFreeCores) {
    Scheduler sched(fake_stop);
    FullMachine machine(sched, 100);
    const auto info = sched.forget(&machine.cpus[1]);
    EXPECT_TRUE(info.found);
    EXPECT_EQ(info.priority, 100);
    EXPECT_FALSE(sched.forget(&machine.cpus[1]).found);
    EXPECT_EQ(sched.running(), 2);
    EXPECT_EQ(sched.reset(), 2);
    EXPECT_EQ(sched.running(), 0);
}

namespace {
Timing host_work_grace(std::chrono::microseconds grace) {
    Timing t;
    t.host_work_grace = grace;
    return t;
}
} // namespace

TEST(GuestScheduler, ThreadBlockedInHostWorkLosesItsCoreToAReadyThread) {
    Scheduler sched(fake_stop, host_work_grace(std::chrono::microseconds(100)));
    FullMachine machine(sched, 64);
    sched.begin_host_work(machine.core[1], &machine.cpus[1]);
    // lower priority than every holder: only the core of the blocked thread is available to it
    FakeCpu other;
    const int core = sched.acquire(&other, 160, ALL_USER_CORES, Requeue::Back);
    EXPECT_EQ(core, machine.core[1]);
    EXPECT_EQ(sched.running(), 3);
    for (const FakeCpu &cpu : machine.cpus)
        EXPECT_EQ(cpu.stops.load(), 0);

    // the I/O ends: the thread learns that the core is gone, and cannot free the new owner's core
    EXPECT_FALSE(sched.end_host_work(core, &machine.cpus[1]));
    sched.release(core, &machine.cpus[1]);
    EXPECT_EQ(sched.holder(core), &other);
    // the new owner is not in host work: nobody takes the core from it
    Recorder rec;
    rec.queue(sched, 1, 160);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_EQ(sched.waiting(), 1);
    sched.release(core, &other);
    rec.join();
    sched.release(machine.core[0]);
    sched.release(machine.core[2]);
}

TEST(GuestScheduler, ShortHostWorkKeepsTheCore) {
    Scheduler sched(fake_stop, host_work_grace(std::chrono::seconds(60)));
    FullMachine machine(sched, 100);
    Recorder rec;
    rec.queue(sched, 1, 100);
    for (int i = 0; i < 20; i++) {
        sched.begin_host_work(machine.core[0], &machine.cpus[0]);
        std::this_thread::sleep_for(std::chrono::microseconds(200)); // the waiter rechecks meanwhile
        ASSERT_TRUE(sched.end_host_work(machine.core[0], &machine.cpus[0]));
    }
    EXPECT_EQ(sched.holder(machine.core[0]), &machine.cpus[0]);
    EXPECT_EQ(sched.waiting(), 1);
    for (int i = 0; i < USER_CORES; i++)
        sched.release(machine.core[i], &machine.cpus[i]);
    rec.join();
}

TEST(GuestScheduler, FinishedHostWorkIsNotTakenOver) {
    Scheduler sched(fake_stop, host_work_grace(std::chrono::microseconds(0)));
    FullMachine machine(sched, 100);
    sched.begin_host_work(machine.core[0], &machine.cpus[0]);
    EXPECT_TRUE(sched.end_host_work(machine.core[0], &machine.cpus[0]));
    Recorder rec;
    rec.queue(sched, 1, 160);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_EQ(sched.waiting(), 1);
    for (int i = 0; i < USER_CORES; i++)
        sched.release(machine.core[i], &machine.cpus[i]);
    rec.join();
}

TEST(GuestScheduler, HostWorkCoreGoesToTheBestReadyThreadAndRespectsAffinity) {
    Scheduler sched(fake_stop, host_work_grace(std::chrono::milliseconds(20)));
    FullMachine machine(sched, 10);
    Recorder rec;
    rec.queue(sched, 1, 160);
    rec.queue(sched, 2, 120);
    rec.queue(sched, 3, 64, 1u << 2); // the most important one, but not allowed on core 0
    ASSERT_EQ(machine.core[0], 0);
    sched.begin_host_work(0, &machine.cpus[0]);
    ASSERT_TRUE(wait_until([&] {
        const std::lock_guard<std::mutex> lock(rec.mutex);
        return rec.order.size() == 2;
    }));
    EXPECT_FALSE(sched.end_host_work(0, &machine.cpus[0]));
    sched.release(machine.core[1], &machine.cpus[1]);
    sched.release(machine.core[2], &machine.cpus[2]);
    rec.join();
    EXPECT_EQ(rec.order, (std::vector<int>{ 2, 1, 3 }));
}

TEST(GuestScheduler, OneReadyThreadTakesOnlyOneHostWorkCore) {
    Scheduler sched(fake_stop, host_work_grace(std::chrono::microseconds(0)));
    FullMachine machine(sched, 100);
    for (int i = 0; i < USER_CORES; i++)
        sched.begin_host_work(machine.core[i], &machine.cpus[i]);
    FakeCpu other;
    const int core = sched.acquire(&other, 100, ALL_USER_CORES, Requeue::Back);
    int kept = 0;
    for (int i = 0; i < USER_CORES; i++)
        kept += sched.end_host_work(machine.core[i], &machine.cpus[i]);
    EXPECT_EQ(kept, 2);
    EXPECT_EQ(sched.holder(core), &other);
    EXPECT_EQ(sched.running(), 3);
    sched.reset();
}

TEST(GuestScheduler, HostWorkUnderContentionNeverLosesOrDuplicatesACore) {
    Scheduler sched(fake_stop, host_work_grace(std::chrono::microseconds(20)));
    std::array<std::atomic<int>, USER_CORES> owners{};
    std::atomic<bool> overlap{ false };
    std::atomic<int> taken_over{ 0 };
    std::array<FakeCpu, 8> cpus;
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; t++) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < 200; i++) {
                int core = sched.acquire(&cpus[t], 100 + t % 3, ALL_USER_CORES, Requeue::Back);
                overlap = overlap || owners[core].fetch_add(1) != 0;
                owners[core].fetch_sub(1);
                sched.begin_host_work(core, &cpus[t]);
                if (i % 4 == 0)
                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                if (!sched.end_host_work(core, &cpus[t])) {
                    taken_over++;
                    core = sched.acquire(&cpus[t], 100 + t % 3, ALL_USER_CORES, Requeue::Back);
                }
                overlap = overlap || owners[core].fetch_add(1) != 0;
                owners[core].fetch_sub(1);
                sched.release(core, &cpus[t]);
            }
        });
    }
    for (auto &thread : threads)
        thread.join();
    EXPECT_FALSE(overlap);
    EXPECT_GT(taken_over.load(), 0);
    EXPECT_EQ(sched.running(), 0);
    EXPECT_EQ(sched.waiting(), 0);
}

TEST(GuestScheduler, PreemptionRequestEndsWhenTheWaiterGetsAnotherCore) {
    Scheduler sched(fake_stop, no_min_slice());
    FullMachine machine(sched, 100);
    const auto total_stops = [&] { return machine.cpus[0].stops + machine.cpus[1].stops + machine.cpus[2].stops; };
    FakeCpu first, second;
    std::atomic<int> first_core{ -1 }, second_core{ -1 };
    std::thread waker([&] { first_core = sched.acquire(&first, 50, 1u | 2u, Requeue::Back); });
    ASSERT_TRUE(wait_until([&] { return total_stops() > 0; }));
    const int victim = machine.cpus[0].stops > 0 ? 0 : 1;
    // the other core frees up first: the victim runs on, and is a candidate again for the next waiter
    sched.release(1 - victim, &machine.cpus[1 - victim]);
    waker.join();
    EXPECT_EQ(first_core.load(), 1 - victim);
    const int before = machine.cpus[victim].stops;
    std::thread waker2([&] { second_core = sched.acquire(&second, 50, 1u << victim, Requeue::Back); });
    EXPECT_TRUE(wait_until([&] { return machine.cpus[victim].stops > before; }));
    sched.release(victim, &machine.cpus[victim]);
    waker2.join();
    EXPECT_EQ(second_core.load(), victim);
    sched.reset();
}

TEST(GuestScheduler, SleepingWaiterIsWokenForHostWorkThatStartsLater) {
    Scheduler sched(fake_stop, host_work_grace(std::chrono::milliseconds(1)));
    FullMachine machine(sched, 64);
    Recorder rec;
    rec.queue(sched, 1, 160); // outranks nobody: it sleeps without a timer
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    sched.begin_host_work(machine.core[1], &machine.cpus[1]);
    ASSERT_TRUE(wait_until([&] { return sched.waiting() == 0; }));
    rec.join();
    EXPECT_FALSE(sched.end_host_work(machine.core[1], &machine.cpus[1]));
    sched.release(machine.core[0]);
    sched.release(machine.core[2]);
}

TEST(GuestScheduler, EveryWaiterForACoreInHostWorkGetsItsTurn) {
    // the best waiter watches over the core; when it leaves with another one the next has to take over the watch
    Scheduler sched(fake_stop, host_work_grace(std::chrono::milliseconds(30)));
    FullMachine machine(sched, 10);
    Recorder rec;
    rec.queue(sched, 1, 100);
    rec.queue(sched, 2, 150);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    sched.begin_host_work(machine.core[0], &machine.cpus[0]);
    FakeCpu keeper;
    std::atomic<bool> kept{ false };
    std::thread first([&] {
        sched.acquire(&keeper, 5, ALL_USER_CORES, Requeue::Back);
        kept = true; // holds it for good
    });
    ASSERT_TRUE(wait_until([&] { return sched.waiting() == 3 || kept.load(); }));
    sched.release(machine.core[1], &machine.cpus[1]); // goes to the best one, which stops watching
    ASSERT_TRUE(wait_until([&] { return sched.waiting() == 0; }));
    first.join();
    rec.join();
    EXPECT_EQ(rec.order, (std::vector<int>{ 1, 2 }));
    sched.reset();
}

TEST(GuestScheduler, NoWakeupIsLostUnderMixedLoad) {
    // a waiter without a timer that misses its wakeup would hang this test
    Scheduler sched(fake_stop);
    std::array<std::atomic<int>, USER_CORES> owners{};
    std::atomic<int> errors{ 0 };
    std::vector<std::thread> threads;
    for (int t = 0; t < 12; t++) {
        threads.emplace_back([&, t] {
            FakeCpu cpu;
            const int priority = 64 + (t % 4) * 32;
            const uint32_t cores = t % 5 == 0 ? 1u << (t % 3) : ALL_USER_CORES;
            Requeue next = Requeue::Back;
            for (int i = 0; i < 1500; i++) {
                int core = sched.acquire(&cpu, priority, cores, next);
                next = Requeue::Back;
                if (owners[core].fetch_add(1) != 0)
                    errors++;
                const auto start = Clock::now();
                for (int spin = 0; spin < (i * 7 + t) % 40; spin++) {
                    if (sched.should_yield(core, priority, start, Clock::now(), next))
                        break;
                }
                owners[core].fetch_sub(1);
                if (i % 9 == t % 9) {
                    sched.begin_host_work(core, &cpu);
                    if (i % 18 == t % 9)
                        std::this_thread::sleep_for(std::chrono::microseconds(80));
                    if (!sched.end_host_work(core, &cpu))
                        continue; // taken over
                }
                sched.release(core, &cpu);
            }
        });
    }
    for (auto &t : threads)
        t.join();
    EXPECT_EQ(errors.load(), 0);
    EXPECT_EQ(sched.running(), 0);
    EXPECT_EQ(sched.waiting(), 0);
}
