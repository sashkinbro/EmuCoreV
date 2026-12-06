// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// The last-pipeline fast path and the setter change detection of the pipeline lookup.
#include <renderer/vulkan/pipeline_fast_key.h>

#include <gtest/gtest.h>

#include <cstring>

using namespace renderer::vulkan;

namespace {
using Key = PipelineFastKey<uintptr_t>;
struct Record {
    uint8_t bytes[64];
    Record() { std::memset(bytes, 0, sizeof(bytes)); }
};
} // namespace

TEST(PipelineFastKey, EmptyNeverMatches) {
    Key key;
    Record r;
    EXPECT_FALSE(key.matches(r.bytes, 64, 0, 0, {}));
}

TEST(PipelineFastKey, SameInputsReturnTheStoredPipeline) {
    Key key;
    Record r;
    key.store(r.bytes, 64, 0, 0, {}, 0x1234);
    ASSERT_TRUE(key.matches(r.bytes, 64, 0, 0, {}));
    EXPECT_EQ(key.pipeline(), 0x1234u);
}

TEST(PipelineFastKey, AnyChangedRecordByteMisses) {
    Key key;
    Record r;
    key.store(r.bytes, 64, 0, 0, {}, 7);
    for (size_t i = 0; i < 64; i++) {
        Record changed = r;
        changed.bytes[i] ^= 1;
        EXPECT_FALSE(key.matches(changed.bytes, 64, 0, 0, {})) << i;
    }
}

TEST(PipelineFastKey, AnyChangedExtraInputMisses) {
    Key key;
    Record r;
    Key::Extra base;
    key.store(r.bytes, 64, 0, 0, base, 7);
    auto miss = [&](auto mutate) {
        Key::Extra e = base;
        mutate(e);
        return !key.matches(r.bytes, 64, 0, 0, e);
    };
    EXPECT_TRUE(miss([](Key::Extra &e) { e.fragment_program = 1; }));
    EXPECT_TRUE(miss([](Key::Extra &e) { e.vertex_program = 1; }));
    EXPECT_TRUE(miss([](Key::Extra &e) { e.blending_hash = 1; })); // a program recreated at the same address
    EXPECT_TRUE(miss([](Key::Extra &e) { e.key_hash = 1; }));
    EXPECT_TRUE(miss([](Key::Extra &e) { e.type = 1; }));
    EXPECT_TRUE(miss([](Key::Extra &e) { e.variant = 1; }));
    EXPECT_TRUE(miss([](Key::Extra &e) { e.color_format = 1; }));
    EXPECT_TRUE(miss([](Key::Extra &e) { e.ds_format = 1; }));
    EXPECT_TRUE(miss([](Key::Extra &e) { e.ds_tests = 1; }));
    EXPECT_TRUE(miss([](Key::Extra &e) { e.samples = 1; }));
}

TEST(PipelineFastKey, SkippedRangeIsIgnoredOthersAreNot) {
    Key key;
    Record r;
    key.store(r.bytes, 64, 16, 4, {}, 9); // like the cull mode with extended dynamic state
    Record other = r;
    other.bytes[16] = 5;
    other.bytes[19] = 5;
    EXPECT_TRUE(key.matches(other.bytes, 64, 16, 4, {}));
    other.bytes[15] = 1;
    EXPECT_FALSE(key.matches(other.bytes, 64, 16, 4, {}));
    other = r;
    other.bytes[20] = 1;
    EXPECT_FALSE(key.matches(other.bytes, 64, 16, 4, {}));
    // asked without the skip the stored identity differs
    EXPECT_FALSE(key.matches(r.bytes, 64, 0, 0, {}));
}

TEST(PipelineFastKey, InvalidateDropsIt) {
    Key key;
    Record r;
    key.store(r.bytes, 64, 0, 0, {}, 3);
    key.invalidate();
    EXPECT_FALSE(key.matches(r.bytes, 64, 0, 0, {}));
}

TEST(PipelineFastKey, OversizedRecordIsNotStored) {
    Key key;
    Record r;
    key.store(r.bytes, Key::max_prefix + 1, 0, 0, {}, 3);
    EXPECT_FALSE(key.valid());
}

TEST(PipelineRefresh, AssignChangedReportsRealChangesOnly) {
    int v = 3;
    EXPECT_FALSE(assign_changed(v, 3));
    EXPECT_EQ(v, 3);
    EXPECT_TRUE(assign_changed(v, 4));
    EXPECT_EQ(v, 4);
    EXPECT_FALSE(assign_changed(v, 4));
}

TEST(PipelineEdsPrimitive, GroupsTriangleTopologiesAndKeepsOtherClassesDistinct) {
    EXPECT_EQ(eds_pipeline_primitive_type(SCE_GXM_PRIMITIVE_TRIANGLES), SCE_GXM_PRIMITIVE_TRIANGLES);
    EXPECT_EQ(eds_pipeline_primitive_type(SCE_GXM_PRIMITIVE_TRIANGLE_STRIP), SCE_GXM_PRIMITIVE_TRIANGLES);
    EXPECT_EQ(eds_pipeline_primitive_type(SCE_GXM_PRIMITIVE_TRIANGLE_FAN), SCE_GXM_PRIMITIVE_TRIANGLES);
    EXPECT_EQ(eds_pipeline_primitive_type(SCE_GXM_PRIMITIVE_TRIANGLE_EDGES), SCE_GXM_PRIMITIVE_TRIANGLE_EDGES);
    EXPECT_EQ(eds_pipeline_primitive_type(SCE_GXM_PRIMITIVE_LINES), SCE_GXM_PRIMITIVE_LINES);
    EXPECT_EQ(eds_pipeline_primitive_type(SCE_GXM_PRIMITIVE_POINTS), SCE_GXM_PRIMITIVE_POINTS);
}
