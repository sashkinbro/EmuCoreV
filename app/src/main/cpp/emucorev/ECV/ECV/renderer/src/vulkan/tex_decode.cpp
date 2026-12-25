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

#include <renderer/vulkan/tex_decode.h>

#include <renderer/vulkan/state.h>
#include <renderer/vulkan/types.h>

#include <gxm/functions.h>
#include <util/align.h>
#include <util/log.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

#if ECV_ORACLE
#include <ecv_gpu_trace.h>
#endif

namespace renderer::vulkan {

#include "tex_decode_shaders/tex_decode_shaders.inc"

namespace {

struct PvrtcPush {
    uint32_t src_word;
    uint32_t dst_word;
    uint32_t stored;
    uint32_t bpp;
    uint32_t ii;
    uint32_t true_w;
    uint32_t true_h;
    uint32_t out_w;
    uint32_t out_h;
    uint32_t groups_x;
};
static_assert(sizeof(PvrtcPush) == 40);

struct BcPush {
    uint32_t src_word;
    uint32_t dst_word;
    uint32_t blocks_x;
    uint32_t blocks_y;
    uint32_t grid_y;
    uint32_t fmt;
    uint32_t swizzled;
    uint32_t block_words;
    uint32_t groups_x;
};
static_assert(sizeof(BcPush) <= sizeof(PvrtcPush));

struct GatherPush {
    uint32_t src_word;
    uint32_t dst_word;
    uint32_t pal_word;
    uint32_t width;
    uint32_t height;
    uint32_t out_rows;
    uint32_t esz;
    uint32_t layout_id;
    uint32_t op;
    uint32_t src_words;
    uint32_t groups_x;
};
static_assert(sizeof(PvrtcPush) <= sizeof(GatherPush));

constexpr uint32_t group_size = 64;
constexpr uint32_t max_sets_per_pool = 1024;
constexpr size_t max_pools_per_slot = 64;
constexpr uint32_t push_range_bytes = sizeof(GatherPush);

} // namespace

void TexDecoder::cleanup() {
    const vk::Device device = state.device;
    if (!device)
        return;
    for (std::vector<vk::DescriptorPool> &slot_pools : pools) {
        for (const vk::DescriptorPool pool : slot_pools)
            device.destroyDescriptorPool(pool);
        slot_pools.clear();
    }
    pool_frame = { ~0ULL, ~0ULL, ~0ULL };
    pool_cursor = { 0, 0, 0 };
    for (vk::Pipeline *pipeline : { &pvrtc_pipeline, &bc_pipeline, &gather_pipeline }) {
        if (*pipeline)
            device.destroyPipeline(*pipeline);
        *pipeline = nullptr;
    }
    if (pipeline_layout)
        device.destroyPipelineLayout(pipeline_layout);
    if (set_layout)
        device.destroyDescriptorSetLayout(set_layout);
    for (vk::ShaderModule *module : { &pvrtc_module, &bc_module, &gather_module }) {
        if (*module)
            device.destroyShaderModule(*module);
        *module = nullptr;
    }
    pipeline_layout = nullptr;
    set_layout = nullptr;
}

bool TexDecoder::ensure_pipelines() {
    if (pvrtc_pipeline && bc_pipeline && gather_pipeline)
        return true;
    if (failed)
        return false;

    const vk::Device device = state.device;
    try {
        pvrtc_module = vkutil::load_shader(device, tex_decode_pvrtc_spv, sizeof(tex_decode_pvrtc_spv));
        bc_module = vkutil::load_shader(device, tex_decode_bc_spv, sizeof(tex_decode_bc_spv));
        gather_module = vkutil::load_shader(device, tex_decode_gather_spv, sizeof(tex_decode_gather_spv));

        const vk::DescriptorSetLayoutBinding binding{
            .binding = 0,
            .descriptorType = vk::DescriptorType::eStorageBuffer,
            .descriptorCount = 1,
            .stageFlags = vk::ShaderStageFlagBits::eCompute
        };
        vk::DescriptorSetLayoutCreateInfo set_info{};
        set_info.setBindings(binding);
        set_layout = device.createDescriptorSetLayout(set_info);

        const vk::PushConstantRange push{
            .stageFlags = vk::ShaderStageFlagBits::eCompute,
            .offset = 0,
            .size = push_range_bytes
        };
        vk::PipelineLayoutCreateInfo layout_info{};
        layout_info.setSetLayouts(set_layout);
        layout_info.setPushConstantRanges(push);
        pipeline_layout = device.createPipelineLayout(layout_info);

        const auto make = [&](vk::ShaderModule module, vk::Pipeline &out) {
            const vk::ComputePipelineCreateInfo pipeline_info{
                .stage = {
                    .stage = vk::ShaderStageFlagBits::eCompute,
                    .module = module,
                    .pName = "main" },
                .layout = pipeline_layout
            };
            const auto result = device.createComputePipeline(state.pipeline_cache.driver_cache().handle, pipeline_info);
            if (result.result != vk::Result::eSuccess)
                throw std::runtime_error("compute pipeline");
            out = result.value;
        };
        make(pvrtc_module, pvrtc_pipeline);
        make(bc_module, bc_pipeline);
        make(gather_module, gather_pipeline);
    } catch (const std::exception &e) {
        LOG_ERROR("Texture decode compute pipeline creation failed ({}), GPU texture decoding is disabled", e.what());
        failed = true;
        cleanup();
        return false;
    }
    return true;
}

vk::DescriptorSet TexDecoder::allocate_set(vk::Buffer buffer, vk::DeviceSize size) {
    const vk::Device device = state.device;
    const size_t slot = static_cast<size_t>(state.current_frame_idx) % pools.size();
    const VKContext *context = reinterpret_cast<const VKContext *>(state.context);
    if (!context)
        return {};

    try {
        const auto add_pool = [&]() {
            const vk::DescriptorPoolSize size{ vk::DescriptorType::eStorageBuffer, max_sets_per_pool };
            vk::DescriptorPoolCreateInfo pool_info{ .maxSets = max_sets_per_pool };
            pool_info.setPoolSizes(size);
            pools[slot].push_back(device.createDescriptorPool(pool_info));
        };
        if (pools[slot].empty()) {
            add_pool();
            pool_frame[slot] = ~0ULL;
        }
        if (pool_frame[slot] != context->frame_timestamp) {
            // the slot was last used by a frame that has finished (the renderer waited for its fence)
            for (const vk::DescriptorPool pool : pools[slot])
                device.resetDescriptorPool(pool);
            pool_frame[slot] = context->frame_timestamp;
            pool_cursor[slot] = 0;
        }

        vk::DescriptorSet set;
        for (size_t i = pool_cursor[slot]; !set; i++) {
            if (i == pools[slot].size()) {
                // every pool of the slot is full this frame
                if (pools[slot].size() >= max_pools_per_slot) {
                    LOG_WARN_ONCE("Texture decode descriptor pools are exhausted");
                    return {};
                }
                add_pool();
            }
            vk::DescriptorSetAllocateInfo allocate_info{ .descriptorPool = pools[slot][i] };
            allocate_info.setSetLayouts(set_layout);
            vk::DescriptorSet candidate;
            if (device.allocateDescriptorSets(&allocate_info, &candidate) == vk::Result::eSuccess) {
                set = candidate;
                pool_cursor[slot] = i;
            }
        }

        const vk::DescriptorBufferInfo buffer_info{ .buffer = buffer, .offset = 0, .range = size };
        const vk::WriteDescriptorSet write{
            .dstSet = set,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = vk::DescriptorType::eStorageBuffer,
            .pBufferInfo = &buffer_info
        };
        device.updateDescriptorSets(write, {});
        return set;
    } catch (const std::exception &e) {
        LOG_WARN_ONCE("Texture decode descriptor set allocation failed ({})", e.what());
        return {};
    }
}

bool TexDecoder::stage(VKTextureCache &cache, const uint8_t *src, uint32_t stored_bytes, uint64_t out_bytes, uint64_t &raw_offset, uint64_t &out_offset, vk::DescriptorSet &set,
    const void *extra, uint32_t extra_bytes, uint64_t *extra_offset) {
    if (!cache.is_texture_transfer_ready)
        cache.prepare_staging_buffer();
    if (!cache.is_texture_transfer_ready)
        return false;
    TextureStagingBuffer &staging = cache.staging_buffers[cache.staging_idx];

    const uint64_t raw_bytes = align(static_cast<uint64_t>(stored_bytes), 16);
    raw_offset = align(static_cast<uint64_t>(staging.used_so_far), 16);
    const uint64_t extra_aligned = align(static_cast<uint64_t>(extra_bytes), 16);
    if (extra_offset)
        *extra_offset = raw_offset + raw_bytes;
    out_offset = raw_offset + raw_bytes + extra_aligned;
    if (out_offset + out_bytes > staging.buffer.size) {
        LOG_ERROR_ONCE("Staging buffer too small for a GPU texture decode ({} + {} bytes)", raw_bytes, out_bytes);
        return false;
    }

    set = allocate_set(staging.buffer.buffer, staging.buffer.size);
    if (!set)
        return false;

    uint8_t *mapped = static_cast<uint8_t *>(staging.buffer.mapped_data);
    std::memcpy(mapped + raw_offset, src, stored_bytes);
    // the shaders read whole 32 bit words: clear the tail of the last one
    if (raw_bytes > stored_bytes)
        std::memset(mapped + raw_offset + stored_bytes, 0, raw_bytes - stored_bytes);
    if (extra_bytes)
        std::memcpy(mapped + raw_offset + raw_bytes, extra, extra_bytes);
    return true;
}

void TexDecoder::dispatch_and_copy(VKTextureCache &cache, vk::Pipeline pipeline, const void *push, uint32_t push_bytes, vk::DescriptorSet set, uint32_t invocations,
    uint64_t out_offset, uint64_t out_bytes, uint32_t row_length, uint32_t buffer_height, uint32_t image_width, uint32_t image_height, uint32_t mip_index, int face) {
    TextureStagingBuffer &staging = cache.staging_buffers[cache.staging_idx];
    const vk::CommandBuffer cmd = cache.cmd_buffer;

#if ECV_ORACLE
    {
        // diagnostics (flag files dbg-texdec-*): log every decode, or skip one pipeline to find the one that loses the device
        namespace gt = ecv::oracle::gpu;
        const bool is_pvrtc = pipeline == pvrtc_pipeline;
        const bool is_bc = pipeline == bc_pipeline;
        if (gt::dbg(gt::DBG_TEXDEC_LOG))
            LOG_WARN("texdec {} invocations={} staging={} out={}+{} rowlen={} image={}x{} mip={} face={}", is_pvrtc ? "pvrtc" : (is_bc ? "bc" : "gather"),
                invocations, staging.buffer.size, out_offset, out_bytes, row_length, image_width, image_height, mip_index, face);
        if (gt::dbg(is_pvrtc ? gt::DBG_TEXDEC_NO_PVRT : (is_bc ? gt::DBG_TEXDEC_NO_BC : gt::DBG_TEXDEC_NO_GATHER)))
            return;
    }
#endif

    reinterpret_cast<VKContext *>(state.context)->prerender_decode_bytes += out_bytes;
    const uint32_t cost_slot = state.decode_cost.begin(cmd, out_bytes);
    const uint32_t groups = (invocations + group_size - 1) / group_size;
    const uint32_t groups_x = std::min(groups, 65535u);
    const uint32_t groups_y = (groups + groups_x - 1) / groups_x;
    // the last word of every push block is the dispatch width in invocations
    std::array<uint32_t, push_range_bytes / 4> words{};
    std::memcpy(words.data(), push, push_bytes);
    words[push_bytes / 4 - 1] = groups_x * group_size;

    cmd.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, pipeline_layout, 0, set, {});
    // the whole range of the layout is set (the smaller blocks leave the rest zero): a push constant range with unset bytes is undefined
    cmd.pushConstants(pipeline_layout, vk::ShaderStageFlagBits::eCompute, 0, push_range_bytes, words.data());
    cmd.dispatch(groups_x, groups_y, 1);

