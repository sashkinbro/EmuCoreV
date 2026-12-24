// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../../main/cpp/emucorev/ECV/external/dynarmic/src/dynarmic/backend/arm64/code_table.h"

#include <gtest/gtest.h>

#include <random>
#include <unordered_map>

using Dynarmic::Backend::Arm64::CodeTable;

static uint64_t location_of(size_t mode, uint32_t address) {
    return (address & ~1u) | (uint64_t{ CodeTable::modes[mode] | (address & 1) } << 32);
}

TEST(CodeTable, AnEmptyTableKnowsNoAddressAtAll) {
    const CodeTable table;
    // the null pointer above all: its index and its value are those of an empty word
    for (uint32_t address = 0; address < 0x100000; address++)
        for (size_t mode = 0; mode < CodeTable::modes.size(); mode++)
            ASSERT_FALSE(static_cast<uint32_t>(static_cast<const std::atomic<uint64_t> *>(table.Data(mode))[CodeTable::Index(address)].load()) == address) << address;
}

TEST(CodeTable, KeepsModesAndInstructionSetsApart) {
    CodeTable table;
    table.Add(location_of(0, 0x81000101), 0x1000);
    EXPECT_EQ(table.Find(0, 0x81000101), 0x1000u);
    EXPECT_EQ(table.Find(1, 0x81000101), 0u);
    EXPECT_EQ(table.Find(0, 0x81000100), 0u);
    table.Add(location_of(1, 0x81000101), 0x2000);
    EXPECT_EQ(table.Find(0, 0x81000101), 0x1000u);
    EXPECT_EQ(table.Find(1, 0x81000101), 0x2000u);
    table.Remove(location_of(0, 0x81000101));
    EXPECT_EQ(table.Find(0, 0x81000101), 0u);
    EXPECT_EQ(table.Find(1, 0x81000101), 0x2000u);
}

TEST(CodeTable, OtherModesAndItStatesStayOut) {
    CodeTable table;
    for (const uint32_t upper : { 0x01000000u, 0x02000001u, 0x03000801u, 0x00400000u, 0x00000401u, 0x03000004u })
        table.Add(0x81000200 | (uint64_t{ upper } << 32), 0x1000);
    for (size_t mode = 0; mode < CodeTable::modes.size(); mode++) {
        EXPECT_EQ(table.Find(mode, 0x81000200), 0u);
        EXPECT_EQ(table.Find(mode, 0x81000201), 0u);
    }
}

TEST(CodeTable, NeverGivesTheCodeOfAnotherAddress) {
    CodeTable table;
    std::unordered_map<uint64_t, uint32_t> model;
    std::mt19937_64 random(11);
    const auto any_location = [&] {
        return location_of(random() % 2, static_cast<uint32_t>(random() % 5 == 0 ? random() % 16 : 0x81000000 + random() % 0x1800000));
    };
    size_t found = 0;
    for (uint32_t i = 1; i < 400000; i++) {
        const uint64_t location = any_location();
        const size_t mode = (location >> 32 & ~uint64_t{ 1 }) == CodeTable::modes[0] ? 0 : 1;
        const uint32_t address = static_cast<uint32_t>(location) | static_cast<uint32_t>(location >> 32 & 1);
        if (random() % 4 == 0) {
            table.Remove(location);
            model.erase(location);
            ASSERT_EQ(table.Find(mode, address), 0u);
        } else {
            table.Add(location, i);
            model[location] = i;
            ASSERT_EQ(table.Find(mode, address), i);
        }
        const uint64_t other = any_location();
        const size_t other_mode = (other >> 32 & ~uint64_t{ 1 }) == CodeTable::modes[0] ? 0 : 1;
        if (const uint32_t offset = table.Find(other_mode, static_cast<uint32_t>(other) | static_cast<uint32_t>(other >> 32 & 1))) {
            found++;
            ASSERT_EQ(model.at(other), offset);
        }
    }
    EXPECT_GT(found, 100u);
    table.Clear();
    for (const auto &[location, offset] : model)
        ASSERT_EQ(table.Find((location >> 32 & ~uint64_t{ 1 }) == CodeTable::modes[0] ? 0 : 1, static_cast<uint32_t>(location) | static_cast<uint32_t>(location >> 32 & 1)), 0u);
}
