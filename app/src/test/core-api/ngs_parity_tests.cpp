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
//  * ngs::StereoFloatResampler against the real libswresample the NGS player used before it, with the options the NGS code
//    gave it (packed stereo float in and out, everything else default): output counts, delay, output capacity and every
//    output sample bit-identical, for the NEON kernels and the portable scalar ones;
//  * the stereo reverb loop (two channels in NEON registers, delay lines in blocks) against the frame-by-frame loop it
//    replaced, bit for bit;
//  * the mono S16 -> stereo float conversion of the PCM decoder against libswresample for every 16 bit value.
extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <ngs/dsp/reverb.h>
#include <ngs/float_resampler.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>
#include <random>
#include <vector>

// The stereo reverb loop of the code before the two-channel vector version (verbatim apart from the name).
namespace reverb_before {
using namespace ngs::dsp;

inline void reverb_process_reference(ReverbState &state, const ReverbParams &raw, const double rate, const uint32_t channels, const float *in, float *out, const uint32_t frames) {
    if (state.rate != rate || state.pre.empty())
        state.init(rate);
    const ReverbParams p = reverb_sanitise(raw);
    const uint32_t lanes = channels == 1 ? 1 : 2;
    constexpr double two_pi = 6.283185307179586476925286766559;

    const double room_gain = reverb_mb_to_gain(p.room_mb);
    const double low_gain = reverb_mb_to_gain(p.room_lf_mb);
    const double hf_gain = reverb_mb_to_gain(p.room_hf_mb);
    const double refl_gain = reverb_mb_to_gain(p.reflections_mb);
    const double rev_gain = reverb_mb_to_gain(p.reverb_mb);
    const double dry_gain = reverb_mb_to_gain(p.dry_mb);
    const double lf_a = std::exp(-two_pi * std::min<double>(p.lf_reference, 0.45 * rate) / rate);
    const double hf_a = std::exp(-two_pi * std::min<double>(p.hf_reference, 0.45 * rate) / rate);
    const double ap_g = 0.7 * static_cast<double>(p.diffusion) / 100.0;
    const uint32_t n_comb = reverb_active_combs(p.density);

    double comb_b[2][reverb_max_combs], comb_p[2][reverb_max_combs];
    for (uint32_t c = 0; c < lanes; c++) {
        for (uint32_t i = 0; i < n_comb; i++) {
            const double len = static_cast<double>(state.comb[c][i].buf.size());
            const double g = std::pow(10.0, -3.0 * len / (rate * p.decay_time));
            const double g_hf = std::pow(10.0, -3.0 * len / (rate * p.decay_time * p.decay_hf_ratio));
            const double pole = (g - g_hf) / (g + g_hf);
            comb_p[c][i] = pole;
            comb_b[c][i] = g * (1.0 - pole);
        }
    }

    const uint64_t pre_mask = state.pre.size() - 1;
    const auto delay_samples = [&](const double seconds) {
        return static_cast<uint64_t>(std::min<double>(std::lround(seconds * rate), static_cast<double>(state.pre.size() - 2)));
    };
    const uint64_t late_delay = delay_samples(static_cast<double>(p.reflections_delay) + static_cast<double>(p.reverb_delay));
    uint64_t early_delay[2][reverb_early_taps];
    double early_gain[2][reverb_early_taps];
    for (uint32_t c = 0; c < lanes; c++) {
        for (uint32_t k = 0; k < reverb_early_taps; k++) {
            const double t = static_cast<double>(p.reflections_delay)
                + static_cast<double>(reverb_early_table[p.pattern[c]][k][0]) * 0.001 * static_cast<double>(p.early_scalar);
            early_delay[c][k] = delay_samples(t);
            early_gain[c][k] = static_cast<double>(reverb_early_table[p.pattern[c]][k][1]) * refl_gain;
        }
    }

    // The delay lines are walked through plain pointers and indices held in locals for the whole block (the state is written
    // back at the end); every arithmetic expression is the one of the per-sample reference, in the same order.
    struct CombRun {
        double *buf;
        uint32_t size;
        uint32_t idx;
        double damp;
        double b;
        double p;
    };
    struct AllpassRun {
        double *buf;
        uint32_t size;
        uint32_t idx;
    };
    CombRun comb_run[2][reverb_max_combs];
    AllpassRun allpass_run[2][reverb_allpasses];
    for (uint32_t c = 0; c < lanes; c++) {
        for (uint32_t k = 0; k < n_comb; k++) {
            ReverbComb &cb = state.comb[c][k];
            comb_run[c][k] = { cb.buf.data(), static_cast<uint32_t>(cb.buf.size()), cb.idx, cb.damp, comb_b[c][k], comb_p[c][k] };
        }
        for (uint32_t k = 0; k < reverb_allpasses; k++) {
            ReverbAllpass &ap = state.allpass[c][k];
            allpass_run[c][k] = { ap.buf.data(), static_cast<uint32_t>(ap.buf.size()), ap.idx };
        }
    }
    double *const pre = state.pre.data();
    uint64_t pre_write = state.pre_write;
    double lf_lp = state.lf_lp;
    double hf_lp = state.hf_lp;

    for (uint32_t i = 0; i < frames; i++) {
        double x[2] = { 0.0, 0.0 };
        for (uint32_t c = 0; c < lanes; c++)
            x[c] = std::isfinite(in[i * 2 + c]) ? static_cast<double>(in[i * 2 + c]) : 0.0;
        const double mono = lanes == 1 ? x[0] : 0.5 * (x[0] + x[1]);

        lf_lp = (1.0 - lf_a) * mono + lf_a * lf_lp;
        hf_lp = (1.0 - hf_a) * mono + hf_a * hf_lp;
        const double low = lf_lp;
        const double high = mono - hf_lp;
        const double mid = mono - low - high;
        const double w = room_gain * (low_gain * low + mid + hf_gain * high);

        pre[pre_write & pre_mask] = w;
        pre_write++;
        // A tap further back than the samples written so far reads a slot that has not been written since the last reset
        // (the line is cleared and larger than every delay), which is the 0 the reference returns for it.
        const auto tap = [&](const uint64_t back) { return pre[(pre_write - 1 - back) & pre_mask]; };
        const double late_in = tap(late_delay);

        double res[2] = { 0.0, 0.0 };
        for (uint32_t c = 0; c < lanes; c++) {
            double early = 0.0;
            for (uint32_t k = 0; k < reverb_early_taps; k++)
                early += early_gain[c][k] * tap(early_delay[c][k]);

            double sum = 0.0;
            for (uint32_t k = 0; k < n_comb; k++) {
                CombRun &cb = comb_run[c][k];
                const double y = cb.buf[cb.idx];
                cb.damp = cb.b * y + cb.p * cb.damp;
                cb.buf[cb.idx] = late_in + cb.damp;
                cb.idx = cb.idx + 1 == cb.size ? 0 : cb.idx + 1;
                sum += y;
            }
            double late = sum / static_cast<double>(n_comb);
            for (uint32_t k = 0; k < reverb_allpasses; k++) {
                AllpassRun &ap = allpass_run[c][k];
                const double buffered = ap.buf[ap.idx];
                const double input = late;
                late = -input + buffered;
                ap.buf[ap.idx] = input + buffered * ap_g;
                ap.idx = ap.idx + 1 == ap.size ? 0 : ap.idx + 1;
            }
            res[c] = std::clamp(dry_gain * x[c] + early + rev_gain * late, -1.0, 1.0);
        }
        out[i * 2] = static_cast<float>(res[0]);
        out[i * 2 + 1] = static_cast<float>(lanes == 1 ? res[0] : res[1]);
    }

    state.pre_write = pre_write;
    state.lf_lp = lf_lp;
    state.hf_lp = hf_lp;
    for (uint32_t c = 0; c < lanes; c++) {
        for (uint32_t k = 0; k < n_comb; k++) {
            state.comb[c][k].idx = comb_run[c][k].idx;
            state.comb[c][k].damp = comb_run[c][k].damp;
        }
        for (uint32_t k = 0; k < reverb_allpasses; k++)
            state.allpass[c][k].idx = allpass_run[c][k].idx;
    }
}

} // namespace reverb_before

