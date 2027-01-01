// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// The picture of Sly 2 blinked when the camera turned (0.3.8): the thread that draws gives a part of the frame to a helper, does the rest,
// says "done", turns to the matrices of the next frame and only then waits for the helper. On the console the helper has a core of its own
// and is ready long before; the system left it in a queue for a processor or put it on one that is three times slower. The same here: the
// helper has less work than its starter and must be ready when that one has said "done" (kernel/thread/wake_order.h, Helpers).
#include <modules/module_parent.h>

#include <sched.h>
#include <sys/resource.h>

#include <atomic>
#include <chrono>
#include <thread>

namespace {
constexpr uint32_t HELPER_PROGRAM[] = {
    // main:
    0xe92d43f0, // push {r4, r5, r6, r7, r8, r9, lr}
    0xe24dd014, // sub sp, sp, #20
    0xe1a04000, // mov r4, r0
    0xe3a07000, // mov r7, #0
    0xe3a08000, // mov r8, #0
    // round:
    0xe59f00c4, // ldr r0, [pc, #0xc4]
    0xe3a01001, // mov r1, #1
    0xeb000036, // bl 0xfc signal
    0xe59f10c8, // ldr r1, [pc, #0xc8]
    0xe2511001, // subs r1, r1, #1
    0x1afffffd, // bne 0x24 round+0x10
    0xe59f00b0, // ldr r0, [pc, #0xb0]
    0xe3a01001, // mov r1, #1
    0xeb000030, // bl 0xfc signal
    0xe2888001, // add r8, r8, #1
    0xe59f00b4, // ldr r0, [pc, #0xb4]
    0xe1500008, // cmp r0, r8
    0x12877001, // addne r7, r7, #1
    0xe59f0098, // ldr r0, [pc, #0x98]
    0xe3a01001, // mov r1, #1
    0xe3a02000, // mov r2, #0
    0xeb00002b, // bl 0x108 waitsema
    0xe59f1094, // ldr r1, [pc, #0x94]
    0xe58d1008, // str r1, [sp, #0x8]
    0xe28d2008, // add r2, sp, #8
    0xe59f0080, // ldr r0, [pc, #0x80]
    0xe3a01001, // mov r1, #1
    0xeb000025, // bl 0x108 waitsema
    0xe2544001, // subs r4, r4, #1
    0x1affffe6, // bne 0x14 round
    0xe1a00007, // mov r0, r7
    0xe28dd014, // add sp, sp, #20
    0xe8bd83f0, // pop {r4, r5, r6, r7, r8, r9, pc}
    // helper:
    0xe92d43f0, // push {r4, r5, r6, r7, r8, r9, lr}
    0xe24dd014, // sub sp, sp, #20
    0xe1a08000, // mov r8, r0
    0xe59f0048, // ldr r0, [pc, #0x48]
    0xe3a01001, // mov r1, #1
    0xe3a02000, // mov r2, #0
    0xeb000019, // bl 0x108 waitsema
    0xe3500000, // cmp r0, #0
    0x1a00000a, // bne 0xd4 helper+0x50
    0xe1a04008, // mov r4, r8
    0xe2544001, // subs r4, r4, #1
    0x1afffffd, // bne 0xac helper+0x28
    0xe28f103c, // add r1, pc, #60
    0xe5910000, // ldr r0, [r1]
    0xe2800001, // add r0, r0, #1
    0xe5810000, // str r0, [r1]
    0xe59f001c, // ldr r0, [pc, #0x1c]
    0xe3a01001, // mov r1, #1
    0xeb00000a, // bl 0xfc signal
    0xeaffffee, // b 0x90 helper+0xc
    0xe3a00000, // mov r0, #0
    0xe28dd014, // add sp, sp, #20
    0xe8bd83f0, // pop {r4, r5, r6, r7, r8, r9, pc}
    // kick:
    0x00000000, // .word
    // told:
    0x00000000, // .word
    // joined:
    0x00000000, // .word
    // never:
    0x00000000, // .word
    // own_work:
    0x00000000, // .word
    // frame:
    0x00000000, // .word
    // finished:
    0x00000000, // .word
    // signal:
    0xef000000, // svc #0x0
    0xe1a0f00e, // mov pc, lr
    0xe6b761d1, // .word
    // waitsema:
    0xef000000, // svc #0x0
    0xe1a0f00e, // mov pc, lr
    0x0c7b834b, // .word
};
constexpr uint32_t HELPER_AT = 0x84, KICK_AT = 0xe0, TOLD_AT = 0xe4, JOINED_AT = 0xe8, NEVER_AT = 0xec, OWN_WORK_AT = 0xf0, FRAME_AT = 0xf4; // bytes

struct HelperRun {
    bool calls_in_jit = false;
    uint32_t rounds = 1, own_work = 1, helper_work = 1;
    uint32_t pause = 1; // us between two frames
    int starter_on = -1, helper_on = -1; // processors
    bool rival = false; // another thread has the processor of the helper for 5 ms again and again, and the system thinks more of that one
};

void stay_on(int processor) {
    cpu_set_t one;
    CPU_ZERO(&one);
    CPU_SET(processor, &one);
    EXPECT_EQ(sched_setaffinity(0, sizeof(one), &one), 0) << processor;
}

// In how many rounds the helper was not ready as the starter had said "done".
uint32_t late_helpers(const HelperRun &run) {
    EmuEnvState env;
    EXPECT_TRUE(init(env.mem, false));
    const auto call = [&](CPUState &cpu, uint32_t nid, SceUID id) {
        const auto r = [&](int n) { return read_reg(cpu, n); };
        int result = -1;
        switch (nid) {
        case 0xE6B761D1: result = semaphore_signal(env.kernel, "test", id, r(0), r(1)); break;
        case 0x0C7B834B: result = semaphore_wait(env.kernel, "test", id, r(0), r(1), Ptr<SceUInt32>(r(2)).get(env.mem), false); break;
        default: ADD_FAILURE() << std::hex << nid;
        }
        write_reg(cpu, 0, result);
    };
    EXPECT_TRUE(env.kernel.init(env.mem, call, true));
    init_import_code(env, run.calls_in_jit);
    const Address program = alloc(env.mem, 4096, "helper");
    std::memcpy(Ptr<void>(program).get(env.mem), HELPER_PROGRAM, sizeof(HELPER_PROGRAM));
    const auto word = [&](uint32_t at) -> uint32_t & { return *Ptr<uint32_t>(program + at).get(env.mem); };
    for (const uint32_t at : { KICK_AT, TOLD_AT, JOINED_AT, NEVER_AT })
        word(at) = semaphore_create(env.kernel, "test", "helper", 0, 0, 0, 100000);
    word(OWN_WORK_AT) = run.own_work;
    word(FRAME_AT) = run.pause;

    cpu_set_t before;
    CPU_ZERO(&before);
    EXPECT_EQ(sched_getaffinity(0, sizeof(before), &before), 0);
    // the threads made now get their processor from this one
    stay_on(run.helper_on);
    std::shared_ptr<ThreadState> helper;
    std::thread([&] { // its host thread gets the importance of the one that makes it
        EXPECT_EQ(setpriority(PRIO_PROCESS, 0, getpriority(PRIO_PROCESS, 0) + (run.rival ? 8 : 0)), 0);
        helper = env.kernel.create_thread(env.mem, "helper", Ptr<const void>(program + HELPER_AT));
    }).join();
    std::atomic<bool> over = false;
    std::thread rival;
    if (run.rival)
        rival = std::thread([&] {
            while (!over) {
                const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(5);
                while (std::chrono::steady_clock::now() < until) {}
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        });
    stay_on(run.starter_on);
    const auto starter = env.kernel.create_thread(env.mem, "starter", Ptr<const void>(program));
    EXPECT_EQ(sched_setaffinity(0, sizeof(before), &before), 0);

    EXPECT_EQ(helper->start(run.helper_work, {}), 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    EXPECT_EQ(starter->start(run.rounds, {}), 0);
    {
        std::unique_lock lock(starter->mutex);
        EXPECT_TRUE(starter->status_cond.wait_for(lock, std::chrono::seconds(60), [&] { return starter->status == ThreadStatus::dormant; }));
    }
    over = true;
    if (rival.joinable())
        rival.join();
    const uint32_t late = starter->returned_value;
    env.kernel.process_exit();
    guest_sched_reset_process();
    init_import_code(env, false);
    deinit_mem(env.mem);
    return late;
}

// Two fast processors that are alike and the slowest one; -1: there are none.
struct Processors {
    int fast = -1, other = -1, slow = -1;
    Processors() {
        cpu_set_t ours;
        CPU_ZERO(&ours);
        sched_getaffinity(0, sizeof(ours), &ours);
        const auto &speeds = wake_order::System::speeds();
        const auto speed = [&](int i) { return static_cast<size_t>(i) < speeds.size() ? speeds[i] : wake_order::FULL_SPEED; };
        for (int i = CPU_SETSIZE - 1; i >= 0; i--) {
            if (!CPU_ISSET(i, &ours))
                continue;
            if (slow < 0 || speed(i) < speed(slow))
                slow = i;
            for (int j = i - 1; j >= 0 && fast < 0; j--) {
                if (CPU_ISSET(j, &ours) && speed(i) == speed(j))
                    fast = i, other = j;
            }
        }
        if (fast >= 0 && speed(slow) * 2 > speed(fast))
            slow = -1;
    }
};

// Turns of the loop in a millisecond on a fast processor.
uint32_t work_of_a_millisecond(int processor) {
    uint32_t best = 0;
    for (int i = 0; i < 3; i++) {
        constexpr uint32_t WORK = 50000000;
        const auto begin = std::chrono::steady_clock::now();
        late_helpers({ .own_work = WORK, .starter_on = processor, .helper_on = processor });
        const auto time = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - begin - std::chrono::milliseconds(20));
        best = std::max(best, static_cast<uint32_t>(uint64_t{ WORK } * 1000 / time.count()));
    }
    return best;
}

// The starter works 4 ms; `helper_work` is less than that on the same processor.
void helper_is_ready(HelperRun run, uint32_t ms, uint32_t helper_work) {
    run.rounds = 60;
    run.own_work = ms * 4;
    run.helper_work = helper_work;
    run.pause = 80000; // a late helper may cost a part of the time only, here every one of them is late
    for (const bool calls_in_jit : { false, true }) {
        run.calls_in_jit = calls_in_jit;
        const uint32_t late = late_helpers(run);
        printf("[  LATE    ] %u of %u\n", late, run.rounds);
        // the system itself stops a thread for a while now and then; without the helpers looked after it is 15 to 60
        EXPECT_LE(late, 6u) << (calls_in_jit ? "calls inside the JIT" : "ordinary calls") << ", " << ms << " turns in a ms";
    }
}
} // namespace

TEST(KernelHelpers, one_that_stands_in_a_queue_for_a_processor_is_ready_in_time) {
    const Processors p;
    if (p.fast < 0)
        GTEST_SKIP() << "no two processors alike";
    const uint32_t ms = work_of_a_millisecond(p.fast);
    helper_is_ready({ .starter_on = p.fast, .helper_on = p.other, .rival = true }, ms, ms * 3 / 2);
}

TEST(KernelHelpers, one_on_a_slow_processor_is_ready_in_time) {
    const Processors p;
    if (p.fast < 0 || p.slow < 0)
        GTEST_SKIP() << "no slow processor";
    // somebody of no importance keeps it at its full speed, as a game does
    std::atomic<bool> over = false;
    std::thread warm([&] {
        stay_on(p.slow);
        setpriority(PRIO_PROCESS, 0, 19);
        while (!over.load(std::memory_order_relaxed)) {}
    });
    const std::shared_ptr<void> cool(nullptr, [&](void *) {
        over = true;
        warm.join();
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    // it needs 5 ms there
    const uint32_t ms = work_of_a_millisecond(p.fast), work = work_of_a_millisecond(p.slow) / 10 * 50;
    if (work > ms * 39 / 10)
        GTEST_SKIP() << "not slow for this work: " << work << " of " << ms * 4;
    helper_is_ready({ .starter_on = p.fast, .helper_on = p.slow }, ms, work);
}

// what the starter asks the system about the other thread
TEST(KernelHelpers, the_system_tells_where_a_thread_is_and_whether_it_wants_a_processor) {
    std::atomic<int32_t> clock = 0;
    std::atomic<bool> go = false, over = false;
    const Processors p;
    std::thread other([&] {
        stay_on(p.fast < 0 ? sched_getcpu() : p.fast);
        clock = wake_order::System::own_clock();
        while (!go)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        while (!over) {}
    });
    while (!clock)
        std::this_thread::yield();
    int asleep = 0, awake = 0;
    for (int i = 0; i < 100; i++) {
        asleep += !wake_order::System::place(clock).wants_it;
        std::this_thread::sleep_for(std::chrono::microseconds(300));
    }
    go = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const int64_t before = wake_order::System::processor_time(clock);
    const auto begin = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; i++) {
        const auto place = wake_order::System::place(clock);
        awake += place.wants_it;
        if (p.fast >= 0)
            EXPECT_EQ(place.processor, p.fast);
    }
    const auto cost = std::chrono::steady_clock::now() - begin;
    EXPECT_GT(wake_order::System::processor_time(clock), before);
    over = true;
    const int32_t gone = clock;
    other.join();
    EXPECT_GE(asleep, 80);
    EXPECT_EQ(awake, 100);
    EXPECT_LT(wake_order::System::processor_time(gone), 0);
    EXPECT_FALSE(wake_order::System::place(gone).wants_it);
    RecordProperty("us_for_100", static_cast<int>(std::chrono::duration_cast<std::chrono::microseconds>(cost).count()));
    printf("[  COST    ] 100 questions: %d us\n", static_cast<int>(std::chrono::duration_cast<std::chrono::microseconds>(cost).count()));
}
