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

#pragma once

// The reverb of the NGS reverb module, as the console computes it. Every law and number below was measured on a PS Vita
// with single samples, sweeps of every parameter and noise; the kernel gives the console's sound within about 1 %.
//
//   w_c    = room filter( in_c )                        room gain, high shelf of two equal poles, low shelf
//   early  = 8 reflections a channel out of w_c          delay R + place * span, table by the chosen room and side
//   late   = tone filter( network( scatter( w[n - R - reverbDelay] ) ) ), scattered again at the output
//   out_c  = clamp( dry * in_c + reflections * early_c + room gain * reverb * level * late_c )
//
// R is the reflections delay, at least 256 samples. The network has 16 delay lines; each is followed by a one-pole low
// pass (the decay time and its high frequency ratio) and all are mixed with "own value minus an eighth of the sum".
// Three of the lines breathe by a few samples. Density makes lines longer one after another, diffusion is the
// coefficient of the scattering all-passes. Gains are in millibels (gain = 10^(mB / 2000)), delays in seconds,
// diffusion, density and the scale of the early reflections in percent.
//
// The state is kept per voice across buffers and cleared on key-on. The work is done in blocks with vectors of four
// floats; the result does not depend on how the sound is cut into buffers.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace ngs::dsp {

inline constexpr uint32_t reverb_early_taps = 8;
inline constexpr uint32_t reverb_patterns = 6;
inline constexpr uint32_t reverb_lines = 16;
inline constexpr uint32_t reverb_moving_lines = 3;
inline constexpr uint32_t reverb_density_steps = 13;
inline constexpr uint32_t reverb_block = 256; // longest piece worked at once; shorter than every line and the shortest delay
inline constexpr uint32_t reverb_min_delay = 256; // samples before the first reflection, however short the delay asked for

struct ReverbParams {
    float room_mb = 0.0f;
    float room_hf_mb = 0.0f;
    float decay_time = 1.49f;
    float decay_hf_ratio = 0.83f;
    float reflections_mb = -2602.0f;
    float reflections_delay = 0.007f;
    float reverb_mb = 200.0f;
    float reverb_delay = 0.011f;
    float diffusion = 100.0f;
    float density = 100.0f;
    float hf_reference = 5000.0f;
    uint32_t pattern[2] = { 0, 1 };
    float early_scalar = 100.0f;
    float lf_reference = 250.0f;
    float room_lf_mb = 0.0f;
    float dry_mb = 0.0f;
};

struct ReverbEarlyTap {
    float place; // in 4800ths of the span
    float gain; // in 32767ths
};

// Three rooms, left and right.
inline constexpr ReverbEarlyTap reverb_early_table[reverb_patterns][reverb_early_taps] = {
    { { 0.5f, -21135.0f }, { 484.97f, -4240.0f }, { 1088.88f, -9231.0f }, { 1989.94f, -2529.0f }, { 2803.22f, -15872.0f }, { 3678.1f, -12026.0f }, { 3854.16f, -3794.0f }, { 3860.97f, -10266.0f } },
    { { 2.04f, -20783.0f }, { 484.04f, -12042.0f }, { 1093.06f, -12127.0f }, { 1981.91f, -2425.0f }, { 2800.98f, -12588.0f }, { 3688.11f, -10002.0f }, { 3842.18f, -3705.0f }, { 3859.1f, -8396.0f } },
    { { 1.26f, -11590.0f }, { 83.31f, -25317.0f }, { 232.01f, -7628.0f }, { 448.24f, -6635.0f }, { 1308.97f, -8254.0f }, { 2444.12f, -6940.0f }, { 2992.08f, -6283.0f }, { 3568.02f, -6280.0f } },
    { { 0.5f, -24871.0f }, { 80.97f, -13901.0f }, { 408.85f, -5993.0f }, { 812.41f, -6717.0f }, { 1355.9f, -6993.0f }, { 1652.06f, -5944.0f }, { 1695.99f, -6469.0f }, { 2401.16f, -7313.0f } },
    { { 0.5f, -5692.0f }, { 265.29f, -16865.0f }, { 625.41f, -13067.0f }, { 787.89f, -14543.0f }, { 1073.15f, -10531.0f }, { 1617.0f, -10097.0f }, { 3474.9f, -8404.0f }, { 3807.86f, -9458.0f } },
    { { 0.5f, -7418.0f }, { 268.18f, -21873.0f }, { 650.34f, -12288.0f }, { 1073.15f, -8465.0f }, { 1593.12f, -8035.0f }, { 1866.94f, -10154.0f }, { 3616.75f, -10781.0f }, { 3789.74f, -7817.0f } },
};

