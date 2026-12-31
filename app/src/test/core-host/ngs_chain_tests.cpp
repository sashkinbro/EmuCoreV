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

// What a voice does when the chain of its buffers begins with an empty one, on the real scheduler and modules. The answers are those of the
// console (twin57: player, twin58: ATRAC9). Mortal Kombat 9 lost its music there at every second start: FMOD puts an empty buffer in front of
// every stream that loops from its beginning, and the player waited at it for ever.
#include <gtest/gtest.h>
#include <ngs/modules/atrac9.h>
#include <ngs/modules/player.h>
#include <ngs/scheduler.h>
#include <ngs/state.h>
#include <ngs/system.h>

#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <vector>

extern const unsigned ngs_bench_guest_bytes;
const unsigned ngs_bench_guest_bytes = 16u << 20;

namespace {

constexpr int GRAIN = 256;
constexpr int SAMPLE = 2; // bytes of one sample, one channel

struct Part { // one buffer of a chain
    int sound; // 0: no address, 1: the first sound, 2: the second
    int units; // of 128 samples (ATRAC9: of a superframe)
    int loops;
    int next;
};

struct NgsChain : testing::TestWithParam<bool> {
    MemState mem;
    ngs::State state;
    Address next = 0x10000;
    ngs::System *system = nullptr;
    ngs::Voice *voice = nullptr, *master = nullptr;
    Address sounds[3] = {};
    static constexpr int SUPERFRAME = 256;
    static constexpr uint32_t CONFIG = 0xf00774fe; // 48 kHz, stereo, superframes of 256 bytes

    bool atrac() const { return GetParam(); }

    Address take(const uint32_t size) {
        const Address result = next;
        next = (next + size + 255) & ~255u;
        return result;
    }

    ngs::Rack *rack(ngs::VoiceDefinition *definition) {
        SceNgsRackDescription d{};
        d.definition = Ptr<ngs::VoiceDefinition>(static_cast<Address>(reinterpret_cast<const uint8_t *>(definition) - mem.memory.get()));
        d.voice_count = 1;
        d.channels_per_voice = 2;
        d.max_patches_per_input = 2;
        d.patches_per_output = 1;
        SceNgsBufferInfo info{};
        info.size = ngs::Rack::get_required_memspace_size(mem, &d) + 4096;
        info.data = Ptr<void>(take(info.size));
        return ngs::init_rack(state, mem, system, &info, &d) ? info.data.cast<ngs::Rack>().get(mem) : nullptr;
    }

    void SetUp() override {
        mem.memory = Memory(static_cast<uint8_t *>(std::calloc(ngs_bench_guest_bytes, 1)), [](uint8_t *p) { std::free(p); });
        auto *definitions = Ptr<ngs::VoiceDefinition>(take(static_cast<uint32_t>(ngs::BussType::BUSS_MAX) * sizeof(ngs::VoiceDefinition))).get(mem);
        for (int i = 0; i < static_cast<int>(ngs::BussType::BUSS_MAX); i++) {
            definitions[i].type = static_cast<ngs::BussType>(i);
            definitions[i].output_count = 1;
        }
        SceNgsSystemInitParams params{};
        params.max_racks = 2;
        params.max_voices = 2;
        params.granularity = GRAIN;
        params.sample_rate = 48000;
        const uint32_t size = sizeof(ngs::System) + 4096;
        const Ptr<void> place(take(size));
        ASSERT_TRUE(ngs::init_system(state, mem, &params, place, size));
        system = place.cast<ngs::System>().get(mem);
        ngs::Rack *to = rack(&definitions[static_cast<int>(ngs::BussType::BUSS_MASTER)]);
        ngs::Rack *from = rack(&definitions[static_cast<int>(atrac() ? ngs::BussType::BUSS_SIMPLE_ATRAC9 : ngs::BussType::BUSS_SIMPLE)]);
        ASSERT_TRUE(to && from);
        master = to->voices[0].get(mem);
        voice = from->voices[0].get(mem);
        SceNgsPatchSetupInfo info{};
        info.source = from->voices[0];
        info.source_output_subindex = -1;
        info.dest = to->voices[0];
        const Ptr<ngs::Patch> patch = system->voice_scheduler.patch(mem, &info);
        ASSERT_TRUE(patch);
        patch.get(mem)->volume_matrix[0][0] = patch.get(mem)->volume_matrix[1][1] = 1.0f;
        for (int s = 1; s < 3; s++) {
            sounds[s] = take(8192);
            for (int i = 0; i < 4096 && !atrac(); i++)
                Ptr<int16_t>(sounds[s]).get(mem)[i] = static_cast<int16_t>(1000 * s);
            if (atrac())
                write_superframes(Ptr<uint8_t>(sounds[s]).get(mem), 8);
        }
    }

