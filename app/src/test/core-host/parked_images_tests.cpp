// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/vulkan/parked_images.h>

#include <gtest/gtest.h>

#include <vector>

namespace {
struct Image {
    uint32_t width = 0, height = 0;
    int format = 0;
    int number = 0;
};
using Parked = renderer::vulkan::ParkedImages<Image>;

struct Depths {
    Parked parked;
    std::vector<int> dropped;
    uint64_t scene = 0, frame = 0;
    int made = 0;

    void park(const Image &image) {
        parked.park(Image(image), scene, frame, [&](const Image &old) { dropped.push_back(old.number); });
    }
    std::optional<Image> take(const uint32_t width, const uint32_t height, const int format = 1) {
        return parked.take(width, height, format, scene, frame, [&](const Image &old) { dropped.push_back(old.number); });
    }
    Image take_or_make(const uint32_t width, const uint32_t height) {
        if (const auto image = take(width, height))
            return *image;
        return { width, height, 1, ++made };
    }
};
} // namespace

// Killzone: three scenes of a frame have their depth at one address. It is three images in all, not three new ones in every frame
TEST(ParkedImages, ScenesThatShareAnAddressTakeTurnsWithTheirImages) {
    Depths depths;
    Image image;
    for (depths.frame = 0; depths.frame < 100; depths.frame++) {
        for (const auto &[width, height] : { std::pair{ 384u, 192u }, std::pair{ 1920u, 1088u }, std::pair{ 240u, 136u } }) {
            depths.scene++;
            if (image.number != 0)
                depths.park(image);
            image = depths.take_or_make(width, height);
            EXPECT_EQ(image.width, width);
            EXPECT_EQ(image.height, height);
        }
    }
    EXPECT_EQ(depths.made, 3);
    EXPECT_TRUE(depths.dropped.empty());
}

TEST(ParkedImages, OnlyAnImageOfThatSizeAndFormatOfAnEarlierScene) {
    Depths depths;
    depths.scene = 5;
    depths.park({ 64, 32, 1, 1 });
    EXPECT_FALSE(depths.take(64, 32)); // its scene still draws into it
    depths.scene = 6;
    EXPECT_FALSE(depths.take(32, 32));
    EXPECT_FALSE(depths.take(64, 64));
    EXPECT_FALSE(depths.take(64, 32, 2));
    ASSERT_TRUE(depths.take(64, 32));
    EXPECT_FALSE(depths.take(64, 32)); // it is gone
    EXPECT_TRUE(depths.dropped.empty());
}

TEST(ParkedImages, NothingIsKeptForLongOrInGreatNumber) {
    Depths depths;
    for (int i = 1; i <= 6; i++) {
        depths.scene++;
        depths.park({ static_cast<uint32_t>(i), 1, 1, i });
    }
    EXPECT_EQ(depths.parked.size(), Parked::max_images);
    EXPECT_EQ(depths.dropped, (std::vector<int>{ 1, 2 }));
    depths.frame = Parked::lifetime_frames;
    EXPECT_FALSE(depths.take(100, 100));
    EXPECT_EQ(depths.dropped.size(), 2u);
    depths.frame++;
    EXPECT_FALSE(depths.take(100, 100));
    EXPECT_EQ(depths.dropped, (std::vector<int>{ 1, 2, 3, 4, 5, 6 }));
    EXPECT_EQ(depths.parked.size(), 0u);

    depths.park({ 1, 1, 1, 7 });
    depths.parked.clear([&](const Image &old) { depths.dropped.push_back(old.number); });
    EXPECT_EQ(depths.dropped.back(), 7);
    EXPECT_EQ(depths.parked.size(), 0u);
}
