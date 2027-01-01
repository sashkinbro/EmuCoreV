// Host tests for the NGS effect kernels (ngs/dsp/{distortion,delay,reverb}.h). Every kernel is
// compared with an independent double precision reference that keeps the full signal history in
// plain vectors (no ring buffers) and is written from the formulas documented in the headers.
// The headers do not depend on the emulator.
#include <ngs/dsp/delay.h>
#include <ngs/dsp/distortion.h>
#include <ngs/dsp/reverb.h>

#include "ngs_reverb_console.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <vector>

namespace {
using namespace ngs::dsp;

constexpr double kPi = 3.14159265358979323846;
constexpr double kRate = 48000.0;

std::vector<float> random_stereo(const uint32_t frames, const uint32_t seed, const float amp = 0.5f) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> dist(-amp, amp);
    std::vector<float> v(static_cast<size_t>(frames) * 2);
    for (auto &s : v)
        s = dist(rng);
    return v;
}

bool all_bounded(const std::vector<float> &v) {
    for (const float s : v)
        if (!std::isfinite(s) || std::fabs(s) > 1.0f)
            return false;
    return true;
}

// ================================================================= distortion
double ref_distortion(const double x, const double a, const double b, const double clip, const double gate, const double wet, const double dry) {
    const double g = std::fabs(x) <= gate ? 0.0 : x;
    const double u = a * g + b;
    const double c = std::fabs(clip);
    const double shaped = std::min(std::max(u, -c), c) - std::min(std::max(b, -c), c);
    return std::min(1.0, std::max(-1.0, shaped * wet + x * dry));
}

TEST(NgsDistortion, TransferCurveMatchesReference) {
    DistortionParams p;
    p.a = 4.0f;
    p.b = 0.25f;
    p.clip = 0.6f;
    p.gate = 0.05f;
    p.wet_gain = 0.75f;
    p.dry_gain = 0.2f;
    constexpr uint32_t n = 2001;
    std::vector<float> in(n * 2), out(n * 2);
    for (uint32_t i = 0; i < n; i++) {
        in[i * 2] = -1.0f + 2.0f * static_cast<float>(i) / (n - 1);
        in[i * 2 + 1] = -in[i * 2];
    }
    distortion_process(p, 2, in.data(), out.data(), n);
    for (uint32_t i = 0; i < n; i++) {
        for (uint32_t c = 0; c < 2; c++) {
            const double want = ref_distortion(in[i * 2 + c], 4.0, 0.25, 0.6, 0.05, 0.75, 0.2);
            ASSERT_NEAR(out[i * 2 + c], want, 1e-6) << "i=" << i << " c=" << c;
        }
    }
}

TEST(NgsDistortion, HardClipPlateauAndGate) {
    DistortionParams p;
    p.a = 10.0f;
    p.clip = 0.5f;
    p.gate = 0.1f;
    p.wet_gain = 1.0f;
    p.dry_gain = 0.0f;
    const float in[8] = { 0.05f, -0.05f, 0.2f, -0.2f, 0.9f, -0.9f, 0.1f, 0.1f };
    float out[8];
    distortion_process(p, 2, in, out, 4);
    EXPECT_FLOAT_EQ(out[0], 0.0f); // gated
    EXPECT_FLOAT_EQ(out[1], 0.0f);
    EXPECT_FLOAT_EQ(out[2], 0.5f); // clipped 2.0 -> 0.5
    EXPECT_FLOAT_EQ(out[3], -0.5f);
    EXPECT_FLOAT_EQ(out[4], 0.5f);
    EXPECT_FLOAT_EQ(out[5], -0.5f);
    EXPECT_FLOAT_EQ(out[6], 0.0f); // |x| == gate is gated
}

TEST(NgsDistortion, InPlaceAndMono) {
    DistortionParams p;
    p.a = 3.0f;
    p.clip = 0.4f;
    p.dry_gain = 0.0f;
    auto buf = random_stereo(256, 5);
    auto copy = buf;
    std::vector<float> ref(buf.size());
    distortion_process(p, 1, copy.data(), ref.data(), 256);
    distortion_process(p, 1, buf.data(), buf.data(), 256);
    EXPECT_EQ(buf, ref);
    for (uint32_t i = 0; i < 256; i++)
        EXPECT_EQ(buf[i * 2], buf[i * 2 + 1]);
}

TEST(NgsDistortion, GarbageParamsAndInputAreBounded) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float vals[] = { nan, inf, -inf, 1e30f, -1e30f, 0.0f, 1.0f };
    auto in = random_stereo(64, 9);
    in[3] = nan;
    in[10] = inf;
    in[11] = -inf;
    std::vector<float> out(in.size());
    for (const float a : vals)
        for (const float b : vals)
            for (const float c : vals) {
                DistortionParams p;
                p.a = a;
                p.b = b;
                p.clip = c;
                p.gate = a;
                p.wet_gain = b;
                p.dry_gain = c;
                distortion_process(p, 2, in.data(), out.data(), 64);
                ASSERT_TRUE(all_bounded(out));
            }
}

// ================================================================= delay
struct RefDelayTap {
    double delay_ms, volume, feedback;
    int mode;
    double cutoff, phase_deg, mod_ms;
};

