// Host proofs for the surface/texture cache ownership rules (B130, B131): renderer/vulkan/surface_policy.h
// is pure logic, so each rule is checked here without a GPU. Integration is covered by the replay regress.
#include <renderer/vulkan/raw_copy_policy.h>
#include <renderer/vulkan/surface_policy.h>

#include <gtest/gtest.h>

using namespace renderer::vulkan::surface_policy;

namespace {
constexpr uint64_t MiB = 1ull << 20;

SlotInfo occupied(uint64_t bytes, bool this_scene = false, bool this_frame = false) {
    SlotInfo s;
    s.occupied = true;
    s.bytes = bytes;
    s.used_this_scene = this_scene;
    s.used_this_frame = this_frame;
    return s;
}
} // namespace

// ---- B130 -------------------------------------------------------------------------------------

TEST(SurfacePolicyBudget, ClampedBetweenMinimumAndMaximumAndUnknownHeapGivesMinimum) {
    EXPECT_EQ(surface_budget_bytes(0), budget_min_bytes);
    EXPECT_EQ(surface_budget_bytes(1024 * MiB), budget_min_bytes);
    EXPECT_EQ(surface_budget_bytes(6144 * MiB), 768 * MiB);
    EXPECT_EQ(surface_budget_bytes(64ull * 1024 * MiB), budget_max_bytes);
}

TEST(SurfacePolicyBudget, OldWorstCaseOfTwentyFullScreenSurfacesAtOneXFitsEveryBudget) {
    const uint64_t one_x_surface = 960ull * 544 * 4;
    EXPECT_LE(20 * one_x_surface, budget_min_bytes);
    // and the cache now holds more than the old 20 slots
    EXPECT_GT(max_cache_slots, legacy_cache_slots);
}

TEST(SurfacePolicySlots, FreeSlotIsPreferredAndNothingIsEvictedWithinBudget) {
    std::vector<SlotInfo> lru(max_cache_slots);
    for (size_t i = 0; i < 30; ++i)
        lru[i] = occupied(2 * MiB);
    const SlotChoice c = choose_slot(lru, 2 * MiB, budget_min_bytes);
    EXPECT_EQ(c.slot, 30);
    EXPECT_FALSE(c.slot_occupied);
    EXPECT_TRUE(c.also_evict.empty());
    EXPECT_FALSE(c.forced);
}

TEST(SurfacePolicySlots, CyclicUseOfThirtySurfacesNeverEvictsAnything) {
    // the B130 failure: 20 slots + LRU evict exactly the surface a cycle of > 20 needs next
    std::vector<SlotInfo> lru(max_cache_slots);
    for (int i = 0; i < 30; ++i) {
        const SlotChoice c = choose_slot(lru, 2 * MiB, budget_min_bytes);
        EXPECT_FALSE(c.slot_occupied) << "surface " << i;
        EXPECT_TRUE(c.also_evict.empty()) << "surface " << i;
        EXPECT_EQ(c.slot, i);
        lru[c.slot] = occupied(2 * MiB);
    }
}

TEST(SurfacePolicySlots, WhenFullTheOldestSurfaceUntouchedThisFrameGoes) {
    std::vector<SlotInfo> lru(4);
    lru[0] = occupied(MiB, false, true);   // oldest but touched this frame
    lru[1] = occupied(MiB, false, false);  // oldest untouched
    lru[2] = occupied(MiB, false, false);
    lru[3] = occupied(MiB, true, true);    // used by the recording scene
    const SlotChoice c = choose_slot(lru, MiB, budget_min_bytes);
    EXPECT_EQ(c.slot, 1);
    EXPECT_TRUE(c.slot_occupied);
    EXPECT_FALSE(c.forced);
}

TEST(SurfacePolicySlots, SurfaceUsedByTheRecordingSceneIsNeverEvictedWhileAnotherExists) {
    std::vector<SlotInfo> lru(3);
    lru[0] = occupied(MiB, true, true);
    lru[1] = occupied(MiB, true, true);
    lru[2] = occupied(MiB, false, true);
    EXPECT_EQ(choose_slot(lru, MiB, budget_min_bytes).slot, 2);
}