// The delay lines in the order of their shortest lengths. left/right: weight in each output. order_left/order_right: how
// early the channel enters the line (its input gain is exp(-0.02404 * order^2)), -1 = it does not enter.
struct ReverbLine {
    uint16_t length;
    int8_t left, right;
    int8_t order_left, order_right;
};
inline constexpr ReverbLine reverb_line_table[reverb_lines] = {
    { 1171, 1, -1, 0, 0 }, { 1237, 1, 0, 1, -1 }, { 1361, 0, 1, -1, 1 }, { 1794, 1, -1, 3, 2 },
    { 1910, 0, -1, -1, 3 }, { 1992, 1, 1, 2, 4 }, { 2003, 1, 0, 4, -1 }, { 2034, 1, 0, 5, -1 },
    { 2347, 0, 1, -1, 5 }, { 2551, -1, 1, 6, 6 }, { 2610, 1, 1, 7, 7 }, { 3229, -1, 1, 8, 8 },
    { 3303, -1, 0, 9, -1 }, { 3779, 1, 1, 10, 9 }, { 3797, 1, 1, 11, 11 }, { 3821, 0, 1, -1, 10 }
};
struct ReverbDensityStep {
    uint8_t line;
    uint16_t length;
};
inline constexpr ReverbDensityStep reverb_density_table[reverb_density_steps] = {
    { 11, 3407 }, { 4, 2179 }, { 2, 1597 }, { 15, 4063 }, { 8, 3019 }, { 14, 4001 }, { 13, 3821 },
    { 6, 2411 }, { 12, 3593 }, { 1, 1409 }, { 7, 2797 }, { 0, 1187 }, { 9, 3191 }
};
inline constexpr uint32_t reverb_moving_table[reverb_moving_lines] = { 3, 5, 10 }; // a third of a turn apart
inline constexpr uint32_t reverb_scatter_table[2][4] = { { 244, 371, 481, 605 }, { 248, 367, 485, 601 } }; // two before the network, two after

inline bool reverb_params_bitwise_equal(const ReverbParams &a, const ReverbParams &b) {
    static_assert(sizeof(ReverbParams) == 17 * 4);
    return std::memcmp(&a, &b, sizeof(a)) == 0;
}

inline float reverb_finite_or(const float v, const float fallback, const float lo, const float hi) {
    return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
}

inline ReverbParams reverb_sanitise(const ReverbParams &p) {
    const ReverbParams d;
    ReverbParams r;
    // the console refuses a room gain above 0
    r.room_mb = reverb_finite_or(p.room_mb, d.room_mb, -10000.0f, 0.0f);
    r.room_hf_mb = reverb_finite_or(p.room_hf_mb, d.room_hf_mb, -10000.0f, 0.0f);
    r.room_lf_mb = reverb_finite_or(p.room_lf_mb, d.room_lf_mb, -10000.0f, 0.0f);
    r.decay_time = reverb_finite_or(p.decay_time, d.decay_time, 0.1f, 20.0f);
    r.decay_hf_ratio = reverb_finite_or(p.decay_hf_ratio, d.decay_hf_ratio, 0.1f, 2.0f);
    r.reflections_mb = reverb_finite_or(p.reflections_mb, d.reflections_mb, -10000.0f, 2000.0f);
    r.reflections_delay = reverb_finite_or(p.reflections_delay, d.reflections_delay, 0.0f, 0.3f);
    r.reverb_mb = reverb_finite_or(p.reverb_mb, d.reverb_mb, -10000.0f, 2000.0f);
    r.reverb_delay = reverb_finite_or(p.reverb_delay, d.reverb_delay, 0.0f, 0.1f);
    r.diffusion = reverb_finite_or(p.diffusion, d.diffusion, 0.0f, 100.0f);
    r.density = reverb_finite_or(p.density, d.density, 0.0f, 100.0f);
    r.hf_reference = reverb_finite_or(p.hf_reference, d.hf_reference, 20.0f, 20000.0f);
    r.lf_reference = reverb_finite_or(p.lf_reference, d.lf_reference, 20.0f, 20000.0f);
    r.dry_mb = reverb_finite_or(p.dry_mb, d.dry_mb, -10000.0f, 2000.0f);
    r.early_scalar = reverb_finite_or(p.early_scalar, d.early_scalar, 0.0f, 100.0f);
    for (uint32_t c = 0; c < 2; c++)
        r.pattern[c] = p.pattern[c] < reverb_patterns ? p.pattern[c] : c;
    return r;
}

inline double reverb_mb_to_gain(const double mb) {
    return std::pow(10.0, mb / 2000.0);
}