    // Four short frames to a superframe, found by trying: every one but the first says with its first bit that it goes on.
    static void write_superframes(uint8_t *const to, const int count) {
        uint32_t seed = 1;
        int written = 0;
        for (int k = 0; k < 4;) {
            Atrac9DecoderState decoder(CONFIG);
            for (int i = 0, at = 0; i < k; i++, at += decoder.get_es_size())
                ASSERT_TRUE(decoder.send(to + at, 0));
            for (int i = 0; i < 60; i++)
                to[written + i] = static_cast<uint8_t>((seed = seed * 1664525 + 1013904223) >> 24);
            to[written] = static_cast<uint8_t>((to[written] & 0x3F) | (k == 0 ? 0 : 0x80));
            if (!decoder.send(to + written, 0) || (k < 3 && decoder.get_es_size() > 60))
                continue;
            written += decoder.get_es_size();
            k++;
        }
        ASSERT_EQ(written, SUPERFRAME);
        for (int i = 1; i < count; i++)
            std::copy_n(to, SUPERFRAME, to + i * SUPERFRAME);
    }

    template <typename Params>
    Params *params() {
        return voice->datas[0].info.data.cast<Params>().get(mem);
    }

    template <typename Params>
    void write(const std::initializer_list<Part> chain) {
        auto *p = params<Params>();
        int i = 0;
        for (const Part &part : chain) {
            auto &b = p->buffer_params[i++];
            const_cast<Ptr<void> &>(b.buffer) = Ptr<void>(sounds[part.sound]);
            b.bytes_count = part.units * (atrac() ? SUPERFRAME : 128 * SAMPLE);
            b.loop_count = static_cast<int16_t>(part.loops);
            b.next_buffer_index = static_cast<int16_t>(part.next);
        }
        p->playback_frequency = 48000;
        p->playback_scalar = 1;
        p->channels = 1;
    }

    void play(const std::initializer_list<Part> chain) {
        if (atrac()) {
            write<SceNgsAT9Params>(chain);
            params<SceNgsAT9Params>()->config_data = static_cast<SceInt32>(CONFIG);
        } else {
            write<SceNgsPlayerParams>(chain);
            params<SceNgsPlayerParams>()->type = ParameterAudioTypePCM;
            params<SceNgsPlayerParams>()->start_buffer = 0;
            params<SceNgsPlayerParams>()->start_bytes = 0;
        }
        if (master->state != ngs::VOICE_STATE_ACTIVE)
            ASSERT_TRUE(system->voice_scheduler.play(mem, master));
        ASSERT_TRUE(system->voice_scheduler.play(mem, voice));
    }

    // The loudness of the update's first and last sample (0 for silence).
    std::pair<int, int> update() {
        alignas(64) static unsigned char no_kernel[64]; // there is no callback, so nothing asks it
        system->voice_scheduler.update(*reinterpret_cast<KernelState *>(no_kernel), mem, 1);
        const auto *mix = reinterpret_cast<const float *>(master->inputs.data(0));
        right = static_cast<int>(std::lround(std::fabs(mix[1]) * 32768.0f));
        const auto loud = [&](const int at) { return static_cast<int>(std::lround(std::fabs(mix[at * 2]) * 32768.0f)); };
        return { loud(0), loud(GRAIN - 1) };
    }

    int right = 0; // the first sample of the right channel after update()

