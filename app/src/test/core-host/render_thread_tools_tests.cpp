// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/command_ring.h>
#include <renderer/vulkan/guest_span_set.h>
#include <renderer/vulkan/recent_entries.h>
#include <renderer/vulkan/stencil_once.h>
#include <threads/recycler.h>
#include <vkutil/few.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <thread>
#include <vector>

TEST(Recycler, NobodyEverGetsAUsedOne) {
    struct Pool {
        int id = 0;
        bool used = false;
    };
    std::atomic<int> cleaned{ 0 };
    Recycler<Pool> recycler;
    recycler.start([&](Pool &pool) { pool.used = false; cleaned++; }, { Pool{ 3, false } });
    std::vector<Pool> frames{ { 0 }, { 1 }, { 2 } };
    for (int i = 0; i < 20000; i++) {
        Pool &frame = frames[i % 3];
        frame.used = true;
        frame = recycler.exchange(frame);
        ASSERT_FALSE(frame.used);
        ASSERT_EQ(std::set<int>({ frames[0].id, frames[1].id, frames[2].id }).size(), 3u);
    }
    const std::vector<Pool> left = recycler.stop();
    ASSERT_EQ(left.size(), 1u);
    EXPECT_EQ(left[0].id + frames[0].id + frames[1].id + frames[2].id, 6);
    EXPECT_GE(cleaned.load(), 19999);
    // without the thread the caller cleans it
    frames[0].used = true;
    EXPECT_FALSE(recycler.exchange(frames[0]).used);
}

TEST(CommandRing, HandsOutEachOnlyOnceUntilItComesBack) {
    renderer::CommandRing ring;
    std::set<renderer::Command *> all;
    size_t most = 0; // all the rings, each twice as large as the one before
    for (size_t size = renderer::CommandRing::first_capacity; size <= renderer::CommandRing::max_capacity; size *= 2)
        most += size;
    renderer::Command *last = nullptr;
    for (size_t i = 0; i < most; i++) {
        last = ring.allocate();
        ASSERT_NE(last, nullptr);
        ASSERT_EQ(reinterpret_cast<uintptr_t>(last) % 64, 0u);
        ASSERT_TRUE(all.insert(last).second);
    }
    EXPECT_EQ(ring.allocate(), nullptr);
    ring.release(last);
    EXPECT_EQ(all.count(ring.allocate()), 1u);
    EXPECT_EQ(ring.allocate(), nullptr);
}