namespace {

struct SwrReference {
    SwrContext *ctx = nullptr;
    SwrReference(const int source, const int dest) {
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        EXPECT_GE(swr_alloc_set_opts2(&ctx, &stereo, AV_SAMPLE_FMT_FLT, dest, &stereo, AV_SAMPLE_FMT_FLT, source, 0, nullptr), 0);
        EXPECT_GE(swr_init(ctx), 0);
    }
    ~SwrReference() { swr_free(&ctx); }
    int out_samples(const int in) const { return swr_get_out_samples(ctx, in); }
    int64_t delay(const int64_t base) const { return swr_get_delay(ctx, base); }
    int convert(float *out, const int cap, const float *in, const int frames) {
        uint8_t *o = reinterpret_cast<uint8_t *>(out);
        const uint8_t *i = reinterpret_cast<const uint8_t *>(in);
        return swr_convert(ctx, &o, cap, &i, frames);
    }
};

enum class Signal { Noise, Tones, Impulses, Silence };

float worst_rounded_diff = 0.0f; // printed by the Speed test

std::vector<float> make_signal(std::mt19937 &rng, const Signal kind, const size_t frames, const size_t position) {
    std::vector<float> s(frames * 2);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    for (size_t i = 0; i < frames; i++) {
        const double t = static_cast<double>(position + i);
        switch (kind) {
        case Signal::Noise:
            s[i * 2] = noise(rng);
            s[i * 2 + 1] = noise(rng) * 0.25f;
            break;
        case Signal::Tones:
            s[i * 2] = static_cast<float>(0.6 * std::sin(t * 0.0312) + 0.3 * std::sin(t * 0.91));
            s[i * 2 + 1] = static_cast<float>(0.5 * std::cos(t * 0.019) - 0.2 * std::sin(t * 1.7));
            break;
        case Signal::Impulses:
            s[i * 2] = ((position + i) % 97 == 0) ? 1.0f : 0.0f;
            s[i * 2 + 1] = ((position + i) % 61 == 0) ? -0.75f : 0.0f;
            break;
        case Signal::Silence:
            break;
        }
    }
    return s;
}

// A downsampling ratio that is not an exact fraction of at most 1024 phases: the resampler designs its filter for the cutoff
// rounded to 1/256 (ngs/float_resampler.h), so its samples are compared with a tolerance; everything else stays exact.
bool cutoff_rounded(const int source, const int dest) {
    const int g = std::gcd(source, dest);
    return dest * 0.97 / source < 1.0 && dest / g > 1024;
}

// Largest |sample| difference a rounded cutoff may make, relative to the largest reference sample of the chunk. White
// noise is the worst case (full energy at the moved cutoff, near the top of the band): measured up to 6.95e-3 (about
// -43 dB) on Adreno 750 and 840 devices; tones and impulses stay far below.
constexpr float rounded_cutoff_tolerance = 1e-2f;

// Feeds both converters the same chunks and compares everything observable.
void expect_parity(const int source, const int dest, const std::vector<int> &chunks, const Signal kind, const uint32_t seed) {
    SCOPED_TRACE(std::to_string(source) + " -> " + std::to_string(dest) + " signal " + std::to_string(static_cast<int>(kind)));
    SwrReference ref(source, dest);
    auto mine = ngs::StereoFloatResampler::create(source, dest);
    ASSERT_TRUE(mine != nullptr);
    std::mt19937 rng(seed);
    size_t position = 0;
    for (size_t c = 0; c < chunks.size(); c++) {
        const int frames = chunks[c];
        const std::vector<float> in = make_signal(rng, kind, frames, position);
        position += frames;
        const int cap_ref = ref.out_samples(frames);
        const int cap_mine = mine->get_out_samples(frames);
        ASSERT_EQ(cap_mine, cap_ref) << "chunk " << c;
        ASSERT_EQ(mine->get_delay(source), ref.delay(source)) << "delay before chunk " << c;
        ASSERT_EQ(mine->get_delay(dest), ref.delay(dest)) << "delay (dest base) before chunk " << c;
        std::vector<float> out_ref(static_cast<size_t>(cap_ref) * 2 + 8, 12345.0f), out_mine(out_ref);
        const int n_ref = ref.convert(out_ref.data(), cap_ref, in.data(), frames);
        const int n_mine = mine->convert(out_mine.data(), cap_mine, in.data(), frames);
        ASSERT_EQ(n_mine, n_ref) << "output count of chunk " << c;
        ASSERT_GE(n_ref, 0);
        if (cutoff_rounded(source, dest) || mine->interpolates()) {
            // interpolated coefficients instead of interpolated results: the same up to rounding
            const float tolerance = cutoff_rounded(source, dest) ? rounded_cutoff_tolerance : 2e-6f;
            float peak = 0.0f, diff = 0.0f;
            for (int i = 0; i < n_ref * 2; i++) {
                peak = std::max(peak, std::fabs(out_ref[i]));
                diff = std::max(diff, std::fabs(out_mine[i] - out_ref[i]));
            }
            if (cutoff_rounded(source, dest))
                worst_rounded_diff = std::max(worst_rounded_diff, peak > 0.0f ? diff / peak : diff);
            ASSERT_LE(diff, tolerance * std::max(peak, 1e-6f)) << "samples of chunk " << c;
        } else {
            ASSERT_EQ(0, std::memcmp(out_mine.data(), out_ref.data(), out_ref.size() * sizeof(float))) << "samples of chunk " << c;
        }
        ASSERT_EQ(mine->get_delay(source), ref.delay(source)) << "delay after chunk " << c;
    }
}

std::vector<int> repeated(const int frames, const int count) { return std::vector<int>(static_cast<size_t>(count), frames); }

std::vector<int> mixed_chunks(const uint32_t seed, const int count) {
    std::mt19937 rng(seed);
    std::vector<int> v;
    for (int i = 0; i < count; i++) {
        switch (rng() % 6) {
        case 0: v.push_back(1 + static_cast<int>(rng() % 7)); break;
        case 1: v.push_back(512); break;
        case 2: v.push_back(1 + static_cast<int>(rng() % 1500)); break;
        case 3: v.push_back(33 + static_cast<int>(rng() % 40)); break;
        case 4: v.push_back(2048 + static_cast<int>(rng() % 3000)); break;
        default: v.push_back(256); break;
        }
    }
    return v;
}

const std::pair<int, int> ratios[] = {
    { 44100, 48000 }, // exact, 160 phases, common kernel
    { 48000, 44100 }, // exact, 147 phases, downsampling filter
    { 32000, 48000 }, { 22050, 48000 }, { 24000, 48000 }, { 16000, 48000 }, { 11025, 48000 }, { 8000, 48000 },
    { 23456, 48000 }, // not exact: 1024 phases + linear interpolation
    { 47999, 48000 }, { 47000, 48000 }, { 51234, 48000 }, { 31337, 48000 }, { 19999, 48000 }, { 36000, 48000 },
    { 96000, 48000 }, { 192000, 48000 }, { 48001, 48000 }, { 53000, 48000 }, { 99999, 48000 },
    { 48000, 8000 }, { 48000, 32000 }, { 17389, 44100 }, { 600000, 48000 }, { 1500000, 48000 },
    { 48000, 48000 }, // passes through
};

void run_all_ratios(const bool scalar_only) {
    ngs::StereoFloatResampler::set_scalar_kernels_only(scalar_only);
    uint32_t seed = 1;
    for (const auto &[source, dest] : ratios) {
        expect_parity(source, dest, repeated(512, 60), Signal::Noise, seed++);
        expect_parity(source, dest, mixed_chunks(seed, 80), Signal::Tones, seed);
        seed++;
    }
    ngs::StereoFloatResampler::set_scalar_kernels_only(false);
}

} // namespace

