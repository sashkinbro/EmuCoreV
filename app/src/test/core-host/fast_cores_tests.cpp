// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#include <gtest/gtest.h>

#include <renderer/fast_cores.h>

#include <vector>

using renderer::fast_core_mask;

namespace {
uint64_t mask(std::vector<uint32_t> capacities) { return fast_core_mask(capacities); }
} // namespace

TEST(FastCores, TheBigClustersAreChosen) {
    EXPECT_EQ(mask({ 336, 336, 336, 336, 869, 869, 869, 1024 }), 0xF0u); // Unisoc T820
    EXPECT_EQ(mask({ 325, 325, 325, 325, 1024, 1024, 1024, 1024 }), 0xF0u);
    EXPECT_EQ(mask({ 1024, 870, 870, 870, 300, 300, 300, 300 }), 0x0Fu); // the order does not matter
}

TEST(FastCores, NothingIsChosenWhereItWouldNotHelp) {
    EXPECT_EQ(mask({ 1024, 1024, 1024, 1024 }), 0u); // all alike
    EXPECT_EQ(mask({ 762, 762, 762, 762, 762, 762, 1024, 1024 }), 0u); // no small cores
    EXPECT_EQ(mask({ 400, 400, 400, 400, 400, 400, 1024, 1024 }), 0u); // two fast cores do less than all eight
    EXPECT_EQ(mask({ 336, 336, 336, 0, 869, 869, 869, 1024 }), 0u); // one unknown
    EXPECT_EQ(mask({}), 0u);
}
