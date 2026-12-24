// GPU resource-state tracker (vkutil/sync_tracker.h): state transitions -> barrier masks, WAR/WAW/RAW, depth-as-texture after a
// scene, colour-to-texture, render-pass coverage, batching counters. Pure logic, no device.
#include <renderer/vulkan/render_pass_sync.h>
#include <vkutil/sync_tracker.h>

#include <gtest/gtest.h>

using namespace vkutil::sync;
using renderer::vulkan::PassAttachment;
using renderer::vulkan::note_pass_end;
using renderer::vulkan::pass_coverage;

namespace {
constexpr Stage vf = S::eVertexShader | S::eFragmentShader;
constexpr vk::ImageLayout kGeneral = vk::ImageLayout::eGeneral;
constexpr vk::ImageLayout kRead = vk::ImageLayout::eShaderReadOnlyOptimal;
constexpr vk::ImageLayout kDst = vk::ImageLayout::eTransferDstOptimal;
constexpr vk::ImageLayout kDsRo = vk::ImageLayout::eDepthStencilReadOnlyOptimal;
constexpr vk::ImageLayout kNone = vk::ImageLayout::eUndefined;

bool has(Stage s, Stage b) { return (s & b) == b; }
bool has(Access a, Access b) { return (a & b) == b; }
} // namespace

TEST(SyncTracker, FirstUseOfAnUndefinedImageIsAnInitBarrierWithNothingToWaitFor) {
    State st;
    Barrier b;
    const UseResult r = track(st, S::eTransfer, A::eTransferWrite, kDst, true, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::Init);
    EXPECT_FALSE(any(b.src_stage));
    EXPECT_FALSE(any(b.src_access));
    EXPECT_EQ(b.old_layout, kNone);
    EXPECT_EQ(b.new_layout, kDst);
    EXPECT_EQ(st.layout, kDst);
}

TEST(SyncTracker, ReadOfNeverWrittenResourceNeedsNothing) {
    State st;
    Barrier b;
    EXPECT_FALSE(track(st, S::eFragmentShader, A::eShaderRead, kNone, false, b).barrier);
}

TEST(SyncTracker, UploadThenSampleThenReuploadOrdersAgainstVertexAndFragmentReaders) {
    // B132: vertex texture fetch of scene N must be finished before scene N+1 overwrites the texture
    State st;
    Barrier b;
    track(st, S::eTransfer, A::eTransferWrite, kDst, true, b); // first upload
    UseResult r = track(st, vf | S::eComputeShader, A::eShaderRead, kRead, false, b); // to sampled
    ASSERT_TRUE(r.barrier);
    EXPECT_TRUE(has(b.src_stage, S::eTransfer));
    EXPECT_TRUE(has(b.src_access, A::eTransferWrite));
    EXPECT_TRUE(has(b.dst_stage, S::eVertexShader));
    // sampled again in the same layout by the vertex stage: covered
    EXPECT_FALSE(track(st, S::eVertexShader, A::eShaderRead, kRead, false, b).barrier);
    // re-upload (discard): must wait for every reader
    r = track(st, S::eTransfer, A::eTransferWrite, kDst, true, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::Layout);
    EXPECT_TRUE(has(b.src_stage, S::eVertexShader));
    EXPECT_TRUE(has(b.src_stage, S::eFragmentShader));
    EXPECT_TRUE(has(b.src_stage, S::eComputeShader));
    EXPECT_FALSE(any(b.src_access)); // discard: nothing to make available
}

TEST(SyncTracker, WriteAfterReadInTheSameLayoutIsAnExecutionDependencyOnly) {
    State st;
    Barrier b;
    track(st, S::eTransfer, A::eTransferWrite, kGeneral, false, b);
    track(st, S::eTransfer, A::eTransferRead, kGeneral, false, b);
    const UseResult r = track(st, S::eTransfer, A::eTransferWrite, kGeneral, false, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::War);
    EXPECT_TRUE(has(b.src_stage, S::eTransfer));
    EXPECT_FALSE(any(b.src_access)); // reads need no availability
}