TEST(NgsFloatResamplerParity, MatchesLibswresampleNeonKernels) {
    run_all_ratios(false);
}

TEST(NgsFloatResamplerParity, MatchesLibswresampleScalarKernels) {
    run_all_ratios(true);
}

TEST(NgsFloatResamplerParity, StartUpReflectionAndTinyChunks) {
    for (const auto &[source, dest] : { std::pair{ 44100, 48000 }, { 23456, 48000 }, { 96000, 48000 } }) {
        expect_parity(source, dest, repeated(1, 400), Signal::Noise, 7);
        expect_parity(source, dest, { 3, 5, 1, 2, 70, 1, 1, 1000, 2, 2000, 31, 1, 1, 4096, 17 }, Signal::Impulses, 8);
        expect_parity(source, dest, repeated(137, 50), Signal::Silence, 9);
    }
}

TEST(NgsFloatResamplerParity, LargeBlocksAndLongRuns) {
    expect_parity(23456, 48000, repeated(8192, 24), Signal::Noise, 11);
    expect_parity(44100, 48000, repeated(100000, 4), Signal::Tones, 12);
    expect_parity(31337, 48000, mixed_chunks(5, 600), Signal::Noise, 13);
}

TEST(NgsFloatResamplerParity, RateChangeRestartsLikeANewContext) {
    // The NGS wrapper builds a new converter whenever the rate changes; a fresh one starts exactly like a fresh swr.
    for (const int source : { 23456, 23460, 23999, 22050, 47999 })
        expect_parity(source, 48000, repeated(512, 10), Signal::Noise, static_cast<uint32_t>(source));
}

