// Host proofs for the texture memory policy of the Vulkan texture cache (renderer/vulkan/texture_memory.h, B158): budget from the probed
// heap, incremental LRU eviction, retirement tied to GPU completion and bounded staging. Pure logic, no GPU.
#include <renderer/vulkan/texture_memory.h>

#include <gtest/gtest.h>

#include <vector>

using namespace renderer::vulkan::texmem;

// ---- budget -----------------------------------------------------------------------------------------------------------------------

TEST(TextureMemoryBudget, StaticBudgetIsAnEighthOfTheHeapWithinBounds) {
    EXPECT_EQ(static_budget(0), budget_min_bytes); // unknown heap
    EXPECT_EQ(static_budget(512 * MiB), budget_min_bytes); // small heap: floor
    EXPECT_EQ(static_budget(4096 * MiB), 512 * MiB);
    EXPECT_EQ(static_budget(7680 * MiB), 960 * MiB); // 8 GiB unified-memory phone (Anbernic RG556 / Lenovo class)
    EXPECT_EQ(static_budget(16384 * MiB), budget_max_bytes); // ceiling
}

TEST(TextureMemoryBudget, NoHeapInfoKeepsTheStaticBudget) {
    EXPECT_EQ(effective_budget(960 * MiB, 100 * MiB, HeapState{}), 960 * MiB);
}

TEST(TextureMemoryBudget, RoomInTheHeapBoundsGrowth) {
    HeapState heap{ true, 1600 * MiB, 1400 * MiB };
    // safe limit = 1600 - 100 = 1500: 100 MiB of room left, textures may grow from 300 to 400 MiB only
    EXPECT_EQ(effective_budget(960 * MiB, 300 * MiB, heap), 400 * MiB);
}

TEST(TextureMemoryBudget, HeapOverItsSafeLimitGivesTheExcessBack) {
    HeapState heap{ true, 1600 * MiB, 1700 * MiB };
    // 200 MiB over the safe limit of 1500: the texture share shrinks by that much
    EXPECT_EQ(effective_budget(960 * MiB, 500 * MiB, heap), 300 * MiB);
    // excess larger than the texture share: everything evictable goes
    EXPECT_EQ(effective_budget(960 * MiB, 100 * MiB, heap), 0u);
}

TEST(TextureMemoryBudget, LearnedCapAfterFailureLowersTheBudget) {
    const uint64_t cap = learned_cap_after_failure(800 * MiB);
    EXPECT_EQ(cap, 600 * MiB);
    EXPECT_EQ(effective_budget(960 * MiB, 800 * MiB, HeapState{}, cap), 600 * MiB);
    EXPECT_EQ(learned_cap_after_failure(0), 32 * MiB);
}

// ---- eviction ---------------------------------------------------------------------------------------------------------------------

namespace {
struct Walk {
    std::vector<SlotView> slots; // least recently used first
    size_t pos = 0;
    std::vector<size_t> evicted;
    const SlotView *next() { return pos < slots.size() ? &slots[pos++] : nullptr; }
};

SlotView resident(uint64_t mib, bool current_scene = false) {
    SlotView v;
    v.resident = true;
    v.bytes = mib * MiB;
    v.used_by_current_scene = current_scene;
    return v;
}
} // namespace

TEST(TextureMemoryEviction, NothingIsEvictedUnderBudget) {
    Walk w{ { resident(10), resident(10) } };
    const uint64_t freed = evict_lru(20 * MiB, 5 * MiB, 100 * MiB, 32, [&] { return w.next(); }, [&](const SlotView &) { w.evicted.push_back(w.pos - 1); });
    EXPECT_EQ(freed, 0u);
    EXPECT_TRUE(w.evicted.empty());
}

TEST(TextureMemoryEviction, EvictsLeastRecentlyUsedUntilTheIncomingImageFits) {
    Walk w{ { resident(40), resident(40), resident(40), resident(40) } };
    // 160 resident + 30 incoming against 120: two LRU slots must go (160-80+30 = 110)
    const uint64_t freed = evict_lru(160 * MiB, 30 * MiB, 120 * MiB, 32, [&] { return w.next(); }, [&](const SlotView &) { w.evicted.push_back(w.pos - 1); });
    EXPECT_EQ(freed, 80 * MiB);
    EXPECT_EQ(w.evicted, (std::vector<size_t>{ 0, 1 }));
}

