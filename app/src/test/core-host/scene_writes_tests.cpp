// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// When a draw that samples the surface its own scene renders to needs a new render pass (renderer/vulkan/scene_writes.h)

#include <renderer/vulkan/scene_writes.h>

#include <gtest/gtest.h>

using renderer::vulkan::SceneWrites;
using Rect = SceneWrites::Rect;

TEST(SceneWrites, OnlyWhatTheOpenPassDrewNeedsANewOne) {
    SceneWrites scene;
    scene.begin_scene();
    scene.begin_pass();
    scene.add({ 0, 0, 128, 256 }, SceneWrites::no_block);
    EXPECT_TRUE(scene.open_pass_wrote({ 0, 0, 128, 240 }));
    EXPECT_FALSE(scene.open_pass_wrote({ 128, 0, 256, 240 })) << "beside it";
    EXPECT_FALSE(scene.open_pass_wrote({ 0, 256, 64, 300 })) << "touching is not overlapping";
    scene.begin_pass();
    EXPECT_FALSE(scene.open_pass_wrote({ 0, 0, 128, 240 })) << "drawn by a pass that has ended";
    scene.add({ 0, 256, 64, 384 }, SceneWrites::no_block);
    EXPECT_TRUE(scene.open_pass_wrote({ 0, 256, 64, 376 }));
}

TEST(SceneWrites, ACopyIsGoodUntilItsPlaceIsDrawnToAgain) {
    SceneWrites scene;
    scene.begin_scene();
    scene.begin_pass();
    scene.add({ 0, 0, 64, 64 }, SceneWrites::no_block);
    const size_t copy = scene.mark();
    EXPECT_FALSE(scene.written_since(copy, { 0, 0, 64, 64 }, SceneWrites::no_block));
    scene.begin_pass();
    scene.add({ 64, 0, 128, 64 }, SceneWrites::no_block);
    EXPECT_FALSE(scene.written_since(copy, { 0, 0, 64, 64 }, SceneWrites::no_block)) << "drawn elsewhere";
    // the same place as before the copy: it must not be taken for the draw the copy holds
    scene.add({ 0, 0, 64, 64 }, SceneWrites::no_block);
    EXPECT_TRUE(scene.written_since(copy, { 0, 0, 64, 64 }, SceneWrites::no_block));
}

TEST(SceneWrites, ARepeatedDrawBehindACopyIsSeen) {
    SceneWrites scene;
    scene.begin_scene();
    scene.begin_pass();
    scene.add({ 0, 0, 64, 64 }, 1);
    scene.add({ 8, 8, 16, 16 }, 1);
    const size_t copy = scene.mark();
    scene.add({ 0, 0, 64, 64 }, 1);
    EXPECT_TRUE(scene.written_since(copy, { 0, 0, 8, 8 }, 2));
}

TEST(SceneWrites, ADrawDoesNotSeeItsOwnMacroblock) {
    SceneWrites scene;
    scene.begin_scene();
    scene.begin_pass();
    const size_t copy = scene.mark();
    scene.add({ 0, 0, 64, 64 }, 5);
    const Rect whole{ 0, 0, 512, 512 };
    EXPECT_FALSE(scene.written_since(copy, whole, 5));
    EXPECT_TRUE(scene.written_since(copy, whole, 6));
    EXPECT_TRUE(scene.written_since(copy, whole, SceneWrites::no_block));
}

TEST(SceneWrites, ANewSceneForgetsTheOldOne) {
    SceneWrites scene;
    scene.begin_scene();
    scene.begin_pass();
    scene.add({ 0, 0, 64, 64 }, SceneWrites::no_block);
    scene.add({ 0, 0, 0, 64 }, SceneWrites::no_block);
    scene.begin_scene();
    scene.begin_pass();
    EXPECT_FALSE(scene.open_pass_wrote({ 0, 0, 64, 64 }));
    EXPECT_EQ(scene.mark(), 0u);
}
