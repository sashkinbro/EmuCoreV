// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// The self-test of the start waited 10 seconds for the GPU and freed its commands then, done or not: a slow device could crash.
#include <renderer/vulkan/finish_wait.h>

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>

namespace {
struct SlowDevice {
    mutable uint64_t left_ns;
    vk::Result end = vk::Result::eSuccess;
    vk::Result waitForFences(const int &, vk::Bool32, const uint64_t timeout) const {
        if (left_ns > timeout) {
            left_ns -= timeout;
            return vk::Result::eTimeout;
        }
        left_ns = 0;
        return end;
    }
};
} // namespace

TEST(FinishWait, WorkOfAMinuteIsWaitedFor) {
    const SlowDevice device{ 60'000'000'000ull };
    EXPECT_TRUE(renderer::vulkan::wait_until_done(device, 1));
    EXPECT_EQ(device.left_ns, 0u) << "its commands are freed after this";
}

TEST(FinishWait, AnErrorIsNotTakenForAnAnswer) {
    EXPECT_FALSE(renderer::vulkan::wait_until_done(SlowDevice{ 5, vk::Result::eErrorDeviceLost }, 1));
}

TEST(FinishWait, TheTestsOfTheStartWaitThatWay) {
    for (const char *const name : { "include/renderer/vulkan/gpu_caps_selftest.h", "src/vulkan/native_buffer.cpp" }) {
        std::ifstream file(std::string(ECV_MODULES_DIR "/../renderer/") + name);
        std::stringstream text;
        text << file.rdbuf();
        ASSERT_GT(text.str().size(), 1000u) << name;
        EXPECT_NE(text.str().find("wait_until_done("), std::string::npos) << name;
        EXPECT_EQ(text.str().find("waitForFences("), std::string::npos) << name << " gives up before the GPU is done";
    }
}