TEST(TextureMemoryEviction, SkipsEmptyAndProtectedSlots) {
    SlotView empty;
    SlotView protected_slot = resident(50);
    protected_slot.protected_slot = true;
    Walk w{ { empty, protected_slot, resident(30), resident(30) } };
    evict_lru(110 * MiB, 0, 80 * MiB, 32, [&] { return w.next(); }, [&](const SlotView &) { w.evicted.push_back(w.pos - 1); });
    EXPECT_EQ(w.evicted, (std::vector<size_t>{ 2 }));
}

TEST(TextureMemoryEviction, StopsAtTheFirstSlotTheCurrentSceneUses) {
    Walk w{ { resident(40), resident(40, true), resident(40) } };
    const uint64_t freed = evict_lru(120 * MiB, 40 * MiB, 40 * MiB, 32, [&] { return w.next(); }, [&](const SlotView &) { w.evicted.push_back(w.pos - 1); });
    // only the slot before the current-scene one: the scene keeps its textures, the budget is exceeded softly
    EXPECT_EQ(freed, 40 * MiB);
    EXPECT_EQ(w.evicted, (std::vector<size_t>{ 0 }));
}

TEST(TextureMemoryEviction, EvictionsPerMissAreBounded) {
    Walk w;
    for (int i = 0; i < 100; i++)
        w.slots.push_back(resident(1));
    evict_lru(100 * MiB, 0, 0, max_evictions_per_miss, [&] { return w.next(); }, [&](const SlotView &) { w.evicted.push_back(w.pos - 1); });
    EXPECT_EQ(w.evicted.size(), max_evictions_per_miss);
}

// ---- retirement -------------------------------------------------------------------------------------------------------------------

TEST(TextureMemoryRetire, UnstampedRetirementIsNeverDestroyed) {
    RetireQueue<int> q;
    q.retire(1, 10);
    std::vector<int> destroyed;
    // the scene that may still reference it has not been submitted: even a huge completed value must not free it
    EXPECT_EQ(q.collect(~0ull, 100, [&](int v) { destroyed.push_back(v); }), 0u);
    EXPECT_TRUE(destroyed.empty());
    EXPECT_EQ(q.pending_bytes(), 10u);
    EXPECT_EQ(q.oldest_stamp(), 0u);
}

TEST(TextureMemoryRetire, DestroyedOnlyAfterItsSubmitCompleted) {
    RetireQueue<int> q;
    q.retire(1, 10);
    q.stamp(5); // the next submit signals 5
    q.retire(2, 20);
    q.stamp(6);
    std::vector<int> destroyed;
    EXPECT_EQ(q.collect(4, 100, [&](int v) { destroyed.push_back(v); }), 0u);
    EXPECT_EQ(q.collect(5, 100, [&](int v) { destroyed.push_back(v); }), 1u);
    EXPECT_EQ(destroyed, (std::vector<int>{ 1 }));
    EXPECT_EQ(q.pending_bytes(), 20u);
    EXPECT_EQ(q.collect(6, 100, [&](int v) { destroyed.push_back(v); }), 1u);
    EXPECT_EQ(destroyed, (std::vector<int>{ 1, 2 }));
    EXPECT_TRUE(q.empty());
    EXPECT_EQ(q.pending_bytes(), 0u);
}

TEST(TextureMemoryRetire, StampOnlyTouchesNewRetirements) {
    RetireQueue<int> q;
    q.retire(1, 1);
    q.stamp(3);
    q.retire(2, 1);
    q.stamp(9);
    EXPECT_EQ(q.oldest_stamp(), 3u);
    EXPECT_EQ(q.newest_stamp(), 9u);
    // stamping with nothing new changes nothing
    q.stamp(12);
    EXPECT_EQ(q.newest_stamp(), 9u);
}

TEST(TextureMemoryRetire, CollectIsBoundedPerCall) {
    RetireQueue<int> q;
    for (int i = 0; i < 100; i++)
        q.retire(i, 1);
    q.stamp(1);
    size_t total = 0;
    int calls = 0;
    while (!q.empty()) {
        const size_t n = q.collect(1, max_destroys_per_collect, [](int) {});
        EXPECT_LE(n, max_destroys_per_collect);
        total += n;
        calls++;
    }
    EXPECT_EQ(total, 100u);
    EXPECT_EQ(calls, static_cast<int>((100 + max_destroys_per_collect - 1) / max_destroys_per_collect));
}

