// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include "../../main/cpp/emucorev/ECV/external/dynarmic/src/dynarmic/backend/arm64/location_map.h"

#include <gtest/gtest.h>

#include <random>
#include <unordered_map>

TEST(LocationMap, BehavesLikeAnyOtherMap) {
    Dynarmic::Backend::Arm64::LocationMap<uint32_t> map;
    std::unordered_map<uint64_t, uint32_t> model;
    std::mt19937_64 random(7);
    for (int round = 0; round < 3; round++) {
        for (uint32_t i = 0; i < 300000; i++) {
            const uint64_t location = 0x81000000 + (random() % 100000) * 2 + ((random() % 3) << 32);
            switch (random() % 4) {
            case 0:
                ASSERT_EQ(map.Erase(location), model.erase(location) == 1);
                break;
            case 1: {
                const uint32_t *const found = map.Find(location);
                const auto expected = model.find(location);
                ASSERT_EQ(found != nullptr, expected != model.end());
                if (found)
                    ASSERT_EQ(*found, expected->second);
                break;
            }
            default: {
                const auto [value, is_new] = map.Insert(location, i);
                const auto [expected, expected_new] = model.insert({ location, i });
                ASSERT_EQ(is_new, expected_new);
                ASSERT_EQ(*value, expected->second);
            }
            }
            ASSERT_EQ(map.Size(), model.size());
        }
        for (const auto &[location, value] : model)
            ASSERT_EQ(*map.Find(location), value);
        map.Clear();
        model.clear();
        ASSERT_EQ(map.Size(), 0u);
        ASSERT_EQ(map.Find(0x81000000), nullptr);
    }
}

TEST(LocationMap, ValuesStayWhereTheyAre) {
    Dynarmic::Backend::Arm64::LocationMap<uint32_t> map;
    uint32_t *const first = map.Insert(1, 11).first;
    for (uint32_t i = 2; i < 200000; i++)
        map.Insert(i, i);
    EXPECT_EQ(map.Find(1), first);
    EXPECT_EQ(*first, 11u);
}
