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

// Host-independent I3DL2-style reverb kernel for the NGS reverb module.
//
// PROVISIONAL: the original reverb is not recovered. SceNgsReverbParams follows the
// I3DL2 / EAX parameter set, so the fields are mapped with documented formulas to a
// generic early-reflection + Freeverb-style late network. Assumed units (not proven):
// room, roomHF, roomLF, reflections, reverb, dryMB in millibels (gain = 10^(mB/2000)),
// decayTime / reflectionsDelay / reverbDelay in seconds, diffusion / density in percent,
// HFReference / LFReference in Hz.
//
// Signal flow, per sample (mono sum m = (L + R) / 2):
//   w  = roomGain * ( lowGain * LP(m, LFRef) + mid + hfGain * (m - LP(m, HFRef)) )
//        with mid = m - LP(m, LFRef) - (m - LP(m, HFRef)); lowGain = 10^(roomLF/2000),
//        hfGain = 10^(roomHF/2000)                      (two-band room filter)
//   early_c = reflGain * sum_k g_k * w[n - (reflectionsDelay + t_k * earlyScalar) * fs]
//        (6 taps from the table selected by eEarlyReflectionPattern[c]; t_k, g_k PROVISIONAL)
//   late_c  = AP4_c( sum_i COMB_i,c( w[n - (reflectionsDelay + reverbDelay) * fs] ) / nComb )
//        8 Freeverb comb lengths scaled to the sample rate, stereo spread 23 samples on the
//        right channel, nComb = 4 + round(4 * density / 100) active combs (PROVISIONAL),
//        allpass feedback 0.7 * diffusion / 100.
//        Each comb has loop gain g = 10^(-3 L / (fs * decayTime)) at DC (so the reverb tail
//        decays 60 dB in decayTime) and a first-order damping filter with gain
//        gHF = 10^(-3 L / (fs * decayTime * decayHFRatio)) at Nyquist (PROVISIONAL: the
//        HF decay is referenced to Nyquist, not to HFReference).
//   out_c = clamp( dryGain * in_c + early_c + reverbGain * late_c, -1, 1 )
// The state is kept per voice across buffers and cleared on key-on.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace ngs::dsp {

inline constexpr uint32_t reverb_max_combs = 8;
inline constexpr uint32_t reverb_allpasses = 4;
inline constexpr uint32_t reverb_early_taps = 6;
inline constexpr uint32_t reverb_patterns = 6;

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
    float early_scalar = 1.0f;
    float lf_reference = 250.0f;
    float room_lf_mb = 0.0f;
    float dry_mb = 0.0f;
};

// PROVISIONAL early reflection taps: {time in ms, gain}. Left/right tables of three rooms.
inline constexpr float reverb_early_table[reverb_patterns][reverb_early_taps][2] = {
    { { 5.0f, 0.70f }, { 11.0f, 0.55f }, { 17.0f, 0.45f }, { 23.0f, 0.36f }, { 31.0f, 0.28f }, { 41.0f, 0.20f } },
    { { 7.0f, 0.68f }, { 13.0f, 0.52f }, { 19.0f, 0.43f }, { 29.0f, 0.34f }, { 37.0f, 0.26f }, { 43.0f, 0.19f } },
    { { 9.0f, 0.65f }, { 19.0f, 0.50f }, { 29.0f, 0.40f }, { 41.0f, 0.32f }, { 53.0f, 0.24f }, { 67.0f, 0.17f } },
    { { 11.0f, 0.63f }, { 23.0f, 0.48f }, { 31.0f, 0.38f }, { 47.0f, 0.30f }, { 59.0f, 0.22f }, { 71.0f, 0.16f } },
    { { 13.0f, 0.60f }, { 27.0f, 0.46f }, { 43.0f, 0.37f }, { 59.0f, 0.29f }, { 73.0f, 0.21f }, { 89.0f, 0.15f } },
    { { 17.0f, 0.58f }, { 31.0f, 0.44f }, { 47.0f, 0.35f }, { 61.0f, 0.27f }, { 79.0f, 0.20f }, { 97.0f, 0.14f } },
};

// Freeverb tunings at 44100 Hz.
inline constexpr uint32_t reverb_comb_base[reverb_max_combs] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
inline constexpr uint32_t reverb_allpass_base[reverb_allpasses] = { 556, 441, 341, 225 };
inline constexpr uint32_t reverb_stereo_spread = 23;
inline constexpr double reverb_max_pre_seconds = 0.6; // reflectionsDelay (<= 0.3) + early tap (<= 0.16) / + reverbDelay (<= 0.1)

