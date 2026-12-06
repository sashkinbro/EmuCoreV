// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

#include <cassert>
#include <codec/state.h>

#include <util/log.h>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

/* PSVita ADPCM table */
static const int16_t hevag_coefs[128][4] = {
    { 0, 0, 0, 0 },
    { 7680, 0, 0, 0 },
    { 14720, -6656, 0, 0 },
    { 12544, -7040, 0, 0 },
    { 15616, -7680, 0, 0 },
    { 14731, -7059, 0, 0 },
    { 14507, -7366, 0, 0 },
    { 13920, -7522, 0, 0 },
    { 13133, -7680, 0, 0 },
    { 12028, -7680, 0, 0 },
    { 10764, -7680, 0, 0 },
    { 9359, -7680, 0, 0 },
    { 7832, -7680, 0, 0 },
    { 6201, -7680, 0, 0 },
    { 4488, -7680, 0, 0 },
    { 2717, -7680, 0, 0 },
    { 910, -7680, 0, 0 },
    { -910, -7680, 0, 0 },
    { -2717, -7680, 0, 0 },
    { -4488, -7680, 0, 0 },
    { -6201, -7680, 0, 0 },
    { -7832, -7680, 0, 0 },
    { -9359, -7680, 0, 0 },
    { -10764, -7680, 0, 0 },
    { -12028, -7680, 0, 0 },
    { -13133, -7680, 0, 0 },
    { -13920, -7522, 0, 0 },
    { -14507, -7366, 0, 0 },
    { -14731, -7059, 0, 0 },
    { 5376, -9216, 3328, -3072 },
    { -6400, -7168, -3328, -2304 },
    { -10496, -7424, -3584, -1024 },
    { -167, -2722, -494, -541 },
    { -7430, -2221, -2298, 424 },
    { -8001, -3166, -2814, 289 },
    { 6018, -4750, 2649, -1298 },
    { 3798, -6946, 3875, -1216 },
    { -8237, -2596, -2071, 227 },
    { 9199, 1982, -1382, -2316 },
    { 13021, -3044, -3792, 1267 },
    { 13112, -4487, -2250, 1665 },
    { -1668, -3744, -6456, 840 },
    { 7819, -4328, 2111, -506 },
    { 9571, -1336, -757, 487 },
    { 10032, -2562, 300, 199 },
    { -4745, -4122, -5486, -1493 },
    { -5896, 2378, -4787, -6947 },
    { -1193, -9117, -1237, -3114 },
    { 2783, -7108, -1575, -1447 },
    { -7334, -2062, -2212, 446 },
    { 6127, -2577, -315, -18 },
    { 9457, -1858, 102, 258 },
    { 7876, -4483, 2126, -538 },
    { -7172, -1795, -2069, 482 },
    { -7358, -2102, -2233, 440 },
    { -9170, -3509, -2674, -391 },
    { -2638, -2647, -1929, -1637 },
    { 1873, 9183, 1860, -5746 },
    { 9214, 1859, -1124, -2427 },
    { 13204, -3012, -4139, 1370 },
    { 12437, -4792, -256, 622 },
    { -2653, -1144, -3182, -6878 },
    { 9331, -1048, -828, 507 },
    { 1642, -620, -946, -4229 },
    { 4246, -7585, -533, -2259 },
    { -8988, -3891, -2807, 44 },
    { -2562, -2735, -1730, -1899 },
    { 3182, -483, -714, -1421 },
    { 7937, -3844, 2821, -1019 },
    { 10069, -2609, 314, 195 },
    { 8400, -3297, 1551, -155 },
    { -8529, -2775, -2432, -336 },
    { 9477, -1882, 108, 256 },
    { 75, -2241, -298, -6937 },
    { -9143, -4160, -2963, 5 },
    { -7270, -1958, -2156, 460 },
    { -2740, 3745, 5936, -1089 },
    { 8993, 1948, -683, -2704 },
    { 13101, -2835, -3854, 1055 },
    { 9543, -1961, 130, 250 },
    { 5272, -4270, 3124, -3157 },
    { -7696, -3383, -2907, -456 },
    { 7309, 2523, 434, -2461 },
    { 10275, -2867, 391, 172 },
    { 10940, -3721, 665, 97 },
    { 24, -310, -1262, 320 },
    { -8122, -2411, -2311, -271 },
    { -8511, -3067, -2337, 163 },
    { 326, -3846, 419, -933 },
    { 8895, 2194, -541, -2880 },
    { 12073, -1876, -2017, -601 },
    { 8729, -3423, 1674, -169 },
    { 12950, -3847, -3007, 1946 },
    { 10038, -2570, 302, 198 },
    { 9385, -2757, 1008, 41 },
    { -4720, -5006, -2852, -1161 },
    { 7869, -4326, 2135, -501 },
    { 2450, -8597, 1299, -2780 },
    { 10192, -2763, 360, 181 },
    { 11313, -4213, 833, 53 },
    { 10154, -2716, 345, 185 },
    { 9638, -1417, -737, 482 },
    { 3854, -4554, 2843, -3397 },
    { 6699, -5659, 2249, -1074 },
    { 11082, -3908, 728, 80 },
    { -1026, -9810, -805, -3462 },
    { 10396, -3746, 1367, -96 },
    { 10287, 988, -1915, -1437 },
    { 7953, 3878, -764, -3263 },
    { 12689, -3375, -3354, 2079 },
    { 6641, 3166, 231, -2089 },
    { -2348, -7354, -1944, -4122 },
    { 9290, -4039, 1885, -246 },
    { 4633, -6403, 1748, -1619 },
    { 11247, -4125, 802, 61 },
    { 9807, -2284, 219, 222 },
    { 9736, -1536, -706, 473 },
    { 8440, -3436, 1562, -176 },
    { 9307, -1021, -835, 509 },
    { 1698, -9025, 688, -3037 },
    { 10214, -2791, 368, 179 },
    { 8390, 3248, -758, -2989 },
    { 7201, 3316, 46, -2614 },
    { -88, -7809, -538, -4571 },
    { 6193, -5189, 2760, -1245 },
    { 12325, -1290, -3284, 253 },
    { 13064, -4075, -2824, 1877 },
    { 5333, 2999, 775, -1132 }
};