TEST(SyncTracker, WriteAfterWriteMakesTheFirstWriteAvailable) {
    State st;
    Barrier b;
    track(st, S::eComputeShader, A::eShaderWrite, kGeneral, false, b);
    const UseResult r = track(st, S::eTransfer, A::eTransferWrite, kGeneral, false, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::Waw);
    EXPECT_TRUE(has(b.src_stage, S::eComputeShader));
    EXPECT_TRUE(has(b.src_access, A::eShaderWrite));
    EXPECT_TRUE(has(b.dst_stage, S::eTransfer));
}

TEST(SyncTracker, SecondWriteOfTheSameStageIsAWawBarrier) {
    // B158: two vkCmdCopyImageToBuffer into one write-back buffer (sync validation WRITE_AFTER_WRITE on Mali)
    State st;
    Barrier b;
    track(st, S::eTransfer, A::eTransferWrite, kNone, false, b);
    UseResult r = track(st, S::eTransfer, A::eTransferWrite, kNone, false, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::Waw);
    EXPECT_TRUE(has(b.src_access, A::eTransferWrite));
    // the same for an image written in place after its transition
    State im;
    track(im, S::eTransfer, A::eTransferWrite, kDst, true, b);
    r = track(im, S::eTransfer, A::eTransferWrite, kDst, false, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::Waw);
    // a read of the same stage after a write is a RAW barrier, never covered by the write itself
    State rd;
    track(rd, S::eTransfer, A::eTransferWrite | A::eTransferRead, kNone, false, b);
    r = track(rd, S::eTransfer, A::eTransferRead, kNone, false, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::Raw);
}

TEST(SyncTracker, ColourSurfaceRenderedThenSampledNeedsNoExtraBarrierButComputeDoes) {
    State st;
    st.layout = kGeneral;
    note_pass_end(st, PassAttachment::Color); // the pass' outgoing dependency made it visible to fragment sampling and transfer
    Barrier b;
    EXPECT_FALSE(track(st, S::eFragmentShader, A::eShaderRead, kGeneral, false, b).barrier);
    EXPECT_FALSE(track(st, S::eTransfer, A::eTransferRead, kGeneral, false, b).barrier);
    // the reinterpret compute shader is not covered by the pass dependency
    const UseResult r = track(st, S::eComputeShader, A::eShaderRead, kGeneral, false, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::Raw);
    EXPECT_TRUE(has(b.src_stage, S::eColorAttachmentOutput));
    EXPECT_TRUE(has(b.src_access, A::eColorAttachmentWrite));
    EXPECT_TRUE(has(b.dst_stage, S::eComputeShader));
    // widened: the earlier visibility is kept so a later fragment read is still covered
    EXPECT_TRUE(has(b.dst_stage, S::eFragmentShader));
    EXPECT_FALSE(track(st, S::eFragmentShader, A::eShaderRead, kGeneral, false, b).barrier);
}

TEST(SyncTracker, DepthSampledAfterTheSceneIsCovered) {
    // Killzone depth of field: scene writes depth, the post pass samples it in the fragment stage
    State st;
    st.layout = kDsRo;
    note_pass_end(st, PassAttachment::DepthStencil);
    Barrier b;
    EXPECT_FALSE(track(st, S::eFragmentShader, A::eShaderRead, kDsRo, false, b).barrier);
    // a vertex shader that samples it is not: its pass has a barrier of its own (vertex_texture_barrier)
    State seen_by_vertices = st;
    EXPECT_TRUE(track(seen_by_vertices, S::eVertexShader, A::eShaderRead, kDsRo, false, b).barrier);
    // the next scene clears/loads that depth: WAR against the sampling readers, covered by the pass' dependency [1]
    Barrier pb;
    const UseResult r = track_pass_begin(st, pass_coverage(PassAttachment::DepthStencil, true), pb);
    EXPECT_FALSE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::None);
}

