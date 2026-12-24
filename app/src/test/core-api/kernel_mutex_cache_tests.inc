// Run with the real synchronization helper in both host and shared-core
// targets.
TEST(KernelMutexCache, cached_mutex_does_not_retain_guest_stack_owner) {
    KernelLifecycleEnv env;
    auto owner = lifecycle_thread(env, 11);
    std::weak_ptr<ThreadState> weak_owner = owner;
    auto object = std::make_shared<Mutex>(0);
    object->owner = owner->id;
    env.kernel.mutexes.emplace(4001, object);
    ASSERT_EQ(mutex_get(env.kernel, "test", 11, 4001, SyncWeight::Heavy), object);
    env.kernel.mutexes.clear();
    env.kernel.threads.clear();
    object.reset();
    owner.reset();
    EXPECT_TRUE(weak_owner.expired());
}
TEST(KernelMutexCache,
    equal_uids_in_distinct_kernels_resolve_to_their_own_object) {
    KernelLifecycleEnv first;
    KernelLifecycleEnv second;
    auto old_object = std::make_shared<Mutex>(0);
    auto new_object = std::make_shared<Mutex>(0);
    first.kernel.mutexes.emplace(4002, old_object);
    second.kernel.mutexes.emplace(4002, new_object);
    ASSERT_EQ(mutex_get(first.kernel, "test", 1, 4002, SyncWeight::Heavy),
        old_object);
    EXPECT_EQ(mutex_get(second.kernel, "test", 1, 4002, SyncWeight::Heavy),
        new_object);
}
TEST(KernelMutexCache,
    shutdown_generation_invalidates_reused_uid_with_old_object_alive) {
    KernelLifecycleEnv env;
    auto old_object = std::make_shared<Mutex>(0);
    auto new_object = std::make_shared<Mutex>(0);
    env.kernel.mutexes.emplace(4003, old_object);
    ASSERT_EQ(mutex_get(env.kernel, "test", 1, 4003, SyncWeight::Heavy),
        old_object);
    env.kernel.sync_cache_generation.fetch_add(1);
    env.kernel.mutexes.at(4003) = new_object;
    EXPECT_EQ(mutex_get(env.kernel, "test", 1, 4003, SyncWeight::Heavy),
        new_object);
}

// What the calls inside translated code do: the thread remembers its mutexes itself
TEST(KernelMutexCache, mutexes_taken_at_once_are_those_of_the_registry) {
    KernelLifecycleEnv env;
    auto thread = lifecycle_thread(env, 21), other = lifecycle_thread(env, 22);
    const auto add = [&](SceUID uid) {
        auto object = std::make_shared<Mutex>(0);
        object->uid = uid;
        env.kernel.mutexes[uid] = object;
        return object;
    };
    const auto lock = [&](ThreadState &who, SceUID uid) { return mutex_lock_at_once(env.kernel, env.mem, who, uid, 1, SyncWeight::Heavy); };
    const auto unlock = [&](ThreadState &who, SceUID uid) { return mutex_unlock_at_once(env.kernel, env.mem, who, uid, 1, SyncWeight::Heavy); };
    // two that share a place in the memory of the thread
    const SceUID first_uid = 5000, second_uid = 5000 + static_cast<SceUID>(thread->recent_objects.size());
    const auto first = add(first_uid), second = add(second_uid);
    for (int round = 0; round < 3; round++) {
        ASSERT_TRUE(lock(*thread, first_uid));
        ASSERT_TRUE(lock(*thread, second_uid));
        EXPECT_EQ(first->owner, 21);
        EXPECT_EQ(second->owner, 21);
        EXPECT_FALSE(lock(*other, first_uid));
        EXPECT_FALSE(unlock(*other, first_uid));
        EXPECT_FALSE(lock(*thread, first_uid)); // not recursive: the slow way reports it
        ASSERT_TRUE(unlock(*thread, second_uid));
        ASSERT_TRUE(unlock(*thread, first_uid));
        EXPECT_EQ(first->owner, 0);
        EXPECT_EQ(first->lock_count, 0);
    }
    EXPECT_FALSE(lock(*thread, 5001));
    // a light mutex is another thing than a heavy one with this uid
    EXPECT_FALSE(mutex_lock_at_once(env.kernel, env.mem, *thread, first_uid, 1, SyncWeight::Light));
    // deleted
    ASSERT_TRUE(lock(*thread, first_uid));
    ASSERT_TRUE(unlock(*thread, first_uid));
    ASSERT_EQ(mutex_delete(env.kernel, "test", 21, first_uid, SyncWeight::Heavy), SCE_KERNEL_OK);
    EXPECT_FALSE(lock(*thread, first_uid));
    // the same uid in the next process of the kernel
    const auto next = add(second_uid);
    env.kernel.sync_cache_generation.fetch_add(1);
    ASSERT_TRUE(lock(*thread, second_uid));
    EXPECT_EQ(next->owner, 21);
    EXPECT_EQ(second->owner, 0);
}