TEST(SurfacePolicySlots, AllInUseForcesTheLeastRecentOneAndSaysSo) {
    std::vector<SlotInfo> lru(2, occupied(MiB, true, true));
    const SlotChoice c = choose_slot(lru, MiB, budget_min_bytes);
    EXPECT_TRUE(c.forced);
    EXPECT_EQ(c.slot, 0);
    EXPECT_TRUE(c.slot_occupied);
}

TEST(SurfacePolicySlots, OverBudgetEvictsOldestIdleSurfacesUntilTheNewOneFits) {
    std::vector<SlotInfo> lru(8);
    for (size_t i = 0; i < 6; ++i)
        lru[i] = occupied(100 * MiB);       // 600 MiB live, slots 6/7 free
    lru[5].used_this_scene = true;
    lru[5].used_this_frame = true;
    const SlotChoice c = choose_slot(lru, 200 * MiB, 700 * MiB);  // 600 + 200 > 700: free 100 MiB -> evict one
    EXPECT_EQ(c.slot, 6);                    // free slot gets the surface
    ASSERT_EQ(c.also_evict.size(), 1u);
    EXPECT_EQ(c.also_evict[0], 0);           // the oldest idle one
}

TEST(SurfacePolicySlots, SurfaceLargerThanTheBudgetEvictsEveryCandidateButNotTheSceneInUse) {
    std::vector<SlotInfo> lru(4);
    lru[0] = occupied(50 * MiB);
    lru[1] = occupied(50 * MiB);
    lru[2] = occupied(50 * MiB, true, true);
    const SlotChoice c = choose_slot(lru, 900 * MiB, 400 * MiB);
    EXPECT_EQ(c.also_evict.size(), 2u);
    for (int e : c.also_evict)
        EXPECT_NE(e, 2);
}

TEST(SurfacePolicySlots, EmptyInputYieldsNoSlot) {
    EXPECT_EQ(choose_slot({}, MiB, MiB).slot, -1);
}

// ---- write-back before destroy ----------------------------------------------------------------

TEST(SurfacePolicyWriteback, OnlyAGpuNewerLinearSyncableSurfaceIsWrittenBack) {
    WritebackInput in;
    in.linear = true;
    in.sync_available = true;
    EXPECT_EQ(decide_writeback(in), Writeback::Do);
    in.kept_in_sync = true;
    EXPECT_EQ(decide_writeback(in), Writeback::SkipAlreadySynced);
    in.kept_in_sync = false;
    in.cpu_newer = true;
    EXPECT_EQ(decide_writeback(in), Writeback::SkipCpuNewer);
    in.cpu_newer = false;
    in.superseded = true;
    EXPECT_EQ(decide_writeback(in), Writeback::SkipSuperseded);
    in.superseded = false;
    in.sync_available = false;
    EXPECT_EQ(decide_writeback(in), Writeback::SkipSyncUnavailable);
    in.sync_available = true;
    in.linear = false;
    EXPECT_EQ(decide_writeback(in), Writeback::SkipUnsupportedLayout);
}

TEST(SurfacePolicyWriteback, ANewerOverlappingSurfaceSupersedesAnOlderOne) {
    EXPECT_TRUE(is_superseded(5, 9, true));
    EXPECT_FALSE(is_superseded(9, 5, true));
    EXPECT_FALSE(is_superseded(5, 9, false));
    EXPECT_FALSE(is_superseded(5, 5, true));
    EXPECT_TRUE(ranges_overlap(0x1000, 0x2000, 0x1fff, 0x3000));
    EXPECT_FALSE(ranges_overlap(0x1000, 0x2000, 0x2000, 0x3000));
}

// ---- B131: CPU-write proof --------------------------------------------------------------------

TEST(SurfacePolicyTrap, UnfiredTrapProvesNothingWritten) {
    EXPECT_EQ(judge_trap({}), TrapVerdict::Untouched);
}

