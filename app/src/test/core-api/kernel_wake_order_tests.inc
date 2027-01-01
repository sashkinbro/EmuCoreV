// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// Sly 2 stood still for good at random (0.3.8). Its main thread says "draw" (a semaphore) and only then clears the flag "drawn"; the system
// put the thread that draws on the processor of the main thread, which was still before the clearing when the frame was done. The same
// program here, both threads on one processor: without kernel/thread/wake_order.h a flag is lost within moments.
#include <modules/module_parent.h>

#include <sched.h>

uint32_t lab_waker_given_up(int why); // kernel/src/thread.cpp

namespace {
constexpr uint32_t WAKE_ORDER_PROGRAM[] = {
    // waker:
    0xe92d43f0, // push {r4-r9, lr}
    0xe24dd014, // sub sp, sp, #20
    0xe59f50c8, // ldr r5, semaphore
    0xe59f60c8, // ldr r6, flag
    0xe1a04000, // mov r4, r0
    0xe3a07000, // mov r7, #0
    // round:
    0xe1a00005, // mov r0, r5
    0xe3a01001, // mov r1, #1
    0xeb000030, // bl signal
    0xe1a00006, // mov r0, r6
    0xe3a01000, // mov r1, #0
    0xeb000030, // bl clear
    0xe59f10a8, // ldr r1, patience
    0xe58d1008, // str r1, [sp, #8]
    0xe28d1008, // add r1, sp, #8
    0xe58d1000, // str r1, [sp]
    0xe1a00006, // mov r0, r6
    0xe3a01001, // mov r1, #1
    0xe3a02000, // mov r2, #0
    0xe3a03000, // mov r3, #0
    0xeb00002d, // bl wait
    0xe3500000, // cmp r0, #0
    0x12877001, // addne r7, r7, #1
    0xe3570003, // cmp r7, #3
    0x0a000001, // beq over
    0xe2544001, // subs r4, r4, #1
    0x1affffea, // bne round
    // over:
    0xe1a00007, // mov r0, r7
    0xe28dd014, // add sp, sp, #20
    0xe8bd83f0, // pop {r4-r9, pc}
    // worker:
    0xe92d43f0, // push {r4-r9, lr}
    0xe24dd014, // sub sp, sp, #20
    0xe59f5050, // ldr r5, semaphore
    0xe59f6050, // ldr r6, flag
    0xe1a08000, // mov r8, r0
    // frame:
    0xe1a00005, // mov r0, r5
    0xe3a01001, // mov r1, #1
    0xe3a02000, // mov r2, #0
    0xeb00001e, // bl waitsema
    0xe3500000, // cmp r0, #0
    0x1a000009, // bne done
    0xe1a04008, // mov r4, r8
    // work:
    0xe2544001, // subs r4, r4, #1
    0x1afffffd, // bne work
    0xe1a00006, // mov r0, r6
    0xe3a01001, // mov r1, #1
    0xeb000010, // bl set
    0xe59f4020, // ldr r4, busy
    // rest:
    0xe2544001, // subs r4, r4, #1
    0x1afffffd, // bne rest
    0xeaffffef, // b frame
    // done:
    0xe3a00000, // mov r0, #0
    0xe28dd014, // add sp, sp, #20
    0xe8bd83f0, // pop {r4-r9, pc}
    0x00000000, // semaphore: .word 0
    0x00000000, // flag: .word 0
    0x00030d40, // patience: .word 200000
    0x00000001, // busy: .word 1
    0xef000000, // signal: svc #0
    0xe1a0f00e, // mov pc, lr
    0xe6b761d1, // .word 0xE6B761D1
    0xef000000, // clear: svc #0
    0xe1a0f00e, // mov pc, lr
    0x4cb87ca7, // .word 0x4CB87CA7
    0xef000000, // set: svc #0
    0xe1a0f00e, // mov pc, lr
    0xec94dff7, // .word 0xEC94DFF7
    0xef000000, // wait: svc #0
    0xe1a0f00e, // mov pc, lr
    0x83c0e2af, // .word 0x83C0E2AF
    0xef000000, // waitsema: svc #0
    0xe1a0f00e, // mov pc, lr
    0x0c7b834b, // .word 0x0C7B834B
};
constexpr uint32_t WORKER_AT = 0x78, SEMAPHORE_AT = 0xd8, FLAG_AT = 0xdc, BUSY_AT = 0xe4; // bytes

// With what the waker says "draw".
enum class Start { semaphore,
    event_flag,
    event,
    pipe };

// How many times the "drawn" of a frame was lost (the program ends at the third), or what went wrong.
// `busy`: what the worker does after "drawn" and before it asks for the next frame; the word to draw is there first then, and nobody wakes it.
uint32_t lost_signals(const bool calls_in_jit, const uint32_t rounds, const uint32_t work, const uint32_t busy = 1, const Start start = Start::semaphore) {
    EmuEnvState env;
    EXPECT_TRUE(init(env.mem, false));
    const auto call = [&](CPUState &cpu, uint32_t nid, SceUID id) {
        const auto r = [&](int n) { return read_reg(cpu, n); };
        int result = -1;
        static char letter; // in the pipe
        const bool is_start = nid == 0xE6B761D1, is_take = nid == 0x0C7B834B;
        if (start == Start::event_flag && (is_start || is_take))
            result = is_start ? eventflag_set(env.kernel, "test", id, r(0), 1)
                              : eventflag_wait(env.kernel, "test", id, r(0), 1, SCE_EVENT_WAITCLEAR_PAT, nullptr, nullptr, false);
        else if (start == Start::event && (is_start || is_take))
            result = is_start ? simple_event_setorpulse(env.kernel, "test", id, r(0), 0x01000000, 0, true)
                              : simple_event_waitorpoll(env.kernel, "test", id, r(0), 0x01000000, nullptr, nullptr, nullptr, true, false);
        else if (start == Start::pipe && is_start)
            result = msgpipe_send(env.kernel, "test", id, r(0), 0, &letter, 1, nullptr, false, nullptr, false, nullptr) == 1 ? 0 : -1;
        else if (start == Start::pipe && is_take)
            result = msgpipe_recv(env.kernel, "test", id, r(0), 0, &letter, 1, nullptr, false, nullptr, false, nullptr) == 1 ? 0 : -1;
        else switch (nid) {
        case 0xE6B761D1: result = semaphore_signal(env.kernel, "test", id, r(0), r(1)); break;
        case 0x0C7B834B: result = semaphore_wait(env.kernel, "test", id, r(0), r(1), Ptr<SceUInt32>(r(2)).get(env.mem), false); break;
        case 0x4CB87CA7: result = eventflag_clear(env.kernel, "test", r(0), r(1)); break;
        case 0xEC94DFF7: result = eventflag_set(env.kernel, "test", id, r(0), r(1)); break;
        case 0x83C0E2AF: {
            const Ptr<SceUInt32> timeout = *Ptr<Ptr<SceUInt32>>(read_sp(cpu)).get(env.mem);
            result = eventflag_wait(env.kernel, "test", id, r(0), r(1), r(2), Ptr<SceUInt32>(r(3)).get(env.mem), timeout.get(env.mem), false);
            break;
        }
        default: ADD_FAILURE() << std::hex << nid;
        }
        write_reg(cpu, 0, result);
    };
    EXPECT_TRUE(env.kernel.init(env.mem, call, true));
    init_import_code(env, calls_in_jit);
    const Address program = alloc(env.mem, 4096, "wake order");
    std::memcpy(Ptr<void>(program).get(env.mem), WAKE_ORDER_PROGRAM, sizeof(WAKE_ORDER_PROGRAM));
    *Ptr<uint32_t>(program + BUSY_AT).get(env.mem) = busy;
    SceUID &start_object = *Ptr<SceUID>(program + SEMAPHORE_AT).get(env.mem);
    switch (start) {
    case Start::semaphore: start_object = semaphore_create(env.kernel, "test", "start", 0, 0, 0, 2); break;
    case Start::event_flag: start_object = eventflag_create(env.kernel, "test", 0, "start", 0, 0); break;
    case Start::event: start_object = simple_event_create(env.kernel, env.mem, "test", "start", 0, SCE_KERNEL_EVENT_ATTR_AUTO_RESET, 0); break;
    case Start::pipe: start_object = msgpipe_create(env.kernel, "test", "start", 0, 0, 4096); break;
    }
    EXPECT_GT(start_object, 0);
    *Ptr<SceUID>(program + FLAG_AT).get(env.mem) = eventflag_create(env.kernel, "test", 0, "drawn", 0, 0);

    cpu_set_t before, one;
    CPU_ZERO(&before);
    EXPECT_EQ(sched_getaffinity(0, sizeof(before), &before), 0);
    CPU_ZERO(&one);
    CPU_SET(sched_getcpu(), &one);
    EXPECT_EQ(sched_setaffinity(0, sizeof(one), &one), 0); // the threads made now get it from this one
    const auto worker = env.kernel.create_thread(env.mem, "draws", Ptr<const void>(program + WORKER_AT));
    const auto waker = env.kernel.create_thread(env.mem, "main", Ptr<const void>(program));
    EXPECT_EQ(sched_setaffinity(0, sizeof(before), &before), 0);

    EXPECT_EQ(worker->start(work, {}), 0);
    EXPECT_EQ(waker->start(rounds, {}), 0);
    {
        std::unique_lock lock(waker->mutex);
        EXPECT_TRUE(waker->status_cond.wait_for(lock, std::chrono::seconds(60), [&] { return waker->status == ThreadStatus::dormant; }));
    }
    const uint32_t lost = waker->returned_value;
    uint32_t given_up[4];
    for (int i = 0; i < 4; i++)
        given_up[i] = lab_waker_given_up(i);
    if (lost)
        printf("[  ORDER   ] the waker was gone %u, had been on a processor %u, ran %u, was waited for too long %u\n", given_up[0], given_up[1], given_up[2], given_up[3]);
    env.kernel.process_exit();
    guest_sched_reset_process();
    init_import_code(env, false);
    deinit_mem(env.mem);
    return lost;
}
} // namespace

