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

// Host tests for ngs::StereoFloatResampler (ngs/float_resampler.h). Bit-identity with libswresample is checked on a
// device by test/core-api/ngs_float_resampler_parity_tests.cpp; these tests pin what has to hold on every host:
// the resampler is a resampler (levels, frequencies), the stream does not depend on how the input is cut into calls,
// the output-count bookkeeping is consistent, and the scalar and vector kernels agree.
#include <ngs/float_resampler.h>

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <random>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

std::vector<float> tone(const int source_rate, const double hz, const size_t frames, const size_t start = 0) {
    std::vector<float> s(frames * 2);
    for (size_t i = 0; i < frames; i++) {
        s[i * 2] = static_cast<float>(0.5 * std::sin(2.0 * kPi * hz * static_cast<double>(start + i) / source_rate));
        s[i * 2 + 1] = static_cast<float>(-0.25 * std::cos(2.0 * kPi * hz * static_cast<double>(start + i) / source_rate));
    }
    return s;
}

// Converts `in` in calls of the given sizes (cycled) and returns every produced frame.
std::vector<float> convert_all(ngs::StereoFloatResampler &r, const std::vector<float> &in, const std::vector<int> &sizes) {
    std::vector<float> out;
    size_t pos = 0, k = 0;
    const size_t total = in.size() / 2;
    while (pos < total) {
        const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(sizes[k++ % sizes.size()]), total - pos));
        const int cap = r.get_out_samples(n);
        EXPECT_GT(cap, 0);
        std::vector<float> chunk(static_cast<size_t>(cap) * 2);
        const int got = r.convert(chunk.data(), cap, in.data() + pos * 2, n);
        EXPECT_GE(got, 0);
        EXPECT_LE(got, cap);
        out.insert(out.end(), chunk.begin(), chunk.begin() + static_cast<size_t>(got) * 2);
        pos += n;
    }
    return out;
}

const std::pair<int, int> kRatios[] = { { 44100, 48000 }, { 48000, 44100 }, { 23456, 48000 }, { 32000, 48000 }, { 96000, 48000 }, { 47999, 48000 }, { 8000, 48000 }, { 53017, 48000 } };

} // namespace

TEST(NgsFloatResampler, RejectsInvalidRatesAndPassesEqualRatesThrough) {
    EXPECT_EQ(ngs::StereoFloatResampler::create(0, 48000), nullptr);
    EXPECT_EQ(ngs::StereoFloatResampler::create(48000, -1), nullptr);
    auto same = ngs::StereoFloatResampler::create(48000, 48000);
    ASSERT_NE(same, nullptr);
    const auto in = tone(48000, 440.0, 777);
    std::vector<float> out(in.size());
    EXPECT_EQ(same->get_out_samples(777), 777);
    EXPECT_EQ(same->convert(out.data(), 777, in.data(), 777), 777);
    EXPECT_EQ(in, out);
    EXPECT_EQ(same->get_delay(48000), 0);
}

TEST(NgsFloatResampler, FilterShapeFollowsTheRatio) {
    auto up = ngs::StereoFloatResampler::create(44100, 48000);
    ASSERT_NE(up, nullptr);
    EXPECT_EQ(up->phase_count(), 160); // exact rational
    EXPECT_EQ(up->filter_length(), 32);
    auto odd = ngs::StereoFloatResampler::create(23456, 48000);
    ASSERT_NE(odd, nullptr);
    EXPECT_EQ(odd->phase_count(), 256); // no short fraction: interpolation between phases
    auto down = ngs::StereoFloatResampler::create(96000, 48000);
    ASSERT_NE(down, nullptr);
    EXPECT_EQ(down->filter_length(), 66); // 32 / (0.97 * 0.5) rounded up to an even count
}

TEST(NgsFloatResampler, KeepsLevelAndFrequencyOfATone) {
    for (const auto &[source, dest] : kRatios) {
        SCOPED_TRACE(std::to_string(source) + " -> " + std::to_string(dest));
        auto r = ngs::StereoFloatResampler::create(source, dest);
        ASSERT_NE(r, nullptr);
        const double hz = 1000.0;
        const auto in = tone(source, hz, 20000);
        const auto out = convert_all(*r, in, { 512 });
        ASSERT_GT(out.size() / 2, 2000u);
        // The filter is centred, so output frame i is the tone at time i / dest (no delay): compare with the ideal tone.
        double err = 0;
        size_t n = 0;
        for (size_t i = 400; i < out.size() / 2 - 400; i++, n++) {
            const double t = static_cast<double>(i) / dest;
            const double dl = out[i * 2] - 0.5 * std::sin(2.0 * kPi * hz * t);
            const double dr = out[i * 2 + 1] - (-0.25 * std::cos(2.0 * kPi * hz * t));
            err += dl * dl + dr * dr;
        }
        const double best = std::sqrt(err / static_cast<double>(2 * n));
        EXPECT_LT(best, 2e-3) << "rms error against the ideal tone";
    }
}

