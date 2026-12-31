// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

// Imports a Vitamin copy replaced by a way that destroys r4 (75 of the 329 copies looked at; Ultimate Marvel vs. Capcom 3 had its buttons swapped by it).
#include <kernel/import_bridge.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <map>
#include <random>
#include <vector>

namespace {

std::array<std::uint32_t, 4> way(std::uint32_t reg, std::uint32_t pointer) {
    const auto half = [](std::uint32_t value) { return ((value & 0xF000) << 4) | (value & 0xFFF); };
    return { 0xE3000000u | half(pointer & 0xFFFF) | (reg << 12), 0xE3400000u | half(pointer >> 16) | (reg << 12), 0xE5900000u | (reg << 16) | (reg << 12), 0xE12FFF10u | reg };
}

// Runs the four instructions: where they go and what the registers hold then.
struct Run {
    std::array<std::uint32_t, 16> r{};
    std::uint32_t target = 0;
};
Run run(const std::uint32_t *code, const std::map<std::uint32_t, std::uint32_t> &memory) {
    Run result;
    for (std::uint32_t i = 0; i < 16; i++)
        result.r[i] = 0x1000 + i;
    const auto half = [](std::uint32_t word) { return ((word >> 4) & 0xF000) | (word & 0xFFF); };
    result.r[(code[0] >> 12) & 15] = half(code[0]);
    auto &upper = result.r[(code[1] >> 12) & 15];
    upper = (upper & 0xFFFF) | (half(code[1]) << 16);
    result.r[(code[2] >> 12) & 15] = memory.at(result.r[(code[2] >> 16) & 15]);
    result.target = result.r[code[3] & 15];
    return result;
}

} // namespace

TEST(ImportBridge, TheWayInMarvelVsCapcomGoesThroughIp) {
    // sceFiosInitialize of PCSE00004 at 819063D0
    std::vector<std::uint32_t> code = { 0xE30B4EA4, 0xE34841F2, 0xE5944000, 0xE12FFF14 };
    EXPECT_EQ(import_bridge::bridge_register(code[0], code[1], code[2], code[3]), 4u);
    EXPECT_EQ(import_bridge::spare_registers_of_caller(code), 1u);
    EXPECT_EQ(code, (std::vector<std::uint32_t>{ 0xE30BCEA4, 0xE348C1F2, 0xE59CC000, 0xE12FFF1C }));
    EXPECT_EQ(import_bridge::spare_registers_of_caller(code), 0u); // once is enough
}

TEST(ImportBridge, EveryRegisterOfTheCallerStaysAndTheWayLeadsToTheSamePlace) {
    std::mt19937 random(20261231);
    for (std::uint32_t reg = 4; reg <= 11; reg++) {
        for (int round = 0; round < 200; round++) {
            const std::uint32_t pointer = random() & ~3u, target = random() | 1;
            auto code = way(reg, pointer);
            const auto before = run(code.data(), { { pointer, target } });
            ASSERT_EQ(import_bridge::spare_registers_of_caller(code), 1u);
            const auto after = run(code.data(), { { pointer, target } });
            ASSERT_EQ(before.target, target);
            ASSERT_EQ(after.target, target);
            for (std::uint32_t i = 0; i < 12; i++)
                ASSERT_EQ(after.r[i], 0x1000 + i) << "r" << i;
        }
    }
}

TEST(ImportBridge, NothingElseIsTouched) {
    for (const std::uint32_t reg : { 0u, 1u, 2u, 3u, 12u }) { // a call may destroy these
        auto code = way(reg, 0x81F2BEA4);
        const auto kept = code;
        EXPECT_EQ(import_bridge::spare_registers_of_caller(code), 0u);
        EXPECT_EQ(code, kept);
    }
    const auto good = way(4, 0x81F2BEA4);
    for (int word = 0; word < 4; word++) { // one bit away from a way is not a way (the address itself may be any)
        for (int bit = 0; bit < 32; bit++) {
            auto code = good;
            code[word] ^= 1u << bit;
            const bool address = word < 2 && ((0x000F0FFFu >> bit) & 1);
            const auto kept = code;
            EXPECT_EQ(import_bridge::spare_registers_of_caller(code), address ? 1u : 0u) << word << " " << bit;
            if (!address) {
                EXPECT_EQ(code, kept);
            }
        }
    }
    std::vector<std::uint32_t> little(good.begin(), good.begin() + 3); // cut off at the end of the segment
    EXPECT_EQ(import_bridge::spare_registers_of_caller(little), 0u);
    EXPECT_EQ(import_bridge::spare_registers_of_caller({}), 0u);
}

TEST(ImportBridge, WaysAreFoundAnywhereInACode) {
    std::mt19937 random(7);
    std::vector<std::uint32_t> code(4096);
    for (auto &word : code)
        word = random() & 0x7FFFFFFFu; // never "always" in front: no accidental way
    const auto kept = code;
    const std::array<std::size_t, 4> places = { 0, 4, 1001, 4092 };
    for (const auto place : places) {
        const auto words = way(4, 0x81000000 + static_cast<std::uint32_t>(place) * 4);
        std::copy(words.begin(), words.end(), code.begin() + place);
    }
    EXPECT_EQ(import_bridge::spare_registers_of_caller(code), places.size());
    for (const auto place : places)
        for (std::size_t i = 0; i < 4; i++)
            EXPECT_EQ(code[place + i], way(12, 0x81000000 + static_cast<std::uint32_t>(place) * 4)[i]);
    std::size_t different = 0;
    for (std::size_t i = 0; i < code.size(); i++)
        different += code[i] != kept[i];
    EXPECT_LE(different, places.size() * 4);
}
