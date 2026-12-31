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
    Ticket ticket;
    FakeCpu() { ticket.cpu = this; }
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
    t.starved_after = std::chrono::hours(1); // these tests are about the rules of the console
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
            core[i] = sched.acquire(cpus[i].ticket, priority, ALL_USER_CORES);
    }
};

// Queues a waiter on its own thread and records the order cores are handed out.
struct Recorder {
    std::mutex mutex;
    std::vector<int> order;
    std::vector<std::thread> threads;
    std::vector<std::unique_ptr<FakeCpu>> cpus;

    void queue(Scheduler &sched, int tag, int priority, uint32_t cores = ALL_USER_CORES) {
        const int before = sched.waiting();
        cpus.push_back(std::make_unique<FakeCpu>());
        FakeCpu *cpu = cpus.back().get();
        threads.emplace_back([&sched, this, tag, priority, cores, cpu] {
            sched.acquire(cpu->ticket, priority, cores);
            {
                const std::lock_guard<std::mutex> lock(mutex);
                order.push_back(tag);
            }
            sched.release(cpu->ticket);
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
        sched.release(machine.cpus[i].ticket);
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
    sched.release(machine.cpus[0].ticket);
    rec.join();
    EXPECT_EQ(rec.order, (std::vector<int>{ 2, 4, 1, 3, 5 }));
    sched.release(machine.cpus[1].ticket);
    sched.release(machine.cpus[2].ticket);
}

TEST(GuestScheduler, PreemptedThreadKeepsItsPlaceAheadOfLaterArrivals) {
    Scheduler sched(fake_stop, no_min_slice());
    FullMachine machine(sched, 100);
    // a higher-priority thread wakes up: exactly one holder is asked to stop, of equal ones that on the last core
    FakeCpu high;
    std::atomic<int> high_core{ -1 };
    std::thread waker([&] { high_core = sched.acquire(high.ticket, 50, ALL_USER_CORES); });
    ASSERT_TRUE(wait_until([&] { return machine.cpus[2].stops > 0; }));
    EXPECT_EQ(machine.cpus[0].stops + machine.cpus[1].stops, 0);
    EXPECT_FALSE(sched.yield_if_wanted(machine.cpus[0].ticket));

    // the victim notices at its next yield point, and goes to the front
    Recorder rec;
    rec.queue(sched, 1, 100); // became ready before the preemption
    ASSERT_TRUE(sched.may_have_to_yield(2));
    ASSERT_TRUE(sched.yield_if_wanted(machine.cpus[2].ticket));
    waker.join();
    EXPECT_EQ(high_core.load(), 2);
    EXPECT_FALSE(sched.yield_if_wanted(high.ticket));

    sched.release(high.ticket);
    EXPECT_EQ(sched.acquire(machine.cpus[2].ticket, 100, ALL_USER_CORES), 2);
    EXPECT_EQ(sched.waiting(), 1);
    for (FakeCpu &cpu : machine.cpus)
        sched.release(cpu.ticket);
    rec.join();
}

TEST(GuestScheduler, LowerPriorityWaiterNeverPreempts) {
    Scheduler sched(fake_stop, no_min_slice());
    FullMachine machine(sched, 64);
    Recorder rec;
    rec.queue(sched, 1, 160);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    for (const FakeCpu &cpu : machine.cpus)
        EXPECT_EQ(cpu.stops.load(), 0);
    EXPECT_FALSE(sched.yield_if_wanted(machine.cpus[0].ticket));
    sched.release(machine.cpus[0].ticket);
    rec.join();
    sched.release(machine.cpus[1].ticket);
    sched.release(machine.cpus[2].ticket);
}

// the console: a thread that does not block keeps its core for 1.5 seconds and more while an equal one is ready
TEST(GuestScheduler, EqualPriorityNeverTakesTurns) {
    Scheduler sched(fake_stop, no_min_slice());
    FullMachine machine(sched, 100);
    Recorder rec;
    rec.queue(sched, 1, 100);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    for (int i = 0; i < USER_CORES; i++) {
        EXPECT_FALSE(sched.may_have_to_yield(i));
        EXPECT_EQ(machine.cpus[i].stops.load(), 0);
    }
    for (FakeCpu &cpu : machine.cpus)
        sched.release(cpu.ticket);
    rec.join();
}

namespace {

Timing soon_starved() {
    Timing t;
    t.min_slice = std::chrono::microseconds(0);
    t.starved_after = std::chrono::milliseconds(20);
    t.relief = std::chrono::milliseconds(2);
    return t;
}

// A guest thread that never blocks: it only makes room when it is told to.
void spin_until(Scheduler &sched, FakeCpu &cpu, int priority, const std::atomic<bool> &stop) {
    int core = sched.acquire(cpu.ticket, priority, ALL_USER_CORES);
    while (!stop) {
        if (sched.may_have_to_yield(core) && sched.yield_if_wanted(cpu.ticket))
            core = sched.acquire(cpu.ticket, priority, ALL_USER_CORES);
    }
    sched.release(cpu.ticket);
}

} // namespace

// PlayStation All-Stars after its tutorial: two threads spin until the particles are done, a third polls a file, and the
// thread of the particles, less important than all of them, had lost its core in the middle of its work
TEST(GuestScheduler, SpinningThreadsDoNotStarveTheOneTheyWaitFor) {
    Scheduler sched(fake_stop, soon_starved());
    std::atomic<bool> done{ false };
    std::array<FakeCpu, USER_CORES> cpus;
    std::vector<std::thread> threads;
    for (FakeCpu &cpu : cpus)
        threads.emplace_back([&] { spin_until(sched, cpu, 160, done); });
    ASSERT_TRUE(wait_until([&] { return sched.running() == USER_CORES; }));
    FakeCpu particles;
    std::atomic<int> parts{ 0 };
    threads.emplace_back([&] {
        // work of several moments, stopped in between
        while (parts < 3) {
            const int core = sched.acquire(particles.ticket, 162, ALL_USER_CORES);
            if (!wait_until([&] { return sched.may_have_to_yield(core); }))
                break;
            parts++;
            sched.yield_if_wanted(particles.ticket);
        }
        sched.release(particles.ticket);
        done = true;
    });
    for (auto &t : threads)
        t.join();
    EXPECT_EQ(parts.load(), 3);
    EXPECT_EQ(sched.running() + sched.waiting(), 0);
}

// an equal one, too, and a more important thread still goes before the relieved one
TEST(GuestScheduler, StarvedThreadIsRelievedOnlyForAMoment) {
    Timing timing = soon_starved();
    timing.relief = std::chrono::hours(1);
    Scheduler sched(fake_stop, timing);
    std::atomic<bool> stop{ false };
    std::array<FakeCpu, USER_CORES> cpus;
    std::vector<std::thread> threads;
    for (FakeCpu &cpu : cpus)
        threads.emplace_back([&] { spin_until(sched, cpu, 160, stop); });
    ASSERT_TRUE(wait_until([&] { return sched.running() == USER_CORES; }));
    FakeCpu starved;
    const int core = sched.acquire(starved.ticket, 160, ALL_USER_CORES);
    EXPECT_EQ(sched.holder(core), &starved.ticket);
    EXPECT_FALSE(sched.may_have_to_yield(core)); // the thread it took the core from does not outrank it now
    FakeCpu sound;
    const int second = sched.acquire(sound.ticket, 128, ALL_USER_CORES);
    EXPECT_NE(second, core); // from one that spins, not from the one that has just been helped
    stop = true;
    sched.release(sound.ticket);
    sched.release(starved.ticket);
    for (auto &t : threads)
        t.join();
}

// holders that block now and then are no reason: nobody is told to make room for a less important thread
TEST(GuestScheduler, ThreadsThatBlockAreNotDisturbed) {
    Timing timing = soon_starved();
    timing.starved_after = std::chrono::milliseconds(300);
    Scheduler sched(fake_stop, timing);
    FullMachine machine(sched, 100);
    FakeCpu low;
    std::thread waiter([&] {
        sched.acquire(low.ticket, 160, ALL_USER_CORES);
        sched.release(low.ticket);
    });
    ASSERT_TRUE(wait_until([&] { return sched.waiting() == 1; }));
    FakeCpu other;
    // each holder waits for a moment in turn; a more important thread is ready at once, so the low one never gets a core
    const auto end = Clock::now() + std::chrono::milliseconds(700);
    for (int round = 0; Clock::now() < end && sched.waiting() == 1; round++) {
        FakeCpu &cpu = machine.cpus[round % USER_CORES];
        sched.make_ready(other.ticket, 90, ALL_USER_CORES);
        sched.release(cpu.ticket);
        sched.acquire(other.ticket, 90, ALL_USER_CORES);
        sched.make_ready(cpu.ticket, 100, ALL_USER_CORES);
        sched.release(other.ticket);
        sched.acquire(cpu.ticket, 100, ALL_USER_CORES);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_EQ(sched.waiting(), 1);
    for (int i = 0; i < USER_CORES; i++)
        EXPECT_FALSE(sched.may_have_to_yield(i));
    for (FakeCpu &cpu : machine.cpus)
        sched.release(cpu.ticket);
    waiter.join();
}

// the console: a woken thread takes the core of the least important holder, not of the one that woke it
TEST(GuestScheduler, LeastImportantHolderMakesRoom) {
    for (int least = 0; least < USER_CORES; least++) {
        Scheduler sched(fake_stop);
        std::array<FakeCpu, USER_CORES> cpus;
        for (int i = 0; i < USER_CORES; i++)
            sched.acquire(cpus[i].ticket, i == least ? 120 : 100, ALL_USER_CORES);
        FakeCpu woken;
        sched.make_ready(woken.ticket, 80, ALL_USER_CORES);
        for (int i = 0; i < USER_CORES; i++)
            EXPECT_EQ(sched.may_have_to_yield(i), i == least);
        EXPECT_TRUE(sched.yield_if_wanted(cpus[least].ticket));
        EXPECT_EQ(sched.acquire(woken.ticket, 80, ALL_USER_CORES), least);
        sched.reset();
    }
}

// the console: who is woken by one call runs in the order of priority, then of waking, however late the host threads are
TEST(GuestScheduler, WokenThreadsAreOrderedAtTheMomentOfWaking) {
    Scheduler sched(fake_stop);
    FakeCpu waker, a, b, c;
    constexpr uint32_t one = 1;
    sched.acquire(waker.ticket, 70, one);
    sched.make_ready(a.ticket, 100, one);
    sched.make_ready(b.ticket, 99, one);
    sched.make_ready(c.ticket, 100, one);
    sched.make_ready(a.ticket, 100, one); // woken twice: keeps its place
    EXPECT_EQ(sched.waiting(), 3);
    EXPECT_FALSE(sched.may_have_to_yield(0));
    sched.release(waker.ticket);
    for (FakeCpu *next : { &b, &a, &c }) {
        EXPECT_EQ(sched.holder(0), &next->ticket);
        EXPECT_EQ(sched.acquire(next->ticket, 100, one), 0);
        sched.release(next->ticket);
    }
    EXPECT_EQ(sched.running(), 0);
}

TEST(GuestScheduler, ThreadThatGoesOnWaitingGivesItsPlaceBack) {
    Scheduler sched(fake_stop);
    FullMachine machine(sched, 100);
    FakeCpu woken;
    sched.make_ready(woken.ticket, 50, ALL_USER_CORES);
    EXPECT_TRUE(sched.may_have_to_yield(2));
    sched.release(woken.ticket); // woken for nothing
    EXPECT_FALSE(sched.may_have_to_yield(2));
    EXPECT_EQ(sched.waiting(), 0);
    sched.release(machine.cpus[0].ticket);
    sched.make_ready(woken.ticket, 50, ALL_USER_CORES); // has a core before its host thread runs
    EXPECT_EQ(sched.holder(0), &woken.ticket);
    sched.release(woken.ticket);
    EXPECT_EQ(sched.running(), 2);
    sched.reset();
}

// the console: a new priority counts at once for the running thread and for the ready one, a new mask moves the thread
TEST(GuestScheduler, NewPriorityAndMaskCountAtOnce) {
    Scheduler sched(fake_stop);
    FakeCpu running, ready;
    constexpr uint32_t one = 1;
    sched.acquire(running.ticket, 70, one);
    sched.make_ready(ready.ticket, 80, one);
    EXPECT_FALSE(sched.may_have_to_yield(0));
    sched.update(running.ticket, 90, one);
    EXPECT_TRUE(sched.may_have_to_yield(0));
    sched.update(running.ticket, 70, one);
    EXPECT_FALSE(sched.may_have_to_yield(0));
    sched.update(ready.ticket, 65, one);
    EXPECT_TRUE(sched.yield_if_wanted(running.ticket));
    EXPECT_EQ(sched.holder(0), &ready.ticket);

    sched.update(ready.ticket, 65, 2); // may not stay on core 0
    EXPECT_TRUE(sched.may_have_to_yield(0));
    EXPECT_TRUE(sched.yield_if_wanted(ready.ticket));
    EXPECT_EQ(sched.holder(1), &ready.ticket);
    EXPECT_EQ(sched.holder(0), &running.ticket);
    sched.update(ready.ticket, 65, 0); // the system core only: none of ours
    EXPECT_EQ(sched.running(), 1);
    sched.release(running.ticket);
    EXPECT_EQ(sched.running(), 0);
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
    // the holders of the other cores are not bothered
    EXPECT_FALSE(sched.may_have_to_yield(0));
    EXPECT_FALSE(sched.may_have_to_yield(1));
    EXPECT_TRUE(sched.may_have_to_yield(2));
    // freeing another core does not let it run
    sched.release(machine.cpus[0].ticket);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_EQ(sched.waiting(), 1);
    // a default-affinity thread takes the free core
    FakeCpu other;
    const int other_core = sched.acquire(other.ticket, 150, ALL_USER_CORES);
    EXPECT_EQ(other_core, 0);
    sched.release(machine.cpus[2].ticket);
    rec.join();
    sched.release(other.ticket);
    sched.release(machine.cpus[1].ticket);
}

// Measured on the console (twin32): the core it had last, when that one is free; else another one
TEST(GuestScheduler, AThreadComesBackToTheCoreItHad) {
    Scheduler sched(fake_stop);
    FakeCpu pinned, worker;
    ASSERT_EQ(sched.acquire(pinned.ticket, 160, 1u << 0), 0);
    ASSERT_EQ(sched.acquire(worker.ticket, 160, ALL_USER_CORES), 1);
    sched.release(worker.ticket);
    sched.release(pinned.ticket);
    EXPECT_EQ(sched.acquire(worker.ticket, 160, ALL_USER_CORES), 1); // core 0 is free too
    EXPECT_EQ(sched.acquire(pinned.ticket, 160, 1u << 0), 0); // and waits for nobody
    sched.release(worker.ticket);
    FakeCpu other;
    ASSERT_EQ(sched.acquire(other.ticket, 160, 1u << 1), 1);
    EXPECT_EQ(sched.acquire(worker.ticket, 160, ALL_USER_CORES), 2);
    sched.release(worker.ticket);
    // a mask that does not allow the old core any more
    sched.release(other.ticket);
    EXPECT_EQ(sched.acquire(worker.ticket, 160, 1u << 1), 1);
    sched.release(worker.ticket);
    sched.release(pinned.ticket);
}

TEST(GuestScheduler, ResetAndForgetFreeCores) {
    Scheduler sched(fake_stop);
    FullMachine machine(sched, 100);
    EXPECT_TRUE(sched.forget(machine.cpus[1].ticket));
    EXPECT_FALSE(sched.forget(machine.cpus[1].ticket));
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
    sched.begin_host_work(machine.cpus[1].ticket);
    // lower priority than every holder: only the core of the blocked thread is available to it
    FakeCpu other;
    const int core = sched.acquire(other.ticket, 160, ALL_USER_CORES);
    EXPECT_EQ(core, machine.core[1]);
    EXPECT_EQ(sched.running(), 3);
    for (const FakeCpu &cpu : machine.cpus)
        EXPECT_EQ(cpu.stops.load(), 0);

    // the I/O ends: the thread learns that the core is gone, and cannot free the new owner's core
    EXPECT_FALSE(sched.end_host_work(machine.cpus[1].ticket));
    sched.release(machine.cpus[1].ticket);
    EXPECT_EQ(sched.holder(core), &other.ticket);
    // the new owner is not in host work: nobody takes the core from it
    Recorder rec;
    rec.queue(sched, 1, 160);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_EQ(sched.waiting(), 1);
    sched.release(other.ticket);
    rec.join();
    sched.release(machine.cpus[0].ticket);
    sched.release(machine.cpus[2].ticket);
}

TEST(GuestScheduler, ShortHostWorkKeepsTheCore) {
    Scheduler sched(fake_stop, host_work_grace(std::chrono::seconds(60)));
    FullMachine machine(sched, 100);
    Recorder rec;
    rec.queue(sched, 1, 100);
    for (int i = 0; i < 20; i++) {
        sched.begin_host_work(machine.cpus[0].ticket);
        std::this_thread::sleep_for(std::chrono::microseconds(200)); // the waiter rechecks meanwhile
        ASSERT_TRUE(sched.end_host_work(machine.cpus[0].ticket));
    }
    EXPECT_EQ(sched.holder(machine.core[0]), &machine.cpus[0].ticket);
    EXPECT_EQ(sched.waiting(), 1);
    for (int i = 0; i < USER_CORES; i++)
        sched.release(machine.cpus[i].ticket);
    rec.join();
}

TEST(GuestScheduler, FinishedHostWorkIsNotTakenOver) {
    Scheduler sched(fake_stop, host_work_grace(std::chrono::microseconds(0)));
    FullMachine machine(sched, 100);
    sched.begin_host_work(machine.cpus[0].ticket);
    EXPECT_TRUE(sched.end_host_work(machine.cpus[0].ticket));
    Recorder rec;
    rec.queue(sched, 1, 160);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_EQ(sched.waiting(), 1);
    for (int i = 0; i < USER_CORES; i++)
        sched.release(machine.cpus[i].ticket);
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
    sched.begin_host_work(machine.cpus[0].ticket);
    ASSERT_TRUE(wait_until([&] {
        const std::lock_guard<std::mutex> lock(rec.mutex);
        return rec.order.size() == 2;
    }));
    EXPECT_FALSE(sched.end_host_work(machine.cpus[0].ticket));
    sched.release(machine.cpus[1].ticket);
    sched.release(machine.cpus[2].ticket);
    rec.join();
    EXPECT_EQ(rec.order, (std::vector<int>{ 2, 1, 3 }));
}

TEST(GuestScheduler, OneReadyThreadTakesOnlyOneHostWorkCore) {
    Scheduler sched(fake_stop, host_work_grace(std::chrono::microseconds(0)));
    FullMachine machine(sched, 100);
    for (int i = 0; i < USER_CORES; i++)
        sched.begin_host_work(machine.cpus[i].ticket);
    FakeCpu other;
    const int core = sched.acquire(other.ticket, 100, ALL_USER_CORES);
    int kept = 0;
    for (int i = 0; i < USER_CORES; i++)
        kept += sched.end_host_work(machine.cpus[i].ticket);
    EXPECT_EQ(kept, 2);
    EXPECT_EQ(sched.holder(core), &other.ticket);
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
                int core = sched.acquire(cpus[t].ticket, 100 + t % 3, ALL_USER_CORES);
                overlap = overlap || owners[core].fetch_add(1) != 0;
                owners[core].fetch_sub(1);
                sched.begin_host_work(cpus[t].ticket);
                if (i % 4 == 0)
                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                if (!sched.end_host_work(cpus[t].ticket)) {
                    taken_over++;
                    core = sched.acquire(cpus[t].ticket, 100 + t % 3, ALL_USER_CORES);
                }
                overlap = overlap || owners[core].fetch_add(1) != 0;
                owners[core].fetch_sub(1);
                sched.release(cpus[t].ticket);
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
    std::thread waker([&] { first_core = sched.acquire(first.ticket, 50, 1u | 2u); });
    ASSERT_TRUE(wait_until([&] { return total_stops() > 0; }));
    const int victim = machine.cpus[0].stops > 0 ? 0 : 1;
    // the other core frees up first: the victim runs on, and is a candidate again for the next waiter
    sched.release(machine.cpus[1 - victim].ticket);
    waker.join();
    EXPECT_EQ(first_core.load(), 1 - victim);
    const int before = machine.cpus[victim].stops;
    std::thread waker2([&] { second_core = sched.acquire(second.ticket, 50, 1u << victim); });
    EXPECT_TRUE(wait_until([&] { return machine.cpus[victim].stops > before; }));
    sched.release(machine.cpus[victim].ticket);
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
    sched.begin_host_work(machine.cpus[1].ticket);
    ASSERT_TRUE(wait_until([&] { return sched.waiting() == 0; }));
    rec.join();
    EXPECT_FALSE(sched.end_host_work(machine.cpus[1].ticket));
    sched.release(machine.cpus[0].ticket);
    sched.release(machine.cpus[2].ticket);
}

TEST(GuestScheduler, EveryWaiterForACoreInHostWorkGetsItsTurn) {
    // the best waiter watches over the core; when it leaves with another one the next has to take over the watch
    Scheduler sched(fake_stop, host_work_grace(std::chrono::milliseconds(30)));
    FullMachine machine(sched, 10);
    Recorder rec;
    rec.queue(sched, 1, 100);
    rec.queue(sched, 2, 150);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    sched.begin_host_work(machine.cpus[0].ticket);
    FakeCpu keeper;
    std::atomic<bool> kept{ false };
    std::thread first([&] {
        sched.acquire(keeper.ticket, 5, ALL_USER_CORES);
        kept = true; // holds it for good
    });
    ASSERT_TRUE(wait_until([&] { return sched.waiting() == 3 || kept.load(); }));
    sched.release(machine.cpus[1].ticket); // goes to the best one, which stops watching
    ASSERT_TRUE(wait_until([&] { return sched.waiting() == 0; }));
    first.join();
    rec.join();
    EXPECT_EQ(rec.order, (std::vector<int>{ 1, 2 }));
    sched.reset();
}

// hogs: every third thread goes on until it is told to make room
static void mixed_load(const Timing timing, const bool hogs) {
    // a waiter without a timer that misses its wakeup would hang this test
    Scheduler sched(fake_stop, timing);
    std::array<std::atomic<int>, USER_CORES> owners{};
    std::atomic<int> errors{ 0 };
    std::vector<std::thread> threads;
    for (int t = 0; t < 12; t++) {
        threads.emplace_back([&, t] {
            FakeCpu cpu;
            const int priority = 64 + (t % 4) * 32;
            const uint32_t cores = t % 5 == 0 ? 1u << (t % 3) : ALL_USER_CORES;
            for (int i = 0; i < 1500; i++) {
                const int core = sched.acquire(cpu.ticket, priority, cores);
                if (owners[core].fetch_add(1) != 0)
                    errors++;
                bool wanted = false;
                const int spins = hogs && t % 3 == 0 ? 20000 : (i * 7 + t) % 40;
                for (int spin = 0; spin < spins && !wanted; spin++)
                    wanted = sched.may_have_to_yield(core);
                owners[core].fetch_sub(1);
                if (wanted && sched.yield_if_wanted(cpu.ticket))
                    continue;
                if (i % 9 == t % 9) {
                    sched.begin_host_work(cpu.ticket);
                    if (i % 18 == t % 9)
                        std::this_thread::sleep_for(std::chrono::microseconds(80));
                    if (!sched.end_host_work(cpu.ticket))
                        continue; // taken over
                }
                sched.release(cpu.ticket);
            }
            sched.forget(cpu.ticket); // a thread that made room in its last round is among the ready ones
        });
    }
    for (auto &t : threads)
        t.join();
    EXPECT_EQ(errors.load(), 0);
    EXPECT_EQ(sched.running(), 0);
    EXPECT_EQ(sched.waiting(), 0);
}

TEST(GuestScheduler, NoWakeupIsLostUnderMixedLoad) {
    mixed_load({}, false);
}

// the same with threads that are relieved all the time
TEST(GuestScheduler, NoWakeupIsLostWhenStarvedThreadsAreRelieved) {
    Timing timing;
    timing.min_slice = std::chrono::microseconds(0);
    timing.starved_after = std::chrono::microseconds(30);
    timing.relief = std::chrono::microseconds(10);
    mixed_load(timing, true);
}
