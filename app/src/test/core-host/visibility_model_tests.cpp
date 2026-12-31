// P8: visibility (occlusion) buffer model: slot allocation, per-entry accumulation, face selection and the two-sided split.
#include <renderer/vulkan/depth_stencil_model.h>
#include <renderer/vulkan/visibility_model.h>

#include <gtest/gtest.h>

#include <algorithm>

using namespace renderer::vulkan;
using namespace renderer::vulkan::visibility;

TEST(Visibility, EveryActivationGetsItsOwnSlot) {
    SceneQueries scene;
    EXPECT_EQ(scene.begin(3, true, 16, 64), 0);
    EXPECT_EQ(scene.begin(5, false, 16, 64), 1);
    EXPECT_EQ(scene.begin(3, true, 16, 64), 2); // the same entry again later in the scene: a new slot, never a second begin of slot 0
    EXPECT_EQ(scene.slots(), 3u);
}

TEST(Visibility, IndexOutsideTheBufferIsDroppedNotWrappedToZero) {
    SceneQueries scene;
    EXPECT_EQ(scene.begin(16, true, 16, 64), -1);
    EXPECT_EQ(scene.begin(0xFFFFFFFFu, true, 16, 64), -1);
    EXPECT_TRUE(scene.empty());
    EXPECT_EQ(scene.begin(15, true, 16, 64), 0);
}

TEST(Visibility, ExhaustedPoolStopsCounting) {
    SceneQueries scene;
    for (uint32_t i = 0; i < 4; i++)
        EXPECT_EQ(scene.begin(0, true, 4, 4), static_cast<int32_t>(i));
    EXPECT_EQ(scene.begin(0, true, 4, 4), -1);
}

TEST(Visibility, IncrementEntriesAddTheirSlotsUp) {
    const std::vector<Activation> acts = { { 2, true }, { 7, true }, { 2, true } };
    const uint32_t results[] = { 10, 4, 5 };
    const auto v = resolve(acts, results);
    ASSERT_EQ(v.size(), 2u);
    EXPECT_EQ(v[0].entry, 2u);
    EXPECT_EQ(v[0].value, 15u);
    EXPECT_EQ(v[1].entry, 7u);
    EXPECT_EQ(v[1].value, 4u);
}

TEST(Visibility, IncrementSaturates) {
    const std::vector<Activation> acts = { { 1, true }, { 1, true } };
    const uint32_t results[] = { 0xFFFFFFF0u, 0x100u };
    EXPECT_EQ(resolve(acts, results)[0].value, 0xFFFFFFFFu);
}

TEST(Visibility, SetEntriesAreFlagsWhateverTheSampleCount) {
    const std::vector<Activation> acts = { { 0, false }, { 1, false }, { 0, false } };
    const uint32_t results[] = { 0, 12345, 77 };
    const auto v = resolve(acts, results);
    ASSERT_EQ(v.size(), 2u);
    EXPECT_EQ(v[0].value, 1u); // visible in the second draw of entry 0
    EXPECT_EQ(v[1].value, 1u);
    const uint32_t none[] = { 0, 0, 0 };
    EXPECT_EQ(resolve(acts, none)[0].value, 0u);
}

TEST(Visibility, EntriesComeOutSortedOnce) {
    const std::vector<Activation> acts = { { 9, true }, { 1, true }, { 5, true }, { 1, true } };
    const uint32_t results[] = { 1, 2, 3, 4 };
    const auto v = resolve(acts, results);
    ASSERT_EQ(v.size(), 3u);
    EXPECT_EQ(v[0].entry, 1u);
    EXPECT_EQ(v[1].entry, 5u);
    EXPECT_EQ(v[2].entry, 9u);
}

TEST(Visibility, BackFaceUsesFrontStateWhenOneSided) {
    const Face front{ 4, true }, back{ 9, false };
    EXPECT_EQ(effective_face(front, back, true, false).index, 4);
    EXPECT_EQ(effective_face(front, back, true, true).index, 9);
    EXPECT_EQ(effective_face(front, back, false, true).index, 4);
}

// Uncharted: Golden Abyss switches the fragment program of the back faces off once, draws one-sided and lights its scenes by reading the
// colour. Taken for a draw without fragments, each light waited for the one before it.
TEST(DepthStencilModel, TheBackModeOfAOneSidedDrawMeansNothing) {
    using namespace renderer::vulkan::dsmodel;
    constexpr auto on = SCE_GXM_FRAGMENT_PROGRAM_ENABLED, off = SCE_GXM_FRAGMENT_PROGRAM_DISABLED;
    EXPECT_EQ(fragment_stage(false, on, off), FragmentStage::On);
    EXPECT_EQ(fragment_stage(false, on, on), FragmentStage::On);
    EXPECT_EQ(fragment_stage(false, off, on), FragmentStage::Off);
    EXPECT_EQ(fragment_stage(false, off, off), FragmentStage::Off);
    EXPECT_EQ(fragment_stage(true, on, on), FragmentStage::On);
    EXPECT_EQ(fragment_stage(true, off, off), FragmentStage::Off);
    EXPECT_EQ(fragment_stage(true, on, off), FragmentStage::PerFace);
    EXPECT_EQ(fragment_stage(true, off, on), FragmentStage::PerFace);
}

