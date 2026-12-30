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

#include "../SceVideodec/state_snapshot.h"
#include "player_snapshot.h"

#include <codec/state.h>
#include <io/functions.h>
#include <kernel/state.h>

#include <util/lock_and_find.h>
#include <util/log.h>

#include <algorithm>
#include <functional>
#include <map>
#include <optional>

// Defines stop/pause behaviour. If true, GetVideo/AudioData will return false when stopped.
constexpr bool REJECT_DATA_ON_PAUSE = true;

// Uses a catchup video style if lag causes the video to go behind.
constexpr bool CATCHUP_VIDEO_PLAYBACK = true;

/*
typedef Ptr<void> (*SceAvPlayerAllocator)(uint32_t arguments, uint32_t alignment, uint32_t size);
typedef void (*SceAvPlayerDeallocator)(uint32_t arguments, Ptr<void> memory);

typedef int32_t (*SceAvPlayerOpenFile)(uint32_t arguments, Ptr<const char> filename);
typedef int32_t (*SceAvPlayerCloseFile)(uint32_t arguments);
typedef int32_t (*SceAvPlayerReadFile)(uint32_t arguments, Ptr<uint8_t> buffer, uint64_t offset, uint32_t size);
typedef uint64_t (*SceAvPlayerGetFileSize)(uint32_t arguments);

typedef void (*SceAvPlayerEventCallback)(uint32_t arguments, int32_t event_id, int32_t source_id, Ptr<void> event_data);
*/

struct PlayerInfoState;
typedef std::shared_ptr<PlayerInfoState> PlayerPtr;
typedef std::map<SceUID, PlayerPtr> PlayerStates;

struct AvPlayerState {
    std::mutex mutex;
    PlayerStates players;
};

struct SceAvPlayerMemoryAllocator {
    uint32_t user_data = 0;

    // All of these should be cast to SceAvPlayerAllocator or SceAvPlayerDeallocator types.
    Ptr<void> general_allocator;
    Ptr<void> general_deallocator;
    Ptr<void> texture_allocator;
    Ptr<void> texture_deallocator;
};

struct SceAvPlayerFileManager {
    uint32_t user_data = 0;

    // Cast to SceAvPlayerOpenFile, SceAvPlayerCloseFile, SceAvPlayerReadFile and SceAvPlayerGetFileSize.
    Ptr<void> open_file;
    Ptr<void> close_file;
    Ptr<void> read_file;
    Ptr<void> file_size;
};

struct SceAvPlayerEventManager {
    uint32_t user_data = 0;

    // Cast to SceAvPlayerEventCallback.
    Ptr<void> event_callback;
};

struct PlayerInfoState {
    // Games ask for video and audio from different threads; both share the demuxer and the packet queues.
    // Never held while a guest callback runs.
    std::mutex mutex;
    PlayerState player;

    // Framebuffer count is defined in info. I'm being safe now and forcing it to 4 (even though its usually 2).
    constexpr static uint32_t RING_BUFFER_COUNT = 4;

    uint32_t video_buffer_ring_index = 0;
    uint32_t video_buffer_size = 0;
    std::array<Ptr<uint8_t>, RING_BUFFER_COUNT> video_buffer;

    uint32_t audio_buffer_ring_index = 0;
    uint32_t audio_buffer_size = 0;
    std::array<Ptr<uint8_t>, RING_BUFFER_COUNT> audio_buffer;

    bool paused = false;

    // Where the open films came from: the name the game gave, by the file on the host.
    struct Film {
        std::string path;
        bool read_by_game = false;
    };
    std::map<std::string, Film> films;
    std::string being_read; // the file open_film writes now
    bool in_use(const std::string &host) const {
        return player.video_playing == host || std::ranges::find(player.videos_queue, host) != player.videos_queue.end();
    }

    // From a loaded state, until the game asks for the first time (its own callbacks may be needed to read the files).
    std::vector<Film> to_reopen;
    bool reopening = false;
    bool reopen_playing = false; // the first of them is the one on the screen
    int64_t reopen_video = PlayerState::no_position;
    int64_t reopen_audio = PlayerState::no_position;