struct RefDelay {
    double rate;
    std::vector<double> hist[4][2]; // line[n] for every n written so far
    double lp[4][2] = {}, ax1[4][2] = {}, ay1[4][2] = {};
    int last_mode[4] = {};
    uint64_t n = 0;

    explicit RefDelay(const double r)
        : rate(r) {}

    double line_at(const int t, const int c, const double pos) const {
        // linear interpolation of line[pos], zero before the start
        const auto get = [&](const int64_t i) { return (i < 0 || i >= static_cast<int64_t>(hist[t][c].size())) ? 0.0 : hist[t][c][static_cast<size_t>(i)]; };
        const int64_t i0 = static_cast<int64_t>(std::floor(pos));
        const double f = pos - static_cast<double>(i0);
        return f == 0.0 ? get(i0) : get(i0) * (1.0 - f) + get(i0 + 1) * f;
    }

    void process(const double dry, const double mod_rate, const RefDelayTap (&taps)[4], const float *in, float *out, const uint32_t frames) {
        bool active[4];
        double lpa[4], apc[4];
        for (int t = 0; t < 4; t++) {
            active[t] = taps[t].volume != 0.0;
            if (!active[t]) {
                for (int c = 0; c < 2; c++) {
                    hist[t][c].clear();
                    lp[t][c] = ax1[t][c] = ay1[t][c] = 0.0;
                }
                continue;
            }
            if (last_mode[t] != taps[t].mode) {
                for (int c = 0; c < 2; c++)
                    lp[t][c] = ax1[t][c] = ay1[t][c] = 0.0;
                last_mode[t] = taps[t].mode;
            }
            const double fc = std::min(std::max(taps[t].cutoff, 1.0), 0.45 * rate);
            lpa[t] = std::exp(-2.0 * kPi * fc / rate);
            const double tn = std::tan(kPi * fc / rate);
            apc[t] = (tn - 1.0) / (tn + 1.0);
        }
        for (uint32_t i = 0; i < frames; i++, n++) {
            for (int c = 0; c < 2; c++) {
                const double x = in[i * 2 + c];
                double res = dry * x;
                for (int t = 0; t < 4; t++) {
                    if (!active[t])
                        continue;
                    // the line at time n has not been written yet: sample index n corresponds to hist.size()
                    double d = taps[t].delay_ms * rate / 1000.0;
                    if (taps[t].mod_ms != 0.0)
                        d += taps[t].mod_ms * rate / 1000.0 * std::sin(2.0 * kPi * mod_rate * static_cast<double>(n) / rate + taps[t].phase_deg * kPi / 180.0);
                    d = std::max(1.0, d);
                    const double pos = static_cast<double>(hist[t][c].size()) - d;
                    const double v = line_at(t, c, pos);
                    double w = v;
                    switch (taps[t].mode) {
                    case 1:
                        lp[t][c] = (1.0 - lpa[t]) * v + lpa[t] * lp[t][c];
                        w = lp[t][c];
                        break;
                    case 2:
                        lp[t][c] = (1.0 - lpa[t]) * v + lpa[t] * lp[t][c];
                        w = v - lp[t][c];
                        break;
                    case 3:
                        w = apc[t] * v + ax1[t][c] - apc[t] * ay1[t][c];
                        ax1[t][c] = v;
                        ay1[t][c] = w;
                        break;
                    default:
                        break;
                    }
                    res += taps[t].volume * w;
                    // the kernel stores the line in float
                    hist[t][c].push_back(static_cast<double>(static_cast<float>(x + taps[t].feedback * w)));
                }
                out[i * 2 + c] = static_cast<float>(std::min(1.0, std::max(-1.0, res)));
            }
        }
    }
};

DelayParams to_kernel(const double dry, const double mod_rate, const RefDelayTap (&taps)[4]) {
    DelayParams p;
    p.dry = static_cast<float>(dry);
    p.mod_rate = static_cast<float>(mod_rate);
    for (int t = 0; t < 4; t++) {
        p.taps[t].delay_ms = static_cast<float>(taps[t].delay_ms);
        p.taps[t].volume = static_cast<float>(taps[t].volume);
        p.taps[t].feedback = static_cast<float>(taps[t].feedback);
        p.taps[t].filter_mode = static_cast<uint32_t>(taps[t].mode);
        p.taps[t].cutoff = static_cast<float>(taps[t].cutoff);
        p.taps[t].phase_deg = static_cast<float>(taps[t].phase_deg);
        p.taps[t].mod_width_ms = static_cast<float>(taps[t].mod_ms);
    }
    return p;
}

