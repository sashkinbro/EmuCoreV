// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

// The general settings reach every launch. The app writes config.yml while the core, created once per process, has its copy
// in memory: a setting changed after the start of the app did nothing in games without a profile of their own.
// The real config.cpp and settings.cpp with real files.

#include <config/functions.h>
#include <config/profile_overrides.h>
#include <config/settings.h>
#include <config/state.h>

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>

namespace {

class ConfigReload : public testing::Test {
protected:
    fs::path folder;
    Config running; // the copy of the core

    void SetUp() override {
        folder = fs::temp_directory_path() / fs::unique_path("ecv-config-%%%%-%%%%");
        fs::create_directories(folder / "config");
        running.config_path = folder;
    }
    void TearDown() override {
        fs::remove_all(folder);
    }
    void app_writes(const std::string &text, const char *name = "config.yml") const {
        std::ofstream((folder / name).string(), std::ios::binary) << text;
    }
    std::string file() const {
        std::ostringstream out;
        out << std::ifstream((folder / "config.yml").string(), std::ios::binary).rdbuf();
        return out.str();
    }
    // what setup_game_launch does before a game
    const Config::CurrentConfig &launch(const char *title) {
        EXPECT_EQ(config::reload_config(running), Success);
        config::set_current_config(running, folder, title);
        return running.current_config;
    }
};

TEST_F(ConfigReload, ASettingChangedAfterTheStartReachesTheNextGame) {
    app_writes("config-schema-version: 9\n");
    EXPECT_EQ(launch("PCSF00270").resolution_multiplier, 1.f);

    app_writes("resolution-multiplier: 2\nframe-generation: quality\nanisotropic-filtering: 16\nscreen-filter: FSR\naspect-ratio: 4-3\n"
               "msaa-samples: 4\nv-sync: false\nhigh-accuracy: false\nmemory-mapping: double-buffer\naudio-volume: 40\nsys-lang: 8\nhttp-enable: false\n");
    const auto &game = launch("PCSF00270");
    EXPECT_EQ(game.resolution_multiplier, 2.f);
    EXPECT_EQ(game.frame_generation, "quality");
    EXPECT_EQ(game.anisotropic_filtering, 16);
    EXPECT_EQ(game.screen_filter, "FSR");
    EXPECT_EQ(game.aspect_ratio, "4-3");
    EXPECT_EQ(game.msaa_samples_override, 4);
    EXPECT_FALSE(game.v_sync);
    EXPECT_FALSE(game.high_accuracy);
    EXPECT_EQ(game.memory_mapping, "double-buffer");
    EXPECT_EQ(game.audio_volume, 40);
    EXPECT_EQ(game.sys_lang, 8);
    EXPECT_FALSE(running.http_enable);
}

TEST_F(ConfigReload, ASettingBackAtItsDefaultLeavesTheFileAndTheGame) {
    app_writes("resolution-multiplier: 3\nframe-generation: performance\n");
    EXPECT_EQ(launch("PCSF00270").resolution_multiplier, 3.f);
    app_writes("config-schema-version: 9\n"); // only what differs from the defaults is written
    EXPECT_EQ(launch("PCSF00270").resolution_multiplier, 1.f);
    EXPECT_EQ(running.current_config.frame_generation, "off");
}

TEST_F(ConfigReload, AGameWithItsOwnValueKeepsItAndFollowsTheRest) {
    app_writes(R"(<config><gpu resolution-multiplier="3" anisotropic-filtering="2"/><emucorev user-overrides="resolutionMultiplier"/></config>)",
        "config/config_PCSF00270.xml");
    app_writes("resolution-multiplier: 2\nanisotropic-filtering: 8\n");
    EXPECT_EQ(launch("PCSF00270").resolution_multiplier, 3.f);
    EXPECT_EQ(running.current_config.anisotropic_filtering, 8);
    EXPECT_EQ(launch("PCSB00106").resolution_multiplier, 2.f) << "the game before leaves nothing behind";
}

// Every setting of the shared table, not only those somebody thought of: another value in the file has to come out at the game.
TEST_F(ConfigReload, NoSettingOfTheTableIsForgottenOnTheWay) {
    Config changed;
    const auto other = [](const char *, const char *, const char *, auto &value) {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, bool>)
            value = !value;
        else if constexpr (std::is_same_v<T, std::string>)
            value = "other";
        else
            value = static_cast<T>(value + 1);
    };
    config::profile_overrides::visit_shared_fields(other, changed);
    ASSERT_EQ(config::serialize_config(changed, folder), Success);