inline uint32_t reverb_density_step(const double density) {
    return std::min<uint32_t>(reverb_density_steps, static_cast<uint32_t>(density * reverb_density_steps / 100.0 + 1e-6));
}

// Samples before the first reflection.
inline uint32_t reverb_first_delay(const double seconds, const double rate) {
    const double longest = 7448.0 * rate / 48000.0;
    return static_cast<uint32_t>(std::clamp(seconds * rate + 1e-3, static_cast<double>(reverb_min_delay), longest));
}

// Samples over which the reflections spread.
inline double reverb_early_span(const double reverb_delay, const double scalar, const double rate) {
    return std::min(reverb_delay * rate + 1236.7 * rate / 48000.0, 4801.0 * rate / 48000.0) * scalar / 100.0;
}

// How loud the network is for a sample of full size: the same for every decay ratio and diffusion.
inline double reverb_late_level(const double decay_time, const uint32_t density_step, const double rate) {
    const auto shape = [&](const double t) { return std::sqrt(20.0 / t) * std::max(1.0, 1.4178 - 0.162 * t) * std::pow(10.0, 3.0 * 1252.0 / (rate * t)); };
    double shortest = 0.0, total = 0.0;
    uint32_t length[reverb_lines];
    for (uint32_t i = 0; i < reverb_lines; i++) {
        length[i] = reverb_line_table[i].length;
        shortest += length[i];
    }
    for (uint32_t k = 0; k < density_step; k++)
        length[reverb_density_table[k].line] = reverb_density_table[k].length;
    for (const uint32_t l : length)
        total += l;
    return 1103.6 / 32767.0 * shape(decay_time) / shape(20.0) * std::sqrt(total / shortest) * std::pow(10.0, 3.0 * 0.574 * density_step * density_step / (rate * decay_time));
}

namespace detail {

using F4 = float __attribute__((vector_size(16)));
using D2 = double __attribute__((vector_size(16)));

inline F4 f4_load(const float *p) {
    F4 v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}
inline void f4_store(float *p, const F4 v) { std::memcpy(p, &v, sizeof(v)); }
inline F4 f4_set(const float v) { return F4{ v, v, v, v }; }
inline void f4_transpose(F4 &a, F4 &b, F4 &c, F4 &d) {
    const F4 ab0 = __builtin_shufflevector(a, b, 0, 4, 2, 6), ab1 = __builtin_shufflevector(a, b, 1, 5, 3, 7);
    const F4 cd0 = __builtin_shufflevector(c, d, 0, 4, 2, 6), cd1 = __builtin_shufflevector(c, d, 1, 5, 3, 7);
    a = __builtin_shufflevector(ab0, cd0, 0, 1, 4, 5);
    b = __builtin_shufflevector(ab1, cd1, 0, 1, 4, 5);
    c = __builtin_shufflevector(ab0, cd0, 2, 3, 6, 7);
    d = __builtin_shufflevector(ab1, cd1, 2, 3, 6, 7);
}

} // namespace detail

struct ReverbState {
    struct CachedCoeffs {
        ReverbParams raw{};
        double rate = 0.0;
        bool valid = false;

        double room_gain = 0.0;
        double hf_b = 1.0, hf_p = 0.0; // one of the two equal poles of the high shelf
        double lf_b[3]{}, lf_a[2]{}; // low shelf
        bool hf_on = false, lf_on = false;
        bool early_on = false;
        uint32_t early_delay[2][reverb_early_taps]{};
        float early_gain[2][reverb_early_taps]{};
        uint32_t late_delay = 0;
        float scatter = 0.0f;
        alignas(16) float line_k[reverb_lines]{}, line_p[reverb_lines]{};
        float entry_left[reverb_lines]{}, entry_right[reverb_lines]{};
        float tone_gain = 0.0f, tone_b = 0.0f; // with the level and the gain of the reverb in it
        float dry_gain = 0.0f;
    };

    // Kept lines: an ordinary line is exactly as long as its delay (a slot is read and written again in one go), the lines
    // that breathe stand in rings. The staggered strides keep the lines off each other's cache sets.
    static constexpr uint32_t line_stride = 4096 + 80;
    static constexpr uint32_t ring_mask = 4095;
    static constexpr uint32_t scatter_stride = 608;

    double rate = 0.0;
    std::vector<float> line_memory; // reverb_lines * line_stride
    std::vector<float> scatter_memory; // 2 * 4 * scatter_stride
    std::vector<float> pre[2]; // room-filtered input: a power of two long, its first block repeated behind the end
    uint32_t pre_size = 0;
    uint32_t pre_at = 0;
    uint32_t length[reverb_lines]{};
    uint32_t at[reverb_lines]{};
    uint32_t scatter_at[2][4]{};
    alignas(16) float line_s[reverb_lines]{};
    float tone_z[2]{};
    double hf_z[2][2]{}, lf_z[2][2]{};
    uint64_t clock = 0; // samples since the voice began: the lines breathe by it
    uint32_t quiet_frames = 0; // for so long nothing came in and nothing was heard
    bool is_silent = true;
    CachedCoeffs coeffs;

