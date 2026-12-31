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
    int16_t *buffer = out.data();
    uint32_t ch = 0;
    for (uint32_t i = 0; i < frames; i++) {
        const uint8_t *frame = data.data() + 16 * i;
        uint8_t coef_index = (frame[0] >> 4) & 0xf;
        uint8_t shift = frame[0] & 0xf;
        coef_index = (frame[1] & 0xf0) | coef_index;
        const uint8_t flag = frame[1] & 0xf;
        if (coef_index > 127)
            coef_index = 0;
        shift = 20 - shift;
        int32_t h1 = hist[ch].h[0], h2 = hist[ch].h[1], h3 = hist[ch].h[2], h4 = hist[ch].h[3];
        for (uint32_t j = 0; j < 28; j++) {
            int32_t sample = 0;
            if (flag < 0x07) {
                const uint8_t nibbles = frame[2 + j / 2];
                sample = (j & 1 ? kNibble[nibbles >> 4] : kNibble[nibbles & 0xF]) << shift;
                sample += ((h1 * kCoefs[coef_index & 15][0] + h2 * kCoefs[coef_index & 15][1] + h3 * kCoefs[coef_index & 15][2] + h4 * kCoefs[coef_index & 15][3]) >> 5);
                sample >>= 8;
            }
            buffer[j * channels + ch] = static_cast<int16_t>(std::clamp(sample, -32768, 32767));
            h4 = h3;
            h3 = h2;
            h2 = h1;
            h1 = sample;
        }
        hist[ch].h[0] = h1;
        hist[ch].h[1] = h2;
        hist[ch].h[2] = h3;
        hist[ch].h[3] = h4;
        ch++;
        ch %= channels;
        if (ch == 0)
            buffer += 28 * channels;
    }
}

// random frames: coefficient rows 0-15 (the ones of the reference table; 16..127 use the same code path), all shifts and
// all flags, so zero frames (flag >= 7) and mixes of normal and zero frames in one stereo pair occur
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

} // namespace
