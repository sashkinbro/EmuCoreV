// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <vkutil/vkutil.h>

#include <cstdint>

namespace renderer::vulkan {

// Waits until the GPU is done with the work of `fence`, however long that is, and is true when its results are there. What the work uses may be
// freed after this and not before: the self-test of the start gave up after 10 seconds and freed its commands, and a device that was still
// at them (hot, or busy with something else) read memory that was gone. A lost device ends the wait: that is an exception.
template <typename Device, typename Fence>
bool wait_until_done(const Device &device, const Fence &fence) {
    vk::Result result;
    do {
        result = device.waitForFences(fence, VK_TRUE, 1'000'000'000ull);
    } while (result == vk::Result::eTimeout);
    return result == vk::Result::eSuccess;
}

} // namespace renderer::vulkan