TEST(SurfacePolicyTrap, WriteFaultInsideAnUnhashableSurfaceIsACpuWrite) {
    TrapObservation o;
    o.fired = true;
    o.write_inside_range = true;
    EXPECT_EQ(judge_trap(o), TrapVerdict::CpuWrote);
}

TEST(SurfacePolicyTrap, WriteOfIdenticalBytesDoesNotMakeTheGpuImageStale) {
    TrapObservation o;
    o.fired = true;
    o.write_inside_range = true;
    o.baseline_valid = true;
    o.hash_differs = false;
    EXPECT_EQ(judge_trap(o), TrapVerdict::Untouched);
    o.hash_differs = true;
    EXPECT_EQ(judge_trap(o), TrapVerdict::CpuWrote);
}

TEST(SurfacePolicyTrap, FaultFromNeighbouringDataIsResolvedByHashNotGuessed) {
    TrapObservation o;
    o.fired = true;
    o.baseline_valid = true;
    o.hash_differs = false;
    EXPECT_EQ(judge_trap(o), TrapVerdict::Untouched);  // unrelated write: no false positive for a small surface
    o.hash_differs = true;                             // a sweep that started outside and ran into the surface
    EXPECT_EQ(judge_trap(o), TrapVerdict::CpuWrote);
}

TEST(SurfacePolicyTrap, SyncedOrUnhashableSurfacesReportUnknownInsteadOfGuessing) {
    TrapObservation o;
    o.fired = true;
    o.baseline_valid = true;
    o.gpu_writes_memory = true;  // the GPU rewrites the bytes itself, a hash cannot tell
    EXPECT_EQ(judge_trap(o), TrapVerdict::Unknown);
    o.gpu_writes_memory = false;
    o.baseline_valid = false;    // larger than verify_hash_limit_bytes
    EXPECT_EQ(judge_trap(o), TrapVerdict::Unknown);
}

TEST(SurfacePolicyTrap, TheEmulatorsOwnWritebackIsNotACpuWrite) {
    TrapObservation o;
    o.fired = true;
    o.baseline_valid = true;
    o.hash_differs = true;       // the write-back changed the bytes ...
    o.emulator_wrote = true;     // ... but it was ours
    EXPECT_EQ(judge_trap(o), TrapVerdict::Untouched);
    o.write_inside_range = true; // a genuine guest write fault in the same window still counts
    EXPECT_EQ(judge_trap(o), TrapVerdict::CpuWrote);
}

TEST(SurfacePolicyTrap, TypicalSurfaceSizesAreAllHashable) {
    EXPECT_GE(verify_hash_limit_bytes, 960u * 544 * 4);  // a full-screen RGBA8 target
}

// ---- B131: texture ownership ------------------------------------------------------------------

TEST(SurfacePolicyTexture, DirtySurfaceHandsTheAddressToTheTextureCacheAtOnce) {
    EXPECT_EQ(texture_source(true), TextureSource::TextureCache);
    EXPECT_EQ(texture_source(false), TextureSource::Surface);
}

TEST(SurfacePolicyTexture, TextureMustLieInsideTheSurfaceWithTheFourByteGbufferSlack) {
    EXPECT_TRUE(texture_fits_surface(0x1000, 0x1000, 0x1000, 0x1000));
    EXPECT_TRUE(texture_fits_surface(0x1000, 0x1000, 0x1800, 0x800 + 4));
    EXPECT_FALSE(texture_fits_surface(0x1000, 0x1000, 0x1800, 0x800 + 5));
    EXPECT_FALSE(texture_fits_surface(0x1000, 0x1000, 0xfff, 0x10));
}