    // (Re)allocates for `new_rate` and clears everything.
    void init(const double new_rate) {
        rate = new_rate;
        pre_size = 16384;
        while (pre_size < 12249.0 * rate / 48000.0 + 2 * reverb_block)
            pre_size <<= 1;
        for (auto &p : pre)
            p.assign(pre_size + reverb_block, 0.0f);
        line_memory.assign(static_cast<size_t>(reverb_lines) * line_stride, 0.0f);
        scatter_memory.assign(static_cast<size_t>(8) * scatter_stride, 0.0f);
        for (uint32_t i = 0; i < reverb_lines; i++)
            length[i] = reverb_line_table[i].length;
        coeffs.valid = false;
        is_silent = false;
        reset();
    }

    void reset() {
        clock = 0;
        if (is_silent)
            return;
        clear();
    }

    // Forgets the sound but not the time.
    void clear() {
        for (auto &p : pre)
            std::fill(p.begin(), p.end(), 0.0f);
        std::fill(line_memory.begin(), line_memory.end(), 0.0f);
        std::fill(scatter_memory.begin(), scatter_memory.end(), 0.0f);
        pre_at = 0;
        std::fill(std::begin(at), std::end(at), 0u);
        std::fill(std::begin(line_s), std::end(line_s), 0.0f);
        for (uint32_t c = 0; c < 2; c++) {
            std::fill(std::begin(scatter_at[c]), std::end(scatter_at[c]), 0u);
            tone_z[c] = 0.0f;
            hf_z[c][0] = hf_z[c][1] = lf_z[c][0] = lf_z[c][1] = 0.0;
        }
        quiet_frames = 0;
        is_silent = true;
    }

    // A line gets another length and keeps its newest sound.
    void set_length(const uint32_t line, const uint32_t new_length) {
        if (length[line] == new_length)
            return;
        float *const buf = line_memory.data() + static_cast<size_t>(line) * line_stride;
        if (!is_silent) {
            std::rotate(buf, buf + at[line], buf + length[line]); // oldest first
            if (new_length > length[line]) {
                std::memmove(buf + (new_length - length[line]), buf, length[line] * sizeof(float));
                std::memset(buf, 0, (new_length - length[line]) * sizeof(float));
            } else
                std::memmove(buf, buf + (length[line] - new_length), new_length * sizeof(float));
        }
        at[line] = 0;
        length[line] = new_length;
    }

