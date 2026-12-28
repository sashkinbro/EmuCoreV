// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later
// What a real console answered (lab programs twin1, twin6, twin8, twin15, twin55).
// Include after kernel_lifecycle_tests.inc in the shared or host harness.

#define EXPECT_ANSWER(call, answer) EXPECT_EQ(static_cast<uint32_t>(call), answer##u)

TEST(KernelConsoleAnswers, semaphore_counts_and_attributes) {
    KernelLifecycleEnv env;
    lifecycle_thread(env, 1);
    const auto create = [&](const SceUInt attr, const int count, const int max) { return semaphore_create(env.kernel, "test", "s", 1, attr, count, max); };
    EXPECT_ANSWER(create(0, 2, 1), 0x8002000F);
    EXPECT_ANSWER(create(0, 0, 0), 0x8002000F);
    EXPECT_ANSWER(create(0, -1, 1), 0x8002000F);
    for (int bit = 0; bit < 32; ++bit)
        EXPECT_EQ(create(1u << bit, 0, 1) >= 0, bit == 7 || bit == 13) << bit;
    const auto id = create(0, 1, 3);
    SceUInt32 time = 1000;
    for (const int count : { 0, -1, 4 })
        EXPECT_ANSWER(semaphore_wait(env.kernel, "test", 1, id, count, &time, false), 0x8002000F);
    EXPECT_EQ(time, 1000u);
    EXPECT_EQ(semaphore_wait(env.kernel, "test", 1, id, 1, &time, false), 0);
    EXPECT_ANSWER(semaphore_wait(env.kernel, "test", 1, id, 1, &time, false), 0x80028005);
    EXPECT_EQ(time, 0u);
}

// Escape Plan (SDK 1.03) asks the function of old games for a highest count of 0 and stops at its start when it is refused (twin55)
TEST(KernelConsoleAnswers, the_old_function_takes_a_highest_count_of_0) {
    KernelLifecycleEnv env;
    lifecycle_thread(env, 1);
    const auto create = [&](const int count, const int max) { return semaphore_create(env.kernel, "test", "s", 1, 0, count, max, true); };
    EXPECT_ANSWER(create(1, 0), 0x8002000F);
    EXPECT_ANSWER(create(0, -1), 0x8002000F);
    EXPECT_ANSWER(create(-1, 1), 0x8002000F);
    EXPECT_ANSWER(create(2, 1), 0x8002000F);
    const auto id = create(0, 0);
    ASSERT_GT(id, 0);
    EXPECT_ANSWER(semaphore_signal(env.kernel, "test", 1, id, 1, true), 0x80028103);
    SceUInt32 time = 1000;
    EXPECT_ANSWER(semaphore_wait(env.kernel, "test", 1, id, 1, &time, false), 0x8002000F);
    EXPECT_EQ(semaphore_delete(env.kernel, "test", 1, id), 0);
}

// sysmodule.skprx makes its lock with 0x8000: refused like a game's, every sceSysmodule call of every game failed
TEST(KernelConsoleAnswers, a_module_of_the_firmware_gets_its_mutex) {
    KernelLifecycleEnv env;
    lifecycle_thread(env, 1);
    EXPECT_ANSWER(mutex_create(env.kernel, env.mem, "test", "game", 1, 0x8000, 0, {}, SyncWeight::Heavy), 0x8002000E);
    EXPECT_GT(mutex_create(env.kernel, env.mem, "test", "SceSysmodule", 1, mutex_attr_of_firmware(0x8000), 0, {}, SyncWeight::Heavy), 0);
}