TEST(NgsDelay, ImpulseExactOffsetsAndFeedbackDecay) {
    RefDelayTap taps[4] = {};
    taps[0] = { 10.0, 0.5, 0.5, 0, 1000.0, 0.0, 0.0 }; // 480 samples at 48 kHz
    const DelayParams p = to_kernel(1.0, 0.0, taps);
    constexpr uint32_t frames = 3000;
    std::vector<float> in(frames * 2, 0.0f), out(frames * 2);
    in[0] = 1.0f;
    in[1] = -0.5f;
    DelayState st;
    delay_process(st, p, kRate, 2, in.data(), out.data(), frames);
    for (uint32_t i = 0; i < frames; i++) {
        double wantL = 0.0, wantR = 0.0;
        if (i == 0) {
            wantL = 1.0;
            wantR = -0.5;
        } else if (i % 480 == 0) {
            // k-th echo: volume * feedback^(k-1)
            const double g = 0.5 * std::pow(0.5, i / 480 - 1);
            wantL = g * 1.0;
            wantR = g * -0.5;
        }
        ASSERT_NEAR(out[i * 2], wantL, 1e-7) << "i=" << i;
        ASSERT_NEAR(out[i * 2 + 1], wantR, 1e-7) << "i=" << i;
    }
}

TEST(NgsDelay, BlockSplitIsBitIdenticalAndMatchesReference) {
    RefDelayTap taps[4] = {
        { 3.0, 0.5, 0.4, 0, 1000.0, 0.0, 0.0 },
        { 7.3, -0.3, 0.3, 1, 2000.0, 0.0, 0.0 },
        { 11.0, 0.4, 0.2, 2, 800.0, 90.0, 0.5 },
        { 19.7, 0.25, 0.5, 3, 5000.0, 45.0, 0.8 },
    };
    const DelayParams p = to_kernel(0.8, 3.5, taps);
    constexpr uint32_t frames = 6000;
    const auto in = random_stereo(frames, 21);
    std::vector<float> whole(in.size()), split(in.size()), ref(in.size());
    DelayState a, b;
    delay_process(a, p, kRate, 2, in.data(), whole.data(), frames);
    const uint32_t sizes[] = { 1, 7, 256, 100, 999, 17 };
    uint32_t pos = 0, k = 0;
    while (pos < frames) {
        const uint32_t len = std::min(sizes[k++ % 6], frames - pos);
        delay_process(b, p, kRate, 2, in.data() + pos * 2, split.data() + pos * 2, len);
        pos += len;
    }
    EXPECT_EQ(whole, split);

    RefDelay r(kRate);
    r.process(0.8, 3.5, taps, in.data(), ref.data(), frames);
    for (size_t i = 0; i < ref.size(); i++)
        ASSERT_NEAR(whole[i], ref[i], 1e-4) << "i=" << i;
}

TEST(NgsDelay, ParamChangeMidStreamMatchesReference) {
    RefDelayTap t1[4] = { { 5.0, 0.6, 0.5, 0, 1000.0, 0.0, 0.0 }, { 9.0, 0.3, 0.2, 1, 1500.0, 0.0, 0.0 } };
    // longer delay (line must grow and keep history), a tap switched off and one switched on
    RefDelayTap t2[4] = { { 20.0, 0.6, 0.5, 0, 1000.0, 0.0, 0.0 }, {}, { 2.0, 0.5, 0.0, 2, 3000.0, 0.0, 0.0 } };
    constexpr uint32_t frames = 4800;
    const auto in = random_stereo(frames, 33);
    std::vector<float> got(in.size()), ref(in.size());
    DelayState st;
    RefDelay r(kRate);
    uint32_t pos = 0;
    int phase = 0;
    while (pos < frames) {
        const uint32_t len = std::min<uint32_t>(480, frames - pos);
        const auto &taps = (phase++ % 2 == 0) ? t1 : t2;
        delay_process(st, to_kernel(0.5, 0.0, taps), kRate, 2, in.data() + pos * 2, got.data() + pos * 2, len);
        r.process(0.5, 0.0, taps, in.data() + pos * 2, ref.data() + pos * 2, len);
        pos += len;
    }
    for (size_t i = 0; i < ref.size(); i++)
        ASSERT_NEAR(got[i], ref[i], 1e-4) << "i=" << i;
}

TEST(NgsDelay, KeyOnResetClearsHistory) {
    RefDelayTap taps[4] = { { 5.0, 1.0, 0.8, 0, 1000.0, 0.0, 0.0 } };
    const DelayParams p = to_kernel(1.0, 0.0, taps);
    const auto in = random_stereo(2000, 4);
    std::vector<float> o1(in.size()), o2(in.size());
    DelayState st;
    delay_process(st, p, kRate, 2, in.data(), o1.data(), 2000);
    st.reset();
    delay_process(st, p, kRate, 2, in.data(), o2.data(), 2000);
    EXPECT_EQ(o1, o2);
}

TEST(NgsDelay, MonoVoiceDuplicatesLeft) {
    RefDelayTap taps[4] = { { 1.0, 0.7, 0.3, 0, 1000.0, 0.0, 0.0 } };
    const auto in = random_stereo(500, 6);
    std::vector<float> mono(in.size()), stereo(in.size());
    DelayState a, b;
    delay_process(a, to_kernel(1.0, 0.0, taps), kRate, 1, in.data(), mono.data(), 500);
    delay_process(b, to_kernel(1.0, 0.0, taps), kRate, 2, in.data(), stereo.data(), 500);
    for (uint32_t i = 0; i < 500; i++) {
        EXPECT_EQ(mono[i * 2], stereo[i * 2]);
        EXPECT_EQ(mono[i * 2 + 1], mono[i * 2]);
    }
}