inline bool reverb_params_bitwise_equal(const ReverbParams &a, const ReverbParams &b) {
    return std::bit_cast<uint32_t>(a.room_mb) == std::bit_cast<uint32_t>(b.room_mb)
        && std::bit_cast<uint32_t>(a.room_hf_mb) == std::bit_cast<uint32_t>(b.room_hf_mb)
        && std::bit_cast<uint32_t>(a.decay_time) == std::bit_cast<uint32_t>(b.decay_time)
        && std::bit_cast<uint32_t>(a.decay_hf_ratio) == std::bit_cast<uint32_t>(b.decay_hf_ratio)
        && std::bit_cast<uint32_t>(a.reflections_mb) == std::bit_cast<uint32_t>(b.reflections_mb)
        && std::bit_cast<uint32_t>(a.reflections_delay) == std::bit_cast<uint32_t>(b.reflections_delay)
        && std::bit_cast<uint32_t>(a.reverb_mb) == std::bit_cast<uint32_t>(b.reverb_mb)
        && std::bit_cast<uint32_t>(a.reverb_delay) == std::bit_cast<uint32_t>(b.reverb_delay)
        && std::bit_cast<uint32_t>(a.diffusion) == std::bit_cast<uint32_t>(b.diffusion)
        && std::bit_cast<uint32_t>(a.density) == std::bit_cast<uint32_t>(b.density)
        && std::bit_cast<uint32_t>(a.hf_reference) == std::bit_cast<uint32_t>(b.hf_reference)
        && a.pattern[0] == b.pattern[0]
        && a.pattern[1] == b.pattern[1]
        && std::bit_cast<uint32_t>(a.early_scalar) == std::bit_cast<uint32_t>(b.early_scalar)
        && std::bit_cast<uint32_t>(a.lf_reference) == std::bit_cast<uint32_t>(b.lf_reference)
        && std::bit_cast<uint32_t>(a.room_lf_mb) == std::bit_cast<uint32_t>(b.room_lf_mb)
        && std::bit_cast<uint32_t>(a.dry_mb) == std::bit_cast<uint32_t>(b.dry_mb);
}

struct ReverbComb {
    std::vector<double> buf;
    uint32_t idx = 0;
    double damp = 0.0;
};

struct ReverbAllpass {
    std::vector<double> buf;
    uint32_t idx = 0;
};

struct ReverbState {
    struct CachedCoeffs {
        ReverbParams raw{};
        double rate = 0.0;
        uint32_t lanes = 0;
        bool valid = false;

        double room_gain = 0.0;
        double low_gain = 0.0;
        double hf_gain = 0.0;
        double refl_gain = 0.0;
        double rev_gain = 0.0;
        double dry_gain = 0.0;
        double lf_a = 0.0;
        double hf_a = 0.0;
        double ap_g = 0.0;
        uint32_t n_comb = 0;
        double comb_b[2][reverb_max_combs]{};
        double comb_p[2][reverb_max_combs]{};
        uint64_t late_delay = 0;
        uint64_t early_delay[2][reverb_early_taps]{};
        double early_gain[2][reverb_early_taps]{};
        uint64_t max_back = 0;
    };

    double rate = 0.0;
    std::vector<double> pre; // power of two, holds the room-filtered mono input
    uint64_t pre_write = 0;
    double lf_lp = 0.0;
    double hf_lp = 0.0;
    ReverbComb comb[2][reverb_max_combs];
    ReverbAllpass allpass[2][reverb_allpasses];
    bool is_silent = true;
    CachedCoeffs coeffs;

    static uint32_t scaled(const uint32_t base, const double rate) {
        return std::max<uint32_t>(1, static_cast<uint32_t>(std::lround(static_cast<double>(base) * rate / 44100.0)));
    }
    uint32_t comb_length(const uint32_t channel, const uint32_t i) const {
        return scaled(reverb_comb_base[i] + (channel ? reverb_stereo_spread : 0), rate);
    }

