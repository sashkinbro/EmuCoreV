// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What a new video decoder is given after a load. Persona 4 gives the headers of its films once and stayed black for ever.
#include <codec/stream_history.h>

#include <gtest/gtest.h>

namespace {
using Bytes = std::vector<uint8_t>;
const Bytes sps{ 0, 0, 1, 0x67, 0x64, 0x1F }, sps2{ 0, 0, 1, 0x67, 0x64, 0x28 }, pps{ 0, 0, 1, 0x68, 0xEE };
const Bytes idr{ 0, 0, 1, 0x65, 0x88, 0x80 }; // first_mb 0, slice type 7
const Bytes idr_rest{ 0, 0, 1, 0x65, 0x48, 0x80 }; // first_mb 1
const Bytes p_slice{ 0, 0, 1, 0x41, 0xC0, 0x11 }; // first_mb 0, slice type 0
const Bytes i_slice{ 0, 0, 1, 0x41, 0x88, 0x11 }; // first_mb 0, slice type 7
const Bytes recovery{ 0, 0, 1, 0x06, 0x06, 0x01, 0xC4, 0x80 };
const Bytes other_sei{ 0, 0, 1, 0x06, 0x01, 0x01, 0x06, 0x80 };

Bytes operator+(Bytes a, const Bytes &b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}
struct Stream : StreamHistory {
    uint64_t time = 0;
    bool mpeg4 = false;
    void give(const Bytes &data) {
        add(mpeg4, data.data(), data.size(), time, time + 1);
        time++;
    }
    std::vector<uint64_t> times() const {
        std::vector<uint64_t> result;
        for (const auto &unit : units)
            result.push_back(unit.pts);
        return result;
    }
};
using Times = std::vector<uint64_t>;
} // namespace

TEST(StreamHistory, HeadersGivenOnceStayForTheWholeFilm) {
    Stream s;
    s.give(sps + Bytes{ 0 } + pps + idr); // 0
    s.give(p_slice);
    s.give(idr); // 2
    s.give(p_slice);
    EXPECT_EQ(s.headers, (std::vector<Bytes>{ sps, pps }));
    EXPECT_EQ(s.times(), (Times{ 2, 3 }));
    EXPECT_EQ(s.units[1].dts, 4u);
    EXPECT_EQ(s.units[1].data, p_slice);
    s.forget_pictures(); // a flush: FFmpeg keeps the headers too
    EXPECT_TRUE(s.units.empty());
    EXPECT_EQ(s.headers.size(), 2u);
}

TEST(StreamHistory, TheSameHeaderIsKeptOnceTheNewestLast) {
    Stream s;
    for (int i = 0; i < 5; i++)
        s.give(sps + pps + idr);
    EXPECT_EQ(s.headers, (std::vector<Bytes>{ sps, pps }));
    s.give(sps2 + pps + idr);
    EXPECT_EQ(s.headers, (std::vector<Bytes>{ sps, sps2, pps }));
}

TEST(StreamHistory, NothingBeforeTheFirstWholePicture) {
    Stream s;
    s.give(p_slice);
    s.give(sps + pps);
    EXPECT_TRUE(s.units.empty());
    s.give(idr);
    EXPECT_EQ(s.times(), (Times{ 2 }));
}

TEST(StreamHistory, APictureInPiecesStaysWhole) {
    Stream s;
    s.give(idr);
    s.give(idr_rest);
    s.give(p_slice);
    EXPECT_EQ(s.times(), (Times{ 0, 1, 2 }));
}

TEST(StreamHistory, AnOpenStartKeepsTheOneBefore) {
    for (const Bytes &start : { recovery + p_slice, i_slice }) {
        Stream s;
        s.give(idr); // 0
        s.give(p_slice);
        s.give(start); // 2
        s.give(p_slice);
        EXPECT_EQ(s.times(), (Times{ 0, 1, 2, 3 }));
        s.give(start); // 4
        s.give(p_slice);
        EXPECT_EQ(s.times(), (Times{ 2, 3, 4, 5 }));
        s.give(start); // 6
        EXPECT_EQ(s.times(), (Times{ 4, 5, 6 }));
        s.give(other_sei + p_slice);
        EXPECT_EQ(s.times(), (Times{ 4, 5, 6, 7 }));
        s.give(idr);
        EXPECT_EQ(s.times(), (Times{ 8 }));
    }
}

TEST(StreamHistory, AStreamWithoutWholePicturesIsNotKeptForEver) {
    Stream s;
    s.give(idr);
    size_t most = 0;
    for (size_t i = 0; i < StreamHistory::max_units * 3; i++) {
        s.give(p_slice);
        most = std::max(most, s.units.size());
    }
    EXPECT_EQ(most, StreamHistory::max_units);
    Stream big;
    Bytes heavy = idr;
    heavy.resize(40u << 20, 0x55);
    big.give(heavy);
    heavy[3] = 0x41, heavy[4] = 0xC0;
    big.give(heavy);
    EXPECT_TRUE(big.units.empty());
    big.give(idr);
    EXPECT_EQ(big.units.size(), 1u);
}

TEST(StreamHistory, Mpeg4) {
    const Bytes layer{ 0, 0, 1, 0x20, 0x08, 0x86 }, i{ 0, 0, 1, 0xB6, 0x10, 1 }, p{ 0, 0, 1, 0xB6, 0x50, 1 };
    Stream s;
    s.mpeg4 = true;
    s.give(layer + i); // 0
    s.give(p);
    s.give(i); // 2
    s.give(i); // 3
    EXPECT_EQ(s.headers, (std::vector<Bytes>{ layer }));
    EXPECT_EQ(s.times(), (Times{ 2, 3 }));
}

TEST(StreamHistory, AnyBytesAreRead) {
    Stream s;
    uint32_t seed = 1;
    for (int i = 0; i < 20000; i++) {
        Bytes data(seed % 23);
        for (auto &byte : data)
            seed = seed * 1103515245 + 12345, byte = static_cast<uint8_t>((seed >> 16) % 4 ? (seed >> 16) % 2 : seed >> 20);
        s.mpeg4 = i & 1;
        s.give(data);
        seed = seed * 1103515245 + 12345;
    }
    EXPECT_LE(s.units.size(), StreamHistory::max_units);
}
