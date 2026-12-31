// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/free_picture.h>

#include <gtest/gtest.h>

namespace {
constexpr uint32_t A = 0x64d00000, B = 0x65000000, C = 0x65300000;

FreePicture two_pictures_in_turn() {
    FreePicture free;
    for (int i = 0; i < 4; ++i)
        free.queued(i % 2 ? B : A);
    return free;
}
} // namespace

TEST(FreePicture, ThePictureBeforeTheShownOneIsFree) {
    const FreePicture free = two_pictures_in_turn(); // B is on the screen
    EXPECT_TRUE(free.is_free(A, B));
    EXPECT_FALSE(free.is_free(B, B)) << "it is what the screen shows, and may be shown again";
    EXPECT_FALSE(free.is_free(0, B)) << "a scene without a picture";
}

TEST(FreePicture, AWrongGuessTakesItBack) {
    const FreePicture free = two_pictures_in_turn();
    EXPECT_FALSE(free.is_free(A, A)) << "the game showed A once more";
    EXPECT_FALSE(free.is_free(A, C)) << "the game showed something else, the order is not known any more";
}

TEST(FreePicture, WithoutAKnownOrderEveryPictureWaitsForItsFlip) {
    FreePicture free = two_pictures_in_turn();
    free.queued(0); // shown at the flip: pictures drawn before it may not have been on the screen yet
    EXPECT_FALSE(free.is_free(A, B));
    free.queued(A);
    free.queued(B);
    free.queued(A);
    EXPECT_FALSE(free.is_free(B, A)) << "too early to trust the order again";
    free.queued(B);
    EXPECT_TRUE(free.is_free(A, B));
}

TEST(FreePicture, ThreePicturesInTurn) {
    FreePicture free;
    for (const uint32_t picture : { A, B, C, A, B, C })
        free.queued(picture);
    EXPECT_TRUE(free.is_free(A, C));
    EXPECT_FALSE(free.is_free(C, C));
}
