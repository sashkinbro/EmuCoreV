// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <gtest/gtest.h>

#include <util/host_pieces.h>

#include <numeric>

using host_pieces::piece_size;

namespace {
std::vector<uint8_t> pattern(const size_t size) {
    std::vector<uint8_t> bytes(size);
    for (size_t i = 0; i < size; i++)
        bytes[i] = static_cast<uint8_t>(i * 31 + (i >> 11));
    return bytes;
}
bool inside(const void *p, const std::vector<uint8_t> &v) {
    return p >= v.data() && p < v.data() + v.size();
}
} // namespace

TEST(HostPieces, a_read_never_hands_out_guest_memory_and_keeps_every_byte) {
    for (const size_t size : { size_t{ 0 }, size_t{ 1 }, size_t{ 4095 }, piece_size - 1, piece_size, piece_size + 1, 3 * piece_size + 77 }) {
        const std::vector<uint8_t> file = pattern(size);
        std::vector<uint8_t> guest(size + 1, 0xEE);
        size_t at = 0;
        const size_t done = host_pieces::read(guest.data(), size, [&](uint8_t *to, const size_t wanted) {
            EXPECT_FALSE(inside(to, guest));
            std::memcpy(to, file.data() + at, wanted);
            at += wanted;
            return wanted;
        });
        EXPECT_EQ(done, size);
        EXPECT_TRUE(std::equal(file.begin(), file.end(), guest.begin()));
        EXPECT_EQ(guest[size], 0xEE);
    }
}

TEST(HostPieces, a_read_that_ends_early_leaves_the_rest_alone) {
    const std::vector<uint8_t> file = pattern(piece_size + 100);
    std::vector<uint8_t> guest(2 * piece_size, 0xEE);
    size_t at = 0, calls = 0;
    const size_t done = host_pieces::read(guest.data(), guest.size(), [&](uint8_t *to, const size_t wanted) {
        const size_t got = std::min(wanted, file.size() - at);
        std::memcpy(to, file.data() + at, got);
        at += got;
        calls++;
        return got;
    });
    EXPECT_EQ(done, file.size());
    EXPECT_EQ(calls, 2u);
    EXPECT_TRUE(std::equal(file.begin(), file.end(), guest.begin()));
    EXPECT_EQ(guest[file.size()], 0xEE);
}

TEST(HostPieces, a_write_never_hands_out_guest_memory_and_stops_when_the_disk_is_full) {
    const std::vector<uint8_t> guest = pattern(2 * piece_size + 5);
    std::vector<uint8_t> file;
    const auto take = [&](const size_t room) {
        file.clear();
        return host_pieces::write(guest.data(), guest.size(), [&](const uint8_t *from, const size_t offered) {
            EXPECT_FALSE(inside(from, guest));
            const size_t taken = std::min(offered, room - file.size());
            file.insert(file.end(), from, from + taken);
            return taken;
        });
    };
    EXPECT_EQ(take(guest.size()), guest.size());
    EXPECT_EQ(file, guest);
    EXPECT_EQ(take(piece_size + 9), piece_size + 9);
    EXPECT_TRUE(std::equal(file.begin(), file.end(), guest.begin()));
}

TEST(HostPieces, whole_packets_of_any_size) {
    for (const size_t size : { size_t{ 0 }, size_t{ 1500 }, piece_size, piece_size + 1 }) {
        const host_pieces::Whole packet(size);
        ASSERT_NE(packet.data(), nullptr);
        std::memset(packet.data(), 0x5A, size);
    }
}
