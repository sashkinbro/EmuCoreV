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

#include <algorithm>
#include <cmath>
#include <cstdint>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

/// Which channel of a sound goes to the left and to the right channel of its voice: 0, 1 or -1 for silence.
struct ChannelMap {
    std::int8_t left = 0;
    std::int8_t right = 1;
    bool operator==(const ChannelMap &) const = default;
};

/// The channel map of the NGS player and the ATRAC9 player as the console reads it (twin59, twin60): a channel the sound does not have
/// is silent, and a number above 1 makes the whole map "the first channel to the left".
/// Both numbers negative means silence there; the firmware's default parameters are like that until the game writes its own, so such a
/// sound stays audible here: every channel at its own place, a single one on both sides.
constexpr ChannelMap channel_map_of(const std::int8_t left, const std::int8_t right, const std::uint32_t channels) {
    if (left < 0 && right < 0)
        return { 0, static_cast<std::int8_t>(channels == 1 ? 0 : 1) };
    if (left > 1 || right > 1)
        return { 0, -1 };
    const auto existing = [channels](const std::int8_t from) { return from >= 0 && static_cast<std::uint32_t>(from) < channels ? from : std::int8_t{ -1 }; };
    return { existing(left), existing(right) };
}

/// Interleaved S16 of one or two channels to stereo float frames, every sample at its exact value (2^-15): the console plays a sound of one
/// channel as loud as one of two. Returns the loudest value of the sound itself, wherever it goes.
inline float spread_s16_to_stereo(const std::int16_t *source, float *dest, const std::uint32_t frames, const std::uint32_t channels, const ChannelMap map) {
    constexpr float scale = 1.0f / 32768.0f;
    float peak = 0.0f;
    std::uint32_t i = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
    // S16 -> float with the scale in one instruction
    const auto to_float = [](const int16x4_t s16) { return vcvtq_n_f32_s32(vmovl_s16(s16), 15); };
    float32x4_t vpeak = vdupq_n_f32(0.0f);
    if (channels == 2 && map == ChannelMap{ 0, 1 }) {
        for (; i + 4 <= frames; i += 4) {
            const int16x8_t s16 = vld1q_s16(source + static_cast<std::size_t>(i) * 2);
            const float32x4_t a = to_float(vget_low_s16(s16));
            const float32x4_t b = vcvtq_n_f32_s32(vmovl_high_s16(s16), 15);
            vpeak = vmaxq_f32(vpeak, vmaxq_f32(vabsq_f32(a), vabsq_f32(b)));
            vst1q_f32(dest + static_cast<std::size_t>(i) * 2, a);
            vst1q_f32(dest + static_cast<std::size_t>(i) * 2 + 4, b);
        }
    } else {
        float32x4_t from[3]; // silence, first channel, second channel
        from[0] = from[2] = vdupq_n_f32(0.0f);
        for (; i + 4 <= frames; i += 4) {
            if (channels == 2) {
                const int16x4x2_t s16 = vld2_s16(source + static_cast<std::size_t>(i) * 2);
                from[1] = to_float(s16.val[0]);
                from[2] = to_float(s16.val[1]);
            } else {
                from[1] = to_float(vld1_s16(source + i));
            }
            vpeak = vmaxq_f32(vpeak, vmaxq_f32(vabsq_f32(from[1]), vabsq_f32(from[2])));
            const float32x4x2_t stereo{ from[map.left + 1], from[map.right + 1] };
            vst2q_f32(dest + static_cast<std::size_t>(i) * 2, stereo);
        }
    }
    peak = vmaxvq_f32(vpeak);
#endif
    for (; i < frames; i++) {
        const float first = static_cast<float>(source[static_cast<std::size_t>(i) * channels]) * scale;
        const float second = channels == 2 ? static_cast<float>(source[static_cast<std::size_t>(i) * 2 + 1]) * scale : 0.0f;
        const float from[3] = { 0.0f, first, second };
        peak = std::max({ peak, std::fabs(first), std::fabs(second) });
        dest[static_cast<std::size_t>(i) * 2] = from[map.left + 1];
        dest[static_cast<std::size_t>(i) * 2 + 1] = from[map.right + 1];
    }
    return peak;
}
