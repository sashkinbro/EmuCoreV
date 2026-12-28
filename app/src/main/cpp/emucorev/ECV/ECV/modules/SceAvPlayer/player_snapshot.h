// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

#pragma once

// Wire format of the optional save-state section "movies": every movie player a game has open, what it plays and how far it is.
// Free of FFmpeg and of the emulator, so that the host tests can go through it.
//
// The film itself is not saved, only its name as the game knows it and the place in it: a load opens it again and goes on there.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace player_snapshot {

constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxPlayers = 64;
constexpr uint32_t kMaxFilms = 256;
constexpr uint32_t kMaxPath = 1024;
constexpr uint32_t kRing = 4;
constexpr int64_t kNoPosition = INT64_MIN;

struct Film {
    std::string path; // as the game gave it
    bool read_by_game = false; // the game reads the file itself (an archive of its own)
    bool operator==(const Film &) const = default;
};

struct Player {
    int32_t handle = 0;
    bool paused = false;
    bool loop = false;
    bool playing = false; // films[0] is the one on the screen, the others wait
    int64_t video_position = kNoPosition; // of the last picture and sound given to the game, in the units of the film
    int64_t audio_position = kNoPosition;
    uint64_t last_timestamp = 0;
    uint32_t channels = 0, sample_rate = 0, sample_count = 0;
    std::array<uint32_t, 13> callbacks{}; // allocator (5), files (5), events (2), 0
    uint32_t video_size = 0, video_index = 0, audio_size = 0, audio_index = 0;
    std::array<uint32_t, kRing> video_buffers{}, audio_buffers{};
    std::vector<Film> films;
    bool operator==(const Player &) const = default;
};

struct Snapshot {
    std::vector<Player> players;
    bool operator==(const Snapshot &) const = default;
};

namespace detail {
struct Writer {
    std::vector<uint8_t> &out;
    template <typename T>
    void number(T value) {
        for (size_t i = 0; i < sizeof(T); i++)
            out.push_back(static_cast<uint8_t>(static_cast<uint64_t>(value) >> (i * 8)));
    }
};
struct Reader {
    const std::vector<uint8_t> &data;
    size_t at = 0;
    bool good = true;
    template <typename T>
    void number(T &value) {
        if (!good || data.size() - at < sizeof(T)) {
            good = false;
            return;
        }
        uint64_t read = 0;
        for (size_t i = 0; i < sizeof(T); i++)
            read |= static_cast<uint64_t>(data[at + i]) << (i * 8);
        at += sizeof(T);
        value = static_cast<T>(read);
    }
    void flag(bool &value) {
        uint8_t read = 0;
        number(read);
        good &= read <= 1;
        value = read == 1;
    }
};
// one list of the fields for both ways
template <typename IO, typename P>
void numbers(IO &io, P &p) {
    io.number(p.video_position);
    io.number(p.audio_position);
    io.number(p.last_timestamp);
    for (auto *value : { &p.channels, &p.sample_rate, &p.sample_count, &p.video_size, &p.video_index, &p.audio_size, &p.audio_index })
        io.number(*value);
    for (auto &value : p.callbacks)
        io.number(value);
    for (auto &value : p.video_buffers)
        io.number(value);
    for (auto &value : p.audio_buffers)
        io.number(value);
}
} // namespace detail

inline bool serialize(const Snapshot &snapshot, std::vector<uint8_t> &out, std::string &error) {
    out.clear();
    error.clear();
    if (snapshot.players.size() > kMaxPlayers) {
        error = "too many movie players";
        return false;
    }
    detail::Writer writer{ out };
    out.insert(out.end(), { 'M', 'O', 'V', 'S' });
    writer.number(kVersion);
    writer.number(static_cast<uint32_t>(snapshot.players.size()));
    for (const Player &player : snapshot.players) {
        if (player.films.size() > kMaxFilms) {
            error = "too many films in a movie player";
            return false;
        }
        writer.number(player.handle);
        for (const bool flag : { player.paused, player.loop, player.playing })
            writer.number(static_cast<uint8_t>(flag));
        detail::numbers(writer, player);
        writer.number(static_cast<uint32_t>(player.films.size()));
        for (const Film &film : player.films) {
            if (film.path.empty() || film.path.size() > kMaxPath) {
                error = "bad name of a film";
                return false;
            }
            writer.number(static_cast<uint8_t>(film.read_by_game));
            writer.number(static_cast<uint32_t>(film.path.size()));
            out.insert(out.end(), film.path.begin(), film.path.end());
        }
    }
    return true;
}

inline bool parse(const std::vector<uint8_t> &blob, Snapshot &out, std::string &error) {
    out = {};
    error.clear();
    const auto fail = [&](const char *reason) {
        out = {};
        error = reason;
        return false;
    };
    detail::Reader reader{ blob };
    uint32_t magic = 0, version = 0, count = 0;
    reader.number(magic);
    reader.number(version);
    reader.number(count);
    if (!reader.good || magic != 0x53564F4Du)
        return fail("bad movie section");
    if (version != kVersion || count > kMaxPlayers)
        return fail("unsupported movie section");
    for (uint32_t i = 0; i < count; i++) {
        Player player;
        reader.number(player.handle);
        reader.flag(player.paused);
        reader.flag(player.loop);
        reader.flag(player.playing);
        detail::numbers(reader, player);
        uint32_t films = 0;
        reader.number(films);
        if (!reader.good || player.handle <= 0 || films > kMaxFilms || (player.playing && !films))
            return fail("bad movie player");
        for (const Player &other : out.players)
            if (other.handle == player.handle)
                return fail("the same movie player twice");
        for (uint32_t k = 0; k < films; k++) {
            Film film;
            uint32_t length = 0;
            reader.flag(film.read_by_game);
            reader.number(length);
            if (!reader.good || !length || length > kMaxPath || blob.size() - reader.at < length)
                return fail("bad name of a film");
            film.path.assign(blob.begin() + reader.at, blob.begin() + reader.at + length);
            reader.at += length;
            player.films.push_back(std::move(film));
        }
        out.players.push_back(std::move(player));
    }
    if (reader.at != blob.size())
        return fail("bytes after the movie section");
    return true;
}

} // namespace player_snapshot