    const vk::BufferMemoryBarrier barrier{
        .srcAccessMask = vk::AccessFlagBits::eShaderWrite,
        .dstAccessMask = vk::AccessFlagBits::eTransferRead,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = staging.buffer.buffer,
        .offset = out_offset,
        .size = out_bytes
    };
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader, vk::PipelineStageFlagBits::eTransfer, {}, {}, barrier, {});

    const vk::BufferImageCopy region{
        .bufferOffset = out_offset,
        .bufferRowLength = row_length,
        .bufferImageHeight = buffer_height,
        .imageSubresource = {
            .aspectMask = vk::ImageAspectFlagBits::eColor,
            .mipLevel = mip_index,
            .baseArrayLayer = static_cast<uint32_t>(face > 0 ? face - 1 : 0),
            .layerCount = 1 },
        .imageOffset = { 0, static_cast<int32_t>(cache.upload_row_offset), 0 },
        .imageExtent = { image_width, image_height, 1 }
    };
    cmd.copyBufferToImage(staging.buffer.buffer, cache.current_texture->image().texture.image, vk::ImageLayout::eTransferDstOptimal, region);
    state.decode_cost.end(cmd, cost_slot);
    staging.used_so_far = static_cast<uint32_t>(align(out_offset + out_bytes, 16));
}

