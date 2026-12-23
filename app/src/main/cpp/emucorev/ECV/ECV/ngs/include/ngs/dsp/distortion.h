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

// Host-independent distortion kernel for the NGS distortion module.
//
// PROVISIONAL: the original transfer function is not recovered. The parameter names
// (A, B, clip, gate, wet gain, dry gain) are mapped to a generic gated hard clipper:
//   g(x) = 0 if |x| <= gate else x                  (noise gate, applied to the wet path only)
//   u    = A * g(x) + B                             (pre-gain A, static bias B)
//   wet  = clamp(u, -|clip|, +|clip|) - clamp(B, -|clip|, +|clip|)   (hard clip, bias response removed)
//   out  = clamp(wet * wetGain + x * dryGain, -1, 1)
// The module is stateless.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace ngs::dsp {

struct DistortionParams {
    float a = 1.0f;
    float b = 0.0f;
    float clip = 1.0f;
    float gate = 0.0f;
    float wet_gain = 1.0f;
    float dry_gain = 0.0f;
};

inline float distortion_finite_or(const float v, const float fallback, const float limit) {
    return std::isfinite(v) ? std::clamp(v, -limit, limit) : fallback;
}

// Replaces non-finite values by neutral ones and bounds the rest.
inline DistortionParams distortion_sanitise(const DistortionParams &p) {
    DistortionParams r;
    r.a = distortion_finite_or(p.a, 1.0f, 1.0e4f);
    r.b = distortion_finite_or(p.b, 0.0f, 1.0e4f);
    r.clip = std::fabs(distortion_finite_or(p.clip, 1.0f, 1.0e4f));
    r.gate = std::fabs(distortion_finite_or(p.gate, 0.0f, 1.0e4f));
    r.wet_gain = distortion_finite_or(p.wet_gain, 0.0f, 1.0e4f);
    r.dry_gain = distortion_finite_or(p.dry_gain, 0.0f, 1.0e4f);
    return r;
}

// Wet-path transfer curve (before the wet/dry gains). `p` must be sanitised.
inline double distortion_shape(const double x, const DistortionParams &p) {
    const double clip = p.clip;
    const double g = std::fabs(x) <= static_cast<double>(p.gate) ? 0.0 : x;
    const double u = static_cast<double>(p.a) * g + static_cast<double>(p.b);
    return std::clamp(u, -clip, clip) - std::clamp(static_cast<double>(p.b), -clip, clip);
}

// Interleaved stereo frames; `in` may alias `out`. channels == 1 processes only the
// left channel and duplicates it (mono rack voices carry duplicated data).
// Two samples at once: what is written with these pairs contracts like distortion_shape does on doubles.
inline void distortion_process(const DistortionParams &raw, const uint32_t channels, const float *in, float *out, const uint32_t frames) {
    typedef double Pair __attribute__((vector_size(16)));
    typedef float Frame __attribute__((vector_size(8)));
    const DistortionParams p = distortion_sanitise(raw);
    const auto both = [](const double v) { return Pair{ v, v }; };
    const auto clamp = [](const Pair v, const Pair low, const Pair high) {
        const Pair not_low = v < low ? low : v;
        return high < v ? high : not_low;
    };
    const Pair zero{}, one = both(1.0), largest = both(std::numeric_limits<float>::max());
    const Pair a = both(p.a), b = both(p.b), clip = both(p.clip), gate = both(p.gate), wet = both(p.wet_gain), dry = both(p.dry_gain);
    const Pair bias = both(std::clamp<double>(p.b, -static_cast<double>(p.clip), p.clip));
    const auto process = [&](const Frame samples) {
        const Pair given = __builtin_convertvector(samples, Pair), size = given < zero ? -given : given;
        const Pair x = size <= largest ? given : zero; // finite
        const Pair g = size <= gate ? zero : x;
        const Pair u = a * g + b;
        const Pair shaped = clamp(u, -clip, clip) - bias;
        const Pair y = shaped * wet + x * dry;
        return __builtin_convertvector(clamp(y, -one, one), Frame);
    };
    if (channels == 1) {
        for (uint32_t i = 0; i < frames; i += 2) {
            const uint32_t next = std::min(i + 1, frames - 1);
            const Frame res = process(Frame{ in[i * 2], in[next * 2] });
            out[i * 2] = out[i * 2 + 1] = res[0];
            out[next * 2] = out[next * 2 + 1] = res[i == next ? 0 : 1];
        }
        return;
    }
    for (uint32_t i = 0; i < frames; i++) {
        Frame frame;
        std::memcpy(&frame, in + i * 2, sizeof(frame));
        const Frame res = process(frame);
        std::memcpy(out + i * 2, &res, sizeof(res));
    }
}

} // namespace ngs::dsp