// short work, about a millisecond of it, and nothing at all
TEST(KernelWakeOrder, the_waker_goes_on_before_the_work_of_the_woken_thread_is_done) {
    for (const uint32_t work : { 1u, 20000u, 1000000u })
        EXPECT_EQ(lost_signals(false, work > 100000 ? 500 : 4000, work), 0u) << work;
}

TEST(KernelWakeOrder, the_same_with_the_calls_inside_the_jit) {
    for (const uint32_t work : { 1u, 20000u, 1000000u })
        EXPECT_EQ(lost_signals(true, work > 100000 ? 500 : 4000, work), 0u) << work;
}

// Every block of the program is new to the JIT in the first round: the waker may be at work for it a good while before its next call.
TEST(KernelWakeOrder, the_first_time_of_all_is_no_different) {
    for (const uint32_t work : { 1u, 200000u, 1000000u, 3000000u }) {
        uint32_t lost = 0;
        for (int i = 0; i < 40; i++)
            lost += lost_signals(i % 2, 1, work);
        EXPECT_EQ(lost, 0u) << work;
    }
}

// The worker is still busy as the word to draw comes: it never waits, so nobody wakes it. It takes the word and would be done with the frame
// before its waker has cleared the flag.
TEST(KernelWakeOrder, one_that_did_not_have_to_wait_is_no_different) {
    for (const Start start : { Start::semaphore, Start::event_flag, Start::event, Start::pipe }) {
        EXPECT_EQ(lost_signals(false, 500, 1, 200000, start), 0u) << static_cast<int>(start);
        EXPECT_EQ(lost_signals(false, 500, 200000, 200000, start), 0u) << static_cast<int>(start);
    }
    EXPECT_EQ(lost_signals(true, 500, 1, 200000), 0u);
    EXPECT_EQ(lost_signals(true, 500, 200000, 200000), 0u);
}
