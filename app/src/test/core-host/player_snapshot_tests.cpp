// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The save-state section with the movies that play: a save in the middle of a film was a black screen after the load.
#include <player_snapshot.h>

#include <gtest/gtest.h>

using namespace player_snapshot;

namespace {
Snapshot two_players() {
    Snapshot s;
    Player &film = s.players.emplace_back();
    film.handle = 0x40001234;
    film.playing = true;
    film.video_position = 987'654'321'012;
    film.audio_position = -7;
    film.last_timestamp = 0xFEDCBA9876543210ull;
    film.channels = 2;
    film.sample_rate = 48000;
    film.sample_count = 1024;
    for (uint32_t i = 0; i < film.callbacks.size(); i++)
        film.callbacks[i] = 0x81000001 + i;
    film.video_size = 960 * 544 * 3 / 2;
    film.video_index = 77;
    film.audio_size = 4096;
    film.audio_index = 3;
    film.video_buffers = { 0x82000000, 0x82100000, 0x82200000, 0x82300000 };
    film.audio_buffers = { 0x82400000, 0x82401000, 0x82402000, 0x82403000 };
    film.films = { { "app0:data/movie/p4g_op.mp4", false }, { "movie/next.mp4", true } };
    Player &idle = s.players.emplace_back();
    idle.handle = 0x40001240;
    idle.paused = idle.loop = true;
    return s;
}
std::vector<uint8_t> bytes_of(const Snapshot &s) {
    std::vector<uint8_t> blob;
    std::string error;
    EXPECT_TRUE(serialize(s, blob, error)) << error;
    return blob;
}
} // namespace

TEST(PlayerSnapshot, EveryFieldComesBack) {
    for (const Snapshot &s : { two_players(), Snapshot{} }) {
        Snapshot back;
        std::string error;
        ASSERT_TRUE(parse(bytes_of(s), back, error)) << error;
        EXPECT_EQ(back, s);
    }
}

TEST(PlayerSnapshot, AFilmNotYetShownHasNoPosition) {
    Snapshot s = two_players(), back;
    s.players[0].video_position = s.players[0].audio_position = kNoPosition;
    std::string error;
    ASSERT_TRUE(parse(bytes_of(s), back, error)) << error;
    EXPECT_EQ(back.players[0].video_position, kNoPosition);
    EXPECT_EQ(back.players[0].audio_position, kNoPosition);
}

TEST(PlayerSnapshot, EveryCutOffFileIsRefused) {
    const auto blob = bytes_of(two_players());
    for (size_t size = 0; size < blob.size(); size++) {
        Snapshot back;
        std::string error;
        EXPECT_FALSE(parse({ blob.begin(), blob.begin() + size }, back, error)) << size;
        EXPECT_FALSE(error.empty());
        EXPECT_TRUE(back.players.empty());
    }
    auto longer = blob;
    longer.push_back(0);
    Snapshot back;
    std::string error;
    EXPECT_FALSE(parse(longer, back, error));
}

TEST(PlayerSnapshot, NonsenseIsRefused) {
    const auto refused = [](const Snapshot &s) {
        std::vector<uint8_t> blob;
        std::string error;
        Snapshot back;
        return !serialize(s, blob, error) || !parse(blob, back, error);
    };
    Snapshot s = two_players();
    s.players[1].handle = s.players[0].handle;
    EXPECT_TRUE(refused(s));
    s = two_players();
    s.players[0].handle = 0;
    EXPECT_TRUE(refused(s));
    s = two_players();
    s.players[0].films.clear(); // plays, but nothing
    EXPECT_TRUE(refused(s));
    s = two_players();
    s.players[0].films[0].path.clear();
    EXPECT_TRUE(refused(s));
    s = two_players();
    s.players[0].films[0].path.assign(kMaxPath + 1, 'x');
    EXPECT_TRUE(refused(s));
    auto blob = bytes_of(two_players());
    blob[4] = 9; // a version of the future
    Snapshot back;
    std::string error;
    EXPECT_FALSE(parse(blob, back, error));
}