TEST(NgsFloatResampler, ConstantInputStaysConstant) {
    for (const auto &[source, dest] : kRatios) {
        SCOPED_TRACE(std::to_string(source) + " -> " + std::to_string(dest));
        auto r = ngs::StereoFloatResampler::create(source, dest);
        ASSERT_NE(r, nullptr);
        std::vector<float> in(8000 * 2);
        for (size_t i = 0; i < in.size(); i += 2) {
            in[i] = 0.5f;
            in[i + 1] = -0.25f;
        }
        const auto out = convert_all(*r, in, { 300, 211, 4096 });
        for (size_t i = 0; i < out.size() / 2; i++) {
            ASSERT_NEAR(out[i * 2], 0.5f, 2e-4f) << i;
            ASSERT_NEAR(out[i * 2 + 1], -0.25f, 1e-4f) << i;
        }
    }
}

TEST(NgsFloatResampler, StreamDoesNotDependOnHowTheInputIsCut) {
    for (const auto &[source, dest] : kRatios) {
        SCOPED_TRACE(std::to_string(source) + " -> " + std::to_string(dest));
        std::mt19937 rng(static_cast<uint32_t>(source));
        std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
        std::vector<float> in(30000 * 2);
        for (auto &v : in)
            v = noise(rng);
        auto whole = ngs::StereoFloatResampler::create(source, dest);
        auto cut = ngs::StereoFloatResampler::create(source, dest);
        auto tiny = ngs::StereoFloatResampler::create(source, dest);
        const auto a = convert_all(*whole, in, { 30000 });
        const auto b = convert_all(*cut, in, { 512, 17, 1, 2000, 333, 4096 });
        const auto c = convert_all(*tiny, in, { 1, 3 });
        const size_t common = std::min({ a.size(), b.size(), c.size() });
        ASSERT_GT(common, 20000u);
        EXPECT_EQ(0, std::memcmp(a.data(), b.data(), common * sizeof(float)));
        EXPECT_EQ(0, std::memcmp(a.data(), c.data(), common * sizeof(float)));
    }
}

TEST(NgsFloatResampler, OutputCountBookkeeping) {
    for (const auto &[source, dest] : kRatios) {
        SCOPED_TRACE(std::to_string(source) + " -> " + std::to_string(dest));
        auto r = ngs::StereoFloatResampler::create(source, dest);
        ASSERT_NE(r, nullptr);
        const auto in = tone(source, 300.0, 512);
        int64_t produced = 0;
        for (int call = 0; call < 200; call++) {
            const int cap = r->get_out_samples(512);
            std::vector<float> out(static_cast<size_t>(cap) * 2);
            const int n = r->convert(out.data(), cap, in.data(), 512);
            ASSERT_GE(n, 0);
            ASSERT_LE(n, cap);
            produced += n;
        }
        const double expected = 200.0 * 512.0 * dest / source;
        // The converter holds back about half a filter of input and the bound above is never exceeded.
        EXPECT_NEAR(static_cast<double>(produced), expected, r->filter_length() * static_cast<double>(dest) / source + 4.0);
        // delay() is within a filter length of zero once the stream runs
        EXPECT_LT(std::llabs(r->get_delay(dest)), static_cast<int64_t>(r->filter_length()) * dest / source * 2 + 8);
    }
}

TEST(NgsFloatResampler, ScalarAndVectorKernelsAgreeBitForBit) {
    for (const auto &[source, dest] : kRatios) {
        SCOPED_TRACE(std::to_string(source) + " -> " + std::to_string(dest));
        std::mt19937 rng(99);
        std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
        std::vector<float> in(12000 * 2);
        for (auto &v : in)
            v = noise(rng);
        ngs::StereoFloatResampler::set_scalar_kernels_only(true);
        auto s = ngs::StereoFloatResampler::create(source, dest);
        const auto a = convert_all(*s, in, { 512, 77, 1024 });
        ngs::StereoFloatResampler::set_scalar_kernels_only(false);
        auto v = ngs::StereoFloatResampler::create(source, dest);
        const auto b = convert_all(*v, in, { 512, 77, 1024 });
        ASSERT_EQ(a.size(), b.size());
        EXPECT_EQ(0, std::memcmp(a.data(), b.data(), a.size() * sizeof(float)));
    }
}

