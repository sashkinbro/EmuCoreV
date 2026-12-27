// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// Areas of a system window that nobody can see are not drawn, everything else is.

#include <overlay/compiled_resource.h>

#include <gtest/gtest.h>

using Config = overlay::compiled_resource::command_config;
using Effect = overlay::compiled_resource::effect_type;

TEST(OverlayInvisible, AClearBackgroundIsNotDrawn) {
    Config clear;
    clear.color = { 0.f, 0.f, 0.f, 0.f };
    EXPECT_TRUE(clear.invisible());
    clear.color.a = 0.01f;
    EXPECT_FALSE(clear.invisible());
}

TEST(OverlayInvisible, ABorderAGlossOrALitButtonOnAClearGroundIsDrawn) {
    Config c;
    c.color = { 0.f, 0.f, 0.f, 0.f };
    c.active_effect = Effect::gloss;
    EXPECT_FALSE(c.invisible()) << "brings its own color";
    c.active_effect = Effect::btn_gloss;
    EXPECT_FALSE(c.invisible());
    c.active_effect = Effect::sdf;
    c.effect.sdf = {};
    EXPECT_TRUE(c.invisible());
    c.effect.sdf.border_color = { 1.f, 1.f, 1.f, 1.f };
    EXPECT_TRUE(c.invisible()) << "a border without a width";
    c.effect.sdf.bw = 2.f;
    EXPECT_FALSE(c.invisible());
    c.effect.sdf = {};
    c.effect.sdf.btn_gloss_height = 0.3f;
    EXPECT_FALSE(c.invisible());
}
