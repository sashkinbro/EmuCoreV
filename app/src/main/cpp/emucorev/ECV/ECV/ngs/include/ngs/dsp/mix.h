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

// Host-independent mixing kernels. All buffers are interleaved stereo float
// (L,R per frame), the internal NGS format. Every accumulation is hard-clamped
// to [-1, 1], which is what the pipeline already does when a patch delivers
// into a voice input (VoiceInputManager::receive).

#include <algorithm>
#include <cmath>
#include <cstdint>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace ngs::dsp {

// dest += src routed through a 2x2 volume matrix:
//   dest.L += src.L * m[0][0] + src.R * m[1][0]
//   dest.R += src.L * m[0][1] + src.R * m[1][1]
// (matrix[source channel][destination channel], as in SceNgsVolumeMatrix.)
// Operation order is kept identical to the historical inline loop in
// VoiceInputManager::receive so results stay bit-exact.
inline void accumulate_matrix(float *dest, const float *src, const float (&m)[2][2], const uint32_t frames) {
    if (m[0][1] == 0.0f && m[1][0] == 0.0f) {
        // Each channel only feeds itself (the default patch, per-channel gains): the cross terms are +-0 for finite samples and
        // do not change the sum (only the sign of an exact zero), so they are left out and the loop is a plain per-sample one.
        const float gain_left = m[0][0];
        const float gain_right = m[1][1];
        uint32_t k = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
        const float gains_arr[4] = { gain_left, gain_right, gain_left, gain_right };
        const float32x4_t vg = vld1q_f32(gains_arr);
        const float32x4_t v_min = vdupq_n_f32(-1.0f);
        const float32x4_t v_max = vdupq_n_f32(1.0f);
        for (; k + 2 <= frames; k += 2) {
            const float32x4_t d = vld1q_f32(dest + k * 2);
            const float32x4_t s = vld1q_f32(src + k * 2);
            const float32x4_t sum = vaddq_f32(d, vmulq_f32(s, vg));
            vst1q_f32(dest + k * 2, vminq_f32(vmaxq_f32(sum, v_min), v_max));
        }
#endif
        for (; k < frames; k++) {
            dest[k * 2] = std::clamp(dest[k * 2] + src[k * 2] * gain_left, -1.0f, 1.0f);
            dest[k * 2 + 1] = std::clamp(dest[k * 2 + 1] + src[k * 2 + 1] * gain_right, -1.0f, 1.0f);
        }
        return;
    }
    uint32_t k = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
    const float32x4_t vm00 = vdupq_n_f32(m[0][0]);
    const float32x4_t vm10 = vdupq_n_f32(m[1][0]);
    const float32x4_t vm01 = vdupq_n_f32(m[0][1]);
    const float32x4_t vm11 = vdupq_n_f32(m[1][1]);
    const float32x4_t v_min = vdupq_n_f32(-1.0f);
    const float32x4_t v_max = vdupq_n_f32(1.0f);
    for (; k + 4 <= frames; k += 4) {
        const float32x4x2_t d = vld2q_f32(dest + k * 2);
        const float32x4x2_t s = vld2q_f32(src + k * 2);
        const float32x4_t sum_l = vaddq_f32(vaddq_f32(d.val[0], vmulq_f32(s.val[0], vm00)), vmulq_f32(s.val[1], vm10));
        const float32x4_t sum_r = vaddq_f32(vaddq_f32(d.val[1], vmulq_f32(s.val[0], vm01)), vmulq_f32(s.val[1], vm11));
        float32x4x2_t res;
        res.val[0] = vminq_f32(vmaxq_f32(sum_l, v_min), v_max);
        res.val[1] = vminq_f32(vmaxq_f32(sum_r, v_min), v_max);
        vst2q_f32(dest + k * 2, res);
    }
#endif
    for (; k < frames; k++) {
        dest[k * 2] = std::clamp(dest[k * 2] + src[k * 2] * m[0][0] + src[k * 2 + 1] * m[1][0], -1.0f, 1.0f);
        dest[k * 2 + 1] = std::clamp(dest[k * 2 + 1] + src[k * 2] * m[0][1] + src[k * 2 + 1] * m[1][1], -1.0f, 1.0f);
    }
}

// Guards the mixer against garbage gains read from guest memory.
inline float sanitise_gain(const float gain) {
    return std::isfinite(gain) ? gain : 0.0f;
}

// out = clamp(a * gain_a + b * gain_b). Either input may be null (treated as
// silence). `out` may alias `a` or `b`.
inline void mix_two_ports(const float *a, const float gain_a, const float *b, const float gain_b, float *out, const uint32_t frames) {
    const uint32_t samples = frames * 2;
    uint32_t i = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
    const float32x4_t v_min = vdupq_n_f32(-1.0f);
    const float32x4_t v_max = vdupq_n_f32(1.0f);
    if (a && b) {
        const float32x4_t vga = vdupq_n_f32(gain_a);
        const float32x4_t vgb = vdupq_n_f32(gain_b);
        for (; i + 4 <= samples; i += 4) {
            const float32x4_t va = vmulq_f32(vld1q_f32(a + i), vga);
            const float32x4_t vb = vmulq_f32(vld1q_f32(b + i), vgb);
            const float32x4_t sum = vaddq_f32(va, vb);
            vst1q_f32(out + i, vminq_f32(vmaxq_f32(sum, v_min), v_max));
        }
    } else if (a || b) {
        const float *src = a ? a : b;
        const float32x4_t vg = vdupq_n_f32(a ? gain_a : gain_b);
        for (; i + 4 <= samples; i += 4) {
            const float32x4_t vs = vmulq_f32(vld1q_f32(src + i), vg);
            vst1q_f32(out + i, vminq_f32(vmaxq_f32(vs, v_min), v_max));
        }
    } else {
        std::fill_n(out, samples, 0.0f);
        return;
    }
#endif
    for (; i < samples; i++) {
        const float va = a ? a[i] * gain_a : 0.0f;
        const float vb = b ? b[i] * gain_b : 0.0f;
        out[i] = std::clamp(va + vb, -1.0f, 1.0f);
    }
}

} // namespace ngs::dsp