TEST(SyncTracker, MultisampledDepthResolveTargetIsWrittenAtColourAttachmentOutput) {
    // B158/B168 dynamic rendering: the single-sample depth/stencil is the RESOLVE target of a multisampled instance. Resolves write at
    // COLOR_ATTACHMENT_OUTPUT with COLOR_ATTACHMENT_WRITE (also for depth/stencil); emit_pass declares that use, so both the transition into
    // the attachment layout and the barrier back to read-only order against the resolve (sync validation WRITE_AFTER_WRITE x3 before).
    constexpr vk::ImageLayout kDsAtt = vk::ImageLayout::eDepthStencilAttachmentOptimal;
    const Stage ds = S::eEarlyFragmentTests | S::eLateFragmentTests;
    const Access dsa = A::eDepthStencilAttachmentRead | A::eDepthStencilAttachmentWrite;
    State st;
    st.layout = kDsRo;
    note_pass_end(st, PassAttachment::DepthStencil);
    Barrier in;
    ASSERT_TRUE(track(st, ds | S::eColorAttachmentOutput, dsa | A::eColorAttachmentWrite, kDsAtt, true, in).barrier);
    EXPECT_TRUE(has(in.dst_stage, S::eColorAttachmentOutput));
    EXPECT_TRUE(has(in.dst_access, A::eColorAttachmentWrite));
    Barrier out;
    ASSERT_TRUE(track(st, vf | S::eTransfer, A::eShaderRead | A::eTransferRead | A::eInputAttachmentRead, kDsRo, false, out).barrier);
    EXPECT_TRUE(has(out.src_stage, S::eColorAttachmentOutput));
    EXPECT_TRUE(has(out.src_access, A::eColorAttachmentWrite));
}