TEST(KernelConsoleAnswers, semaphore_serves_the_next_when_the_first_gives_up) {
    KernelLifecycleEnv env;
    const auto first = lifecycle_thread(env, 1), second = lifecycle_thread(env, 2);
    lifecycle_thread(env, 3);
    const auto id = semaphore_create(env.kernel, "test", "s", 1, 0, 1, 9);
    const auto semaphore = env.kernel.semaphores.at(id);
    auto needs_two = lifecycle_async(first, [&] { SceUInt32 time = 100000; return semaphore_wait(env.kernel, "test", 1, id, 2, &time, false); });
    ASSERT_TRUE(lifecycle_queued(semaphore));
    // there is enough for it, but nobody goes past a thread that waits already
    EXPECT_FALSE(semaphore_wait_at_once(env.kernel, *second, id, 1));
    auto needs_one = lifecycle_async(second, [&] { return semaphore_wait(env.kernel, "test", 2, id, 1, nullptr, false); });
    ASSERT_EQ(needs_two.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    EXPECT_ANSWER(needs_two.get(), 0x80028005);
    const bool served = needs_one.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    EXPECT_TRUE(served);
    if (!served)
        semaphore_signal(env.kernel, "test", 3, id, 5);
    EXPECT_EQ(needs_one.get(), 0);
    EXPECT_EQ(semaphore->val, 0);
}

TEST(KernelConsoleAnswers, event_flag_patterns_and_modes) {
    KernelLifecycleEnv env;
    const auto thread = lifecycle_thread(env, 1);
    EXPECT_ANSWER(eventflag_create(env.kernel, "test", 1, "e", 0x10000, 0), 0x8002000E);
    const auto id = eventflag_create(env.kernel, "test", 1, "e", 0, 5);
    SceUInt32 bits = 0x77, time = 1000;
    EXPECT_ANSWER(eventflag_wait(env.kernel, "test", 1, id, 0, 0, &bits, &time, false), 0x80020005);
    EXPECT_EQ(bits, 0u);
    for (const SceUInt32 mode : { 8u, 6u }) {
        bits = 0x77;
        EXPECT_ANSWER(eventflag_wait(env.kernel, "test", 1, id, 1, mode, &bits, &time, false), 0x80020010);
        EXPECT_EQ(bits, 0u);
        EXPECT_FALSE(eventflag_wait_at_once(env.kernel, *thread, id, 1, mode, &bits));
    }
    EXPECT_FALSE(eventflag_wait_at_once(env.kernel, *thread, id, 0, 0, &bits));
    EXPECT_EQ(eventflag_wait(env.kernel, "test", 1, id, 1, 0, &bits, &time, false), 0);
    EXPECT_EQ(bits, 5u);
}

TEST(KernelConsoleAnswers, mutex_overflow_and_the_end_of_its_owner) {
    KernelLifecycleEnv env;
    lifecycle_memory(env);
    lifecycle_thread(env, 1);
    const auto waiter = lifecycle_thread(env, 2);
    const auto recursive = mutex_create(env.kernel, env.mem, "test", "m", 1, SCE_KERNEL_MUTEX_ATTR_RECURSIVE, 0, Ptr<SceKernelLwMutexWork>{}, SyncWeight::Heavy);
    EXPECT_EQ(mutex_lock(env.kernel, env.mem, "test", 1, recursive, 0x7FFFFFFF, nullptr, SyncWeight::Heavy, false), 0);
    EXPECT_ANSWER(mutex_lock(env.kernel, env.mem, "test", 1, recursive, 1, nullptr, SyncWeight::Heavy, false), 0x80028143);
    EXPECT_EQ(mutex_unlock(env.kernel, env.mem, "test", 1, recursive, 0x7FFFFFFE, SyncWeight::Heavy), 0);
    EXPECT_ANSWER(mutex_unlock(env.kernel, env.mem, "test", 1, recursive, 2, SyncWeight::Heavy), 0x80028144);
    const auto mutex = env.kernel.mutexes.at(recursive);
    auto waiting = lifecycle_async(waiter, [&] { return mutex_lock(env.kernel, env.mem, "test", 2, recursive, 1, nullptr, SyncWeight::Heavy, false); });
    ASSERT_TRUE(lifecycle_queued(mutex));
    mutexes_of_ended_thread(env.kernel, 1);
    ASSERT_EQ(waiting.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    EXPECT_EQ(waiting.get(), 0);
    EXPECT_EQ(mutex->owner, 2);
    mutexes_of_ended_thread(env.kernel, 2);
    EXPECT_EQ(mutex->owner, 0);
}

TEST(KernelConsoleAnswers, message_pipes_refuse_no_room_and_unknown_modes) {
    KernelLifecycleEnv env;
    lifecycle_thread(env, 1);
    EXPECT_ANSWER(msgpipe_create(env.kernel, "test", "p", 1, 0, 0), 0x8002000B);
    const auto id = msgpipe_create(env.kernel, "test", "p", 1, 0, 100);
    ASSERT_GE(id, 0);
    char byte = 0;
    SceUInt32 time = 1000;
    EXPECT_ANSWER(msgpipe_recv(env.kernel, "test", 1, id, 4, &byte, 1, &time, false, nullptr, false), 0x80020010);
    EXPECT_ANSWER(msgpipe_send(env.kernel, "test", 1, id, 5, &byte, 1, &time, false, nullptr, false), 0x80020010);
}

TEST(KernelConsoleAnswers, a_more_important_thread_is_first_only_in_a_queue_by_priority) {
    KernelLifecycleEnv env;
    const auto first = lifecycle_thread(env, 1), second = lifecycle_thread(env, 2);
    first->priority = 110;
    second->priority = 100;
    for (const SceUInt32 attr : { 0u, static_cast<SceUInt32>(SCE_KERNEL_ATTR_TH_PRIO) }) {
        const auto id = semaphore_create(env.kernel, "test", "s", 1, attr, 1, 9);
        const auto semaphore = env.kernel.semaphores.at(id);
        auto needs_two = lifecycle_async(first, [&] { SceUInt32 time = 3000000; return semaphore_wait(env.kernel, "test", 1, id, 2, &time, false); });
        ASSERT_TRUE(lifecycle_queued(semaphore));
        EXPECT_EQ(semaphore_wait_at_once(env.kernel, *second, id, 1), attr != 0);
        EXPECT_EQ(semaphore_signal(env.kernel, "test", 2, id, 2), 0);
        EXPECT_EQ(lifecycle_result(needs_two, first), 0);
        EXPECT_EQ(semaphore_delete(env.kernel, "test", 2, id), 0);
    }
}

// Measured with the same program under several SDK versions: only an old one may take from a semaphore with a negative signal.
TEST(KernelConsoleAnswers, a_negative_signal_is_refused_where_the_console_refuses_it) {
    KernelLifecycleEnv env;
    const auto thread = lifecycle_thread(env, 1);
    const auto id = semaphore_create(env.kernel, "test", "s", 1, 0, 2, 4);
    EXPECT_FALSE(semaphore_signal_at_once(env.kernel, *thread, id, -1)); // the quick way leaves it to the one that knows the program
    EXPECT_EQ(semaphore_signal(env.kernel, "test", 1, id, -1, false), SCE_KERNEL_ERROR_ILLEGAL_COUNT);
    EXPECT_EQ(env.kernel.semaphores.at(id)->val, 2);
    EXPECT_EQ(semaphore_signal(env.kernel, "test", 1, id, 4, false), SCE_KERNEL_ERROR_SEMA_OVF);
    EXPECT_EQ(semaphore_signal(env.kernel, "test", 1, id, -1, true), 0);
    EXPECT_EQ(env.kernel.semaphores.at(id)->val, 1);
}

namespace {
struct PipeEnv : KernelLifecycleEnv {
    ThreadStatePtr first = lifecycle_thread(*this, 1), second = lifecycle_thread(*this, 2), third = lifecycle_thread(*this, 3);
    SceUID id = msgpipe_create(kernel, "test", "p", 3, 0, 100);
    MsgPipePtr pipe = kernel.msgpipes.at(id);
    SceSize out[2] = { 77, 77 };

    SceInt32 give(SceSize size, SceUInt32 mode = 1) {
        const std::vector<char> bytes(size + 1, 'x');
        return static_cast<SceInt32>(msgpipe_send(kernel, "test", 3, id, mode | SCE_KERNEL_MSG_PIPE_MODE_DONT_WAIT, bytes.data(), size, nullptr, false, &out[0]));
    }
    SceInt32 take(SceSize size, SceUInt32 mode = 1) {
        std::vector<char> bytes(size + 1);
        return static_cast<SceInt32>(msgpipe_recv(kernel, "test", 3, id, mode | SCE_KERNEL_MSG_PIPE_MODE_DONT_WAIT, bytes.data(), size, nullptr, false, &out[0]));
    }
    bool waiting(std::size_t senders, std::size_t receivers) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (std::chrono::steady_clock::now() < deadline) {
            {
                const std::lock_guard guard(pipe->mutex);
                if (pipe->senders.size() == senders && pipe->receivers.size() == receivers)
                    return true;
            }
            std::this_thread::yield();
        }
        return false;
    }
};
} // namespace

TEST(KernelConsoleAnswers, a_message_pipe_that_does_not_wait) {
    PipeEnv env;
    EXPECT_ANSWER(env.take(16, 0), 0x80028223);
    EXPECT_EQ(env.out[0], 0u);
    EXPECT_EQ(env.give(90), 90);
    EXPECT_EQ(env.give(20, 0), 10); // as much as there is room for
    env.out[0] = 77;
    EXPECT_ANSWER(env.give(8, 1), 0x80028222);
    EXPECT_EQ(env.out[0], 77u);
    EXPECT_ANSWER(env.give(8, 0), 0x80028222);
    EXPECT_EQ(env.out[0], 0u);
    EXPECT_ANSWER(env.take(101), 0x8002000B);
    EXPECT_ANSWER(env.take(0, 0), 0x80028223);
    EXPECT_EQ(env.take(100, 0), 100);
}

TEST(KernelConsoleAnswers, one_message_for_two_waiting_threads) {
    PipeEnv env;
    const auto receive = [&](SceUID thread, SceSize size) { return [&env, thread, size] {
        SceUInt32 time = 3000000;
        std::vector<char> bytes(size);
        return static_cast<SceInt32>(msgpipe_recv(env.kernel, "test", thread, env.id, SCE_KERNEL_MSG_PIPE_MODE_FULL, bytes.data(), size, &time, false));
    }; };
    auto first = lifecycle_async(env.first, receive(1, 4));
    ASSERT_TRUE(env.waiting(0, 1));
    auto second = lifecycle_async(env.second, receive(2, 4));
    ASSERT_TRUE(env.waiting(0, 2));
    EXPECT_EQ(env.give(8), 8);
    EXPECT_EQ(lifecycle_result(first, env.first), 4);
    EXPECT_EQ(lifecycle_result(second, env.second), 4);

    // and one free place for two waiting senders
    EXPECT_EQ(env.give(100), 100);
    const auto send = [&](SceUID thread) { return [&env, thread] {
        const std::array<char, 30> bytes{};
        return static_cast<SceInt32>(msgpipe_send(env.kernel, "test", thread, env.id, SCE_KERNEL_MSG_PIPE_MODE_FULL, bytes.data(), 30, nullptr, false));
    }; };
    auto third = lifecycle_async(env.first, send(1));
    ASSERT_TRUE(env.waiting(1, 0));
    auto fourth = lifecycle_async(env.second, send(2));
    ASSERT_TRUE(env.waiting(2, 0));
    EXPECT_EQ(env.take(70), 70);
    EXPECT_EQ(lifecycle_result(third, env.first), 30);
    EXPECT_EQ(lifecycle_result(fourth, env.second), 30);
    EXPECT_EQ(env.pipe->data_buffer.Used(), 90u);
}

TEST(KernelConsoleAnswers, the_first_in_the_line_gets_the_bytes_also_when_it_waits_for_more) {
    PipeEnv env;
    std::array<char, 64> bytes{};
    SceSize got = 77;
    SceUInt32 time = 100000;
    auto first = lifecycle_async(env.first, [&] { return static_cast<SceInt32>(msgpipe_recv(env.kernel, "test", 1, env.id, SCE_KERNEL_MSG_PIPE_MODE_FULL, bytes.data(), 64, &time, false, &got)); });
    ASSERT_TRUE(env.waiting(0, 1));
    char byte = 0;
    auto second = lifecycle_async(env.second, [&] { return static_cast<SceInt32>(msgpipe_recv(env.kernel, "test", 2, env.id, SCE_KERNEL_MSG_PIPE_MODE_FULL, &byte, 1, nullptr, false)); });
    ASSERT_TRUE(env.waiting(0, 2));
    EXPECT_EQ(env.give(8), 8);
    EXPECT_EQ(env.pipe->data_buffer.Used(), 0u);
    EXPECT_ANSWER(lifecycle_result(first, env.first), 0x80028005);
    EXPECT_EQ(got, 8u);
    EXPECT_EQ(time, 0u);
    EXPECT_EQ(bytes[7], 'x');
    EXPECT_EQ(env.give(1), 1);
    EXPECT_EQ(lifecycle_result(second, env.second), 1);
}

TEST(KernelConsoleAnswers, events_have_eight_bits_for_a_program) {
    KernelLifecycleEnv env;
    lifecycle_thread(env, 1);
    EXPECT_ANSWER(simple_event_create(env.kernel, env.mem, "test", "e", 1, 0, 1), 0x8002000D);
    for (const bool auto_reset : { false, true }) {
        const auto id = simple_event_create(env.kernel, env.mem, "test", "e", 1, auto_reset ? SCE_KERNEL_EVENT_ATTR_AUTO_RESET : 0, 0);
        ASSERT_GE(id, 0);
        SceUInt32 bits = 77;
        SceUInt64 data = 5;
        const auto poll = [&](SceUInt32 pattern) { return simple_event_waitorpoll(env.kernel, "test", 1, id, pattern, &bits, &data, nullptr, false, false); };
        EXPECT_ANSWER(poll(1), 0x80028202);
        EXPECT_EQ(bits, 0u);
        EXPECT_EQ(data, 0u);
        EXPECT_ANSWER(simple_event_setorpulse(env.kernel, "test", 1, id, 1, 7, true), 0x8002000D);
        EXPECT_ANSWER(simple_event_clear(env.kernel, "test", 1, id, 0xFFFFFFFF), 0x8002000D);
        EXPECT_EQ(simple_event_setorpulse(env.kernel, "test", 1, id, 0x81000000, 0x44, true), 0);
        EXPECT_EQ(poll(0x01000000), 0);
        EXPECT_EQ(bits, 0x01000000u);
        EXPECT_EQ(data, 0x44u);
        EXPECT_EQ(poll(0xFFFFFFFF), 0);
        EXPECT_EQ(bits, auto_reset ? 0x80000004u : 0x81000004u);
        EXPECT_EQ(data, auto_reset ? 0u : 0x44u);
        EXPECT_EQ(simple_event_clear(env.kernel, "test", 1, id, 0), 0);
        EXPECT_ANSWER(poll(0xFFFFFFFF), 0x80028202);
        EXPECT_EQ(bits, 0u);
        EXPECT_EQ(simple_event_delete(env.kernel, "test", 1, id), 0);
        EXPECT_ANSWER(simple_event_delete(env.kernel, "test", 1, id), 0x80028261);
        EXPECT_ANSWER(simple_event_setorpulse(env.kernel, "test", 1, id, 0, 0, true), 0x80028201);
    }
}

TEST(KernelConsoleAnswers, a_lock_for_reading_and_writing) {
    KernelLifecycleEnv env;
    lifecycle_memory(env);
    lifecycle_thread(env, 1);
    const auto waiter = lifecycle_thread(env, 2);
    const auto id = rwlock_create(env.kernel, env.mem, "test", "r", 1, 0);
    ASSERT_GE(id, 0);
    SceUInt32 time = 1000;
    const auto lock = [&](SceUID thread, bool is_write) { time = 1000; return rwlock_lock(env.kernel, env.mem, "test", thread, id, &time, is_write, false); };
    const auto unlock = [&](SceUID thread, bool is_write) { return rwlock_unlock(env.kernel, env.mem, "test", thread, id, is_write); };
    EXPECT_ANSWER(unlock(1, false), 0x800281E5);
    EXPECT_ANSWER(unlock(1, true), 0x800281E4);
    EXPECT_EQ(lock(1, false), 0);
    EXPECT_ANSWER(lock(1, true), 0x80028005);
    EXPECT_EQ(time, 0u);
    EXPECT_EQ(unlock(2, false), 0); // the readers have no names
    EXPECT_EQ(lock(1, true), 0);
    EXPECT_ANSWER(lock(1, true), 0x800281E2);
    EXPECT_ANSWER(lock(1, false), 0x800281E6);
    EXPECT_EQ(time, 1000u);
    EXPECT_ANSWER(unlock(1, false), 0x800281E7);
    const auto object = env.kernel.rwlocks.at(id);
    auto waiting = lifecycle_async(waiter, [&] { return rwlock_lock(env.kernel, env.mem, "test", 2, id, nullptr, false, false); });
    ASSERT_TRUE(lifecycle_queued(object));
    rwlocks_of_ended_thread(env.kernel, 1); // the writer ends: the lock is free
    ASSERT_EQ(waiting.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    EXPECT_EQ(waiting.get(), 0);
    rwlocks_of_ended_thread(env.kernel, 2); // a reader ends: its read stays
    EXPECT_EQ(object->readers, 1);
    EXPECT_EQ(rwlock_delete(env.kernel, env.mem, "test", 1, id), 0);
    EXPECT_ANSWER(rwlock_delete(env.kernel, env.mem, "test", 1, id), 0x800281E1);
}