    void update(const ReverbParams &raw) {
        constexpr double two_pi = 6.283185307179586476925286766559;
        const ReverbParams p = reverb_sanitise(raw);
        CachedCoeffs &cc = coeffs;

        cc.room_gain = reverb_mb_to_gain(p.room_mb);
        cc.hf_on = p.room_hf_mb < 0.0f;
        if (cc.hf_on) {
            const double g = reverb_mb_to_gain(p.room_hf_mb);
            const double a = 1.0 - g * std::cos(two_pi * std::min<double>(p.hf_reference, 0.5 * rate) / rate);
            cc.hf_p = (a - std::sqrt(std::max(0.0, a * a - (1.0 - g) * (1.0 - g)))) / (1.0 - g);
            cc.hf_b = 1.0 - cc.hf_p;
        } else
            std::memset(hf_z, 0, sizeof(hf_z));
        cc.lf_on = p.room_lf_mb < 0.0f;
        if (cc.lf_on) {
            const double a = reverb_mb_to_gain(p.room_lf_mb);
            const double w = two_pi * std::clamp<double>(p.lf_reference, 100.0, 0.45 * rate) / rate;
            const double c = std::cos(w), s = std::sqrt(2.0 * a) * std::sin(w);
            const double a0 = (a + 1.0) + (a - 1.0) * c + s;
            cc.lf_b[0] = a * ((a + 1.0) - (a - 1.0) * c + s) / a0;
            cc.lf_b[1] = 2.0 * a * ((a - 1.0) - (a + 1.0) * c) / a0;
            cc.lf_b[2] = a * ((a + 1.0) - (a - 1.0) * c - s) / a0;
            cc.lf_a[0] = -2.0 * ((a - 1.0) + (a + 1.0) * c) / a0;
            cc.lf_a[1] = ((a + 1.0) + (a - 1.0) * c - s) / a0;
        } else
            std::memset(lf_z, 0, sizeof(lf_z));

        const uint32_t first = reverb_first_delay(p.reflections_delay, rate);
        const double span = reverb_early_span(p.reverb_delay, p.early_scalar, rate);
        const double reflections = reverb_mb_to_gain(p.reflections_mb) / 32767.0;
        cc.early_on = p.reflections_mb > -10000.0f; // below half a step of the 16-bit output
        for (uint32_t c = 0; c < 2; c++)
            for (uint32_t k = 0; k < reverb_early_taps; k++) {
                const ReverbEarlyTap &tap = reverb_early_table[p.pattern[c]][k];
                cc.early_delay[c][k] = first + static_cast<uint32_t>(tap.place / 4800.0 * span);
                cc.early_gain[c][k] = static_cast<float>(tap.gain * reflections);
            }
        cc.late_delay = first + static_cast<uint32_t>(p.reverb_delay * rate); // 0.04 s are 1919 samples, as on the console
        cc.scatter = 0.5f * p.diffusion / 100.0f;

        const uint32_t step = reverb_density_step(p.density);
        for (uint32_t k = 0; k < reverb_density_steps; k++) {
            const ReverbDensityStep &d = reverb_density_table[k];
            set_length(d.line, k < step ? d.length : reverb_line_table[d.line].length);
        }
        for (uint32_t i = 0; i < reverb_lines; i++) {
            const double g = std::pow(10.0, -3.0 * length[i] / (rate * p.decay_time));
            const double high = std::pow(g, 1.0 + 1.0 / p.decay_hf_ratio);
            const double pole = (1.0 - high) / (1.0 + high);
            cc.line_p[i] = static_cast<float>(pole);
            cc.line_k[i] = static_cast<float>(g * (1.0 - pole));
            const auto entry = [](const double order) { return order < 0.0 ? 0.0f : static_cast<float>(std::exp(-0.02404 * order * order)); };
            cc.entry_left[i] = entry(reverb_line_table[i].order_left);
            cc.entry_right[i] = entry(reverb_line_table[i].order_right);
        }
        const double root = std::sqrt(p.decay_hf_ratio);
        const double b = (1.0 - root) / (1.0 + root);
        cc.tone_b = static_cast<float>(b);
        // the console applies the gain of the room to the network once more
        cc.tone_gain = static_cast<float>(reverb_late_level(p.decay_time, step, rate) * reverb_mb_to_gain(p.reverb_mb) * cc.room_gain / (1.0 - b));
        cc.dry_gain = static_cast<float>(reverb_mb_to_gain(p.dry_mb));
        cc.raw = raw;
        cc.rate = rate;
        cc.valid = true;
    }
};

