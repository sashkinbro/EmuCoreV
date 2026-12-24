// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later
// The rate converter of the NGS player voices against recordings of a real console, and what a save state needs of it.
#include <gtest/gtest.h>

#include <ngs/rate_converter.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {
using ngs::RateConverter;

// the sound the console played: left as recorded, right its negative
std::vector<float> noise(const size_t frames) {
    std::vector<float> samples;
    uint32_t z = 12345;
    for (size_t i = 0; i < frames; i++) {
        z = z * 1103515245u + 12345u;
        const float value = static_cast<int16_t>(z >> 16) / 32768.0f;
        samples.push_back(value);
        samples.push_back(-value);
    }
    return samples;
}

// The console calculates with whole numbers and rounds down: up to 2.6 below or above in 48 recordings.
constexpr float console_rounding = 3.0f;

struct Recording {
    float rate, scalar;
    int first_buffer, times, more, place;
    int values[48];
};
const Recording recordings[] = {
#include "data/vita_rate_converter.inc"
};

std::vector<float> play(const std::vector<float> &sound, const uint32_t step, const uint32_t frames, const uint32_t grain, const bool ends) {
    RateConverter converter;
    std::vector<float> out;
    size_t fed = 0;
    const size_t total = sound.size() / 2;
    while (out.size() / 2 < frames) {
        const uint32_t missing = std::min<uint32_t>(grain, frames - static_cast<uint32_t>(out.size() / 2));
        if (converter.take(missing, step, out) != 0)
            continue;
        const size_t input = std::min<size_t>(converter.input_for(missing, step), total - fed);
        if (input == 0) {
            if (ends)
                converter.finish(missing, step, out);
            break;
        }
        converter.feed(sound.data() + fed * 2, static_cast<uint32_t>(input));
        fed += input;
    }
    return out;
}

TEST(RateConverter, SoundsLikeTheConsole) {
    const std::vector<float> all = noise(65536);
    for (const Recording &recording : recordings) {
        SCOPED_TRACE(testing::Message() << recording.rate << " x " << recording.scalar << " buffer " << recording.first_buffer << " x " << recording.times);
        std::vector<float> sound;
        if (recording.first_buffer == 0)
            sound = all;
        for (int i = 0; recording.first_buffer != 0 && i < recording.times; i++)
            sound.insert(sound.end(), all.begin(), all.begin() + recording.first_buffer * 2);
        if (recording.first_buffer != 0 && recording.more)
            sound.insert(sound.end(), all.begin() + 40000, all.begin() + 80000);
        const uint32_t step = RateConverter::step_of(recording.rate, recording.scalar, 48000);
        std::vector<float> out = play(sound, step, recording.place + 48, 256, true);
        out.resize((recording.place + 48) * 2); // silence after the end
        for (int i = 0; i < 48; i++) {
            const float value = out[(recording.place + i) * 2];
            ASSERT_NEAR(std::clamp(value * 32768.0f, -32768.0f, 32767.0f), recording.values[i], console_rounding) << i;
            ASSERT_EQ(out[(recording.place + i) * 2 + 1], -value) << i;
        }
    }
}

TEST(RateConverter, KeepsItsPlaceWhenThePitchMoves) {
    const int expected[] = {
#include "data/vita_rate_converter_moving.inc"
    };
    const float scalars[] = { 1.1f, 1.1f, 0.5f, 1.0f, 2.0f, 0.77f };
    RateConverter converter;
    const std::vector<float> sound = noise(20000);
    converter.feed(sound.data(), 20000);
    std::vector<float> out;
    for (const float scalar : scalars)
        ASSERT_EQ(converter.take(1024, RateConverter::step_of(48000, scalar, 48000), out), 1024u);
    for (int change = 1; change < 6; change++)
        for (int i = 0; i < 16; i++)
            ASSERT_NEAR(out[(change * 1024 - 8 + i) * 2] * 32768.0f, expected[(change - 1) * 16 + i], console_rounding) << change << " " << i;
}