static int nibble_lookup[16] = { 0, 1, 2, 3, 4, 5, 6, 7, -8, -7, -6, -5, -4, -3, -2, -1 };

namespace {

constexpr std::uint32_t he_adpcm_bytes_per_frame = 0x10;
constexpr std::uint32_t he_adpcm_samples_per_frame = (he_adpcm_bytes_per_frame - 2) * 2;

// What a frame header says: the four predictor coefficients, the scale and the flag.
struct HeAdpcmFrame {
    std::int32_t coef1, coef2, coef3, coef4;
    std::uint8_t shift_factor;
    std::uint8_t flag;
};

HeAdpcmFrame parse_he_adpcm_frame(const std::uint8_t *frame, const std::uint32_t index) {
    std::uint8_t coef_index = (frame[0] >> 4) & 0xf;
    std::uint8_t shift_factor = (frame[0] >> 0) & 0xf;
    coef_index = ((frame[1] >> 0) & 0xf0) | coef_index;

    const std::uint8_t flag = (frame[1] >> 0) & 0xf;

    if ((coef_index > 127) || (shift_factor > 12)) {
        LOG_WARN("HE ADPCM: in+correct coefs/shift at frame {}", index);
    }

    // Better to reset to 0
    if (coef_index > 127)
        coef_index = 0; /* ? */

    // Don't care about it. We don't need that stuff in HEVAG
    // if (shift_factor > 12)
    //    shift_factor = 9; /* ? */

    HeAdpcmFrame result;
    result.shift_factor = 20 - shift_factor;
    result.flag = flag;
    // read once per frame instead of once per sample
    result.coef1 = hevag_coefs[coef_index][0];
    result.coef2 = hevag_coefs[coef_index][1];
    result.coef3 = hevag_coefs[coef_index][2];
    result.coef4 = hevag_coefs[coef_index][3];
    return result;
}

// One output sample of a frame: `nibble` is the signed 4 bit residual.
inline std::int32_t he_adpcm_sample(const HeAdpcmFrame &f, const std::int32_t nibble, const std::int32_t hist1, const std::int32_t hist2, const std::int32_t hist3, const std::int32_t hist4) {
    std::int32_t sample = nibble << f.shift_factor; /*scale*/
    sample += ((hist1 * f.coef1 + hist2 * f.coef2 + hist3 * f.coef3 + hist4 * f.coef4) >> 5);
    sample >>= 8;
    return sample;
}

// Decodes one frame into `out` (every `stride`-th sample).
void decode_he_adpcm_frame(const std::uint8_t *frame, const HeAdpcmFrame &f, ADPCMHistory &history, std::int16_t *out, const std::uint32_t stride) {
    std::int32_t hist1 = history.hist1;
    std::int32_t hist2 = history.hist2;
    std::int32_t hist3 = history.hist3;
    std::int32_t hist4 = history.hist4;

    if (f.flag < 0x07) {
        for (std::uint32_t j = 0; j < he_adpcm_samples_per_frame; j++) {
            const std::uint8_t nibbles = frame[0x02 + j / 2];

            // low nibble first
            const std::int32_t sample = he_adpcm_sample(f, j & 1 ? nibble_lookup[nibbles >> 4] : nibble_lookup[nibbles & 0xF], hist1, hist2, hist3, hist4);

            // Multichannel interleaving
            *out = static_cast<std::int16_t>(std::clamp(sample, -32768, 32767));
            out += stride;

            hist4 = hist3;
            hist3 = hist2;
            hist2 = hist1;
            hist1 = sample;
        }
    } else {
        /* with flag 0x07 decoded sample must be 0 */
        for (std::uint32_t j = 0; j < he_adpcm_samples_per_frame; j++) {
            *out = 0;
            out += stride;
        }
        hist4 = hist3 = hist2 = hist1 = 0;
        // (a frame of 28 zero samples leaves four zero samples as the history)
    }

    history.hist1 = hist1;
    history.hist2 = hist2;
    history.hist3 = hist3;
    history.hist4 = hist4;
}

// The two frames of a stereo pair (left, then right) decoded together: the samples of a channel depend on each other in a
// chain, the two channels do not, so running both chains in one loop hides the latency of each. Both flags are below 7.
void decode_he_adpcm_stereo_pair(const std::uint8_t *frame_l, const HeAdpcmFrame &fl, ADPCMHistory &history_l,
    const std::uint8_t *frame_r, const HeAdpcmFrame &fr, ADPCMHistory &history_r, std::int16_t *out) {
    std::int32_t l1 = history_l.hist1, l2 = history_l.hist2, l3 = history_l.hist3, l4 = history_l.hist4;
    std::int32_t r1 = history_r.hist1, r2 = history_r.hist2, r3 = history_r.hist3, r4 = history_r.hist4;

    for (std::uint32_t j = 0; j < he_adpcm_samples_per_frame; j += 2) {
        const std::uint8_t nibbles_l = frame_l[0x02 + j / 2];
        const std::uint8_t nibbles_r = frame_r[0x02 + j / 2];

        // low nibble first
        const std::int32_t sl0 = he_adpcm_sample(fl, nibble_lookup[nibbles_l & 0xF], l1, l2, l3, l4);
        const std::int32_t sr0 = he_adpcm_sample(fr, nibble_lookup[nibbles_r & 0xF], r1, r2, r3, r4);
        out[j * 2] = static_cast<std::int16_t>(std::clamp(sl0, -32768, 32767));
        out[j * 2 + 1] = static_cast<std::int16_t>(std::clamp(sr0, -32768, 32767));

        const std::int32_t sl1 = he_adpcm_sample(fl, nibble_lookup[nibbles_l >> 4], sl0, l1, l2, l3);
        const std::int32_t sr1 = he_adpcm_sample(fr, nibble_lookup[nibbles_r >> 4], sr0, r1, r2, r3);
        out[j * 2 + 2] = static_cast<std::int16_t>(std::clamp(sl1, -32768, 32767));
        out[j * 2 + 3] = static_cast<std::int16_t>(std::clamp(sr1, -32768, 32767));

        l4 = l2;
        l3 = l1;
        l2 = sl0;
        l1 = sl1;
        r4 = r2;
        r3 = r1;
        r2 = sr0;
        r1 = sr1;
    }

    history_l = { l1, l2, l3, l4 };
    history_r = { r1, r2, r3, r4 };
}

} // namespace