    uint64_t last_frame_time = 0;
    SceAvPlayerMemoryAllocator memory_allocator;
    SceAvPlayerFileManager file_manager;
    SceAvPlayerEventManager event_manager;
};

enum class DebugLevel {
    NONE,
    INFO,
    WARNINGS,
    ALL,
};

struct SceAvPlayerInfo {
    SceAvPlayerMemoryAllocator memory_allocator;
    SceAvPlayerFileManager file_manager;
    SceAvPlayerEventManager event_manager;
    DebugLevel debug_level;
    uint32_t base_priority;
    int32_t frame_buffer_count;
    int32_t auto_start;
    uint32_t unknown0;
};

struct SceAvPlayerAudio {
    uint16_t channels;
    uint16_t unknown;
    uint32_t sample_rate;
    uint32_t size;
    char language[4];
};

struct SceAvPlayerVideo {
    uint32_t width;
    uint32_t height;
    float aspect_ratio;
    char language[4];
};

struct SceAvPlayerTextPosition {
    uint16_t top;
    uint16_t left;
    uint16_t bottom;
    uint16_t right;
};

struct SceAvPlayerTimedText {
    char language[4];
    uint16_t text_size;
    uint16_t font_size;
    SceAvPlayerTextPosition position;
};

union SceAvPlayerStreamDetails {
    SceAvPlayerAudio audio;
    SceAvPlayerVideo video;
    SceAvPlayerTimedText text;
};

struct SceAvPlayerFrameInfo {
    Ptr<uint8_t> data;
    uint32_t unknown;
    uint64_t timestamp;
    SceAvPlayerStreamDetails stream_details;
};

enum class MediaType {
    VIDEO,
    AUDIO,
};

struct SceAvPlayerStreamInfo {
    MediaType stream_type;
    uint32_t unknown;
    SceAvPlayerStreamDetails stream_details;
};

enum SceAvPlayerErrorCode : uint32_t {
    SCE_AVPLAYER_ERROR_ILLEGAL_ADDR = 0x806a0001,
    SCE_AVPLAYER_ERROR_INVALID_ARGUMENT = 0x806a0002,
    SCE_AVPLAYER_ERROR_NOT_ENOUGH_MEMORY = 0x806a0003,
    SCE_AVPLAYER_ERROR_INVALID_EVENT = 0x806a0004,
    SCE_AVPLAYER_WAR_FILE_NONINTERLEAVED = 0x806a00a0,
    SCE_AVPLAYER_WAR_LOOPING_BACK = 0x806a00a1,
    SCE_AVPLAYER_WAR_JUMP_COMPLETE = 0x806a00a3
};

enum SceAvPlayerState {
    SCE_AVPLAYER_STATE_UNKNOWN = 0,
    SCE_AVPLAYER_STATE_STOP = 1,
    SCE_AVPLAYER_STATE_READY = 2,
    SCE_AVPLAYER_STATE_PLAY = 3,
    SCE_AVPLAYER_STATE_PAUSE = 4,
    SCE_AVPLAYER_STATE_BUFFERING = 5,
    SCE_AVPLAYER_TIMED_TEXT_DELIVERY = 16,
    SCE_AVPLAYER_WARNING_ID = 32,
    SCE_AVPLAYER_ENCRYPTION = 48
};

static inline uint64_t current_time() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::high_resolution_clock::now().time_since_epoch())
        .count();
}

// The other thread may be decoding a whole video frame: let its core go to somebody else meanwhile.
static std::unique_lock<std::mutex> lock_player(const PlayerPtr &player) {
    std::unique_lock<std::mutex> lock(player->mutex, std::try_to_lock);
    if (!lock) {
        guest_sched_release_for_block();
        lock.lock();
    }
    return lock;
}