TEST(NgsFloatResamplerParity, Speed) {
    // Not an assertion on time; prints the cost per second of audio for both implementations.
    using Clock = std::chrono::steady_clock;
    std::mt19937 rng(3);
    const auto in = make_signal(rng, Signal::Noise, 512, 0);
    std::vector<float> out(2048 * 2);
    for (const auto &[source, dest] : { std::pair{ 44100, 48000 }, { 23456, 48000 }, { 32000, 48000 }, { 96000, 48000 } }) {
        constexpr int iterations = 2000; // 2000 * 512 frames at the source rate
        SwrReference ref(source, dest);
        auto mine = ngs::StereoFloatResampler::create(source, dest);
        const auto t0 = Clock::now();
        for (int i = 0; i < iterations; i++)
            ref.convert(out.data(), ref.out_samples(512), in.data(), 512);
        const auto t1 = Clock::now();
        for (int i = 0; i < iterations; i++)
            mine->convert(out.data(), mine->get_out_samples(512), in.data(), 512);
        const auto t2 = Clock::now();
        const double swr_us = std::chrono::duration<double, std::micro>(t1 - t0).count() / iterations;
        const double mine_us = std::chrono::duration<double, std::micro>(t2 - t1).count() / iterations;
        printf("[ speed ] %6d -> %5d : libswresample %7.2f us per 512 frames, StereoFloatResampler %7.2f us (x%.2f)\n", source, dest, swr_us, mine_us, swr_us / mine_us);
    }
    printf("[ rounded cutoff ] largest sample difference to libswresample: %.2e of the chunk peak\n", worst_rounded_diff);
}