TEST(NgsDelay, GarbageParamsAreSafe) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float vals[] = { nan, inf, -inf, 1e30f, -1e30f, -5.0f, 0.0f, 1.0f, 3000.0f };
    auto in = random_stereo(512, 12);
    in[5] = nan;
    in[9] = inf;
    std::vector<float> out(in.size());
    DelayState st;
    for (const float a : vals)
        for (const float b : vals) {
            DelayParams p;
            p.dry = a;
            p.mod_rate = b;
            for (auto &t : p.taps) {
                t.delay_ms = a;
                t.volume = 1.0f;
                t.feedback = b;
                t.filter_mode = 77;
                t.cutoff = a;
                t.phase_deg = b;
                t.mod_width_ms = a;
            }
            p.taps[1].filter_mode = 3;
            p.taps[2].filter_mode = 1;
            p.taps[3].filter_mode = 2;
            for (int rep = 0; rep < 3; rep++) {
                delay_process(st, p, kRate, 2, in.data(), out.data(), 512);
                ASSERT_TRUE(all_bounded(out));
            }
        }
}

TEST(NgsDelay, LongDelayCappedAndLineSized) {
    RefDelayTap taps[4] = { { 1.0e9, 1.0, 0.5, 0, 1000.0, 0.0, 0.0 } };
    DelayState st;
    std::vector<float> in(512 * 2, 0.25f), out(in.size());
    delay_process(st, to_kernel(1.0, 0.0, taps), kRate, 2, in.data(), out.data(), 512);
    EXPECT_LE(st.lane[0][0].line.size(), 262144u); // 2 s at 48 kHz rounded up to a power of two
    EXPECT_TRUE(all_bounded(out));
}

// ================================================================= reverb
// The reverb written down again from its formulas, sample by sample in double precision with whole histories.
struct RefReverb {
    double rate;
    std::vector<double> w[2]; // room filtered input
    std::vector<double> line[16], scatter[2][4];
    double low[16] = {}, tone[2] = {}, hf[2][2] = {}, shelf[2][2] = {};

    explicit RefReverb(const double r)
        : rate(r) {}

    static double mb(const double v) { return std::pow(10.0, v / 2000.0); }
    static double ago(const std::vector<double> &v, const int64_t now, const int64_t back) { return now - back >= 0 ? v[static_cast<size_t>(now - back)] : 0.0; }
    double pass(const uint32_t c, const int k, const double d, const double x) {
        static const int len[2][4] = { { 244, 371, 481, 605 }, { 248, 367, 485, 601 } };
        auto &h = scatter[c][k];
        const double old = ago(h, static_cast<int64_t>(h.size()), len[c][k]), v = x - d * old;
        h.push_back(v);
        return d * v + old;
    }