static Ptr<uint8_t> get_buffer(const PlayerPtr &player, MediaType media_type,
    MemState &mem, uint32_t size, bool new_frame = true) {
    uint32_t &buffer_size = media_type == MediaType::VIDEO ? player->video_buffer_size : player->audio_buffer_size;
    uint32_t &ring_index = media_type == MediaType::VIDEO ? player->video_buffer_ring_index : player->audio_buffer_ring_index;
    auto &buffers = media_type == MediaType::VIDEO ? player->video_buffer : player->audio_buffer;

    if (buffer_size < size) {
        buffer_size = size;
        for (uint32_t a = 0; a < PlayerInfoState::RING_BUFFER_COUNT; a++) {
            if (buffers[a])
                free(mem, buffers[a]);
            std::string alloc_name = fmt::format("AvPlayer {} Media Ring {}",
                media_type == MediaType::VIDEO ? "Video" : "Audio", a);

            buffers[a] = alloc(mem, size, alloc_name.c_str());
        }
    }

    if (new_frame)
        ring_index++;
    Ptr<uint8_t> buffer = buffers[ring_index % PlayerInfoState::RING_BUFFER_COUNT];
    return buffer;
}

static void run_event_callback(EmuEnvState &emuenv, const ThreadStatePtr &thread, const PlayerPtr &player_info, uint32_t event_id, uint32_t source_id, Ptr<void> event_data) {
    if (player_info->event_manager.event_callback) {
        thread->run_callback(player_info->event_manager.event_callback.address(), { player_info->event_manager.user_data, event_id, source_id, event_data.address() });
    }
}

// The file of a film on the host. A game that keeps its films in an archive of its own reads it for us, into a file of the cache.
static std::optional<std::string> open_film(EmuEnvState &emuenv, AvPlayerState &state, const ThreadStatePtr &thread, const PlayerPtr &player_info, const std::string &path, bool read_by_game, Address guest_path = 0) {
    const auto &files = player_info->file_manager;
    const auto file_path = expand_path(emuenv.io, path.c_str(), emuenv.vita_fs_path);
    const auto remember = [&](const std::string &host, bool by_game) {
        const auto player_lock = lock_player(player_info);
        std::erase_if(player_info->films, [&](const auto &film) { return !player_info->in_use(film.first); });
        player_info->films[host] = { path, by_game };
    };
    if ((fs_utils::is_there(file_path) && !read_by_game) || !files.open_file || !files.close_file || !files.read_file || !files.file_size) {
        remember(file_path.string(), false);
        return file_path.string();
    }

    fs::create_directories(emuenv.cache_path);
    // a film that is still playing or waiting keeps its file
    std::string host;
    {
        const std::lock_guard<std::mutex> lock(state.mutex);
        for (uint32_t number = 0; host.empty(); number++) {
            const std::string name = (emuenv.cache_path / (number ? fmt::format("temp_vita_media_{}.mp4", number) : "temp_vita_media.mp4")).string();
            const bool taken = std::ranges::any_of(state.players, [&](const auto &entry) {
                const std::lock_guard<std::mutex> player_lock(entry.second->mutex);
                return entry.second->in_use(name) || entry.second->being_read == name;
            });
            if (!taken)
                host = name;
        }
        const std::lock_guard<std::mutex> player_lock(player_info->mutex);
        player_info->being_read = host;
    }

    fs::ofstream temp_file(host, std::ios::out | std::ios::binary);
    const uint32_t buffer_size = KiB(512);
    const Address buf = alloc(emuenv.mem, buffer_size + static_cast<uint32_t>(path.size()) + 1, "AvPlayer buffer");
    const auto buf_ptr = Ptr<char>(buf).get(emuenv.mem);
    const Address name = guest_path ? guest_path : buf + buffer_size;
    std::memcpy(buf_ptr + buffer_size, path.c_str(), path.size() + 1);
    thread->run_callback(files.open_file.address(), { files.user_data, name });
    // TODO: support file_size > 4GB (callback function returns uint64_t, but I dont know how to get high dword of uint64_t)
    const uint32_t file_size = thread->run_callback(files.file_size.address(), { files.user_data });
    for (uint32_t offset = 0; offset < file_size;) {
        const auto size = std::min(buffer_size, file_size - offset);
        // zero in 5 parameter means high dword of uint64_t parameter. see previous todo
        thread->run_callback(files.read_file.address(), { files.user_data, buf, offset, 0, size });
        temp_file.write(buf_ptr, size);
        offset += size;
    }
    free(emuenv.mem, buf);
    temp_file.close();
    thread->run_callback(files.close_file.address(), { files.user_data });
    boost::system::error_code size_error; // no room for the copy: the film is left out, nothing is thrown
    const bool whole = fs::file_size(host, size_error) == file_size && !size_error;
    if (whole)
        remember(host, true);
    else
        LOG_ERROR("File is corrupted or incomplete: {}", host);
    const auto player_lock = lock_player(player_info);
    if (!whole) {
        player_info->being_read.clear();
        return std::nullopt;
    }
    return host;
}