    // (Re)allocates for `new_rate` and clears everything.
    void init(const double new_rate) {
        rate = new_rate;
        uint64_t cap = 16;
        const uint64_t need = static_cast<uint64_t>(std::ceil(reverb_max_pre_seconds * rate)) + 2;
        while (cap < need)
            cap <<= 1;
        pre.assign(cap, 0.0);
        for (uint32_t c = 0; c < 2; c++) {
            for (uint32_t i = 0; i < reverb_max_combs; i++)
                comb[c][i].buf.assign(comb_length(c, i), 0.0);
            for (uint32_t i = 0; i < reverb_allpasses; i++)
                allpass[c][i].buf.assign(scaled(reverb_allpass_base[i] + (c ? reverb_stereo_spread : 0), rate), 0.0);
        }
        coeffs.valid = false;
        is_silent = false;
        reset();
    }

    void reset() {
        if (is_silent && pre_write == 0)
            return;
        std::fill(pre.begin(), pre.end(), 0.0);
        pre_write = 0;
        lf_lp = hf_lp = 0.0;
        for (auto &ch : comb)
            for (auto &c : ch) {
                std::fill(c.buf.begin(), c.buf.end(), 0.0);
                c.idx = 0;
                c.damp = 0.0;
            }
        for (auto &ch : allpass)
            for (auto &a : ch) {
                std::fill(a.buf.begin(), a.buf.end(), 0.0);
                a.idx = 0;
            }
        is_silent = true;
    }
};

inline float reverb_finite_or(const float v, const float fallback, const float lo, const float hi) {
    return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
}

inline ReverbParams reverb_sanitise(const ReverbParams &p) {
    const ReverbParams d;
    ReverbParams r;
    r.room_mb = reverb_finite_or(p.room_mb, d.room_mb, -10000.0f, 2000.0f);
    r.room_hf_mb = reverb_finite_or(p.room_hf_mb, d.room_hf_mb, -10000.0f, 2000.0f);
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
    r.room_lf_mb = reverb_finite_or(p.room_lf_mb, d.room_lf_mb, -10000.0f, 2000.0f);
    r.dry_mb = reverb_finite_or(p.dry_mb, d.dry_mb, -10000.0f, 2000.0f);
    r.early_scalar = reverb_finite_or(p.early_scalar, d.early_scalar, 0.0f, 2.0f);
    for (uint32_t c = 0; c < 2; c++)
        r.pattern[c] = p.pattern[c] < reverb_patterns ? p.pattern[c] : c;
    return r;
}

inline double reverb_mb_to_gain(const double mb) {
    return std::pow(10.0, mb / 2000.0);
}

inline uint32_t reverb_active_combs(const double density) {
    return 4 + static_cast<uint32_t>(std::lround(4.0 * density / 100.0));
}

#if defined(__aarch64__) && defined(__ARM_NEON)
#define EMUCOREV_REVERB_STEREO_NEON 1

namespace detail {

// Two doubles (the two channels of a stereo reverb) processed with the same operations: one NEON register. Every
// expression written with these operators contracts into fused multiply-adds exactly as the same expression on plain
// doubles does, which keeps the stereo loop below bit-identical to the scalar loop (and the device test
// NgsReverbParity checks that against the loop as it was before).
using V2 = float64x2_t;
inline V2 v2_make(const double a, const double b) { return V2{ a, b }; }
inline double v2_lane0(const V2 v) { return vgetq_lane_f64(v, 0); }
inline double v2_lane1(const V2 v) { return vgetq_lane_f64(v, 1); }

// Block kernels of the stereo reverb. A block is a run of frames in which no delay line wraps, so every line is a plain
// array walked with the frame index. Within a block each stage runs over all of its frames before the next one starts;
// the result of every frame is the one the frame-by-frame loop gives, because a stage only reads what earlier stages
// of the same frame produced and its own line (a line is read and rewritten at the same slot, at most once per block).
inline constexpr uint32_t reverb_block_frames = 256;

// `K` comb lines (both channels) advance together: the K damping filters are independent chains, which hides their
// latency. `sum` accumulates the comb outputs in the order of the lines (first == true starts the sum).
template <uint32_t K, bool first>
inline void reverb_comb_pass(const double *late_in, V2 *sum, double *const *l, double *const *r, const V2 *vb, const V2 *vp, V2 *vdamp, const uint32_t count) {
    double *__restrict lp[K];
    double *__restrict rp[K];
    V2 b[K], p[K], d[K];
    for (uint32_t j = 0; j < K; j++) {
        lp[j] = l[j];
        rp[j] = r[j];
        b[j] = vb[j];
        p[j] = vp[j];
        d[j] = vdamp[j];
    }
    for (uint32_t n = 0; n < count; n++) {
        const V2 vlate_in = v2_make(late_in[n], late_in[n]);
        V2 acc = first ? v2_make(0.0, 0.0) : sum[n];
        for (uint32_t j = 0; j < K; j++) {
            const V2 y = v2_make(lp[j][n], rp[j][n]);
            d[j] = b[j] * y + p[j] * d[j];
            const V2 stored = vlate_in + d[j];
            lp[j][n] = v2_lane0(stored);
            rp[j][n] = v2_lane1(stored);
            acc += y;
        }
        sum[n] = acc;
    }
    for (uint32_t j = 0; j < K; j++)
        vdamp[j] = d[j];
}

} // namespace detail
#endif // EMUCOREV_REVERB_STEREO_NEON

