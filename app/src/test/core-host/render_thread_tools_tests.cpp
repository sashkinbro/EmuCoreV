// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/command_ring.h>
#include <renderer/vulkan/bound_sets.h>
#include <renderer/vulkan/guest_copies.h>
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

// A game with buffers that stay, buffers it fills now and then and buffers it fills for every scene, on pages they share: at the kick of
// each scene the GPU has to find in every buffer that was drawn what a copy for every draw would have put there.
TEST(GuestCopies, TheGpuFindsWhatACopyForEveryDrawGives) {
    std::mt19937 random(23);
    constexpr uint32_t base = 0x81000000, page_size = 4096;
    std::vector<uint8_t> guest(2 << 20), mirror(guest.size());
    renderer::vulkan::GuestCopies copies;
    std::map<uint32_t, renderer::vulkan::GuestCopies::Page *> watched;
    const auto write = [&](const uint32_t offset) {
        guest[offset]++;
        if (const auto it = watched.find(offset / page_size); it != watched.end()) {
            it->second->closed = 0;
            watched.erase(it);
        }
    };
    size_t draws = 0, copied = 0, late_draws = 0, late_copied = 0, written_closed = 0;
    for (int frame = 0; frame < 1200; frame++) {
        copies.begin_frame();
        if (frame % 400 == 399) { // the memory leaves the GPU and comes back: nothing there, nobody watches
            copies.forget_all();
            watched.clear();
            std::fill(mirror.begin(), mirror.end(), uint8_t(0xEE));
        }
        size_t closed_now = 0;
        for (int scene = 0; scene < 2; scene++) {
            const size_t before = watched.size();
            for (int i = 0; i < 60; i++)
                write(random() % (32 * page_size)); // filled for every scene
            if (random() % 16 == 0)
                write(random() % guest.size()); // anywhere, now and then
            written_closed += before - watched.size();
            copies.begin_scene();
            std::map<uint32_t, uint32_t> drawn;
            for (int draw = 0; draw < 300; draw++) {
                const uint32_t place = random() % 1000;
                const uint32_t offset = place * 1900, size = 4 + place % 7 * 400 / (1 + random() % 2);
                draws++;
                late_draws += frame % 400 > 200;
                drawn[offset] = std::max(drawn[offset], size);
                if (copies.find(base + offset, size))
                    continue;
                copies.before_copy(base + offset, size, [&](const uint32_t address, renderer::vulkan::GuestCopies::Page &page) {
                    watched[(address - base) / page_size] = &page;
                    closed_now++;
                });
                std::copy_n(guest.begin() + offset, size, mirror.begin() + offset);
                copies.copied(base + offset, size);
                copied++;
                late_copied += frame % 400 > 200;
            }
            for (const auto &[offset, size] : drawn)
                ASSERT_TRUE(std::equal(guest.begin() + offset, guest.begin() + offset + size, mirror.begin() + offset)) << "frame " << frame << " at " << offset;
        }
        ASSERT_LE(closed_now, copies.closed_a_frame);
    }
    // the 32 pages that are written all the time (7 of 100 buffers) are copied, the rest is not
    EXPECT_LT(late_copied * 100, late_draws * 15);
    // ... and they were not closed again and again
    EXPECT_LT(written_closed, 1200u);
    EXPECT_LT(copied, draws);
}

TEST(GuestCopies, ACopyMadeBeforeItsPageWasClosedIsNotTrusted) {
    renderer::vulkan::GuestCopies copies;
    renderer::vulkan::GuestCopies::Page *page = nullptr;
    const auto close = [&](uint32_t, renderer::vulkan::GuestCopies::Page &closed) { page = &closed; };
    const auto draw = [&](const uint32_t address) {
        copies.before_copy(address, 64, close);
        copies.copied(address, 64);
    };
    copies.begin_frame();
    draw(0x81000000);
    draw(0x81000100);
    EXPECT_EQ(page, nullptr);
    for (int i = 0; i < 8; i++)
        copies.begin_frame();
    copies.begin_scene();
    draw(0x81000000); // the page is open here ...
    ASSERT_NE(page, nullptr); // ... and closed from here on
    copies.begin_scene();
    EXPECT_NE(copies.find(0x81000000, 64), nullptr);
    EXPECT_EQ(copies.find(0x81000100, 64), nullptr); // may have changed before the page was closed
    draw(0x81000100);
    copies.begin_scene();
    EXPECT_NE(copies.find(0x81000100, 64), nullptr);
    page->closed = 0;
    // the scene that has it goes on with it, the next one does not
    EXPECT_NE(copies.find(0x81000100, 64), nullptr);
    copies.begin_scene();
    EXPECT_EQ(copies.find(0x81000100, 64), nullptr);
    EXPECT_EQ(copies.find(0x81000000, 64), nullptr);
}