/**
 * Sony's HEVAG (High Efficiency VAG) ADPCM, used in PSVita games (hardware decoded).
 * Evolution of the regular VAG (same flags and frames), uses 4 history samples and a bigger table.
 *
 * Original research and algorithm by id-daemon / daemon1.
 * Implementation used from vgmstream project, code by bnnm and korenkonder.
 *
 * Decodes `size` bytes of HE-ADPCM frames into adpcm_samples (interleaved S16, source_channels wide).
 * Returns the number of sample frames, or -1 when the data cannot be decoded.
 */
int PCMDecoderState::decode_he_adpcm(const std::uint8_t *data, const std::uint32_t size) {
    if (size % he_adpcm_bytes_per_frame != 0) {
        LOG_ERROR("Unaligned HE ADPCM frame size");
        return -1;
    }

    // the buffer is reused between calls, every sample of it is written below
    const std::uint32_t frame_count = size / he_adpcm_bytes_per_frame;
    adpcm_samples.resize(static_cast<std::size_t>(frame_count) * he_adpcm_samples_per_frame);
    std::int16_t *buffer = adpcm_samples.data();

    if (source_channels > 1 && (frame_count % source_channels != 0)) {
        LOG_ERROR("Wrong number of HE ADPCM frames");
        return -1;
    }

    const std::uint32_t src_ch = source_channels;

    if (src_ch == 2) {
        // frames come as left, right, left, right ...; each pair fills one block of 28 interleaved stereo samples
        for (std::uint32_t i = 0; i < frame_count; i += 2) {
            const std::uint8_t *frame_l = data + he_adpcm_bytes_per_frame * i;
            const std::uint8_t *frame_r = frame_l + he_adpcm_bytes_per_frame;
            const HeAdpcmFrame fl = parse_he_adpcm_frame(frame_l, i);
            const HeAdpcmFrame fr = parse_he_adpcm_frame(frame_r, i + 1);
            if (fl.flag < 0x07 && fr.flag < 0x07) {
                decode_he_adpcm_stereo_pair(frame_l, fl, adpcm_history[0], frame_r, fr, adpcm_history[1], buffer);
            } else {
                decode_he_adpcm_frame(frame_l, fl, adpcm_history[0], buffer, 2);
                decode_he_adpcm_frame(frame_r, fr, adpcm_history[1], buffer + 1, 2);
            }
            buffer += he_adpcm_samples_per_frame * 2;
        }
        return static_cast<int>(frame_count * he_adpcm_samples_per_frame / 2);
    }

    std::int32_t ch = 0;
    for (std::uint32_t i = 0; i < frame_count; i++) {
        const std::uint8_t *frame = data + he_adpcm_bytes_per_frame * i;
        const HeAdpcmFrame f = parse_he_adpcm_frame(frame, i);
        decode_he_adpcm_frame(frame, f, adpcm_history[ch], buffer + ch, src_ch);

        ch++;
        ch %= src_ch;

        if (ch == 0)
            buffer += he_adpcm_samples_per_frame * src_ch;
    }

    return static_cast<int>(frame_count * he_adpcm_samples_per_frame / src_ch);
}