// What is left when the tone itself is taken out of the output: filter, phases and interpolation together stay below 16 bit samples
TEST(NgsFloatResampler, InterpolationIsFinerThanTheSamples) {
    constexpr double pi = 3.14159265358979323846;
    for (const auto &[source, hertz] : { std::pair{ 23456, 9000.0 }, std::pair{ 47001, 1000.0 }, std::pair{ 47001, 15000.0 }, std::pair{ 61234, 12000.0 } }) {
        std::vector<float> in(source * 2);
        for (size_t i = 0; i < in.size(); i++)
            in[i] = static_cast<float>(std::sin(2.0 * pi * hertz * static_cast<double>(i / 2) / source));
        auto r = ngs::StereoFloatResampler::create(source, 48000);
        ASSERT_TRUE(r->interpolates());
        const auto out = convert_all(*r, in, { 512, 77, 1024 });
        double ss = 0, sc = 0, cc = 0, ys = 0, yc = 0;
        const size_t begin = 2000, end = out.size() / 2 - 2000;
        const auto wave = [&](size_t i) { return std::pair{ std::sin(2.0 * pi * hertz * static_cast<double>(i) / 48000), std::cos(2.0 * pi * hertz * static_cast<double>(i) / 48000) }; };
        for (size_t i = begin; i < end; i++) {
            const auto [s, c] = wave(i);
            ss += s * s, sc += s * c, cc += c * c, ys += out[i * 2] * s, yc += out[i * 2] * c;
        }
        const double det = ss * cc - sc * sc, a = (ys * cc - yc * sc) / det, b = (yc * ss - ys * sc) / det;
        double rest = 0;
        for (size_t i = begin; i < end; i++) {
            const auto [s, c] = wave(i);
            rest += std::pow(out[i * 2] - a * s - b * c, 2);
        }
        const double decibel = 10.0 * std::log10(rest / static_cast<double>(end - begin) / ((a * a + b * b) / 2));
        EXPECT_LT(decibel, -90.0) << source << " " << hertz;
        std::printf("%d -> 48000, %.0f Hz: %.1f dB\n", source, hertz, decibel);
    }
}

// A voice with one channel takes a shorter way, and leaves it as soon as the channels differ: the left side must not notice either
TEST(NgsFloatResampler, OneChannelSoundsLikeTheLeftOfTwo) {
    for (const auto &[source, dest] : kRatios) {
        SCOPED_TRACE(std::to_string(source) + " -> " + std::to_string(dest));
        std::mt19937 rng(7);
        std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
        std::vector<float> two(12000 * 2);
        for (auto &v : two)
            v = noise(rng);
        auto one = two;
        for (size_t i = 0; i < one.size(); i += 2)
            if (i < 9000 || i > 15000)
                one[i + 1] = one[i];
        auto a = ngs::StereoFloatResampler::create(source, dest);
        auto b = ngs::StereoFloatResampler::create(source, dest);
        const auto of_two = convert_all(*a, two, { 512, 77, 1024 });
        const auto of_one = convert_all(*b, one, { 512, 77, 1024 });
        ASSERT_EQ(of_two.size(), of_one.size());
        for (size_t i = 0; i < of_two.size(); i += 2)
            ASSERT_EQ(of_two[i], of_one[i]) << i / 2;
        for (size_t i = 0; i < of_one.size() / 4; i += 2)
            ASSERT_EQ(of_one[i], of_one[i + 1]) << i / 2;
        EXPECT_NE(of_one[of_one.size() / 2 & ~size_t{ 1 }], of_one[(of_one.size() / 2 & ~size_t{ 1 }) + 1]);
    }
}

// A pitch that moves with every block (an engine sound): the output has to be the input at the position the rates add up to, without a gap
// or a click at any change.
TEST(NgsFloatResampler, MovingPitchStaysOneStream) {
    for (const auto &[low, high] : { std::pair{ 20000, 46000 }, std::pair{ 45500, 50500 }, std::pair{ 60000, 90000 } }) {
        SCOPED_TRACE(std::to_string(low) + " .. " + std::to_string(high));
        const int dest = 48000;
        const double cycles_per_frame = 0.013; // of the source
        const auto wave = [&](double frame) { return 0.5 * std::sin(2.0 * kPi * cycles_per_frame * frame); };
        auto r = ngs::StereoFloatResampler::create(low, dest);
        ASSERT_NE(r, nullptr);
        double position = 0.0; // source frame of the next output
        int input = 0, changed = 0;
        std::vector<float> in(256 * 2), out;
        for (int block = 0; block < 400; block++) {
            const int rate = static_cast<int>(low + (high - low) * (0.5 - 0.5 * std::cos(block * 0.05)));
            if (block > 2) {
                ASSERT_TRUE(r->change_rates(rate, dest)) << block;
                changed++;
            }
            for (int i = 0; i < 256; i++, input++)
                in[i * 2] = in[i * 2 + 1] = static_cast<float>(wave(input));
            out.resize(static_cast<size_t>(r->get_out_samples(256)) * 2);
            const int n = r->convert(out.data(), static_cast<int>(out.size() / 2), in.data(), 256);
            ASSERT_GT(n, 0);
            for (int k = 0; k < n; k++) {
                // the very first frames are primed with a reflection of the input
                if (block > 0) {
                    ASSERT_NEAR(out[k * 2], wave(position), 3e-3) << "block " << block << " frame " << k << " rate " << rate;
                }
                position += static_cast<double>(r->source_rate()) / dest;
            }
        }
        EXPECT_GT(changed, 300);
        // nothing is lost: what is left is only what the filter still holds
        EXPECT_NEAR(position, input, 40.0);
    }
}

TEST(NgsFloatResampler, ChangeOfRatesIsRefusedWhereThereIsNoStream) {
    auto same = ngs::StereoFloatResampler::create(48000, 48000);
    EXPECT_FALSE(same->change_rates(44100, 48000));
    auto fresh = ngs::StereoFloatResampler::create(44100, 48000);
    EXPECT_FALSE(fresh->change_rates(48000, 48000));
    EXPECT_EQ(fresh->source_rate(), 44100);
}