// More mutexes than a thread has places for: it gets more places, and every mutex stays the one of the registry
TEST(KernelMutexCache, a_thread_with_many_mutexes_gets_more_places) {
    KernelLifecycleEnv env;
    auto thread = lifecycle_thread(env, 23);
    constexpr int count = 1000;
    std::vector<std::shared_ptr<Mutex>> objects;
    for (int i = 0; i < count; i++) {
        objects.push_back(std::make_shared<Mutex>(0));
        objects.back()->uid = 9000 + i;
        env.kernel.mutexes[9000 + i] = objects.back();
    }
    for (int round = 0; round < 6; round++) {
        for (int i = 0; i < count; i++) {
            ASSERT_TRUE(mutex_lock_at_once(env.kernel, env.mem, *thread, 9000 + i, 1, SyncWeight::Heavy));
            ASSERT_EQ(objects[i]->owner, 23);
            ASSERT_TRUE(mutex_unlock_at_once(env.kernel, env.mem, *thread, 9000 + i, 1, SyncWeight::Heavy));
        }
    }
    EXPECT_EQ(thread->recent_objects.size(), 1024u);
    EXPECT_LE(thread->recent_objects_pushed_out, 1024u);
    for (int i = 0; i < count; i++)
        ASSERT_EQ(mutex_delete(env.kernel, "test", 23, 9000 + i, SyncWeight::Heavy), SCE_KERNEL_OK);
    EXPECT_FALSE(mutex_lock_at_once(env.kernel, env.mem, *thread, 9500, 1, SyncWeight::Heavy));
}

TEST(KernelMutexCache, semaphores_taken_and_given_at_once) {
    KernelLifecycleEnv env;
    auto thread = lifecycle_thread(env, 31);
    auto semaphore = std::make_shared<Semaphore>(0);
    semaphore->uid = 700;
    semaphore->val = 1;
    semaphore->max = 2;
    env.kernel.semaphores[700] = semaphore;
    EXPECT_TRUE(semaphore_wait_at_once(env.kernel, *thread, 700, 1));
    EXPECT_FALSE(semaphore_wait_at_once(env.kernel, *thread, 700, 1)); // it would wait
    EXPECT_EQ(semaphore->val, 0);
    EXPECT_TRUE(semaphore_signal_at_once(env.kernel, *thread, 700, 2));
    EXPECT_FALSE(semaphore_signal_at_once(env.kernel, *thread, 700, 1)); // too many: the slow way reports it
    EXPECT_EQ(semaphore->val, 2);
    // the same number among the event flags is another object, or none
    EXPECT_FALSE(eventflag_set_at_once(env.kernel, *thread, 700, 1));
    EXPECT_TRUE(semaphore_wait_at_once(env.kernel, *thread, 700, 2));
    ASSERT_EQ(semaphore_delete(env.kernel, "test", 31, 700), SCE_KERNEL_OK);
    EXPECT_FALSE(semaphore_signal_at_once(env.kernel, *thread, 700, 1));
}

TEST(KernelMutexCache, event_flags_at_once) {
    KernelLifecycleEnv env;
    auto thread = lifecycle_thread(env, 32);
    auto event = std::make_shared<EventFlag>(0);
    event->uid = 701;
    event->flags = 0b1010;
    env.kernel.eventflags[701] = event;
    SceUInt32 bits = 77;
    EXPECT_FALSE(eventflag_wait_at_once(env.kernel, *thread, 701, 0b0110, 0, &bits)); // all of them
    EXPECT_EQ(bits, 77);
    EXPECT_TRUE(eventflag_wait_at_once(env.kernel, *thread, 701, 0b0110, SCE_EVENT_WAITOR | SCE_EVENT_WAITCLEAR_PAT, &bits));
    EXPECT_EQ(bits, 0b1010);
    EXPECT_EQ(event->flags, 0b1000);
    EXPECT_TRUE(eventflag_set_at_once(env.kernel, *thread, 701, 0b0001));
    EXPECT_TRUE(eventflag_wait_at_once(env.kernel, *thread, 701, 0b1001, SCE_EVENT_WAITCLEAR, nullptr));
    EXPECT_EQ(event->flags, 0);
    EXPECT_TRUE(eventflag_set_at_once(env.kernel, *thread, 701, 0b1111));
    EXPECT_TRUE(eventflag_clear_at_once(env.kernel, *thread, 701, 0b0100));
    EXPECT_EQ(event->flags, 0b0100);
}