TEST(GuestCopies, NothingOutlivesItsTimeAndAnIndexBelongsToItsBytes) {
    renderer::vulkan::GuestCopies copies;
    EXPECT_EQ(copies.find(0, 0), nullptr);
    EXPECT_EQ(copies.find(0x81000000, 4), nullptr);
    copies.copied(0x81000000, 600);
    ASSERT_NE(copies.find(0x81000000, 600), nullptr);
    EXPECT_NE(copies.find(0x81000000, 12), nullptr);
    EXPECT_EQ(copies.find(0x81000000, 601), nullptr);
    EXPECT_EQ(copies.find(0x81000004, 4), nullptr);

    EXPECT_EQ(copies.find(0x81000000, 600)->max_index(600), copies.unknown_index);
    copies.remember_max_index(0x81000000, 600, 299);
    EXPECT_EQ(copies.find(0x81000000, 600)->max_index(600), 299u);
    // fewer indices of the same buffer may have a lower highest one
    EXPECT_EQ(copies.find(0x81000000, 12)->max_index(12), copies.unknown_index);
    // copied again with more: the old answer is gone
    copies.copied(0x81000000, 800);
    EXPECT_EQ(copies.find(0x81000000, 600)->max_index(600), copies.unknown_index);
    copies.begin_scene();
    EXPECT_EQ(copies.find(0x81000000, 4), nullptr);

    copies.copied(0x81000000, 800);
    copies.forget_all();
    EXPECT_EQ(copies.find(0x81000000, 4), nullptr);
}

// What Vulkan keeps of the bound sets, taken literally: a draw needs each set bound under a layout that is the same up to that set
TEST(BoundSets, EveryDrawFindsItsSetsBound) {
    using Sets = renderer::vulkan::BoundSets<int>;
    struct Slot {
        int set = -1;
        std::array<uint32_t, 4> layouts{}; // of the sets 0..3 of the pipeline layout it was bound with
    };
    const auto layouts_of = [](const Sets &sets) { return std::array<uint32_t, 4>{ 1, 2, 100u + sets.vertex_textures, 200u + sets.fragment_textures }; };
    const auto same_up_to = [](const std::array<uint32_t, 4> &a, const std::array<uint32_t, 4> &b, const uint32_t set) { return std::equal(a.begin(), a.begin() + set + 1, b.begin()); };
    std::mt19937 random(5);
    std::array<Slot, 4> slots;
    std::array<uint32_t, 4> offsets{};
    Sets bound, next;
    bool valid = false;
    next.offset_count = 2;
    size_t given = 0, draws = 200'000;
    for (size_t draw = 0; draw < draws; draw++) {
        if (random() % 3 == 0)
            next.offsets[random() % 2] = random() % 50;
        if (random() % 2 == 0)
            next.sets[3] = random() % 40;
        if (random() % 20 == 0)
            next.sets[random() % 4] = random() % 40;
        if (random() % 10 == 0)
            next.fragment_textures = random() % 4;
        if (random() % 30 == 0)
            next.vertex_textures = random() % 3;
        if (random() % 500 == 0) { // a new command buffer
            valid = false;
            slots = {};
        }
        const Sets::Range range = valid ? bound.changed(next) : Sets::Range{ 0, 4 };
        const auto layouts = layouts_of(next);
        for (uint32_t set = range.first; set < range.first + range.count; set++) {
            const bool keeps_the_higher = slots[set].set >= 0 && same_up_to(slots[set].layouts, layouts, set);
            for (uint32_t lower = 0; lower < set; lower++) {
                if (slots[lower].set >= 0 && !same_up_to(slots[lower].layouts, layouts, lower))
                    slots[lower] = {};
            }
            for (uint32_t higher = set + 1; higher < 4 && !keeps_the_higher; higher++)
                slots[higher] = {};
            slots[set] = { next.sets[set], layouts };
        }
        if (range.count != 0 && range.first == 0)
            offsets = next.offsets;
        given += range.count;
        if (range.count != 0)
            bound = next;
        valid = true;
        for (uint32_t set = 0; set < 4; set++) {
            ASSERT_EQ(slots[set].set, next.sets[set]) << "draw " << draw << " set " << set;
            ASSERT_TRUE(same_up_to(slots[set].layouts, layouts, set)) << "draw " << draw << " set " << set;
        }
        ASSERT_TRUE(std::equal(offsets.begin(), offsets.begin() + 2, next.offsets.begin())) << "draw " << draw;
    }
    EXPECT_LT(given, draws * 2);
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