    void process(const ReverbParams &p, const float *in, float *out, const uint32_t frames) { // callers pass in-range values
        static const int shortest[16] = { 1171, 1237, 1361, 1794, 1910, 1992, 2003, 2034, 2347, 2551, 2610, 3229, 3303, 3779, 3797, 3821 };
        static const int step_line[13] = { 11, 4, 2, 15, 8, 14, 13, 6, 12, 1, 7, 0, 9 }, step_len[13] = { 3407, 2179, 1597, 4063, 3019, 4001, 3821, 2411, 3593, 1409, 2797, 1187, 3191 };
        static const int ol[16] = { 1, 1, 0, 1, 0, 1, 1, 1, 0, -1, 1, -1, -1, 1, 1, 0 }, orr[16] = { -1, 0, 1, -1, -1, 1, 0, 0, 1, 1, 1, 1, 0, 1, 1, 1 };
        static const int il[16] = { 0, 1, -1, 3, -1, 2, 4, 5, -1, 6, 7, 8, 9, 10, 11, -1 }, ir[16] = { 0, -1, 1, 2, 3, 4, -1, -1, 5, 6, 7, 8, -1, 9, 11, 10 };
        int len[16];
        std::copy(shortest, shortest + 16, len);
        const int steps = static_cast<int>(p.density * 13.0 / 100.0 + 1e-6);
        for (int k = 0; k < steps; k++)
            len[step_line[k]] = step_len[k];
        double sum_len = 0.0, sum_short = 0.0;
        for (int i = 0; i < 16; i++) {
            sum_len += len[i];
            sum_short += shortest[i];
        }
        const double t = p.decay_time;
        const double level = 1103.6 / 32767.0 * std::sqrt(20.0 / t) * std::max(1.0, 1.4178 - 0.162 * t) * std::pow(10.0, 3.0 * 1252.0 / rate * (1.0 / t - 1.0 / 20.0))
            * std::sqrt(sum_len / sum_short) * std::pow(10.0, 3.0 * 0.574 * steps * steps / (rate * t));
        const double G = mb(p.room_hf_mb), ca = 1.0 - G * std::cos(2.0 * kPi * p.hf_reference / rate);
        const double pole = G < 1.0 ? (ca - std::sqrt(ca * ca - (1.0 - G) * (1.0 - G))) / (1.0 - G) : 0.0;
        const double A = mb(p.room_lf_mb), w0 = 2.0 * kPi * std::max(100.0f, p.lf_reference) / rate, cw = std::cos(w0), al = 2.0 * std::sqrt(A) * std::sin(w0) * std::sqrt(0.5);
        const double a0 = (A + 1) + (A - 1) * cw + al;
        const double first = std::max(256.0, std::floor(p.reflections_delay * rate + 1e-3));
        const double span = std::min(p.reverb_delay * rate + 1236.7 * rate / 48000.0, 4801.0 * rate / 48000.0) * p.early_scalar / 100.0;
        const double d = p.diffusion / 200.0, root = std::sqrt(p.decay_hf_ratio), b = (1.0 - root) / (1.0 + root);
        for (uint32_t i = 0; i < frames; i++) {
            const int64_t now = static_cast<int64_t>(w[0].size());
            double x[2], late[2], o[2] = {};
            for (uint32_t c = 0; c < 2; c++) {
                x[c] = in[i * 2 + c];
                hf[c][0] = (1.0 - pole) * mb(p.room_mb) * x[c] + pole * hf[c][0];
                hf[c][1] = (1.0 - pole) * hf[c][0] + pole * hf[c][1];
                const double v = hf[c][1];
                const double y = A * ((A + 1) - (A - 1) * cw + al) / a0 * v + shelf[c][0]; // transposed form: it matters when the settings change
                shelf[c][0] = 2 * A * ((A - 1) - (A + 1) * cw) / a0 * v + 2 * ((A - 1) + (A + 1) * cw) / a0 * y + shelf[c][1];
                shelf[c][1] = A * ((A + 1) - (A - 1) * cw - al) / a0 * v - ((A + 1) + (A - 1) * cw - al) / a0 * y;
                w[c].push_back(y);
            }
            for (uint32_t c = 0; c < 2; c++) {
                late[c] = ago(w[c], now, static_cast<int64_t>(first) + static_cast<int64_t>(p.reverb_delay * rate));
                for (int k = 0; k < 2; k++)
                    late[c] = pass(c, k, d, late[c]);
            }
            double s[16], sum = 0.0;
            for (int l = 0; l < 16; l++) {
                double r;
                if (l == 3 || l == 5 || l == 10) { // the lines that breathe
                    const double turn = 2.0 * kPi * 0.6434 / 48000.0, side = l == 3 ? 0.0 : l == 5 ? -1.0 : 1.0;
                    const double back = len[l] + 5.8 * std::sin(0.934 + turn * (1086.0 + static_cast<double>(now)) + side * 2.0 * kPi / 3.0), f = back - std::floor(back);
                    const int64_t I = static_cast<int64_t>(std::floor(back));
                    const double v0 = ago(line[l], now, I - 1), v1 = ago(line[l], now, I), v2 = ago(line[l], now, I + 1), v3 = ago(line[l], now, I + 2);
                    r = v0 * (-.5 * f + f * f - .5 * f * f * f) + v1 * (1 - 2.5 * f * f + 1.5 * f * f * f) + v2 * (.5 * f + 2 * f * f - 1.5 * f * f * f) + v3 * (-.5 * f * f + .5 * f * f * f);
                } else
                    r = ago(line[l], now, len[l]);
                const double g = std::pow(10.0, -3.0 * len[l] / (rate * t)), hi = std::pow(g, 1.0 + 1.0 / p.decay_hf_ratio), q = (1.0 - hi) / (1.0 + hi);
                low[l] = s[l] = g * (1.0 - q) * r + q * low[l];
                sum += s[l];
                o[0] += ol[l] * s[l];
                o[1] += orr[l] * s[l];
            }
            for (int l = 0; l < 16; l++) {
                const auto gain = [](const int k) { return k < 0 ? 0.0 : std::exp(-0.02404 * k * k); };
                line[l].push_back(s[l] - sum / 8.0 + gain(il[l]) * late[0] + gain(ir[l]) * late[1]);
            }
            for (uint32_t c = 0; c < 2; c++) {
                double y = level * mb(p.room_mb) * mb(p.reverb_mb) * (o[c] - b * tone[c]) / (1.0 - b);
                tone[c] = o[c];
                y = pass(c, 3, d, pass(c, 2, d, y));
                for (const auto &tap : reverb_early_table[p.pattern[c]])
                    y += mb(p.reflections_mb) * tap.gain / 32767.0 * ago(w[c], now, static_cast<int64_t>(first) + static_cast<int64_t>(tap.place / 4800.0 * span));
                y += mb(p.dry_mb) * x[c];
                out[i * 2 + c] = static_cast<float>(std::min(1.0, std::max(-1.0, y)));
            }
        }
    }
};

ReverbParams default_reverb() {
    ReverbParams p;
    p.room_mb = -300.0f;
    p.room_hf_mb = -500.0f;
    p.decay_time = 1.2f;
    p.decay_hf_ratio = 0.7f;
    p.reflections_mb = -700.0f;
    p.reflections_delay = 0.012f;
    p.reverb_mb = -200.0f;
    p.reverb_delay = 0.02f;
    p.diffusion = 80.0f;
    p.density = 60.0f;
    p.hf_reference = 4000.0f;
    p.pattern[0] = 2;
    p.pattern[1] = 5;
    p.early_scalar = 80.0f;
    p.lf_reference = 300.0f;
    p.room_lf_mb = -200.0f;
    p.dry_mb = -600.0f;
    return p;
}