bool TexDecoder::decode_pvrtc(VKTextureCache &cache, SceGxmTextureBaseFormat format, const uint8_t *src, uint32_t stored_bytes,
    uint32_t width, uint32_t memory_height, uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face) {
    const bool is_2bpp = format == SCE_GXM_TEXTURE_BASE_FORMAT_PVRT2BPP || format == SCE_GXM_TEXTURE_BASE_FORMAT_PVRTII2BPP;
    const bool is_ii = format == SCE_GXM_TEXTURE_BASE_FORMAT_PVRTII2BPP || format == SCE_GXM_TEXTURE_BASE_FORMAT_PVRTII4BPP;
    if (!ensure_pipelines() || width == 0 || memory_height == 0 || upload_height == 0)
        return false;

    // the decoder works on at least 16 (2bpp) / 8 (4bpp) x 8 pixels, the missing words read as zero
    const uint32_t true_w = std::max(width, is_2bpp ? 16u : 8u);
    const uint32_t true_h = std::max(memory_height, 8u);
    const uint32_t word_w = is_2bpp ? 8 : 4;
    const uint32_t calls = (true_w / word_w) * (true_h / 4);
    const uint64_t out_bytes = static_cast<uint64_t>(width) * upload_height * 4;

    uint64_t raw_offset, out_offset;
    vk::DescriptorSet set;
    if (!stage(cache, src, stored_bytes, out_bytes, raw_offset, out_offset, set))
        return false;

    const PvrtcPush push{
        .src_word = static_cast<uint32_t>(raw_offset / 4),
        .dst_word = static_cast<uint32_t>(out_offset / 4),
        .stored = stored_bytes / 4,
        .bpp = is_2bpp ? 2u : 4u,
        .ii = is_ii ? 1u : 0u,
        .true_w = true_w,
        .true_h = true_h,
        .out_w = width,
        .out_h = upload_height,
        .groups_x = 0
    };
    dispatch_and_copy(cache, pvrtc_pipeline, &push, sizeof(push), set, calls, out_offset, out_bytes, width, upload_height, image_width, upload_height, mip_index, face);
    return true;
}