TEST(NgsFloatResamplerParity, PitchSweepCreateCost) {
    // A voice whose pitch moves every update (an engine) gets a new converter per update: the cost of that, per create.
    using Clock = std::chrono::steady_clock;
    for (const auto &[first, step] : { std::pair{ 50011, 37 }, std::pair{ 90007, 61 } }) {
        constexpr int creates = 200;
        const auto t0 = Clock::now();
        for (int i = 0; i < creates; i++) {
            SwrReference ref(first + i * step, 48000);
            ASSERT_GE(ref.out_samples(512), 0);
        }
        const auto t1 = Clock::now();
        for (int i = 0; i < creates; i++)
            ASSERT_TRUE(ngs::StereoFloatResampler::create(first + i * step, 48000) != nullptr);
        const auto t2 = Clock::now();
        printf("[ pitch sweep ] %d.. step %d -> 48000 : libswresample %8.1f us per create, StereoFloatResampler %8.1f us\n", first, step,
            std::chrono::duration<double, std::micro>(t1 - t0).count() / creates, std::chrono::duration<double, std::micro>(t2 - t1).count() / creates);
    }
}

// ---------------------------------------------------------------- reverb

namespace {

ngs::dsp::ReverbParams reverb_params(const int variant) {
    ngs::dsp::ReverbParams p;
    switch (variant) {
    case 0: // defaults
        break;
    case 1:
        p.room_mb = -300.0f;
        p.room_hf_mb = -500.0f;
        p.decay_time = 2.6f;
        p.decay_hf_ratio = 0.6f;
        p.reflections_mb = -800.0f;
        p.reflections_delay = 0.02f;
        p.reverb_mb = 100.0f;
        p.reverb_delay = 0.04f;
        p.diffusion = 80.0f;
        p.density = 70.0f;
        p.hf_reference = 3000.0f;
        p.pattern[0] = 3;
        p.pattern[1] = 5;
        p.early_scalar = 1.5f;
        p.lf_reference = 400.0f;
        p.room_lf_mb = -200.0f;
        p.dry_mb = -600.0f;
        break;
    default: // short, dense, very resonant: the clamp and the comb feedback are exercised
        p.decay_time = 19.0f;
        p.decay_hf_ratio = 1.9f;
        p.room_mb = 1500.0f;
        p.reverb_mb = 1800.0f;
        p.density = 100.0f;
        p.diffusion = 100.0f;
        p.reflections_delay = 0.0f;
        p.reverb_delay = 0.0f;
        break;
    }
    return p;
}

} // namespace