TEST(CommandRing, GrowsForALargeFrameAndStaysAsLarge) {
    renderer::CommandRing ring;
    std::deque<renderer::Command *> recorded;
    const auto frame = [&](const size_t commands) {
        for (size_t i = 0; i < commands; i++) {
            recorded.push_back(ring.allocate());
            ASSERT_NE(recorded.back(), nullptr);
            recorded.back()->completion_id = i;
        }
        for (size_t i = 0; i < commands; i++) {
            ASSERT_EQ(recorded.front()->completion_id, i);
            ring.release(recorded.front());
            recorded.pop_front();
        }
    };
    for (int i = 0; i < 5; i++)
        frame(renderer::CommandRing::first_capacity);
    EXPECT_EQ(ring.capacity(), renderer::CommandRing::first_capacity);
    for (int i = 0; i < 5; i++)
        frame(50'000);
    EXPECT_EQ(ring.capacity(), 65536u);
    // what a run of commands was recorded into is one piece of memory: the render thread fetches ahead by that
    renderer::Command *const one = ring.allocate();
    EXPECT_TRUE(ring.allocate() == one + 1 || one - ring.allocate() > 0);
}

TEST(CommandRing, TwoThreads) {
    renderer::CommandRing ring;
    constexpr uint64_t total = 1'000'000;
    std::atomic<renderer::Command *> list{ nullptr };
    renderer::Command head;
    std::atomic<uint64_t> recorded{ 0 };
    std::atomic<bool> grown{ false };
    std::vector<renderer::Command *> order(total);
    std::thread guest([&] {
        for (uint64_t i = 0; i < total; i++) {
            renderer::Command *command;
            while (!(command = ring.allocate()))
                std::this_thread::yield();
            EXPECT_EQ(command->flags, 0);
            command->completion_id = i;
            order[i] = command;
            recorded.store(i + 1, std::memory_order_release);
            if (ring.capacity() == renderer::CommandRing::max_capacity)
                grown.store(true, std::memory_order_relaxed);
        }
    });
    uint64_t wrong = 0;
    for (uint64_t i = 0; i < total; i++) {
        while (recorded.load(std::memory_order_acquire) <= i)
            std::this_thread::yield();
        wrong += order[i]->completion_id != i;
        ring.release(order[i]);
        // so slow at first that the ring has to grow while both are at work
        if (!grown.load(std::memory_order_relaxed) && i % 64 == 0)
            std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
    guest.join();
    EXPECT_EQ(wrong, 0u);
}

TEST(GuestSpanSet, AnswersAsALookAtEverySpanWould) {
    std::mt19937 random(7);
    renderer::vulkan::GuestSpanSet set;
    std::vector<bool> written(4096);
    EXPECT_FALSE(set.touches(0, 4096));
    for (int i = 0; i < 600; i++) {
        const uint32_t start = random() % 4000, bytes = random() % (i % 50 ? 9 : 90);
        set.add(start, bytes);
        std::fill(written.begin() + start, written.begin() + start + bytes, true);
        for (int question = 0; question < 200; question++) {
            const uint32_t from = random() % 4000, size = 1 + random() % 40;
            ASSERT_EQ(set.touches(from, size), std::find(written.begin() + from, written.begin() + from + size, true) != written.begin() + from + size);
        }
        size_t runs = written[0];
        for (size_t at = 1; at < written.size(); at++)
            runs += written[at] && !written[at - 1];
        ASSERT_EQ(set.size(), runs) << "what touches is one span";
    }
    // the end of the address space
    renderer::vulkan::GuestSpanSet last;
    last.add(0xFFFFF000u, 0x1000);
    EXPECT_TRUE(last.touches(0xFFFFFFFFu, 4));
    EXPECT_FALSE(last.touches(0xFFFFEFFCu, 4));
}

TEST(RecentEntries, NeverGivesAnEntryThatIsGoneOrAnothersEntry) {
    std::mt19937 random(11);
    renderer::vulkan::RecentEntries<int> recent;
    std::map<uint32_t, int> map;
    size_t known = 0;
    for (int i = 0; i < 200'000; i++) {
        const uint32_t address = (random() % 9000) * 16 + 0x81000000;
        if (random() % 8 == 0) {
            if (const auto it = map.find(address); it != map.end()) {
                recent.forget(address);
                map.erase(it);
            }
            continue;
        }
        if (const int *const entry = recent.find(address)) {
            const auto it = map.find(address);
            ASSERT_NE(it, map.end());
            ASSERT_EQ(entry, &it->second);
            known++;
            continue;
        }
        recent.remember(address, &map.try_emplace(address, i).first->second);
    }
    EXPECT_GT(known, 20'000u);
    recent.forget_all();
    for (const auto &[address, _] : map)
        ASSERT_EQ(recent.find(address), nullptr);
}

TEST(Few, KeepsAllOfThemInOrder) {
    vkutil::Few<int, 4> list;
    for (int round = 0; round < 3; round++) {
        EXPECT_TRUE(list.empty());
        const int count = round == 1 ? 3 : 11;
        for (int i = 0; i < count; i++) {
            list.push_back(i);
            ASSERT_EQ(list.size(), static_cast<size_t>(i + 1));
            for (int k = 0; k <= i; k++)
                ASSERT_EQ(list[k], k);
        }
        EXPECT_EQ(std::accumulate(list.begin(), list.end(), 0), count * (count - 1) / 2);
        list.clear();
    }
}

TEST(StencilOnce, ALightTakesItsMarkAway) {
    // the part of GxmRecordState that is looked at
    struct Op {
        SceGxmStencilFunc func = SCE_GXM_STENCIL_FUNC_ALWAYS;
        SceGxmStencilOp stencil_fail = SCE_GXM_STENCIL_OP_KEEP, depth_fail = SCE_GXM_STENCIL_OP_KEEP, depth_pass = SCE_GXM_STENCIL_OP_KEEP;
    };
    struct Values {
        uint8_t compare_mask = 0xFF, write_mask = 0xFF, ref = 0;
    };
    struct {
        SceGxmTwoSidedMode two_sided = SCE_GXM_TWO_SIDED_DISABLED;
        Op front_stencil_state_op, back_stencil_state_op;
        Values front_stencil_state_values, back_stencil_state_values;
    } record;
    renderer::vulkan::StencilOnce once;
    // no stencil in use: any number of primitives may colour a pixel
    EXPECT_FALSE(once(record));
    // as The Amazing Spider-Man draws its lights: where the mark is, and the mark is gone afterwards
    record.front_stencil_state_op = { SCE_GXM_STENCIL_FUNC_EQUAL, SCE_GXM_STENCIL_OP_ZERO, SCE_GXM_STENCIL_OP_ZERO, SCE_GXM_STENCIL_OP_ZERO };
    record.front_stencil_state_values.ref = 1;
    EXPECT_TRUE(once(record));
    // the stencil keeps what it has: the mark stays
    record.front_stencil_state_values.write_mask = 0;
    EXPECT_FALSE(once(record));
    record.front_stencil_state_values.write_mask = 0xFF;
    EXPECT_TRUE(once(record));
    // the mark is 0 itself
    record.front_stencil_state_values.ref = 0;
    EXPECT_FALSE(once(record));
    record.front_stencil_state_values.ref = 1;
    // the other face counts as soon as it has a state of its own
    record.back_stencil_state_op = { SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP };
    EXPECT_TRUE(once(record));
    record.two_sided = SCE_GXM_TWO_SIDED_ENABLED;
    EXPECT_FALSE(once(record));
}

// Random states against a pixel that is drawn over and over: "once" must never be said of one that is coloured twice, and has to be said
// whenever no order of the primitives colours it twice.
TEST(StencilOnce, SaysWhatAPixelDoes) {
    using namespace renderer::vulkan;
    std::mt19937 random(20261227);
    const auto below = [&](const uint32_t n) { return static_cast<uint32_t>(random() % n); };
    const auto mask = [&]() { return static_cast<uint8_t>(below(3) ? 0xFF : random()); };
    uint32_t once_count = 0;
    for (int round = 0; round < 3000; round++) {
        StencilFace faces[2];
        for (StencilFace &face : faces) {
            const auto op = [&]() { return static_cast<SceGxmStencilOp>(below(2) ? below(3) : below(8)); };
            face.func = static_cast<SceGxmStencilFunc>(below(8) << 25);
            face.stencil_fail = op();
            face.depth_fail = op();
            face.depth_pass = op();
            face.compare_mask = mask();
            face.write_mask = mask();
            face.ref = static_cast<uint8_t>(below(2) ? below(3) : random());
        }
        const uint32_t count = 1 + below(2);
        const bool once = stencil_colours_once(faces, count);
        once_count += once;
        bool twice = false;
        for (uint32_t start = 0; start < 256 && !twice; start++) {
            // every value the pixel can hold, before and after it is coloured (a primitive may also fail the depth test)
            std::array<std::array<bool, 256>, 2> seen{};
            std::vector<std::pair<int, uint8_t>> open{ { 0, static_cast<uint8_t>(start) } };
            seen[0][start] = true;
            while (!open.empty() && !twice) {
                const auto [coloured, stored] = open.back();
                open.pop_back();
                for (uint32_t f = 0; f < count; f++) {
                    const auto go = [&](const int now, const uint8_t value) {
                        if (!seen[now][value]) {
                            seen[now][value] = true;
                            open.emplace_back(now, value);
                        }
                    };
                    if (!stencil_passes(faces[f], stored)) {
                        go(coloured, stencil_after(faces[f], faces[f].stencil_fail, stored));
                        continue;
                    }
                    twice |= coloured == 1;
                    go(1, stencil_after(faces[f], faces[f].depth_pass, stored));
                    go(coloured, stencil_after(faces[f], faces[f].depth_fail, stored));
                }
            }
        }
        ASSERT_EQ(once, !twice) << "round " << round;
    }
    EXPECT_GT(once_count, 300u);
}
