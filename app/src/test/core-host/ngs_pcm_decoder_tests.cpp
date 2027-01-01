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

// The NGS player's PCM / HE-ADPCM decoder (codec/src/pcm.cpp) against a straightforward per-sample reference of the
// decoder as it was written before the frame-pair and direct-conversion paths: HE-ADPCM must give the same samples and
// the same predictor history for any data, and stereo S16 -> float must be the exact scale by 2^-15.
// A sound of one channel is as loud as one of two, and the channel map says where the channels go: measured on the console
// (twin59, twin60). Before, a single channel came 3 dB too quiet and the map was not read.
#include <codec/state.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

namespace {

// the predictor table of codec/src/pcm.cpp, read back through a decoder run on a known frame would hide a table error,
// so the reference carries its own copy of the first rows it uses and the test restricts itself to them
const int16_t kCoefs[16][4] = {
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
};
const int kNibble[16] = { 0, 1, 2, 3, 4, 5, 6, 7, -8, -7, -6, -5, -4, -3, -2, -1 };

struct History {
    int32_t h[4] = { 0, 0, 0, 0 };
};

// per-sample reference, one frame at a time, interleaving by channel index
void reference_decode(const std::vector<uint8_t> &data, const uint32_t channels, History (&hist)[2], std::vector<int16_t> &out) {
    const uint32_t frames = static_cast<uint32_t>(data.size() / 16);
    out.assign(static_cast<size_t>(frames) * 28, 0);
    size_t at[2] = {};
    for (uint32_t i = 0; i < frames; i++) {
        const uint8_t *frame = data.data() + 16 * i;
        const uint32_t ch = i % channels;
        int32_t(&h)[4] = hist[ch].h;
        if ((frame[1] & 15) == 7) {
            std::fill(std::begin(h), std::end(h), 0);
            continue;
        }
        const int16_t *c = kCoefs[frame[0] >> 4];
        const int scale = frame[0] & 15;
        for (uint32_t j = 0; j < 28 && scale <= 12; j++) {
            const int nibble = kNibble[j & 1 ? frame[2 + j / 2] >> 4 : frame[2 + j / 2] & 15];
            // rounded up
            const double exact = nibble * std::exp2(12 - scale) + (static_cast<double>(h[0]) * c[0] + static_cast<double>(h[1]) * c[1]) / 8192.0;
            const int32_t sample = static_cast<int32_t>(std::ceil(exact));
            out[at[ch] + j * channels + ch] = static_cast<int16_t>(std::clamp(sample, -32768, 32767));
            h[3] = h[2];
            h[2] = h[1];
            h[1] = h[0];
            h[0] = sample;
        }
        for (int32_t &x : h)
            x = std::clamp(x, -32768, 32767);
        at[ch] += 28 * channels;
    }
    out.resize(std::max(at[0], at[1]));
}

// random frames: coefficient rows 0-15 (the ones of the reference table; 16..127 use the same code path), all shifts and
// all flags, so frames that are left out (flag 7), silent ones and mixes of them in one stereo pair occur
std::vector<uint8_t> random_frames(std::mt19937 &rng, const uint32_t frames, const bool stable) {
    std::vector<uint8_t> data(static_cast<size_t>(frames) * 16);
    for (auto &b : data)
        b = static_cast<uint8_t>(rng());
    for (uint32_t i = 0; i < frames; i++) {
        uint8_t *f = data.data() + 16 * i;
        const uint8_t coef = static_cast<uint8_t>(rng() % 16);
        const uint8_t shift = stable ? static_cast<uint8_t>(6 + rng() % 7) : static_cast<uint8_t>(rng() % 16);
        f[0] = static_cast<uint8_t>((coef << 4) | shift);
        f[1] = static_cast<uint8_t>(f[1] & 0x0F); // coefficient index high nibble 0
    }
    return data;
}

TEST(NgsPcmDecoder, HeAdpcmMatchesTheReferenceAndKeepsItsHistoryAcrossCalls) {
    std::mt19937 rng(1234);
    for (const uint32_t channels : { 1u, 2u }) {
        for (const bool stable : { true, false }) {
            PCMDecoderState decoder(48000.0f);
            decoder.he_adpcm = true;
            decoder.source_channels = channels;
            decoder.channel_map = channel_map_of(0, channels == 1 ? 0 : 1, channels);
            History ref_hist[2];
            std::vector<float> got;
            std::vector<int16_t> expected;
            // several calls of different sizes, the predictor history carries from one to the next
            for (const uint32_t pairs : { 1u, 3u, 18u, 2u, 7u }) {
                const uint32_t frames = pairs * channels * (channels == 1 ? 2 : 1);
                const std::vector<uint8_t> data = random_frames(rng, frames, stable);
                ASSERT_TRUE(decoder.send_append(data.data(), static_cast<uint32_t>(data.size()), got));
                std::vector<int16_t> chunk;
                reference_decode(data, channels, ref_hist, chunk);
                expected.insert(expected.end(), chunk.begin(), chunk.end());
                ASSERT_EQ(decoder.adpcm_history[0].hist1, ref_hist[0].h[0]);
                ASSERT_EQ(decoder.adpcm_history[0].hist4, ref_hist[0].h[3]);
                if (channels == 2) {
                    ASSERT_EQ(decoder.adpcm_history[1].hist1, ref_hist[1].h[0]);
                    ASSERT_EQ(decoder.adpcm_history[1].hist4, ref_hist[1].h[3]);
                }
            }
            // stereo comes out as float frames; compare it with the reference samples scaled by 2^-15
            if (channels == 2) {
                ASSERT_EQ(got.size(), expected.size());
                for (size_t i = 0; i < got.size(); i++)
                    ASSERT_EQ(got[i], static_cast<float>(expected[i]) * (1.0f / 32768.0f)) << "sample " << i << " stable " << stable;
            } else {
                // a single channel on both sides, at its own loudness
                ASSERT_EQ(got.size(), expected.size() * 2);
                for (size_t i = 0; i < expected.size(); i++) {
                    ASSERT_EQ(got[i * 2], got[i * 2 + 1]) << "sample " << i;
                    ASSERT_EQ(got[i * 2], static_cast<float>(expected[i]) * (1.0f / 32768.0f)) << "sample " << i << " stable " << stable;
                }
            }
        }
    }
}

TEST(NgsPcmDecoder, SendAndSendAppendProduceTheSameFrames) {
    std::mt19937 rng(5);
    for (const bool adpcm : { false, true }) {
        for (const uint32_t channels : { 1u, 2u }) {
            PCMDecoderState a(48000.0f), b(48000.0f);
            a.he_adpcm = b.he_adpcm = adpcm;
            a.source_channels = b.source_channels = channels;
            std::vector<uint8_t> data;
            if (adpcm) {
                data = random_frames(rng, 8 * channels, true);
            } else {
                data.resize(1000 * channels * 2);
                for (auto &v : data)
                    v = static_cast<uint8_t>(rng());
            }
            ASSERT_TRUE(a.send(data.data(), static_cast<uint32_t>(data.size())));
            DecoderSize size{};
            ASSERT_TRUE(a.receive(nullptr, &size));
            std::vector<float> via_receive(static_cast<size_t>(size.samples) * 2);
            ASSERT_TRUE(a.receive(reinterpret_cast<uint8_t *>(via_receive.data()), nullptr));

            std::vector<float> appended = { 0.25f, -0.5f }; // existing queue content is kept
            ASSERT_TRUE(b.send_append(data.data(), static_cast<uint32_t>(data.size()), appended));
            ASSERT_EQ(appended.size(), 2 + via_receive.size());
            EXPECT_EQ(appended[0], 0.25f);
            EXPECT_EQ(appended[1], -0.5f);
            for (size_t i = 0; i < via_receive.size(); i++)
                ASSERT_EQ(appended[2 + i], via_receive[i]) << "sample " << i << " adpcm " << adpcm << " channels " << channels;
        }
    }
}

TEST(NgsPcmDecoder, StereoS16IsTheExactScaleBy2PowerMinus15) {
    PCMDecoderState decoder(48000.0f);
    decoder.source_channels = 2;
    std::vector<int16_t> pcm;
    for (int v = -32768; v <= 32767; v += 7)
        pcm.push_back(static_cast<int16_t>(v));
    pcm.push_back(-32768);
    pcm.push_back(32767);
    if (pcm.size() % 2)
        pcm.push_back(0);
    std::vector<float> out;
    ASSERT_TRUE(decoder.send_append(reinterpret_cast<const uint8_t *>(pcm.data()), static_cast<uint32_t>(pcm.size() * 2), out));
    ASSERT_EQ(out.size(), pcm.size());
    for (size_t i = 0; i < pcm.size(); i++)
        ASSERT_EQ(out[i], static_cast<float>(pcm[i]) / 32768.0f);
}

// What the console answers for a sound of one channel (1000) and of two (1000, 3000), the same for the player and for ATRAC9.
TEST(NgsPcmDecoder, ChannelsGoWhereTheMapSendsThemAsOnTheConsole) {
    static const struct {
        int channels, left, right, heard_left, heard_right;
    } console[] = {
        { 1, 0, 0, 1000, 1000 }, { 1, 0, 1, 1000, 0 }, { 1, 1, 0, 0, 1000 }, { 1, 1, 1, 0, 0 }, { 1, -1, 0, 0, 1000 }, { 1, 0, -1, 1000, 0 },
        { 1, 2, 0, 1000, 0 }, { 1, 0, 2, 1000, 0 }, { 2, 0, 0, 1000, 1000 }, { 2, 0, 1, 1000, 3000 }, { 2, 1, 0, 3000, 1000 }, { 2, 1, 1, 3000, 3000 },
        { 2, -1, 0, 0, 1000 }, { 2, 0, -1, 1000, 0 }, { 2, 2, 0, 1000, 0 }, { 2, 0, 2, 1000, 0 }
    };
    for (const auto &c : console) {
        PCMDecoderState decoder(48000.0f);
        decoder.source_channels = c.channels;
        decoder.channel_map = channel_map_of(static_cast<int8_t>(c.left), static_cast<int8_t>(c.right), c.channels);
        constexpr int frames = 11; // not a multiple of the block of any fast path
        std::vector<int16_t> pcm;
        for (int i = 0; i < frames * c.channels; i++)
            pcm.push_back(c.channels == 2 && i % 2 ? 3000 : 1000);
        std::vector<float> out;
        ASSERT_TRUE(decoder.send_append(reinterpret_cast<const uint8_t *>(pcm.data()), static_cast<uint32_t>(pcm.size() * 2), out));
        ASSERT_EQ(out.size(), static_cast<size_t>(frames) * 2);
        for (int i = 0; i < frames; i++) {
            ASSERT_EQ(out[i * 2] * 32768.0f, static_cast<float>(c.heard_left)) << c.channels << " channels, map " << c.left << " " << c.right;
            ASSERT_EQ(out[i * 2 + 1] * 32768.0f, static_cast<float>(c.heard_right)) << c.channels << " channels, map " << c.left << " " << c.right;
        }
    }
    // the parameters as the firmware gives them, before the game writes its own: still heard
    EXPECT_EQ(channel_map_of(-1, -1, 1), (ChannelMap{ 0, 0 }));
    EXPECT_EQ(channel_map_of(-1, -1, 2), (ChannelMap{ 0, 1 }));
}

TEST(NgsPcmDecoder, ThePeakIsThatOfTheSoundWhereverItGoes) {
    const std::vector<int16_t> pcm = { 0, 0, 100, -16384, 0, 8192, 5, 5, 0, 0, 1, 1 };
    std::vector<float> out(pcm.size());
    EXPECT_EQ(spread_s16_to_stereo(pcm.data(), out.data(), 6, 2, { 0, 1 }), 0.5f);
    EXPECT_EQ(spread_s16_to_stereo(pcm.data(), out.data(), 6, 2, { 0, 0 }), 0.5f);
    std::vector<float> wide(pcm.size() * 2);
    EXPECT_EQ(spread_s16_to_stereo(pcm.data(), wide.data(), 12, 1, { -1, 0 }), 0.5f);
    EXPECT_EQ(wide[6], 0.0f);
    EXPECT_EQ(wide[7], -0.5f);
}

TEST(NgsPcmDecoder, MisalignedHeAdpcmIsRejected) {
    PCMDecoderState decoder(48000.0f);
    decoder.he_adpcm = true;
    decoder.source_channels = 2;
    std::vector<uint8_t> data(40, 0);
    std::vector<float> out;
    EXPECT_FALSE(decoder.send_append(data.data(), static_cast<uint32_t>(data.size()), out));
    EXPECT_TRUE(out.empty());
    // one stereo frame is not a whole stereo pair
    std::vector<uint8_t> single(16, 0);
    EXPECT_FALSE(decoder.send_append(single.data(), static_cast<uint32_t>(single.size()), out));
}

// Frames played by the player of NGS on a console (twin70), each with what was heard.
struct Heard {
    const char *what;
    std::vector<uint8_t> frames;
    std::vector<int16_t> samples;
};

const Heard kHeard[] = {
    { "every sample is rounded up, what is lost would add up in the history",
        {
            0x85, 0x20, 0x17, 0x84, 0x4F, 0x70, 0xB8, 0x39, 0x59, 0x4D, 0x77, 0xAD, 0x90, 0x92, 0x7B, 0x84,
            0x85, 0x20, 0x93, 0x9A, 0xB5, 0x11, 0x7A, 0x85, 0xF0, 0x70, 0xC6, 0xB3, 0x9D, 0x62, 0x09, 0xFE,
            0x85, 0x20, 0x5C, 0xEB, 0x54, 0xBB, 0x4A, 0xAD, 0x65, 0x70, 0x0D, 0x03, 0x8D, 0x52, 0xA0, 0xDD,
        },
        {
            896, 1563, 2523, 1913, 1305, 1178, 1159, 2137, 1704, 838, -839, -1451, -2642, -2393,
            -2539, -1810, -490, 1315, 1971, 1434, 755, -747, -1346, -2557, -3636, -3305, -2357, -2507,
            -2168, -3017, -4199, -5878, -6080, -6611, -6362, -5958, -6239, -5422, -4277, -4397, -4473, -4806,
            -4904, -3986, -2514, -1982, -1313, -1775, -2472, -3922, -4446, -3881, -4097, -4007, -4263, -4420,
            -4983, -4558, -4858, -5064, -4693, -3689, -3570, -4073, -5272, -5464, -5848, -6515, -6155, -5019,
            -4061, -2488, -2014, -1765, -1479, -1353, -1664, -2898, -3400, -3032, -2532, -2815, -3361, -4142,
        } },
    { "a frame with flag 7 is left out, the next one follows at once",
        {
            0x25, 0x00, 0xB5, 0x4E, 0x5B, 0xEF, 0x3B, 0x06, 0x19, 0x45, 0x58, 0x74, 0x78, 0x74, 0xBC, 0x5D,
            0x25, 0x07, 0x14, 0x5C, 0xE7, 0x99, 0x49, 0x47, 0xBF, 0xB3, 0xA5, 0xE7, 0xD3, 0x42, 0x0E, 0x12,
            0x25, 0x00, 0x6D, 0x0A, 0xB3, 0x3C, 0x5A, 0xD2, 0xB5, 0xB8, 0x78, 0x03, 0x91, 0xAE, 0x04, 0x05,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        },
        {
            640, 510, 141, 351, -123, 134, 213, 18, -780, -1032, -452, 27, -480, -756,
            -328, 537, 208, 578, 1382, 2910, 3083, 4072, 5324, 7155, 8019, 7956, 7397, 7468,
            -384, 78, -315, -629, -490, -1009, -1926, -2256, -3256, -3377, -3166, -3329, -2769, -2910,
            -4003, -5468, -7596, -8310, -8376, -8298, -7976, -8485, -9021, -10083, -10276, -10272, -9468, -8666,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        } },
    { "the flags after 7 mean nothing to the sound",
        {
            0x25, 0x00, 0x65, 0x1B, 0xBA, 0xC7, 0x81, 0x9A, 0x12, 0x32, 0x2B, 0xC6, 0x0E, 0xFE, 0x75, 0x08,
            0x25, 0x08, 0x54, 0x84, 0x32, 0xA4, 0x75, 0x8E, 0xFB, 0xDB, 0xD6, 0xD6, 0xFF, 0xC0, 0x62, 0x42,
            0x25, 0x00, 0x8E, 0xDB, 0xF2, 0xE2, 0x65, 0x7F, 0x77, 0xA5, 0xB7, 0xEB, 0xED, 0xDE, 0x00, 0x23,
        },
        {
            640, 1918, 2287, 2680, 2190, 1118, 1126, 603, 297, -980, -2770, -5077, -6616, -7635,
            -8087, -7943, -8341, -8278, -7329, -6955, -6798, -6564, -6527, -6522, -5776, -4183, -3847, -3513,
            -2674, -1310, 331, 636, 1130, 1898, 3005, 3090, 3751, 5126, 5908, 5428, 4314, 3214,
            1631, -64, -672, -1539, -1451, -1740, -2075, -2442, -2702, -3383, -3627, -3000, -2187, -980,
            -240, -659, -1629, -2775, -3406, -3993, -4151, -4470, -4019, -2821, -1931, -281, 1961, 4648,
            7399, 8751, 10609, 11313, 11069, 10442, 9386, 8126, 6720, 5089, 3685, 2487, 1859, 1576,
        } },
};

TEST(NgsPcmDecoder, HeAdpcmIsHeardAsOnTheConsole) {
    for (const Heard &heard : kHeard) {
        SCOPED_TRACE(heard.what);
        PCMDecoderState decoder(48000.0f);
        decoder.he_adpcm = true;
        decoder.source_channels = 2; // the same sound in both channels
        decoder.channel_map = channel_map_of(0, 1, 2);
        std::vector<uint8_t> both;
        for (size_t i = 0; i < heard.frames.size(); i += 16)
            for (int c = 0; c < 2; c++)
                both.insert(both.end(), heard.frames.begin() + i, heard.frames.begin() + i + 16);
        std::vector<float> got;
        ASSERT_TRUE(decoder.send_append(both.data(), static_cast<uint32_t>(both.size()), got));
        ASSERT_EQ(got.size(), heard.samples.size() * 2);
        for (size_t i = 0; i < got.size(); i++)
            ASSERT_EQ(got[i] * 32768.f, heard.samples[i / 2]) << i;
    }
}

TEST(NgsPcmDecoder, AFrameLeftOutOfOneChannelMovesOnlyThatChannel) {
    PCMDecoderState decoder(48000.0f);
    decoder.he_adpcm = true;
    decoder.source_channels = 2;
    decoder.channel_map = channel_map_of(0, 1, 2);
    // predictor 0, scale 0: a nibble is heard as 4096 times itself
    std::vector<uint8_t> data;
    const auto frame = [&](uint8_t flag, uint8_t nibble) {
        data.insert(data.end(), { 0x00, flag });
        data.insert(data.end(), 14, static_cast<uint8_t>(nibble * 0x11));
    };
    frame(0, 1);
    frame(0, 2);
    frame(7, 3);
    frame(0, 4);
    frame(0, 5);
    frame(0, 6);
    std::vector<float> got;
    ASSERT_TRUE(decoder.send_append(data.data(), static_cast<uint32_t>(data.size()), got));
    ASSERT_EQ(got.size(), 3u * 28 * 2);
    const float expected[3][2] = { { 1, 2 }, { 5, 4 }, { 0, 6 } };
    for (size_t i = 0; i < got.size(); i++)
        ASSERT_FLOAT_EQ(got[i] * 8, expected[i / 56][i % 2]) << i;
}

} // namespace
