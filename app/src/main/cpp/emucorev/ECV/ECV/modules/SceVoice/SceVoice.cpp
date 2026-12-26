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

#include <module/module.h>

#include <np/state.h>

#include <mutex>

struct SceVoicePortParam {
    int32_t type;
    uint16_t threshold;
    uint16_t muted;
    float volume;
    uint32_t rate_or_buffer; // of a voice port the bit rate
    uint32_t more[2];
};
static_assert(sizeof(SceVoicePortParam) == 0x18);

struct SceVoiceBasePortInfo {
    int32_t type;
    int32_t state;
    uint32_t edges; // left as the game gave it, like on the console
    uint32_t bytes;
    uint32_t frame_size;
    uint16_t edge_count;
    uint16_t reserved;
};
static_assert(sizeof(SceVoiceBasePortInfo) == 0x18);

static np::Voice::Port port_of(const SceVoicePortParam &param) {
    np::Voice::Port port;
    port.type = param.type;
    port.muted = param.muted;
    port.volume = param.volume;
    if (param.type == np::Voice::IN_VOICE || param.type == np::Voice::OUT_VOICE)
        port.bit_rate = param.rate_or_buffer;
    return port;
}

template <typename F>
static uint32_t with_port(np::Voice &voice, const uint32_t id, const void *argument, F &&work) {
    np::Voice::Port *port = nullptr;
    const uint32_t error = voice.find(id, port);
    if (error && error != np::Voice::UNKNOWN_PORT)
        return error;
    if (!argument)
        return np::Voice::INVALID_ARGUMENT;
    if (!error)
        work(*port);
    return error;
}

template <typename F>
static uint32_t with_all(np::Voice &voice, F &&work) {
    if (!voice.inited)
        return np::Voice::NOT_STARTED;
    for (np::Voice::Port &port : voice.ports)
        if (port.type != np::Voice::FREE)
            work(port);
    return 0;
}

template <typename F>
static int voice_call(EmuEnvState &emuenv, const char *export_name, F &&call) {
    const std::lock_guard<std::mutex> lock(emuenv.np.mutex);
    const uint32_t result = call(emuenv.np.offline.voice);
    return result ? RET_ERROR(result) : 0;
}

EXPORT(int, sceVoiceCheckTopology) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return voice.inited ? 0 : np::Voice::NOT_STARTED;
    });
}

EXPORT(int, sceVoiceConnectIPortToOPort, uint32_t in, uint32_t out) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return voice.join(in, out, true);
    });
}

EXPORT(int, sceVoiceCreatePort, uint32_t *id, const SceVoicePortParam *param) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        if (!voice.inited)
            return np::Voice::NOT_STARTED;
        if (!id || !param)
            return np::Voice::INVALID_ARGUMENT;
        return voice.create(*id, port_of(*param));
    });
}

EXPORT(int, sceVoiceDeletePort, uint32_t id) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return voice.remove(id);
    });
}

EXPORT(int, sceVoiceDisconnectIPortFromOPort, uint32_t in, uint32_t out) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return voice.join(in, out, false);
    });
}

EXPORT(int, sceVoiceEnd) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return voice.end();
    });
}

EXPORT(int, sceVoiceGetBitRate, uint32_t id, uint32_t *rate) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, rate, [&](const np::Voice::Port &port) { *rate = port.bit_rate; });
    });
}

EXPORT(int, sceVoiceGetMuteFlag, uint32_t id, uint16_t *muted) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, muted, [&](const np::Voice::Port &port) { *muted = port.muted; });
    });
}

EXPORT(int, sceVoiceGetPortAttr) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceVoiceGetPortInfo, uint32_t id, SceVoiceBasePortInfo *info) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, info, [&](const np::Voice::Port &port) {
            info->type = port.type;
            info->state = voice.state(port);
            info->bytes = 0;
            info->frame_size = 0;
        });
    });
}

EXPORT(int, sceVoiceGetResourceInfo) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceVoiceGetVolume, uint32_t id, float *volume) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, volume, [&](const np::Voice::Port &port) { *volume = port.volume; });
    });
}

EXPORT(int, sceVoiceInit, const void *param, uint32_t version) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return param ? voice.init() : voice.inited ? np::Voice::ALREADY_STARTED : np::Voice::INVALID_ARGUMENT;
    });
}

EXPORT(int, sceVoicePausePort, uint32_t id) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, &id, [](np::Voice::Port &port) { port.paused = true; });
    });
}

EXPORT(int, sceVoicePausePortAll) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_all(voice, [](np::Voice::Port &port) { port.paused = true; });
    });
}

EXPORT(int, sceVoiceReadFromOPort, uint32_t id, void *data, uint32_t *size) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        if (!voice.inited)
            return np::Voice::NOT_STARTED;
        if (id >= np::Voice::MOST_PORTS)
            return np::Voice::INVALID_ID;
        if (!data || !size)
            return np::Voice::INVALID_ARGUMENT;
        *size = 0; // nobody speaks
        np::Voice::Port *port;
        if (const uint32_t error = voice.find(id, port))
            return error;
        return port->type == np::Voice::OUT_DEVICE ? np::Voice::INVALID_ARGUMENT : 0;
    });
}

EXPORT(int, sceVoiceResetPort, uint32_t id) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, &id, [](np::Voice::Port &) {});
    });
}

EXPORT(int, sceVoiceResumePort, uint32_t id) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, &id, [](np::Voice::Port &port) { port.paused = false; });
    });
}

EXPORT(int, sceVoiceResumePortAll) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_all(voice, [](np::Voice::Port &port) { port.paused = false; });
    });
}

EXPORT(int, sceVoiceSetBitRate, uint32_t id, uint32_t rate) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, &id, [&](np::Voice::Port &port) { port.bit_rate = rate; });
    });
}

EXPORT(int, sceVoiceSetMuteFlag, uint32_t id, uint32_t muted) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, &id, [&](np::Voice::Port &port) { port.muted = static_cast<uint16_t>(muted); });
    });
}

EXPORT(int, sceVoiceSetMuteFlagAll, uint32_t muted) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_all(voice, [&](np::Voice::Port &port) { port.muted = static_cast<uint16_t>(muted); });
    });
}

EXPORT(int, sceVoiceSetPortAttr) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceVoiceSetVolume, uint32_t id, float volume) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, &id, [&](np::Voice::Port &port) { port.volume = volume; });
    });
}

EXPORT(int, sceVoiceStart) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return voice.run(true);
    });
}

EXPORT(int, sceVoiceStop) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return voice.run(false);
    });
}

EXPORT(int, sceVoiceUpdatePort, uint32_t id, const SceVoicePortParam *param) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, param, [&](np::Voice::Port &port) {
            const uint64_t joined = port.joined;
            const int32_t type = port.type;
            port = port_of(*param);
            port.type = type;
            port.joined = joined;
        });
    });
}

EXPORT(int, sceVoiceWriteToIPort, uint32_t id, const void *data, uint32_t *size) {
    return voice_call(emuenv, export_name, [&](np::Voice &voice) -> uint32_t {
        return with_port(voice, id, data && size ? data : nullptr, [](np::Voice::Port &) {}); // all of it is taken
    });
}
