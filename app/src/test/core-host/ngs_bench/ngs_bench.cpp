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

// NGS processing-path benchmark. Builds a representative voice graph with the real NGS code (rack/voice/patch setup,
// scheduler, player incl. HE-ADPCM and rate conversion, equalizer, envelope, reverb, compressor, master output) on
// guest memory held in a host buffer, runs sceNgsSystemUpdate's scheduler update repeatedly and reports
//   * the time per update (median / mean), and
//   * a checksum plus an optional float dump of the master mix, so a change of the processing code can be compared
//     with the output it produced before (--dump FILE writes it, --compare FILE reports the largest difference).
// Not a gtest: it is timing and comparison tooling for the NGS hot path.
#include <ngs/modules/compressor.h>
#include <ngs/modules/envelope.h>
#include <ngs/modules/equalizer.h>
#include <ngs/modules/mixer.h>
#include <ngs/modules/player.h>
#include <ngs/modules/reverb.h>
#include <ngs/scheduler.h>
#include <ngs/state.h>
#include <ngs/system.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

extern const unsigned ngs_bench_guest_bytes;
const unsigned ngs_bench_guest_bytes = 256u << 20;

namespace {

struct Options {
    int voices = 32;
    int updates = 600;
    int warmup = 60;
    int granularity = 512;
    bool eq_active = true;
    bool reverb = true;
    bool compressor = true;
    bool resample = true;
    bool adpcm = true;
    bool envelope = true;
    std::string dump_path;
    std::string compare_path;
};

struct Arena {
    MemState &mem;
    Address next = 0x10000;
    Address alloc(const uint32_t size, const uint32_t align = 64) {
        next = (next + align - 1) & ~(align - 1);
        const Address result = next;
        next += size;
        return result;
    }
};

struct Rng {
    uint32_t state = 0x1234567u;
    uint32_t next() {
        state = state * 1664525u + 1013904223u;
        return state >> 8;
    }
    float unit() { return static_cast<float>(next() & 0xFFFF) / 32768.0f - 1.0f; }
};

ngs::Voice *voice_of(ngs::Rack *rack, const MemState &mem, const size_t index) {
    return rack->voices[index].get(mem);
}

template <typename T>
T *module_params(ngs::Voice *voice, const MemState &mem, const size_t module_index) {
    return voice->datas[module_index].info.data.cast<T>().get(mem);
}

ngs::Rack *make_rack(ngs::State &state, Arena &arena, MemState &mem, ngs::System *system, ngs::VoiceDefinition *definition,
    const int voice_count, const int channels, const int patches_per_output) {
    SceNgsRackDescription description{};
    description.definition = Ptr<ngs::VoiceDefinition>(static_cast<Address>(reinterpret_cast<const uint8_t *>(definition) - mem.memory.get()));
    description.voice_count = voice_count;
    description.channels_per_voice = channels;
    description.max_patches_per_input = 8;
    description.patches_per_output = patches_per_output;
    const uint32_t size = ngs::Rack::get_required_memspace_size(mem, &description) + 4096;
    SceNgsBufferInfo info{};
    info.data = Ptr<void>(arena.alloc(size));
    info.size = size;
    if (!ngs::init_rack(state, mem, system, &info, &description))
        std::abort();
    return info.data.cast<ngs::Rack>().get(mem);
}

void connect(ngs::System *system, const MemState &mem, ngs::Rack *source_rack, const size_t source_index, const int source_output,
    ngs::Rack *dest_rack, const size_t dest_index, const int dest_input, const float gain) {
    SceNgsPatchSetupInfo info{};
    info.source = source_rack->voices[source_index];
    info.source_output_index = source_output;
    info.source_output_subindex = -1;
    info.dest = dest_rack->voices[dest_index];
    info.dest_input_index = dest_input;
    const Ptr<ngs::Patch> patch = system->voice_scheduler.patch(mem, &info);
    if (!patch)
        std::abort();
    ngs::Patch *p = patch.get(mem);
    p->volume_matrix[0][0] = gain;
    p->volume_matrix[1][1] = gain;
}

uint64_t hash_floats(const float *data, const size_t count, uint64_t h) {
    for (size_t i = 0; i < count; i++) {
        uint32_t bits;
        std::memcpy(&bits, &data[i], sizeof(bits));
        h = (h ^ bits) * 1099511628211ull;
    }
    return h;
}

} // namespace