namespace detail {

// out = d * w + w[n - M], w = in - d * w[n - M]
inline void reverb_scatter(float *buf, const uint32_t length, uint32_t &at, const float d, float *x, const uint32_t count) {
    for (uint32_t done = 0; done < count;) {
        const uint32_t n = std::min(count - done, length - at);
        float *__restrict b = buf + at;
        float *__restrict v = x + done;
        for (uint32_t i = 0; i < n; i++) {
            const float old = b[i];
            const float w = v[i] - d * old;
            b[i] = w;
            v[i] = d * w + old;
        }
        done += n;
        at = at + n == length ? 0 : at + n;
    }
}

// What the breathing lines give (each in its own row of `out`): `count` samples, delayed by length + 5.8 * sin(...), by cubic interpolation. The sine is
// taken at every 32nd sample of the voice's time and drawn straight between them.
inline void reverb_read_moving(const ReverbState &state, const uint32_t count, float (*out)[reverb_block + 4]) {
    constexpr double turn = 6.283185307179586476925286766559;
    constexpr double step = turn * 0.6434 / 48000.0, begin = 0.934 + 1086.0 * step;
    constexpr float depth = 5.8f;
    float around[reverb_moving_lines][64 + 8];
    double sine[2], cosine[2]; // at the two ends of the piece of 32
    for (uint32_t done = 0; done < count;) {
        const uint64_t now = state.clock + done;
        const uint64_t piece = now & ~uint64_t{ 31 };
        const uint32_t into = static_cast<uint32_t>(now - piece);
        const uint32_t n = std::min(count - done, 32 - into);
        for (uint32_t e = 0; e < 2; e++) {
            const double phase = std::fmod(begin + step * static_cast<double>(piece + e * 32), turn);
            sine[e] = std::sin(phase);
            cosine[e] = std::cos(phase);
        }
        for (uint32_t m = 0; m < reverb_moving_lines; m++) {
            const double c = m == 0 ? 1.0 : -0.5, s = m == 0 ? 0.0 : (m == 1 ? -0.86602540378443864676 : 0.86602540378443864676);
            const float d0 = depth * static_cast<float>(sine[0] * c + cosine[0] * s);
            const float d1 = depth * static_cast<float>(sine[1] * c + cosine[1] * s);
            const float slope = (d1 - d0) / 32.0f;
            const int whole = static_cast<int>(std::floor(d0)); // the fraction may leave 0..1 by a hair at the far end: the same curve
            const uint32_t line = reverb_moving_table[m];
            const float *const ring = state.line_memory.data() + static_cast<size_t>(line) * ReverbState::line_stride;
            // x[i + 3 - q] is the sample delayed by length + whole - 1 + q
            const uint32_t first = (state.at[line] + done - (reverb_line_table[line].length + whole + 2)) & ReverbState::ring_mask;
            const float *x = ring + first;
            if (first + n + 3 > ReverbState::ring_mask + 1) {
                for (uint32_t i = 0; i < n + 3; i++)
                    around[m][i] = ring[(first + i) & ReverbState::ring_mask];
                x = around[m];
            }
            float *__restrict o = out[line] + done;
            const float base = d0 - static_cast<float>(whole);
            for (uint32_t i = 0; i < n; i++) {
                const float f = base + slope * static_cast<float>(static_cast<int32_t>(into + i));
                const float a = x[i + 3], b = x[i + 2], c1 = x[i + 1], e = x[i];
                o[i] = b + 0.5f * f * ((c1 - a) + f * ((2.0f * a - 5.0f * b + 4.0f * c1 - e) + f * (3.0f * (b - c1) + e - a)));
            }
        }
        done += n;
    }
}

// The 16 lines: what comes out of them goes through its low pass, into the two outputs, and with the input mixed back in.
// No line is shorter than a block, so a block is read whole before any of it is written: a few lines at a time, because
// a small processor waits for its memory when it follows all sixteen at once.
inline void reverb_network(ReverbState &state, const float *in_l, const float *in_r, float *out_l, float *out_r, const uint32_t count) {
    constexpr uint32_t room = reverb_block + 4;
    const ReverbState::CachedCoeffs &cc = state.coeffs;
    float value[reverb_lines][room]; // what the lines give, after the low pass
    float back[room]{}, left[room]{}, right[room]{};
    reverb_read_moving(state, count, value);

    const auto moves = [](const uint32_t i) { return i == reverb_moving_table[0] || i == reverb_moving_table[1] || i == reverb_moving_table[2]; };
    const auto line_at = [&](const uint32_t i) { return state.line_memory.data() + static_cast<size_t>(i) * ReverbState::line_stride; };
    const auto load = [](const float *a, const uint32_t steps) {
        F4 v{};
        std::memcpy(&v, a, steps * sizeof(float));
        return v;
    };
    [&]<size_t... g>(std::index_sequence<g...>) __attribute__((always_inline)) {
        const auto group = [&]<uint32_t first>() __attribute__((always_inline)) {
            constexpr const auto &line = reverb_line_table;
            const float *from[4];
            for (uint32_t j = 0; j < 4; j++) {
                const uint32_t i = first + j, until_end = state.length[i] - state.at[i];
                from[j] = moves(i) ? value[i] : line_at(i) + state.at[i];
                if (!moves(i) && count > until_end) {
                    std::memcpy(value[i], from[j], until_end * sizeof(float));
                    std::memcpy(value[i] + until_end, line_at(i), (count - until_end) * sizeof(float));
                    from[j] = value[i];
                }
            }
            const F4 k = f4_load(cc.line_k + first), p = f4_load(cc.line_p + first);
            F4 s = f4_load(state.line_s + first);
            const auto work = [&](const uint32_t n, const uint32_t steps) __attribute__((always_inline)) {
                F4 x[4];
                for (uint32_t j = 0; j < 4; j++)
                    x[j] = steps == 4 ? f4_load(from[j] + n) : load(from[j] + n, steps);
                // the low pass runs through time: there a vector holds the four lines at one moment
                f4_transpose(x[0], x[1], x[2], x[3]);
                for (uint32_t t = 0; t < steps; t++) {
                    s = k * x[t] + p * s;
                    x[t] = s;
                }
                f4_transpose(x[0], x[1], x[2], x[3]);
                for (uint32_t j = 0; j < 4; j++)
                    f4_store(value[first + j] + n, x[j]);
                // a line goes into an output as it is, turned over, or not at all
                const auto weigh = []<int weight>(F4 &sum, const F4 v) __attribute__((always_inline)) {
                    if constexpr (weight > 0)
                        sum += v;
                    else if constexpr (weight < 0)
                        sum -= v;
                };
                F4 b = f4_load(back + n), l = f4_load(left + n), r = f4_load(right + n);
                b += (x[0] + x[1]) + (x[2] + x[3]);
                [&]<size_t... j>(std::index_sequence<j...>) __attribute__((always_inline)) {
                    (weigh.template operator()<line[first + j].left>(l, x[j]), ...);
                    (weigh.template operator()<line[first + j].right>(r, x[j]), ...);
                }(std::make_index_sequence<4>{});
                f4_store(back + n, b);
                f4_store(left + n, l);
                f4_store(right + n, r);
            };
            uint32_t n = 0;
            for (; n + 4 <= count; n += 4)
                work(n, 4);
            if (n < count)
                work(n, count - n);
            f4_store(state.line_s + first, s);
        };
        (group.template operator()<g * 4>(), ...);
    }(std::make_index_sequence<reverb_lines / 4>{});
    std::memcpy(out_l, left, count * sizeof(float));
    std::memcpy(out_r, right, count * sizeof(float));

    for (uint32_t i = 0; i < reverb_lines; i++) {
        const uint32_t size = moves(i) ? ReverbState::ring_mask + 1 : state.length[i];
        const float gain_l = cc.entry_left[i], gain_r = cc.entry_right[i]; // one of them may be 0
        for (uint32_t done = 0; done < count;) {
            const uint32_t n = std::min(count - done, size - state.at[i]);
            float *__restrict to = line_at(i) + state.at[i];
            const float *const v = value[i] + done, *const b = back + done, *const x = in_l + done, *const y = in_r + done;
            for (uint32_t t = 0; t < n; t++)
                to[t] = (v[t] - 0.125f * b[t]) + (gain_l * x[t] + gain_r * y[t]);
            done += n;
            state.at[i] = state.at[i] + n == size ? 0 : state.at[i] + n;
        }
    }
}

} // namespace detail