// The first question of a game after a load: the films that were open when the state was saved are opened again.
static void reopen_films(EmuEnvState &emuenv, AvPlayerState &state, SceUID thread_id, const PlayerPtr &player_info) {
    std::vector<PlayerInfoState::Film> films;
    {
        const auto player_lock = lock_player(player_info);
        if (player_info->to_reopen.empty() || player_info->reopening)
            return;
        player_info->reopening = true; // the callbacks of the game run without the lock
        films = player_info->to_reopen;
    }
    const auto thread = emuenv.kernel.get_thread(thread_id);
    std::vector<std::string> hosts;
    for (const auto &film : films) {
        const auto host = open_film(emuenv, state, thread, player_info, film.path, film.read_by_game);
        const auto player_lock = lock_player(player_info);
        auto &player = player_info->player;
        if (host && fs_utils::is_there(*host)) {
            if (hosts.empty() && player_info->reopen_playing) {
                player.resume(*host, player_info->reopen_video, player_info->reopen_audio);
                LOG_INFO("A film goes on after the load: {}", film.path);
                // the picture of before the load stays for its time; without one the first is due at once
                player_info->last_frame_time = current_time();
                if (player_info->reopen_video == PlayerState::no_position && player.video_stream_id >= 0)
                    player_info->last_frame_time -= player.get_framerate_microseconds() + 1;
            } else {
                player.videos_queue.push_back(*host);
            }
        } else {
            LOG_ERROR("A film of the saved state is not there: {}", film.path);
        }
        player_info->being_read.clear();
        hosts.push_back(host.value_or(""));
    }
    const auto player_lock = lock_player(player_info);
    player_info->to_reopen.clear();
    player_info->reopening = false;
}

static PlayerPtr find_player(EmuEnvState &emuenv, SceUID thread_id, SceUID player_handle) {
    // Absent when sceAvPlayerInit was not called in this process.
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return nullptr;
    const PlayerPtr player_info = lock_and_find(player_handle, state->players, state->mutex);
    if (player_info)
        reopen_films(emuenv, *state, thread_id, player_info);
    return player_info;
}

EXPORT(int32_t, sceAvPlayerAddSource, SceUID player_handle, Ptr<const char> path) {
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);

    if (!player_info) {
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    }

    if (!path)
        return RET_ERROR(SCE_AVPLAYER_ERROR_ILLEGAL_ADDR);

    const auto thread = emuenv.kernel.get_thread(thread_id);

    const auto film = open_film(emuenv, *state, thread, player_info, path.get(emuenv.mem), false, path.address());
    if (!film)
        return -1;

    {
        const auto player_lock = lock_player(player_info);
        player_info->player.queue(*film);
        player_info->being_read.clear();
    }
    run_event_callback(emuenv, thread, player_info, SCE_AVPLAYER_STATE_BUFFERING, 0, Ptr<void>(0)); // may be important for sound
    run_event_callback(emuenv, thread, player_info, SCE_AVPLAYER_STATE_READY, 0, Ptr<void>(0));
    return 0;
}

EXPORT(int, sceAvPlayerClose, SceUID player_handle) {
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    const PlayerPtr player_info = lock_and_find(player_handle, state->players, state->mutex);
    if (!player_info)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    const auto thread = emuenv.kernel.get_thread(thread_id);
    run_event_callback(emuenv, thread, player_info, SCE_AVPLAYER_STATE_STOP, 0, Ptr<void>(0));
    {
        const std::lock_guard<std::mutex> lock(state->mutex);
        state->players.erase(player_handle);
    }
    const auto player_lock = lock_player(player_info);
    for (auto *ring : { &player_info->video_buffer, &player_info->audio_buffer })
        for (Ptr<uint8_t> &buffer : *ring) {
            if (buffer)
                free(emuenv.mem, buffer);
            buffer = Ptr<uint8_t>();
        }
    player_info->video_buffer_size = 0;
    player_info->audio_buffer_size = 0;
    return 0;
}