bool TexDecoder::decode_bc(VKTextureCache &cache, SceGxmTextureBaseFormat format, const uint8_t *src, uint32_t stored_bytes, uint32_t width,
    uint32_t memory_height, uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face, bool swizzled, bool decode) {
    uint32_t fmt_id = 0;
    uint32_t out_element = 0;
    switch (format) {
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC1: fmt_id = 1; out_element = 4; break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC2: fmt_id = 2; out_element = 4; break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC3: fmt_id = 3; out_element = 4; break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC4: fmt_id = 4; out_element = 1; break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC4: fmt_id = 5; out_element = 1; break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_UBC5: fmt_id = 6; out_element = 2; break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_SBC5: fmt_id = 7; out_element = 2; break;
    default:
        break;
    }
    if (decode && fmt_id == 0) {
        LOG_ERROR_ONCE("BC6H / BC7 textures are not decoded (the device cannot sample BCn): 0x{:X}", fmt::underlying(format));
        return false;
    }
    const bool small_block = format == SCE_GXM_TEXTURE_BASE_FORMAT_UBC1 || format == SCE_GXM_TEXTURE_BASE_FORMAT_UBC4 || format == SCE_GXM_TEXTURE_BASE_FORMAT_SBC4;
    const uint32_t block_bytes = small_block ? 8 : 16;
    if (!ensure_pipelines() || width == 0 || memory_height == 0 || upload_height == 0)
        return false;

    const uint32_t blocks_x = (width + 3) / 4;
    const uint32_t grid_y = (memory_height + 3) / 4;
    const uint32_t blocks_y = std::min((upload_height + 3) / 4, grid_y);
    const uint64_t out_bytes = decode ? static_cast<uint64_t>(blocks_x) * 4 * blocks_y * 4 * out_element : static_cast<uint64_t>(blocks_x) * blocks_y * block_bytes;

    uint64_t raw_offset, out_offset;
    vk::DescriptorSet set;
    if (!stage(cache, src, stored_bytes, out_bytes, raw_offset, out_offset, set))
        return false;

    const BcPush push{
        .src_word = static_cast<uint32_t>(raw_offset / 4),
        .dst_word = static_cast<uint32_t>(out_offset / 4),
        .blocks_x = blocks_x,
        .blocks_y = blocks_y,
        .grid_y = grid_y,
        .fmt = decode ? fmt_id : 0,
        .swizzled = swizzled ? 1u : 0u,
        .block_words = block_bytes / 4,
        .groups_x = 0
    };
    // the compressed copy reads whole blocks, the decoded one pixels
    const uint32_t row_length = blocks_x * 4;
    dispatch_and_copy(cache, bc_pipeline, &push, sizeof(push), set, blocks_x * blocks_y, out_offset, out_bytes, row_length,
        decode ? upload_height : static_cast<uint32_t>(align(upload_height, 4)), image_width, upload_height, mip_index, face);
    return true;
}

