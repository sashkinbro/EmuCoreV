// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later
// The rate converter of a player voice in a save state.
#include <ngs/modules/logical_state_io.h>
#include <ngs/modules/player.h>
#include <ngs/rate_converter.h>

#include <cmath>

namespace {
std::vector<float> resampler_test_sound(const uint32_t frames) {
    std::vector<float> samples;
    for (uint32_t i = 0; i < frames; ++i) {
        samples.push_back(static_cast<float>(std::sin(i * 0.03125)));
        samples.push_back(static_cast<float>(std::cos(i * 0.019)));
    }
    return samples;
}
} // namespace

// An engine sound: the pitch moves before every block, and a save state is taken and loaded between all of them
TEST(NgsResampler, MovingPitchGoesOnExactlyAfterARestore) {
    const auto sound = resampler_test_sound(60000);
    auto restored = std::make_unique<ngs::PlayerLogicalState>();
    ngs::RateConverter uninterrupted;
    std::vector<float> expected, actual;
    size_t fed = 0;
    for (int block = 0; block < 100; ++block) {
        const uint32_t step = ngs::RateConverter::step_of(static_cast<float>(20000 + (block * 7919) % 70000), 1, 48000);
        const uint32_t input = uninterrupted.input_for(256, step);
        ASSERT_EQ(restored->rate_converter.input_for(256, step), input);
        ASSERT_LE(fed + input, sound.size() / 2);
        uninterrupted.feed(sound.data() + fed * 2, input);
        restored->rate_converter.feed(sound.data() + fed * 2, input);
        fed += input;
        ASSERT_EQ(uninterrupted.take(256, step, expected), 256u);
        ASSERT_EQ(restored->rate_converter.take(256, step, actual), 256u);
        std::vector<uint8_t> blob;
        ngs::logical_state_io::capture_player(restored.get(), blob);
        ASSERT_TRUE(ngs::logical_state_io::restore_player(blob, restored));
    }
    EXPECT_EQ(actual, expected);
}

// The states written before the converter of the console: they held the input of another one
TEST(NgsResampler, StatesOfOlderVersionsAreStillRead) {
    for (const uint32_t version : { 1u, 2u }) {
        for (const uint32_t frames : { 0u, 1u, 5u, 300u }) {
            SCOPED_TRACE(testing::Message() << version << " " << frames);
            const auto history = resampler_test_sound(frames);
            ngs::logical_state_io::Writer w;
            w.scalar(uint32_t{ 0x5CE6 });
            w.scalar(version);
            w.boolean(true);
            w.scalar(uint32_t{ 0 }); // decoded frames
            w.vector(std::vector<float>{ 0.5f, -0.5f });
            w.scalar(uint32_t{ frames > 4 ? 1u : 0u });
            w.vector(history);
            w.boolean(false);
            w.scalar(uint64_t{ frames });
            w.scalar(int32_t{ 44100 });
            w.scalar(int32_t{ 48000 });
            if (version >= 2) {
                w.boolean(true);
                for (int i = 0; i < 3; ++i)
                    w.scalar(int32_t{ i });
            }
            w.vector(std::vector<uint8_t>{ 7, 8 });
            w.scalar(int8_t{ 3 });
            for (int i = 0; i < 2 * 4; ++i)
                w.scalar(decltype(ngs::PlayerLogicalState{}.adpcm_history[0].hist1){ 9 });
            w.boolean(true);
            w.scalar(int8_t{ 2 });
            std::unique_ptr<ngs::PlayerLogicalState> read;
            ASSERT_TRUE(ngs::logical_state_io::restore_player(w.bytes, read));
            EXPECT_EQ(read->decoded_pcm.samples, (std::vector<float>{ 0.5f, -0.5f }));
            EXPECT_EQ(read->adpcm_buffer, (std::vector<uint8_t>{ 7, 8 }));
            EXPECT_EQ(read->starved_ticks, 2);
            EXPECT_EQ(read->rate_converter.running, frames != 0);
            EXPECT_EQ(read->rate_converter.position, 0u);
            const size_t kept = std::min<size_t>(history.size() - (frames > 4 ? 2 : 0), 34); // the used frame is not read
            const std::vector<float> newest(history.end() - static_cast<std::ptrdiff_t>(kept), history.end());
            EXPECT_EQ(read->rate_converter.pending, frames ? newest : (std::vector<float>{ 0.0f, 0.0f }));
        }
    }
}