#ifdef _WIN32
#include <windows.h>
static LONG WINAPI crash_report(EXCEPTION_POINTERS *info) {
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    std::fprintf(stderr, "crash code %08lx at rva %llx (image base %llx) access address %llx\n", info->ExceptionRecord->ExceptionCode,
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress) - base),
        static_cast<unsigned long long>(base), static_cast<unsigned long long>(info->ExceptionRecord->NumberParameters > 1 ? info->ExceptionRecord->ExceptionInformation[1] : 0));
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

int main(int argc, char **argv) {
#ifdef _WIN32
    SetUnhandledExceptionFilter(crash_report);
#endif
    Options opt;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        const auto next_int = [&](int &v) { if (i + 1 < argc) v = std::atoi(argv[++i]); };
        if (a == "--voices") next_int(opt.voices);
        else if (a == "--updates") next_int(opt.updates);
        else if (a == "--granularity") next_int(opt.granularity);
        else if (a == "--no-eq") opt.eq_active = false;
        else if (a == "--no-reverb") opt.reverb = false;
        else if (a == "--no-compressor") opt.compressor = false;
        else if (a == "--no-resample") opt.resample = false;
        else if (a == "--no-adpcm") opt.adpcm = false;
        else if (a == "--no-envelope") opt.envelope = false;
        else if (a == "--dump" && i + 1 < argc) opt.dump_path = argv[++i];
        else if (a == "--compare" && i + 1 < argc) opt.compare_path = argv[++i];
        else { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return 2; }
    }

    // 256 MiB of guest address space; pages are only touched when used
    const size_t guest_bytes = ngs_bench_guest_bytes;
    MemState mem;
    mem.memory = Memory(static_cast<uint8_t *>(std::calloc(guest_bytes, 1)), [](uint8_t *p) { std::free(p); });
    Arena arena{ mem };

    ngs::State ngs_state;
    // voice definitions (the guest-visible table sceNgsVoiceDefGet* hands out)
    const Address definitions_addr = arena.alloc(static_cast<uint32_t>(ngs::BussType::BUSS_MAX) * sizeof(ngs::VoiceDefinition));
    ngs::VoiceDefinition *definitions = Ptr<ngs::VoiceDefinition>(definitions_addr).get(mem);
    for (int i = 0; i < static_cast<int>(ngs::BussType::BUSS_MAX); i++) {
        definitions[i].type = static_cast<ngs::BussType>(i);
        definitions[i].output_count = 1;
    }
    definitions[static_cast<int>(ngs::BussType::BUSS_NORMAL_PLAYER)].output_count = 4;

    SceNgsSystemInitParams sys_params{};
    sys_params.max_racks = 8;
    sys_params.max_voices = 256;
    sys_params.granularity = opt.granularity;
    sys_params.sample_rate = 48000;
    const uint32_t sys_size = sizeof(ngs::System) + 4096;
    const Ptr<void> sys_mem(arena.alloc(sys_size));
    if (!ngs::init_system(ngs_state, mem, &sys_params, sys_mem, sys_size))
        return 3;
    ngs::System *system = sys_mem.cast<ngs::System>().get(mem);

    ngs::Rack *players = make_rack(ngs_state, arena, mem, system, &definitions[static_cast<int>(ngs::BussType::BUSS_NORMAL_PLAYER)], opt.voices, 2, 2);
    ngs::Rack *reverb_rack = make_rack(ngs_state, arena, mem, system, &definitions[static_cast<int>(ngs::BussType::BUSS_REVERB)], 1, 2, 1);
    ngs::Rack *comp_rack = make_rack(ngs_state, arena, mem, system, &definitions[static_cast<int>(ngs::BussType::BUSS_COMPRESSOR)], 1, 2, 1);
    ngs::Rack *master_rack = make_rack(ngs_state, arena, mem, system, &definitions[static_cast<int>(ngs::BussType::BUSS_MASTER)], 1, 2, 1);

    // audio sources (4 s each, looped): PCM stereo, PCM mono, HE-ADPCM stereo
    Rng rng;
    const uint32_t src_frames = 48000 * 4;
    const auto make_pcm = [&](const int channels, const float freq) {
        const uint32_t bytes = src_frames * channels * 2;
        const Address addr = arena.alloc(bytes);
        int16_t *p = Ptr<int16_t>(addr).get(mem);
        for (uint32_t f = 0; f < src_frames; f++) {
            for (int c = 0; c < channels; c++) {
                const float v = 0.35f * std::sin(6.2831853f * freq * (1.0f + 0.1f * c) * f / 48000.0f) + 0.1f * rng.unit();
                p[f * channels + c] = static_cast<int16_t>(v * 16000.0f);
            }
        }
        return std::pair<Address, uint32_t>(addr, bytes);
    };
    const auto make_adpcm = [&]() {
        const uint32_t frames_per_ch = src_frames / 28;
        const uint32_t bytes = frames_per_ch * 16 * 2;
        const Address addr = arena.alloc(bytes);
        uint8_t *p = Ptr<uint8_t>(addr).get(mem);
        for (uint32_t i = 0; i < frames_per_ch * 2; i++) {
            uint8_t *frame = p + i * 16;
            const uint32_t coef = 1 + (rng.next() % 3);
            const uint32_t shift = 8 + (rng.next() % 3);
            frame[0] = static_cast<uint8_t>(((coef & 0xF) << 4) | shift);
            frame[1] = 0;
            for (int b = 2; b < 16; b++)
                frame[b] = static_cast<uint8_t>(rng.next());
        }
        return std::pair<Address, uint32_t>(addr, bytes);
    };
    const auto pcm_stereo = make_pcm(2, 440.0f);
    const auto pcm_mono = make_pcm(1, 523.0f);
    const auto adpcm = make_adpcm();

    constexpr size_t kPlayer = 0, kEqInsert = 3, kEnvelope = 4;
    for (int v = 0; v < opt.voices; v++) {
        ngs::Voice *voice = voice_of(players, mem, v);
        auto *pp = module_params<SceNgsPlayerParams>(voice, mem, kPlayer);
        std::memset(pp, 0, sizeof(*pp));
        pp->descriptor.id = SCE_NGS_PLAYER_PARAMS_STRUCT_ID;
        pp->descriptor.size = sizeof(SceNgsPlayerParams);
        const int kind = v % 6; // 0,1: stereo PCM, 2: mono PCM, 3: ADPCM, 4: 44.1 kHz stereo, 5: mono 32 kHz
        std::pair<Address, uint32_t> src = pcm_stereo;
        pp->channels = 2;
        pp->type = ParameterAudioTypePCM;
        pp->playback_frequency = 48000.0f;
        if (kind == 2 || (kind == 5 && opt.resample)) {
            src = pcm_mono;
            pp->channels = 1;
        } else if (kind == 3 && opt.adpcm) {
            src = adpcm;
            pp->type = ParameterAudioTypeADPCM;
        }
        if (opt.resample && kind == 4)
            pp->playback_frequency = 44100.0f;
        if (opt.resample && kind == 5)
            pp->playback_frequency = 32000.0f;
        pp->playback_scalar = 1.0f;
        const_cast<Ptr<void> &>(pp->buffer_params[0].buffer) = Ptr<void>(src.first);
        pp->buffer_params[0].bytes_count = static_cast<SceInt32>(src.second);
        const_cast<SceInt16 &>(pp->buffer_params[0].loop_count) = -1;
        pp->buffer_params[0].next_buffer_index = 0;
        pp->start_buffer = 0;

        // equalizer (insert): two active bands on every third voice
        if (opt.eq_active && v % 3 == 0) {
            auto *eq = module_params<SceNgsParamEqParams>(voice, mem, kEqInsert);
            std::memset(eq, 0, sizeof(*eq));
            eq->desc.id = SCE_NGS_PARAM_EQ_STRUCT_ID;
            eq->desc.size = sizeof(SceNgsParamEqParams);
            eq->filter[0] = { SCE_NGS_FILTER_LOWPASS_RESONANT, 9000.0f, 0.8f, 0.0f };
            eq->filter[1] = { SCE_NGS_FILTER_PEAK, 1200.0f, 1.2f, 4.0f };
        }
        if (opt.envelope && v % 2 == 0) {
            auto *env = module_params<SceNgsEnvelopeParams>(voice, mem, kEnvelope);
            std::memset(env, 0, sizeof(*env));
            env->desc.id = SCE_NGS_ENVELOPE_PARAMS_STRUCT_ID;
            env->desc.size = sizeof(SceNgsEnvelopeParams);
            env->uNumPoints = 2;
            env->envelopePoints[0] = { 400, 1.0f, SCE_NGS_ENVELOPE_LINEAR };
            env->envelopePoints[1] = { 0, 0.8f, SCE_NGS_ENVELOPE_LINEAR };
            env->uReleaseMsecs = 100;
            env->nLoopEnd = -1;
        }
    }

    // reverb and compressor parameters
    ngs::Voice *reverb_voice = voice_of(reverb_rack, mem, 0);
    {
        auto *rp = module_params<SceNgsReverbParams>(reverb_voice, mem, 1);
        std::memset(rp, 0, sizeof(*rp));
        rp->desc.id = SCE_NGS_REVERB_PARAMS_STRUCT_ID;
        rp->desc.size = sizeof(SceNgsReverbParams);
        rp->fRoom = -1000.0f;
        rp->fRoomHF = -200.0f;
        rp->fDecayTime = 1.49f;
        rp->fDecayHFRatio = 0.83f;
        rp->fReflections = -2602.0f;
        rp->fReflectionsDelay = 0.007f;
        rp->fReverb = 200.0f;
        rp->fReverbDelay = 0.011f;
        rp->fDiffusion = 100.0f;
        rp->fDensity = 100.0f;
        rp->fHFReference = 5000.0f;
        rp->fEarlyReflectionScalar = 1.0f;
        rp->fLFReference = 250.0f;
        rp->eEarlyReflectionPattern[1] = SCE_NGS_REVERB_ROOM1_RIGHT;
    }
    ngs::Voice *comp_voice = voice_of(comp_rack, mem, 0);
    {
        auto *cp = module_params<SceNgsCompressorParams>(comp_voice, mem, 1);
        std::memset(cp, 0, sizeof(*cp));
        cp->desc.id = SCE_NGS_COMPRESSOR_PARAMS_STRUCT_ID;
        cp->desc.size = sizeof(SceNgsCompressorParams);
        cp->fRatio = 4.0f;
        cp->fThreshold = -18.0f;
        cp->fAttack = 0.005f;
        cp->fRelease = 0.1f;
        cp->fMakeupGain = 3.0f;
        cp->nStereoLink = SCE_NGS_COMPRESSOR_STEREO_LINK_ON;
        cp->nPeakMode = SCE_NGS_COMPRESSOR_PEAK_MODE;
        cp->fSoftKnee = 6.0f;
    }

    // routing: players -> (compressor ->) master, every other player output 1 -> reverb -> master
    const bool use_comp = opt.compressor;
    for (int v = 0; v < opt.voices; v++) {
        if (use_comp)
            connect(system, mem, players, v, 0, comp_rack, 0, 0, 0.03f);
        else
            connect(system, mem, players, v, 0, master_rack, 0, 0, 0.03f);
        if (opt.reverb && v % 2 == 0)
            connect(system, mem, players, v, 1, reverb_rack, 0, 0, 0.04f);
    }
    if (use_comp)
        connect(system, mem, comp_rack, 0, 0, master_rack, 0, 0, 1.0f);
    if (opt.reverb)
        connect(system, mem, reverb_rack, 0, 0, master_rack, 0, 0, 1.0f);

    // key on: the effect and master voices first so the scheduler orders sources before their destinations
    ngs::VoiceScheduler &scheduler = system->voice_scheduler;
    scheduler.play(mem, voice_of(master_rack, mem, 0));
    if (use_comp)
        scheduler.play(mem, comp_voice);
    if (opt.reverb)
        scheduler.play(mem, reverb_voice);
    for (int v = 0; v < opt.voices; v++)
        scheduler.play(mem, voice_of(players, mem, v));

    // No guest thread exists on the host: the update never reaches a callback, so the kernel state is only passed through.
    alignas(64) static unsigned char kernel_storage[64];
    KernelState &kern = *reinterpret_cast<KernelState *>(kernel_storage);

    ngs::Voice *master = voice_of(master_rack, mem, 0);
    std::vector<double> times;
    times.reserve(opt.updates);
    uint64_t checksum = 1469598103934665603ull;
    std::vector<float> dump;
    std::vector<float> reference;
    if (!opt.compare_path.empty()) {
        if (FILE *f = std::fopen(opt.compare_path.c_str(), "rb")) {
            std::fseek(f, 0, SEEK_END);
            const long n = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            reference.resize(static_cast<size_t>(n) / sizeof(float));
            if (std::fread(reference.data(), sizeof(float), reference.size(), f) != reference.size())
                reference.clear();
            std::fclose(f);
        }
    }
    float peak = 0.0f;
    double max_diff = 0.0;
    size_t compared = 0;
    size_t cursor = 0;

    for (int u = 0; u < opt.warmup + opt.updates; u++) {
        const auto t0 = std::chrono::steady_clock::now();
        scheduler.update(kern, mem, 1);
        const auto t1 = std::chrono::steady_clock::now();
        const float *mix = reinterpret_cast<const float *>(master->inputs.inputs[0].data());
        const size_t count = static_cast<size_t>(opt.granularity) * 2;
        // the master input holds the final float mix (the output module converts it to S16 from there)
        checksum = hash_floats(mix, count, checksum);
        for (size_t i = 0; i < count; i++)
            peak = std::max(peak, std::fabs(mix[i]));
        if (!opt.dump_path.empty())
            dump.insert(dump.end(), mix, mix + count);
        if (!reference.empty()) {
            for (size_t i = 0; i < count && cursor + i < reference.size(); i++)
                max_diff = std::max(max_diff, std::fabs(static_cast<double>(mix[i]) - reference[cursor + i]));
            compared += count;
            cursor += count;
        }
        if (u >= opt.warmup)
            times.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
    }

    std::sort(times.begin(), times.end());
    double sum = 0.0;
    for (const double t : times)
        sum += t;
    std::printf("voices=%d granularity=%d updates=%d\n", opt.voices, opt.granularity, opt.updates);
    std::printf("update us: min %.1f median %.1f mean %.1f p95 %.1f max %.1f\n", times.front(), times[times.size() / 2],
        sum / times.size(), times[static_cast<size_t>(times.size() * 0.95)], times.back());
    std::printf("checksum %016llx  peak %.4f  queued voices %zu\n", static_cast<unsigned long long>(checksum), static_cast<double>(peak), scheduler.queue.size());
    if (!opt.dump_path.empty()) {
        if (FILE *f = std::fopen(opt.dump_path.c_str(), "wb")) {
            std::fwrite(dump.data(), sizeof(float), dump.size(), f);
            std::fclose(f);
        }
    }
    if (!reference.empty())
        std::printf("compared %zu floats, max abs difference %.9g\n", compared, max_diff);
    return 0;
}
