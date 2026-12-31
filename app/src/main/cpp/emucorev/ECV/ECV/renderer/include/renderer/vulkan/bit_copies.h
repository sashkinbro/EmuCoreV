// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <vkutil/vkutil.h>

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace renderer::vulkan {

// The bytes of a picture moved into one of another format. The drivers of Adreno make a picture of the size of the whole source for every region
// of such a vkCmdCopyImage, while the command is recorded: 5 ms of the CPU for one region of 512x1024 points of 8 bytes on an Adreno 750, 28 ms
// for five, and seven times the work of the GPU. Through a buffer it is 0.004 ms, and the bytes are the same. Mali copies at once, that is
// a bit faster there (measured on Mali-G57, Adreno 750 and 840).
constexpr bool copy_bits_by_buffer(const bool driver_allocates, const vk::Format from, const vk::Format to) {
    return driver_allocates && from != to;
}

struct BitCopies {
    std::vector<vk::BufferImageCopy> into_buffer, out_of_buffer;
    vk::DeviceSize size = 0;
};

// The regions one behind the other in a buffer
inline BitCopies bit_copies(const std::span<const vk::ImageCopy> copies, const uint32_t point_bytes) {
    BitCopies result;
    for (const vk::ImageCopy &copy : copies) {
        const vk::DeviceSize bytes = static_cast<vk::DeviceSize>(copy.extent.width) * copy.extent.height * point_bytes;
        const vk::BufferImageCopy source{ .bufferOffset = result.size, .imageSubresource = copy.srcSubresource, .imageOffset = copy.srcOffset, .imageExtent = copy.extent };
        vk::BufferImageCopy target = source;
        target.imageSubresource = copy.dstSubresource;
        target.imageOffset = copy.dstOffset;
        result.into_buffer.push_back(source);
        result.out_of_buffer.push_back(target);
        result.size += (bytes + 15) & ~vk::DeviceSize{ 15 }; // the offsets are multiples of 4 and of a point
    }
    return result;
}

} // namespace renderer::vulkan
