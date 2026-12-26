// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <renderer/texture_answers.h>

#include <gtest/gtest.h>

#include <map>
#include <random>

using Answers = renderer::TextureAnswers<int>;
using Key = Answers::Key;

namespace {
constexpr Key key_of(const uint32_t n) { return { 0x81000000u + n * 0x40, 0x9e01ff00u, 0x20000000u + n * 0x1000, 0u }; }
} // namespace

TEST(TextureAnswers, TheSameTextureInTheSameSceneIsKnown) {
    Answers answers;
    answers.enter(5, 1);
    EXPECT_EQ(answers.find(key_of(1)), nullptr);
    answers.learn(key_of(1), 11);
    answers.enter(5, 1);
    ASSERT_NE(answers.find(key_of(1)), nullptr);
    EXPECT_EQ(*answers.find(key_of(1)), 11);
}

// A new scene may have drawn into it, a change may have replaced its image: nothing of before holds
TEST(TextureAnswers, ASceneOrAChangeForgetsAll) {
    Answers answers;
    answers.enter(5, 1);
    answers.learn(key_of(1), 11);
    answers.enter(6, 1);
    EXPECT_EQ(answers.find(key_of(1)), nullptr);
    answers.learn(key_of(1), 12);
    answers.enter(6, 2);
    EXPECT_EQ(answers.find(key_of(1)), nullptr);
    // going back does not bring the old answers back: a loaded save starts with small numbers again
    answers.enter(5, 1);
    EXPECT_EQ(answers.find(key_of(1)), nullptr);
}

TEST(TextureAnswers, NothingIsKnownBeforeAnythingWasLearned) {
    Answers answers;
    EXPECT_EQ(answers.find({ 0, 0, 0, 0 }), nullptr);
    answers.enter(0, 0);
    EXPECT_EQ(answers.find({ 0, 0, 0, 0 }), nullptr);
}

// Every bit of the descriptor means something: address, size, filter, swizzle, palette
TEST(TextureAnswers, OneOtherBitIsAnotherTexture) {
    Answers answers;
    answers.enter(1, 1);
    const Key key = key_of(7);
    answers.learn(key, 70);
    for (size_t word = 0; word < 4; word++) {
        for (uint32_t bit = 0; bit < 32; bit++) {
            Key other = key;
            other[word] ^= 1u << bit;
            EXPECT_EQ(answers.find(other), nullptr) << word << ":" << bit;
        }
    }
}

// Against a plain map that forgets at the same moments: an answer may be missing (two in one place), never wrong
TEST(TextureAnswers, NeverAWrongAnswer) {
    std::mt19937 random(20261226);
    Answers answers;
    std::map<Key, int> truth;
    uint64_t scene = 1, changes = 1;
    size_t known = 0, asked = 0;
    for (int step = 0; step < 200000; step++) {
        const uint32_t what = random() % 1000;
        if (what < 3) {
            scene++;
            truth.clear();
        } else if (what < 6) {
            changes++;
            truth.clear();
        }
        answers.enter(scene, changes);
        const Key key = key_of(random() % 60);
        const int *const answer = answers.find(key);
        const auto right = truth.find(key);
        asked += right != truth.end();
        if (answer) {
            known++;
            ASSERT_NE(right, truth.end()) << "step " << step;
            ASSERT_EQ(*answer, right->second) << "step " << step;
        } else {
            const int made = static_cast<int>(random());
            truth[key] = made;
            answers.learn(key, made);
        }
    }
    // and it is worth having: neighbouring descriptors do not push each other out
    EXPECT_GT(known, asked * 8 / 10);
}
