// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

// Native-buffer (zero-copy) memory mapping: a mapped guest range IS an AHardwareBuffer that the CPU reaches through its locked pointer
// (the guest page table points there) and the GPU through the imported Vulkan buffer's device address. One import routine serves the
// guest ranges (VKState::map_memory) and the start-up self-test, so the test measures exactly the memory the games get.
// The pure decision (verdict, method choice, save-state rule) is in gpu_caps.h; this is the Android part.
#pragma once

#include <renderer/vulkan/gpu_caps.h>

#include <vkutil/vkutil.h>

#include <cstdint>
#include <string>

struct AHardwareBuffer;

namespace renderer::vulkan {

struct VKState;

namespace native_buffer {

struct Import {
    AHardwareBuffer *hardware_buffer = nullptr;
    uint8_t *cpu = nullptr; // locked CPU pointer: start of the buffer (host page aligned)
    vk::DeviceMemory memory;
    vk::Buffer buffer;
    uint64_t device_address = 0; // of byte 0 of the buffer
    uint64_t bytes = 0;
    int memory_type = -1;
};

enum class ImportResult : uint8_t { Ok, Unavailable, Allocate, Lock, Atomics, NoCoherentType, NativeHandle, Vulkan };
const char *to_string(ImportResult r);

// libandroid AHardwareBuffer entry points (resolved once; false where they do not exist)
bool load_api();
// Allocates, locks (CPU read/write often) and imports `bytes` as a Vulkan buffer with `usage` (+ device address) into a host-coherent
// memory type of the import. With check_atomics, ARM64 exclusives are probed on the CPU pointer first. Nothing is left behind on failure.
ImportResult import(VKState &state, uint64_t bytes, vk::BufferUsageFlags usage, bool check_atomics, Import &out, std::string &detail);
// Destroys the Vulkan buffer and memory of an import, then unlocks and releases its hardware buffer.
void release(VKState &state, Import &imp);
// Unlocks and releases a hardware buffer whose Vulkan objects are gone already (ExternalBuffer::extra).
void release_hardware_buffer(void *hardware_buffer);

// The start-up self-test (gpu_caps.h ZeroCopyMeasurement / judge_zero_copy). Runs on the general queue before any rendering.
ZeroCopyMeasurement run_selftest(VKState &state, double &ms, std::string &note);

} // namespace native_buffer
} // namespace renderer::vulkan