TEST(TextureMemoryRetire, LongFrameWithoutFlipStillFreesAsSubmitsComplete) {
    // B158: a loading phase without a flip used to keep every replaced image until two flips later. With the timeline stamps the
    // memory comes back after each scene's submit completes, independent of flips.
    RetireQueue<int> q;
    uint64_t completed = 0;
    uint64_t peak = 0;
    for (uint64_t scene = 1; scene <= 200; scene++) {
        for (int i = 0; i < 8; i++)
            q.retire(static_cast<int>(scene), 4 * MiB);
        q.stamp(scene);
        // the GPU runs two submits behind the CPU
        completed = scene > 2 ? scene - 2 : 0;
        q.collect(completed, max_destroys_per_collect, [](int) {});
        peak = std::max(peak, q.pending_bytes());
    }
    EXPECT_LE(peak, 3u * 8u * 4u * MiB);
}

TEST(TextureMemoryRetire, FlushDestroysEverything) {
    RetireQueue<int> q;
    q.retire(1, 5);
    q.retire(2, 5);
    q.stamp(1);
    q.retire(3, 5);
    int n = 0;
    q.flush([&](int) { n++; });
    EXPECT_EQ(n, 3);
    EXPECT_TRUE(q.empty());
    EXPECT_EQ(q.pending_bytes(), 0u);
    // the unstamped counter is reset: a later stamp only covers later retirements
    q.retire(4, 1);
    q.stamp(7);
    EXPECT_EQ(q.oldest_stamp(), 7u);
}

// ---- staging ----------------------------------------------------------------------------------------------------------------------

TEST(TextureMemoryStaging, SmallUploadsShareAChunk) {
    EXPECT_EQ(staging_size_for(64 * 1024), staging_chunk_bytes);
    EXPECT_EQ(staging_size_for(staging_chunk_bytes + 16), staging_chunk_bytes + 16);
    EXPECT_FALSE(staging_needs_realloc(true, staging_chunk_bytes, 64 * 1024, staging_chunk_bytes));
}

TEST(TextureMemoryStaging, GrowsForBigUploadsAndShrinksBack) {
    const uint32_t big = 40u * 1024u * 1024u; // a 1024^2 RGBA8 cube with mips
    EXPECT_TRUE(staging_needs_realloc(false, 0, 16, 0));
    EXPECT_TRUE(staging_needs_realloc(true, staging_chunk_bytes, big, staging_chunk_bytes));
    EXPECT_FALSE(staging_needs_realloc(true, big, big - 1, 16ull * big));
    // an oversized buffer serves ordinary uploads too, unless there are many of them: 16 would pin hundreds of MiB
    EXPECT_FALSE(staging_needs_realloc(true, big, 64 * 1024, big));
    EXPECT_TRUE(staging_needs_realloc(true, big, 64 * 1024, 2ull * big));
}

TEST(TextureMemoryStaging, TheNextBufferIsOneThatNeedsNeitherMemoryNorAWait) {
    std::vector<StagingView> buffers(4);
    const auto pick = [&](size_t current, uint32_t needed) { return pick_staging(current, buffers.size(), needed, [&](size_t index) { return buffers[index]; }); };
    EXPECT_EQ(pick(0, 10), 1u); // none allocated yet
    buffers[0] = { 100, ~uint64_t{ 0 } };
    buffers[2] = { 100, 0 };
    EXPECT_EQ(pick(0, 10), 2u); // idle and large enough goes before a new one
    EXPECT_EQ(pick(0, 200), 1u); // too small: a new one
    buffers[1] = { 100, 7 };
    buffers[3] = { 100, 5 };
    EXPECT_EQ(pick(0, 200), 2u); // reallocated without a wait
    buffers[2].busy_until = 6;
    EXPECT_EQ(pick(0, 10), 3u); // the one the GPU is done with first
    for (StagingView &buffer : buffers)
        buffer.busy_until = ~uint64_t{ 0 };
    EXPECT_EQ(pick(3, 10), 0u); // all in the commands being recorded: these are submitted and waited for
    buffers[3] = { 100, 0 };
    EXPECT_EQ(pick(3, 10), 3u); // the same buffer, done
}
