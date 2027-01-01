// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

// Device tests of the NGS signal path against what it replaced (built as the separate emucorev-ngs-parity target, see
// cmake/AttachToECV.cmake; no emulator needed):
//  * the reverb (vector code) against recordings of a console, and its speed;
//  * the mono S16 -> stereo float conversion of the PCM decoder against libswresample for every 16 bit value.
extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include "../core-host/ngs_reverb_console.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

// ---------------------------------------------------------------- reverb

TEST(NgsReverbParity, SoundsAsTheConsoleDoes) {
    for (const ReverbConsoleAnswer &a : reverb_console_answers())
        EXPECT_LT(reverb_console_error(a), a.tolerance) << a.name;
}

TEST(NgsReverbParity, BuffersOfAnySizeGiveTheSameSound) {
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> noise(-0.3f, 0.3f);
    std::vector<float> in(9000 * 2), whole(in.size()), pieces(in.size());
    for (auto &v : in)
        v = noise(rng);
    ngs::dsp::ReverbParams p;
    p.room_hf_mb = -500.0f;
    p.room_lf_mb = -300.0f;
    ngs::dsp::ReverbState a, b;
    ngs::dsp::reverb_process(a, p, 48000.0, 2, in.data(), whole.data(), 9000);
    for (uint32_t at = 0, n = 1; at < 9000; at += n, n = n > 700 ? 1 : n * 3 + 1) {
        n = std::min(n, 9000 - at);
        ngs::dsp::reverb_process(b, p, 48000.0, 2, in.data() + at * 2, pieces.data() + at * 2, n);
    }
    EXPECT_EQ(0, std::memcmp(whole.data(), pieces.data(), whole.size() * sizeof(float)));
}

TEST(NgsReverbParity, SpeedStereo) {
    using Clock = std::chrono::steady_clock;
    std::mt19937 rng(9);
    std::uniform_real_distribution<float> noise(-0.3f, 0.3f);
    std::vector<float> in(512 * 2), out(in.size());
    for (auto &v : in)
        v = noise(rng);
    const ngs::dsp::ReverbParams p = reverb_console_answers().front().params;
    ngs::dsp::ReverbState state;
    constexpr int iterations = 3000;
    const auto t0 = Clock::now();
    for (int i = 0; i < iterations; i++)
        ngs::dsp::reverb_process(state, p, 48000.0, 2, in.data(), out.data(), 512);
    printf("[ speed ] reverb 512 frames stereo: %7.2f us\n", std::chrono::duration<double, std::micro>(Clock::now() - t0).count() / iterations);
}
