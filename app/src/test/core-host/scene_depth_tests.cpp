// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later
// A scene without a depth surface took the background depth of the scene before it, 0 for the first one: under LESS_EQUAL nothing was drawn
#include <renderer/gxm_types.h>

#include <gtest/gtest.h>

TEST(SceneDepth, NoSurfaceStartsFarAndTouchesNoMemory) {
    const SceGxmDepthStencilSurface s = scene_depth_stencil(nullptr);
    EXPECT_EQ(s.background_depth, 1.0f);
    EXPECT_EQ(s.stencil, 0u);
    EXPECT_EQ(s.mask, 1u);
    EXPECT_FALSE(s.force_load || s.force_store || s.depth_data || s.stencil_data);
    EXPECT_TRUE(s.disabled());
}

TEST(SceneDepth, ADisabledSurfaceKeepsItsBackground) {
    SceGxmDepthStencilSurface given{};
    given.background_depth = 0.25f;
    given.stencil = 7;
    given.force_load = given.force_store = 1;
    const SceGxmDepthStencilSurface s = scene_depth_stencil(&given);
    EXPECT_EQ(s.background_depth, 0.25f);
    EXPECT_EQ(s.stencil, 7u);
    EXPECT_FALSE(s.force_load || s.force_store);
}

TEST(SceneDepth, ASurfaceIsTakenAsItIs) {
    SceGxmDepthStencilSurface given{};
    given.set_format(SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24);
    given.depth_data = Ptr<void>(0x60000000);
    given.background_depth = 0.5f;
    given.force_load = 1;
    const SceGxmDepthStencilSurface s = scene_depth_stencil(&given);
    EXPECT_EQ(memcmp(&s, &given, sizeof(s)), 0);
}