TEST(SurfacePolicyTextureFit, LinearSubRectangleAtAColumnOffsetFitsBySpanNotByStrideTimesHeight) {
    // B168: 512x128 RGBA8 surface (stride 2048, 262144 bytes); the 128x128 texture at column 256 (+0x400) ends at 0x400 + 127 * 2048 + 512
    constexpr uint64_t base = 0x633b1c90, bytes = 2048ull * 128;
    EXPECT_EQ(linear_texture_span(2048, 128 * 4, 128), 2048ull * 127 + 512);
    EXPECT_TRUE(texture_fits_surface(base, bytes, base + 0x400, linear_texture_span(2048, 128 * 4, 128)));
    EXPECT_FALSE(texture_fits_surface(base, bytes, base + 0x400, 2048ull * 128)); // the old stride * height test refused it
    // the 128x64 read at column 384 and the full-width read at column 0 fit either way; one more row does not
    EXPECT_TRUE(texture_fits_surface(base, bytes, base + 0x600, linear_texture_span(2048, 128 * 4, 64)));
    EXPECT_TRUE(texture_fits_surface(base, bytes, base, linear_texture_span(2048, 2048, 128)));
    EXPECT_FALSE(texture_fits_surface(base, bytes, base + 0x400, linear_texture_span(2048, 128 * 4, 129)));
    EXPECT_EQ(linear_texture_span(2048, 512, 0), 0u);
}

// ---- B131: framebuffer requests on an overlapping surface -------------------------------------

TEST(SurfacePolicyFramebuffer, OnlyAnIdenticalOrSmallerRequestAtTheSameBaseReusesTheSurface) {
    FramebufferRequest r;
    r.same_base = true;
    r.new_range_inside_old = true;
    EXPECT_EQ(framebuffer_action(r), FramebufferAction::Reuse);
    r.extent_or_layout_changed = true;
    EXPECT_EQ(framebuffer_action(r), FramebufferAction::ReplaceWithWriteback);
    r.extent_or_layout_changed = false;
    r.wider_or_other_format = true;
    EXPECT_EQ(framebuffer_action(r), FramebufferAction::ReplaceWithWriteback);
    r.wider_or_other_format = false;
    r.new_range_inside_old = false;
    EXPECT_EQ(framebuffer_action(r), FramebufferAction::ReplaceWithWriteback);
}

TEST(SurfacePolicyFramebuffer, ADifferentBaseInsideTheOldRangeNeverDropsTheOldSurfaceWithoutWriteback) {
    FramebufferRequest r;
    r.same_base = false;
    r.new_range_inside_old = true;
    EXPECT_EQ(framebuffer_action(r), FramebufferAction::RetireWithWriteback);
    r.new_range_inside_old = false;
    EXPECT_EQ(framebuffer_action(r), FramebufferAction::RetireWithWriteback);
}

// ---- B131: initial contents --------------------------------------------------------------------

TEST(SurfacePolicyPreserved, RetiredRangeRestoresTheNextSurfaceThereOnceAndOnlyOnce) {
    std::vector<PreservedRange> ranges;
    remember_preserved(ranges, { 0x10000, 0x20000, 100 });
    EXPECT_FALSE(consume_preserved(ranges, 0x30000, 0x31000, 101));  // elsewhere
    EXPECT_TRUE(consume_preserved(ranges, 0x1f000, 0x25000, 101));   // overlaps its tail
    EXPECT_FALSE(consume_preserved(ranges, 0x10000, 0x20000, 102));  // consumed
}

TEST(SurfacePolicyPreserved, ExpiredRangeIsDroppedWithoutRestoring) {
    std::vector<PreservedRange> ranges;
    remember_preserved(ranges, { 0x10000, 0x20000, 100 });
    EXPECT_FALSE(consume_preserved(ranges, 0x10000, 0x20000, 100 + preserved_range_lifetime_frames + 1));
    EXPECT_TRUE(ranges.empty());
}

TEST(SurfacePolicyPreserved, CapacityIsBoundedOldestFirst) {
    std::vector<PreservedRange> ranges;
    for (uint32_t i = 0; i < preserved_range_capacity + 4; ++i)
        remember_preserved(ranges, { 0x10000 * (i + 1), 0x10000 * (i + 1) + 0x1000, 1 });
    EXPECT_EQ(ranges.size(), preserved_range_capacity);
    EXPECT_FALSE(consume_preserved(ranges, 0x10000, 0x11000, 2));  // the oldest was dropped
    EXPECT_TRUE(consume_preserved(ranges, 0x10000 * (preserved_range_capacity + 4), 0x10000 * (preserved_range_capacity + 4) + 1, 2));
}

