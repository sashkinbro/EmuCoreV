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
#include <vector>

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

    // Block compressed (BC1..BC7) level: with swizzled set the Z-order blocks are gathered into linear order, with decode set (BC1..BC5
    // on a device that cannot sample BCn) they are decoded into RGBA8 / R8 / RG8. src holds grid_x x grid_y blocks of the level's memory
    // layout. Returns false (nothing recorded) when it cannot be done.
    bool decode_bc(VKTextureCache &cache, SceGxmTextureBaseFormat format, const uint8_t *src, uint32_t stored_bytes, uint32_t width,
        uint32_t memory_height, uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face, bool swizzled, bool decode);

    // Linearizes a swizzled / tiled level (any texel size) or applies a per texel conversion of a linear one: op 0 copy, 1 P8 -> RGBA8,
    // 2 P4 -> RGBA8 (palette = the guest palette, 256 / 16 entries), 3 RGB8 -> RGBA8 with an opaque alpha, 4 A1R5G5B5 rotation (see
    // tex_decode_gather.comp). layout: 0 linear, 1 swizzled, 2 tiled. texel_bytes: guest bytes per texel (ops 0 and 3), the output texel is
    // 4 bytes for ops 1-3, 2 for op 4. The copy uses the same row pitch (`width`).
    bool decode_gather(VKTextureCache &cache, const uint8_t *src, uint32_t stored_bytes, const uint32_t *palette, uint32_t palette_bytes, uint32_t width,
        uint32_t memory_height, uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face, uint32_t layout, uint32_t op, uint32_t texel_bytes);

    // builds the pipelines now (at texture cache init) instead of on the first texture, a compile can take a while on a mobile driver
    bool prepare() { return ensure_pipelines(); }

private:
    VKState &state;

    bool failed = false;
    vk::ShaderModule pvrtc_module;
    vk::DescriptorSetLayout set_layout;
    vk::PipelineLayout pipeline_layout;
    vk::Pipeline pvrtc_pipeline;
    vk::ShaderModule bc_module;
    vk::Pipeline bc_pipeline;
    vk::ShaderModule gather_module;
    vk::Pipeline gather_pipeline;

    // descriptor pools per frame slot (another one is added when a heavy frame fills them), reset when the slot is reused
    std::array<std::vector<vk::DescriptorPool>, 3> pools;
    std::array<uint64_t, 3> pool_frame = { ~0ULL, ~0ULL, ~0ULL };
    // the pool of the slot the last set came from (the earlier ones are full this frame)
    std::array<size_t, 3> pool_cursor = { 0, 0, 0 };

    bool ensure_pipelines();
    // a set with `buffer` (its whole size) as the storage buffer
    vk::DescriptorSet allocate_set(vk::Buffer buffer, vk::DeviceSize size);
    // staging space for `raw_bytes` of guest data followed by `out_bytes` of output; fills the offsets and copies the guest data
    bool stage(VKTextureCache &cache, const uint8_t *src, uint32_t stored_bytes, uint64_t out_bytes, uint64_t &raw_offset, uint64_t &out_offset, vk::DescriptorSet &set,
        const void *extra = nullptr, uint32_t extra_bytes = 0, uint64_t *extra_offset = nullptr);
    // dispatch + barrier + the copy into the image
    void dispatch_and_copy(VKTextureCache &cache, vk::Pipeline pipeline, const void *push, uint32_t push_bytes, vk::DescriptorSet set, uint32_t invocations,
        uint64_t out_offset, uint64_t out_bytes, uint32_t row_length, uint32_t buffer_height, uint32_t image_width, uint32_t image_height, uint32_t mip_index, int face);
};

} // namespace renderer::vulkan