TEST(RateConverter, StepsOfTheConsole) {
    EXPECT_EQ(RateConverter::step_of(48000, 1, 48000), RateConverter::step_one);
    EXPECT_EQ(RateConverter::step_of(44100, 1, 48000), 30105u); // rounded down
    EXPECT_EQ(RateConverter::step_of(48000, 0.99999f, 48000), 32767u);
    EXPECT_EQ(RateConverter::step_of(48000, 1.00001f, 48000), RateConverter::step_one);
    EXPECT_EQ(RateConverter::step_of(48000, 8, 48000), RateConverter::step_max);
    EXPECT_EQ(RateConverter::step_of(192000, 1, 48000), RateConverter::step_max);
    EXPECT_EQ(RateConverter::step_of(0, 1, 48000), 0u);
    EXPECT_EQ(RateConverter::step_of(-44100, 1, 48000), 0u);
    EXPECT_EQ(RateConverter::step_of(NAN, 1, 48000), 0u);
}

TEST(RateConverter, ASoundThatStandsStillKeepsItsFirstFrame) {
    RateConverter converter;
    const std::vector<float> sound = noise(3);
    EXPECT_EQ(converter.input_for(256, 0), 3u);
    converter.feed(sound.data(), 3);
    std::vector<float> out;
    for (int i = 0; i < 3; i++)
        ASSERT_EQ(converter.take(256, 0, out), 256u);
    EXPECT_EQ(out.front(), out[out.size() - 2]);
    EXPECT_EQ(converter.finish(256, 0, out), 0u);
}

TEST(RateConverter, TheCutOfTheInputDoesNotMatter) {
    const std::vector<float> sound = noise(20000);
    for (const float rate : { 8000.0f, 22050.0f, 44100.0f, 47999.0f, 48000.0f, 53000.0f, 96000.0f, 191000.0f, 192000.0f }) {
        const uint32_t step = RateConverter::step_of(rate, 1, 48000);
        const std::vector<float> whole = play(sound, step, 4000, 4000, false);
        ASSERT_EQ(whole.size(), 8000u) << rate;
        for (const uint32_t grain : { 1u, 7u, 64u, 512u })
            ASSERT_EQ(play(sound, step, 4000, grain, false), whole) << rate << " " << grain;
    }
}

TEST(RateConverter, AsksForExactlyTheInputItNeeds) {
    const std::vector<float> sound = noise(70000);
    for (const uint32_t step : { 1u, 5000u, 30105u, 32768u, 60001u, 131072u }) {
        RateConverter converter;
        std::vector<float> out;
        size_t fed = 0;
        for (const uint32_t frames : { 1u, 256u, 3u, 1024u, 64u }) {
            const uint32_t input = converter.input_for(frames, step);
            if (input != 0) {
                converter.feed(sound.data() + fed * 2, input - 1);
                RateConverter shorter = converter;
                ASSERT_LT(shorter.take(frames, step, out), frames) << step;
                converter.feed(sound.data() + (fed + input - 1) * 2, 1);
                fed += input;
            }
            ASSERT_EQ(converter.take(frames, step, out), frames) << step;
            ASSERT_TRUE(converter.is_valid());
        }
    }
}

TEST(RateConverter, StartsInAPlayingSoundWithoutAClick) {
    // a tone that is played as it is and then a little faster
    std::vector<float> tone;
    for (int i = 0; i < 2000; i++)
        tone.insert(tone.end(), 2, 0.5f * std::cos(i * 0.02f));
    RateConverter converter;
    EXPECT_FALSE(converter.converts(RateConverter::step_one));
    converter.passed_by(tone.data() + 999 * 2);
    converter.feed(tone.data() + 1000 * 2, 1000);
    EXPECT_TRUE(converter.converts(RateConverter::step_one));
    std::vector<float> out;
    converter.take(500, 33000, out);
    EXPECT_NEAR(out[0], tone[2000], 1e-3f);
    for (size_t i = 2; i < out.size(); i += 2)
        ASSERT_LT(std::abs(out[i] - out[i - 2]), 0.012f) << i;
}

TEST(RateConverter, AStrangeSavedStateIsRefused) {
    RateConverter converter;
    EXPECT_TRUE(converter.is_valid());
    converter.pending.clear();
    EXPECT_FALSE(converter.is_valid());
    converter.pending = { 0.0f, 0.0f, 1.0f };
    EXPECT_FALSE(converter.is_valid());
    converter.pending = { 0.0f, INFINITY };
    EXPECT_FALSE(converter.is_valid());
    converter.reset();
    converter.position = 0xFFFFFFFF;
    EXPECT_FALSE(converter.is_valid());
}
} // namespace
