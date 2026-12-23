// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include "../core-api/ngs_resampler_tests.inc"

// An engine sound: the pitch moves before every block, and a save state is taken in the middle of it
TEST(NgsResampler, MovingPitchGoesOnExactlyAfterARestore) {
    NgsResamplerFixture f;
    const auto rate = [](int block) { return 40000 + (block * 7919) % 17000; };
    ngs::PCMFrameQueue discarded;
    for (int block = 0; block < 60; block++) {
        ASSERT_TRUE(ngs::ensure_stereo_rate_resampler(f.runtime, f.original.rate_resampler, rate(block), 48000));
        auto samples = f.input(300);
        ngs::process_stereo_rate_resampler(f.runtime, f.original.rate_resampler, reinterpret_cast<const uint8_t *>(samples.data()), 300, discarded);
        if (block > 0 && f.original.rate_resampler.moved) {
            f.snapshot(rate(block), 48000);
            f.compare_next(257);
        }
    }
    EXPECT_TRUE(f.original.rate_resampler.moved);
}

TEST(NgsResampler, AStateOfTheFirstVersionIsStillRead) {
    ngs::PlayerLogicalState state;
    state.rate_resampler.source_rate = 44100;
    state.rate_resampler.dest_rate = 48000;
    state.rate_resampler.total_input_frames = 2;
    state.rate_resampler.input_history.samples = { 0.1f, 0.2f, 0.3f, 0.4f };
    std::vector<uint8_t> blob;
    ngs::logical_state_io::capture_player(&state, blob);
    // header: module, version, present; then the decoded queue (8 bytes, empty) and the converter up to its new fields
    const size_t added = 9 + 8 + 8 + 16 + 1 + 8 + 4 + 4;
    blob.erase(blob.begin() + added, blob.begin() + added + 1 + 3 * 4);
    blob[4] = 1;
    std::unique_ptr<ngs::PlayerLogicalState> read;
    ASSERT_TRUE(ngs::logical_state_io::restore_player(blob, read));
    EXPECT_EQ(read->rate_resampler.source_rate, 44100);
    EXPECT_FALSE(read->rate_resampler.moved);
    EXPECT_EQ(read->rate_resampler.input_history.samples, state.rate_resampler.input_history.samples);
}