TEST(SurfacePolicySnapshotImages, EverythingThatFitsIsKept) {
    const auto keep = select_snapshot_images({ 10, 20, 30 }, 100);
    EXPECT_EQ(keep, (std::vector<bool>{ true, true, true }));
}

TEST(SurfacePolicySnapshotImages, ImportantSurfacesWinAndSmallOnesFillTheRest) {
    // 70 + 50 do not both fit in 100: the more important one stays, the 30 still uses the room left
    const auto keep = select_snapshot_images({ 70, 50, 30, 10 }, 100);
    EXPECT_EQ(keep, (std::vector<bool>{ true, false, true, false }));
}

TEST(SurfacePolicySnapshotImages, KeptBytesNeverExceedTheBudget) {
    std::vector<uint64_t> bytes;
    for (uint64_t i = 1; i <= 64; ++i)
        bytes.push_back(i * 3'000'000);
    for (const uint64_t budget : { uint64_t{ 0 }, uint64_t{ 1 }, uint64_t{ 50'000'000 }, uint64_t{ 128ull << 20 } }) {
        const auto keep = select_snapshot_images(bytes, budget);
        uint64_t sum = 0;
        for (size_t i = 0; i < bytes.size(); ++i)
            if (keep[i])
                sum += bytes[i];
        EXPECT_LE(sum, budget);
    }
}

TEST(SurfacePolicySnapshotImages, AnUnrepresentableOrOversizedSurfaceIsSkippedNotFatal) {
    const auto keep = select_snapshot_images({ UINT64_MAX, 5 }, 100);
    EXPECT_EQ(keep, (std::vector<bool>{ false, true }));
}

// ---- deferred CPU transfers (Jak 3: the scene copy read before its transfer ran) -----------------

TEST(SurfacePolicyPendingTransfer, ATextureOverlappingTheQueuedDestinationMustWait) {
    PendingTransferWrites pending;
    EXPECT_FALSE(pending.overlaps(0x62766b40, 0x62766b41));
    // the 720x408 RGBA copy queued for 0x62766b40
    pending.add(0x62766b40, 0x62766b40 + 1175040);
    EXPECT_TRUE(pending.overlaps(0x62766b40, 0x62766b40 + 1175040)); // the post-process texture: the whole copy
    EXPECT_TRUE(pending.overlaps(0x62766b40 + 4096, 0x62766b40 + 8192)); // a texture inside it
    EXPECT_TRUE(pending.overlaps(0x62766b00, 0x62766b41)); // one that starts before and reaches into it
}

TEST(SurfacePolicyPendingTransfer, ABindOutsideTheDestinationDoesNotWait) {
    PendingTransferWrites pending;
    pending.add(0x62766b40, 0x62766b40 + 1175040);
    EXPECT_FALSE(pending.overlaps(0x62885940, 0x62885940 + 146880)); // another texture
    EXPECT_FALSE(pending.overlaps(0x62766b00, 0x62766b40)); // ends exactly where the copy starts
    EXPECT_FALSE(pending.overlaps(0x62766b40 + 1175040, 0x62766b40 + 1175041)); // starts exactly where it ends
}

TEST(SurfacePolicyPendingTransfer, OnceTheWaitThreadRanTheTransferNothingWaitsAnyMore) {
    PendingTransferWrites pending;
    pending.add(0x62766b40, 0x62766b40 + 1175040);
    EXPECT_TRUE(pending.remove(0x62766b40, 0x62766b40 + 1175040));
    EXPECT_TRUE(pending.empty());
    EXPECT_FALSE(pending.overlaps(0x62766b40, 0x62766b41));
    EXPECT_FALSE(pending.remove(0x62766b40, 0x62766b40 + 1175040)); // nothing left to remove
}