EXPORT(uint64_t, sceAvPlayerCurrentTime, SceUID player_handle) {
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return 0;
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);
    if (!player_info)
        return 0;

    const auto player_lock = lock_player(player_info);
    return player_info->player.last_timestamp;
}

EXPORT(int, sceAvPlayerDisableStream) {
    return UNIMPLEMENTED();
}

EXPORT(int32_t, sceAvPlayerStreamCount, SceUID player_handle) {
    STUBBED("ALWAYS RETURN 2 (VIDEO AND AUDIO)");
    return 2;
}

EXPORT(int32_t, sceAvPlayerEnableStream, SceUID player_handle, uint32_t stream_no) {
    if (player_handle == 0) {
        return SCE_AVPLAYER_ERROR_ILLEGAL_ADDR;
    }
    if (stream_no > (uint32_t)(CALL_EXPORT(sceAvPlayerStreamCount, player_handle))) {
        return SCE_AVPLAYER_ERROR_INVALID_ARGUMENT;
    }
    return UNIMPLEMENTED();
}

EXPORT(bool, sceAvPlayerGetAudioData, SceUID player_handle, SceAvPlayerFrameInfo *frame_info) {
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return false;
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);
    if (!player_info) {
        return false;
    }
    Ptr<uint8_t> buffer;
    const auto player_lock = lock_player(player_info);

    if (player_info->paused) {
        if (REJECT_DATA_ON_PAUSE) {
            return false;
        } else {
            // This is probably incorrect and will make weird noises :P
            buffer = get_buffer(player_info, MediaType::AUDIO, emuenv.mem,
                player_info->player.last_sample_count * sizeof(int16_t) * player_info->player.last_channels, true);
        }
    } else {
        std::vector<int16_t> data = player_info->player.receive_audio();

        if (data.empty())
            return false;

        buffer = get_buffer(player_info, MediaType::AUDIO, emuenv.mem, (uint32_t)data.size() * sizeof(int16_t), false);
        std::memcpy(buffer.get(emuenv.mem), data.data(), data.size() * sizeof(int16_t));
    }

    frame_info->timestamp = player_info->player.last_timestamp;
    frame_info->stream_details.audio.channels = player_info->player.last_channels;
    frame_info->stream_details.audio.sample_rate = player_info->player.last_sample_rate;
    frame_info->stream_details.audio.size = player_info->player.last_channels * player_info->player.last_sample_count * sizeof(int16_t);
    frame_info->data = buffer;

    strcpy(frame_info->stream_details.audio.language, "ENG");
    return true;
}

EXPORT(uint32_t, sceAvPlayerGetStreamInfo, SceUID player_handle, SceUInt32 stream_no, SceAvPlayerStreamInfo *stream_info) {
    if (!stream_info) {
        return SCE_AVPLAYER_ERROR_ILLEGAL_ADDR;
    }
    if (player_handle == 0) {
        return SCE_AVPLAYER_ERROR_ILLEGAL_ADDR;
    }
    STUBBED("ALWAYS SUSPECTS 2 STREAMS: VIDEO AND AUDIO");
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return SCE_AVPLAYER_ERROR_INVALID_ARGUMENT;
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);
    if (!player_info)
        return SCE_AVPLAYER_ERROR_INVALID_ARGUMENT;
    const auto player_lock = lock_player(player_info);
    if (stream_no == 0) { // suspect always two streams: audio and video //first is video
        DecoderSize size = player_info->player.get_size();
        stream_info->stream_type = MediaType::VIDEO;
        stream_info->stream_details.video.width = size.width;
        stream_info->stream_details.video.height = size.height;
        stream_info->stream_details.video.aspect_ratio = static_cast<float>(size.width) / static_cast<float>(size.height);
        strcpy(stream_info->stream_details.video.language, "ENG");
    } else if (stream_no == 1) { // audio
        player_info->player.receive_audio(); // TODO: Get audio info without skipping data frames
        stream_info->stream_type = MediaType::AUDIO;
        stream_info->stream_details.audio.channels = player_info->player.last_channels;
        stream_info->stream_details.audio.sample_rate = player_info->player.last_sample_rate;
        stream_info->stream_details.audio.size = player_info->player.last_channels * player_info->player.last_sample_count * sizeof(int16_t);
        strcpy(stream_info->stream_details.audio.language, "ENG");
    } else {
        return SCE_AVPLAYER_ERROR_INVALID_ARGUMENT;
    }
    return 0;
}