bool TexDecoder::decode_gather(VKTextureCache &cache, const uint8_t *src, uint32_t stored_bytes, const uint32_t *palette, uint32_t palette_bytes, uint32_t width,
    uint32_t memory_height, uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face, uint32_t layout, uint32_t op, uint32_t texel_bytes) {
    if (!ensure_pipelines() || width == 0 || memory_height == 0 || upload_height == 0)
        return false;
    const uint32_t out_texel = op == 4 ? 2 : (op == 0 ? texel_bytes : 4);
    const uint64_t out_bytes = static_cast<uint64_t>(width) * upload_height * out_texel;
    if (out_bytes == 0 || stored_bytes == 0)
        // an unknown texel size (bits_per_pixel 0): nothing to convert, and no dispatch of zero groups
        return false;

    uint64_t raw_offset, out_offset, palette_offset = 0;
    vk::DescriptorSet set;
    if (!stage(cache, src, stored_bytes, out_bytes, raw_offset, out_offset, set, palette, palette_bytes, &palette_offset))
        return false;

    const GatherPush push{
        .src_word = static_cast<uint32_t>(raw_offset / 4),
        .dst_word = static_cast<uint32_t>(out_offset / 4),
        .pal_word = static_cast<uint32_t>(palette_offset / 4),
        .width = width,
        .height = memory_height,
        .out_rows = upload_height,
        .esz = texel_bytes,
        .layout_id = layout,
        .op = op,
        .src_words = (stored_bytes + 3) / 4,
        .groups_x = 0
    };
    const uint32_t invocations = static_cast<uint32_t>((out_bytes + 3) / 4);
    dispatch_and_copy(cache, gather_pipeline, &push, sizeof(push), set, invocations, out_offset, out_bytes, width, upload_height, image_width, upload_height, mip_index, face);
    return true;
}

} // namespace renderer::vulkan