ReverbParams tail_only(const float decay) {
    ReverbParams p;
    p.room_mb = 0.0f;
    p.room_hf_mb = 0.0f;
    p.room_lf_mb = 0.0f;
    p.decay_time = decay;
    p.decay_hf_ratio = 1.0f;
    p.reflections_mb = -10000.0f;
    p.reflections_delay = 0.0f;
    p.reverb_mb = 0.0f;
    p.reverb_delay = 0.0f;
    p.diffusion = 50.0f;
    p.density = 100.0f;
    p.dry_mb = -10000.0f;
    return p;
}

TEST(NgsReverb, MatchesIndependentReferenceBothRates) {
    for (const double rate : { 48000.0, 44100.0 }) {
        const ReverbParams p = default_reverb();
        const uint32_t frames = 12000;
        auto in = random_stereo(frames, 77, 0.3f);
        std::vector<float> got(in.size()), ref(in.size());
        ReverbState st;
        reverb_process(st, p, rate, 2, in.data(), got.data(), frames);
        RefReverb r(rate);
        r.process(p, in.data(), ref.data(), frames);
        for (size_t i = 0; i < ref.size(); i++)
            ASSERT_NEAR(got[i], ref[i], 2e-6) << "rate=" << rate << " i=" << i;
    }
}

TEST(NgsReverb, BufferBoundariesAreInvisible) {
    const ReverbParams p = default_reverb();
    const uint32_t frames = 9000;
    const auto in = random_stereo(frames, 8, 0.3f);
    std::vector<float> whole(in.size()), split(in.size());
    ReverbState a, b;
    reverb_process(a, p, kRate, 2, in.data(), whole.data(), frames);
    uint32_t pos = 0, len = 1;
    while (pos < frames) {
        const uint32_t n = std::min(len, frames - pos);
        reverb_process(b, p, kRate, 2, in.data() + pos * 2, split.data() + pos * 2, n);
        pos += n;
        len = len * 3 + 1;
        if (len > 700)
            len = 1;
    }
    EXPECT_EQ(whole, split);
}

TEST(NgsReverb, ParamChangeMidStreamMatchesReference) {
    ReverbParams p1 = default_reverb();
    ReverbParams p2 = p1;
    p2.decay_time = 3.0f;
    p2.decay_hf_ratio = 1.5f;
    p2.reverb_mb = 0.0f;
    p2.room_lf_mb = -900.0f;
    p2.reflections_delay = 0.03f;
    p2.diffusion = 30.0f;
    p2.room_hf_mb = -2000.0f;
    p2.dry_mb = 0.0f;
    constexpr uint32_t frames = 8000;
    const auto in = random_stereo(frames, 99, 0.3f);
    std::vector<float> got(in.size()), ref(in.size());
    ReverbState st;
    RefReverb r(kRate);
    for (uint32_t pos = 0, k = 0; pos < frames; pos += 1000, k++) {
        const ReverbParams &p = (k % 2) ? p2 : p1;
        reverb_process(st, p, kRate, 2, in.data() + pos * 2, got.data() + pos * 2, 1000);
        r.process(p, in.data() + pos * 2, ref.data() + pos * 2, 1000);
    }
    for (size_t i = 0; i < ref.size(); i++)
        ASSERT_NEAR(got[i], ref[i], 2e-6) << "i=" << i;
}

TEST(NgsReverb, EarlyReflectionsLandWhereTheConsolePutsThem) {
    // places (after 256 samples) and sizes (of 32767) read off a console: reverb delay 0.04 s and 0, room 1 and room 2
    struct Case {
        float delay, scalar;
        uint32_t pattern[2];
        int place[2][8];
    };
    static const Case cases[] = {
        { 0.04f, 100.0f, { 0, 1 }, { { 0, 318, 716, 1308, 1843, 2418, 2534, 2539 }, { 1, 318, 718, 1303, 1842, 2425, 2526, 2537 } } },
        { 0.04f, 100.0f, { 2, 3 }, { { 0, 54, 152, 294, 860, 1607, 1967, 2346 }, { 0, 53, 268, 534, 891, 1086, 1115, 1579 } } },
        { 0.04f, 100.0f, { 4, 5 }, { { 0, 174, 411, 518, 705, 1063, 2285, 2504 }, { 0, 176, 427, 705, 1047, 1227, 2378, 2492 } } },
        { 0.0f, 100.0f, { 0, 1 }, { { 0, 124, 280, 512, 722, 947, 993, 994 }, { 0, 124, 281, 510, 721, 950, 989, 994 } } },
        { 0.04f, 50.0f, { 0, 1 }, { { 0, 159, 357, 654, 921, 1209, 1267, 1269 }, { 0, 159, 359, 651, 920, 1212, 1263, 1268 } } },
    };
    for (const Case &k : cases) {
        ReverbParams p;
        p.room_hf_mb = p.room_lf_mb = p.reflections_mb = p.reflections_delay = 0.0f;
        p.early_scalar = k.scalar;
        p.pattern[0] = k.pattern[0];
        p.pattern[1] = k.pattern[1];
        p.reverb_mb = p.dry_mb = -10000.0f;
        p.reverb_delay = k.delay;
        constexpr uint32_t frames = 3000;
        std::vector<float> in(frames * 2, 0.0f), out(frames * 2);
        in[0] = in[1] = 1.0f;
        ReverbState st;
        reverb_process(st, p, kRate, 2, in.data(), out.data(), frames);
        for (int c = 0; c < 2; c++)
            for (int t = 0; t < 8; t++) {
                // one sample of the 48000 in a second is the most any place may be off
                float found = 0.0f;
                for (int at = std::max(0, k.place[c][t] - 1); at <= k.place[c][t] + 1; at++)
                    if (std::fabs(out[(256 + at) * 2 + c] - reverb_early_table[k.pattern[c]][t].gain / 32767.0f) < 1e-3f)
                        found = 1.0f;
                EXPECT_EQ(found, 1.0f) << "delay=" << k.delay << " scalar=" << k.scalar << " side=" << c << " reflection=" << t;
            }
    }
}