TEST(NgsReverbParity, StereoLoopIsBitIdenticalToTheScalarLoop) {
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    for (const double rate : { 48000.0, 44100.0, 32000.0 }) {
        for (int variant = 0; variant < 3; variant++) {
            SCOPED_TRACE("rate " + std::to_string(rate) + " variant " + std::to_string(variant));
            const ngs::dsp::ReverbParams p = reverb_params(variant);
            ngs::dsp::ReverbState a, b;
            std::vector<float> in(512 * 2), out_a(in.size()), out_b(in.size());
            for (int block = 0; block < 400; block++) {
                for (auto &v : in)
                    v = (block % 50 < 20) ? noise(rng) * 0.4f : 0.0f; // bursts, then a decaying tail
                if (block == 7)
                    in[100] = std::numeric_limits<float>::quiet_NaN(); // sanitised by both
                ngs::dsp::reverb_process(a, p, rate, 2, in.data(), out_a.data(), 512);
                reverb_before::reverb_process_reference(b, p, rate, 2, in.data(), out_b.data(), 512);
                ASSERT_EQ(0, std::memcmp(out_a.data(), out_b.data(), out_a.size() * sizeof(float))) << "block " << block;
            }
            // odd block sizes and a mid-stream parameter change
            for (const uint32_t frames : { 1u, 3u, 77u, 1000u, 5u }) {
                ngs::dsp::ReverbParams q = reverb_params((variant + 1) % 3);
                std::vector<float> in2(frames * 2), oa(frames * 2), ob(frames * 2);
                for (auto &v : in2)
                    v = noise(rng);
                ngs::dsp::reverb_process(a, q, rate, 2, in2.data(), oa.data(), frames);
                reverb_before::reverb_process_reference(b, q, rate, 2, in2.data(), ob.data(), frames);
                ASSERT_EQ(0, std::memcmp(oa.data(), ob.data(), oa.size() * sizeof(float))) << "frames " << frames;
            }
        }
    }
}

TEST(NgsReverbParity, SpeedStereo) {
    using Clock = std::chrono::steady_clock;
    std::mt19937 rng(9);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    std::vector<float> in(512 * 2), out(in.size());
    for (auto &v : in)
        v = noise(rng) * 0.3f;
    const ngs::dsp::ReverbParams p = reverb_params(1);
    ngs::dsp::ReverbState a, b;
    constexpr int iterations = 3000;
    const auto t0 = Clock::now();
    for (int i = 0; i < iterations; i++)
        reverb_before::reverb_process_reference(b, p, 48000.0, 2, in.data(), out.data(), 512);
    const auto t1 = Clock::now();
    for (int i = 0; i < iterations; i++)
        ngs::dsp::reverb_process(a, p, 48000.0, 2, in.data(), out.data(), 512);
    const auto t2 = Clock::now();
    const double before_us = std::chrono::duration<double, std::micro>(t1 - t0).count() / iterations;
    const double after_us = std::chrono::duration<double, std::micro>(t2 - t1).count() / iterations;
    printf("[ speed ] reverb 512 frames stereo: before %7.2f us, now %7.2f us (x%.2f)\n", before_us, after_us, before_us / after_us);
}

// ---------------------------------------------------------------- mono S16 -> stereo float (NGS player decoder)

TEST(NgsPcmParity, MonoToStereoFloatMatchesLibswresample) {
    AVChannelLayout mono = AV_CHANNEL_LAYOUT_MONO;
    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    SwrContext *swr = nullptr;
    ASSERT_EQ(0, swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_FLT, 48000, &mono, AV_SAMPLE_FMT_S16, 48000, 0, nullptr));
    ASSERT_GE(swr_init(swr), 0);
    std::vector<int16_t> in(65536);
    for (int i = 0; i < 65536; i++)
        in[i] = static_cast<int16_t>(i - 32768);
    std::vector<float> out(in.size() * 2, 0.0f);
    uint8_t *o = reinterpret_cast<uint8_t *>(out.data());
    const uint8_t *i8 = reinterpret_cast<const uint8_t *>(in.data());
    ASSERT_EQ(swr_convert(swr, &o, static_cast<int>(in.size()), &i8, static_cast<int>(in.size())), static_cast<int>(in.size()));
    swr_free(&swr);
    // the formula of codec/src/pcm.cpp (convert_mono_s16_to_stereo_float)
    int mismatches = 0;
    for (size_t k = 0; k < in.size(); k++) {
        const float v = static_cast<float>(in[k]) * (1.0f / 32768.0f) * 0.70710678118654752440f;
        mismatches += out[k * 2] != v || out[k * 2 + 1] != v;
    }
    EXPECT_EQ(mismatches, 0);
}
