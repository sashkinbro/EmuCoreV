// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

// shader/fetch_add.h: which programs only add something to the colour they read. The modules are data/fetch_add/*.spvasm.

#include <gtest/gtest.h>

#include <shader/fetch_add.h>

#include <iterator>
#include <vector>

#include "fetch_add_modules.inc"

namespace {

template <size_t N>
bool adds(const uint32_t (&words)[N], const uint32_t write_mask = 0xF) {
    return shader::adds_to_fetched_colour(words, N, write_mask);
}

} // namespace

TEST(FetchAdd, LightThroughSaturatedHalvesIsAnAddition) {
    EXPECT_TRUE(adds(kAddLight));
    EXPECT_TRUE(adds(kAddChannelByChannel));
}

TEST(FetchAdd, AChannelIsAddedToKeptOrNotWritten) {
    EXPECT_TRUE(adds(kAddAlphaKept));
    EXPECT_FALSE(adds(kAddAlphaOwn));
    EXPECT_TRUE(adds(kAddAlphaOwn, 0x7)); // the game does not write alpha
    EXPECT_FALSE(adds(kAddAlphaOwn, 0x8));
}

TEST(FetchAdd, AnyOtherUseOfTheColourIsNoAddition) {
    EXPECT_FALSE(adds(kAddScaled));
    EXPECT_FALSE(adds(kAddSwapped));
    EXPECT_FALSE(adds(kAddTwice));
    EXPECT_FALSE(adds(kAddSubtracted));
    EXPECT_FALSE(adds(kAddSaturatedAtOne));
    EXPECT_FALSE(adds(kAddBranch));
    EXPECT_FALSE(adds(kAddLeaks));
    EXPECT_FALSE(adds(kAddReadBack));
}

TEST(FetchAdd, NothingIsSaidAboutAProgramThatWritesNoColour) {
    EXPECT_FALSE(adds(kAddNotWritten));
    EXPECT_FALSE(adds(kAddLight, 0));
}

TEST(FetchAdd, ACutOffModuleIsRefused) {
    for (size_t words = 0; words < std::size(kAddLight); words++) {
        const std::vector<uint32_t> part(kAddLight, kAddLight + words); // so that a read behind the end is seen
        // the last two words are the end of the function: everything has been looked at by then
        if (words + 2 < std::size(kAddLight))
            EXPECT_FALSE(shader::adds_to_fetched_colour(part.data(), part.size(), 0xF)) << words;
    }
}