EXPORT(bool, sceAvPlayerGetVideoData, SceUID player_handle, SceAvPlayerFrameInfo *frame_info) {
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return false;
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);
    if (!player_info) {
        return false;
    }

    Ptr<uint8_t> buffer;
    const auto player_lock = lock_player(player_info);

    if (player_info->player.video_playing.empty() || player_info->player.video_stream_id < 0)
        return false;
    DecoderSize size = player_info->player.get_size();

    uint64_t framerate = player_info->player.get_framerate_microseconds();

    // needs new frame
    if (player_info->last_frame_time + framerate < current_time()) {
        if (CATCHUP_VIDEO_PLAYBACK)
            player_info->last_frame_time += framerate;
        else
            player_info->last_frame_time = current_time();

        if (player_info->paused) {
            if (REJECT_DATA_ON_PAUSE)
                return false;
            else
                buffer = get_buffer(player_info, MediaType::VIDEO, emuenv.mem, H264DecoderState::buffer_size(size), false);
        } else {
            std::vector<uint8_t> data = player_info->player.receive_video();
            if (data.empty()) // it is over
                return false;
            size = player_info->player.get_size(); // the next video may have another one
            buffer = get_buffer(player_info, MediaType::VIDEO, emuenv.mem, static_cast<uint32_t>(data.size()), true);
            std::memcpy(buffer.get(emuenv.mem), data.data(), data.size());
        }
    } else {
        buffer = get_buffer(player_info, MediaType::VIDEO, emuenv.mem, H264DecoderState::buffer_size(size), false);
    }
    // TODO: catch eof error and call
    // uint32_t buf = SCE_AVPLAYER_ERROR_MAYBE_EOF;
    // run_event_callback(emuenv, thread_id, player_info, SCE_AVPLAYER_STATE_ERROR, 0, &buf);

    frame_info->timestamp = player_info->player.last_timestamp;
    frame_info->stream_details.video.width = size.width;
    frame_info->stream_details.video.height = size.height;
    frame_info->stream_details.video.aspect_ratio = static_cast<float>(size.width) / static_cast<float>(size.height);
    strcpy(frame_info->stream_details.video.language, "ENG");
    frame_info->data = buffer;
    return true;
}

EXPORT(bool, sceAvPlayerGetVideoDataEx, SceUID player_handle, SceAvPlayerFrameInfo *frame_info) {
    STUBBED("Use GetVideoData");
    return CALL_EXPORT(sceAvPlayerGetVideoData, player_handle, frame_info);
}

EXPORT(SceUID, sceAvPlayerInit, SceAvPlayerInfo *info) {
    if (!info)
        return RET_ERROR(SCE_AVPLAYER_ERROR_ILLEGAL_ADDR);
    emuenv.kernel.obj_store.create<AvPlayerState>();
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return RET_ERROR(SCE_AVPLAYER_ERROR_NOT_ENOUGH_MEMORY);
    SceUID player_handle = emuenv.kernel.get_next_uid();
    PlayerPtr player = std::make_shared<PlayerInfoState>();
    player->last_frame_time = current_time();
    player->memory_allocator = info->memory_allocator;
    player->file_manager = info->file_manager;
    player->event_manager = info->event_manager;
    {
        const std::lock_guard<std::mutex> lock(state->mutex);
        state->players[player_handle] = player;
    }

    // Result is defined as a void *, but I just call it SceUID because it is easier to deal with. Same size.
    return player_handle;
}

EXPORT(bool, sceAvPlayerIsActive, SceUID player_handle) {
    if (player_handle == 0) {
        return false;
    }

    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return false;
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);
    if (!player_info)
        return false;

    const auto player_lock = lock_player(player_info);
    return !player_info->player.video_playing.empty() || (player_info->reopening && player_info->reopen_playing);
}