TEST(SyncTracker, DepthCopiedToAnotherSurfaceThenBackToReadOnly) {
    State st;
    st.layout = kDsRo;
    note_pass_end(st, PassAttachment::DepthStencil);
    Barrier b;
    UseResult r = track(st, S::eTransfer, A::eTransferRead, vk::ImageLayout::eTransferSrcOptimal, false, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::Layout);
    EXPECT_TRUE(has(b.src_stage, S::eLateFragmentTests));
    EXPECT_TRUE(has(b.src_access, A::eDepthStencilAttachmentWrite));
    EXPECT_EQ(b.old_layout, kDsRo);
    r = track(st, vf, A::eShaderRead, kDsRo, false, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_TRUE(has(b.src_stage, S::eTransfer));
}

TEST(SyncTracker, RenderPassBeginTrustsItsDependenciesOnlyWhenTheStateIsCovered) {
    // written by an earlier pass: covered
    State st;
    st.layout = kGeneral;
    note_pass_end(st, PassAttachment::Color);
    Barrier b;
    EXPECT_FALSE(track_pass_begin(st, pass_coverage(PassAttachment::Color, true), b).barrier);

    // cleared by a transfer (not an attachment stage): explicit barrier needed
    State cleared;
    Barrier tb;
    track(cleared, S::eTransfer, A::eTransferWrite, kDst, true, tb);
    const UseResult r = track_pass_begin(cleared, pass_coverage(PassAttachment::Color, true), b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(b.old_layout, kDst);
    EXPECT_EQ(b.new_layout, kGeneral);
    EXPECT_TRUE(has(b.src_stage, S::eTransfer));

    // layout mismatch (depth left in attachment-optimal but the pass loads it as read-only)
    State ds;
    Barrier db;
    track(ds, S::eEarlyFragmentTests | S::eLateFragmentTests, A::eDepthStencilAttachmentRead | A::eDepthStencilAttachmentWrite,
        vk::ImageLayout::eDepthStencilAttachmentOptimal, true, db);
    const UseResult dr = track_pass_begin(ds, pass_coverage(PassAttachment::DepthStencil, true), db);
    ASSERT_TRUE(dr.barrier);
    EXPECT_EQ(db.new_layout, kDsRo);
}

TEST(SyncTracker, RenderPassThatDiscardsTheAttachmentNeverForcesALayout) {
    State st;
    Barrier b;
    EXPECT_FALSE(track_pass_begin(st, pass_coverage(PassAttachment::DepthStencil, false), b).barrier);
    // an image that was a transfer destination and is cleared by the pass: only an execution dependency, no new layout
    State dst;
    Barrier tb;
    track(dst, S::eTransfer, A::eTransferWrite, kDst, true, tb);
    const UseResult r = track_pass_begin(dst, pass_coverage(PassAttachment::DepthStencil, false), b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(b.new_layout, kDst); // unchanged, keeps the layout it has
}

TEST(SyncTracker, BufferHostWriteThenTransferRead) {
    State st;
    Barrier b;
    track(st, S::eHost, A::eHostWrite, kNone, false, b);
    const UseResult r = track(st, S::eTransfer, A::eTransferRead, kNone, false, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::Raw);
    EXPECT_TRUE(has(b.src_stage, S::eHost));
    EXPECT_TRUE(has(b.src_access, A::eHostWrite));
    EXPECT_EQ(b.new_layout, kNone);
}

TEST(SyncTracker, ReadersAccumulateAndAreAllWaitedFor) {
    State st;
    Barrier b;
    track(st, S::eTransfer, A::eTransferWrite, kNone, false, b);
    track(st, S::eFragmentShader, A::eShaderRead, kNone, false, b);
    track(st, S::eComputeShader, A::eShaderRead, kNone, false, b);
    const UseResult r = track(st, S::eTransfer, A::eTransferWrite, kNone, false, b);
    ASSERT_TRUE(r.barrier);
    EXPECT_EQ(r.hazard, Hazard::War);
    EXPECT_TRUE(has(b.src_stage, S::eFragmentShader));
    EXPECT_TRUE(has(b.src_stage, S::eComputeShader));
}

TEST(SyncTracker, ObserveInsideARenderPassCountsAnUnsyncedUseAndKeepsTheStateUntouched) {
    State st;
    Barrier b;
    track(st, S::eComputeShader, A::eShaderWrite, kGeneral, false, b);
    config().observe_samples = true; // the check is opt-in (lab gate runs)
    const uint64_t before = stats().unsynced_in_pass.load();
    EXPECT_NE(Batch::observe(st, S::eFragmentShader, A::eShaderRead, kGeneral), Hazard::None);
    EXPECT_EQ(stats().unsynced_in_pass.load(), before + 1);
    // still flagged on the next use: the state did not pretend the barrier happened
    EXPECT_NE(Batch::observe(st, S::eFragmentShader, A::eShaderRead, kGeneral), Hazard::None);
}

TEST(SyncTracker, ObserveIsAFreeNoOpUnlessEnabled) {
    State st;
    Barrier b;
    track(st, S::eComputeShader, A::eShaderWrite, kGeneral, false, b);
    config().observe_samples = false;
    const uint64_t before = stats().unsynced_in_pass.load();
    EXPECT_EQ(Batch::observe(st, S::eFragmentShader, A::eShaderRead, kGeneral), Hazard::None);
    EXPECT_EQ(stats().unsynced_in_pass.load(), before);
    config().observe_samples = true;
}

TEST(SyncTracker, PassCoverageGivesTransferReadersAnExplicitDependency) {
    // sync validation reports WRITE_AFTER_READ for a draw after a vkCmdCopyImageToBuffer even though dependency [1] names TRANSFER
    State st;
    st.layout = kGeneral;
    note_pass_end(st, PassAttachment::Color);
    Barrier b;
    track(st, S::eTransfer, A::eTransferRead, kGeneral, false, b); // a write-back copy of the surface
    Barrier pass_barrier;
    const UseResult r = track_pass_begin(st, pass_coverage(PassAttachment::Color, true), pass_barrier);
    ASSERT_TRUE(r.barrier);
    EXPECT_TRUE(has(pass_barrier.src_stage, S::eTransfer));
    EXPECT_FALSE(any(pass_barrier.src_access));
    // sampled readers stay covered by the pass dependency
    State st2;
    st2.layout = kGeneral;
    note_pass_end(st2, PassAttachment::Color);
    track(st2, S::eFragmentShader, A::eShaderRead, kGeneral, false, b);
    EXPECT_FALSE(track_pass_begin(st2, pass_coverage(PassAttachment::Color, true), pass_barrier).barrier);
}

TEST(SyncTracker, TwoUsesOfOneImageInABatchMergeIntoOneBarrier) {
    State st;
    Batch batch;
    const vk::Image img{};
    const vk::ImageSubresourceRange range{ vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1 };
    const uint64_t merged = stats().merged.load();
    batch.use_image(st, img, range, S::eTransfer, A::eTransferWrite, kDst, true);
    batch.use_image(st, img, range, S::eFragmentShader, A::eShaderRead, kRead, false);
    EXPECT_EQ(stats().merged.load(), merged + 1);
    EXPECT_FALSE(batch.empty());
    EXPECT_EQ(st.layout, kRead);
}

TEST(SyncTracker, LegacyConversionNeverProducesAnEmptyStageMask) {
    EXPECT_EQ(to_legacy(Stage{}, false), vk::PipelineStageFlagBits::eTopOfPipe);
    EXPECT_EQ(to_legacy(Stage{}, true), vk::PipelineStageFlagBits::eBottomOfPipe);
    EXPECT_TRUE(to_legacy(S::eCopy, true) & vk::PipelineStageFlagBits::eTransfer);
    EXPECT_TRUE(to_legacy(S::eVertexAttributeInput, true) & vk::PipelineStageFlagBits::eVertexInput);
    EXPECT_TRUE(to_legacy(A::eShaderSampledRead) & vk::AccessFlagBits::eShaderRead);
}

TEST(SyncValidationMessages, TheLayersHazardFormatsAreCounted) {
    // verbatim from the Anbernic sync-validation run (runs-gpusync2-V)
    EXPECT_TRUE(is_sync_hazard_message("Validation layer: VkValidation:Queue[0xB400007CC83DD7A0]:I0:L929810911: vkQueueSubmit(): WRITE_AFTER_READ hazard detected. vkCmdDrawIndexed (from VkCommandBuffer 0xb400007ca86cb230 ..."));
    EXPECT_TRUE(is_sync_hazard_message("vkQueueSubmit(): WRITE_AFTER_WRITE hazard detected. vkCmdCopyImageToBuffer (from VkCommandBuffer 0x1 ..."));
    EXPECT_TRUE(is_sync_hazard_message("vkCmdDraw(): READ_AFTER_WRITE hazard detected."));
    EXPECT_TRUE(is_sync_hazard_message("SYNC-HAZARD-WRITE-AFTER-READ: older layer id"));
    EXPECT_FALSE(is_sync_hazard_message("vkCmdBeginRenderPass(): This render pass does not have VkRenderPassCreateInfo.pAttachments->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR"));
    EXPECT_FALSE(is_sync_hazard_message(""));
}

TEST(DirtyRect, RectsIntersectAndUnion) {
    IRect a{ 0, 0, 10, 10 }, b{ 10, 0, 20, 10 }, c{ 5, 5, 15, 15 };
    EXPECT_FALSE(a.intersects(b)); // touching edges do not overlap
    EXPECT_TRUE(a.intersects(c));
    EXPECT_FALSE(IRect{}.intersects(a));
    IRect u{};
    u.add(a);
    u.add(b);
    EXPECT_EQ(u.x1, 20);
    EXPECT_EQ(u.y1, 10);
    u.add(IRect{});
    EXPECT_EQ(u.x0, 0);
}

TEST(DirtyRect, ClearedImageIsClearedAgainWhereNothingWasWritten) {
    State st;
    st.content = Content::Cleared;
    st.dirty = IRect{ 0, 0, 100, 100 };
    // a later macroblock far from the written region: no load needed
    EXPECT_EQ(derive_load_in_area(st, IRect{ 200, 0, 300, 100 }, true), LoadChoice::Clear);
    // the same region (a restart in the macroblock that was drawn): the content is real
    EXPECT_EQ(derive_load_in_area(st, IRect{ 50, 50, 150, 150 }, true), LoadChoice::Load);
    st.dirty = IRect{};
    EXPECT_EQ(derive_load_in_area(st, IRect{ 0, 0, 960, 544 }, true), LoadChoice::Clear);
    st.content = Content::Dirty;
    EXPECT_EQ(derive_load_in_area(st, IRect{ 0, 0, 960, 544 }, true), LoadChoice::Load);
    st.content = Content::Invalidated;
    EXPECT_EQ(derive_load_in_area(st, IRect{ 0, 0, 960, 544 }, true), LoadChoice::DontCare);
    EXPECT_EQ(derive_load_in_area(st, IRect{ 0, 0, 960, 544 }, false), LoadChoice::DontCare); // never turns a non-load into a load
}

TEST(DirtyRect, APassCoversWholeBlocksOfWhatItWrites) {
    const auto same = [](const IRect &a, const IRect &b) { return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1; };
    const IRect target{ 0, 0, 384, 500 };
    EXPECT_TRUE(same(pass_area_for(target, IRect{ 40, 70, 60, 97 }), IRect{ 32, 64, 64, 128 }));
    EXPECT_TRUE(same(pass_area_for(target, IRect{ 32, 64, 64, 128 }), IRect{ 32, 64, 64, 128 }));
    EXPECT_TRUE(same(pass_area_for(target, IRect{ 350, 490, 900, 900 }), IRect{ 320, 480, 384, 500 })); // never out of the target
    EXPECT_TRUE(same(pass_area_for(target, IRect{ -50, -1, 5, 5 }), IRect{ 0, 0, 32, 32 }));
    // a macroblock that does not start at a block keeps its own edge
    EXPECT_TRUE(same(pass_area_for(IRect{ 100, 100, 300, 300 }, IRect{ 101, 101, 110, 290 }), IRect{ 100, 100, 128, 300 }));
    // nothing known: everything
    EXPECT_TRUE(same(pass_area_for(target, IRect{}), target));
    EXPECT_TRUE(same(pass_area_for(target, IRect{ 400, 0, 500, 20 }), target));
}

TEST(SyncTracker, EveryWriteGivesTheContentANewNameAndReadsKeepIt) {
    State st;
    EXPECT_EQ(st.content_id, 0u);
    Barrier b;
    track(st, S::eTransfer, A::eTransferWrite, vk::ImageLayout::eTransferDstOptimal, false, b);
    const uint64_t uploaded = st.content_id;
    EXPECT_NE(uploaded, 0u);
    track(st, S::eFragmentShader, A::eShaderRead, vk::ImageLayout::eGeneral, false, b);
    track(st, S::eTransfer, A::eTransferRead, vk::ImageLayout::eGeneral, false, b);
    EXPECT_EQ(st.content_id, uploaded);
    // a pass writes it, whether its own dependencies cover the use or a barrier is needed
    PassCoverage cov;
    cov.initial_layout = vk::ImageLayout::eGeneral;
    cov.dst_stages = S::eColorAttachmentOutput;
    cov.dst_access = A::eColorAttachmentRead | A::eColorAttachmentWrite;
    track_pass_begin(st, cov, b);
    const uint64_t drawn = st.content_id;
    EXPECT_NE(drawn, uploaded);
    State other;
    track(other, S::eTransfer, A::eTransferWrite, vk::ImageLayout::eTransferDstOptimal, false, b);
    EXPECT_NE(other.content_id, drawn);
    // dropped contents are not the old ones
    track(st, S::eTransfer, A::eTransferRead, vk::ImageLayout::eTransferSrcOptimal, true, b);
    EXPECT_NE(st.content_id, drawn);
}

TEST(DirtyRect, AClearedImageStaysClearedOutsideWhatThePassWrote) {
    State before;
    before.content = Content::Cleared;
    before.cleared_to.depth = 1.0f;
    before.dirty = IRect{ 0, 0, 10, 10 };
    State st = before;
    st.content = Content::Dirty; // the begin barrier marks the image written
    keep_cleared_after_pass_begin(st, before, IRect{ 20, 20, 30, 30 });
    EXPECT_EQ(st.content, Content::Cleared);
    EXPECT_EQ(st.dirty.x1, 30);
    EXPECT_EQ(st.dirty.x0, 0);
    // an image that was already dirty stays dirty
    State dirty_before;
    State st2 = dirty_before;
    st2.content = Content::Dirty;
    keep_cleared_after_pass_begin(st2, dirty_before, IRect{ 0, 0, 5, 5 });
    EXPECT_EQ(st2.content, Content::Dirty);
}