// Interleaved stereo frames; `in` may alias `out`. channels == 1 takes the left channel only and answers on both.
inline void reverb_process(ReverbState &state, const ReverbParams &raw, const double rate, const uint32_t channels, const float *in, float *out, const uint32_t frames) {
    if (state.rate != rate || state.line_memory.empty())
        state.init(rate);
    const bool mono = channels == 1;
    uint32_t sounding = 0;
    for (uint32_t i = 0; i < frames * 2; i++) {
        uint32_t u;
        std::memcpy(&u, &in[i], sizeof(u));
        sounding |= u;
    }
    if (state.is_silent) {
        if (sounding == 0) {
            std::memset(out, 0, static_cast<size_t>(frames) * 2 * sizeof(float));
            state.clock += frames;
            return;
        }
        state.is_silent = false;
    }
    if (sounding)
        state.quiet_frames = 0;
    if (!state.coeffs.valid || state.coeffs.rate != rate || !reverb_params_bitwise_equal(state.coeffs.raw, raw))
        state.update(raw);
    const ReverbState::CachedCoeffs &cc = state.coeffs;

    float dry[2][reverb_block], late[2][reverb_block], network[2][reverb_block], early[2][reverb_block];
    for (uint32_t done = 0; done < frames;) {
        // a block never passes the end of the ring of the input
        const uint32_t count = std::min({ frames - done, reverb_block, state.pre_size - state.pre_at });
        const float *const x = in + static_cast<size_t>(done) * 2;
        for (uint32_t c = 0; c < 2; c++) {
            if (c == 1 && mono)
                std::memset(dry[1], 0, count * sizeof(float));
            else
                for (uint32_t i = 0; i < count; i++) {
                    const float v = x[i * 2 + c];
                    dry[c][i] = std::fabs(v) <= 3.4028234663852886e38f ? v : 0.0f;
                }
        }

        // the room
        float *const pre[2] = { state.pre[0].data() + state.pre_at, state.pre[1].data() + state.pre_at };
        if (cc.hf_on || cc.lf_on) {
            using detail::D2;
            const auto pair = [](const double v) { return D2{ v, v }; };
            D2 h0{ state.hf_z[0][0], state.hf_z[1][0] }, h1{ state.hf_z[0][1], state.hf_z[1][1] };
            D2 z0{ state.lf_z[0][0], state.lf_z[1][0] }, z1{ state.lf_z[0][1], state.lf_z[1][1] };
            const D2 gain = pair(cc.room_gain), hb = pair(cc.hf_b), hp = pair(cc.hf_p);
            const D2 b0 = pair(cc.lf_b[0]), b1 = pair(cc.lf_b[1]), b2 = pair(cc.lf_b[2]), a1 = pair(cc.lf_a[0]), a2 = pair(cc.lf_a[1]);
            for (uint32_t i = 0; i < count; i++) {
                D2 v = gain * D2{ dry[0][i], dry[1][i] };
                if (cc.hf_on) {
                    h0 = hb * v + hp * h0;
                    h1 = hb * h0 + hp * h1;
                    v = h1;
                }
                if (cc.lf_on) {
                    const D2 y = b0 * v + z0;
                    z0 = b1 * v - a1 * y + z1;
                    z1 = b2 * v - a2 * y;
                    v = y;
                }
                pre[0][i] = static_cast<float>(v[0]);
                pre[1][i] = static_cast<float>(v[1]);
            }
            for (uint32_t c = 0; c < 2; c++) {
                state.hf_z[c][0] = h0[c];
                state.hf_z[c][1] = h1[c];
                state.lf_z[c][0] = z0[c];
                state.lf_z[c][1] = z1[c];
            }
        } else {
            const float gain = static_cast<float>(cc.room_gain);
            for (uint32_t c = 0; c < 2; c++)
                for (uint32_t i = 0; i < count; i++)
                    pre[c][i] = gain * dry[c][i];
        }
        if (state.pre_at < reverb_block) // repeated behind the end, so that a block is read in one piece
            for (uint32_t c = 0; c < 2; c++)
                std::memcpy(pre[c] + state.pre_size, pre[c], std::min(count, reverb_block - state.pre_at) * sizeof(float));
        const auto delayed = [&](const uint32_t c, const uint32_t back) { return state.pre[c].data() + ((state.pre_at - back) & (state.pre_size - 1)); };

        if (cc.early_on)
            for (uint32_t c = 0; c < 2; c++) {
                const float *t[reverb_early_taps];
                for (uint32_t k = 0; k < reverb_early_taps; k++)
                    t[k] = delayed(c, cc.early_delay[c][k]);
                const float *const g = cc.early_gain[c];
                float *__restrict e = early[c];
                for (uint32_t i = 0; i < count; i++)
                    e[i] = ((g[0] * t[0][i] + g[1] * t[1][i]) + (g[2] * t[2][i] + g[3] * t[3][i])) + ((g[4] * t[4][i] + g[5] * t[5][i]) + (g[6] * t[6][i] + g[7] * t[7][i]));
            }
        else
            std::memset(early, 0, sizeof(early));

        const auto scatter = [&](const uint32_t c, const uint32_t which, float *v) {
            detail::reverb_scatter(state.scatter_memory.data() + static_cast<size_t>(c * 4 + which) * ReverbState::scatter_stride, reverb_scatter_table[c][which], state.scatter_at[c][which], cc.scatter, v, count);
        };
        for (uint32_t c = 0; c < 2; c++) {
            std::memcpy(late[c], delayed(c, cc.late_delay), count * sizeof(float));
            scatter(c, 0, late[c]);
            scatter(c, 1, late[c]);
        }
        detail::reverb_network(state, late[0], late[1], network[0], network[1], count);
        float loudest = 0.0f;
        for (uint32_t c = 0; c < 2; c++) {
            const float *const o = network[c];
            float *const v = late[c];
            const float g = cc.tone_gain, b = cc.tone_b * g;
            v[0] = g * o[0] - b * state.tone_z[c];
            for (uint32_t i = 1; i < count; i++)
                v[i] = g * o[i] - b * o[i - 1];
            state.tone_z[c] = o[count - 1];
            scatter(c, 2, v);
            scatter(c, 3, v);
        }

        float *const y = out + static_cast<size_t>(done) * 2;
        for (uint32_t c = 0; c < 2; c++)
            for (uint32_t i = 0; i < count; i++)
                dry[c][i] = std::clamp(cc.dry_gain * dry[c][i] + early[c][i] + late[c][i], -1.0f, 1.0f);
        const float *const second = mono ? dry[0] : dry[1];
        for (uint32_t i = 0; i < count; i++) {
            y[i * 2] = dry[0][i];
            y[i * 2 + 1] = second[i];
        }

        if (sounding == 0) {
            for (uint32_t c = 0; c < 2; c++)
                for (uint32_t i = 0; i < count; i++)
                    loudest = std::max(loudest, std::max(std::fabs(dry[c][i]), std::fabs(network[c][i])));
            state.quiet_frames = loudest < 1e-7f ? state.quiet_frames + count : 0;
        }
        state.pre_at = (state.pre_at + count) & (state.pre_size - 1);
        state.clock += count;
        done += count;
    }
    // the longest way through the delays is shorter than this: nothing is left to come
    if (state.quiet_frames > state.pre_size + 2 * (ReverbState::ring_mask + 1))
        state.clear();
}

} // namespace ngs::dsp