// S16 -> float for stereo input is exact (every S16 value is a float and the scale is a power of two), so it is the same
// number libswresample produces for the same samples.
static void convert_s16_to_float(const std::int16_t *source, float *dest, const std::uint32_t sample_count) {
    std::uint32_t i = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
    const float32x4_t vscale = vdupq_n_f32(1.0f / 32768.0f);
    for (; i + 8 <= sample_count; i += 8) {
        const int16x8_t s16 = vld1q_s16(source + i);
        vst1q_f32(dest + i, vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(s16))), vscale));
        vst1q_f32(dest + i + 4, vmulq_f32(vcvtq_f32_s32(vmovl_high_s16(s16)), vscale));
    }
#endif
    for (; i < sample_count; i++)
        dest[i] = static_cast<float>(source[i]) * (1.0f / 32768.0f);
}

// Mono S16 -> stereo float as libswresample converts it (mono layout to stereo layout, S16 to float): the sample scaled
// by 2^-15 and by the up-mix gain of a centre channel (sqrt(1/2) as a float) on both channels. The test
// NgsPcmParity.MonoToStereoFloatMatchesLibswresample compares all 65536 inputs with the library on a device.
static void convert_mono_s16_to_stereo_float(const std::int16_t *source, float *dest, const std::uint32_t frames) {
    constexpr float center_gain = 0.70710678118654752440f;
    std::uint32_t i = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
    const float32x4_t vscale = vdupq_n_f32(1.0f / 32768.0f);
    const float32x4_t vgain = vdupq_n_f32(center_gain);
    for (; i + 4 <= frames; i += 4) {
        const int16x4_t s16 = vld1_s16(source + i);
        const float32x4_t v = vmulq_f32(vmulq_f32(vcvtq_f32_s32(vmovl_s16(s16)), vscale), vgain);
        const float32x4x2_t stereo{ v, v };
        vst2q_f32(dest + static_cast<std::size_t>(i) * 2, stereo);
    }
#endif
    for (; i < frames; i++) {
        const float v = static_cast<float>(source[i]) * (1.0f / 32768.0f) * center_gain;
        dest[i * 2] = v;
        dest[i * 2 + 1] = v;
    }
}