EXPORT(int, sceAvPlayerJumpToTime) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceAvPlayerPause, SceUID player_handle) {
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);
    if (!player_info)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    player_info->paused = true;
    const auto thread = emuenv.kernel.get_thread(thread_id);
    run_event_callback(emuenv, thread, player_info, SCE_AVPLAYER_STATE_PAUSE, 0, Ptr<void>(0));
    return 0;
}

EXPORT(int, sceAvPlayerPostInit) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceAvPlayerResume, SceUID player_handle) {
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);
    if (!player_info)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    if (!player_info->paused) {
        const auto thread = emuenv.kernel.get_thread(thread_id);
        run_event_callback(emuenv, thread, player_info, SCE_AVPLAYER_STATE_PLAY, 0, Ptr<void>(0));
    }
    {
        const auto player_lock = lock_player(player_info);
        if (player_info->paused) // the time of the pause is not to be caught up with
            player_info->last_frame_time = current_time();
        player_info->paused = false;
    }
    return 0;
}

EXPORT(int, sceAvPlayerSetLooping, SceUID player_handle, bool do_loop) {
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);
    if (!player_info)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    const auto player_lock = lock_player(player_info);
    player_info->player.loop = do_loop;
    return 0;
}

EXPORT(int, sceAvPlayerSetTrickSpeed) {
    return UNIMPLEMENTED();
}

EXPORT(int, sceAvPlayerStart, SceUID player_handle) {
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);
    if (!player_info)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    {
        const auto player_lock = lock_player(player_info);
        if (!player_info->player.videos_queue.empty())
            player_info->player.pop_video();
        // the first picture is due at once
        if (!player_info->player.video_playing.empty() && player_info->player.video_stream_id >= 0)
            player_info->last_frame_time = current_time() - player_info->player.get_framerate_microseconds() - 1;
    }
    const auto thread = emuenv.kernel.get_thread(thread_id);
    run_event_callback(emuenv, thread, player_info, SCE_AVPLAYER_STATE_PLAY, 0, Ptr<void>(0));
    return 0;
}

EXPORT(int, sceAvPlayerStop, SceUID player_handle) {
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    if (!state)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    const PlayerPtr player_info = find_player(emuenv, thread_id, player_handle);
    if (!player_info)
        return RET_ERROR(SCE_AVPLAYER_ERROR_INVALID_ARGUMENT);
    {
        const auto player_lock = lock_player(player_info);
        player_info->player.free_video();
    }
    const auto thread = emuenv.kernel.get_thread(thread_id);
    run_event_callback(emuenv, thread, player_info, SCE_AVPLAYER_STATE_STOP, 0, Ptr<void>(0));
    return 0;
}

// The players of the time before a load would write into memory that belongs to somebody else now.
void drop_av_players(EmuEnvState &emuenv) {
    emuenv.kernel.obj_store.erase<AvPlayerState>();
}

