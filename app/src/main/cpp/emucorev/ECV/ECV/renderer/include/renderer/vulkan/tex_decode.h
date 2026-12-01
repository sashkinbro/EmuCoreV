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

#pragma once

// GPU decoding of guest texture data that the CPU used to convert before the upload (PVRTC, ...). The raw guest bytes are
// copied into the texture staging buffer, a compute pass writes the converted pixels next to them and the usual
// buffer to image copy reads those. The shaders are bit exact ports of the CPU converters (renderer/functions.h), which stay
// the reference for the OpenGL backend and are compared with them byte by byte by the parity test (tex_decode_shaders/).

#include <vkutil/objects.h>

#include <array>
#include <cstdint>

enum SceGxmTextureBaseFormat : uint32_t;

namespace renderer::vulkan {

struct VKState;
struct VKTextureCache;

class TexDecoder {
public:
    explicit TexDecoder(VKState &state)
        : state(state) {}

    // destroys pipelines and pools, the device must be idle (they are recreated when used again)
    void cleanup();

    // Decodes one PVRTC level (any of the four PVRT formats) into RGBA8 and records the copy into the current texture
    // image (face / mip as for upload_texture_impl). `src` holds the data of a width x memory_height level in the GXM
    // layout, `stored_bytes` of it exist. Returns false (nothing recorded) when the GPU path is unusable.
    bool decode_pvrtc(VKTextureCache &cache, SceGxmTextureBaseFormat format, const uint8_t *src, uint32_t stored_bytes,
        uint32_t width, uint32_t memory_height, uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face);

private:
    VKState &state;

    bool failed = false;
    vk::ShaderModule pvrtc_module;
    vk::DescriptorSetLayout set_layout;
    vk::PipelineLayout pipeline_layout;
    vk::Pipeline pvrtc_pipeline;

    // one descriptor pool per frame slot, reset when the slot is reused
    std::array<vk::DescriptorPool, 3> pools;
    std::array<uint64_t, 3> pool_frame = { ~0ULL, ~0ULL, ~0ULL };

    bool ensure_pipelines();
    vk::DescriptorSet allocate_set(vk::Buffer buffer);
};

} // namespace renderer::vulkan