TEST(SurfacePolicyPendingTransfer, TheSameDestinationQueuedTwiceIsReleasedOneTransferAtATime) {
    PendingTransferWrites pending;
    pending.add(0x62766b40, 0x62766b40 + 1175040); // this frame's copy
    pending.add(0x62766b40, 0x62766b40 + 1175040); // the next frame's, queued before the first one ran
    EXPECT_TRUE(pending.remove(0x62766b40, 0x62766b40 + 1175040));
    EXPECT_TRUE(pending.overlaps(0x62766b40, 0x62766b41)); // the second one is still pending
    EXPECT_TRUE(pending.remove(0x62766b40, 0x62766b40 + 1175040));
    EXPECT_FALSE(pending.overlaps(0x62766b40, 0x62766b41));
}

// NFS Most Wanted draws RGBA16F and RGBA8 pictures of 640x368 at one address in every frame
TEST(SurfacePolicy, RowsTheGpuCanTakeFromTheMirror) {
    constexpr uint64_t f16_bytes = 5120 * 368, rgba8_bytes = 2560 * 368;
    EXPECT_EQ(rows_in_mirror(f16_bytes, 2560, 368), 368u);
    EXPECT_EQ(rows_in_mirror(rgba8_bytes, 5120, 368), 184u);
    EXPECT_EQ(rows_in_mirror(rgba8_bytes - 1, 2560, 368), 367u); // only whole rows
    EXPECT_EQ(rows_in_mirror(100, 5120, 368), 0u);
    EXPECT_EQ(rows_in_mirror(100, 0, 368), 0u);
}

// The second copy of an F16F16F16F16 surface as whole numbers is read only while nothing has been blended into the surface
TEST(RawCopyPolicy, LeftOutOnlyWhereNobodyReadsIt) {
    using namespace renderer::vulkan::raw_copy;
    const Surface made_new{}, unblended{ .reused = true, .has_copy = true }, blended{ .reused = true, .has_copy = true, .blended = true }, left_out{ .reused = true };
    EXPECT_TRUE(is_wanted(made_new, false));
    EXPECT_TRUE(is_wanted(unblended, false)); // numbers packed into halves
    EXPECT_FALSE(is_wanted(blended, false));
    EXPECT_FALSE(is_wanted(left_out, false)); // it would miss what was drawn since
    for (const Surface &surface : { made_new, unblended, blended, left_out })
        EXPECT_FALSE(is_wanted(surface, true));
}

TEST(RawCopyPolicy, ASceneThatReadsItsColourBeforeItBlendsKeepsTheCopy) {
    using renderer::vulkan::raw_copy::SceneAhead;
    SceneAhead plain;
    EXPECT_TRUE(plain.draw(false, false));
    EXPECT_FALSE(plain.blends());
    EXPECT_FALSE(plain.draw(true, false)); // known: no need to look further
    EXPECT_TRUE(plain.blends());

    SceneAhead reads;
    EXPECT_TRUE(reads.draw(false, false));
    EXPECT_FALSE(reads.draw(false, true));
    EXPECT_FALSE(reads.blends());

    SceneAhead both; // the draw that blends is the one that reads
    EXPECT_FALSE(both.draw(true, true));
    EXPECT_TRUE(both.blends());
}

// Killzone lays smoke over its picture with o = o0 * (1 - f) + c * f in the program: it kept a second copy of 32 bytes a pixel for nothing
TEST(RawCopyPolicy, AProgramThatLaysItsColourOverTheOldOneBlends) {
    using renderer::vulkan::raw_copy::is_a_blend;
    EXPECT_TRUE(is_a_blend(shader::FloatFetch::Adds));
    EXPECT_TRUE(is_a_blend(shader::FloatFetch::Mixes));
    EXPECT_FALSE(is_a_blend(shader::FloatFetch::Other)); // may unpack numbers
    EXPECT_FALSE(is_a_blend(shader::FloatFetch::Unknown));
}

// The people in the stands of MLB 14 were pink: their packed colours were averaged when the smaller levels were made
TEST(SurfacePolicyTexture, PackedNumbersAreNeverAveraged) {
    EXPECT_TRUE(read_without_filter(true, true));
    EXPECT_TRUE(read_without_filter(true, false));
    EXPECT_TRUE(read_without_filter(false, false));
    EXPECT_FALSE(read_without_filter(false, true));
}