TEST(NgsReverb, SoundsAsTheConsoleDoes) {
    for (const ReverbConsoleAnswer &a : reverb_console_answers())
        EXPECT_LT(reverb_console_error(a), a.tolerance) << a.name;
}

TEST(NgsReverb, LinesKeepTheirSoundWhenTheDensityChanges) {
    // a tail in the lines must neither vanish nor jump in loudness when a game turns the density
    ReverbParams sparse = tail_only(4.0f), dense = sparse;
    sparse.density = 0.0f;
    const auto loudness = [](const std::vector<float> &v) {
        double e = 0.0;
        for (const float x : v)
            e += x * x;
        return std::sqrt(e);
    };
    for (const bool up : { true, false }) {
        const ReverbParams &before = up ? sparse : dense, &after = up ? dense : sparse;
        const auto burst = random_stereo(9600, 21, 0.3f);
        std::vector<float> zero(9600 * 2, 0.0f), out(zero.size());
        ReverbState st;
        reverb_process(st, before, kRate, 2, burst.data(), out.data(), 9600);
        reverb_process(st, before, kRate, 2, zero.data(), out.data(), 9600);
        const double was = loudness(out);
        reverb_process(st, after, kRate, 2, zero.data(), out.data(), 9600);
        EXPECT_GT(loudness(out), was * 0.5);
        EXPECT_LT(loudness(out), was * 1.2);
    }
}

TEST(NgsReverb, SilenceCostsNothingOnceTheTailIsGone) {
    ReverbParams p = tail_only(0.3f);
    const auto burst = random_stereo(4800, 22, 0.3f);
    std::vector<float> zero(4800 * 2, 0.0f), out(zero.size());
    ReverbState st;
    reverb_process(st, p, kRate, 2, burst.data(), out.data(), 4800);
    EXPECT_FALSE(st.is_silent);
    for (int i = 0; i < 20; i++)
        reverb_process(st, p, kRate, 2, zero.data(), out.data(), 4800);
    EXPECT_TRUE(st.is_silent);
    EXPECT_EQ(st.clock, 21u * 4800u); // the time goes on: the lines breathe by it
    // and a sound after the rest is the sound of a voice that never rested
    ReverbState other;
    other.init(kRate);
    other.clock = st.clock;
    std::vector<float> a(burst.size()), b(burst.size());
    reverb_process(st, p, kRate, 2, burst.data(), a.data(), 4800);
    reverb_process(other, p, kRate, 2, burst.data(), b.data(), 4800);
    EXPECT_EQ(a, b);
}

double measure_t60(const std::vector<double> &h, const double rate) {
    // Schroeder backward integration; T60 extrapolated from the -10 dB .. -30 dB slope
    std::vector<double> edc(h.size());
    double acc = 0.0;
    for (size_t i = h.size(); i-- > 0;) {
        acc += h[i] * h[i];
        edc[i] = acc;
    }
    const double total = edc[0];
    double t10 = -1.0, t30 = -1.0;
    for (size_t i = 0; i < edc.size(); i++) {
        const double db = 10.0 * std::log10(edc[i] / total);
        if (t10 < 0.0 && db <= -10.0)
            t10 = static_cast<double>(i) / rate;
        if (t30 < 0.0 && db <= -30.0) {
            t30 = static_cast<double>(i) / rate;
            break;
        }
    }
    return 3.0 * (t30 - t10);
}

std::vector<double> late_impulse_response(const ReverbParams &p, const double rate, const double seconds, const uint32_t channel = 0) {
    const uint32_t frames = static_cast<uint32_t>(seconds * rate);
    std::vector<float> in(frames * 2, 0.0f), out(frames * 2);
    in[0] = 1.0f;
    in[1] = 1.0f;
    ReverbState st;
    reverb_process(st, p, rate, 2, in.data(), out.data(), frames);
    std::vector<double> h(frames);
    for (uint32_t i = 0; i < frames; i++)
        h[i] = out[i * 2 + channel];
    return h;
}