    const auto &game = launch("PCSF00270");
    const auto compare = [](const char *name, const char *, const char *, const auto &wanted, const auto &got) { EXPECT_EQ(wanted, got) << name; };
    config::profile_overrides::visit_shared_fields(compare, changed, game);
}

// The same signs as in EverySettingReachesEveryGameTest.aNameWithAnySignsStaysAsItIs of the app, as the app writes them.
TEST_F(ConfigReload, ANameWithAnySignsIsReadAsTheAppWroteIt) {
    app_writes(R"(front-camera-id: "15:Bob \"The Mic\""
back-camera-id: "C:\\new\\table"
front-camera-image: it's
back-camera-image: "- a # b"
)");
    ASSERT_EQ(config::reload_config(running), Success);
    EXPECT_EQ(running.front_camera_id, "15:Bob \"The Mic\"");
    EXPECT_EQ(running.back_camera_id, "C:\\new\\table");
    EXPECT_EQ(running.front_camera_image, "it's");
    EXPECT_EQ(running.back_camera_image, "- a # b");
}

TEST_F(ConfigReload, WhatBelongsToTheRunningCoreStays) {
    running.user_id = "01";
    running.set_vita_fs_path(folder);
    running.controller_binds = { 1, 2, 3 };
    running.controller_axis_binds = { 4, 5 };
    const auto data = running.vita_fs_path;
    app_writes("resolution-multiplier: 2\nuser-id: 00\npref-path: /elsewhere\n");
    ASSERT_EQ(config::reload_config(running), Success);
    EXPECT_EQ(running.user_id, "01");
    EXPECT_EQ(running.vita_fs_path, data);
    EXPECT_EQ(running.controller_binds.size(), 3u);
    EXPECT_EQ(running.controller_axis_binds.size(), 2u);
    EXPECT_EQ(running.resolution_multiplier, 2.f);
}

TEST_F(ConfigReload, AnotherUserDoesNotBringOldSettingsBack) {
    app_writes("resolution-multiplier: 1.5\n");
    ASSERT_EQ(config::reload_config(running), Success);
    app_writes("resolution-multiplier: 2\nframe-generation: quality\n"); // changed in the app meanwhile
    ASSERT_EQ(config::store_active_user(running, "02"), Success);
    EXPECT_NE(file().find("resolution-multiplier: 2"), std::string::npos) << file();
    EXPECT_NE(file().find("frame-generation: quality"), std::string::npos) << file();
    EXPECT_NE(file().find("user-id"), std::string::npos) << file();
    EXPECT_EQ(running.user_id, "02");
}

TEST_F(ConfigReload, ABrokenFileChangesNothing) {
    app_writes("resolution-multiplier: 2\n");
    ASSERT_EQ(config::reload_config(running), Success);
    app_writes("resolution-multiplier: [");
    EXPECT_NE(config::reload_config(running), Success);
    EXPECT_EQ(running.resolution_multiplier, 2.f);
    EXPECT_NE(config::store_active_user(running, "03"), Success);
    EXPECT_EQ(file(), "resolution-multiplier: [") << "a file nobody understands is not written over with old settings";
}

TEST_F(ConfigReload, NoFileIsEverySettingAtItsDefault) {
    app_writes("resolution-multiplier: 2\n");
    ASSERT_EQ(config::reload_config(running), Success);
    fs::remove(folder / "config.yml");
    ASSERT_EQ(config::reload_config(running), Success);
    EXPECT_EQ(running.resolution_multiplier, 1.f);
}

} // namespace