    // both kinds of voice report the same six numbers
    const SceNgsPlayerStates &told() {
        static_assert(sizeof(SceNgsPlayerStates) == sizeof(SceNgsAT9States));
        return *reinterpret_cast<const SceNgsPlayerStates *>(voice->datas[0].guest_state_data.data());
    }
};

constexpr std::pair<int, int> SILENCE{ 0, 0 }, SECOND{ 2000, 2000 };

// chain 0: what FMOD gives for a stream that loops from its beginning
TEST_P(NgsChain, AnEmptyBufferInFrontOfALoopIsPassedInTheSameUpdate) {
    play({ { 1, 0, 0, 1 }, { 2, 8, -1, 2 }, { 1, 1, 0, -1 }, { 0, 0, 0, 0 } });
    for (int i = 0; i < 40; i++) {
        const auto heard = update();
        ASSERT_EQ(told().current_buffer, 1) << "update " << i;
        ASSERT_EQ(voice->state, ngs::VOICE_STATE_ACTIVE) << "update " << i;
        ASSERT_GT(told().bytes_consumed_since_key_on, 0) << "update " << i;
        if (!atrac()) {
            ASSERT_EQ(heard, SECOND) << "update " << i;
            ASSERT_EQ(told().bytes_consumed_since_key_on, (i + 1) * GRAIN * SAMPLE);
        }
    }
}

// chain 1: the empty buffer may have no address either
TEST_P(NgsChain, AnEmptyBufferWithoutAnAddressIsPassedToo) {
    play({ { 0, 0, 0, 1 }, { 2, 8, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 } });
    const auto heard = update();
    EXPECT_EQ(told().current_buffer, 1);
    EXPECT_GT(told().bytes_consumed_since_key_on, 0);
    if (!atrac())
        EXPECT_EQ(heard, SECOND);
}

// chains 4 and 10: one that is to be repeated, and one followed by another empty one, do not lead to the sound behind them
TEST_P(NgsChain, ARepeatedEmptyBufferIsNotPassed) {
    play({ { 1, 0, 3, 1 }, { 2, 8, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 } });
    for (int i = 0; i < 40; i++)
        ASSERT_EQ(update(), SILENCE);
    EXPECT_EQ(told().current_buffer, 0);
}

TEST_P(NgsChain, TwoEmptyBuffersAreNotPassed) {
    play({ { 1, 0, 0, 1 }, { 1, 0, 0, 2 }, { 2, 8, 0, -1 }, { 0, 0, 0, -1 } });
    for (int i = 0; i < 40; i++)
        ASSERT_EQ(update(), SILENCE);
    EXPECT_EQ(told().current_buffer, 0);
}

// chains 2 and 3: what lies in the memory of an empty buffer is never played (the player used to guess that it was sound)
TEST_P(NgsChain, AnEmptyBufferAloneIsSilent) {
    play({ { 1, 0, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 } });
    for (int i = 0; i < 40; i++)
        ASSERT_EQ(update(), SILENCE);
    EXPECT_EQ(told().bytes_consumed_since_key_on, 0);
    if (!atrac())
        EXPECT_EQ(params<SceNgsPlayerParams>()->buffer_params[0].bytes_count, 0) << "the game's own parameters stay as they are";
}

// chain 8: a game that fills the buffer a little later than on the console is still heard (the console has ended the voice by then)
TEST_P(NgsChain, ABufferFilledAFewUpdatesLaterIsPlayed) {
    play({ { 2, 0, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 } });
    for (int i = 0; i < 3; i++)
        ASSERT_EQ(update(), SILENCE);
    if (atrac())
        params<SceNgsAT9Params>()->buffer_params[0].bytes_count = 2 * SUPERFRAME;
    else
        params<SceNgsPlayerParams>()->buffer_params[0].bytes_count = 2048;
    const auto heard = update();
    EXPECT_GT(told().bytes_consumed_since_key_on, 0);
    if (!atrac())
        EXPECT_EQ(heard, SECOND);
}

// twin59 (rack of two channels): a sound of one channel at its full loudness, only where the map sends it
TEST_P(NgsChain, ASoundOfOneChannelGoesWhereTheMapSaysAtItsFullLoudness) {
    if (atrac())
        GTEST_SKIP() << "no data of that kind here, the rule is tested in ngs_pcm_decoder_tests";
    params<SceNgsPlayerParams>()->channel_map[0] = 0;
    params<SceNgsPlayerParams>()->channel_map[1] = 1;
    play({ { 1, 32, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 } });
    EXPECT_EQ(update().first, 1000);
    EXPECT_EQ(right, 0);
    params<SceNgsPlayerParams>()->channel_map[1] = 0;
    EXPECT_EQ(update().first, 1000);
    EXPECT_EQ(right, 1000);
}

// twin61 case 0 and twin62 case 1: a buffer played twice, the next one, the end. The console goes over to what follows in the very update that
// takes the last sample; ATRAC9 has a few frames in hand, so there it is one update earlier still, and the voice ends when those are played.
TEST_P(NgsChain, TheEndOfABufferIsKnownAsSoonAsOnTheConsole) {
    if (atrac())
        play({ { 1, 2, 1, 1 }, { 2, 3, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 } });
    else
        play({ { 1, 8, 1, 1 }, { 2, 8, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 } });
    const int again = atrac() ? 6 : 3, over = atrac() ? 14 : 7, end = atrac() ? 26 : 11, silent = atrac() ? 27 : 11;
    for (int i = 0; i <= silent; i++) {
        const auto heard = update();
        if (!atrac())
            ASSERT_EQ(heard, i <= over ? std::pair(1000, 1000) : SECOND) << "update " << i;
        ASSERT_EQ(told().current_buffer, i < over ? 0 : 1) << "update " << i;
        ASSERT_EQ(told().current_byte_position_in_buffer == 0, i == again || i == over || i >= end) << "update " << i;
        ASSERT_EQ(voice->state, i < silent ? ngs::VOICE_STATE_ACTIVE : ngs::VOICE_STATE_AVAILABLE) << "update " << i;
        // counted by the channels of the voice (two here), whatever the sound has (twin61, twin62, twin63)
        ASSERT_EQ(told().samples_generated_since_key_on, std::min(i + 1, 12 + 16 * atrac()) * GRAIN * 2) << "update " << i;
    }
    EXPECT_EQ(update(), SILENCE);
}

// so a game that fills the next buffer when it is told of the change is in time: there is no hole in the sound
TEST_P(NgsChain, ABufferFilledWhenTheOneBeforeItEndsFollowsWithoutAGap) {
    play({ { 1, atrac() ? 1 : 8, 0, 1 }, { 2, 0, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 } });
    const int over = atrac() ? 2 : 3;
    for (int i = 0; i <= over; i++) {
        ASSERT_EQ(told().current_buffer, 0) << "update " << i;
        update();
    }
    ASSERT_EQ(told().current_buffer, 1);
    if (atrac())
        params<SceNgsAT9Params>()->buffer_params[1].bytes_count = 2 * SUPERFRAME;
    else
        params<SceNgsPlayerParams>()->buffer_params[1].bytes_count = 2048;
    const int before = told().samples_generated_since_key_on;
    const auto heard = update();
    if (atrac())
        EXPECT_EQ(told().samples_generated_since_key_on, before + GRAIN * 2);
    else
        EXPECT_EQ(heard, SECOND);
}

// a quick save taken between any two updates, so within a superframe too, goes on as if nothing had happened
TEST_P(NgsChain, ASaveBetweenAnyTwoUpdatesGoesOnTheSame) {
    const auto run = [&](const int saved_at) {
        if (atrac())
            play({ { 1, 2, 1, 1 }, { 2, 3, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 } });
        else
            play({ { 1, 8, 1, 1 }, { 2, 8, 0, -1 }, { 0, 0, 0, -1 }, { 0, 0, 0, -1 } });
        std::vector<int> seen;
        for (int i = 0; i < 30; i++) {
            if (i == saved_at) {
                const ngs::Module &module = *voice->rack->modules[0];
                std::vector<uint8_t> bytes;
                module.capture_logical_state(voice->datas[0], bytes);
                EXPECT_TRUE(module.restore_logical_state(voice->datas[0], bytes));
            }
            const auto heard = update();
            seen.insert(seen.end(), { heard.first, heard.second, told().current_buffer, told().current_byte_position_in_buffer,
                told().bytes_consumed_since_key_on, static_cast<int>(voice->state) });
        }
        return seen;
    };
    const auto whole = run(-1);
    for (int i = 0; i < 30; i++)
        ASSERT_EQ(run(i), whole) << "saved before update " << i;
}

INSTANTIATE_TEST_SUITE_P(Voices, NgsChain, testing::Bool(), [](const auto &kind) { return kind.param ? "Atrac9" : "Player"; });

} // namespace