bool PCMDecoderState::prepare_samples(const std::uint8_t *data, const std::uint32_t size, const std::int16_t *&samples, std::uint32_t &frames) {
    if (he_adpcm) {
        const int decoded = decode_he_adpcm(data, size);
        if (decoded < 0)
            return false;
        samples = adpcm_samples.data();
        frames = static_cast<std::uint32_t>(decoded);
    } else {
        samples = reinterpret_cast<const std::int16_t *>(data);
        frames = size / sizeof(std::int16_t) / source_channels;
    }
    return true;
}

bool PCMDecoderState::send(const uint8_t *data, uint32_t size) {
    const std::int16_t *samples = nullptr;
    std::uint32_t produced_samples = 0;
    if (!prepare_samples(data, size, samples, produced_samples))
        return false;

    if (source_channels == 2) {
        final_result.resize(sizeof(float) * produced_samples * 2);
        convert_s16_to_float(samples, reinterpret_cast<float *>(final_result.data()), produced_samples * 2);
        return true;
    }

    final_result.resize(sizeof(float) * produced_samples * 2);
    convert_mono_s16_to_stereo_float(samples, reinterpret_cast<float *>(final_result.data()), produced_samples);
    return true;
}

bool PCMDecoderState::send_append(const uint8_t *data, uint32_t size, std::vector<float> &out) {
    const std::int16_t *samples = nullptr;
    std::uint32_t frames = 0;
    if (!prepare_samples(data, size, samples, frames))
        return false;

    const std::size_t old_size = out.size();
    out.resize(old_size + static_cast<std::size_t>(frames) * 2);
    if (source_channels == 2)
        convert_s16_to_float(samples, out.data() + old_size, frames * 2);
    else
        convert_mono_s16_to_stereo_float(samples, out.data() + old_size, frames);
    return true;
}

bool PCMDecoderState::receive(uint8_t *data, DecoderSize *size) {
    if (data) {
        std::memcpy(data, final_result.data(), final_result.size());
    }

    if (size) {
        size->samples = static_cast<std::uint32_t>(final_result.size() / sizeof(float) / 2);
    }

    return true;
}

PCMDecoderState::PCMDecoderState(const float dest_frequency)
    : dest_frequency(dest_frequency)
    , source_channels(2)
    , source_frequency(48000.0f)
    , he_adpcm(false) {
}

PCMDecoderState::~PCMDecoderState() = default;