namespace avplayer {

struct PreparedState {
    player_snapshot::Snapshot snapshot;
};

bool capture_state(EmuEnvState &emuenv, std::vector<uint8_t> &blob, std::string &error) {
    player_snapshot::Snapshot snapshot;
    if (const auto state = emuenv.kernel.obj_store.get<AvPlayerState>()) {
        const std::lock_guard<std::mutex> lock(state->mutex);
        for (const auto &[handle, info] : state->players) {
            const std::lock_guard<std::mutex> player_lock(info->mutex);
            const PlayerState &player = info->player;
            player_snapshot::Player &out = snapshot.players.emplace_back();
            out.handle = handle;
            out.paused = info->paused;
            out.loop = player.loop;
            if (!info->to_reopen.empty()) { // saved again before the game asked for anything
                out.playing = info->reopen_playing;
                out.video_position = info->reopen_video;
                out.audio_position = info->reopen_audio;
                for (const auto &film : info->to_reopen)
                    out.films.push_back({ film.path, film.read_by_game });
            } else {
                const auto add = [&](const std::string &host) {
                    const auto film = info->films.find(host);
                    if (film == info->films.end() || film->second.path.empty())
                        return false;
                    out.films.push_back({ film->second.path, film->second.read_by_game });
                    return true;
                };
                if (!player.video_playing.empty() && add(player.video_playing)) {
                    out.playing = true;
                    out.video_position = player.video_position;
                    out.audio_position = player.audio_position;
                }
                for (const std::string &host : player.videos_queue)
                    add(host);
            }
            out.last_timestamp = player.last_timestamp;
            out.channels = player.last_channels;
            out.sample_rate = player.last_sample_rate;
            out.sample_count = player.last_sample_count;
            const auto &memory = info->memory_allocator;
            const auto &files = info->file_manager;
            const auto &events = info->event_manager;
            out.callbacks = { memory.user_data, memory.general_allocator.address(), memory.general_deallocator.address(),
                memory.texture_allocator.address(), memory.texture_deallocator.address(), files.user_data, files.open_file.address(),
                files.close_file.address(), files.read_file.address(), files.file_size.address(), events.user_data, events.event_callback.address(), 0 };
            out.video_size = info->video_buffer_size;
            out.video_index = info->video_buffer_ring_index;
            out.audio_size = info->audio_buffer_size;
            out.audio_index = info->audio_buffer_ring_index;
            for (uint32_t i = 0; i < player_snapshot::kRing; i++) {
                out.video_buffers[i] = info->video_buffer[i].address();
                out.audio_buffers[i] = info->audio_buffer[i].address();
            }
        }
    }
    return player_snapshot::serialize(snapshot, blob, error);
}

bool prepare_state(const std::vector<uint8_t> &blob, const std::function<bool(Address, size_t)> &mapped, std::shared_ptr<PreparedState> &prepared, std::string &error) {
    auto candidate = std::make_shared<PreparedState>();
    if (!player_snapshot::parse(blob, candidate->snapshot, error))
        return false;
    for (const auto &player : candidate->snapshot.players)
        for (uint32_t i = 0; i < player_snapshot::kRing; i++)
            if ((player.video_size && !mapped(player.video_buffers[i], player.video_size))
                || (player.audio_size && !mapped(player.audio_buffers[i], player.audio_size))) {
                error = "a movie player without its memory";
                return false;
            }
    prepared = std::move(candidate);
    return true;
}

std::vector<int32_t> handles(const PreparedState &prepared) {
    std::vector<int32_t> result;
    for (const auto &player : prepared.snapshot.players)
        result.push_back(player.handle);
    return result;
}

void apply_state(EmuEnvState &emuenv, const PreparedState &prepared) {
    if (prepared.snapshot.players.empty())
        return;
    emuenv.kernel.obj_store.create<AvPlayerState>();
    const auto state = emuenv.kernel.obj_store.get<AvPlayerState>();
    const std::lock_guard<std::mutex> lock(state->mutex);
    for (const auto &saved : prepared.snapshot.players) {
        const auto info = std::make_shared<PlayerInfoState>();
        info->paused = saved.paused;
        info->player.loop = saved.loop;
        info->player.last_timestamp = saved.last_timestamp;
        info->player.last_channels = saved.channels;
        info->player.last_sample_rate = saved.sample_rate;
        info->player.last_sample_count = saved.sample_count;
        const auto &call = saved.callbacks;
        info->memory_allocator = { call[0], Ptr<void>(call[1]), Ptr<void>(call[2]), Ptr<void>(call[3]), Ptr<void>(call[4]) };
        info->file_manager = { call[5], Ptr<void>(call[6]), Ptr<void>(call[7]), Ptr<void>(call[8]), Ptr<void>(call[9]) };
        info->event_manager = { call[10], Ptr<void>(call[11]) };
        info->video_buffer_size = saved.video_size;
        info->video_buffer_ring_index = saved.video_index;
        info->audio_buffer_size = saved.audio_size;
        info->audio_buffer_ring_index = saved.audio_index;
        for (uint32_t i = 0; i < player_snapshot::kRing; i++) {
            info->video_buffer[i] = Ptr<uint8_t>(saved.video_buffers[i]);
            info->audio_buffer[i] = Ptr<uint8_t>(saved.audio_buffers[i]);
        }
        for (const auto &film : saved.films)
            info->to_reopen.push_back({ film.path, film.read_by_game });
        info->reopen_playing = saved.playing;
        info->reopen_video = saved.video_position;
        info->reopen_audio = saved.audio_position;
        info->last_frame_time = current_time();
        state->players[saved.handle] = info;
    }
}

} // namespace avplayer