TEST(Visibility, DifferentFaceEntriesSplitATwoSidedDrawOnlyWhenBothFacesSurvive) {
    using namespace renderer::vulkan::dsmodel;
    FaceState front, back;
    front.visibility = { 1, true };
    back.visibility = { 2, true };
    EXPECT_EQ(plan_faces(true, SCE_GXM_CULL_NONE, front, back), FacePlan::Split);
    EXPECT_EQ(plan_faces(true, SCE_GXM_CULL_CW, front, back), FacePlan::Front); // back faces culled
    EXPECT_EQ(plan_faces(true, SCE_GXM_CULL_CCW, front, back), FacePlan::Back); // front faces culled
    EXPECT_EQ(plan_faces(false, SCE_GXM_CULL_NONE, front, back), FacePlan::Front); // one sided: back state unused
    back.visibility = front.visibility;
    EXPECT_EQ(plan_faces(true, SCE_GXM_CULL_NONE, front, back), FacePlan::Front); // equal state: one draw
}

// Killzone: the elevator door blinked for the frames its occlusion test draw was dropped (pipeline still compiling): the entry stayed
// 0, the game read "occluded" and culled the door. A test that could not run must read "visible".
TEST(Visibility, SkippedSetDrawReportsVisible) {
    SceneQueries scene;
    scene.assume_visible(5, false, 16);
    EXPECT_FALSE(scene.empty()); // the scene is resolved although it has no query slot
    EXPECT_EQ(scene.slots(), 0u);
    const auto v = resolve(scene.activations, nullptr, scene.assumed_visible);
    ASSERT_EQ(v.size(), 1u);
    EXPECT_EQ(v[0].entry, 5u);
    EXPECT_EQ(v[0].value, 1u);
}

TEST(Visibility, SkippedIncrementDrawInventsNoCount) {
    SceneQueries scene;
    scene.assume_visible(5, true, 16);
    EXPECT_TRUE(scene.empty());
}

TEST(Visibility, SkippedDrawOutsideTheBufferIsIgnored) {
    SceneQueries scene;
    scene.assume_visible(16, false, 16);
    EXPECT_TRUE(scene.empty());
}

TEST(Visibility, AssumedVisibleNeverLowersACountedEntry) {
    SceneQueries scene;
    scene.begin(2, true, 16, 64);
    scene.begin(3, false, 16, 64);
    scene.assume_visible(2, false, 16); // a skipped SET draw on an entry that also counts: the count stays
    scene.assume_visible(3, false, 16); // the real SET result was 0, the skipped draw may have been visible
    const uint32_t results[] = { 7, 0 };
    const auto v = resolve(scene.activations, results, scene.assumed_visible);
    ASSERT_EQ(v.size(), 2u);
    EXPECT_EQ(v[0].value, 7u);
    EXPECT_EQ(v[1].value, 1u);
}

TEST(Visibility, ResolveMatchesTheEntryScanOnManyActivations) {
    // the straightforward per-activation scan of the entries so far, kept here as the reference
    std::vector<Activation> acts;
    std::vector<uint32_t> results;
    uint32_t seed = 12345;
    auto next = [&] { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    for (int i = 0; i < 600; i++) {
        acts.push_back({ next() % 40, (next() & 1) != 0 });
        results.push_back((next() % 7 == 0) ? 0xFFFFFFF0u : next() % 50);
    }
    const std::vector<uint32_t> assumed = { 3, 99, 3, 17 };
    std::vector<EntryValue> ref;
    for (size_t slot = 0; slot < acts.size(); slot++) {
        const uint32_t add = acts[slot].increment ? results[slot] : (results[slot] != 0 ? 1u : 0u);
        auto it = std::find_if(ref.begin(), ref.end(), [&](const EntryValue &v) { return v.entry == acts[slot].entry; });
        if (it == ref.end())
            ref.push_back({ acts[slot].entry, add });
        else {
            const uint64_t sum = static_cast<uint64_t>(it->value) + add;
            it->value = acts[slot].increment ? static_cast<uint32_t>(std::min<uint64_t>(sum, 0xFFFFFFFFu)) : std::max(it->value, add);
        }
    }
    for (const uint32_t entry : assumed) {
        auto it = std::find_if(ref.begin(), ref.end(), [&](const EntryValue &v) { return v.entry == entry; });
        if (it == ref.end())
            ref.push_back({ entry, 1u });
        else if (it->value == 0)
            it->value = 1u;
    }
    std::sort(ref.begin(), ref.end(), [](const EntryValue &l, const EntryValue &r) { return l.entry < r.entry; });
    const auto got = resolve(acts, results.data(), assumed);
    ASSERT_EQ(got.size(), ref.size());
    for (size_t i = 0; i < ref.size(); i++) {
        EXPECT_EQ(got[i].entry, ref[i].entry);
        EXPECT_EQ(got[i].value, ref[i].value);
    }
}