// Interleaved stereo frames; `in` may alias `out`. channels == 1 runs the left channel
// only and duplicates it.
inline void reverb_process(ReverbState &state, const ReverbParams &raw, const double rate, const uint32_t channels, const float *in, float *out, const uint32_t frames) {
    if (state.rate != rate || state.pre.empty())
        state.init(rate);
    const uint32_t lanes = channels == 1 ? 1 : 2;
    if (state.is_silent) {
        uint32_t bits = 0;
        const uint32_t total = frames * 2;
        for (uint32_t i = 0; i < total; ++i) {
            uint32_t u;
            std::memcpy(&u, &in[i], sizeof(u));
            bits |= u;
        }
        if (bits == 0) {
            std::memset(out, 0, static_cast<size_t>(total) * sizeof(float));
            return;
        }
        state.is_silent = false;
    }

    ReverbState::CachedCoeffs &cc = state.coeffs;
    if (!cc.valid || cc.rate != rate || cc.lanes != lanes || !reverb_params_bitwise_equal(cc.raw, raw)) {
        const ReverbParams p = reverb_sanitise(raw);
        constexpr double two_pi = 6.283185307179586476925286766559;

        cc.room_gain = reverb_mb_to_gain(p.room_mb);
        cc.low_gain = reverb_mb_to_gain(p.room_lf_mb);
        cc.hf_gain = reverb_mb_to_gain(p.room_hf_mb);
        cc.refl_gain = reverb_mb_to_gain(p.reflections_mb);
        cc.rev_gain = reverb_mb_to_gain(p.reverb_mb);
        cc.dry_gain = reverb_mb_to_gain(p.dry_mb);
        cc.lf_a = std::exp(-two_pi * std::min<double>(p.lf_reference, 0.45 * rate) / rate);
        cc.hf_a = std::exp(-two_pi * std::min<double>(p.hf_reference, 0.45 * rate) / rate);
        cc.ap_g = 0.7 * static_cast<double>(p.diffusion) / 100.0;
        cc.n_comb = reverb_active_combs(p.density);

        for (uint32_t c = 0; c < lanes; c++) {
            for (uint32_t i = 0; i < cc.n_comb; i++) {
                const double len = static_cast<double>(state.comb[c][i].buf.size());
                const double g = std::pow(10.0, -3.0 * len / (rate * p.decay_time));
                const double g_hf = std::pow(10.0, -3.0 * len / (rate * p.decay_time * p.decay_hf_ratio));
                const double pole = (g - g_hf) / (g + g_hf);
                cc.comb_p[c][i] = pole;
                cc.comb_b[c][i] = g * (1.0 - pole);
            }
        }

        const auto delay_samples = [&](const double seconds) {
            return static_cast<uint64_t>(std::min<double>(std::lround(seconds * rate), static_cast<double>(state.pre.size() - 2)));
        };
        cc.late_delay = delay_samples(static_cast<double>(p.reflections_delay) + static_cast<double>(p.reverb_delay));
        uint64_t max_back = cc.late_delay;
        for (uint32_t c = 0; c < lanes; c++) {
            for (uint32_t k = 0; k < reverb_early_taps; k++) {
                const double t = static_cast<double>(p.reflections_delay)
                    + static_cast<double>(reverb_early_table[p.pattern[c]][k][0]) * 0.001 * static_cast<double>(p.early_scalar);
                cc.early_delay[c][k] = delay_samples(t);
                cc.early_gain[c][k] = static_cast<double>(reverb_early_table[p.pattern[c]][k][1]) * cc.refl_gain;
                max_back = std::max(max_back, cc.early_delay[c][k]);
            }
        }
        cc.max_back = max_back;
        cc.raw = raw;
        cc.rate = rate;
        cc.lanes = lanes;
        cc.valid = true;
    }

    const double room_gain = cc.room_gain;
    const double low_gain = cc.low_gain;
    const double hf_gain = cc.hf_gain;
    const double rev_gain = cc.rev_gain;
    const double dry_gain = cc.dry_gain;
    const double lf_a = cc.lf_a;
    const double hf_a = cc.hf_a;
    const double ap_g = cc.ap_g;
    const uint32_t n_comb = cc.n_comb;
    const auto &comb_b = cc.comb_b;
    const auto &comb_p = cc.comb_p;
    const uint64_t pre_mask = state.pre.size() - 1;
    const uint64_t late_delay = cc.late_delay;
    const auto &early_delay = cc.early_delay;
    const auto &early_gain = cc.early_gain;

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

#if defined(EMUCOREV_REVERB_STEREO_NEON)
    if (lanes == 2) {
        // Both channels at once: lane 0 is the left channel, lane 1 the right one. Same operations in the same order as
        // the scalar loop below, so the result is bit-identical to it.
        using detail::V2;
        using detail::v2_make;
        V2 vb[reverb_max_combs], vp[reverb_max_combs], vdamp[reverb_max_combs];
        double *cbuf[2][reverb_max_combs];
        uint32_t csize[2][reverb_max_combs], cidx[2][reverb_max_combs];
        for (uint32_t k = 0; k < n_comb; k++) {
            vb[k] = v2_make(comb_run[0][k].b, comb_run[1][k].b);
            vp[k] = v2_make(comb_run[0][k].p, comb_run[1][k].p);
            vdamp[k] = v2_make(comb_run[0][k].damp, comb_run[1][k].damp);
            for (uint32_t c = 0; c < 2; c++) {
                cbuf[c][k] = comb_run[c][k].buf;
                csize[c][k] = comb_run[c][k].size;
                cidx[c][k] = comb_run[c][k].idx;
            }
        }
        double *abuf[2][reverb_allpasses];
        uint32_t asize[2][reverb_allpasses], aidx[2][reverb_allpasses];
        for (uint32_t k = 0; k < reverb_allpasses; k++) {
            for (uint32_t c = 0; c < 2; c++) {
                abuf[c][k] = allpass_run[c][k].buf;
                asize[c][k] = allpass_run[c][k].size;
                aidx[c][k] = allpass_run[c][k].idx;
            }
        }
        V2 vearly_gain[reverb_early_taps];
        for (uint32_t k = 0; k < reverb_early_taps; k++)
            vearly_gain[k] = v2_make(early_gain[0][k], early_gain[1][k]);
        const V2 vdry = v2_make(dry_gain, dry_gain);
        const V2 vrev = v2_make(rev_gain, rev_gain);
        const V2 vap_g = v2_make(ap_g, ap_g);
        const V2 vn_comb = v2_make(static_cast<double>(n_comb), static_cast<double>(n_comb));

        uint32_t done = 0; // frames handled by the block path; the frame-by-frame loop below takes the rest
        const uint64_t max_back = cc.max_back;
        // Every tap of a block is read after the whole block has been written into the room-filtered line; that is the same
        // data as frame by frame as long as the line is longer than the longest tap plus the block.
        if (max_back + detail::reverb_block_frames <= pre_mask + 1) {
            using detail::reverb_block_frames;
            V2 xs[reverb_block_frames], early[reverb_block_frames], sum[reverb_block_frames], late[reverb_block_frames];
            while (done < frames) {
                uint32_t len = std::min<uint32_t>(frames - done, reverb_block_frames);
                for (uint32_t k = 0; k < n_comb; k++)
                    for (uint32_t c = 0; c < 2; c++)
                        len = std::min(len, csize[c][k] - cidx[c][k]);
                for (uint32_t k = 0; k < reverb_allpasses; k++)
                    for (uint32_t c = 0; c < 2; c++)
                        len = std::min(len, asize[c][k] - aidx[c][k]);
                // frame n of the block reads tap t at pre[(pre_write + n - back) & mask]: a contiguous run up to the wrap
                const auto tap_base = [&](const uint64_t back) {
                    const uint64_t first = (pre_write - back) & pre_mask;
                    len = std::min<uint64_t>(len, pre_mask + 1 - first);
                    return pre + first;
                };
                const double *const late_tap = tap_base(late_delay);
                const double *early_tap[2][reverb_early_taps];
                for (uint32_t c = 0; c < 2; c++)
                    for (uint32_t k = 0; k < reverb_early_taps; k++)
                        early_tap[c][k] = tap_base(early_delay[c][k]);

                // room filter and write into the line
                for (uint32_t n = 0; n < len; n++) {
                    const uint32_t i = done + n;
                    const double x0 = std::isfinite(in[i * 2]) ? static_cast<double>(in[i * 2]) : 0.0;
                    const double x1 = std::isfinite(in[i * 2 + 1]) ? static_cast<double>(in[i * 2 + 1]) : 0.0;
                    xs[n] = v2_make(x0, x1);
                    const double mono = 0.5 * (x0 + x1);

                    lf_lp = (1.0 - lf_a) * mono + lf_a * lf_lp;
                    hf_lp = (1.0 - hf_a) * mono + hf_a * hf_lp;
                    const double low = lf_lp;
                    const double high = mono - hf_lp;
                    const double mid = mono - low - high;
                    const double w = room_gain * (low_gain * low + mid + hf_gain * high);
                    pre[(pre_write + n) & pre_mask] = w;
                }
                pre_write += len;

                for (uint32_t n = 0; n < len; n++) {
                    V2 e = v2_make(0.0, 0.0);
                    for (uint32_t k = 0; k < reverb_early_taps; k++)
                        e += vearly_gain[k] * v2_make(early_tap[0][k][n], early_tap[1][k][n]);
                    early[n] = e;
                }

                // late reverb: the combs in groups of up to four lines
                uint32_t k = 0;
                while (k < n_comb) {
                    const uint32_t group = std::min<uint32_t>(4, n_comb - k);
                    double *l[4], *r[4];
                    for (uint32_t j = 0; j < group; j++) {
                        l[j] = cbuf[0][k + j] + cidx[0][k + j];
                        r[j] = cbuf[1][k + j] + cidx[1][k + j];
                    }
                    const V2 *gb = vb + k, *gp = vp + k;
                    V2 *gd = vdamp + k;
                    if (k == 0) {
                        switch (group) {
                        case 4: detail::reverb_comb_pass<4, true>(late_tap, sum, l, r, gb, gp, gd, len); break;
                        case 3: detail::reverb_comb_pass<3, true>(late_tap, sum, l, r, gb, gp, gd, len); break;
                        case 2: detail::reverb_comb_pass<2, true>(late_tap, sum, l, r, gb, gp, gd, len); break;
                        default: detail::reverb_comb_pass<1, true>(late_tap, sum, l, r, gb, gp, gd, len); break;
                        }
                    } else {
                        switch (group) {
                        case 4: detail::reverb_comb_pass<4, false>(late_tap, sum, l, r, gb, gp, gd, len); break;
                        case 3: detail::reverb_comb_pass<3, false>(late_tap, sum, l, r, gb, gp, gd, len); break;
                        case 2: detail::reverb_comb_pass<2, false>(late_tap, sum, l, r, gb, gp, gd, len); break;
                        default: detail::reverb_comb_pass<1, false>(late_tap, sum, l, r, gb, gp, gd, len); break;
                        }
                    }
                    k += group;
                }
                for (uint32_t n = 0; n < len; n++)
                    late[n] = sum[n] / vn_comb;

                for (uint32_t a = 0; a < reverb_allpasses; a++) {
                    double *__restrict l = abuf[0][a] + aidx[0][a];
                    double *__restrict r = abuf[1][a] + aidx[1][a];
                    for (uint32_t n = 0; n < len; n++) {
                        const V2 buffered = v2_make(l[n], r[n]);
                        const V2 input = late[n];
                        late[n] = -input + buffered;
                        const V2 stored = input + buffered * vap_g;
                        l[n] = detail::v2_lane0(stored);
                        r[n] = detail::v2_lane1(stored);
                    }
                }

                for (uint32_t n = 0; n < len; n++) {
                    const V2 mixed = vdry * xs[n] + early[n] + vrev * late[n];
                    out[(done + n) * 2] = static_cast<float>(std::clamp(detail::v2_lane0(mixed), -1.0, 1.0));
                    out[(done + n) * 2 + 1] = static_cast<float>(std::clamp(detail::v2_lane1(mixed), -1.0, 1.0));
                }

                // every line moved `len` slots and none passed its end
                for (uint32_t kk = 0; kk < n_comb; kk++)
                    for (uint32_t c = 0; c < 2; c++) {
                        cidx[c][kk] += len;
                        if (cidx[c][kk] == csize[c][kk])
                            cidx[c][kk] = 0;
                    }
                for (uint32_t kk = 0; kk < reverb_allpasses; kk++)
                    for (uint32_t c = 0; c < 2; c++) {
                        aidx[c][kk] += len;
                        if (aidx[c][kk] == asize[c][kk])
                            aidx[c][kk] = 0;
                    }
                done += len;
            }
        }

        for (uint32_t i = done; i < frames; i++) {
            const double x0 = std::isfinite(in[i * 2]) ? static_cast<double>(in[i * 2]) : 0.0;
            const double x1 = std::isfinite(in[i * 2 + 1]) ? static_cast<double>(in[i * 2 + 1]) : 0.0;
            const double mono = 0.5 * (x0 + x1);

            lf_lp = (1.0 - lf_a) * mono + lf_a * lf_lp;
            hf_lp = (1.0 - hf_a) * mono + hf_a * hf_lp;
            const double low = lf_lp;
            const double high = mono - hf_lp;
            const double mid = mono - low - high;
            const double w = room_gain * (low_gain * low + mid + hf_gain * high);

            pre[pre_write & pre_mask] = w;
            pre_write++;
            const uint64_t newest = pre_write - 1;
            const double late_in = pre[(newest - late_delay) & pre_mask];
            const V2 vlate_in = v2_make(late_in, late_in);

            V2 early = v2_make(0.0, 0.0);
            for (uint32_t k = 0; k < reverb_early_taps; k++)
                early += vearly_gain[k] * v2_make(pre[(newest - early_delay[0][k]) & pre_mask], pre[(newest - early_delay[1][k]) & pre_mask]);

            V2 sum = v2_make(0.0, 0.0);
            for (uint32_t k = 0; k < n_comb; k++) {
                double *const l = cbuf[0][k] + cidx[0][k];
                double *const r = cbuf[1][k] + cidx[1][k];
                const V2 y = v2_make(*l, *r);
                vdamp[k] = vb[k] * y + vp[k] * vdamp[k];
                const V2 stored = vlate_in + vdamp[k];
                *l = detail::v2_lane0(stored);
                *r = detail::v2_lane1(stored);
                cidx[0][k] = cidx[0][k] + 1 == csize[0][k] ? 0 : cidx[0][k] + 1;
                cidx[1][k] = cidx[1][k] + 1 == csize[1][k] ? 0 : cidx[1][k] + 1;
                sum += y;
            }
            V2 late = sum / vn_comb;
            for (uint32_t k = 0; k < reverb_allpasses; k++) {
                double *const l = abuf[0][k] + aidx[0][k];
                double *const r = abuf[1][k] + aidx[1][k];
                const V2 buffered = v2_make(*l, *r);
                const V2 input = late;
                late = -input + buffered;
                const V2 stored = input + buffered * vap_g;
                *l = detail::v2_lane0(stored);
                *r = detail::v2_lane1(stored);
                aidx[0][k] = aidx[0][k] + 1 == asize[0][k] ? 0 : aidx[0][k] + 1;
                aidx[1][k] = aidx[1][k] + 1 == asize[1][k] ? 0 : aidx[1][k] + 1;
            }
            const V2 mixed = vdry * v2_make(x0, x1) + early + vrev * late;
            out[i * 2] = static_cast<float>(std::clamp(detail::v2_lane0(mixed), -1.0, 1.0));
            out[i * 2 + 1] = static_cast<float>(std::clamp(detail::v2_lane1(mixed), -1.0, 1.0));
        }

        for (uint32_t k = 0; k < n_comb; k++) {
            comb_run[0][k].damp = detail::v2_lane0(vdamp[k]);
            comb_run[1][k].damp = detail::v2_lane1(vdamp[k]);
            for (uint32_t c = 0; c < 2; c++)
                comb_run[c][k].idx = cidx[c][k];
        }
        for (uint32_t k = 0; k < reverb_allpasses; k++)
            for (uint32_t c = 0; c < 2; c++)
                allpass_run[c][k].idx = aidx[c][k];
    } else
#endif
    {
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

} // namespace ngs::dsp