TEST(NgsReverb, DecayTimeParameterSetsTheTailLength) { // a short tail falls a little faster at first, on the console too
    for (const float decay : { 0.5f, 1.0f, 2.0f, 4.0f }) {
        for (const uint32_t ch : { 0u, 1u }) {
            const auto h = late_impulse_response(tail_only(decay), kRate, decay * 3.0 + 1.0, ch);
            const double t60 = measure_t60(h, kRate);
            EXPECT_NEAR(t60, decay, (decay < 1.0f ? 0.3 : 0.2) * decay) << "decay=" << decay << " ch=" << ch;
        }
    }
}

TEST(NgsReverb, HFRatioShortensTheHighBand) {
    ReverbParams flat = tail_only(2.0f);
    ReverbParams damped = flat;
    damped.decay_hf_ratio = 0.2f;
    const auto a = late_impulse_response(flat, kRate, 3.0);
    const auto b = late_impulse_response(damped, kRate, 3.0);
    double ea = 0.0, eb = 0.0;
    for (size_t i = static_cast<size_t>(1.0 * kRate); i < a.size(); i++) {
        ea += a[i] * a[i];
        eb += b[i] * b[i];
    }
    EXPECT_LT(eb, ea);
    // the damped tail has less high-frequency content: compare first-difference energy ratio
    double da = 0.0, db = 0.0;
    for (size_t i = static_cast<size_t>(1.0 * kRate); i + 1 < a.size(); i++) {
        da += (a[i + 1] - a[i]) * (a[i + 1] - a[i]);
        db += (b[i + 1] - b[i]) * (b[i + 1] - b[i]);
    }
    EXPECT_LT(db / eb, da / ea);
}

TEST(NgsReverb, GainParametersScaleTheirPath) {
    ReverbParams loud = tail_only(1.0f);
    ReverbParams quiet = loud;
    quiet.reverb_mb = -2000.0f; // -20 dB
    const auto a = late_impulse_response(loud, kRate, 1.0);
    const auto b = late_impulse_response(quiet, kRate, 1.0);
    for (size_t i = 0; i < a.size(); i += 97)
        EXPECT_NEAR(b[i], a[i] * 0.1, 1e-5);
}

TEST(NgsReverb, KeyOnResetAndBypassedStateIsClean) {
    const ReverbParams p = default_reverb();
    const auto in = random_stereo(5000, 3, 0.3f);
    std::vector<float> o1(in.size()), o2(in.size());
    ReverbState st;
    reverb_process(st, p, kRate, 2, in.data(), o1.data(), 5000);
    st.reset();
    reverb_process(st, p, kRate, 2, in.data(), o2.data(), 5000);
    EXPECT_EQ(o1, o2);
}

TEST(NgsReverb, SilenceDecaysAndStaysBounded) {
    ReverbParams p = default_reverb();
    p.decay_time = 20.0f;
    p.reverb_mb = 2000.0f;
    p.reflections_mb = 2000.0f;
    p.room_mb = 2000.0f;
    const auto loud = random_stereo(48000, 1, 1.0f);
    std::vector<float> out(loud.size());
    ReverbState st;
    reverb_process(st, p, kRate, 2, loud.data(), out.data(), 48000);
    EXPECT_TRUE(all_bounded(out));
    std::vector<float> zero(loud.size(), 0.0f);
    for (int i = 0; i < 20; i++) {
        reverb_process(st, p, kRate, 2, zero.data(), out.data(), 48000);
        ASSERT_TRUE(all_bounded(out));
    }
}

TEST(NgsReverb, MonoVoiceDuplicatesLeft) {
    const ReverbParams p = default_reverb();
    const auto in = random_stereo(3000, 14, 0.3f);
    std::vector<float> out(in.size());
    ReverbState st;
    reverb_process(st, p, kRate, 1, in.data(), out.data(), 3000);
    for (uint32_t i = 0; i < 3000; i++)
        EXPECT_EQ(out[i * 2], out[i * 2 + 1]);
}

TEST(NgsReverb, GarbageParamsAreSafe) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float vals[] = { nan, inf, -inf, 1e30f, -1e30f, -5.0f, 0.0f, 1.0f, 30000.0f };
    auto in = random_stereo(600, 13, 0.8f);
    in[7] = nan;
    in[20] = -inf;
    std::vector<float> out(in.size());
    ReverbState st;
    for (const float a : vals)
        for (const float b : vals) {
            ReverbParams p;
            p.room_mb = a;
            p.room_hf_mb = b;
            p.decay_time = a;
            p.decay_hf_ratio = b;
            p.reflections_mb = a;
            p.reflections_delay = b;
            p.reverb_mb = b;
            p.reverb_delay = a;
            p.diffusion = a;
            p.density = b;
            p.hf_reference = a;
            p.lf_reference = b;
            p.room_lf_mb = a;
            p.dry_mb = b;
            p.early_scalar = a;
            p.pattern[0] = 99;
            p.pattern[1] = 0xFFFFFFFFu;
            for (int rep = 0; rep < 2; rep++) {
                reverb_process(st, p, kRate, 2, in.data(), out.data(), 600);
                ASSERT_TRUE(all_bounded(out));
            }
        }
}

} // namespace
