// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// The screen stayed black although the game ran (27 Dec 2026, Mali-G57 with the MaliSX2 driver): what the core does for the watch of the app.

#include <config/standard_picture.h>
#include <renderer/first_present.h>

#include <gtest/gtest.h>

#include <string>
#include <tuple>

namespace {
// The picture settings of config::Config::CurrentConfig, same names and defaults that are not all zero
struct Settings {
    float resolution_multiplier = 1.0f;
    int msaa_samples_override = 1;
    bool high_accuracy = true;
    std::string memory_mapping = "page-table";
    std::string screen_filter = "Bilinear";
    std::string frame_generation = "off";
    bool v_sync = true;
    int anisotropic_filtering = 1;
    bool async_pipeline_compilation = false;
    bool import_textures = false;
    int audio_volume = 100;
    auto all() const {
        return std::tie(resolution_multiplier, msaa_samples_override, high_accuracy, memory_mapping, screen_filter, frame_generation, v_sync, anisotropic_filtering,
            async_pipeline_compilation, import_textures);
    }
};
} // namespace

TEST(BlackScreen, EverySettingOfThePictureGoesBackToItsDefault) {
    Settings s{ 3.0f, 4, false, "native-buffer", "FSR", "quality", false, 16, true, true, 40 };
    config::use_standard_picture(s);
    EXPECT_EQ(s.all(), Settings{}.all());
    EXPECT_EQ(s.audio_volume, 40); // not a matter of the picture
}

TEST(BlackScreen, OneChangedSettingIsEnough) {
    Settings s;
    s.screen_filter = "FSR";
    config::use_standard_picture(s);
    EXPECT_EQ(s.all(), Settings{}.all());
}

// They did not show a picture: the same launch once more would not either
TEST(BlackScreen, StandardSettingsGetTheOtherRoad) {
    Settings s;
    config::use_standard_picture(s);
    EXPECT_NE(s.all(), Settings{}.all());
    EXPECT_FALSE(s.high_accuracy);
    EXPECT_EQ(s.memory_mapping, "double-buffer");
}

TEST(BlackScreen, PicturesOfTheGameAreCounted) {
    renderer::FirstPresentReadiness present;
    const uint64_t before = present.frames();
    present.fresh_frame();
    present.fresh_frame();
    EXPECT_EQ(present.frames(), before + 2);
    present.cancel(); // a save that is not loaded any more does not stop the count
    present.fresh_frame();
    EXPECT_EQ(present.frames(), before + 3);
}
