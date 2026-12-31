// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

#include <renderer/pixel_order.h>
#include <renderer/present_rows.h>
#include <renderer/vulkan/surface_cache.h>
#include <renderer/vulkan/bit_copies.h>

#include <gxm/functions.h>
#include <renderer/vulkan/gxm_to_vulkan.h>
#include <renderer/vulkan/gpu_resource_cleanup.h>
#include <renderer/functions.h>
#include <renderer/depth_samples.h>
#include <renderer/transfer_fill.h>
#include <renderer/transfer_model.h>
#include <renderer/vulkan/colour_format_model.h>
#include <renderer/vulkan/surface_pack.h>
#include <renderer/vulkan/surface_sync.h>
#include <renderer/vulkan/state.h>
#include <renderer/vulkan/types.h>
#include <renderer/vulkan/raw_copy_policy.h>
#include <renderer/vulkan/render_pass_sync.h>
#include <vkutil/vkutil.h>
#if ECV_ORACLE
#include <ecv_gpu_trace.h>
#endif
#if ECV_ORACLE && defined(__ANDROID__)
#include <android/log.h>
#include <sys/system_properties.h>
#endif

#include <vulkan/vulkan_format_traits.hpp>

#define XXH_INLINE_ALL
#include <xxhash.h>

#if ECV_ORACLE
#include <ecv_frame_capture.h> // oracle: GXM frame capture (debug builds only)
#endif
#if ECV_LAB_PROF
#include <ecv_prof.h>
#endif

#include <atomic>
#include <cmath>
#include <future>
#include <shared_mutex>
#include <string_view>
#include <variant>
#include <limits>
#include <mem/functions.h>
#include <util/align.h>
#include <util/log.h>
#include <util/vector_utils.h>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

extern "C" {
#include <libswscale/swscale.h>
}

namespace renderer::vulkan {
thread_local bool surface_sync_internal_write = false;
thread_local bool brings_pictures = false;
} // namespace renderer::vulkan

static bool format_support_surface_sync(SceGxmColorBaseFormat format) {
    // U2F10F10F10 (emulated with RGBA16F) is converted back by pack_rgba16f_to_u2f10f10f10;
    // games CPU-read such surfaces (e.g. Sonic Transformed's 4x4 auto-exposure measurement)
    return true;
}

static bool format_support_swizzle(SceGxmColorBaseFormat format) {
    // do we support something more than the identity swizzle
    // for now we do not support any texture whose component size
    // are all not the same or not a multiple of a byte
    return format != SCE_GXM_COLOR_BASE_FORMAT_U2F10F10F10
        && format != SCE_GXM_COLOR_BASE_FORMAT_U2U10U10U10
        && format != SCE_GXM_COLOR_BASE_FORMAT_U4U4U4U4
        && format != SCE_GXM_COLOR_BASE_FORMAT_U1U5U5U5
        && format != SCE_GXM_COLOR_BASE_FORMAT_SE5M9M9M9
        && format != SCE_GXM_COLOR_BASE_FORMAT_F11F11F10
        && format != SCE_GXM_COLOR_BASE_FORMAT_U5U6U5;
}

static bool format_need_additional_memory(SceGxmColorBaseFormat format) {
    // we are using 4-component surfaces to emulate them
    // so we can't simply use the allocated memory for them
    return format == SCE_GXM_COLOR_BASE_FORMAT_U8U8U8;
}

namespace renderer::vulkan {

// vkCmdBlitImage only where the probed optimal-tiling features allow it (BLIT_SRC / BLIT_DST, FILTER_LINEAR for a linear blit:
// VUID-vkCmdBlitImage-srcImage-01999 / -dstImage-02000 / -filter-02001; Gravity Rush blits A2R10G10B10 on Mali-G57 without them).
// Otherwise an unscaled, unflipped region between images of the same format is exactly a vkCmdCopyImage (a blit samples texel
// centres, so even a linear filter returns the texels unchanged); everything else - scaled or flipped regions, format
// conversions - is the same blit done as a draw (blit_draw).
void VKSurfaceCache::blit_or_copy(vk::CommandBuffer cmd, vk::Image src, vk::Format src_format, vk::Extent2D src_extent, vk::ImageLayout src_layout,
    vk::Image dst, vk::Format dst_format, vk::ImageLayout dst_layout, const vk::ImageBlit &blit, vk::Filter filter, const char *site) {
    const vk::FormatFeatureFlags sf = optimal_format_features(src_format);
    const vk::FormatFeatureFlags df = optimal_format_features(dst_format);
    const bool can_blit = (sf & vk::FormatFeatureFlagBits::eBlitSrc) && (df & vk::FormatFeatureFlagBits::eBlitDst)
        && (filter != vk::Filter::eLinear || (sf & vk::FormatFeatureFlagBits::eSampledImageFilterLinear));
    if (can_blit) {
        cmd.blitImage(src, src_layout, dst, dst_layout, blit, filter);
        return;
    }
    const vk::Offset3D &s0 = blit.srcOffsets[0], &s1 = blit.srcOffsets[1];
    const vk::Offset3D &d0 = blit.dstOffsets[0], &d1 = blit.dstOffsets[1];
    // a blit of an empty region writes nothing
    if (s1.x == s0.x || s1.y == s0.y || d1.x == d0.x || d1.y == d0.y)
        return;
    if (src_format == dst_format && s1.x > s0.x && s1.y > s0.y && s1.x - s0.x == d1.x - d0.x && s1.y - s0.y == d1.y - d0.y) {
        const vk::ImageCopy copy{
            .srcSubresource = blit.srcSubresource,
            .srcOffset = s0,
            .dstSubresource = blit.dstSubresource,
            .dstOffset = d0,
            .extent = { static_cast<uint32_t>(s1.x - s0.x), static_cast<uint32_t>(s1.y - s0.y), 1 }
        };
        cmd.copyImage(src, src_layout, dst, dst_layout, copy);
        return;
    }
    if (src == dst) {
        // a draw cannot sample the image it renders to: draw from a copy of the source region, with the one-texel border a
        // linear filter reads (clamped to the image, so the edge clamp of the copy is the image's)
        const int32_t bx0 = std::max(std::min(s0.x, s1.x) - 1, 0), by0 = std::max(std::min(s0.y, s1.y) - 1, 0);
        const int32_t bx1 = std::min(std::max(s0.x, s1.x) + 1, static_cast<int32_t>(src_extent.width));
        const int32_t by1 = std::min(std::max(s0.y, s1.y) + 1, static_cast<int32_t>(src_extent.height));
        auto source_copy = std::make_unique<vkutil::Image>(static_cast<uint32_t>(bx1 - bx0), static_cast<uint32_t>(by1 - by0), src_format);
        source_copy->init_image(vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled);
        source_copy->transition_to_discard(cmd, vkutil::ImageLayout::TransferDst);
        const vk::ImageCopy region_copy{
            .srcSubresource = blit.srcSubresource,
            .srcOffset = { bx0, by0, 0 },
            .dstSubresource = vkutil::color_subresource_layer,
            .dstOffset = { 0, 0, 0 },
            .extent = { source_copy->width, source_copy->height, 1 }
        };
        cmd.copyImage(src, src_layout, source_copy->image, vk::ImageLayout::eTransferDstOptimal, region_copy);
        source_copy->transition_to(cmd, vkutil::ImageLayout::TransferSrc);
        vk::ImageBlit shifted = blit;
        shifted.srcSubresource = vkutil::color_subresource_layer;
        for (vk::Offset3D &o : shifted.srcOffsets) {
            o.x -= bx0;
            o.y -= by0;
        }
        // the edge clamp of the copy is the image's only where the copy reaches the image edge; elsewhere the border texel
        // is the only texel outside the region a blit's filter can read
        const bool drawn = blit_draw(cmd, source_copy->image, src_format, vk::Extent2D{ source_copy->width, source_copy->height },
            vk::ImageLayout::eTransferSrcOptimal, dst, dst_format, dst_layout, shifted, filter, site);
        state.frame().destroy_queue.add_image(*source_copy);
        if (drawn)
            return;
    } else if (blit_draw(cmd, src, src_format, src_extent, src_layout, dst, dst_format, dst_layout, blit, filter, site))
        return;
    LOG_ERROR_ONCE("{}: {} -> {} has neither blit support nor a draw path (format features {} / {}): region not written", site,
        vk::to_string(src_format), vk::to_string(dst_format), vk::to_string(sf), vk::to_string(df));
}

vk::FormatFeatureFlags VKSurfaceCache::optimal_format_features(vk::Format format) {
    auto it = format_features_cache.find(static_cast<VkFormat>(format));
    if (it == format_features_cache.end()) {
        vk::FormatFeatureFlags features = state.physical_device.getFormatProperties(format).optimalTilingFeatures;
        // debug/lab force "no-blit" (gpu_caps.h): exercise the copy / draw paths of blit_or_copy on a driver that can blit
        if (state.gpu_forced.no_blit)
            features &= ~(vk::FormatFeatureFlagBits::eBlitSrc | vk::FormatFeatureFlagBits::eBlitDst);
        it = format_features_cache.emplace(static_cast<VkFormat>(format), features).first;
    }
    return it->second;
}

vk::ImageUsageFlags VKSurfaceCache::blit_draw_usages(vk::Format format) {
    const vk::FormatFeatureFlags features = optimal_format_features(format);
    vk::ImageUsageFlags usages{};
    if (features & vk::FormatFeatureFlagBits::eSampledImage)
        usages |= vk::ImageUsageFlagBits::eSampled;
    if (features & vk::FormatFeatureFlagBits::eColorAttachment)
        usages |= vk::ImageUsageFlagBits::eColorAttachment;
    return usages;
}

#include "surface_blit_spv.inc"

namespace {
// layout of the push constants of shaders-builtin/vulkan/surface_blit.frag
struct BlitDrawPushConstants {
    float src_origin[2];
    float src_per_dst[2];
    float dst_origin[2];
    float inv_src_size[2];
    int32_t src_max[2];
    int32_t linear;
};

// 0 = float (unorm, snorm, float, srgb), 1 = uint, 2 = sint: the sampler and output type of the draw
int blit_numeric_variant(vk::Format format) {
    const std::string_view numeric = vk::componentNumericFormat(format, 0);
    return numeric == "UINT" ? 1 : (numeric == "SINT" ? 2 : 0);
}
} // namespace

// The blit as a draw (blit_or_copy), same sample positions and filtering as vkCmdBlitImage (surface_blit.frag). The images need
// SAMPLED (source) and COLOR_ATTACHMENT (destination) usage: the images that get blitted are created with blit_draw_usages. Both
// are in src_layout / dst_layout before and after; the barriers here continue the caller's transfer-stage barriers and hand back
// with all-commands scopes, so the caller's later transfer-stage barriers stay correct.
bool VKSurfaceCache::blit_draw(vk::CommandBuffer cmd, vk::Image src, vk::Format src_format, vk::Extent2D src_extent, vk::ImageLayout src_layout,
    vk::Image dst, vk::Format dst_format, vk::ImageLayout dst_layout, const vk::ImageBlit &blit, vk::Filter filter, const char *site) {
    const int variant = blit_numeric_variant(src_format);
    const vk::FormatFeatureFlags sf = optimal_format_features(src_format);
    const vk::FormatFeatureFlags df = optimal_format_features(dst_format);
    // a blit allows a linear filter only for non-integer formats
    const bool linear = filter == vk::Filter::eLinear && variant == 0;
    if (src == dst || !src_extent.width || !src_extent.height || variant != blit_numeric_variant(dst_format)
        || !(sf & vk::FormatFeatureFlagBits::eSampledImage) || (linear && !(sf & vk::FormatFeatureFlagBits::eSampledImageFilterLinear))
        || !(df & vk::FormatFeatureFlagBits::eColorAttachment))
        return false;

    if (!blit_draw_desc_layout) {
        blit_draw_vert = vkutil::load_shader(state.device, surface_blit_vert_spv, sizeof(surface_blit_vert_spv));
        blit_draw_frag[0] = vkutil::load_shader(state.device, surface_blit_frag_float_spv, sizeof(surface_blit_frag_float_spv));
        blit_draw_frag[1] = vkutil::load_shader(state.device, surface_blit_frag_uint_spv, sizeof(surface_blit_frag_uint_spv));
        blit_draw_frag[2] = vkutil::load_shader(state.device, surface_blit_frag_sint_spv, sizeof(surface_blit_frag_sint_spv));
        for (size_t i = 0; i < blit_draw_samplers.size(); i++) {
            const vk::Filter f = i ? vk::Filter::eLinear : vk::Filter::eNearest;
            blit_draw_samplers[i] = state.device.createSampler(vk::SamplerCreateInfo{
                .magFilter = f,
                .minFilter = f,
                .mipmapMode = vk::SamplerMipmapMode::eNearest,
                .addressModeU = vk::SamplerAddressMode::eClampToEdge,
                .addressModeV = vk::SamplerAddressMode::eClampToEdge,
                .addressModeW = vk::SamplerAddressMode::eClampToEdge,
                .maxLod = 0.0f });
        }
        const vk::DescriptorSetLayoutBinding binding{
            .binding = 0,
            .descriptorType = vk::DescriptorType::eCombinedImageSampler,
            .descriptorCount = 1,
            .stageFlags = vk::ShaderStageFlagBits::eFragment
        };
        vk::DescriptorSetLayoutCreateInfo layout_info{};
        layout_info.setBindings(binding);
        blit_draw_desc_layout = state.device.createDescriptorSetLayout(layout_info);
        const vk::PushConstantRange push_range{ .stageFlags = vk::ShaderStageFlagBits::eFragment, .offset = 0, .size = sizeof(BlitDrawPushConstants) };
        vk::PipelineLayoutCreateInfo pl_info{};
        pl_info.setSetLayouts(blit_draw_desc_layout);
        pl_info.setPushConstantRanges(push_range);
        blit_draw_pipeline_layout = state.device.createPipelineLayout(pl_info);
    }

    const uint64_t key = (static_cast<uint64_t>(dst_format) << 2) | static_cast<uint64_t>(variant);
    auto pipeline_it = blit_draw_pipelines.find(key);
    if (pipeline_it == blit_draw_pipelines.end()) {
        const vk::AttachmentDescription attachment{
            .format = dst_format,
            .samples = vk::SampleCountFlagBits::e1,
            .loadOp = vk::AttachmentLoadOp::eLoad,
            .storeOp = vk::AttachmentStoreOp::eStore,
            .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
            .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
            .initialLayout = vk::ImageLayout::eColorAttachmentOptimal,
            .finalLayout = vk::ImageLayout::eColorAttachmentOptimal
        };
        const vk::AttachmentReference color_ref{ .attachment = 0, .layout = vk::ImageLayout::eColorAttachmentOptimal };
        vk::SubpassDescription subpass{ .pipelineBindPoint = vk::PipelineBindPoint::eGraphics };
        subpass.setColorAttachments(color_ref);
        vk::RenderPassCreateInfo rp_info{};
        rp_info.setAttachments(attachment);
        rp_info.setSubpasses(subpass);
        BlitDrawPipeline created{};
        created.render_pass = state.device.createRenderPass(rp_info);

        const std::array<vk::PipelineShaderStageCreateInfo, 2> stages{
            vk::PipelineShaderStageCreateInfo{ .stage = vk::ShaderStageFlagBits::eVertex, .module = blit_draw_vert, .pName = "main" },
            vk::PipelineShaderStageCreateInfo{ .stage = vk::ShaderStageFlagBits::eFragment, .module = blit_draw_frag[variant], .pName = "main" }
        };
        const vk::PipelineVertexInputStateCreateInfo vertex_input{};
        const vk::PipelineInputAssemblyStateCreateInfo input_assembly{ .topology = vk::PrimitiveTopology::eTriangleList };
        const vk::PipelineViewportStateCreateInfo viewport_state{ .viewportCount = 1, .scissorCount = 1 };
        const vk::PipelineRasterizationStateCreateInfo rasterization{
            .polygonMode = vk::PolygonMode::eFill,
            .cullMode = vk::CullModeFlagBits::eNone,
            .frontFace = vk::FrontFace::eCounterClockwise,
            .lineWidth = 1.0f
        };
        const vk::PipelineMultisampleStateCreateInfo multisample{ .rasterizationSamples = vk::SampleCountFlagBits::e1 };
        const vk::PipelineColorBlendAttachmentState blend_attachment{
            .blendEnable = VK_FALSE,
            .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA
        };
        vk::PipelineColorBlendStateCreateInfo color_blend{};
        color_blend.setAttachments(blend_attachment);
        const std::array<vk::DynamicState, 2> dynamic_states{ vk::DynamicState::eViewport, vk::DynamicState::eScissor };
        vk::PipelineDynamicStateCreateInfo dynamic{};
        dynamic.setDynamicStates(dynamic_states);
        vk::GraphicsPipelineCreateInfo pipeline_info{
            .pVertexInputState = &vertex_input,
            .pInputAssemblyState = &input_assembly,
            .pViewportState = &viewport_state,
            .pRasterizationState = &rasterization,
            .pMultisampleState = &multisample,
            .pColorBlendState = &color_blend,
            .pDynamicState = &dynamic,
            .layout = blit_draw_pipeline_layout,
            .renderPass = created.render_pass,
            .subpass = 0
        };
        pipeline_info.setStages(stages);
        created.pipeline = state.device.createGraphicsPipeline(state.pipeline_cache.driver_cache().handle, pipeline_info).value;
        pipeline_it = blit_draw_pipelines.emplace(key, created).first;
        LOG_WARN("{}: no blit support for {} -> {}, the blit is drawn", site, vk::to_string(src_format), vk::to_string(dst_format));
    }

    const vk::Offset3D &s0 = blit.srcOffsets[0], &s1 = blit.srcOffsets[1];
    const vk::Offset3D &d0 = blit.dstOffsets[0], &d1 = blit.dstOffsets[1];
    const int32_t rx0 = std::min(d0.x, d1.x), ry0 = std::min(d0.y, d1.y);
    const uint32_t rw = static_cast<uint32_t>(std::abs(d1.x - d0.x)), rh = static_cast<uint32_t>(std::abs(d1.y - d0.y));
    const auto range_of = [](const vk::ImageSubresourceLayers &layers) {
        return vk::ImageSubresourceRange{ layers.aspectMask, layers.mipLevel, 1, layers.baseArrayLayer, 1 };
    };

    // per-blit objects, freed with the frame like the surface cache's other transient objects
    const auto make_view = [&](vk::Image image, vk::Format format, const vk::ImageSubresourceLayers &layers) {
        return state.device.createImageView(vk::ImageViewCreateInfo{
            .image = image,
            .viewType = vk::ImageViewType::e2D,
            .format = format,
            .components = {},
            .subresourceRange = range_of(layers) });
    };
    vk::ImageView src_view = make_view(src, src_format, blit.srcSubresource);
    vk::ImageView dst_view = make_view(dst, dst_format, blit.dstSubresource);
    vk::Framebuffer framebuffer = state.device.createFramebuffer(vk::FramebufferCreateInfo{
        .renderPass = pipeline_it->second.render_pass,
        .attachmentCount = 1,
        .pAttachments = &dst_view,
        .width = static_cast<uint32_t>(rx0) + rw,
        .height = static_cast<uint32_t>(ry0) + rh,
        .layers = 1 });
    const vk::DescriptorPoolSize pool_size{ vk::DescriptorType::eCombinedImageSampler, 1 };
    vk::DescriptorPoolCreateInfo pool_info{ .maxSets = 1 };
    pool_info.setPoolSizes(pool_size);
    vk::DescriptorPool pool = state.device.createDescriptorPool(pool_info);
    vk::DescriptorSetAllocateInfo alloc_info{ .descriptorPool = pool };
    alloc_info.setSetLayouts(blit_draw_desc_layout);
    const vk::DescriptorSet set = state.device.allocateDescriptorSets(alloc_info)[0];
    const vk::ImageLayout sampled_layout = src_layout == vk::ImageLayout::eGeneral ? vk::ImageLayout::eGeneral : vk::ImageLayout::eShaderReadOnlyOptimal;
    const vk::DescriptorImageInfo image_info{ blit_draw_samplers[linear ? 1 : 0], src_view, sampled_layout };
    vk::WriteDescriptorSet write{ .dstSet = set, .dstBinding = 0, .dstArrayElement = 0, .descriptorType = vk::DescriptorType::eCombinedImageSampler };
    write.setImageInfo(image_info);
    state.device.updateDescriptorSets(write, {});

    const vk::AccessFlags later_access = vk::AccessFlagBits::eMemoryRead | vk::AccessFlagBits::eMemoryWrite;
    {
        const std::array<vk::ImageMemoryBarrier, 2> barriers{
            vk::ImageMemoryBarrier{ .srcAccessMask = vk::AccessFlagBits::eMemoryWrite, .dstAccessMask = vk::AccessFlagBits::eShaderRead,
                .oldLayout = src_layout, .newLayout = sampled_layout, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = src, .subresourceRange = range_of(blit.srcSubresource) },
            vk::ImageMemoryBarrier{ .srcAccessMask = vk::AccessFlagBits::eMemoryWrite,
                .dstAccessMask = vk::AccessFlagBits::eColorAttachmentRead | vk::AccessFlagBits::eColorAttachmentWrite,
                .oldLayout = dst_layout, .newLayout = vk::ImageLayout::eColorAttachmentOptimal, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = dst, .subresourceRange = range_of(blit.dstSubresource) }
        };
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands,
            vk::PipelineStageFlagBits::eFragmentShader | vk::PipelineStageFlagBits::eColorAttachmentOutput, {}, {}, {}, barriers);
    }

    const vk::RenderPassBeginInfo begin_info{
        .renderPass = pipeline_it->second.render_pass,
        .framebuffer = framebuffer,
        .renderArea = vk::Rect2D{ vk::Offset2D{ rx0, ry0 }, vk::Extent2D{ rw, rh } }
    };
    cmd.beginRenderPass(begin_info, vk::SubpassContents::eInline);
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline_it->second.pipeline);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, blit_draw_pipeline_layout, 0, set, {});
    const vk::Viewport viewport{ static_cast<float>(rx0), static_cast<float>(ry0), static_cast<float>(rw), static_cast<float>(rh), 0.0f, 1.0f };
    cmd.setViewport(0, viewport);
    cmd.setScissor(0, begin_info.renderArea);
    BlitDrawPushConstants pc{};
    pc.src_origin[0] = static_cast<float>(s0.x);
    pc.src_origin[1] = static_cast<float>(s0.y);
    pc.src_per_dst[0] = static_cast<float>(s1.x - s0.x) / static_cast<float>(d1.x - d0.x);
    pc.src_per_dst[1] = static_cast<float>(s1.y - s0.y) / static_cast<float>(d1.y - d0.y);
    pc.dst_origin[0] = static_cast<float>(d0.x);
    pc.dst_origin[1] = static_cast<float>(d0.y);
    pc.inv_src_size[0] = 1.0f / static_cast<float>(src_extent.width);
    pc.inv_src_size[1] = 1.0f / static_cast<float>(src_extent.height);
    pc.src_max[0] = static_cast<int32_t>(src_extent.width) - 1;
    pc.src_max[1] = static_cast<int32_t>(src_extent.height) - 1;
    pc.linear = linear ? 1 : 0;
    cmd.pushConstants(blit_draw_pipeline_layout, vk::ShaderStageFlagBits::eFragment, 0, sizeof(pc), &pc);
    cmd.draw(3, 1, 0, 0);
    cmd.endRenderPass();

    {
        const std::array<vk::ImageMemoryBarrier, 2> barriers{
            vk::ImageMemoryBarrier{ .srcAccessMask = {}, .dstAccessMask = later_access, .oldLayout = sampled_layout, .newLayout = src_layout,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = src,
                .subresourceRange = range_of(blit.srcSubresource) },
            vk::ImageMemoryBarrier{ .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite, .dstAccessMask = later_access,
                .oldLayout = vk::ImageLayout::eColorAttachmentOptimal, .newLayout = dst_layout, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = dst, .subresourceRange = range_of(blit.dstSubresource) }
        };
        // everything but the vertex stage (rt_sampling_stages)
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eFragmentShader | vk::PipelineStageFlagBits::eColorAttachmentOutput,
            rt_sampling_stages | rt_attachment_write_stages | vk::PipelineStageFlagBits::eComputeShader | vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, barriers);
    }

    vkutil::DestroyQueue &destroy_queue = state.frame().destroy_queue;
    destroy_queue.add(src_view);
    destroy_queue.add(dst_view);
    destroy_queue.add(framebuffer);
    destroy_queue.add(pool);
    return true;
}

static bool is_small_linear_writeback_surface(const ColorSurfaceCacheInfo &surface) {
    constexpr uint32_t small_surface_limit = 512;
    return surface.tiling == SurfaceTiling::Linear
        && surface.original_width <= small_surface_limit
        && surface.original_height <= small_surface_limit;
}

static bool surface_sync_needs_u4u4u4u4_repack(SceGxmColorBaseFormat format, vk::Format host_format) {
    return format == SCE_GXM_COLOR_BASE_FORMAT_U4U4U4U4
        && (host_format == vk::Format::eR8G8B8A8Unorm
            || host_format == vk::Format::eR8G8B8A8Srgb);
}

static bool surface_sync_needs_u4u4u4u4_repack(const ColorSurfaceCacheInfo &surface) {
    return surface_sync_needs_u4u4u4u4_repack(surface.format, surface.texture.format);
}

static bool surface_sync_needs_f10_repack(SceGxmColorBaseFormat format, vk::Format host_format) {
    return format == SCE_GXM_COLOR_BASE_FORMAT_U2F10F10F10 && host_format == vk::Format::eR16G16B16A16Sfloat;
}

static bool surface_sync_needs_f10_repack(const ColorSurfaceCacheInfo &surface) {
    return surface_sync_needs_f10_repack(surface.format, surface.texture.format);
}

static bool surface_sync_needs_se5_repack(SceGxmColorBaseFormat format, vk::Format host_format) {
    return format == SCE_GXM_COLOR_BASE_FORMAT_SE5M9M9M9 && host_format == vk::Format::eR16G16B16A16Sfloat;
}

static bool surface_sync_needs_se5_repack(const ColorSurfaceCacheInfo &surface) {
    return surface_sync_needs_se5_repack(surface.format, surface.texture.format);
}

// host format != guest layout for the fallback formats of the colour format model (P7), see colourmodel::Repack
static colourmodel::Repack surface_fallback_repack(SceGxmColorBaseFormat format, vk::Format host_format) {
    const colourmodel::Repack r = colourmodel::repack_for(format, host_format);
    switch (r) {
    case colourmodel::Repack::None:
    case colourmodel::Repack::U4444_RGBA8:
    case colourmodel::Repack::U2F10F10F10_F16:
    case colourmodel::Repack::SE5M9M9M9_F16:
        return colourmodel::Repack::None; // the dedicated paths above
    default:
        return r;
    }
}

static colourmodel::Repack surface_fallback_repack(const ColorSurfaceCacheInfo &surface) {
    return surface_fallback_repack(surface.format, surface.texture.format);
}

static bool surface_sync_needs_cpu_repack(const ColorSurfaceCacheInfo &surface) {
    return surface_sync_needs_f10_repack(surface) || surface_sync_needs_se5_repack(surface)
        || surface_fallback_repack(surface) != colourmodel::Repack::None;
}

static bool protect_surface(MemState &mem, ColorSurfaceCacheInfo &info) {
    // A read only has to be trapped while the surface is not yet written back every scene
    // (a surface whose sync state came from elsewhere, e.g. a save state); once it is, reads
    // see current bytes and trapping them would only cost a fault per re-arm.
    const bool trap_reads = (info.tiling == SurfaceTiling::Linear
        && format_support_surface_sync(info.format))
        && !(info.need_surface_sync && *info.need_surface_sync);

    // Every surface, whatever its size, is trapped over the whole page span that covers its bytes
    // (B131: small surfaces used to be untracked and big ones skipped their first/last partial page).
    // Faults from unrelated data sharing those pages are not guessed away: the fired trap is judged by
    // refresh_guest_trap (exact write address, then a hash of the surface bytes).
    const uint32_t addr_start = align_down(info.data.address(), KiB(4));
    const uint32_t addr_end = align(info.data.address() + info.total_bytes, KiB(4));
    const uint32_t surface_begin = info.data.address();
    const uint32_t surface_end = info.data.address() + info.total_bytes;

    // Use MemPerm::None to trap both reads and writes for surfaces that support sync,
    // MemPerm::ReadOnly to trap only writes for other surfaces
    MemPerm perm = trap_reads ? MemPerm::None : MemPerm::ReadOnly;
    std::shared_ptr<bool> need_sync = trap_reads ? info.need_surface_sync : nullptr;
    std::shared_ptr<bool> dirty = info.dirty;
    // The trap belongs to the surface: once it is armed anew or gone, the watch of the old one is void. The emulator's own write-back of
    // every scene does not end it, so nothing has to be protected again per frame and a write of the CPU after it is still seen.
    std::weak_ptr<GuestTrapState> weak_trap = info.guest_trap;

    return add_protect(mem, addr_start, addr_end - addr_start, perm,
        [dirty, need_sync, weak_trap, surface_begin, surface_end](Address fault, bool write) {
            const std::shared_ptr<GuestTrapState> trap = weak_trap.lock();
            if (!trap)
                return true;
            // the segment is one-shot: whatever happens below, the surface is unarmed from now on
            trap->fired.store(true);
#if ECV_ORACLE
            ecv::oracle::fcap::note_memory_write(fault, 1, surface_sync_internal_write);
#endif
            // ignore our own guest write-backs (the hash baseline is not used for synced surfaces)
            if (write && surface_sync_internal_write) {
                trap->emulator_wrote.store(true);
                return true;
            }
            if (write) {
                if (fault >= surface_begin && fault < surface_end) {
                    trap->write_inside.store(true);
                    // with an arm-time hash the bytes decide (refresh_guest_trap); without one the fault is the proof
                    if (!trap->verify_by_hash.load())
                        *dirty = true;
                }
                // else: a write to data sharing the page. It may still sweep into the surface; judged by hash
                return true;
            }
            if (need_sync) {
                trap->read_fired.store(true);
                *need_sync = true;
            }
            return true;
        },
        info.guest_trap, [weak_trap] {
            if (const std::shared_ptr<GuestTrapState> trap = weak_trap.lock())
                trap->emulator_wrote.store(true);
        });
}

bool VKSurfaceCache::arm_guest_trap(MemState &mem, ColorSurfaceCacheInfo &info) {
    info.guest_trap = std::make_shared<GuestTrapState>();

    // Baseline first: while the surface is unarmed its bytes are readable without a trap (a linear
    // surface's trap also catches reads). A CPU write in the few instructions before add_protect is
    // not trapped; it is only missed if it also hits no later fault, and such a write targets memory
    // the GPU image already superseded.
    // A surface the GPU writes back every scene changes its bytes without a CPU write, so its hash is
    // never consulted (judge_trap): skip hashing it on every re-arm.
    info.guest_hash_valid = false;
    const bool gpu_writes_memory = info.need_surface_sync && *info.need_surface_sync;
    if (!gpu_writes_memory && info.total_bytes != 0 && info.total_bytes <= surface_policy::verify_hash_limit_bytes
        && is_valid_addr_range(mem, info.data.address(), info.data.address() + info.total_bytes)) {
        info.guest_hash = XXH3_64bits(info.data.get(mem), info.total_bytes);
        info.guest_hash_valid = true;
        info.guest_trap->verify_by_hash.store(true);
    }
    return protect_surface(mem, info);
}

void VKSurfaceCache::refresh_guest_trap(MemState &mem, ColorSurfaceCacheInfo &info) {
    if (!info.data || !info.guest_trap || !info.guest_trap->fired.load())
        return;
    // the fault handler flags the trap before it opens the pages: wait until it has finished
    { const std::lock_guard<std::mutex> handler_done(mem.protect_mutex); }

    surface_policy::TrapObservation observation;
    observation.fired = true;
    observation.write_inside_range = info.guest_trap->write_inside.load();
    observation.baseline_valid = info.guest_hash_valid;
    observation.gpu_writes_memory = info.need_surface_sync && *info.need_surface_sync;
    observation.emulator_wrote = info.guest_trap->emulator_wrote.load();
    if (observation.baseline_valid && !observation.gpu_writes_memory) {
        observation.hash_differs = !is_valid_addr_range(mem, info.data.address(), info.data.address() + info.total_bytes)
            || XXH3_64bits(info.data.get(mem), info.total_bytes) != info.guest_hash;
    }
    if (surface_policy::judge_trap(observation) == surface_policy::TrapVerdict::CpuWrote)
        *info.dirty = true;
    arm_guest_trap(mem, info);
}

bool VKSurfaceCache::gpu_writes_guest_range(Address begin, Address end) const {
    for (const auto &[address, surface] : color_address_lookup) {
        if (surface && surface->need_surface_sync && *surface->need_surface_sync
            && address < end && begin < static_cast<uint64_t>(address) + surface->total_bytes)
            return true;
    }
    return false;
}

bool VKSurfaceCache::protect_cached_surface(MemState &mem, ColorSurfaceCacheInfo &info) {
    return arm_guest_trap(mem, info);
}

void VKSurfaceCache::destroy_framebuffers(vk::ImageView view) {
    vkutil::DestroyQueue &destroy_queue = state.frame().destroy_queue;
    for (auto it = framebuffer_array.begin(); it != framebuffer_array.end();) {
        // if the color of depth-stencil match the one of the render_target, this won't be used anymore
        if (it->first.first == view || it->first.second == view) {
            destroy_queue.add(it->second.standard);
            destroy_queue.add(it->second.shader_interlock);
            if (it->second.shell_fetch_snapshot)
                destroy_queue.add_image(*it->second.shell_fetch_snapshot);
            it = framebuffer_array.erase(it);
        } else {
            it = std::next(it);
        }
    }
}

vk::ImageView VKSurfaceCache::surface_view(ColorSurfaceCacheInfo &info, const vk::Format format, const vk::ComponentMapping &mapping) {
    for (const ColorSurfaceCacheInfo::View &other : info.other_views) {
        if (other.format == format && other.mapping == mapping)
            return other.view;
    }
    const vk::ImageViewCreateInfo view_info{
        .image = info.texture.image,
        .viewType = vk::ImageViewType::e2D,
        .format = format,
        .components = mapping,
        .subresourceRange = vkutil::color_subresource_range
    };
    return info.other_views.emplace_back(format, mapping, state.device.createImageView(view_info)).view;
}

void VKSurfaceCache::note_pass_write(const vkutil::Image &color, const uint64_t color_before, const vkutil::Image *raw, const uint64_t raw_before, const vkutil::sync::IRect &written) {
    if (!last_written_surface || &last_written_surface->texture != &color)
        return;
    for (CastedTexture &casted : last_written_surface->casted_textures) {
        if (casted.source_id == 0 || casted.source_id != (casted.source_raw ? raw_before : color_before))
            continue;
        casted.source_id = casted.source_raw ? (raw ? raw->sync.content_id : 0) : color.sync.content_id;
        casted.source_dirty.add(written);
    }
}

void VKSurfaceCache::record_pending_cast(PendingCast &cast, VKContext &context) {
    // A source no scene has written since an earlier scene finished is complete before this scene's commands run: its cast is recorded
    // ahead of them in the prerender command buffer instead of splitting the render pass that is open. The surface the running scene renders
    // into keeps being written by every recording of that scene (macroblock restarts, mid-scene flushes), whatever its stamp says.
    const bool source_settled = cast.info->last_write_scene != ~0ull && cast.info->last_write_scene != context.scene_timestamp
        && cast.info != last_written_surface
        // an MSAA scene keeps its samples only inside one render pass instance: its casts keep splitting it (the unsplit scene antialiases
        // edges differently from every earlier build)
        && !context.ms_scene.active;
    // The surface a macroblock-sync scene renders to: what no draw of the open pass has touched is complete once the passes before it are,
    // so it is copied between them and the open pass (which is emitted when it ends) and the open pass goes on.
    const bool own_macroblocks = context.render_target && context.render_target->has_macroblock_sync && !context.ms_scene.active
        && &cast.info->texture == context.current_color_base_image;
    const bool ahead_of_pass = own_macroblocks && context.in_renderpass && !context.scene_writes.open_pass_wrote(cast.read);
    if (own_macroblocks)
        cast.info->casted_textures[cast.casted_index].scene_point = context.scene_writes.mark();
    const bool pre_scene = !own_macroblocks
        && (source_settled || (cast.info->last_scene_rendered == context.scene_timestamp && context.scene_has_drawn));
#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::cast(pre_scene ? "RECORD_PRE" : ahead_of_pass ? "RECORD_AHEAD" : "RECORD_MID", cast.info->data.address(), 0, 0, 0, 0, false, cast.info->last_scene_rendered);
#endif
    if (pre_scene) {
        cast.record(context.prerender_cmd, false);
        return;
    }

    if (!ahead_of_pass) {
#if ECV_ORACLE
        ecv::oracle::gpu::rp_reason("cast_copy");
#endif
#if ECV_LAB_PROF
        ecv::oracle::prof::pass_reason(ecv::oracle::prof::PR_CAST_COPY);
#endif
        if (context.in_renderpass)
            context.stop_render_pass();
    }

    const vk::CommandBuffer cmd = ahead_of_pass ? context.primary_cmd : context.render_cmd;
    {
        // the surface was just rendered: make it visible to the transfer / compute cast
        vkutil::sync::Batch batch;
        cast.info->texture.use_in_place(batch, vkutil::sync::S::eTransfer | vkutil::sync::S::eComputeShader,
            vkutil::sync::A::eTransferRead | vkutil::sync::A::eShaderRead);
        batch.flush(cmd);
    }

    cast.record(cmd, true);
}

ColorSurfaceCacheInfo *VKSurfaceCache::find_transfer_surface(MemState &mem, Address address, const bool strict) {
    auto it = color_address_lookup.upper_bound(address);
    if (it == color_address_lookup.begin())
        return nullptr;
    --it;
    ColorSurfaceCacheInfo *info = it->second;
    if (info == nullptr || !info->texture.image || address >= it->first + info->total_bytes)
        return nullptr;
    // a surface the guest wrote to since its last upload has stale image content: the CPU transfer handles it
    refresh_guest_trap(mem, *info);
    if (*info->dirty)
        return nullptr;
    // the image must hold the 8888 bytes of the guest in order: identity swizzle, plain RGBA8, no raw alias
    // (not strict: a pixel snapshot only needs a linear surface of the guest's channels without a raw alias; the caller checks the format)
    if (info->tiling != SurfaceTiling::Linear || info->raw_image)
        return nullptr;
    if (strict && (info->format != SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8 || info->swizzle.r != vk::ComponentSwizzle::eR || info->texture.format != vk::Format::eR8G8B8A8Unorm))
        return nullptr;
    return info;
}

static transfer::SurfaceGeometry transfer_geometry(const ColorSurfaceCacheInfo &surface) {
    return { surface.data.address(), surface.stride_bytes, surface.original_width, surface.original_height, static_cast<uint32_t>(gxm::bits_per_pixel(surface.format) / 8) };
}

std::array<vk::Offset3D, 2> VKSurfaceCache::scaled_rect(const ColorSurfaceCacheInfo &surface, const transfer::PixelRect &rect) const {
    const auto scaled = [this](const uint32_t v, const uint32_t limit) {
        return static_cast<int32_t>(std::min<float>(std::floor(v * state.res_multiplier), static_cast<float>(limit)));
    };
    return { vk::Offset3D{ scaled(rect.x, surface.texture.width), scaled(rect.y, surface.texture.height), 0 },
        vk::Offset3D{ scaled(rect.x + rect.w, surface.texture.width), scaled(rect.y + rect.h, surface.texture.height), 1 } };
}

vk::CommandBuffer VKSurfaceCache::transfer_commands(VKContext &context) {
    // The transfer is recorded into the scene command stream, in order with the draws that wrote the surfaces and the scenes that read the
    // destination (a separate submission cannot be ordered against a scene that is still being recorded). Between two scenes a recording
    // is opened for it. All barriers are the vkutil sync tracker's (transition_to / the surface sync's own use_in_place).
    if (!context.render_target)
        return nullptr;
    if (!context.is_recording)
        context.start_recording();
#if ECV_LAB_PROF
    if (context.in_renderpass)
        ecv::oracle::prof::pass_reason(ecv::oracle::prof::PR_TRANSFER);
#endif
    if (context.in_renderpass)
        context.stop_render_pass();
    context.holds_between_scenes_work = context.between_scenes;
    return context.render_cmd;
}

void VKSurfaceCache::note_transfer_write(ColorSurfaceCacheInfo &surface, const transfer::PixelRect &rect, const bool write_back) {
    VKContext &context = *static_cast<VKContext *>(state.context);
    surface.last_frame_rendered = context.frame_timestamp;
    surface.last_render_seq = ++op_seq;
    surface.last_write_scene = context.scene_timestamp;
    if (!write_back)
        return;

    // the destination now holds newer content than guest memory: mark what was written (write-back bounds) and write it
    // back like the end of a scene would, so that guest reads of the destination see the transfer
    const int32_t x0 = static_cast<int32_t>(rect.x), y0 = static_cast<int32_t>(rect.y);
    const int32_t x1 = static_cast<int32_t>(rect.x + rect.w), y1 = static_cast<int32_t>(rect.y + rect.h);
    surface.scene_x0 = x0;
    surface.scene_y0 = y0;
    surface.scene_x1 = x1;
    surface.scene_y1 = y1;
    const auto align_down32 = [](int32_t v) { return (v / 32) * 32; };
    const auto align_up32 = [&](int32_t v, int32_t limit) { return std::min(((v + 31) / 32) * 32, limit); };
    surface.written_x0 = std::min(surface.written_x0, align_down32(x0));
    surface.written_y0 = std::min(surface.written_y0, align_down32(y0));
    surface.written_x1 = std::max(surface.written_x1, align_up32(x1, surface.original_width));
    surface.written_y1 = std::max(surface.written_y1, align_up32(y1, surface.original_height));

    // written back to guest memory by the scene stream itself (the bytes of these surfaces need no CPU post step)
    ColorSurfaceCacheInfo *prev_last_written = last_written_surface;
    *surface.need_surface_sync = true;
    last_written_surface = &surface;
    ColorSurfaceCacheInfo *synced = perform_surface_sync();
    last_written_surface = prev_last_written;
    // queued behind the submit that carries this transfer: DoubleBuffer forwards the mirror the sync wrote to guest memory, the zero-copy
    // mapping (the sync wrote guest memory itself) tells the write traps
    if (synced != nullptr && synced->need_buffer_sync) {
        if (const auto request = context.make_buffer_sync_request(*synced))
            context.pending_buffer_syncs.push_back(*request);
    }
    context.transfer_unsubmitted = true;
}

bool VKSurfaceCache::try_transfer_color_gpu(MemState &mem, const ColorTransferKind kind, const SceGxmTransferImage &src, const SceGxmTransferImage &dst,
    const SceGxmTransferType src_type, const SceGxmTransferType dst_type) {
    // the surface sync writes the destination back to guest memory (the DoubleBuffer mapping forwards its mirror like a scene end does)
    if (!state.features.enable_memory_mapping)
        return false;
    constexpr SceGxmTransferFormat rgba8 = SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR;
    if (dst.format != rgba8 || dst_type != SCE_GXM_TRANSFER_LINEAR || src.format != rgba8 || src_type != SCE_GXM_TRANSFER_LINEAR)
        return false;
    VKContext &context = *static_cast<VKContext *>(state.context);

    const uint32_t dst_w = kind == ColorTransferKind::Copy ? src.width : dst.width;
    const uint32_t dst_h = kind == ColorTransferKind::Copy ? src.height : dst.height;
    if (kind == ColorTransferKind::Downscale && !transfer::is_exact_half(src.width, src.height, dst_w, dst_h))
        return false;
    if (dst.stride <= 0 || src.stride <= 0)
        return false;

    ColorSurfaceCacheInfo *dst_info = find_transfer_surface(mem, dst.address.address());
    if (dst_info == nullptr)
        return false;
    const auto dst_rect = transfer::locate(transfer_geometry(*dst_info), dst.address.address(), static_cast<uint32_t>(dst.stride), dst.x, dst.y, dst_w, dst_h);
    if (!dst_rect)
        return false;
    ColorSurfaceCacheInfo *src_info = find_transfer_surface(mem, src.address.address());
    if (src_info == nullptr)
        return false;
    const auto src_rect = transfer::locate(transfer_geometry(*src_info), src.address.address(), static_cast<uint32_t>(src.stride), src.x, src.y, src.width, src.height);
    if (!src_rect || (src_info == dst_info && transfer::rects_overlap(*src_rect, *dst_rect)))
        return false;

    const vk::CommandBuffer transfer_cmd = transfer_commands(context);
    if (!transfer_cmd)
        return false;
    // a transfer between two (non-overlapping) rects of one surface reads and writes the same image: one layout for both
    // (GENERAL), instead of a source and a destination layout the image cannot be in at the same time
    const bool same_image = src_info == dst_info;
    if (same_image) {
        vkutil::sync::Batch batch;
        dst_info->texture.use(batch, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferRead | vkutil::sync::A::eTransferWrite, vk::ImageLayout::eGeneral);
        batch.flush(transfer_cmd);
    } else {
        src_info->texture.transition_to(transfer_cmd, vkutil::ImageLayout::TransferSrc);
        dst_info->texture.transition_to(transfer_cmd, vkutil::ImageLayout::TransferDst);
    }
    const vk::ImageBlit blit{
        .srcSubresource = vkutil::color_subresource_layer,
        .srcOffsets = scaled_rect(*src_info, *src_rect),
        .dstSubresource = vkutil::color_subresource_layer,
        .dstOffsets = scaled_rect(*dst_info, *dst_rect)
    };
    // a copy replicates texels; the exact 2:1 downscale is the average of the four texels under each output texel
    const vk::Filter filter = kind == ColorTransferKind::Downscale ? vk::Filter::eLinear : vk::Filter::eNearest;
    blit_or_copy(transfer_cmd, src_info->texture.image, src_info->texture.format, vk::Extent2D{ src_info->texture.width, src_info->texture.height },
        same_image ? vk::ImageLayout::eGeneral : vk::ImageLayout::eTransferSrcOptimal, dst_info->texture.image, dst_info->texture.format,
        same_image ? vk::ImageLayout::eGeneral : vk::ImageLayout::eTransferDstOptimal, blit, filter, "surface transfer");
    if (!same_image)
        src_info->texture.transition_to(transfer_cmd, vkutil::ImageLayout::ColorAttachmentReadWrite);
    dst_info->texture.transition_to(transfer_cmd, vkutil::ImageLayout::ColorAttachmentReadWrite);

    note_transfer_write(*dst_info, *dst_rect, true);

    LOG_INFO_ONCE("Colour transfer ({}) done on the GPU: {}x{} RGBA8", kind == ColorTransferKind::Copy ? "copy" : "downscale", dst_rect->w, dst_rect->h);
    return true;
}

// What an image of the surface holds where its guest pixels are these bytes. Only formats whose images have the guest's bytes.
static std::optional<std::array<float, 4>> texel_of(const SceGxmColorBaseFormat format, const vk::Format host_format, const uint8_t *bytes) {
    struct Kind {
        SceGxmColorBaseFormat format;
        vk::Format host;
        FillChannel channel;
        uint32_t count;
    };
    // F32F32: Assassin's Creed III Liberation clears its geometry pass with fills
    static constexpr Kind kinds[] = {
        { SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8, vk::Format::eR8G8B8A8Unorm, FillChannel::unorm8, 4 },
        { SCE_GXM_COLOR_BASE_FORMAT_F16, vk::Format::eR16Sfloat, FillChannel::half, 1 },
        { SCE_GXM_COLOR_BASE_FORMAT_F16F16, vk::Format::eR16G16Sfloat, FillChannel::half, 2 },
        { SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16, vk::Format::eR16G16B16A16Sfloat, FillChannel::half, 4 },
        { SCE_GXM_COLOR_BASE_FORMAT_F32, vk::Format::eR32Sfloat, FillChannel::full, 1 },
        { SCE_GXM_COLOR_BASE_FORMAT_F32F32, vk::Format::eR32G32Sfloat, FillChannel::full, 2 },
    };
    for (const Kind &kind : kinds) {
        if (kind.format == format && kind.host == host_format)
            return fill_clear_value(kind.channel, kind.count, bytes);
    }
    return std::nullopt;
}

vkutil::Image &VKSurfaceCache::fill_texel(const vk::CommandBuffer cmd, const vk::Format format, const std::array<float, 4> &color) {
    const auto found = std::find_if(fill_texels.begin(), fill_texels.end(), [&](const std::unique_ptr<FillTexel> &texel) {
        return texel->format == format && std::memcmp(texel->color.data(), color.data(), sizeof(color)) == 0;
    });
    if (found != fill_texels.end()) {
        std::rotate(found, found + 1, fill_texels.end());
        return fill_texels.back()->image;
    }
    if (fill_texels.size() == max_fill_texels) {
        state.frame().destroy_queue.add_image(fill_texels.front()->image);
        fill_texels.erase(fill_texels.begin());
    }
    FillTexel &texel = *fill_texels.emplace_back(std::make_unique<FillTexel>());
    texel.format = format;
    texel.color = color;
    texel.image.width = 1;
    texel.image.height = 1;
    texel.image.format = format;
    // blit source: blit_draw_usages in case the blit has to be drawn (blit_or_copy)
    texel.image.init_image(vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst | blit_draw_usages(format));
    texel.image.transition_to(cmd, vkutil::ImageLayout::TransferDst);
    cmd.clearColorImage(texel.image.image, vk::ImageLayout::eTransferDstOptimal, vk::ClearColorValue{ color }, vkutil::color_subresource_range);
    texel.image.transition_to(cmd, vkutil::ImageLayout::TransferSrc);
    return texel.image;
}

bool VKSurfaceCache::try_fill_gpu(MemState &mem, const SceGxmTransferImage &dst, const uint32_t fill_color) {
    if (!state.features.enable_memory_mapping || dst.stride <= 0 || dst.width == 0 || dst.height == 0)
        return false;
    uint8_t pixel[transfer_fill_max_pixel_bytes];
    const uint32_t pixel_bytes = build_transfer_fill_pixel(fill_color, gxm::get_bits_per_pixel(dst.format) / 8, pixel);
    uint64_t first = 0, end = 0;
    if (pixel_bytes == 0 || !transfer_fill_span(dst.address.address(), dst.x, dst.y, dst.width, dst.height, dst.stride, pixel_bytes, first, end)
        || end > UINT32_MAX || !is_valid_addr_range(mem, static_cast<Address>(first), static_cast<Address>(end)))
        return false;

    ColorSurfaceCacheInfo *surface = find_transfer_surface(mem, dst.address.address(), false);
    if (surface == nullptr || surface->swizzle.r != vk::ComponentSwizzle::eR)
        return false;
    const transfer::SurfaceGeometry geometry = transfer_geometry(*surface);
    const auto rect = transfer::locate_fill(geometry, dst.address.address(), static_cast<uint32_t>(dst.stride), dst.x, dst.y, dst.width, dst.height, pixel_bytes);
    uint8_t surface_pixel[transfer_fill_max_pixel_bytes];
    if (!rect || geometry.bytes_per_pixel > sizeof(surface_pixel) || !tile_transfer_fill(pixel, pixel_bytes, surface_pixel, geometry.bytes_per_pixel))
        return false;
    const auto color = texel_of(surface->format, surface->texture.format, surface_pixel);
    if (!color)
        return false;

    VKContext &context = *static_cast<VKContext *>(state.context);
    const vk::CommandBuffer cmd = transfer_commands(context);
    if (!cmd)
        return false;
    // snapshots and other surfaces that have some of these bytes
    drop_transfer_snapshots(static_cast<Address>(first), static_cast<Address>(end));
    for (auto &[address, other] : color_address_lookup) {
        if (address >= end)
            break;
        if (other != nullptr && other != surface && other->dirty && static_cast<uint64_t>(address) + other->total_bytes > first)
            *other->dirty = true;
    }

    const vkutil::Image &texel = fill_texel(cmd, surface->texture.format, *color);
    surface->texture.transition_to(cmd, vkutil::ImageLayout::TransferDst);
    const vk::ImageBlit blit{
        .srcSubresource = vkutil::color_subresource_layer,
        .srcOffsets = std::array<vk::Offset3D, 2>{ vk::Offset3D{ 0, 0, 0 }, vk::Offset3D{ 1, 1, 1 } },
        .dstSubresource = vkutil::color_subresource_layer,
        .dstOffsets = scaled_rect(*surface, *rect)
    };
    blit_or_copy(cmd, texel.image, texel.format, vk::Extent2D{ 1, 1 }, vk::ImageLayout::eTransferSrcOptimal, surface->texture.image, surface->texture.format,
        vk::ImageLayout::eTransferDstOptimal, blit, vk::Filter::eNearest, "surface fill");
    surface->texture.transition_to(cmd, vkutil::ImageLayout::ColorAttachmentReadWrite);

    const bool made_later = state.mapping_method == MappingMethod::DoubleBuffer && state.guest_forward.started();
    note_transfer_write(*surface, *rect, !made_later);
    if (made_later) {
        // the write-backs of transfers recorded just before come first
        if (!context.pending_buffer_syncs.empty())
            submit_recorded_transfers(context);
        // The mapped buffer does not get the fill, and the guest only when it looks. In line with the pictures of the scenes before and after.
        surface->mirror_complete = false;
        const uint32_t stride = static_cast<uint32_t>(dst.stride), row_bytes = rect->w * geometry.bytes_per_pixel;
        std::array<uint8_t, transfer_fill_max_pixel_bytes> bytes{};
        std::memcpy(bytes.data(), pixel, pixel_bytes);
        const GuestForward::Rows rows{ nullptr, static_cast<Address>(first), stride, row_bytes, dst.height,
            std::make_shared<const GuestForward::Make>([bytes, pixel_bytes, stride, row_bytes](uint8_t *to, uint32_t, const uint32_t count) {
                for (uint32_t row = 0; row < count; row++)
                    fill_transfer_row(to + static_cast<size_t>(row) * stride, row_bytes / pixel_bytes, bytes.data(), pixel_bytes);
            }) };
        state.request_queue.push(CallbackRequest{ new CallbackRequestFunction([this, &mem, rows]() {
            const std::shared_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);
            if (state.guest_forward.defer(rows))
                return;
            std::vector<uint8_t> row(rows.stride);
            (*rows.make)(row.data(), 0, 1);
            surface_sync_internal_write = true;
            for (uint32_t i = 0; i < rows.count; i++)
                std::memcpy(Ptr<uint8_t>(rows.first + i * rows.stride).get(mem), row.data(), rows.row_bytes);
            surface_sync_internal_write = false;
        }) });
    }

    LOG_INFO_ONCE("Colour transfer (fill) done on the GPU: {}x{} {}", rect->w, rect->h, vk::to_string(surface->texture.format));
    return true;
}

void VKSurfaceCache::perform_pending_casts(VKContext &context, uint16_t vert_texture_count, uint16_t frag_texture_count) {
    if (pending_casts.empty())
        return;

    for (size_t i = 0; i < pending_casts.size();) {
        bool used = false;
        for (uint16_t unit = 0; unit < frag_texture_count && !used; unit++) {
            const vk::ImageView bound = context.fragment_textures[unit].imageView;
            used = pending_casts[i].view == bound || (pending_casts[i].alt_view && pending_casts[i].alt_view == bound);
        }
        for (uint16_t unit = 0; unit < vert_texture_count && !used; unit++) {
            const vk::ImageView bound = context.vertex_textures[unit].imageView;
            used = pending_casts[i].view == bound || (pending_casts[i].alt_view && pending_casts[i].alt_view == bound);
        }

        if (used) {
            // move it out first: the recording can itself queue new casts
            PendingCast cast = std::move(pending_casts[i]);
            pending_casts.erase(pending_casts.begin() + i);
            record_pending_cast(cast, context);
            // start over, the vector may have changed
            i = 0;
        } else {
            i++;
        }
    }
}

void VKSurfaceCache::flush_all_pending_casts() {
    if (pending_casts.empty())
        return;
    VKContext *context = reinterpret_cast<VKContext *>(state.context);
    // the vector is swapped out first: a copy can itself trigger surface operations
    std::vector<PendingCast> casts;
    casts.swap(pending_casts);
    for (auto &cast : casts)
        record_pending_cast(cast, *context);
}

void VKSurfaceCache::destroy_surface(ColorSurfaceCacheInfo &info, const bool park) {
    // queued casted copies may reference this surface: record them while everything is alive
    flush_all_pending_casts();

    vkutil::DestroyQueue &destroy_queue = state.frame().destroy_queue;

    // don't forget to destroy in the right order
    for (auto &casted : info.casted_textures) {
        destroy_queue.add_buffer(casted.transition_buffer);
        destroy_queue.add(casted.reinterpret_view);
        destroy_queue.add_image(casted.reinterpret_scratch);
        destroy_queue.add(casted.alt_gamma_view);
        destroy_queue.add_image(casted.texture);
    }
    info.casted_textures.clear();

    for (ColorSurfaceCacheInfo::View &other : info.other_views) {
        destroy_framebuffers(other.view);
        destroy_queue.add(other.view);
    }
    info.other_views.clear();
    destroy_queue.add(info.reinterpret_store_view);

    destroy_queue.release(std::move(info.copy_buffer));
    info.guest_trap.reset(); // nobody watches the bytes for this surface any more

    const VKContext &context = *static_cast<VKContext *>(state.context);
    ParkedSurface parked;
    parked.texture = std::move(info.texture);
    parked.raw_image = std::move(info.raw_image);
    parked.blit_image = std::move(info.blit_image);
    parked.upload_staging = std::move(info.upload_staging);
    parked.scene = context.scene_timestamp;
    parked.frame = context.frame_timestamp;
    if (!park) {
        retire_parked_surface(parked);
        return;
    }
    if (parked_surfaces.size() >= max_parked_surfaces) {
        retire_parked_surface(parked_surfaces.front());
        parked_surfaces.erase(parked_surfaces.begin());
    }
    parked_surfaces.push_back(std::move(parked));
}

void VKSurfaceCache::retire_parked_surface(ParkedSurface &parked) {
    vkutil::DestroyQueue &destroy_queue = state.frame().destroy_queue;
    destroy_framebuffers(parked.texture.view);
    destroy_queue.add_image(parked.texture);
    if (parked.raw_image) {
        destroy_queue.add_image(*parked.raw_image);
        parked.raw_image.reset();
    }
    if (parked.blit_image) {
        destroy_queue.add_image(*parked.blit_image);
        parked.blit_image.reset();
    }
    for (SurfaceUploadStaging::Slot &slot : parked.upload_staging.slots) {
        if (slot.buffer)
            destroy_queue.add_buffer(*slot.buffer);
        slot.buffer.reset();
    }
}

bool VKSurfaceCache::take_parked_surface(ColorSurfaceCacheInfo &info, std::unique_ptr<vkutil::Image> &raw, const uint32_t width, const uint32_t height, const vk::Format format, const bool with_raw) {
    const VKContext &context = *static_cast<VKContext *>(state.context);
    const auto fits = [&](const ParkedSurface &parked) {
        return parked.scene < context.scene_timestamp && parked.texture.width == width && parked.texture.height == height && parked.texture.format == format;
    };
    auto wanted = std::ranges::find_if(parked_surfaces, [&](const ParkedSurface &parked) { return fits(parked) && (parked.raw_image != nullptr) == with_raw; });
    if (wanted == parked_surfaces.end()) {
        wanted = std::ranges::find_if(parked_surfaces, fits);
        if (wanted != parked_surfaces.end()) {
            // with the raw image or without it: the framebuffers are other ones
            destroy_framebuffers(wanted->texture.view);
            if (wanted->raw_image)
                state.frame().destroy_queue.add_image(*wanted->raw_image);
            wanted->raw_image.reset();
        }
    }
    const size_t wanted_index = static_cast<size_t>(wanted - parked_surfaces.begin());
    size_t index = 0;
    bool taken = false;
    for (auto it = parked_surfaces.begin(); it != parked_surfaces.end(); index++) {
        if (index == wanted_index) {
            info.texture = std::move(it->texture);
            raw = std::move(it->raw_image);
            info.blit_image = std::move(it->blit_image);
            info.upload_staging = std::move(it->upload_staging);
            it = parked_surfaces.erase(it);
            taken = true;
        } else if (it->frame + parked_surface_lifetime_frames < context.frame_timestamp) {
            retire_parked_surface(*it);
            it = parked_surfaces.erase(it);
        } else {
            ++it;
        }
    }
    return taken;
}

void VKSurfaceCache::retire_parked_depth(vkutil::Image &image) {
    destroy_framebuffers(image.view);
    state.frame().destroy_queue.add_image(image);
}

void VKSurfaceCache::destroy_surface(DepthStencilSurfaceCacheInfo &info) {
    vkutil::DestroyQueue &destroy_queue = state.frame().destroy_queue;

    for (auto &read_only : info.read_surfaces) {
        destroy_queue.add_image(read_only.stencil_view);
        destroy_queue.add_image(read_only.depth_view);
    }
    info.read_surfaces.clear();

    destroy_queue.add(info.depth_view);
    destroy_queue.add(info.stencil_view);

    const VKContext &context = *static_cast<VKContext *>(state.context);
    parked_depths.park(std::move(info.texture), context.scene_timestamp, context.frame_timestamp, [&](vkutil::Image &image) { retire_parked_depth(image); });

    if (info.sample_rate_copy) {
        destroy_framebuffers(info.sample_rate_copy->view);
        destroy_queue.add_image(*info.sample_rate_copy);
        info.sample_rate_copy.reset();
    }
}

uint64_t VKSurfaceCache::color_surface_gpu_bytes(const ColorSurfaceCacheInfo &info) const {
    const auto image_bytes = [](const vkutil::Image &image) -> uint64_t {
        if (!image.image || image.format == vk::Format::eUndefined)
            return 0;
        return static_cast<uint64_t>(image.width) * image.height * vk::blockSize(image.format);
    };
    uint64_t bytes = image_bytes(info.texture);
    if (info.raw_image)
        bytes += image_bytes(*info.raw_image);
    if (info.blit_image)
        bytes += image_bytes(*info.blit_image);
    return bytes;
}

uint64_t VKSurfaceCache::ensure_surface_budget() {
    if (surface_budget == 0) {
        uint64_t heap = 0;
        for (uint32_t i = 0; i < state.physical_device_memory.memoryHeapCount; i++) {
            const auto &h = state.physical_device_memory.memoryHeaps[i];
            if (h.flags & vk::MemoryHeapFlagBits::eDeviceLocal)
                heap = std::max<uint64_t>(heap, h.size);
        }
        surface_budget = surface_policy::surface_budget_bytes(heap);
        LOG_INFO("Surface cache budget: {} MiB (device-local heap {} MiB)", surface_budget >> 20, heap >> 20);
    }
    return surface_budget;
}

surface_policy::Writeback VKSurfaceCache::writeback_decision(ColorSurfaceCacheInfo &info, MemState &mem) {
    refresh_guest_trap(mem, info);

    surface_policy::WritebackInput input;
    input.linear = info.tiling == SurfaceTiling::Linear;
    input.sync_available = state.features.enable_memory_mapping
        && format_support_surface_sync(info.format)
        && is_valid_addr_range(mem, info.data.address(), info.data.address() + info.total_bytes);
    input.cpu_newer = info.dirty && *info.dirty;
    input.kept_in_sync = info.need_surface_sync && *info.need_surface_sync && !info.gpu_read_sync_only && !info.repack_sync_owed;
    for (const auto &[address, other] : color_address_lookup) {
        if (other == &info || !other->texture.image)
            continue;
        if (surface_policy::is_superseded(info.last_scene_rendered, other->last_scene_rendered,
                surface_policy::ranges_overlap(info.data.address(), info.data.address() + info.total_bytes, address, address + other->total_bytes))) {
            input.superseded = true;
            break;
        }
    }

    return surface_policy::decide_writeback(input);
}

void VKSurfaceCache::write_back_now(ColorSurfaceCacheInfo &info, MemState &mem) {
    info.gpu_read_sync_only = false;
    submit_immediate_surface_sync(info, &mem);

    if (info.need_buffer_sync) {
        // the scene-end path forwards the mirror buffer to guest memory through a BufferSyncRequest;
        // a retired surface has no scene end, so do the same rows here, synchronously
        info.need_buffer_sync = false;
        const uint32_t bpp = gxm::bits_per_pixel(info.format) / 8;
        const uint64_t x0 = static_cast<uint32_t>(std::max(info.post_sync_x0, 0));
        const uint64_t y0 = static_cast<uint32_t>(std::max(info.post_sync_y0, 0));
        const uint64_t row_bytes = static_cast<uint64_t>(info.post_sync_width) * bpp;
        const uint64_t first = static_cast<uint64_t>(info.data.address()) + y0 * info.stride_bytes + x0 * bpp;
        const auto span = surface_sync_rows_span(info.stride_bytes, row_bytes, info.post_sync_height);
        // zero copy: the immediate sync wrote guest memory itself (and told the write traps when it completed)
        if (state.mapping_method != MappingMethod::DoubleBuffer)
            return;
        if (bpp != 0 && span && *span != 0 && first + *span <= static_cast<uint64_t>(info.data.address()) + info.total_bytes) {
            const std::shared_lock<std::shared_mutex> transition_lock(mem.external_transition_mutex);
            surface_sync_internal_write = true;
#if ECV_ORACLE
            ecv::oracle::fcap::note_memory_write(static_cast<uint32_t>(first), *span, true);
#endif
            // each part from the mirror of the mapping that holds it (a surface can span adjacent mappings)
            state.copy_mirrors_to_guest(mem, static_cast<Address>(first), info.stride_bytes, static_cast<uint32_t>(row_bytes), info.post_sync_height);
#if ECV_ORACLE
            // again once the bytes are there: a capture that read the range while this copy ran saw half of it
            ecv::oracle::fcap::note_memory_write(static_cast<uint32_t>(first), *span, true);
#endif
            surface_sync_internal_write = false;
        }
    }
}

// Guest memory has what the surface would hold: a new one there starts from it
static bool keeps_guest_content(const surface_policy::Writeback decision) {
    return decision == surface_policy::Writeback::Do || decision == surface_policy::Writeback::SkipAlreadySynced
        || decision == surface_policy::Writeback::SkipCpuNewer;
}

surface_policy::Writeback VKSurfaceCache::write_back_before_destroy(ColorSurfaceCacheInfo &info, MemState &mem) {
    if (!info.texture.image || !info.data || info.total_bytes == 0)
        return surface_policy::Writeback::SkipUnsupportedLayout;
    // the new surface may take its first content from there: not before it has come
    // (only a surface stored row by row does)
    if (info.left_on_gpu)
        bring_back(info.data.address(), static_cast<uint64_t>(info.data.address()) + info.total_bytes, info.tiling == SurfaceTiling::Linear);
    const surface_policy::Writeback decision = writeback_decision(info, mem);
#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::rt_surface("WRITEBACK", info.data.address(), info.total_bytes, info.original_width, info.original_height,
            static_cast<uint32_t>(info.format), info.stride_bytes, static_cast<uint32_t>(info.tiling), info.dirty && *info.dirty,
            decision == surface_policy::Writeback::Do, static_cast<uint64_t>(decision));
#endif
    if (decision == surface_policy::Writeback::Do) {
#if ECV_LAB_PROF
        ecv::oracle::prof::surf_evt(ecv::oracle::prof::SE_WRITEBACK, info.data.address(), info.total_bytes, info.original_width, info.original_height,
            info.last_frame_rendered, info.last_scene_rendered);
        ecv::oracle::prof::count(ecv::oracle::prof::C_surface_syncs);
        ecv::oracle::prof::count(ecv::oracle::prof::C_surface_sync_bytes, info.total_bytes);
#endif
        write_back_now(info, mem);
    }

    if (keeps_guest_content(decision)) {
        VKContext &context = *static_cast<VKContext *>(state.context);
        surface_policy::remember_preserved(preserved_ranges,
            { info.data.address(), info.data.address() + info.total_bytes, context.frame_timestamp });
    }
    return decision;
}

bool VKSurfaceCache::write_back_for_snapshot(ColorSurfaceCacheInfo &info, MemState &mem) {
    if (!state.context || !info.texture.image || !info.data || info.total_bytes == 0
        || writeback_decision(info, mem) != surface_policy::Writeback::Do)
        return false;
    // the surface stays live: the write-back must not change how it is synced from now on
    // (submit_immediate_surface_sync keeps need_surface_sync set and drops the scene association)
    const bool need_sync_before = info.need_surface_sync && *info.need_surface_sync;
    const bool gpu_read_only_before = info.gpu_read_sync_only;
    ColorSurfaceCacheInfo *const last_written_before = last_written_surface;
    write_back_now(info, mem);
    if (info.need_surface_sync)
        *info.need_surface_sync = need_sync_before;
    info.gpu_read_sync_only = gpu_read_only_before;
    last_written_surface = last_written_before;
    return true;
}

bool VKSurfaceCache::evict_color_surface(ColorSurfaceCacheInfo &info, MemState &mem, const bool park) {
    bool in_mirror = false;
    if (info.texture.image) {
        // once the trap has fired, a write of the CPU is not seen any more: guest memory decides then
        const bool watched = info.guest_trap && !info.guest_trap->fired.load();
        const surface_policy::Writeback decision = write_back_before_destroy(info, mem);
        in_mirror = watched && info.mirror_complete && (decision == surface_policy::Writeback::Do || decision == surface_policy::Writeback::SkipAlreadySynced);
        destroy_surface(info, park);
    }
    if (info.data) {
        auto it = color_address_lookup.find(info.data.address());
        if (it != color_address_lookup.end() && it->second == &info)
            color_address_lookup.erase(it);
            ++changes;
    }
    if (last_written_surface == &info)
        last_written_surface = nullptr;
    return in_mirror;
}

ColorSurfaceCacheInfo &VKSurfaceCache::claim_color_slot(MemState &mem, uint64_t incoming_bytes) {
    VKContext &context = *static_cast<VKContext *>(state.context);

    // slots in LRU order (least recently used first); the queue links point from the LRU end towards the head
    std::vector<ColorSurfaceCacheInfo *> order;
    std::vector<surface_policy::SlotInfo> slots;
    order.reserve(color_surface_queue.items.size());
    const auto *item = color_surface_queue.head->prev;
    for (size_t i = 0; i < color_surface_queue.items.size(); i++, item = item->prev) {
        ColorSurfaceCacheInfo &c = const_cast<ColorSurfaceCacheInfo &>(item->content);
        order.push_back(&c);
        surface_policy::SlotInfo slot;
        slot.occupied = c.texture.image != nullptr;
        slot.bytes = slot.occupied ? color_surface_gpu_bytes(c) : 0;
        const uint64_t scene = std::max(c.last_used_scene, c.last_scene_rendered);
        const uint64_t frame = std::max(c.last_used_frame, c.last_frame_rendered);
        slot.used_this_scene = slot.occupied && scene == context.scene_timestamp;
        slot.used_this_frame = slot.occupied && frame == context.frame_timestamp;
        slots.push_back(slot);
    }

    const surface_policy::SlotChoice choice = surface_policy::choose_slot(slots, incoming_bytes, ensure_surface_budget());
    if (choice.forced)
        LOG_WARN_ONCE("Surface cache: all {} colour surfaces are used by the current scene, reusing one", slots.size());

    for (const int extra : choice.also_evict) {
        LOG_INFO_ONCE("Surface cache over its memory budget: evicting {}x{} surface at 0x{:X}",
            order[extra]->original_width, order[extra]->original_height, order[extra]->data.address());
        evict_color_surface(*order[extra], mem);
        color_surface_queue.set_as_lru(order[extra]);
    }
    ColorSurfaceCacheInfo &chosen = *order[choice.slot];
    if (choice.slot_occupied) {
        LOG_INFO_ONCE("Surface cache full: evicting {}x{} surface at 0x{:X}",
            chosen.original_width, chosen.original_height, chosen.data.address());
#if ECV_ORACLE
        if (ecv::oracle::gpu::enabled())
            ecv::oracle::gpu::rt_surface("EVICT", chosen.data.address(), chosen.total_bytes, chosen.original_width, chosen.original_height,
                static_cast<uint32_t>(chosen.format), chosen.stride_bytes, static_cast<uint32_t>(chosen.tiling), chosen.dirty && *chosen.dirty, choice.forced, chosen.last_frame_rendered);
#endif
#if ECV_LAB_PROF
        ecv::oracle::prof::surf_evt(ecv::oracle::prof::SE_EVICT, chosen.data.address(), chosen.total_bytes, chosen.original_width, chosen.original_height,
            chosen.last_frame_rendered, chosen.last_scene_rendered);
        ecv::oracle::prof::count(ecv::oracle::prof::C_surface_evict);
#endif
        evict_color_surface(chosen, mem);
    }
    return chosen;
}

DepthStencilSurfaceCacheInfo &VKSurfaceCache::claim_depth_slot() {
    VKContext &context = *static_cast<VKContext *>(state.context);
    std::vector<DepthStencilSurfaceCacheInfo *> order;
    std::vector<surface_policy::SlotInfo> slots;
    const auto *item = ds_surface_queue.head->prev;
    for (size_t i = 0; i < ds_surface_queue.items.size(); i++, item = item->prev) {
        DepthStencilSurfaceCacheInfo &d = const_cast<DepthStencilSurfaceCacheInfo &>(item->content);
        order.push_back(&d);
        surface_policy::SlotInfo slot;
        slot.occupied = d.texture.image != nullptr;
        slot.used_this_scene = slot.occupied && d.last_used_scene == context.scene_timestamp;
        slot.used_this_frame = slot.occupied && d.last_used_frame == context.frame_timestamp;
        slots.push_back(slot);
    }
    // depth surfaces carry no guest-visible content (no write-back exists) so only the slot rules apply
    const surface_policy::SlotChoice choice = surface_policy::choose_slot(slots, 0, ~uint64_t{ 0 });
    return *order[choice.slot];
}

VKSurfaceCache::VKSurfaceCache(VKState &state)
    : state(state) {
    color_surface_queue.init(max_surfaces_allowed);
    ds_surface_queue.init(max_surfaces_allowed);
}

void VKSurfaceCache::reset() {
    // cleanup() destroys views, images and framebuffers immediately; the render thread may
    // still have submitted work (and descriptor sets) referencing them
    state.wait_device_idle();
    cleanup();
    ++changes;
    color_address_lookup.clear();
    depth_address_lookup.clear();
    stencil_address_lookup.clear();
    color_surface_queue.init(max_surfaces_allowed);
    ds_surface_queue.init(max_surfaces_allowed);
    cpu_surfaces_changed.clear();
    if (!std::exchange(all_written_back, false))
        preserved_ranges.clear();
    target = nullptr;
    last_written_surface = nullptr;
    pending_ds_scene = nullptr;
    pending_ds_scene_stores = false;
    pending_casts.clear();
    left_ranges.clear();
    arriving.clear();
    unread_pictures.forget();
    state.guest_forward.nothing_missing();
}

void VKSurfaceCache::flush_all_surfaces(MemState &mem) {
    if (!state.features.enable_memory_mapping)
        return;
    bring_back(0, ~uint64_t{ 0 }, true);

    std::vector<ColorSurfaceCacheInfo *> surfaces;
    for (const auto &[address, info] : color_address_lookup) {
        if (info->texture.image && info->total_bytes != 0)
            surfaces.push_back(info);
    }
    // Where two of them share memory the newer picture stays. Like an eviction: not over what the CPU has written since, and all the way
    // to guest memory, not only into its mirror.
    std::stable_sort(surfaces.begin(), surfaces.end(), [](const auto *a, const auto *b) { return a->last_scene_rendered < b->last_scene_rendered; });
    const VKContext &context = *static_cast<VKContext *>(state.context);
    std::vector<surface_policy::PreservedRange> kept; // all of them, not only the last few
    for (ColorSurfaceCacheInfo *const info : surfaces) {
        if (keeps_guest_content(write_back_before_destroy(*info, mem)))
            kept.push_back({ info->data.address(), info->data.address() + info->total_bytes, context.frame_timestamp });
    }
    preserved_ranges = std::move(kept);
    all_written_back = true;
}

void VKSurfaceCache::cleanup() {
    for (const std::unique_ptr<FillTexel> &texel : fill_texels)
        texel->image.destroy();
    fill_texels.clear();

    for (auto &[key, fb] : framebuffer_array) {
        state.device.destroy(fb.standard);
        state.device.destroy(fb.shader_interlock);
    }
    framebuffer_array.clear();

    for (ParkedSurface &parked : parked_surfaces) {
        parked.texture.destroy();
        if (parked.raw_image)
            parked.raw_image->destroy();
        if (parked.blit_image)
            parked.blit_image->destroy();
        for (SurfaceUploadStaging::Slot &slot : parked.upload_staging.slots) {
            if (slot.buffer)
                slot.buffer->destroy();
        }
    }
    parked_surfaces.clear();
    parked_depths.clear([](vkutil::Image &image) { image.destroy(); });

    for (auto &item : color_surface_queue.items) {
        auto &info = item.content;
        for (auto &casted : info.casted_textures) {
            casted.transition_buffer.destroy();
            if (casted.reinterpret_view) {
                state.device.destroy(casted.reinterpret_view);
                casted.reinterpret_view = nullptr;
            }
            if (casted.alt_gamma_view) {
                state.device.destroy(casted.alt_gamma_view);
                casted.alt_gamma_view = nullptr;
            }
            casted.reinterpret_scratch.destroy();
            casted.texture.destroy();
        }
        info.casted_textures.clear();

        for (const ColorSurfaceCacheInfo::View &other : info.other_views)
            state.device.destroy(other.view);
        info.other_views.clear();

        if (info.reinterpret_store_view) {
            state.device.destroy(info.reinterpret_store_view);
            info.reinterpret_store_view = nullptr;
        }

        if (info.blit_image)
            info.blit_image->destroy();
        info.copy_buffer.reset();
        for (SurfaceUploadStaging::Slot &slot : info.upload_staging.slots) {
            if (slot.buffer)
                slot.buffer->destroy();
        }
        // The cache outlives the allocator during renderer shutdown.
        info.raw_image.reset();

        info.texture.destroy();
    }

    for (auto &item : ds_surface_queue.items) {
        auto &info = item.content;
        for (auto &read_surface : info.read_surfaces) {
            read_surface.depth_view.destroy();
            read_surface.stencil_view.destroy();
        }
        info.read_surfaces.clear();

        if (info.depth_view) {
            state.device.destroy(info.depth_view);
            info.depth_view = nullptr;
        }
        if (info.stencil_view) {
            state.device.destroy(info.stencil_view);
            info.stencil_view = nullptr;
        }

        info.sample_rate_copy.reset();
        info.texture.destroy();
    }

    if (reinterpret_pipeline) {
        state.device.destroy(reinterpret_pipeline);
        state.device.destroy(reinterpret_pipeline_layout);
        state.device.destroy(reinterpret_desc_layout);
        state.device.destroy(reinterpret_desc_pool);
        state.device.destroy(reinterpret_shader);
        if (reinterpret_sampler) {
            state.device.destroy(reinterpret_sampler);
            reinterpret_sampler = nullptr;
        }
        reinterpret_pipeline = nullptr;
        reinterpret_desc_sets.clear();
    }

    for (auto &[key, blit_pipeline] : blit_draw_pipelines) {
        state.device.destroy(blit_pipeline.pipeline);
        state.device.destroy(blit_pipeline.render_pass);
    }
    blit_draw_pipelines.clear();
    if (blit_draw_desc_layout) {
        state.device.destroy(blit_draw_pipeline_layout);
        state.device.destroy(blit_draw_desc_layout);
        state.device.destroy(blit_draw_vert);
        for (vk::ShaderModule &module : blit_draw_frag)
            state.device.destroy(module);
        for (vk::Sampler &sampler : blit_draw_samplers)
            state.device.destroy(sampler);
        blit_draw_pipeline_layout = nullptr;
        blit_draw_desc_layout = nullptr;
        blit_draw_vert = nullptr;
        blit_draw_frag = {};
        blit_draw_samplers = {};
    }

    // the device is idle here
    for (TransferSnapshot &snapshot : transfer_snapshots) {
        for (size_t i = 1; i < snapshot.views.size(); i++)
            state.device.destroyImageView(snapshot.views[i].second);
    }
    transfer_snapshots.clear();
    mip_downscales.clear();

    ++changes;
    color_address_lookup.clear();
    depth_address_lookup.clear();
    stencil_address_lookup.clear();
    cpu_surfaces_changed.clear();
    target = nullptr;
    last_written_surface = nullptr;
}

vkutil::Buffer &VKSurfaceCache::surface_upload_buffer(SurfaceUploadStaging &staging, const vk::DeviceSize size) {
    const uint64_t frame = static_cast<VKContext *>(state.context)->frame_timestamp;
    SurfaceUploadStaging::Slot &slot = staging.slots[frame % staging.slots.size()];
    // the slot of an earlier frame is free: a new frame waits until the GPU has finished the one MAX_FRAMES_RENDERING before it
    if (slot.buffer && (slot.frame == frame || slot.buffer->size < size)) {
        state.frame().destroy_queue.add_buffer(*slot.buffer);
        slot.buffer.reset();
    }
    if (!slot.buffer) {
        slot.buffer = std::make_unique<vkutil::Buffer>(size);
        slot.buffer->init_buffer(vk::BufferUsageFlagBits::eTransferSrc, vkutil::vma_mapped_alloc);
    }
    slot.frame = frame;
    return *slot.buffer;
}

// f(first, count) for the rows in a row that have this value
template <typename F>
static void for_each_run(const std::vector<bool> &rows, const bool value, F &&f) {
    for (auto at = rows.begin(); (at = std::find(at, rows.end(), value)) != rows.end();) {
        const auto end = std::find(at, rows.end(), !value);
        f(static_cast<uint32_t>(at - rows.begin()), static_cast<uint32_t>(end - at));
        at = end;
    }
}

// On real hardware the surface IS its memory: a game may freely mix CPU writes and GPU
// rendering into the same buffer. Returns whether the upload was recorded.
bool VKSurfaceCache::try_upload_guest_content(ColorSurfaceCacheInfo &info, MemState &mem, uint32_t mirror_rows) {
    bring_back(info.data.address(), static_cast<uint64_t>(info.data.address()) + info.total_bytes, true);
    // a host image that is not byte identical to guest memory (emulated or fallback formats) is converted on the CPU
    // (colourmodel::guest_to_host), the inverse of the surface sync
    const colourmodel::Repack repack = colourmodel::repack_for(info.format, info.texture.format);
    const uint32_t guest_bytes_pp = static_cast<uint32_t>(gxm::bits_per_pixel(info.format) / 8);
    const uint32_t host_bytes_pp = static_cast<uint32_t>(vk::blockSize(info.texture.format));
    bool upload_supported = state.features.enable_memory_mapping
        && info.tiling == SurfaceTiling::Linear
        && format_support_surface_sync(info.format)
        // 24 bit packed RGB is expanded to RGBA8 by the sync only
        && info.format != SCE_GXM_COLOR_BASE_FORMAT_U8U8U8
        && info.swizzle.r == vk::ComponentSwizzle::eR
        && host_bytes_pp > 0 && guest_bytes_pp > 0;
    if (upload_supported) {
        if (repack == colourmodel::Repack::None)
            upload_supported = (info.stride_bytes % host_bytes_pp) == 0;
        else
            upload_supported = (info.stride_bytes % guest_bytes_pp) == 0;
    }
    if (!upload_supported) {
        return false;
    }

    // never read past the end of valid guest memory (surface descriptors can cover
    // more than the underlying allocation)
    if (!is_valid_addr_range(mem, info.data.address(), info.data.address() + static_cast<uint32_t>(info.stride_bytes) * info.original_height)) {
        return false;
    }

    VKContext *context = reinterpret_cast<VKContext *>(state.context);

    const uint32_t pixel_stride = repack == colourmodel::Repack::None ? info.stride_bytes / host_bytes_pp : info.stride_bytes / guest_bytes_pp;
    const vk::DeviceSize row_bytes = static_cast<vk::DeviceSize>(pixel_stride) * host_bytes_pp;
    const auto rows = [&](const vk::DeviceSize buffer_offset, const uint32_t first_row, const uint32_t row_count) {
        return vk::BufferImageCopy{
            .bufferOffset = buffer_offset,
            .bufferRowLength = pixel_stride,
            .bufferImageHeight = 0,
            .imageSubresource = vkutil::color_subresource_layer,
            .imageOffset = { 0, static_cast<int32_t>(first_row), 0 },
            .imageExtent = { info.original_width, row_count, 1 }
        };
    };
    std::vector<vk::BufferImageCopy> from_mirror, from_staging;

    // The rows the GPU has written to the mapped buffer itself, in the order of the command stream: they are the ones of the scenes
    // before this one, while guest memory gets them only when the GPU is done with them, or somebody looks.
    vk::Buffer mirror = nullptr;
    std::vector<bool> row_in_mirror(info.original_height, false);
    if (repack == colourmodel::Repack::None && state.mapping_method == MappingMethod::DoubleBuffer) {
        const uint64_t first = info.data.address(), end = first + info.original_height * row_bytes;
        const auto span = state.mapping_span_at(first);
        const auto mapping = span ? state.mapped_memories.find(static_cast<Address>(span->start)) : state.mapped_memories.end();
        const vk::DeviceSize offset = mapping != state.mapped_memories.end() ? first - span->start + mapping->second.buffer_offset : 0;
        if (mapping != state.mapped_memories.end() && end <= span->end && offset % std::max<uint32_t>(host_bytes_pp, 4) == 0) {
            std::fill_n(row_in_mirror.begin(), std::min<uint32_t>(mirror_rows, info.original_height), true);
            for (const auto &[begin, part_end] : state.guest_forward.untouched(first, end)) {
                for (uint64_t row = (begin - first + row_bytes - 1) / row_bytes; first + (row + 1) * row_bytes <= part_end; row++)
                    row_in_mirror[row] = true;
            }
            mirror = mapping->second.buffer;
            for_each_run(row_in_mirror, true, [&](const uint32_t row, const uint32_t count) { from_mirror.push_back(rows(offset + row * row_bytes, row, count)); });
        }
    }

    vk::Buffer staging = nullptr;
    if (const uint32_t cpu_rows = static_cast<uint32_t>(std::count(row_in_mirror.begin(), row_in_mirror.end(), false)); cpu_rows > 0) {
        vkutil::Buffer &upload = surface_upload_buffer(info.upload_staging, cpu_rows * row_bytes);
        staging = upload.buffer;
        uint8_t *to = static_cast<uint8_t *>(upload.mapped_data);
        const uint8_t *const guest = info.data.cast<uint8_t>().get(mem);
        bool converted = true;
        for_each_run(row_in_mirror, false, [&](const uint32_t row, const uint32_t count) {
            const uint32_t skipped = row * info.stride_bytes, size = count * info.stride_bytes;
            if (repack == colourmodel::Repack::None) {
                state.guest_forward.read(info.data.address() + skipped, size, guest + skipped, to);
            } else {
                thread_local std::vector<uint8_t> bytes;
                bytes.resize(size);
                state.guest_forward.read(info.data.address() + skipped, size, guest + skipped, bytes.data());
                converted = converted && colourmodel::guest_to_host(repack, to, bytes.data(), pixel_stride * count, guest_bytes_pp);
            }
            from_staging.push_back(rows(to - static_cast<uint8_t *>(upload.mapped_data), row, count));
            to += count * row_bytes;
        });
        if (!converted)
            return false;
#if ECV_ORACLE
        content_from_cpu += cpu_rows * row_bytes;
#endif
    }
#if ECV_ORACLE
    content_from_gpu += std::count(row_in_mirror.begin(), row_in_mirror.end(), true) * row_bytes;
#endif

    vk::CommandBuffer pre_cmd = context->prerender_cmd;
    const auto fill = [&](const vk::Image image) {
        if (!from_mirror.empty()) {
            vkutil::sync::Batch batch;
            batch.use_buffer(mirror_buffer_sync[reinterpret_cast<uint64_t>(static_cast<VkBuffer>(mirror))], mirror, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferRead);
            batch.flush(pre_cmd);
            pre_cmd.copyBufferToImage(mirror, image, vk::ImageLayout::eTransferDstOptimal, from_mirror);
        }
        if (!from_staging.empty())
            pre_cmd.copyBufferToImage(staging, image, vk::ImageLayout::eTransferDstOptimal, from_staging);
    };
    if (state.res_multiplier == 1.0f) {
        info.texture.transition_to_discard(pre_cmd, vkutil::ImageLayout::TransferDst);
        fill(info.texture.image);
        info.texture.transition_to(pre_cmd, vkutil::ImageLayout::ColorAttachmentReadWrite);
    } else {
        // upscaled surface: stage at original size then blit up
        if (info.blit_image && info.blit_image->image && info.blit_image->format != info.texture.format) {
            state.frame().destroy_queue.add_image(*info.blit_image);
            *info.blit_image = vkutil::Image();
        }
        if (!info.blit_image)
            info.blit_image = std::make_unique<vkutil::Image>();
        if (!info.blit_image->image) {
            info.blit_image->format = info.texture.format;
            info.blit_image->width = info.original_width;
            info.blit_image->height = info.original_height;
            // blit source here and blit destination of the surface sync downscale: blit_draw_usages in case the blit has to be drawn (blit_or_copy)
            info.blit_image->init_image(vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst | blit_draw_usages(info.blit_image->format));
            info.blit_image->transition_to(pre_cmd, vkutil::ImageLayout::TransferDst);
        } else {
            info.blit_image->transition_to_discard(pre_cmd, vkutil::ImageLayout::TransferDst);
        }
        fill(info.blit_image->image);
        info.blit_image->transition_to(pre_cmd, vkutil::ImageLayout::TransferSrc);
        info.texture.transition_to_discard(pre_cmd, vkutil::ImageLayout::TransferDst);
        const vk::ImageBlit upload_blit{
            .srcSubresource = vkutil::color_subresource_layer,
            .srcOffsets = std::array<vk::Offset3D, 2>{ vk::Offset3D{ 0, 0, 0 }, vk::Offset3D{ static_cast<int32_t>(info.original_width), static_cast<int32_t>(info.original_height), 1 } },
            .dstSubresource = vkutil::color_subresource_layer,
            .dstOffsets = std::array<vk::Offset3D, 2>{ vk::Offset3D{ 0, 0, 0 }, vk::Offset3D{ static_cast<int32_t>(info.width), static_cast<int32_t>(info.height), 1 } }
        };
        blit_or_copy(pre_cmd, info.blit_image->image, info.blit_image->format, vk::Extent2D{ info.blit_image->width, info.blit_image->height }, vk::ImageLayout::eTransferSrcOptimal, info.texture.image,
            info.texture.format, vk::ImageLayout::eTransferDstOptimal, upload_blit, vk::Filter::eNearest, "surface upload");
        info.texture.transition_to(pre_cmd, vkutil::ImageLayout::ColorAttachmentReadWrite);
    }
    return true;
}

void VKSurfaceCache::note_scene_draw_rect(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    if (!last_written_surface)
        return;
    ColorSurfaceCacheInfo &info = *last_written_surface;
    info.scene_x0 = info.scene_y0 = info.scene_x1 = info.scene_y1 = 0;
    if (x1 <= x0 || y1 <= y0)
        return;
    const float inv = 1.0f / state.res_multiplier;
    info.scene_x0 = std::clamp<int32_t>(static_cast<int32_t>(std::floor(x0 * inv)), 0, info.original_width);
    info.scene_y0 = std::clamp<int32_t>(static_cast<int32_t>(std::floor(y0 * inv)), 0, info.original_height);
    info.scene_x1 = std::clamp<int32_t>(static_cast<int32_t>(std::ceil(x1 * inv)), 0, info.original_width);
    info.scene_y1 = std::clamp<int32_t>(static_cast<int32_t>(std::ceil(y1 * inv)), 0, info.original_height);
    if (info.scene_x1 <= info.scene_x0 || info.scene_y1 <= info.scene_y0)
        return;
    // scaled -> unscaled, rounded outward to the 32px tile the hardware writes back as a whole
    int32_t ux0 = static_cast<int32_t>(std::floor(x0 * inv / 32.0f)) * 32;
    int32_t uy0 = static_cast<int32_t>(std::floor(y0 * inv / 32.0f)) * 32;
    int32_t ux1 = static_cast<int32_t>(std::ceil(x1 * inv / 32.0f)) * 32;
    int32_t uy1 = static_cast<int32_t>(std::ceil(y1 * inv / 32.0f)) * 32;
    ux0 = std::clamp<int32_t>(ux0, 0, info.original_width);
    uy0 = std::clamp<int32_t>(uy0, 0, info.original_height);
    ux1 = std::clamp<int32_t>(ux1, 0, info.original_width);
    uy1 = std::clamp<int32_t>(uy1, 0, info.original_height);
    if (ux1 <= ux0 || uy1 <= uy0)
        return;
    info.written_x0 = std::min(info.written_x0, ux0);
    info.written_y0 = std::min(info.written_y0, uy0);
    info.written_x1 = std::max(info.written_x1, ux1);
    info.written_y1 = std::max(info.written_y1, uy1);
}

static SurfaceTiling surface_tiling(const SceGxmColorSurface &color) {
    if (color.surfaceType == SCE_GXM_COLOR_SURFACE_LINEAR)
        return SurfaceTiling::Linear;
    return color.surfaceType == SCE_GXM_COLOR_SURFACE_SWIZZLED ? SurfaceTiling::Swizzled : SurfaceTiling::Tiled;
}

VKSurfaceCache::FramebufferSurface VKSurfaceCache::find_framebuffer_surface(const SceGxmColorSurface &color) {
    const uint32_t address = color.data.address();
    FramebufferSurface result{ color_address_lookup.upper_bound(address) };
    auto &ite = result.it;
    // Of course, this works under the assumption that range must be unique :D
    if (ite == color_address_lookup.begin())
        // no match
        return result;
    --ite;
    // ite is now the first item with an address lower or equal to key
    result.overlaps = (ite->first + ite->second->total_bytes) > address;
    if (!result.overlaps && ite != color_address_lookup.begin()) {
        --ite;
        result.overlaps = (ite->first + ite->second->total_bytes) > address;
    }
    if (!result.overlaps)
        return result;

    const ColorSurfaceCacheInfo &info = *ite->second;
    const SceGxmColorBaseFormat base_format = gxm::get_base_format(color.colorFormat);
    const uint32_t width = static_cast<uint32_t>(color.width * state.res_multiplier);
    const uint32_t height = static_cast<uint32_t>(color.height * state.res_multiplier);
    const uint32_t bytes_per_stride = color.strideInPixels * gxm::bits_per_pixel(base_format) / 8;
    const uint32_t total_surface_size = bytes_per_stride * color.height;

    // There are four situations I think of:
    // 1. Different base address, lookup for write, in this case, if the cached surface range contains the given address, then
    // probably this cached surface has already been freed GPU-wise. So erase.
    // 2. Same base address, but width and height change to be larger, or format change if write. Remake a new one for both read and write situation.
    // 3. Out of cache range. In write case, create a new one, in read case, lul
    // 4. Read situation with smaller width and height, probably need to extract the needed region out.
    // 5. the surface is a gbuffer and we are currently trying to read the 2nd component, in this case key == ite->first + 4
    // B131: the decision is a pure rule (surface_policy::framebuffer_action); both replace actions
    // save the old content to guest memory before the image goes away (evict_color_surface)
    surface_policy::FramebufferRequest request;
    request.same_base = ite->first == address;
    request.new_range_inside_old = (address + total_surface_size) <= (ite->first + info.total_bytes + 4);
    request.extent_or_layout_changed = info.height < height || bytes_per_stride != info.stride_bytes || surface_tiling(color) != info.tiling;
    request.wider_or_other_format = info.width < width || base_format != info.format;
    result.reused = surface_policy::framebuffer_action(request) == surface_policy::FramebufferAction::Reuse;
    if (!result.reused && request.same_base && info.holds_levels() && surface_tiling(color) == SurfaceTiling::Swizzled && base_format == info.format && color.strideInPixels == color.width) {
        // the whole of it, or the first level, which is its corner
        const auto part = swizzled_part({ info.original_width, info.original_height }, 0, { color.width, color.height });
        result.reused = part && part->places.size() == 1;
    }
    return result;
}

bool VKSurfaceCache::choose_raw_copy(const SceGxmColorSurface &color, const bool blends_ahead) {
    raw_copy::Surface surface;
    if (const FramebufferSurface found = find_framebuffer_surface(color); found.reused) {
        const ColorSurfaceCacheInfo &info = *found.it->second;
        surface = { .reused = true, .has_copy = info.raw_image != nullptr, .blended = info.content_is_blended };
    }
    return raw_copy_chosen = raw_copy::is_wanted(surface, blends_ahead);
}

void VKSurfaceCache::drop_raw_image(ColorSurfaceCacheInfo &info) {
    // queued casted copies may read it
    flush_all_pending_casts();
    vkutil::DestroyQueue &destroy_queue = state.frame().destroy_queue;
    destroy_framebuffers(info.texture.view);
    for (const ColorSurfaceCacheInfo::View &other : info.other_views)
        destroy_framebuffers(other.view);
    if (info.reinterpret_store_view && info.reinterpret_view_is_raw) {
        destroy_queue.add(info.reinterpret_store_view);
        info.reinterpret_store_view = nullptr;
        info.reinterpret_view_is_raw = false;
    }
    destroy_queue.add_image(*info.raw_image);
    info.raw_image.reset();
}

void VKSurfaceCache::copy_bits(const vk::CommandBuffer cmd, const vkutil::Image &from, const vk::ImageLayout from_layout, const vkutil::Image &to, const std::span<const vk::ImageCopy> copies, vkutil::Buffer *const kept) {
    if (!copy_bits_by_buffer(state.converting_copies_allocate, from.format, to.format)) {
        cmd.copyImage(from.image, from_layout, to.image, vk::ImageLayout::eTransferDstOptimal, copies);
        return;
    }
    const BitCopies regions = bit_copies(copies, static_cast<uint32_t>(vk::blockSize(from.format)));
    auto &destroy_queue = state.frame().destroy_queue;
    vkutil::Buffer own;
    vkutil::Buffer &between = kept ? *kept : own;
    if (!between.buffer || between.size < regions.size) {
        destroy_queue.add_buffer(between);
        between = vkutil::Buffer(regions.size);
        between.init_buffer(vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eTransferSrc);
    }
    const auto use = [&](const vkutil::sync::A access) {
        vkutil::sync::Batch batch;
        between.use(batch, vkutil::sync::S::eTransfer, access);
        batch.flush(cmd);
    };
    use(vkutil::sync::A::eTransferWrite);
    cmd.copyImageToBuffer(from.image, from_layout, between.buffer, regions.into_buffer);
    use(vkutil::sync::A::eTransferRead);
    cmd.copyBufferToImage(between.buffer, to.image, vk::ImageLayout::eTransferDstOptimal, regions.out_of_buffer);
    if (!kept)
        destroy_queue.add_buffer(own);
}

// The bits of a surface whose content came from memory
void VKSurfaceCache::copy_into_raw_image(ColorSurfaceCacheInfo &info, vk::CommandBuffer cmd) {
    vkutil::Image &raw = *info.raw_image;
    info.texture.transition_to(cmd, vkutil::ImageLayout::TransferSrc);
    raw.transition_to_discard(cmd, vkutil::ImageLayout::TransferDst);
    const vk::ImageCopy whole{
        .srcSubresource = vkutil::color_subresource_layer,
        .dstSubresource = vkutil::color_subresource_layer,
        .extent = { info.texture.width, info.texture.height, 1 }
    };
    copy_bits(cmd, info.texture, vk::ImageLayout::eTransferSrcOptimal, raw, { &whole, 1 });
    raw.transition_to(cmd, vkutil::ImageLayout::StorageImage);
    info.texture.transition_to(cmd, vkutil::ImageLayout::ColorAttachmentReadWrite);
}

SurfaceRetrieveResult VKSurfaceCache::retrieve_color_surface_for_framebuffer(MemState &mem, SceGxmColorSurface *color) {
    // Create the key to access the cache struct
    const uint32_t address = color->data.address();

    const uint32_t original_width = color->width;
    const uint32_t original_height = color->height;

    uint32_t width = static_cast<uint32_t>(original_width * state.res_multiplier);
    uint32_t height = static_cast<uint32_t>(original_height * state.res_multiplier);

    const auto [ite, overlap, reused] = find_framebuffer_surface(*color);

    const SceGxmColorBaseFormat base_format = gxm::get_base_format(color->colorFormat);
    const auto colour_entry = state.colour_entry(base_format);
    vk::Format vk_format = colour_entry ? colour_entry->format : color::translate_surface_format(base_format);

    const SurfaceTiling tiling = surface_tiling(*color);

    const bool is_srgb = color->gamma != 0 && colourmodel::gamma_applies(base_format);
    if (is_srgb) {
        if (vk_format == vk::Format::eR8G8B8A8Unorm) {
            vk_format = vk::Format::eR8G8B8A8Srgb;
        } else {
            LOG_WARN_ONCE("Trying to use gamma correction with non-compatible format {}", vk::to_string(vk_format));
        }
    }

    uint32_t bytes_per_stride = color->strideInPixels * gxm::bits_per_pixel(base_format) / 8;
    uint32_t total_surface_size = bytes_per_stride * original_height;

    // a texture of this row stride at these bytes would find the surface, not a transfer snapshot
    if (!transfer_snapshots.empty())
        drop_transfer_snapshots(address, address + total_surface_size, bytes_per_stride);
    if (!mip_downscales.empty())
        mip_downscales.drop(address, uint64_t(address) + total_surface_size);

    VKContext *context = reinterpret_cast<VKContext *>(state.context);
    uint32_t mirror_rows = 0; // rows of a new surface that the one it replaces has left in the mapped buffer
    TakenOver taken_over;

    if (overlap) {
        ColorSurfaceCacheInfo &info = *ite->second;

#if ECV_ORACLE
        if (ecv::oracle::gpu::enabled())
            ecv::oracle::gpu::rt_surface("INVALIDATE", ite->first, info.total_bytes, info.original_width, info.original_height,
                static_cast<uint32_t>(info.format), info.stride_bytes, static_cast<uint32_t>(info.tiling), *info.dirty, false, info.last_frame_rendered);
#endif
        if (!reused) {
#if ECV_LAB_PROF
            ecv::oracle::prof::surf_evt(ecv::oracle::prof::SE_INVALIDATE, ite->first, info.total_bytes, info.original_width, info.original_height,
                info.last_frame_rendered, info.last_scene_rendered);
            ecv::oracle::prof::count(ecv::oracle::prof::C_surface_evict);
#endif
            const bool same_address = ite->first == address;
            const uint64_t old_bytes = info.total_bytes;
            if (same_address && tiling == SurfaceTiling::Swizzled && info.tiling == tiling && info.format == base_format && !(info.dirty && *info.dirty)
                && color->strideInPixels == original_width)
                taken_over = { info.texture.image, { info.original_width, info.original_height } };
            if (evict_color_surface(info, mem, true) && same_address)
                mirror_rows = surface_policy::rows_in_mirror(old_bytes, bytes_per_stride, original_height);
            color_surface_queue.set_as_lru(&info);
        } else {
            color_surface_queue.set_as_mru(&info);
            info.last_used_frame = context->frame_timestamp;
            info.last_used_scene = context->scene_timestamp;
            if (context->render_target) {
                const uint32_t rt_w = static_cast<uint32_t>(std::lround(context->render_target->width / state.res_multiplier));
                const uint32_t rt_h = static_cast<uint32_t>(std::lround(context->render_target->height / state.res_multiplier));
                info.rendered_w = static_cast<uint16_t>(std::max<uint32_t>(info.rendered_w, std::min<uint32_t>(info.original_width, rt_w)));
                info.rendered_h = static_cast<uint16_t>(std::max<uint32_t>(info.rendered_h, std::min<uint32_t>(info.original_height, rt_h)));
            }

#if ECV_ORACLE
            const bool oracle_was_dirty = info.data && *info.dirty;
            const uint64_t oracle_prev_lfr = info.last_frame_rendered;
#endif
            if (info.raw_image && !raw_copy_chosen)
                drop_raw_image(info);

            refresh_guest_trap(mem, info);
            if (info.data && *info.dirty) {
#if ECV_LAB_PROF
                if (ecv::oracle::prof::on()) {
                    ecv::oracle::prof::surf_evt(ecv::oracle::prof::SE_GUEST_REUPLOAD, ite->first, info.total_bytes, info.original_width, info.original_height,
                        info.last_frame_rendered, info.last_scene_rendered);
                    ecv::oracle::prof::count(ecv::oracle::prof::C_surface_guest_reuploads);
                }
#endif
                if (try_upload_guest_content(info, mem) && info.raw_image)
                    copy_into_raw_image(info, context->prerender_cmd);
                info.mirror_complete = false; // the CPU wrote guest memory, not the mapped buffer
                arm_guest_trap(mem, info);
            }
            *info.dirty = false;

            last_written_surface = &info;

#if ECV_ORACLE
            if (ecv::oracle::gpu::enabled())
                ecv::oracle::gpu::rt_surface("REUSE", ite->first, info.total_bytes, info.original_width, info.original_height,
                    static_cast<uint32_t>(info.format), info.stride_bytes, static_cast<uint32_t>(info.tiling), oracle_was_dirty, oracle_was_dirty, oracle_prev_lfr);
#endif
            // a draw skipped while its pipeline compiles is only acceptable on a surface that is redrawn every displayed frame: rendered
            // within the last MAX_FRAMES_RENDERING + 1 frames (a swap chain of up to three buffers renders each one every third frame)
            constexpr uint64_t redraw_window_frames = MAX_FRAMES_RENDERING + 1;
            state.pipeline_cache.can_use_deferred_compilation = context->frame_timestamp - info.last_frame_rendered <= redraw_window_frames;
            info.last_frame_rendered = context->frame_timestamp;
            info.last_scene_rendered = context->scene_timestamp;
            info.last_render_seq = ++op_seq;
            info.last_write_scene = context->scene_timestamp;

            if (vk_format == info.texture.format) {
                return { info.texture.view, &info.texture, info.raw_image.get() };
            } else {
                // using both srgb/linear
                return { surface_view(info, vk_format, vkutil::default_comp_mapping), &info.texture, info.raw_image.get() };
            }
        }
    }

    // B130: take a free slot, else evict by the byte budget / slot rules (never a surface the recording
    // scene uses); an evicted surface is written back to guest memory first
    const bool carries_raw_image = state.features.preserve_f16_nan_as_u16 && base_format == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16 && raw_copy_chosen;
    const uint64_t incoming_bytes = static_cast<uint64_t>(width) * height * vk::blockSize(vk_format) * (carries_raw_image ? 2 : 1);
    // the new surface goes over what others have drawn here
    forget_ordered({ address, static_cast<uint64_t>(address) + total_surface_size, op_seq + 1 });
    bring_back(address, static_cast<uint64_t>(address) + total_surface_size, false);
    ColorSurfaceCacheInfo &info_added = claim_color_slot(mem, incoming_bytes);
    const bool reused_for_other_store = info_added.data && info_added.data.address() != address;
    if (reused_for_other_store)
        info_added.has_phase_view = false;

    color_surface_queue.set_as_mru(&info_added);
    info_added.last_frame_rendered = context->frame_timestamp;
    info_added.last_scene_rendered = context->scene_timestamp;
    info_added.last_render_seq = ++op_seq;
    info_added.last_write_scene = context->scene_timestamp;
    info_added.last_used_frame = context->frame_timestamp;
    info_added.last_used_scene = context->scene_timestamp;
    info_added.rendered_w = 0;
    info_added.rendered_h = 0;
    info_added.written_x0 = INT32_MAX;
    info_added.written_y0 = INT32_MAX;
    info_added.written_x1 = 0;
    info_added.written_y1 = 0;
    if (context->render_target) {
        const uint32_t rt_w = static_cast<uint32_t>(std::lround(context->render_target->width / state.res_multiplier));
        const uint32_t rt_h = static_cast<uint32_t>(std::lround(context->render_target->height / state.res_multiplier));
        info_added.rendered_w = static_cast<uint16_t>(std::min<uint32_t>(original_width, rt_w));
        info_added.rendered_h = static_cast<uint16_t>(std::min<uint32_t>(original_height, rt_h));
    }

    color_address_lookup[address] = &info_added;
    ++changes;

    info_added.width = width;
    info_added.height = height;
    info_added.original_width = original_width;
    info_added.original_height = original_height;
    info_added.stride_bytes = bytes_per_stride;
    info_added.data = color->data;
    info_added.total_bytes = total_surface_size;
    info_added.format = base_format;
    info_added.tiling = tiling;
    // only remember the swizzle here, it will be useful if we get to present or sample from this image with a different swizzle
    info_added.swizzle = color::translate_swizzle(color->colorFormat);
    info_added.mirror_complete = false;

    vkutil::Image &image = info_added.texture;
    std::unique_ptr<vkutil::Image> raw_image;
    const bool parked = take_parked_surface(info_added, raw_image, width, height, vk_format, carries_raw_image);
    if (!parked) {
        image.width = width;
        image.height = height;
        image.format = vk_format;
        image.layout = vkutil::ImageLayout::Undefined;
    }

    // we might have to create a non-srgb/linear view later if this surface is used for presentation
    const bool need_mutable_rgba8 = (vk_format == vk::Format::eR8G8B8A8Unorm || vk_format == vk::Format::eR8G8B8A8Srgb);
    // 64-bit surfaces may be read back through an R32G32_UINT view by the typeless
    // reinterpret compute pass (any 64-bit format is in the same compatibility class),
    // which also needs a mutable format.
    const bool need_mutable_64bit = (vk::blockSize(vk_format) == 8);
    const bool need_mutable = need_mutable_rgba8 || need_mutable_64bit;
    const vk::ImageCreateFlags image_create_flags = need_mutable ? vk::ImageCreateFlagBits::eMutableFormat : vk::ImageCreateFlags();
    const void *image_info_pNext = nullptr;
    if (support_image_format_specifier && need_mutable_rgba8) {
        static const vk::Format view_formats[] = { vk::Format::eR8G8B8A8Unorm, vk::Format::eR8G8B8A8Srgb };
        static const vk::ImageFormatListCreateInfoKHR image_info_formats{
            .viewFormatCount = 2,
            .pViewFormats = view_formats
        };
        image_info_pNext = &image_info_formats;
    }

    vk::ImageUsageFlags surface_usages = vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eInputAttachment;
    if (state.features.support_shader_interlock)
        surface_usages |= vk::ImageUsageFlagBits::eStorage;
    if (!parked)
        image.init_image(surface_usages, vkutil::default_comp_mapping, image_create_flags, image_info_pNext);

    // on real hardware the new surface already "contains" whatever the game put in its
    // memory — load it so CPU-prepared content isn't lost. Restricted to atlas-class
    // surfaces (the streamed-tile pattern this addresses); ordinary scene targets keep
    // the clear-to-black behavior.
    // A range whose previous surface was retired with a write-back (or was already in sync) is
    // authoritative in guest memory, so the new surface starts from it (B131).
    const bool restore_preserved = surface_policy::consume_preserved(preserved_ranges, address, address + total_surface_size, context->frame_timestamp);
    const bool loaded = info_added.data && ((original_width >= 1024 && original_height >= 1024) || restore_preserved)
        && try_upload_guest_content(info_added, mem, mirror_rows);
    // do it in the prerender if we read from this texture in the same scene (although this would be useless)
    vk::CommandBuffer cmd_buffer = context->prerender_cmd;
    if (!loaded) {
        image.transition_to_discard(cmd_buffer, vkutil::ImageLayout::TransferDst);
        const vk::ClearColorValue clear_color{ std::array<float, 4>({ 0.0f, 0.0f, 0.0f, 0.0f }) };
        cmd_buffer.clearColorImage(image.image, vk::ImageLayout::eTransferDstOptimal, clear_color, vkutil::color_subresource_range);
        image.transition_to(cmd_buffer, vkutil::ImageLayout::ColorAttachmentReadWrite);
        // known content: every texel is the clear colour (a following pass can CLEAR instead of LOAD)
        image.sync.content = vkutil::sync::Content::Cleared;
        image.sync.cleared_to = {};
    }
#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::rt_surface("NEW", address, total_surface_size, original_width, original_height, static_cast<uint32_t>(base_format),
            bytes_per_stride, static_cast<uint32_t>(tiling), false, info_added.data && ((original_width >= 1024 && original_height >= 1024) || restore_preserved), 0);
#endif
#if ECV_LAB_PROF
    ecv::oracle::prof::surf_evt(ecv::oracle::prof::SE_NEW, address, total_surface_size, original_width, original_height,
        info_added.data && ((original_width >= 1024 && original_height >= 1024) || restore_preserved) ? 1 : 0, 0);
    ecv::oracle::prof::count(ecv::oracle::prof::C_surface_new);
#endif

    if (carries_raw_image) {
        const bool new_raw = !raw_image;
        info_added.raw_image = !new_raw ? std::move(raw_image) : std::make_unique<vkutil::Image>(width, height, vk::Format::eR16G16B16A16Uint);
        vkutil::Image &raw = *info_added.raw_image;
        if (new_raw)
            raw.init_image(vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eColorAttachment
                | vk::ImageUsageFlagBits::eInputAttachment | vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc,
            vkutil::default_comp_mapping, vk::ImageCreateFlagBits::eMutableFormat);
        if (loaded) {
            copy_into_raw_image(info_added, cmd_buffer);
        } else {
            raw.transition_to_discard(cmd_buffer, vkutil::ImageLayout::TransferDst);
            vk::ClearColorValue clear_zero{};
            clear_zero.setUint32({ 0, 0, 0, 0 });
            cmd_buffer.clearColorImage(raw.image, vk::ImageLayout::eTransferDstOptimal, clear_zero, vkutil::color_subresource_range);
            raw.transition_to(cmd_buffer, vkutil::ImageLayout::StorageImage);
        }
    }

    if (taken_over.image)
        take_over_swizzled(info_added, taken_over, cmd_buffer);

    last_written_surface = &info_added;
    info_added.swizzled_use = SwizzledUse::Unknown;
    info_added.need_surface_sync.reset();
    info_added.need_surface_sync = std::make_shared<bool>(false);
    info_added.dirty = std::make_shared<bool>(false);
    info_added.guest_trap = std::make_shared<GuestTrapState>();
    info_added.gpu_read_sync_only = false;
    info_added.left_on_gpu = false;
    info_added.first_frame = context->frame_timestamp;
    info_added.content_is_blended = false;
    info_added.reinterpret_view_is_raw = false;

    // On the Vita the GPU writes a linear colour surface straight into memory: its bytes are
    // CPU-visible the moment the scene's notification fires. Every scene on a linear surface
    // is therefore written back at scene end. Only those that nobody reads wait for their first
    // reader, who then waits for them (leave_on_gpu).
    // The memory of a swizzled or tiled one is right as well, but such pictures are hardly ever read: they always wait for a reader.
    *info_added.need_surface_sync = color->surfaceType == SCE_GXM_COLOR_SURFACE_LINEAR || ordered_on_request(info_added);
    // the trap still catches CPU writes, which invalidate the cached image
    if (can_mprotect_mapped_memory)
        arm_guest_trap(mem, info_added);

    // it's not impossible that this surface will be rendered once and only used after, so do not skip any shader on it
    state.pipeline_cache.can_use_deferred_compilation = false;

    return { info_added.texture.view, &info_added.texture, info_added.raw_image.get() };
}

std::vector<vk::ImageCopy> VKSurfaceCache::swizzled_copies(const SwizzledPart &part, const bool from_whole, const uint32_t level) const {
    const float scale = state.res_multiplier;
    const auto scaled = [&](const uint32_t points) { return static_cast<uint32_t>(points * scale); };
    const auto whole = [&](const uint32_t points) { return points * scale == std::floor(points * scale) && points * scale >= 1.0f; };
    if (!whole(part.piece.width) || !whole(part.piece.height))
        return {};
    std::vector<vk::ImageCopy> copies;
    for (const SwizzledPart::Place &place : part.places) {
        const vk::Offset3D in_whole{ static_cast<int32_t>(scaled(place.x)), static_cast<int32_t>(scaled(place.y)), 0 };
        const vk::Offset3D in_part{ static_cast<int32_t>(scaled(place.part_x)), static_cast<int32_t>(scaled(place.part_y)), 0 };
        copies.push_back({
            .srcSubresource = vkutil::color_subresource_layer,
            .srcOffset = from_whole ? in_whole : in_part,
            .dstSubresource = { vk::ImageAspectFlagBits::eColor, level, 0, 1 },
            .dstOffset = from_whole ? in_part : in_whole,
            .extent = { scaled(part.piece.width), scaled(part.piece.height), 1 },
        });
    }
    return copies;
}

void VKSurfaceCache::take_over_swizzled(ColorSurfaceCacheInfo &info, const TakenOver &old, const vk::CommandBuffer cmd) {
    const auto parked = std::ranges::find_if(parked_surfaces, [&](const ParkedSurface &other) { return other.texture.image == old.image; });
    if (parked == parked_surfaces.end())
        return;
    const PictureSize size{ info.original_width, info.original_height };
    const bool smaller = size.points() < old.size.points();
    const auto part = smaller ? swizzled_part(old.size, 0, size) : swizzled_part(size, 0, old.size);
    const std::vector<vk::ImageCopy> copies = part ? swizzled_copies(*part, smaller, 0) : std::vector<vk::ImageCopy>{};
    if (copies.empty())
        return;
    const auto copy = [&](vkutil::Image &from, vkutil::Image &to) {
        if (vk::blockSize(from.format) != vk::blockSize(to.format))
            return;
        const vkutil::ImageLayout layout = to.layout;
        vkutil::sync::Batch batch;
        from.use_in_place(batch, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferRead);
        batch.flush(cmd);
        to.transition_to(cmd, vkutil::ImageLayout::TransferDst);
        copy_bits(cmd, from, vkutil::get_underlying_layout(from.layout), to, copies);
        to.transition_to(cmd, layout);
    };
    copy(parked->texture, info.texture);
    if (info.raw_image)
        copy(parked->raw_image ? *parked->raw_image : parked->texture, *info.raw_image);
}

// Fills the levels behind the first one, each with the 2x2 averages of the one before. The image is in the transfer destination layout
// before and after.
static void halve_mip_levels(vk::CommandBuffer cmd, const vkutil::Image &image) {
    const auto level_barrier = [&](uint32_t first, uint32_t count, vk::ImageLayout from, vk::ImageLayout to, vk::AccessFlags before, vk::AccessFlags after) {
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer, {}, {}, {},
            vk::ImageMemoryBarrier{
                .srcAccessMask = before,
                .dstAccessMask = after,
                .oldLayout = from,
                .newLayout = to,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = image.image,
                .subresourceRange = { vk::ImageAspectFlagBits::eColor, first, count, 0, 1 } });
    };
    const auto corner = [&](uint32_t level) {
        return vk::Offset3D{ static_cast<int32_t>(std::max(image.width >> level, 1u)), static_cast<int32_t>(std::max(image.height >> level, 1u)), 1 };
    };
    for (uint32_t level = 1; level < image.mip_levels; level++) {
        level_barrier(level - 1, 1, vk::ImageLayout::eTransferDstOptimal, vk::ImageLayout::eTransferSrcOptimal, vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eTransferRead);
        const vk::ImageBlit blit{
            .srcSubresource = { vk::ImageAspectFlagBits::eColor, level - 1, 0, 1 },
            .srcOffsets = std::array<vk::Offset3D, 2>{ vk::Offset3D{ 0, 0, 0 }, corner(level - 1) },
            .dstSubresource = { vk::ImageAspectFlagBits::eColor, level, 0, 1 },
            .dstOffsets = std::array<vk::Offset3D, 2>{ vk::Offset3D{ 0, 0, 0 }, corner(level) }
        };
        cmd.blitImage(image.image, vk::ImageLayout::eTransferSrcOptimal, image.image, vk::ImageLayout::eTransferDstOptimal, blit, vk::Filter::eLinear);
    }
    level_barrier(0, image.mip_levels - 1, vk::ImageLayout::eTransferSrcOptimal, vk::ImageLayout::eTransferDstOptimal, vk::AccessFlagBits::eTransferRead, vk::AccessFlagBits::eTransferWrite);
}

std::optional<TextureLookupResult> VKSurfaceCache::retrieve_swizzled_part(const SceGxmTexture &texture, const SceGxmColorBaseFormat base_format) {
    const Address address = texture.data_addr << 2;
    VKContext &context = *static_cast<VKContext *>(state.context);
    const auto found = color_address_lookup.find(address);
    ColorSurfaceCacheInfo *const surface = found != color_address_lookup.end() ? found->second : last_written_surface;
    if (!surface || surface->tiling != SurfaceTiling::Swizzled || !surface->texture.image)
        return std::nullopt;
    ColorSurfaceCacheInfo &info = *surface;
    const bool is_same_image = info.has_view(context.current_color_view);
    const PictureSize whole{ info.original_width, info.original_height }, size{ gxm::get_width(texture), gxm::get_height(texture) };
    const uint32_t point_bytes = gxm::bits_per_pixel(base_format) / 8;
    if (point_bytes == 0 || point_bytes != gxm::bits_per_pixel(info.format) / 8 || info.stride_bytes != whole.width * point_bytes
        || address < info.data.address() || (address != info.data.address() && !is_same_image) || (address - info.data.address()) % point_bytes != 0)
        return std::nullopt;
    const uint32_t first = (address - info.data.address()) / point_bytes;
    const std::vector<SwizzledPart> levels = swizzled_levels(whole, first, size, renderer::texture::get_upload_mip(texture.true_mip_count(), size.width, size.height));
    if (levels.empty())
        return std::nullopt;
    const SwizzledUse use = swizzled_use(whole, size, levels.size(), is_same_image);
    if (use == SwizzledUse::OnePicture) {
        if (std::exchange(info.swizzled_use, use) == SwizzledUse::Levels) {
            // read as one picture after all
            info.total_bytes = info.stride_bytes * info.original_height;
            arm_guest_trap(context.mem, info);
        }
        return std::nullopt;
    }

    const auto colour_entry = state.colour_entry(base_format);
    vk::Format format = colour_entry ? colour_entry->format : color::translate_surface_format(base_format);
    if (texture.gamma_mode != 0 && format == vk::Format::eR8G8B8A8Unorm)
        format = vk::Format::eR8G8B8A8Srgb;
    // the bytes of half floats seen as something else: see raw_bits_cast in retrieve_color_surface_as_texture
    const bool raw_bits = info.format == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16 && format != info.texture.format;
    const vk::Format image_format = raw_bits ? vk::Format::eR16G16B16A16Unorm : format;
    if (vk::blockSize(image_format) != vk::blockSize(info.texture.format))
        return std::nullopt;

    const uint32_t width = static_cast<uint32_t>(size.width * state.res_multiplier), height = static_cast<uint32_t>(size.height * state.res_multiplier);
    std::vector<vk::ImageCopy> copies;
    uint32_t mip_levels = 0, points = 0;
    vkutil::sync::IRect read{};
    for (const SwizzledPart &level : levels) {
        const std::vector<vk::ImageCopy> of_level = swizzled_copies(level, true, mip_levels);
        if (of_level.empty())
            break;
        copies.insert(copies.end(), of_level.begin(), of_level.end());
        for (const vk::ImageCopy &copy : of_level)
            read.add({ copy.srcOffset.x, copy.srcOffset.y, copy.srcOffset.x + static_cast<int32_t>(copy.extent.width), copy.srcOffset.y + static_cast<int32_t>(copy.extent.height) });
        points += std::max(size.width >> mip_levels, 1u) * std::max(size.height >> mip_levels, 1u);
        mip_levels++;
    }
    if (mip_levels == 0)
        return std::nullopt;

    refresh_guest_trap(context.mem, info);
    if (surface_policy::texture_source(*info.dirty) == surface_policy::TextureSource::TextureCache)
        return std::nullopt;

    const uint32_t end = (first + points) * point_bytes;
    if (use == SwizzledUse::MaybeLevels && !info.holds_levels())
        info.swizzled_use = use;
    if (use == SwizzledUse::Levels && !info.holds_levels() && !info.left_on_gpu) {
        info.swizzled_use = use;
        info.total_bytes = end;
        *info.need_surface_sync = false;
        arm_guest_trap(context.mem, info);
    } else if (info.holds_levels() && end > info.total_bytes) {
        info.total_bytes = end;
        arm_guest_trap(context.mem, info);
    }
    color_surface_queue.set_as_mru(&info);
    info.last_used_frame = context.frame_timestamp;
    info.last_used_scene = context.scene_timestamp;

    const vk::ComponentMapping swizzle = texture::translate_swizzle(gxm::get_format(texture));
    const auto answer = [&](const CastedTexture &casted) {
        return TextureLookupResult{ casted.texture.view, vkutil::ImageLayout::SampledImage, casted.texture.format, false, false, raw_bits };
    };
    std::vector<CastedTexture> &kept = info.casted_textures;
    auto casted = std::ranges::find_if(kept, [&](const CastedTexture &other) {
        return other.swizzled_part && other.source_offset == first && other.cropped_width == width && other.cropped_height == height && other.mip_levels == mip_levels
            && other.format == base_format && other.texture.format == image_format && other.requested_swizzle == swizzle;
    });
    const bool own_macroblocks = is_same_image && context.render_target && context.render_target->has_macroblock_sync;
    if (casted != kept.end() && casted->scene_timestamp == context.scene_timestamp
        && !(own_macroblocks && context.scene_writes.written_since(casted->scene_point, read, context.current_macroblock())))
        return answer(*casted);
    if (casted == kept.end()) {
        casted = kept.insert(kept.end(), CastedTexture{ .requested_swizzle = swizzle, .source_offset = first, .cropped_width = width, .cropped_height = height, .format = base_format, .mip_levels = mip_levels, .swizzled_part = true });
        vkutil::Image &image = casted->texture;
        image.width = width;
        image.height = height;
        image.format = image_format;
        image.mip_levels = mip_levels;
        const bool same_components = vk::componentCount(info.texture.format) == vk::componentCount(format);
        image.init_image(vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst,
            raw_bits ? vk::ComponentMapping{} : same_components ? vkutil::color_to_texture_swizzle(info.swizzle, swizzle) : swizzle);
    }
#if ECV_LAB_PROF
    ecv::oracle::prof::note_cast();
    ecv::oracle::prof::count(ecv::oracle::prof::C_surface_casts);
#endif
    casted->scene_timestamp = context.scene_timestamp;
    if (own_macroblocks)
        casted->scene_point = context.scene_writes.mark();

    const size_t index = static_cast<size_t>(casted - kept.begin());
    auto record = [this, &info, index, raw_bits, copies = std::move(copies)](const vk::CommandBuffer cmd, const bool in_order) {
        CastedTexture &casted = info.casted_textures[index];
        const bool use_raw = raw_bits && info.raw_image && !info.content_is_blended;
        vkutil::Image &from = use_raw ? *info.raw_image : info.texture;
        // nothing was drawn since the last copy
        if (in_order && casted.source_id != 0 && casted.source_id == from.sync.content_id && casted.source_raw == use_raw && casted.source_dirty.empty())
            return;
        vkutil::sync::Batch batch;
        from.use_in_place(batch, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferRead);
        batch.flush(cmd);
        casted.texture.transition_to_discard(cmd, vkutil::ImageLayout::TransferDst);
        copy_bits(cmd, from, vkutil::get_underlying_layout(from.layout), casted.texture, copies, &casted.transition_buffer);
        casted.texture.transition_to(cmd, vkutil::ImageLayout::SampledImage);
        casted.source_id = in_order ? from.sync.content_id : 0;
        casted.source_raw = use_raw;
        casted.source_dirty = {};
    };
    pending_casts.push_back({ casted->texture.view, nullptr, &info, std::move(record), read, index });
    return answer(*casted);
}

std::optional<TextureLookupResult> VKSurfaceCache::retrieve_color_surface_as_texture(const SceGxmTexture &texture, const SceGxmColorBaseFormat base_format) {
    if (texture.texture_type() == SCE_GXM_TEXTURE_SWIZZLED) {
        if (const auto part = retrieve_swizzled_part(texture, base_format))
            return part;
    }

    // Create the key to access the cache struct
    const uint32_t address = (texture.data_addr << 2);

    const uint32_t original_width = gxm::get_width(texture);
    const uint32_t original_height = gxm::get_height(texture);

    const uint32_t width = static_cast<uint32_t>(original_width * state.res_multiplier);
    const uint32_t height = static_cast<uint32_t>(original_height * state.res_multiplier);

    uint32_t stride_bytes = 0;
    SurfaceTiling tiling = SurfaceTiling::Swizzled;
    if (texture.texture_type() == SCE_GXM_TEXTURE_LINEAR_STRIDED) {
        stride_bytes = gxm::get_stride_in_bytes(texture);
        tiling = SurfaceTiling::Linear;
    } else {
        uint32_t pixel_stride = original_width;
        switch (texture.texture_type()) {
        case SCE_GXM_TEXTURE_LINEAR:
            tiling = SurfaceTiling::Linear;
            pixel_stride = align(pixel_stride, 8);
            break;
        case SCE_GXM_TEXTURE_TILED:
            tiling = SurfaceTiling::Tiled;
            pixel_stride = align(pixel_stride, 32);
            break;
        case SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY:
            pixel_stride = next_power_of_two(pixel_stride);
            break;
        default:
            break;
        }
        stride_bytes = pixel_stride * gxm::bits_per_pixel(base_format) / 8;
    }
    uint32_t total_surface_size = stride_bytes * original_height;

    // Walk backward through surfaces to find one that overlaps AND matches stride/tiling.
    // Multiple surfaces can overlap the same address; pick the one with the right layout.
    auto ite = color_address_lookup.upper_bound(address);
    bool found = false;
    while (ite != color_address_lookup.begin()) {
        --ite;
        if ((ite->first + ite->second->total_bytes) > address
            && ite->second->tiling == tiling
            && ite->second->stride_bytes == stride_bytes) {
            found = true;
            break;
        }
    }

    if (!found) {
        return std::nullopt;
    }

#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled()) {
        const ColorSurfaceCacheInfo &oracle_info = *ite->second;
        ecv::oracle::gpu::tex_surface_candidate(ite->first, oracle_info.total_bytes, oracle_info.width, oracle_info.height,
            oracle_info.original_width, oracle_info.original_height, static_cast<uint32_t>(oracle_info.format), oracle_info.stride_bytes,
            static_cast<uint32_t>(oracle_info.tiling), *oracle_info.dirty, oracle_info.last_frame_rendered, oracle_info.last_scene_rendered,
            oracle_info.need_surface_sync && *oracle_info.need_surface_sync, address - ite->first);
    }
#endif
    // B131: the GPU image stands in for guest memory only while the GPU is the last writer. A CPU write
    // seen by the trap (refresh_guest_trap proves it, also for small surfaces and after a trap that was
    // consumed by a read) hands the address to the texture cache at once; the old 2-frame grace sampled
    // the stale image and then flipped to the new data.
    refresh_guest_trap(reinterpret_cast<VKContext *>(state.context)->mem, *ite->second);
#if ECV_LAB_PROF
    if (ecv::oracle::prof::on())
        ecv::oracle::prof::note_surface_candidate(ite->first, ite->second->last_frame_rendered, ite->second->last_scene_rendered, address - ite->first,
            surface_policy::texture_source(*ite->second->dirty) == surface_policy::TextureSource::TextureCache);
#endif
    if (surface_policy::texture_source(*ite->second->dirty) == surface_policy::TextureSource::TextureCache) {
        return std::nullopt;
    }

    const vk::ComponentMapping swizzle = texture::translate_swizzle(gxm::get_format(texture));
    const auto colour_entry = state.colour_entry(base_format);
    vk::Format vk_format = colour_entry ? colour_entry->format : color::translate_surface_format(base_format);

    const bool is_srgb = texture.gamma_mode != 0;
    if (is_srgb) {
        if (vk_format == vk::Format::eR8G8B8A8Unorm) {
            vk_format = vk::Format::eR8G8B8A8Srgb;
        } else {
            LOG_WARN_ONCE("Trying to use gamma correction with non-compatible format {}", vk::to_string(vk_format));
        }
    }

    ColorSurfaceCacheInfo &info = *ite->second;

    if ((base_format == SCE_GXM_COLOR_BASE_FORMAT_U8U8U8 || info.format == SCE_GXM_COLOR_BASE_FORMAT_U8U8U8)
        && base_format != info.format) {
        return std::nullopt;
    }

    // Check if we can use this surface: a linear texture addresses stride * (height - 1) + its own row, not stride * height
    const uint64_t texture_span = tiling == SurfaceTiling::Linear
        ? surface_policy::linear_texture_span(stride_bytes, static_cast<uint64_t>(original_width) * gxm::bits_per_pixel(base_format) / 8, original_height)
        : total_surface_size;
    bool addr_in_range_of_cache = surface_policy::texture_fits_surface(ite->first, info.total_bytes, address, texture_span);

    if (ite->first != address && !addr_in_range_of_cache) {
        return std::nullopt;
    }

    uint32_t bytes_per_pixel_requested = gxm::bits_per_pixel(base_format) / 8;
    uint32_t bytes_per_pixel_in_store = gxm::bits_per_pixel(info.format) / 8;

    if (std::max(bytes_per_pixel_requested, bytes_per_pixel_in_store) % std::min(bytes_per_pixel_requested, bytes_per_pixel_in_store) != 0) {
        return std::nullopt;
    }

    const bool is_typeless_cast = bytes_per_pixel_requested != bytes_per_pixel_in_store;
    if (is_typeless_cast) {
        // A typeless cast moves bytes, so the store's host texels and the casted image's host texels must be the guest texels. A
        // colour format the host renders through a wider one (S8S8S8S8 as R16G16B16A16_SFLOAT where R8G8B8A8_SNORM is no blendable
        // attachment) is sampled through its plain translation, which has the guest's bytes; a format without one (or an emulated
        // store) has no byte path: the copy would read and write past the staged rows (VUID-vkCmdCopyBufferToImage-pRegions-00171).
        if (vk::blockSize(vk_format) != bytes_per_pixel_requested && vk::blockSize(color::translate_format(base_format)) == bytes_per_pixel_requested)
            vk_format = color::translate_format(base_format);
        if (vk::blockSize(vk_format) != bytes_per_pixel_requested || vk::blockSize(info.texture.format) != bytes_per_pixel_in_store) {
            LOG_WARN_ONCE("Typeless cast of a {} surface (host {}) to {} (host {}): the host texels are not the guest bytes, not cast",
                log_hex(static_cast<uint32_t>(info.format)), vk::to_string(info.texture.format), log_hex(static_cast<uint32_t>(base_format)), vk::to_string(vk_format));
            return std::nullopt;
        }
    }

    // A same-size cast to a different format is a reinterpretation - the game wants the store's bytes.
    // Those bytes cannot survive a float image: any 32-bit word whose exponent field is 0xFF is a NaN and
    // the sampler canonicalises it. For a 64-bit F16 store we therefore hand the shader the bytes in a
    // R16G16B16A16_UNORM image (no NaN encodings, and k/65535 round-trips exactly through float32) and let
    // do_fetch_texture rebuild the words. See [raw cast] in shader/src/translator/texture.cpp.
    const bool store_is_f16_format = info.format == SCE_GXM_COLOR_BASE_FORMAT_F16
        || info.format == SCE_GXM_COLOR_BASE_FORMAT_F16F16
        || info.format == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16;
    constexpr bool carry_raw_cast_in_unorm = true;
    const bool raw_bits_cast = carry_raw_cast_in_unorm && !is_typeless_cast
        && bytes_per_pixel_in_store == 8 && store_is_f16_format
        && vk_format != info.texture.format;

    // TODO: this is true only for linear textures (and also kind of for tiled textures) (and in this case start_x = 0),
    // for swizzled textures this is different
    const uint32_t data_delta = address - ite->first;
    uint32_t start_sourced_line = static_cast<uint32_t>((data_delta / stride_bytes) * state.res_multiplier);
    uint32_t start_x = static_cast<uint32_t>((data_delta % stride_bytes) / bytes_per_pixel_requested * state.res_multiplier);

    // it begins in the unused end of a row, or behind the last one: nothing of the picture is in it
    if (data_delta % stride_bytes >= uint32_t{ info.original_width } * bytes_per_pixel_in_store || start_sourced_line >= info.height)
        return std::nullopt;

    const bool cast_phase_hi = is_typeless_cast && bytes_per_pixel_in_store != 0 && bytes_per_pixel_requested != 0
        && (((data_delta % stride_bytes) % bytes_per_pixel_in_store) / bytes_per_pixel_requested) != 0;
    if (cast_phase_hi && !info.has_phase_view) {
        info.has_phase_view = true;
        for (CastedTexture &casted_texture : info.casted_textures)
            casted_texture.scene_timestamp = 0;
    }

    if (static_cast<uint16_t>(start_sourced_line + height) > info.height)
        LOG_WARN_ONCE("Trying to use texture partially in the surface cache");

    // The compute de-interleave below rewrites the cast's byte layout, so it must only engage for the exact pattern it is correct for
    const uint32_t guard_native_byte_offset = data_delta % stride_bytes;
    const uint32_t guard_sub_texel_byte = bytes_per_pixel_in_store ? (guard_native_byte_offset % bytes_per_pixel_in_store) : 0u;
    const uint32_t guard_native_store_col = bytes_per_pixel_in_store ? (guard_native_byte_offset / bytes_per_pixel_in_store) : 0u;
    const uint32_t guard_ratio = bytes_per_pixel_requested ? (bytes_per_pixel_in_store / bytes_per_pixel_requested) : 0u;

    // (at the console's own size the words are written where they lie in memory: no copy into a buffer and back, 5 ms a frame of Uncharted on an Adreno 610)
    const uint32_t guard_pitch = bytes_per_pixel_in_store ? stride_bytes / bytes_per_pixel_in_store : 0u;
    const bool use_compute_deinterleave = (state.res_multiplier != 1.0f || (width <= guard_ratio * guard_pitch && height <= info.height))
        && bytes_per_pixel_in_store == 8 && bytes_per_pixel_requested == 4 && guard_ratio == 2
        && guard_native_store_col == 0 && start_sourced_line == 0
        && (guard_sub_texel_byte % bytes_per_pixel_requested) == 0
        && info.original_width > 0 && info.original_height > 0;
    // ----------------------------------------------------------------------------

    // We should be able to use this texture, so set it as mru
    color_surface_queue.set_as_mru(&info);
    info.last_used_frame = reinterpret_cast<VKContext *>(state.context)->frame_timestamp;
    info.last_used_scene = reinterpret_cast<VKContext *>(state.context)->scene_timestamp;

    const vk::ImageView color_handle_view = reinterpret_cast<VKContext *>(state.context)->current_color_view;
    const bool is_same_image = info.has_view(color_handle_view);

    bool oracle_force_color_copy = false;
#if ECV_ORACLE
    oracle_force_color_copy = ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_COLOR_COPY);
#endif
    // At fractional resolutions, point-sampled data textures (e.g. tile-index maps in LBP)
    // need native texel boundaries so they select the same texels as on the Vita.
    const bool non_integer_downsample = state.res_multiplier != 1.0f
        && state.res_multiplier != std::floor(state.res_multiplier)
        && original_width <= 256 && original_height <= 256
        && texture.min_filter == SCE_GXM_TEXTURE_FILTER_POINT
        && texture.mag_filter == SCE_GXM_TEXTURE_FILTER_POINT;

    // The smaller levels of a texture with a mip chain, as far as the game made them from this picture. They are averaged from its bytes
    // (as the transfer does), so the whole first level must be a copy of the surface's texels.
    uint32_t mip_levels = 1;
    if (texture.texture_type() == SCE_GXM_TEXTURE_LINEAR && texture.normalize_mode && texture.true_mip_count() > 1) {
        const uint32_t wanted = renderer::texture::get_upload_mip(texture.true_mip_count(), original_width, original_height);
        constexpr vk::FormatFeatureFlags needed = vk::FormatFeatureFlagBits::eBlitSrc | vk::FormatFeatureFlagBits::eBlitDst | vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
        if (base_format == SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8 && info.format == base_format && !info.raw_image
            && (info.texture.format == vk::Format::eR8G8B8A8Unorm || info.texture.format == vk::Format::eR8G8B8A8Srgb)
            && start_x + width <= info.width && start_sourced_line + height <= info.height
            && (optimal_format_features(vk::Format::eR8G8B8A8Unorm) & needed) == needed)
            mip_levels = mip_downscales.known(address, original_width, original_height, wanted);
        if (mip_levels < wanted)
            LOG_WARN_ONCE("Texture {} {}x{} with {} mip levels is a colour surface: {} of them known", log_hex(address), original_width, original_height, wanted, mip_levels);
    }

    if (oracle_force_color_copy || mip_levels > 1 || is_same_image || (start_sourced_line != 0) || (start_x != 0) || (info.width != width) || (info.height != height) || (info.format != base_format) || non_integer_downsample) {
        const uint64_t scene_timestamp = static_cast<const VKContext *>(state.context)->scene_timestamp;
        const bool use_native_extent = mip_levels == 1 && bytes_per_pixel_requested == bytes_per_pixel_in_store
            && (start_x != 0 || width != info.width || non_integer_downsample);
        const uint32_t cast_width = use_native_extent ? original_width : width;
        const uint32_t cast_height = use_native_extent ? original_height : height;

        std::vector<CastedTexture> &casted_vec = info.casted_textures;

        // The texels of the surface the copy takes. The bytes of a typeless cast are copied by rows of the surface.
        const int32_t round_out = state.res_multiplier == std::floor(state.res_multiplier) ? 0 : 1;
        vkutil::sync::IRect read{ static_cast<int32_t>(start_x) - round_out, static_cast<int32_t>(start_sourced_line) - round_out,
            static_cast<int32_t>(start_x + width) + round_out, static_cast<int32_t>(start_sourced_line + height) + round_out };
        if (is_typeless_cast) {
            read.x0 = 0;
            read.x1 = static_cast<int32_t>(info.width);
            read.y1++;
        }
        const VKContext &context = *static_cast<const VKContext *>(state.context);
        const bool own_macroblocks = is_same_image && context.render_target && context.render_target->has_macroblock_sync;

        CastedTexture *casted = nullptr;

        // Fractional scaling can round distinct guest offsets to the same crop. A cast also
        // owns its output extent and image view, which can differ for the same crop.
        for (auto &entry : casted_vec) {
            if (entry.cropped_height == height && entry.cropped_width == width
                && entry.cropped_y == start_sourced_line && entry.cropped_x == start_x
                && entry.format == base_format && entry.requested_swizzle == swizzle
                && entry.source_offset == data_delta && entry.mip_levels == mip_levels
                && entry.texture.width == cast_width && entry.texture.height == cast_height) {
                casted = &entry;

                if (casted->scene_timestamp == scene_timestamp
                    && !(own_macroblocks && context.scene_writes.written_since(casted->scene_point, read, context.current_macroblock()))) {
#if ECV_ORACLE
                    if (ecv::oracle::gpu::enabled())
                        ecv::oracle::gpu::cast("REUSE_SCENE", info.data.address(), start_x, start_sourced_line, width, height, is_same_image, casted->scene_timestamp);
#endif
#if ECV_LAB_PROF
                    ecv::oracle::prof::note_cast();
#endif
                    // Already copied or queued for this scene.
                    const bool base_is_srgb = casted->texture.format == vk::Format::eR8G8B8A8Srgb;
                    const bool use_alt_view = casted->alt_gamma_view && (is_srgb != base_is_srgb);
                    return TextureLookupResult{
                        use_alt_view ? casted->alt_gamma_view : casted->texture.view,
                        vkutil::ImageLayout::SampledImage,
                        use_alt_view ? (base_is_srgb ? vk::Format::eR8G8B8A8Unorm : vk::Format::eR8G8B8A8Srgb) : casted->texture.format,
                        is_typeless_cast && !info.has_phase_view,
                        cast_phase_hi,
                        raw_bits_cast
                    };
                }

                break;
            }
        }

        const bool casted_is_new = casted == nullptr;

        if (casted == nullptr) {
            // Try to crop + cast
            casted_vec.resize(casted_vec.size() + 1);
            casted = &casted_vec[casted_vec.size() - 1];
            *casted = CastedTexture{
                .requested_swizzle = swizzle,
                .source_offset = data_delta,
                .cropped_x = start_x,
                .cropped_y = start_sourced_line,
                .cropped_width = width,
                .cropped_height = height,
                .format = base_format,
                .mip_levels = mip_levels
            };
            casted->texture.mip_levels = mip_levels;
            casted->texture.width = cast_width;
            casted->texture.height = cast_height;
            auto store_is_f16 = [](SceGxmColorBaseFormat f) {
                return f == SCE_GXM_COLOR_BASE_FORMAT_F16
                    || f == SCE_GXM_COLOR_BASE_FORMAT_F16F16
                    || f == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16;
            };

            auto force_unsigned_reinterpret_format = [](vk::Format fmt) {
                switch (fmt) {
                case vk::Format::eR8Snorm: return vk::Format::eR8Unorm;
                case vk::Format::eR8G8Snorm: return vk::Format::eR8G8Unorm;
                case vk::Format::eR8G8B8A8Snorm: return vk::Format::eR8G8B8A8Unorm;
                case vk::Format::eR16Snorm: return vk::Format::eR16Unorm;
                case vk::Format::eR16G16Snorm: return vk::Format::eR16G16Unorm;
                case vk::Format::eR16G16B16A16Snorm: return vk::Format::eR16G16B16A16Unorm;
                case vk::Format::eR8Sint: return vk::Format::eR8Uint;
                case vk::Format::eR8G8Sint: return vk::Format::eR8G8Uint;
                case vk::Format::eR8G8B8A8Sint: return vk::Format::eR8G8B8A8Uint;
                default: return fmt;
                }
            };

            casted->texture.format = (bytes_per_pixel_requested != bytes_per_pixel_in_store && store_is_f16(info.format)) ? force_unsigned_reinterpret_format(vk_format) : vk_format;

            if (raw_bits_cast) {
                // carry the bytes in a NaN-free format; the shader rebuilds the words after sampling
                casted->texture.format = vk::Format::eR16G16B16A16Unorm;
                LOG_INFO_ONCE("Raw-bit cast of a 64-bit F16 store: carrying the bytes through a UNORM image");
            }

            const bool casted_is_rgba8 = casted->texture.format == vk::Format::eR8G8B8A8Srgb
                || casted->texture.format == vk::Format::eR8G8B8A8Unorm;
            if (casted_is_rgba8)
                // the levels of a mip chain are averages of the bytes: no gamma in between
                casted->texture.format = (mip_levels == 1 && bytes_per_pixel_requested == bytes_per_pixel_in_store && info.texture.format == vk::Format::eR8G8B8A8Srgb)
                    ? vk::Format::eR8G8B8A8Srgb
                    : vk::Format::eR8G8B8A8Unorm;

            // find the swizzle we need to apply
            const std::uint8_t components_in_store = vk::componentCount(info.texture.format);
            const std::uint8_t components_requested = vk::componentCount(vk_format);
            vk::ComponentMapping resulting_swizzle;
            // Only take into consideration the current swizzle when it makes sense
            // (Not perfect but better than doing this all the time)
            if (bytes_per_pixel_requested == bytes_per_pixel_in_store && components_in_store == components_requested)
                resulting_swizzle = vkutil::color_to_texture_swizzle(info.swizzle, swizzle);
            else
                resulting_swizzle = swizzle;

            if (raw_bits_cast) {
                // The carrier holds the store's four 16-bit halves, not colour channels. The guest
                // texture's swizzle describes the REINTERPRETED result (an R32G32 texture asks for
                // b = 0, a = 1), so applying it to the carrier destroys halves 2 and 3 - which is how
                // word1 came back as 0xFFFF0000 and painted a flat blue over Ragnarok Odyssey ACE.
                // The halves must arrive untouched; do_fetch_texture rebuilds the words from them.
                resulting_swizzle = vk::ComponentMapping{};
            }

            // The compute de-interleave writes R32_UINT words. A STORAGE usage is only valid when every view of the image has a
            // storage-capable format (VUID-VkImageViewCreateInfo-usage-02275: an sRGB view has none): then the pass writes the image
            // through an R32_UINT view (created lazily at dispatch), else it writes an R32_UINT scratch image that is copied over.
            casted->reinterpret_direct = use_compute_deinterleave
                && (optimal_format_features(casted->texture.format) & vk::FormatFeatureFlagBits::eStorageImage);
            if (casted->reinterpret_direct) {
                casted->texture.init_image(vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eStorage, resulting_swizzle, vk::ImageCreateFlagBits::eMutableFormat);
            } else if (use_compute_deinterleave) {
                casted->texture.init_image(vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst, resulting_swizzle, casted_is_rgba8 ? vk::ImageCreateFlagBits::eMutableFormat : vk::ImageCreateFlags());
                casted->reinterpret_scratch.width = casted->texture.width;
                casted->reinterpret_scratch.height = casted->texture.height;
                casted->reinterpret_scratch.format = vk::Format::eR32Uint;
                casted->reinterpret_scratch.init_image(vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferSrc);
            } else {
                // a blit destination of the cast below: blit_draw_usages in case the blit has to be drawn (blit_or_copy)
                casted->texture.init_image(vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst | blit_draw_usages(casted->texture.format)
                        | (mip_levels > 1 ? vk::ImageUsageFlagBits::eTransferSrc : vk::ImageUsageFlags()),
                    resulting_swizzle, casted_is_rgba8 ? vk::ImageCreateFlagBits::eMutableFormat : vk::ImageCreateFlags());
            }

            if (casted_is_rgba8) {
                const vk::ImageViewUsageCreateInfo only_sampled{ .usage = vk::ImageUsageFlagBits::eSampled }; // an sRGB view is no storage view
                vk::ImageViewCreateInfo alt_view_info{
                    .pNext = casted->reinterpret_direct ? &only_sampled : nullptr,
                    .image = casted->texture.image,
                    .viewType = vk::ImageViewType::e2D,
                    .format = (casted->texture.format == vk::Format::eR8G8B8A8Srgb) ? vk::Format::eR8G8B8A8Unorm : vk::Format::eR8G8B8A8Srgb,
                    .components = resulting_swizzle,
                    .subresourceRange = vkutil::color_subresource_range
                };
                alt_view_info.subresourceRange.levelCount = mip_levels;
                casted->alt_gamma_view = state.device.createImageView(alt_view_info);
            }
        }

#if ECV_ORACLE
        if (ecv::oracle::gpu::enabled())
            ecv::oracle::gpu::cast(casted_is_new ? "NEW" : "PENDING", info.data.address(), start_x, start_sourced_line, width, height, is_same_image, scene_timestamp);
#endif
#if ECV_LAB_PROF
        ecv::oracle::prof::note_cast();
        ecv::oracle::prof::count(ecv::oracle::prof::C_surface_casts);
#endif
        casted->scene_timestamp = scene_timestamp;
        if (own_macroblocks)
            casted->scene_point = static_cast<VKContext *>(state.context)->scene_writes.mark();

        const size_t casted_index = static_cast<size_t>(casted - casted_vec.data());
        ColorSurfaceCacheInfo *info_ptr = &info;

        auto record_cast = [this, info_ptr, casted_index, casted_is_new, use_compute_deinterleave,
                               bytes_per_pixel_requested, bytes_per_pixel_in_store, width, height,
                               start_x, start_sourced_line, data_delta, stride_bytes](vk::CommandBuffer cmd_buffer, bool in_order) {
            ColorSurfaceCacheInfo &info = *info_ptr;
            CastedTexture *casted = &info.casted_textures[casted_index];
            // the descriptor sets go round: a frame that needs more of them than its share copies through a buffer, as the other formats do
            bool split_words = use_compute_deinterleave;
            if (split_words && state.res_multiplier == 1.0f) {
                const uint64_t frame = static_cast<const VKContext *>(state.context)->frame_timestamp;
                if (reinterpret_frame != frame) {
                    reinterpret_frame = frame;
                    reinterpret_in_frame = 0;
                }
                split_words = reinterpret_in_frame < REINTERPRET_SETS_PER_FRAME;
                reinterpret_in_frame += split_words;
            }
            const bool split_direct = split_words && casted->reinterpret_direct;
            // the copy it holds is that of the surface but for what was drawn since
            const vkutil::Image *known_source = casted->source_raw ? info.raw_image.get() : &info.texture;
            const bool up_to_date_around = in_order && !casted_is_new && known_source && casted->source_id != 0 && casted->source_id == known_source->sync.content_id;
            casted->source_id = 0;
            if (up_to_date_around)
                casted->texture.transition_to(cmd_buffer, vkutil::ImageLayout::TransferDst);
            else if (casted_is_new)
                casted->texture.transition_to(cmd_buffer, split_direct ? vkutil::ImageLayout::StorageImage : vkutil::ImageLayout::TransferDst);
            else
                casted->texture.transition_to_discard(cmd_buffer, split_direct ? vkutil::ImageLayout::StorageImage : vkutil::ImageLayout::TransferDst);

            if (bytes_per_pixel_requested == bytes_per_pixel_in_store) {
                const int32_t src_w = static_cast<int32_t>(std::min<uint32_t>(width, info.width - start_x));
                const int32_t src_h = static_cast<int32_t>(std::min<uint32_t>(height, info.height - start_sourced_line));
                constexpr bool clamp_casted_dst_to_source = true;
                const int32_t dst_w = clamp_casted_dst_to_source
                    ? std::max<int32_t>(1, static_cast<int32_t>(casted->texture.width * static_cast<uint32_t>(src_w) / width))
                    : static_cast<int32_t>(casted->texture.width);
                const int32_t dst_h = clamp_casted_dst_to_source
                    ? std::max<int32_t>(1, static_cast<int32_t>(casted->texture.height * static_cast<uint32_t>(src_h) / height))
                    : static_cast<int32_t>(casted->texture.height);
                if (dst_w != static_cast<int32_t>(casted->texture.width) || dst_h != static_cast<int32_t>(casted->texture.height))
                    LOG_INFO_ONCE("Casted texture sourced from a smaller surface: {}x{} of a requested {}x{} "
                                  "written to the first {}x{} of a {}x{} image",
                        src_w, src_h, width, height, dst_w, dst_h, casted->texture.width, casted->texture.height);

                vk::ImageBlit blit{
                    .srcSubresource = vkutil::color_subresource_layer,
                    .srcOffsets = std::array<vk::Offset3D, 2>{
                        vk::Offset3D{ static_cast<int32_t>(start_x), static_cast<int32_t>(start_sourced_line), 0 },
                        vk::Offset3D{ static_cast<int32_t>(start_x) + src_w, static_cast<int32_t>(start_sourced_line) + src_h, 1 } },
                    .dstSubresource = vkutil::color_subresource_layer,
                    .dstOffsets = std::array<vk::Offset3D, 2>{ vk::Offset3D{ 0, 0, 0 }, vk::Offset3D{ dst_w, dst_h, 1 } }
                };
                // A cast to a DIFFERENT format of the same texel size is a reinterpretation: the game wants
                // the bytes, not the values. vkCmdBlitImage converts between formats, so it silently
                // rewrites them. Ragnarok Odyssey ACE renders packed integers (its shaders read them back
                // with unpack2xU16 / unpack4xU8) into what we allocate as R16G16B16A16_FLOAT and then reads
                // the surface through an R32G32_FLOAT view.
                //
                // The bytes must also come from the right image. An F16 store cannot hold every bit pattern
                // through the float attachment - NaN payloads get canonicalised and out-of-range values
                // clamp - which is exactly why `raw_image`, the parallel R16G16B16A16_UINT attachment the
                // fragment shaders write alongside it, exists. The two typeless paths below already prefer
                // it on the same condition (`raw_image && !content_is_blended`; blending can only be done
                // on the float attachment, so a blended surface has no trustworthy raw copy).
                constexpr bool preserve_bits_on_equal_size_cast = true;
                const bool is_reinterpretation = info.texture.format != casted->texture.format;
                const bool size_compatible = vk::blockSize(info.texture.format) == vk::blockSize(casted->texture.format);
                const bool extents_match = (src_w == dst_w) && (src_h == dst_h);
                const bool bit_copy = preserve_bits_on_equal_size_cast && is_reinterpretation && size_compatible && extents_match;

                const bool cast_use_raw = bit_copy && info.raw_image && !info.content_is_blended
                    && vk::blockSize(info.raw_image->format) == vk::blockSize(casted->texture.format);

                vkutil::Image &cast_src = cast_use_raw ? *info.raw_image : info.texture;
                {
                    vkutil::sync::Batch batch;
                    cast_src.use_in_place(batch, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferRead);
                    batch.flush(cmd_buffer);
                }
                bool changed = true;
                if (extents_match && up_to_date_around && casted->source_raw == cast_use_raw) {
                    const vkutil::sync::IRect &dirty = casted->source_dirty;
                    vk::Offset3D &s0 = blit.srcOffsets[0], &s1 = blit.srcOffsets[1];
                    const vk::Offset3D origin = s0;
                    s0 = vk::Offset3D{ std::max(s0.x, dirty.x0), std::max(s0.y, dirty.y0), 0 };
                    s1 = vk::Offset3D{ std::min(s1.x, dirty.x1), std::min(s1.y, dirty.y1), 1 };
                    blit.dstOffsets = std::array<vk::Offset3D, 2>{ vk::Offset3D{ s0.x - origin.x, s0.y - origin.y, 0 }, vk::Offset3D{ s1.x - origin.x, s1.y - origin.y, 1 } };
                    changed = !dirty.empty() && s1.x > s0.x && s1.y > s0.y;
                }
                // (with levels below it the first one is not the whole picture)
                if (in_order && extents_match && casted->mip_levels == 1) {
                    casted->source_id = cast_src.sync.content_id;
                    casted->source_raw = cast_use_raw;
                    casted->source_dirty = {};
                }

                if (!changed) {
                    // nothing was drawn into this part of the surface
                } else if (bit_copy) {
                    const vk::Offset3D &s0 = blit.srcOffsets[0], &s1 = blit.srcOffsets[1];
                    const vk::ImageCopy copy{
                        .srcSubresource = vkutil::color_subresource_layer,
                        .srcOffset = s0,
                        .dstSubresource = vkutil::color_subresource_layer,
                        .dstOffset = blit.dstOffsets[0],
                        .extent = vk::Extent3D{ static_cast<uint32_t>(s1.x - s0.x), static_cast<uint32_t>(s1.y - s0.y), 1 }
                    };
                    copy_bits(cmd_buffer, cast_src, vk::ImageLayout::eGeneral, casted->texture, { &copy, 1 }, &casted->transition_buffer);
                    LOG_INFO_ONCE("Reinterpreting a surface as a different format of the same size: copying the "
                                  "raw bytes from the {} image (raw_image={}, content_is_blended={})",
                        cast_use_raw ? "RAW" : "float", static_cast<bool>(info.raw_image), info.content_is_blended);
                } else {
                    // Filtering between texels of packed data blends unrelated bit patterns, so a cast that
                    // has to rescale at least picks whole texels.
                    const vk::Filter filter = is_reinterpretation ? vk::Filter::eNearest : vk::Filter::eLinear;
                    if (is_reinterpretation)
                        LOG_WARN_ONCE("Reinterpreting a surface as a different format while rescaling it "
                                      "({}x{} -> {}x{}); the bytes cannot be preserved through the resize",
                            src_w, src_h, dst_w, dst_h);
                    blit_or_copy(cmd_buffer, info.texture.image, info.texture.format, vk::Extent2D{ info.texture.width, info.texture.height }, vk::ImageLayout::eGeneral, casted->texture.image,
                        casted->texture.format, vk::ImageLayout::eTransferDstOptimal, blit, filter, "surface cast");
                }
            } else {
                LOG_INFO_ONCE("Game is doing typeless copies");

                const uint32_t ratio = bytes_per_pixel_in_store / bytes_per_pixel_requested;

                const uint32_t native_byte_offset = data_delta % stride_bytes;
                const uint32_t sub_texel_byte = native_byte_offset % bytes_per_pixel_in_store;

                if (split_words) {
                    ensure_reinterpret_pipeline();

                    const uint32_t half_index = sub_texel_byte / bytes_per_pixel_requested;

                    if (!casted->reinterpret_direct)
                        casted->reinterpret_scratch.transition_to_discard(cmd_buffer, vkutil::ImageLayout::StorageImage);
                    else if (!casted->reinterpret_view) {
                        vk::ImageViewCreateInfo reinterpret_view_info{
                            .image = casted->texture.image,
                            .viewType = vk::ImageViewType::e2D,
                            .format = vk::Format::eR32Uint,
                            .components = {},
                            .subresourceRange = vkutil::color_subresource_range
                        };
                        casted->reinterpret_view = state.device.createImageView(reinterpret_view_info);
                    }

                    // Read the 64-bit store as raw 32-bit word pairs through an R32G32_UINT
                    const bool want_raw_src = info.raw_image && !info.content_is_blended;
                    const vk::Image reinterpret_src = want_raw_src ? info.raw_image->image : info.texture.image;
                    if (info.reinterpret_store_view && info.reinterpret_view_is_raw != want_raw_src) {
                        state.frame().destroy_queue.add(info.reinterpret_store_view);
                        info.reinterpret_store_view = nullptr;
                    }
                    if (!info.reinterpret_store_view) {
                        vk::ImageViewCreateInfo store_view_info{
                            .image = reinterpret_src,
                            .viewType = vk::ImageViewType::e2D,
                            .format = vk::Format::eR32G32Uint,
                            .components = {},
                            .subresourceRange = vkutil::color_subresource_range
                        };
                        info.reinterpret_store_view = state.device.createImageView(store_view_info);
                        info.reinterpret_view_is_raw = want_raw_src;
                    }

                    // Make the freshly-rendered store visible to the compute read.
                    {
                        vkutil::Image &store_src = want_raw_src ? *info.raw_image : info.texture;
                        vkutil::sync::Batch batch;
                        store_src.use_in_place(batch, vkutil::sync::S::eComputeShader, vkutil::sync::A::eShaderRead);
                        batch.flush(cmd_buffer);
                    }

                    vk::DescriptorSet dset = reinterpret_desc_sets[reinterpret_desc_idx];
                    reinterpret_desc_idx = (reinterpret_desc_idx + 1) % static_cast<uint32_t>(reinterpret_desc_sets.size());

                    vk::DescriptorImageInfo store_ii{ reinterpret_sampler, info.reinterpret_store_view, vk::ImageLayout::eGeneral };
                    vk::DescriptorImageInfo cast_ii{ nullptr, casted->reinterpret_direct ? casted->reinterpret_view : casted->reinterpret_scratch.view, vk::ImageLayout::eGeneral };
                    std::array<vk::WriteDescriptorSet, 2> writes;
                    writes[0] = vk::WriteDescriptorSet{ .dstSet = dset, .dstBinding = 0, .dstArrayElement = 0, .descriptorType = vk::DescriptorType::eCombinedImageSampler };
                    writes[0].setImageInfo(store_ii);
                    writes[1] = vk::WriteDescriptorSet{ .dstSet = dset, .dstBinding = 1, .dstArrayElement = 0, .descriptorType = vk::DescriptorType::eStorageImage };
                    writes[1].setImageInfo(cast_ii);
                    state.device.updateDescriptorSets(writes, {});

                    const WordSplit pc{
                        .out_width = width,
                        .out_height = height,
                        .store_width = info.texture.width,
                        .store_height = info.texture.height,
                        .ratio = ratio,
                        .half_index = half_index,
                        .order = state.res_multiplier == 1.0f ? WordOrder::AsInMemory
                            : (!info.has_phase_view && width == ratio * info.texture.width) ? WordOrder::Pairs : WordOrder::OneHalf,
                        .store_pitch = stride_bytes / bytes_per_pixel_in_store
                    };
                    cmd_buffer.bindPipeline(vk::PipelineBindPoint::eCompute, reinterpret_pipeline);
                    cmd_buffer.bindDescriptorSets(vk::PipelineBindPoint::eCompute, reinterpret_pipeline_layout, 0, dset, {});
                    cmd_buffer.pushConstants(reinterpret_pipeline_layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(pc), &pc);
                    // 2D dispatch keeps the per-axis workgroup count well under the limit at high multipliers.
                    cmd_buffer.dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);
                    if (!casted->reinterpret_direct) {
                        // the words are the casted texels' bytes: a copy between the size-compatible formats moves them unchanged
                        casted->reinterpret_scratch.transition_to(cmd_buffer, vkutil::ImageLayout::TransferSrc);
                        const vk::ImageCopy scratch_copy{
                            .srcSubresource = vkutil::color_subresource_layer,
                            .srcOffset = { 0, 0, 0 },
                            .dstSubresource = vkutil::color_subresource_layer,
                            .dstOffset = { 0, 0, 0 },
                            .extent = { casted->texture.width, casted->texture.height, 1 }
                        };
                        copy_bits(cmd_buffer, casted->reinterpret_scratch, vk::ImageLayout::eTransferSrcOptimal, casted->texture, { &scratch_copy, 1 }, &casted->transition_buffer);
                    }
                } else {
                    // Direct byte reinterpret (cropped / partial reads)
                    const uint32_t src_pixel_stride = static_cast<uint32_t>((info.stride_bytes / bytes_per_pixel_in_store) * state.res_multiplier);
                    const uint32_t scaled_store_col = static_cast<uint32_t>((native_byte_offset / bytes_per_pixel_in_store) * state.res_multiplier);
                    const uint32_t src_byte_offset = scaled_store_col * bytes_per_pixel_in_store + sub_texel_byte;
                    // The staging buffer holds the store's rows as bytes (row pitch = the surface's stride, which is the texture's: the
                    // surface was matched by stride_bytes); the casted image reads them back with its own texel size, so its row pitch in
                    // casted texels is row_bytes / bytes_per_pixel_requested - for a narrowing AND a widening cast (the widening one used
                    // 0, i.e. tightly packed rows, and read past the buffer end: VUID-vkCmdCopyBufferToImage-pRegions-00171, Uncharted).
                    // Texture row r, byte b is then buffer byte pad + src_byte_offset + r * row_bytes + b = store row
                    // start_sourced_line + r, byte native_byte_offset + b: the guest bytes at the texture address.
                    const uint32_t row_bytes = src_pixel_stride * bytes_per_pixel_in_store;
                    if (row_bytes % bytes_per_pixel_requested != 0 || row_bytes / bytes_per_pixel_requested < width)
                        LOG_WARN_ONCE("Byte reinterpret of a surface: a row of {} bytes is not a whole number of {} byte texels "
                                      "or shorter than the {} texel wide texture; the rows do not line up",
                            row_bytes, bytes_per_pixel_requested, width);
                    const uint32_t dst_pixel_stride = std::max(row_bytes / bytes_per_pixel_requested, width);
                    // The buffer->image offset must be a multiple of the casted texel size (VUID-vkCmdCopyBufferToImage-dstImage-07975):
                    // shift where the image->buffer copy lands instead (that offset only needs the store's texel size).
                    const uint32_t misalign = src_byte_offset % bytes_per_pixel_requested;
                    const uint32_t pad = misalign ? bytes_per_pixel_requested - misalign : 0;
                    const bool offset_ok = pad % bytes_per_pixel_in_store == 0;
                    if (!offset_ok)
                        LOG_WARN_ONCE("Byte reinterpret of a surface at byte {} of a {} byte texel cannot be expressed as an aligned "
                                      "{} byte texel copy: the cast is not filled",
                            sub_texel_byte, bytes_per_pixel_in_store, bytes_per_pixel_requested);
                    // the texture's last byte, relative to the first staged row; the store rows it covers (one more than height when the
                    // texture starts inside a row and runs into the next one), clamped to the surface
                    const vk::DeviceSize read_end = static_cast<vk::DeviceSize>(src_byte_offset)
                        + static_cast<vk::DeviceSize>(height - 1) * dst_pixel_stride * bytes_per_pixel_requested
                        + static_cast<vk::DeviceSize>(width) * bytes_per_pixel_requested;
                    const uint32_t rows_in_surface = info.height > start_sourced_line ? info.height - start_sourced_line : 0;
                    const uint32_t copy_rows = static_cast<uint32_t>(std::min<vk::DeviceSize>(rows_in_surface, (read_end + row_bytes - 1) / row_bytes));
                    const vk::DeviceSize write_end = copy_rows
                        ? static_cast<vk::DeviceSize>(copy_rows - 1) * row_bytes + static_cast<vk::DeviceSize>(info.width) * bytes_per_pixel_in_store
                        : 0;
                    const vk::DeviceSize buffer_size = pad + std::max(read_end, write_end);

                    if (!casted->transition_buffer.buffer || casted->transition_buffer.size < buffer_size) {
                        state.frame().destroy_queue.add_buffer(casted->transition_buffer);
                        casted->transition_buffer = vkutil::Buffer(buffer_size);
                        casted->transition_buffer.init_buffer(vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eTransferSrc);
                    }

                    vk::BufferImageCopy copy_image_buffer{
                        .bufferOffset = pad,
                        .bufferRowLength = src_pixel_stride,
                        .bufferImageHeight = 0,
                        .imageSubresource = vkutil::color_subresource_layer,
                        .imageOffset = { 0, static_cast<int32_t>(start_sourced_line), 0 },
                        .imageExtent = { info.width, copy_rows, 1 }
                    };
                    const bool byte_use_raw = info.raw_image && !info.content_is_blended;
                    const vk::Image byte_src = byte_use_raw ? info.raw_image->image : info.texture.image;
                    {
                        vkutil::Image &byte_src_img = byte_use_raw ? *info.raw_image : info.texture;
                        vkutil::sync::Batch batch;
                        byte_src_img.use_in_place(batch, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferRead);
                        // the staging buffer is written by the copy below and read by the buffer->image copy after it
                        casted->transition_buffer.use(batch, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferWrite);
                        batch.flush(cmd_buffer);
                    }
                    if (offset_ok && copy_rows)
                        cmd_buffer.copyImageToBuffer(byte_src, vk::ImageLayout::eGeneral, casted->transition_buffer.buffer, copy_image_buffer);
                    {
                        vkutil::sync::Batch batch;
                        casted->transition_buffer.use(batch, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferRead);
                        batch.flush(cmd_buffer);
                    }

                    copy_image_buffer
                        .setBufferOffset(src_byte_offset + pad)
                        .setBufferRowLength(dst_pixel_stride)
                        .setImageOffset({ 0, 0, 0 })
                        .setImageExtent({ width, height, 1 });
                    if (offset_ok && copy_rows)
                        cmd_buffer.copyBufferToImage(casted->transition_buffer.buffer, casted->texture.image, vk::ImageLayout::eTransferDstOptimal, copy_image_buffer);
                }
            }
            if (casted->mip_levels > 1)
                halve_mip_levels(cmd_buffer, casted->texture);
            casted->texture.transition_to(cmd_buffer, vkutil::ImageLayout::SampledImage);
        };

        pending_casts.push_back({ casted->texture.view, casted->alt_gamma_view, &info, std::move(record_cast), read, casted_index });

        const bool base_is_srgb = casted->texture.format == vk::Format::eR8G8B8A8Srgb;
        const bool use_alt_view = casted->alt_gamma_view && (is_srgb != base_is_srgb);
        return TextureLookupResult{
            use_alt_view ? casted->alt_gamma_view : casted->texture.view,
            vkutil::ImageLayout::SampledImage,
            use_alt_view ? (base_is_srgb ? vk::Format::eR8G8B8A8Unorm : vk::Format::eR8G8B8A8Srgb) : casted->texture.format,
            is_typeless_cast && !info.has_phase_view,
            cast_phase_hi,
            raw_bits_cast
        };
    } else {
        // the renderpass external dependencies should take care of the barrier (the tracker verifies that and counts a miss)
        observe_sampled_color(info.texture);
        if (swizzle == info.swizzle && vk_format == info.texture.format)
            // we can use the same texture view
            return TextureLookupResult{
                info.texture.view,
                info.texture.layout,
                info.texture.format
            };

        return TextureLookupResult{
            surface_view(info, vk_format, vkutil::color_to_texture_swizzle(info.swizzle, swizzle)),
            vkutil::ImageLayout::ColorAttachmentReadWrite,
            vk_format
        };
    }
}

bool VKSurfaceCache::begin_ds_scene_depth_check(const SceGxmDepthStencilSurface &depth_stencil, bool this_scene_stores, Address scene_color_addr) {
    DepthStencilSurfaceCacheInfo *cached_info = nullptr;
    if (depth_stencil.depth_data) {
        auto it = depth_address_lookup.find(depth_stencil.depth_data.address());
        if (it != depth_address_lookup.end())
            cached_info = it->second;
    } else if (depth_stencil.stencil_data) {
        auto it = stencil_address_lookup.find(depth_stencil.stencil_data.address());
        if (it != stencil_address_lookup.end())
            cached_info = it->second;
    }

    pending_ds_scene = cached_info;
    pending_ds_scene_stores = cached_info != nullptr && this_scene_stores;

    if (cached_info == nullptr)
        // surface not created yet: it will be created cleared, loading that is fine
        return true;

    const bool is_continuation = cached_info->last_scene_color_addr == scene_color_addr;
    cached_info->last_scene_color_addr = scene_color_addr;

    return cached_info->depth_content_stored || is_continuation;
}

bool VKSurfaceCache::try_transfer_depth_gpu(Address src_address, Address dst_address, uint32_t width, uint32_t height) {
    if (src_address == dst_address)
        return false;

    auto src_it = depth_address_lookup.find(src_address);
    auto dst_it = depth_address_lookup.find(dst_address);
    if (src_it == depth_address_lookup.end() || dst_it == depth_address_lookup.end())
        return false;
    if (color_address_lookup.contains(src_address) || color_address_lookup.contains(dst_address))
        return false;

    DepthStencilSurfaceCacheInfo *src_info = src_it->second;
    DepthStencilSurfaceCacheInfo *dst_info = dst_it->second;
    if (src_info == nullptr || dst_info == nullptr || src_info == dst_info)
        return false;
    if (!src_info->texture.image || !dst_info->texture.image)
        return false;
    // an image copy needs identical formats (surfaces of different GXM formats get different host formats)
    if (src_info->texture.format != dst_info->texture.format)
        return false;

    const uint32_t scaled_width = static_cast<uint32_t>(width * state.res_multiplier);
    const uint32_t scaled_height = static_cast<uint32_t>(height * state.res_multiplier);
    const uint32_t copy_width = std::min({ scaled_width, src_info->texture.width, dst_info->texture.width });
    const uint32_t copy_height = std::min({ scaled_height, src_info->texture.height, dst_info->texture.height });
    if (copy_width == 0 || copy_height == 0)
        return false;

    const auto record_copy = [&](vk::CommandBuffer cmd) {
        src_info->texture.transition_to(cmd, vkutil::ImageLayout::TransferSrc, vkutil::ds_subresource_range);
        dst_info->texture.transition_to_discard(cmd, vkutil::ImageLayout::TransferDst, vkutil::ds_subresource_range);

        vk::ImageSubresourceLayers layers = vkutil::color_subresource_layer;
        layers.aspectMask = dsmodel::host_aspects(src_info->texture.format);
        vk::ImageCopy image_copy{
            .srcSubresource = layers,
            .srcOffset = { 0, 0, 0 },
            .dstSubresource = layers,
            .dstOffset = { 0, 0, 0 },
            .extent = { copy_width, copy_height, 1U }
        };
        cmd.copyImage(src_info->texture.image, vk::ImageLayout::eTransferSrcOptimal, dst_info->texture.image, vk::ImageLayout::eTransferDstOptimal, image_copy);

        src_info->texture.transition_to(cmd, vkutil::ImageLayout::DepthStencilReadOnly, vkutil::ds_subresource_range);
        dst_info->texture.transition_to(cmd, vkutil::ImageLayout::DepthStencilReadOnly, vkutil::ds_subresource_range);
    };

    // The copy is recorded into the scene command stream, in order with the draws that wrote the depth and the scenes that read the destination
    // (a separate submission cannot be ordered against a scene that is still being recorded). Between two scenes a recording is opened for it:
    // it is submitted with the next scene. Without a render target there is nothing to order against: the CPU transfer path runs.
    VKContext *recording_context = reinterpret_cast<VKContext *>(state.context);
    if (!recording_context || !recording_context->render_target)
        return false;
    if (!recording_context->is_recording)
        recording_context->start_recording();
#if ECV_LAB_PROF
    if (recording_context->in_renderpass)
        ecv::oracle::prof::pass_reason(ecv::oracle::prof::PR_TRANSFER);
#endif
    if (recording_context->in_renderpass)
        recording_context->stop_render_pass();
    recording_context->holds_between_scenes_work = recording_context->between_scenes;
    record_copy(recording_context->render_cmd);
    dst_info->depth_content_stored = true;
    LOG_INFO_ONCE("Depth transfer on the GPU: 0x{:08X} -> 0x{:08X} {}x{} (scaled {}x{})", src_address, dst_address, width, height, copy_width, copy_height);
    return true;
}

void VKSurfaceCache::resolve_ds_scene_end(bool scene_wrote_depth) {
    if (pending_ds_scene != nullptr && scene_wrote_depth)
        pending_ds_scene->depth_content_stored = pending_ds_scene_stores;
    pending_ds_scene = nullptr;
    pending_ds_scene_stores = false;
}

DepthStencilSurfaceCacheInfo *VKSurfaceCache::find_depth_stencil_entry(const SceGxmDepthStencilSurface &depth_stencil, uint32_t width, uint32_t height, bool &would_remake) const {
    would_remake = false;
    DepthStencilSurfaceCacheInfo *cached_info = nullptr;
    if (depth_stencil.depth_data) {
        auto it = depth_address_lookup.find(depth_stencil.depth_data.address());
        if (it != depth_address_lookup.end())
            cached_info = it->second;
    } else if (depth_stencil.stencil_data) {
        auto it = stencil_address_lookup.find(depth_stencil.stencil_data.address());
        if (it != stencil_address_lookup.end())
            cached_info = it->second;
    }
    if (cached_info == nullptr)
        return nullptr;

    // same test as retrieve_depth_stencil_for_framebuffer
    const SurfaceTiling tiling = (depth_stencil.get_type() == SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR) ? SurfaceTiling::Linear : SurfaceTiling::Tiled;
    would_remake = cached_info->texture.width < width || cached_info->texture.height < height
        || cached_info->stride_samples != depth_stencil.get_stride() || cached_info->tiling != tiling;
    return cached_info;
}

SurfaceRetrieveResult VKSurfaceCache::retrieve_depth_stencil_for_framebuffer(SceGxmDepthStencilSurface *depth_stencil, const uint32_t width, const uint32_t height) {
    // when writing we use the render target size which is already upscaled
    // MSAA: the depth buffer in memory is never downscaled, whatever the colour surface does
    const VKContext *const drawing = reinterpret_cast<VKContext *>(state.context);
    const DepthSamples samples = DepthSamples::of(target->multisample_mode, drawing && !drawing->record.color_surface.downscale);
    const int32_t memory_width = static_cast<int32_t>(samples.samples_across(static_cast<uint32_t>(width / state.res_multiplier)));
    const int32_t memory_height = static_cast<int32_t>(samples.samples_down(static_cast<uint32_t>(height / state.res_multiplier)));

    const SurfaceTiling tiling = (depth_stencil->get_type() == SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR) ? SurfaceTiling::Linear : SurfaceTiling::Tiled;

    const bool is_stencil_only = depth_stencil->depth_data.address() == 0;
    DepthStencilSurfaceCacheInfo *cached_info = nullptr;

    if (!is_stencil_only) {
        auto it = depth_address_lookup.find(depth_stencil->depth_data.address());
        if (it != depth_address_lookup.end())
            cached_info = it->second;
    } else {
        auto it = stencil_address_lookup.find(depth_stencil->stencil_data.address());
        if (it != stencil_address_lookup.end())
            cached_info = it->second;
    }

    if (cached_info != nullptr) {
        // this the most recently used depth-stencil surface
        ds_surface_queue.set_as_mru(cached_info);
        cached_info->last_used_frame = reinterpret_cast<VKContext *>(state.context)->frame_timestamp;
        cached_info->last_used_scene = reinterpret_cast<VKContext *>(state.context)->scene_timestamp;

        // the host format follows the GXM format of the surface (depth only, stencil only, D16, ... have different host images)
        const bool need_remake = cached_info->texture.width < width
            || cached_info->texture.height < height
            || cached_info->stride_samples != depth_stencil->get_stride()
            || cached_info->tiling != tiling
            || cached_info->texture.format != state.ds_format_for(dsmodel::ds_class(depth_stencil->get_format()));

        if (!need_remake) {
            // a quick save of an older build brings this size doubled twice
            if (target->multisample_mode != SCE_GXM_MULTISAMPLE_NONE && cached_info->texture.width == width && cached_info->texture.height == height
                && cached_info->memory_height != memory_height && cached_info->memory_height > 0) {
                cached_info->total_bytes = cached_info->total_bytes / cached_info->memory_height * memory_height;
                cached_info->memory_width = memory_width;
                cached_info->memory_height = memory_height;
                cached_info->multisample_mode = target->multisample_mode;
            }

            // MSAA passes rasterise at the sample rate, so a pass whose colour surface downscales
            // draws through a viewport half the size of the pass that filled the shared depth/stencil
            constexpr bool disable_ds_resample = false;

            VKContext *ctx = reinterpret_cast<VKContext *>(state.context);
            uint32_t sx = 1, sy = 1;
            if (!disable_ds_resample && !msaa_skip_ds_resample
                && target->multisample_mode != SCE_GXM_MULTISAMPLE_NONE && ctx && ctx->record.color_surface.downscale
                && !depth_stencil->force_store) {
                sy = 2;
                if (target->multisample_mode == SCE_GXM_MULTISAMPLE_4X)
                    sx = 2;
            }
            vkutil::Image &full = cached_info->texture;
            const uint32_t src_w = width * sx;
            const uint32_t src_h = height * sy;
            const vk::FormatFeatureFlags blit_feats = vk::FormatFeatureFlagBits::eBlitSrc | vk::FormatFeatureFlagBits::eBlitDst;
            if ((sx > 1 || sy > 1) && full.image && full.width >= src_w && full.height >= src_h
                && (state.physical_device.getFormatProperties(full.format).optimalTilingFeatures & blit_feats) == blit_feats) {
                if (!cached_info->sample_rate_copy || cached_info->sample_rate_copy->width != width || cached_info->sample_rate_copy->height != height) {
                    if (cached_info->sample_rate_copy) {
                        destroy_framebuffers(cached_info->sample_rate_copy->view);
                        state.frame().destroy_queue.add_image(*cached_info->sample_rate_copy);
                        cached_info->sample_rate_copy.reset();
                    }
                    cached_info->sample_rate_copy = std::make_unique<vkutil::Image>(width, height, full.format);
                    cached_info->sample_rate_copy->init_image(vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eSampled);
                }
                vkutil::Image &resampled = *cached_info->sample_rate_copy;
                vk::CommandBuffer cmd_buffer = reinterpret_cast<VKContext *>(state.context)->prerender_cmd;
                full.transition_to(cmd_buffer, vkutil::ImageLayout::TransferSrc, vkutil::ds_subresource_range);
                resampled.transition_to_discard(cmd_buffer, vkutil::ImageLayout::TransferDst, vkutil::ds_subresource_range);
                const std::array<vk::Offset3D, 2> src_bounds{ vk::Offset3D{ 0, 0, 0 }, vk::Offset3D{ static_cast<int32_t>(src_w - (sx - 1)), static_cast<int32_t>(src_h - (sy - 1)), 1 } };
                const std::array<vk::Offset3D, 2> dst_bounds{ vk::Offset3D{ 0, 0, 0 }, vk::Offset3D{ static_cast<int32_t>(width), static_cast<int32_t>(height), 1 } };
                const auto region_for = [&](vk::ImageAspectFlagBits aspect) {
                    const vk::ImageSubresourceLayers layers{ aspect, 0, 0, 1 };
                    return vk::ImageBlit{
                        .srcSubresource = layers,
                        .srcOffsets = src_bounds,
                        .dstSubresource = layers,
                        .dstOffsets = dst_bounds
                    };
                };
                // only the aspects the host format has (a depth-only or stencil-only surface has one)
                std::vector<vk::ImageBlit> blit_regions;
                if (dsmodel::host_has_depth(full.format))
                    blit_regions.push_back(region_for(vk::ImageAspectFlagBits::eDepth));
                if (dsmodel::host_has_stencil(full.format))
                    blit_regions.push_back(region_for(vk::ImageAspectFlagBits::eStencil));
                cmd_buffer.blitImage(full.image, vk::ImageLayout::eTransferSrcOptimal, resampled.image, vk::ImageLayout::eTransferDstOptimal, blit_regions, vk::Filter::eNearest);
                full.transition_to(cmd_buffer, vkutil::ImageLayout::DepthStencilReadOnly, vkutil::ds_subresource_range);
                resampled.transition_to(cmd_buffer, vkutil::ImageLayout::DepthStencilReadOnly, vkutil::ds_subresource_range);
                LOG_INFO_ONCE("Depth/stencil resampled to the MSAA sample rate for a downscaling pass: "
                              "{}x{} region of {}x{} -> {}x{}",
                    src_w, src_h, full.width, full.height, width, height);
                return { resampled.view, &resampled };
            }

            return {
                cached_info->texture.view,
                &cached_info->texture
            };
        }
    } else {
        // retrieve a new depth stencil (B130: a free slot, else the oldest one the recording scene does not use)
        cached_info = &claim_depth_slot();
    }

    ++changes;
    // erase it if it was used previously
    if (cached_info->surface.depth_data)
        depth_address_lookup.erase(cached_info->surface.depth_data.address());
    if (cached_info->surface.stencil_data)
        stencil_address_lookup.erase(cached_info->surface.stencil_data.address());
    if (cached_info->texture.image)
        destroy_surface(*cached_info);

    // update the lookup info
    ds_surface_queue.set_as_mru(cached_info);
    cached_info->last_used_frame = reinterpret_cast<VKContext *>(state.context)->frame_timestamp;
    cached_info->last_used_scene = reinterpret_cast<VKContext *>(state.context)->scene_timestamp;
    if (depth_stencil->depth_data)
        depth_address_lookup[depth_stencil->depth_data.address()] = cached_info;
    if (depth_stencil->stencil_data)
        stencil_address_lookup[depth_stencil->stencil_data.address()] = cached_info;

    cached_info->surface = *depth_stencil;
    cached_info->memory_width = memory_width;
    cached_info->memory_height = memory_height;
    cached_info->multisample_mode = target->multisample_mode;
    cached_info->stride_samples = depth_stencil->get_stride();
    cached_info->tiling = tiling;

    uint32_t bytes_per_sample;
    switch (depth_stencil->get_format()) {
    case SCE_GXM_DEPTH_STENCIL_FORMAT_S8:
        bytes_per_sample = 1;
        break;
    case SCE_GXM_DEPTH_STENCIL_FORMAT_D16:
        bytes_per_sample = 2;
        break;
    default:
        bytes_per_sample = 4;
        break;
    }
    cached_info->total_bytes = bytes_per_sample * depth_stencil->get_stride() * memory_height;

    vkutil::Image &image = cached_info->texture;

    // use prerender cmd in case we read from the depth buffer (although I really doubt this could happen)
    VKContext *context = reinterpret_cast<VKContext *>(state.context);
    vk::CommandBuffer cmd_buffer = context->prerender_cmd;

    const vk::Format format = state.ds_format_for(dsmodel::ds_class(depth_stencil->get_format()));
    if (auto parked = parked_depths.take(width, height, format, context->scene_timestamp, context->frame_timestamp, [&](vkutil::Image &old) { retire_parked_depth(old); })) {
        image = std::move(*parked);
    } else {
        image.width = width;
        image.height = height;
        image.format = format;
        image.layout = vkutil::ImageLayout::Undefined;
        image.init_image(vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eSampled);
    }

    image.transition_to_discard(cmd_buffer, vkutil::ImageLayout::TransferDst, vkutil::ds_subresource_range);
    vk::ClearDepthStencilValue clear_value{
        .depth = 1.0,
        .stencil = 0
    };
    vk::ImageSubresourceRange clear_range = vkutil::ds_subresource_range;
    clear_range.aspectMask = dsmodel::host_aspects(image.format);
    cmd_buffer.clearDepthStencilImage(image.image, vk::ImageLayout::eTransferDstOptimal, clear_value, clear_range);
    image.transition_to(cmd_buffer, vkutil::ImageLayout::DepthStencilReadOnly, vkutil::ds_subresource_range);
    image.sync.content = vkutil::sync::Content::Cleared;
    image.sync.cleared_to = { { 0, 0, 0, 0 }, 1.0f, 0 };
    image.sync.dirty = {};
    image.sync.store_dropped = false;

    return {
        image.view,
        &image
    };
}

std::optional<TextureLookupResult> VKSurfaceCache::retrieve_depth_stencil_as_texture(const SceGxmTexture &texture) {
    SceGxmTextureBaseFormat base_format = gxm::get_base_format(gxm::get_format(texture));
    bool can_be_depth = false;
    bool can_be_stencil = false;

    uint32_t bytes_per_sample = 4;
    switch (base_format) {
        // 8bit stencil
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_S8:
        bytes_per_sample = 1;
        can_be_stencil = true;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U16:
        bytes_per_sample = 2;
        [[fallthrough]];
    case SCE_GXM_TEXTURE_BASE_FORMAT_X8U24:
    case SCE_GXM_TEXTURE_BASE_FORMAT_F32:
    case SCE_GXM_TEXTURE_BASE_FORMAT_F32M:
        can_be_depth = true;
        break;
    default:
        break;
    }
    int32_t memory_width = gxm::get_width(texture);
    int32_t memory_height = gxm::get_height(texture);

    SurfaceTiling tiling;
    uint32_t stride_samples;

    switch (texture.texture_type()) {
    case SCE_GXM_TEXTURE_LINEAR:
        tiling = SurfaceTiling::Linear;
        stride_samples = align(memory_width, 8);
        break;
    case SCE_GXM_TEXTURE_LINEAR_STRIDED:
        tiling = SurfaceTiling::Linear;
        stride_samples = (gxm::get_stride_in_bytes(texture) * 8) / gxm::bits_per_pixel(base_format);
        break;
    case SCE_GXM_TEXTURE_TILED:
        tiling = SurfaceTiling::Tiled;
        stride_samples = align(memory_width, 32);
        break;
    default:
        // a depth/stencil is never swizzled
        return std::nullopt;
    }

    if (stride_samples % 32 != 0)
        // a depth/stencil always has a stride which is a multiple of the tile size
        return std::nullopt;

    // take upscaling into account
    uint32_t width = static_cast<uint32_t>(memory_width * state.res_multiplier);
    uint32_t height = static_cast<uint32_t>(memory_height * state.res_multiplier);
    uint32_t total_bytes = bytes_per_sample * stride_samples * memory_height;

    const uint32_t address = texture.data_addr << 2;
    uint32_t surface_address = 0;
    DepthStencilSurfaceCacheInfo *found_info = nullptr;

    auto surface_rows_allocated = [](const DepthStencilSurfaceCacheInfo *info) -> uint32_t {
        if (info->memory_height <= 0)
            return 0;
        const uint32_t rows = static_cast<uint32_t>(info->memory_height);
        return (info->tiling == SurfaceTiling::Tiled) ? align(rows, 32u) : rows;
    };

    if (can_be_depth) {
        // get the first depth surface with an address lower or equal to address
        auto it = depth_address_lookup.upper_bound(address);
        if (it != depth_address_lookup.begin()) {
            --it;

            uint32_t surface_bytes = it->second->total_bytes;
            if (it->second->memory_height > 0)
                surface_bytes = (surface_bytes / static_cast<uint32_t>(it->second->memory_height)) * surface_rows_allocated(it->second);

            // the texture must be contained entirely in the depth surface
            if (address + total_bytes <= it->first + surface_bytes) {
                surface_address = it->first;
                found_info = it->second;
            }
        }
    }
    if (!found_info && can_be_stencil) {
        // get the first stencil surface with an address lower or equal to address
        auto it = stencil_address_lookup.upper_bound(address);
        if (it != stencil_address_lookup.begin()) {
            --it;

            // note: we don't support sampling the stencil from a D24S8 depth-stencil
            // so we can assume any stencil uses only 1 byte per sample
            uint32_t surface_bytes = it->second->stride_samples * surface_rows_allocated(it->second) * 1;

            // the texture must be contained entirely in the stencil surface
            if (address + total_bytes <= it->first + surface_bytes) {
                surface_address = it->first;
                found_info = it->second;
            }
        }
    }

    if (found_info == nullptr)
        return std::nullopt;

    DepthStencilSurfaceCacheInfo &cached_info = *found_info;
    if (tiling != cached_info.tiling || stride_samples != cached_info.stride_samples)
        return std::nullopt;

    // we sample from it, set the surface as most recently used
    ds_surface_queue.set_as_mru(found_info);
    found_info->last_used_frame = reinterpret_cast<VKContext *>(state.context)->frame_timestamp;
    found_info->last_used_scene = reinterpret_cast<VKContext *>(state.context)->scene_timestamp;

    // depth sampled as a texture by this scene's draws (Killzone depth of field): verify the pass dependencies cover it
    observe_sampled_depth(cached_info.texture);

    // take MSAA into account
    const DepthSamples samples = DepthSamples::of_picture(cached_info.multisample_mode, cached_info.texture.height,
        static_cast<uint32_t>(cached_info.memory_height * state.res_multiplier));
    width = samples.pixels_across(width);
    height = samples.pixels_down(height);

    const bool is_stencil = can_be_stencil;

    const uint32_t delta_samples = (address - surface_address) / bytes_per_sample;
    uint32_t delta_col_samples = delta_samples % stride_samples;
    uint32_t delta_row_samples = delta_samples / stride_samples;

    vk::ImageView ds_attachment = reinterpret_cast<VKContext *>(state.context)->current_ds_view;
    const bool reading_ds_attachment = cached_info.texture.view == ds_attachment;
    const bool same_dimension = memory_width == cached_info.memory_width
        && memory_height == cached_info.memory_height
        && delta_col_samples == 0
        && delta_row_samples == 0;

    bool oracle_force_ds_copy = false;
#if ECV_ORACLE
    oracle_force_ds_copy = ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_DS_COPY);
#endif
    if (!reading_ds_attachment && !oracle_force_ds_copy && same_dimension) {
        // we can just sample from the surface itself

        // we must create a new read-only view if it is not already present
        vk::ImageView &img_view = is_stencil ? cached_info.stencil_view : cached_info.depth_view;
        if (!img_view) {
            vk::ImageSubresourceRange range = vkutil::ds_subresource_range;
            range.aspectMask = is_stencil ? vk::ImageAspectFlagBits::eStencil : vk::ImageAspectFlagBits::eDepth;
            vk::ImageViewCreateInfo view_info{
                .image = cached_info.texture.image,
                .viewType = vk::ImageViewType::e2D,
                .format = cached_info.texture.format,
                .components = {},
                .subresourceRange = range
            };
            img_view = state.device.createImageView(view_info);
        }

        return TextureLookupResult{
            img_view,
            vkutil::ImageLayout::DepthStencilReadOnly,
            cached_info.texture.format
        };
    }

    // The depth a macroblock-sync scene has drawn so far: the copy below runs ahead of the open pass
    if (VKContext *const running = static_cast<VKContext *>(state.context); reading_ds_attachment && running->scene_wrote_depth
        && running->render_target && running->render_target->has_macroblock_sync)
        running->finish_drawn_macroblocks();

    const uint64_t scene_timestamp = reinterpret_cast<VKContext *>(state.context)->scene_timestamp;

    int read_surface_idx = -1;
    for (int i = 0; i < cached_info.read_surfaces.size(); i++) {
        auto &read_surface = cached_info.read_surfaces[i];
        if (read_surface.depth_view.width == width
            && read_surface.depth_view.height == height
            && read_surface.depth_view.format == cached_info.texture.format
            && read_surface.delta_row == delta_row_samples
            && read_surface.delta_col == delta_col_samples) {
            read_surface_idx = i;
            break;
        }
    }

    if (read_surface_idx == -1) {
        // no compatible read surface found

        DepthSurfaceView read_only{
            .depth_view = vkutil::Image(width, height, cached_info.texture.format),
            .scene_timestamp = 0,
            .delta_col = delta_col_samples,
            .delta_row = delta_row_samples,
        };
        read_only.depth_view.init_image(vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst);
        // we want a texture view with only the depth or stencil aspect bit
        // TODO: not efficient
        state.device.destroy(read_only.depth_view.view);
        read_only.depth_view.view = nullptr;

        read_surface_idx = cached_info.read_surfaces.size();
        cached_info.read_surfaces.emplace_back(std::move(read_only));
    }

    DepthSurfaceView &read_only = cached_info.read_surfaces[read_surface_idx];
    vkutil::Image &img_view = is_stencil ? read_only.stencil_view : read_only.depth_view;

    if (!img_view.view) {
        vk::ImageSubresourceRange range = vkutil::ds_subresource_range;
        range.aspectMask = is_stencil ? vk::ImageAspectFlagBits::eStencil : vk::ImageAspectFlagBits::eDepth;
        vk::ImageViewCreateInfo view_info{
            .image = read_only.depth_view.image,
            .viewType = vk::ImageViewType::e2D,
            .format = read_only.depth_view.format,
            .components = {},
            .subresourceRange = range
        };
        img_view.view = state.device.createImageView(view_info);
        img_view.layout = vkutil::ImageLayout::SampledImage;
    }

    // copy the depth stencil only once per scene
    if (read_only.scene_timestamp == scene_timestamp)
        return TextureLookupResult{
            img_view.view,
            img_view.layout,
            img_view.format
        };

    read_only.scene_timestamp = scene_timestamp;

    // use prerender cmd as we can't copy an image or use pipeline barriers in a render pass
    VKContext *context = reinterpret_cast<VKContext *>(state.context);
    vk::CommandBuffer cmd_buffer = context->prerender_cmd;

    delta_row_samples = samples.pixels_down(static_cast<uint32_t>(delta_row_samples * state.res_multiplier));
    delta_col_samples = samples.pixels_across(static_cast<uint32_t>(delta_col_samples * state.res_multiplier));

    read_only.depth_view.transition_to_discard(cmd_buffer, vkutil::ImageLayout::TransferDst, vkutil::ds_subresource_range);

    cached_info.texture.transition_to(cmd_buffer, vkutil::ImageLayout::TransferSrc, vkutil::ds_subresource_range);
    vk::ImageSubresourceLayers layers = vkutil::color_subresource_layer;
    layers.aspectMask = dsmodel::host_aspects(cached_info.texture.format);
    vk::ImageCopy image_copy{
        .srcSubresource = layers,
        .srcOffset = { static_cast<int>(delta_col_samples), static_cast<int>(delta_row_samples), 0 },
        .dstSubresource = layers,
        .dstOffset = { 0, 0, 0 },
        .extent = { std::min(width, cached_info.texture.width - delta_col_samples), std::min(height, cached_info.texture.height - delta_row_samples), 1U }
    };
    cmd_buffer.copyImage(cached_info.texture.image, vk::ImageLayout::eTransferSrcOptimal, read_only.depth_view.image, vk::ImageLayout::eTransferDstOptimal, image_copy);

    // transition back
    cached_info.texture.transition_to(cmd_buffer, vkutil::ImageLayout::DepthStencilReadOnly, vkutil::ds_subresource_range);
    read_only.depth_view.transition_to(cmd_buffer, vkutil::ImageLayout::SampledImage, vkutil::ds_subresource_range);

    return TextureLookupResult{
        img_view.view,
        img_view.layout,
        img_view.format
    };
}

// A surface sampled while it is also an attachment of the running pass is a feedback loop (the game reads what it is drawing): that is
// ordered by the attachment access itself (rasterisation order / the in-pass self-dependency), not by a barrier, so it is not a hazard.
void VKSurfaceCache::observe_sampled_color(vkutil::Image &image) {
    if (!vkutil::sync::config().observe_samples)
        return;
    const VKContext *ctx = reinterpret_cast<VKContext *>(state.context);
    if (ctx && (&image == ctx->current_color_base_image || &image == ctx->current_color_raw_image)) {
        vkutil::sync::stats().feedback_reads++;
        return;
    }
    vkutil::sync::Batch::observe(image.sync, vkutil::sync::S::eFragmentShader, vkutil::sync::A::eShaderRead,
        image.sync.layout == vk::ImageLayout::eUndefined ? vk::ImageLayout::eGeneral : vk::ImageLayout::eGeneral);
}

void VKSurfaceCache::observe_sampled_depth(vkutil::Image &image) {
    if (!vkutil::sync::config().observe_samples)
        return;
    const VKContext *ctx = reinterpret_cast<VKContext *>(state.context);
    if (ctx && &image == ctx->current_ds_image) {
        vkutil::sync::stats().feedback_reads++;
        return;
    }
    vkutil::sync::Batch::observe(image.sync, vkutil::sync::S::eFragmentShader, vkutil::sync::A::eShaderRead,
        vk::ImageLayout::eDepthStencilReadOnlyOptimal);
}

static Framebuffer empty_framebuffer{};
Framebuffer &VKSurfaceCache::retrieve_framebuffer_handle(MemState &mem, SceGxmColorSurface *color, SceGxmDepthStencilSurface *depth_stencil,
    vk::RenderPass standard_render_pass, vk::RenderPass interlock_render_pass, vk::ImageView &color_view, vk::ImageView &ds_view) {
    if (!target) {
        LOG_ERROR("Unable to retrieve framebuffer with no active render target!");
        return empty_framebuffer;
    }

    if (!color && !depth_stencil)
        LOG_ERROR_ONCE("Depth stencil and color surface are both null!");

#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled() && color)
        ecv::oracle::gpu::rt_begin(color->data.address(), color->width, color->height, color->strideInPixels,
            static_cast<uint32_t>(color->colorFormat), static_cast<uint32_t>(color->surfaceType), depth_stencil ? depth_stencil->depth_data.address() : 0);
#endif
    // might get modified by retrieve_color_surface_for_framebuffer
    state.pipeline_cache.can_use_deferred_compilation = true;

    // First retrieve separately the color surface and ds surface
    SurfaceRetrieveResult color_result;
    SurfaceRetrieveResult ds_result;

    if (color) {
        color_result = retrieve_color_surface_for_framebuffer(mem, color);
    } else {
        color_result.view = target->color.view;
        color_result.base_image = &target->color;
    }

    if (depth_stencil) {
        ds_result = retrieve_depth_stencil_for_framebuffer(depth_stencil, target->width, target->height);
    } else {
        ds_result.view = target->depthstencil.view;
        ds_result.base_image = &target->depthstencil;
    }

    color_view = color_result.view;
    ds_view = ds_result.view;

    std::pair<vk::ImageView, vk::ImageView> key = { color_view, ds_view };
    auto it = framebuffer_array.find(key);

    if (it != framebuffer_array.end()) {
        // We already created a framebuffer for this pair. The images may live in another surface since then (take_parked_surface).
        it->second.base_image = color_result.base_image;
        it->second.raw_image = color_result.raw_image;
        it->second.ds_image = ds_result.base_image;
        return it->second;
    }

    // make the framebuffer as big as possible
    const uint32_t framebuffer_width = std::min(color_result.base_image->width, ds_result.base_image->width);
    const uint32_t framebuffer_height = std::min(color_result.base_image->height, ds_result.base_image->height);

    vk::FramebufferCreateInfo fb_info{
        .renderPass = standard_render_pass,
        .width = framebuffer_width,
        .height = framebuffer_height,
        .layers = 1
    };
    vk::ImageView attachments[] = { color_result.view, color_result.raw_image ? color_result.raw_image->view : ds_result.view, ds_result.view };
    std::shared_ptr<vkutil::Image> shell_snapshot;
    // (the dynamic rendering path has neither framebuffers nor the shell input-attachment snapshot: local read does the job)
    if (!state.use_dynamic_rendering && color && !color_result.raw_image
        && (state.use_copy_snapshot || (state.current_title_id == "SceShell" && color_result.base_image->format == vk::Format::eR8G8B8A8Unorm))) {
        // same format as the pass attachment it replaces (a gamma-corrected surface is rendered through an sRGB view of its UNORM image; the copy is bit-exact between the two)
        shell_snapshot = std::make_shared<vkutil::Image>(framebuffer_width, framebuffer_height, static_cast<VKContext *>(state.context)->current_color_format);
        LOG_INFO_ONCE("Fbfetch snapshot image: {} {}x{} (base image {})", vk::to_string(shell_snapshot->format), framebuffer_width, framebuffer_height, vk::to_string(color_result.base_image->format));
        shell_snapshot->init_image(vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eInputAttachment | vk::ImageUsageFlagBits::eColorAttachment);
        auto &context = *static_cast<VKContext *>(state.context);
        shell_snapshot->transition_to(context.prerender_cmd, vkutil::ImageLayout::StorageImage);
        attachments[2] = shell_snapshot->view;
    }
    fb_info.setAttachments(attachments);
    fb_info.attachmentCount = color_result.raw_image ? 3 : 2;
    if (shell_snapshot)
        fb_info.attachmentCount = 3;
    vk::Framebuffer fb_standard = nullptr;
    if (!state.use_dynamic_rendering)
        fb_standard = state.device.createFramebuffer(fb_info);

    vk::Framebuffer fb_interlock = nullptr;
    if (state.features.support_shader_interlock && !state.use_dynamic_rendering) {
        // we also need to create the framebuffer for shader interlock
        fb_info.renderPass = interlock_render_pass;
        fb_info.pAttachments = &attachments[2];
        fb_info.attachmentCount = 1;
        fb_interlock = state.device.createFramebuffer(fb_info);
    }

    auto &result = (framebuffer_array[key] = { fb_standard, fb_interlock, color_result.base_image, framebuffer_width, framebuffer_height, color_result.raw_image });
    result.ds_image = ds_result.base_image;
    result.shell_fetch_snapshot = std::move(shell_snapshot);
    return result;
}

std::map<Address, ColorSurfaceCacheInfo *>::iterator VKSurfaceCache::find_color_surface_containing(Address address, uint32_t size) {
    // the guard keeps small transfers on their existing exact-match path
    constexpr uint32_t min_surface_read_size = KiB(16);
    if (size < min_surface_read_size)
        return color_address_lookup.end();

    auto it = color_address_lookup.upper_bound(address);
    if (it == color_address_lookup.begin())
        return color_address_lookup.end();
    --it;

    const auto contains = [&](const std::map<Address, ColorSurfaceCacheInfo *>::iterator &i) {
        return address >= i->first
            && static_cast<uint64_t>(address) + size <= static_cast<uint64_t>(i->first) + i->second->total_bytes;
    };

    if (contains(it))
        return it;
    if (it == color_address_lookup.begin())
        return color_address_lookup.end();
    --it;
    return contains(it) ? it : color_address_lookup.end();
}

bool VKSurfaceCache::has_color_surface(const Address first, const Address end) const {
    for (const auto &[address, info] : color_address_lookup) {
        if (address >= end)
            break;
        if (info != nullptr && static_cast<uint64_t>(address) + info->total_bytes > first)
            return true;
    }
    return false;
}

void VKSurfaceCache::mark_guest_range_written(Address first, Address end) {
    drop_transfer_snapshots(first, end);
    for (auto &[address, info] : color_address_lookup) {
        if (address >= end)
            break;
        if (info->dirty && static_cast<uint64_t>(address) + info->total_bytes > first)
            *info->dirty = true;
    }
}

// An immediate write-back must execute after every scene recorded before it: the sync tracker derived its barriers (and the
// image layouts) in recording order. Scenes recorded but not submitted yet (stop_recording without submit) go into the same
// submit, ahead of it, instead of overtaking them on the queue (layout mismatches / WAW against the pending copies).
// Nothing of their own submit is lost: a stop_recording without submit only queues the ended command buffers. The scene fence
// (FenceWaitRequest, frame rendered_fences), the timeline value and the texture retirement belong to the scene's final submit,
// which comes later in submission order on the same queue and therefore still covers these command buffers.
// The sync tracker derives the immediate sync's barriers from everything recorded so far, including the scene's open command
// buffers; submitted on its own, the sync would run ahead of them. End the open segment first (its command buffers join the
// pending ones that submit_after_pending puts ahead of the sync) and continue the scene in a new segment, as a macroblock change
// does (the render pass restarts with its loads on the next draw).
void VKSurfaceCache::end_open_segment(VKContext &context) {
    if (!context.is_recording)
        return;
    SceGxmNotification empty_notification{};
    context.stop_recording(empty_notification, empty_notification, false);
    context.start_recording();
    context.scene_timestamp++;
}

void VKSurfaceCache::submit_after_pending(VKContext &context, vk::CommandBuffer surface_cmd, vk::Fence fence) {
    std::vector<vk::CommandBuffer> cmds = std::move(context.cmdbuffers_to_submit);
    context.cmdbuffers_to_submit.clear();
    cmds.push_back(surface_cmd);
    vk::SubmitInfo submit_info{};
    submit_info.setCommandBuffers(cmds);
    state.general_queue.submit(submit_info, fence);
}

bool VKSurfaceCache::check_for_surface(MemState &mem, Address source_address, CallbackRequestFunction &callback, Address target_address, uint32_t source_size, uint32_t target_size) {
    if (!state.features.enable_memory_mapping)
        return false;
    bring_back(source_address, static_cast<uint64_t>(source_address) + std::max<uint32_t>(source_size, 1), true);
    if (target_address)
        bring_back(target_address, static_cast<uint64_t>(target_address) + std::max<uint32_t>(target_size, 1), true);

    // The callback runs on the wait thread, later than the render thread's next commands. What it writes at target_address is
    // registered here (before it is queued) and unregistered by the wrapper once it has run, so that a texture the render thread
    // binds from those bytes can wait for it (wait_pending_transfer_writes).
    const auto queue_callback = [&]() {
        if (target_address) {
            const uint64_t end = std::min<uint64_t>(static_cast<uint64_t>(target_address) + std::max<uint32_t>(target_size, 1), std::numeric_limits<Address>::max());
            const Address range_end = static_cast<Address>(end);
            const uint64_t id = next_pending_transfer_id++;
            {
                const std::lock_guard<std::mutex> lock(pending_transfer_mutex);
                pending_transfer_writes.add(target_address, range_end);
                pending_transfers.push_back({ id, target_address, range_end, ++op_seq });
            }
            pending_transfer_count.fetch_add(1, std::memory_order_relaxed);
            ++changes;
            CallbackRequestFunction inner = std::move(callback);
            callback = [this, id, first = target_address, range_end, inner = std::move(inner)]() {
                inner();
                {
                    const std::lock_guard<std::mutex> lock(pending_transfer_mutex);
                    pending_transfer_writes.remove(first, range_end);
                    for (size_t i = 0; i < pending_transfers.size(); i++) {
                        if (pending_transfers[i].id == id) {
                            pending_transfers.erase(pending_transfers.begin() + i);
                            break;
                        }
                    }
                }
                pending_transfer_count.fetch_sub(1, std::memory_order_relaxed);
            };
        }
        state.request_queue.push(CallbackRequest{ new CallbackRequestFunction(std::move(callback)) });
    };

    if (vector_utils::find_index(cpu_surfaces_changed, source_address) != -1) {
        // there is a transfer operation pending on this surface, just add the callback after and we are done
        queue_callback();

        if (target_address)
            cpu_surfaces_changed.push_back(target_address);
        return true;
    }

    auto it = color_address_lookup.find(source_address);
    if (it == color_address_lookup.end()) {
        it = find_color_surface_containing(source_address, source_size);
        if (it == color_address_lookup.end())
            return false;
    }

    auto &surface = *it->second;
    VKContext &context = *static_cast<VKContext *>(state.context);
    // if the frame is already rendered skip
    // Note: that's not the best behavior but it should be fine
    // also it prevents invalidated surfaces from causing issues
    if (surface.last_frame_rendered + MAX_FRAMES_RENDERING <= context.frame_timestamp)
        return false;

#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::surf_sync_request("cpu_read", surface.data.address(), source_size);
#endif
    // we found something
    if (!*surface.need_surface_sync) {
        // first send the command to sync the surface with the GPU
        *surface.need_surface_sync = true;

        end_open_segment(context);
        vk::CommandBuffer prev_cmd = context.render_cmd;

        // for the time being, just create a temp command buffer / fence
        // That's not the best approach but I guess it works
        vk::CommandBuffer surface_cmd = nullptr;
        vk::Fence fence = state.device.createFence({});
        ColorSurfaceCacheInfo *returned_info = nullptr;
        {
            std::lock_guard<std::mutex> lock(state.multithread_pool_mutex);
            surface_cmd = vkutil::create_single_time_command(state.device, state.multithread_command_pool);

            context.render_cmd = surface_cmd;
            last_written_surface = &surface;
            sync_whole_surface = true;
            returned_info = perform_surface_sync();
            sync_whole_surface = false;
            context.render_cmd = prev_cmd;

            // the write-back into mapped guest memory -> host reads after the fence (a fence wait alone does not make it visible)
            vkutil::sync::Batch to_host;
            to_host.global(vkutil::sync::S::eAllCommands, vkutil::sync::A::eMemoryWrite, vkutil::sync::S::eHost, vkutil::sync::A::eHostRead);
            to_host.flush(surface_cmd);
            surface_cmd.end();
        }
        // submit this command
        submit_after_pending(context, surface_cmd, fence);

        // now we need to wait for the fence, then destroy it along with the command buffer
        // to prevent memory leaks
        CallbackRequestFunction vk_callback = [&state = this->state, fence, surface_cmd]() {
            auto result = state.device.waitForFences(fence, vk::True, std::numeric_limits<uint64_t>::max());
            if (result != vk::Result::eSuccess)
                LOG_ERROR("Could not wait for fences.");

            // destroy the objects
            state.device.destroyFence(fence);

            std::lock_guard<std::mutex> lock(state.multithread_pool_mutex);
            state.device.freeCommandBuffers(state.multithread_command_pool, surface_cmd);
        };
        state.request_queue.push(CallbackRequest{ new CallbackRequestFunction(std::move(vk_callback)) });

        if (returned_info) {
            // the double buffer: from its mirror to the memory the callback behind this reads
            if (returned_info->need_buffer_sync) {
                if (const auto request = context.make_buffer_sync_request(*returned_info))
                    state.request_queue.push(*request);
            }
            state.request_queue.push(PostSurfaceSyncRequest{ make_post_surface_sync(*returned_info) });
        }
    }

    // now push the callback
    queue_callback();

    if (target_address)
        cpu_surfaces_changed.push_back(target_address);

    return true;
}

void VKSurfaceCache::retire_transfer_snapshot(TransferSnapshot &snapshot) {
    // the first view belongs to the image (add_image destroys it); the others were made per texture swizzle
    for (size_t i = 1; i < snapshot.views.size(); i++)
        state.frame().destroy_queue.add(snapshot.views[i].second);
    snapshot.views.clear();
    state.frame().destroy_queue.add_image(snapshot.image);
}

void VKSurfaceCache::sweep_transfer_snapshots() {
    if (transfer_snapshots.empty())
        return;
    const bool any_pending = pending_transfer_count.load(std::memory_order_relaxed) != 0;
    const std::lock_guard<std::mutex> lock(pending_transfer_mutex);
    for (size_t i = 0; i < transfer_snapshots.size();) {
        TransferSnapshot &snapshot = transfer_snapshots[i];
        if (any_pending && pending_transfer_writes.overlaps(snapshot.first, snapshot.end)) {
            i++;
            continue;
        }
        // the CPU copy has run: guest memory holds the bytes, the texture cache serves them from now on
        retire_transfer_snapshot(snapshot);
        transfer_snapshots.erase(transfer_snapshots.begin() + i);
    }
}

void VKSurfaceCache::drop_transfer_snapshots(Address first, Address end, uint32_t stride_bytes) {
    if (!mip_downscales.empty())
        mip_downscales.drop(first, end);
    for (size_t i = 0; i < transfer_snapshots.size();) {
        TransferSnapshot &snapshot = transfer_snapshots[i];
        if (snapshot.first < end && first < snapshot.end && (stride_bytes == 0 || snapshot.stride_bytes == stride_bytes)) {
            retire_transfer_snapshot(snapshot);
            transfer_snapshots.erase(transfer_snapshots.begin() + i);
        } else {
            i++;
        }
    }
}

void VKSurfaceCache::discard_last_transfer_snapshot() {
    if (transfer_snapshots.empty())
        return;
    retire_transfer_snapshot(transfer_snapshots.back());
    transfer_snapshots.pop_back();
}

bool VKSurfaceCache::record_transfer_snapshot(MemState &mem, const SceGxmTransferImage &src, const SceGxmTransferImage &dst, const SceGxmTransferType src_type, const SceGxmTransferType dst_type) {
    if (!state.features.enable_memory_mapping)
        return false;
    // one byte or four plain channels of the guest, copied as they are
    SceGxmColorBaseFormat color_format;
    uint32_t pixel_bytes;
    if (src.format == SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR) {
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8;
        pixel_bytes = 4;
    } else if (src.format == SCE_GXM_TRANSFER_FORMAT_U8_R) {
        color_format = SCE_GXM_COLOR_BASE_FORMAT_U8;
        pixel_bytes = 1;
    } else {
        return false;
    }
    if (dst.format != src.format || src_type != SCE_GXM_TRANSFER_LINEAR || dst_type != SCE_GXM_TRANSFER_LINEAR)
        return false;
    const uint32_t w = src.width, h = src.height;
    if (w == 0 || h == 0 || src.stride <= 0 || dst.stride <= 0 || (static_cast<uint32_t>(dst.stride) % pixel_bytes) != 0)
        return false;
    VKContext &context = *static_cast<VKContext *>(state.context);
    if (!context.render_target)
        return false;

    // the source bytes are the destination of a transfer still queued: the CPU copy reads what that one writes, not the surface image
    if (vector_utils::find_index(cpu_surfaces_changed, src.address.address()) != -1)
        return false;
    ColorSurfaceCacheInfo *src_info = find_transfer_surface(mem, src.address.address(), false);
    if (src_info == nullptr)
        return false;
    if (src_info->format != color_format || vk::blockSize(src_info->texture.format) != pixel_bytes)
        return false;
    const transfer::SurfaceGeometry geometry{ src_info->data.address(), src_info->stride_bytes, src_info->original_width, src_info->original_height, pixel_bytes };
    const auto src_rect = transfer::locate(geometry, src.address.address(), static_cast<uint32_t>(src.stride), src.x, src.y, w, h);
    if (!src_rect)
        return false;

    const uint64_t first64 = static_cast<uint64_t>(dst.address.address()) + static_cast<uint64_t>(dst.y) * static_cast<uint32_t>(dst.stride) + static_cast<uint64_t>(dst.x) * pixel_bytes;
    const uint64_t end64 = first64 + static_cast<uint64_t>(h - 1) * static_cast<uint32_t>(dst.stride) + static_cast<uint64_t>(w) * pixel_bytes;
    if (end64 > std::numeric_limits<Address>::max())
        return false;
    const Address first = static_cast<Address>(first64), end = static_cast<Address>(end64);
    // a surface with this row stride over the destination answers a texture lookup by itself
    for (const auto &[address, info] : color_address_lookup) {
        if (address >= end)
            break;
        if (info != nullptr && static_cast<uint64_t>(address) + info->total_bytes > first && info->stride_bytes == static_cast<uint32_t>(dst.stride))
            return false;
    }

    sweep_transfer_snapshots();

    const float m = state.res_multiplier;
    const auto clampi = [](float v, uint32_t limit) { return static_cast<int32_t>(std::min<float>(std::max(v, 0.0f), static_cast<float>(limit))); };
    const std::array<vk::Offset3D, 2> src_offsets{ vk::Offset3D{ clampi(std::floor(src_rect->x * m), src_info->texture.width), clampi(std::floor(src_rect->y * m), src_info->texture.height), 0 },
        vk::Offset3D{ clampi(std::floor((src_rect->x + src_rect->w) * m), src_info->texture.width), clampi(std::floor((src_rect->y + src_rect->h) * m), src_info->texture.height), 1 } };
    const int32_t out_w = src_offsets[1].x - src_offsets[0].x, out_h = src_offsets[1].y - src_offsets[0].y;
    if (out_w <= 0 || out_h <= 0)
        return false;

    TransferSnapshot snapshot;
    snapshot.first = first;
    snapshot.end = end;
    snapshot.stride_bytes = static_cast<uint32_t>(dst.stride);
    snapshot.color_swizzle = src_info->swizzle;
    snapshot.color_format = color_format;
    snapshot.width = w;
    snapshot.height = h;
    snapshot.image.width = static_cast<uint32_t>(out_w);
    snapshot.image.height = static_cast<uint32_t>(out_h);
    snapshot.image.format = src_info->texture.format;
    // blit destination: blit_draw_usages in case the blit has to be drawn (blit_or_copy)
    snapshot.image.init_image(vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst | blit_draw_usages(snapshot.image.format));

    if (!context.is_recording)
        context.start_recording();
#if ECV_LAB_PROF
    if (context.in_renderpass)
        ecv::oracle::prof::pass_reason(ecv::oracle::prof::PR_TRANSFER);
#endif
    if (context.in_renderpass)
        context.stop_render_pass();
    context.holds_between_scenes_work = context.between_scenes;
    const vk::CommandBuffer cmd = context.render_cmd;
    src_info->texture.transition_to(cmd, vkutil::ImageLayout::TransferSrc);
    snapshot.image.transition_to_discard(cmd, vkutil::ImageLayout::TransferDst);
    const vk::ImageBlit blit{
        .srcSubresource = vkutil::color_subresource_layer,
        .srcOffsets = src_offsets,
        .dstSubresource = vkutil::color_subresource_layer,
        .dstOffsets = std::array<vk::Offset3D, 2>{ vk::Offset3D{ 0, 0, 0 }, vk::Offset3D{ out_w, out_h, 1 } }
    };
    blit_or_copy(cmd, src_info->texture.image, src_info->texture.format, vk::Extent2D{ src_info->texture.width, src_info->texture.height }, vk::ImageLayout::eTransferSrcOptimal,
        snapshot.image.image, snapshot.image.format, vk::ImageLayout::eTransferDstOptimal, blit, vk::Filter::eNearest, "transfer snapshot");
    src_info->texture.transition_to(cmd, vkutil::ImageLayout::ColorAttachmentReadWrite);
    snapshot.image.transition_to(cmd, vkutil::ImageLayout::SampledImage);
    snapshot.views.push_back({ vk::ComponentMapping{ vk::ComponentSwizzle::eR, vk::ComponentSwizzle::eG, vk::ComponentSwizzle::eB, vk::ComponentSwizzle::eA }, snapshot.image.view });
    context.transfer_unsubmitted = true;

    transfer_snapshots.push_back(std::move(snapshot));
    ++changes;
    return true;
}

std::optional<TextureLookupResult> VKSurfaceCache::retrieve_transfer_snapshot(const SceGxmTexture &texture) {
    if (transfer_snapshots.empty())
        return std::nullopt;
    const SceGxmTextureType type = texture.texture_type();
    if (type != SCE_GXM_TEXTURE_LINEAR && type != SCE_GXM_TEXTURE_LINEAR_STRIDED)
        return std::nullopt;
    const SceGxmTextureBaseFormat base_format = gxm::get_base_format(gxm::get_format(texture));
    SceGxmColorBaseFormat color_format;
    if (!renderer::texture::convert_base_texture_format_to_base_color_format(base_format, color_format) || texture.gamma_mode != 0 || texture.true_mip_count() > 1)
        return std::nullopt;
    const uint32_t width = gxm::get_width(texture), height = gxm::get_height(texture);
    const uint32_t stride_bytes = type == SCE_GXM_TEXTURE_LINEAR_STRIDED ? gxm::get_stride_in_bytes(texture) : align(width, 8) * gxm::bits_per_pixel(base_format) / 8;
    const Address address = texture.data_addr << 2;
    for (size_t i = transfer_snapshots.size(); i-- > 0;) {
        TransferSnapshot &snapshot = transfer_snapshots[i];
        if (snapshot.first != address || snapshot.stride_bytes != stride_bytes || snapshot.width != width || snapshot.height != height || snapshot.color_format != color_format)
            continue;
        bool pending = false;
        if (pending_transfer_count.load(std::memory_order_relaxed) != 0) {
            const std::lock_guard<std::mutex> lock(pending_transfer_mutex);
            pending = pending_transfer_writes.overlaps(snapshot.first, snapshot.end);
        }
        if (!pending) {
            sweep_transfer_snapshots();
            return std::nullopt;
        }
        // the image holds the surface's channels, the guest bytes are what its write-back stores: the texture's own swizzle reads them
        // back through this mapping (the same one a casted surface texture gets)
        const vk::ComponentMapping effective = vkutil::color_to_texture_swizzle(snapshot.color_swizzle, texture::translate_swizzle(gxm::get_format(texture)));
        vk::ImageView view{};
        for (const auto &[mapping, existing] : snapshot.views) {
            if (mapping.r == effective.r && mapping.g == effective.g && mapping.b == effective.b && mapping.a == effective.a) {
                view = existing;
                break;
            }
        }
        if (!view) {
            const vk::ImageViewCreateInfo view_info{
                .image = snapshot.image.image,
                .viewType = vk::ImageViewType::e2D,
                .format = snapshot.image.format,
                .components = effective,
                .subresourceRange = vkutil::color_subresource_range
            };
            view = state.device.createImageView(view_info);
            snapshot.views.push_back({ effective, view });
        }
        return TextureLookupResult{ view, vkutil::ImageLayout::SampledImage, snapshot.image.format };
    }
    return std::nullopt;
}

bool VKSurfaceCache::color_surface_newer_than_pending_transfers(const SceGxmTexture &texture, const SceGxmColorBaseFormat base_format) {
    if (pending_transfer_count.load(std::memory_order_relaxed) == 0 || texture.texture_type() == SCE_GXM_TEXTURE_CUBE || texture.texture_type() == SCE_GXM_TEXTURE_CUBE_ARBITRARY)
        return false;
    // the surface retrieve_color_surface_as_texture would pick: same address walk, tiling and row stride
    const uint32_t address = texture.data_addr << 2;
    const uint32_t original_width = gxm::get_width(texture);
    const uint32_t original_height = gxm::get_height(texture);
    uint32_t stride_bytes = 0;
    SurfaceTiling tiling = SurfaceTiling::Swizzled;
    if (texture.texture_type() == SCE_GXM_TEXTURE_LINEAR_STRIDED) {
        stride_bytes = gxm::get_stride_in_bytes(texture);
        tiling = SurfaceTiling::Linear;
    } else {
        uint32_t pixel_stride = original_width;
        switch (texture.texture_type()) {
        case SCE_GXM_TEXTURE_LINEAR:
            tiling = SurfaceTiling::Linear;
            pixel_stride = align(pixel_stride, 8);
            break;
        case SCE_GXM_TEXTURE_TILED:
            tiling = SurfaceTiling::Tiled;
            pixel_stride = align(pixel_stride, 32);
            break;
        case SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY:
            pixel_stride = next_power_of_two(pixel_stride);
            break;
        default:
            break;
        }
        stride_bytes = pixel_stride * gxm::bits_per_pixel(base_format) / 8;
    }
    if (stride_bytes == 0)
        return false;
    auto ite = color_address_lookup.upper_bound(address);
    const ColorSurfaceCacheInfo *surface = nullptr;
    while (ite != color_address_lookup.begin()) {
        --ite;
        if ((ite->first + ite->second->total_bytes) > address && ite->second->tiling == tiling && ite->second->stride_bytes == stride_bytes) {
            surface = ite->second;
            break;
        }
    }
    if (surface == nullptr)
        return false;
    // the whole texture lies inside the surface (otherwise it is served from guest memory)
    const uint64_t texture_span = tiling == SurfaceTiling::Linear
        ? surface_policy::linear_texture_span(stride_bytes, static_cast<uint64_t>(original_width) * gxm::bits_per_pixel(base_format) / 8, original_height)
        : static_cast<uint64_t>(stride_bytes) * original_height;
    if (!surface_policy::texture_fits_surface(ite->first, surface->total_bytes, address, texture_span))
        return false;
    const uint64_t first = address;
    const uint64_t end = std::min<uint64_t>(first + std::max<uint64_t>(texture_span, 1), std::numeric_limits<Address>::max());
    const std::lock_guard<std::mutex> lock(pending_transfer_mutex);
    for (const PendingTransfer &pending : pending_transfers) {
        // a transfer queued after the surface was written (or an unwritten surface) may have replaced what the texture shows
        if (pending.first < end && first < pending.end && pending.seq >= surface->last_render_seq)
            return false;
    }
    return true;
}

void VKSurfaceCache::wait_pending_transfer_writes(Address first, Address end) {
    if (!state.features.enable_memory_mapping || first >= end || pending_transfer_count.load(std::memory_order_relaxed) == 0)
        return;
    {
        const std::lock_guard<std::mutex> lock(pending_transfer_mutex);
        if (!pending_transfer_writes.overlaps(first, end))
            return;
    }
    // the wait thread runs its requests in order: once it runs a callback pushed now, every transfer queued before has run (no wait
    // for the GPU: a transfer waits for the write-back of its own source itself)
    auto promise = std::make_shared<std::promise<void>>();
    std::future<void> future = promise->get_future();
    state.request_queue.push(CallbackRequest{ new CallbackRequestFunction([promise]() { promise->set_value(); }) });
    while (future.wait_for(std::chrono::milliseconds(5)) != std::future_status::ready) {
        if (state.render_abort.load(std::memory_order_relaxed) || state.request_queue.is_aborted())
            return;
    }
}

void VKSurfaceCache::wait_pending_writes(Address first, Address end) {
    if (!state.features.enable_memory_mapping || first >= end)
        return;
    bring_back(first, end, true);
    const VKContext &context = *static_cast<VKContext *>(state.context);
    bool pending = false;
    for (const Address changed : cpu_surfaces_changed) {
        if (changed >= first && changed < end) {
            pending = true;
            break;
        }
    }
    if (!pending) {
        for (const auto &[address, info] : color_address_lookup) {
            if (address >= end)
                break;
            if (info != nullptr && static_cast<uint64_t>(address) + info->total_bytes > first
                && info->last_frame_rendered + MAX_FRAMES_RENDERING > context.frame_timestamp) {
                pending = true;
                break;
            }
        }
    }
    if (!pending)
        return;
    // behind every submitted scene's fence and the write-backs queued with it (abort-aware, like renderer::finish)
    auto promise = std::make_shared<std::promise<void>>();
    std::future<void> future = promise->get_future();
    state.request_queue.push(CallbackRequest{ new CallbackRequestFunction([promise]() { promise->set_value(); }), /* wait_for_gpu = */ true });
    while (future.wait_for(std::chrono::milliseconds(5)) != std::future_status::ready) {
        if (state.render_abort.load(std::memory_order_relaxed) || state.request_queue.is_aborted())
            return;
    }
}

void VKSurfaceCache::submit_recorded_transfers(VKContext &context) {
    if (!context.transfer_unsubmitted || !state.features.enable_memory_mapping)
        return;
    context.transfer_unsubmitted = false;

    // the open segment holds the transfer: end it (it joins the pending command buffers) and continue the scene in a new one
    end_open_segment(context);
    vk::CommandBuffer host_cmd = nullptr;
    vk::Fence fence = state.device.createFence({});
    {
        std::lock_guard<std::mutex> lock(state.multithread_pool_mutex);
        host_cmd = vkutil::create_single_time_command(state.device, state.multithread_command_pool);
        // the write-back into mapped guest memory -> host reads after the fence (a fence wait alone does not make it visible)
        vkutil::sync::Batch to_host;
        to_host.global(vkutil::sync::S::eAllCommands, vkutil::sync::A::eMemoryWrite, vkutil::sync::S::eHost, vkutil::sync::A::eHostRead);
        to_host.flush(host_cmd);
        host_cmd.end();
    }
    submit_after_pending(context, host_cmd, fence);

    CallbackRequestFunction wait_callback = [&state = this->state, fence, host_cmd]() {
        auto result = state.device.waitForFences(fence, vk::True, std::numeric_limits<uint64_t>::max());
        if (result != vk::Result::eSuccess)
            LOG_ERROR("Could not wait for fences.");
        state.device.destroyFence(fence);

        std::lock_guard<std::mutex> lock(state.multithread_pool_mutex);
        state.device.freeCommandBuffers(state.multithread_command_pool, host_cmd);
    };
    state.request_queue.push(CallbackRequest{ new CallbackRequestFunction(std::move(wait_callback)) });

    // the guest-memory side of the transfers' write-backs, behind that fence
    for (const BufferSyncRequest &request : context.pending_buffer_syncs)
        state.request_queue.push(request);
    context.pending_buffer_syncs.clear();
    tell_arrived();
}

void VKSurfaceCache::submit_immediate_surface_sync(ColorSurfaceCacheInfo &surface, MemState *mem, Address sync_addr, uint32_t sync_size) {
    VKContext &context = *static_cast<VKContext *>(state.context);

#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::surf_sync_request(mem ? "immediate_cpu" : "immediate_gpu", surface.data.address(), sync_size);
#endif
    // first send the command to sync the surface with the GPU
    *surface.need_surface_sync = true;

    end_open_segment(context);
    vk::CommandBuffer prev_cmd = context.render_cmd;
    // this can be called mid-scene, so preserve the scene's last written surface
    ColorSurfaceCacheInfo *prev_last_written = last_written_surface;

    // for the time being, just create a temp command buffer / fence
    // That's not the best approach but I guess it works
    vk::CommandBuffer surface_cmd = nullptr;
    vk::Fence fence = state.device.createFence({});
    ColorSurfaceCacheInfo *returned_info = nullptr;
    {
        std::lock_guard<std::mutex> lock(state.multithread_pool_mutex);
        surface_cmd = vkutil::create_single_time_command(state.device, state.multithread_command_pool);

        context.render_cmd = surface_cmd;
        last_written_surface = &surface;
        sync_whole_surface = true;
        returned_info = perform_surface_sync();
        sync_whole_surface = false;
        context.render_cmd = prev_cmd;
        last_written_surface = (prev_last_written == &surface) ? nullptr : prev_last_written;

        // the write-back into mapped guest memory -> host reads after the fence (a fence wait alone does not make it visible)
        vkutil::sync::Batch to_host;
        to_host.global(vkutil::sync::S::eAllCommands, vkutil::sync::A::eMemoryWrite, vkutil::sync::S::eHost, vkutil::sync::A::eHostRead);
        to_host.flush(surface_cmd);
        surface_cmd.end();
    }
    // submit this command
    submit_after_pending(context, surface_cmd, fence);

    if (mem != nullptr) {
        // synchronous completion: the caller (a CPU operation like sceGxmTransfer) needs the
        // guest memory content to be correct and ordered exactly like the hardware transfer
        // unit would � wait for the copy and write guest RAM before returning
        auto result = state.device.waitForFences(fence, vk::True, std::numeric_limits<uint64_t>::max());
        if (result != vk::Result::eSuccess)
            LOG_ERROR("Could not wait for fences.");
        state.device.destroyFence(fence);
        {
            std::lock_guard<std::mutex> lock(state.multithread_pool_mutex);
            state.device.freeCommandBuffers(state.multithread_command_pool, surface_cmd);
        }

        if (returned_info) {
            surface_sync_internal_write = true;
#if ECV_ORACLE
            ecv::oracle::fcap::note_memory_write(returned_info->data.address(), returned_info->total_bytes, true);
#endif
            // zero copy: the sync wrote guest memory itself; the write traps see the emulator write the double buffer's forward makes
            // (render thread: the same thread that runs the guest page-table transitions, so no transition lock is needed)
            if (state.mapping_method != MappingMethod::DoubleBuffer && returned_info->need_buffer_sync)
                notify_external_write(*mem, returned_info->data.address(), returned_info->total_bytes);
            perform_post_surface_sync(*mem, make_post_surface_sync(*returned_info));
            surface_sync_internal_write = false;
        }
        return;
    }

    // asynchronous completion: wait for the fence on the wait thread, then destroy it along
    // with the command buffer to prevent memory leaks
    CallbackRequestFunction vk_callback = [&state = this->state, fence, surface_cmd]() {
        auto result = state.device.waitForFences(fence, vk::True, std::numeric_limits<uint64_t>::max());
        if (result != vk::Result::eSuccess)
            LOG_ERROR("Could not wait for fences.");

        // destroy the objects
        state.device.destroyFence(fence);

        std::lock_guard<std::mutex> lock(state.multithread_pool_mutex);
        state.device.freeCommandBuffers(state.multithread_command_pool, surface_cmd);
    };
    state.request_queue.push(CallbackRequest{ new CallbackRequestFunction(std::move(vk_callback)) });

    if (returned_info) {
        if (returned_info->need_buffer_sync) {
            if (const auto request = context.make_buffer_sync_request(*returned_info))
                state.request_queue.push(*request);
        }
        if (returned_info->need_post_surface_sync)
            state.request_queue.push(PostSurfaceSyncRequest{ make_post_surface_sync(*returned_info) });
    }
}

bool VKSurfaceCache::ordered_on_request(const ColorSurfaceCacheInfo &info) const {
    return info.tiling != SurfaceTiling::Linear && !info.holds_levels() && state.mapping_method == MappingMethod::DoubleBuffer && state.guest_forward.started()
        && !format_need_additional_memory(info.format)
        && PixelOrder::known(info.tiling == SurfaceTiling::Swizzled, info.original_width, info.original_height, info.stride_bytes * 8 / gxm::bits_per_pixel(info.format));
}

void VKSurfaceCache::forget_ordered(const DrawnPicture &newer) {
    VKContext &context = *static_cast<VKContext *>(state.context);
    std::erase_if(left_ranges, [&](const LeftRange &left) {
        const auto found = color_address_lookup.find(static_cast<Address>(left.begin));
        if (found == color_address_lookup.end() || !found->second->left_on_gpu || !drawn_picture(*found->second).gives_way_to(newer))
            return false;
        const Address address = found->first;
        found->second->left_on_gpu = false;
        std::erase_if(context.pending_buffer_syncs, [&](const BufferSyncRequest &request) { return request.left_on_gpu && request.location == address; });
        state.request_queue.push(CallbackRequest{ new CallbackRequestFunction([&state = this->state, address]() { state.guest_forward.arrived(address); }) });
        return true;
    });
}

bool VKSurfaceCache::leave_on_gpu(ColorSurfaceCacheInfo &info) {
    const bool ordered = ordered_on_request(info);
    if (state.mapping_method != MappingMethod::DoubleBuffer || !state.guest_forward.started() || info.gpu_read_sync_only
        || (info.tiling != SurfaceTiling::Linear && !ordered) || !format_support_surface_sync(info.format) || !info.data || info.total_bytes == 0
        || info.written_x1 <= info.written_x0 || info.written_y1 <= info.written_y0)
        return false;
    const uint64_t frame = static_cast<VKContext *>(state.context)->frame_timestamp;
    const uint64_t page = KiB(4);
    for (const Address look : state.guest_forward.take_looks()) {
        for (const auto &[address, other] : color_address_lookup) {
            if (address > look + page)
                break;
            // what lies beside a picture on its first or last page keeps it from staying as well
            if (align_down(static_cast<uint64_t>(look), page) < static_cast<uint64_t>(address) + other->total_bytes && align_down(static_cast<uint64_t>(address), page) <= look)
                unread_pictures.read(address, frame, false);
        }
    }
    const uint64_t begin = info.data.address(), end = begin + info.total_bytes;
    if (!unread_pictures.unread(info.data.address(), frame, ordered ? 0 : info.first_frame) || !state.mirror_of(info.data.address(), info.total_bytes))
        return false;
    // where two of them share memory, their order matters
    for (const auto &[address, other] : color_address_lookup) {
        if (address >= end)
            break;
        if (other != &info && other->texture.image && drawn_picture(info).minds(drawn_picture(*other)))
            return false;
    }
    if (!info.left_on_gpu) {
        info.left_on_gpu = true;
        left_ranges.push_back({ info.data.address(), end });
    }
    return true;
}

void VKSurfaceCache::bring_back(ColorSurfaceCacheInfo &info) {
    VKContext &context = *static_cast<VKContext *>(state.context);
    const Address address = info.data.address();
    info.left_on_gpu = false;
    std::erase_if(left_ranges, [&](const LeftRange &left) { return left.begin == address; });
    unread_pictures.read(address, context.frame_timestamp, true);
    // a transfer that is not submitted yet has left it: the copy below comes after it
    std::erase_if(context.pending_buffer_syncs, [&](const BufferSyncRequest &request) { return request.left_on_gpu && request.location == address; });
    // the scene that is open may go on drawing into it
    ColorSurfaceCacheInfo *const last_written = last_written_surface;
    submit_immediate_surface_sync(info, nullptr);
    last_written_surface = last_written;
    state.request_queue.push(CallbackRequest{ new CallbackRequestFunction([&state = this->state, address]() { state.guest_forward.arrived(address); }) });
#if ECV_LAB_PROF
    ecv::oracle::prof::count(ecv::oracle::prof::C_pictures_fetched);
#endif
}

void VKSurfaceCache::tell_arrived() {
    for (const Address address : arriving)
        state.request_queue.push(CallbackRequest{ new CallbackRequestFunction([&state = this->state, address]() { state.guest_forward.arrived(address); }) });
    arriving.clear();
}

void VKSurfaceCache::bring_back_left(const Address begin, const uint64_t end, const bool wait) {
    std::vector<ColorSurfaceCacheInfo *> pictures;
    for (const auto &[address, info] : color_address_lookup) {
        if (address >= end)
            break;
        if (info->left_on_gpu && static_cast<uint64_t>(address) + info->total_bytes > begin)
            pictures.push_back(info);
    }
    if (pictures.empty())
        return;
    for (ColorSurfaceCacheInfo *const info : pictures)
        bring_back(*info);
    if (!wait)
        return;
    auto promise = std::make_shared<std::promise<void>>();
    std::future<void> future = promise->get_future();
    state.request_queue.push(CallbackRequest{ new CallbackRequestFunction([promise]() { promise->set_value(); }) });
    while (future.wait_for(std::chrono::milliseconds(5)) != std::future_status::ready) {
        if (state.render_abort.load(std::memory_order_relaxed) || state.request_queue.is_aborted())
            return;
    }
}

void VKSurfaceCache::ask_for(const std::vector<Address> &pictures) {
    const std::lock_guard<std::mutex> lock(asked_mutex);
    asked.insert(asked.end(), pictures.begin(), pictures.end());
    any_asked.store(true, std::memory_order_release);
}

void VKSurfaceCache::fetch_asked_pictures() {
    if (!any_asked.load(std::memory_order_acquire) || state.context == nullptr)
        return;
    std::vector<Address> pictures;
    {
        const std::lock_guard<std::mutex> lock(asked_mutex);
        any_asked.store(false, std::memory_order_relaxed);
        pictures.swap(asked);
    }
    std::sort(pictures.begin(), pictures.end());
    pictures.erase(std::unique(pictures.begin(), pictures.end()), pictures.end());
    for (const Address address : pictures) {
        const auto found = color_address_lookup.find(address);
        if (found != color_address_lookup.end() && found->second->left_on_gpu)
            bring_back(*found->second);
        else // it is on its way already
            state.request_queue.push(CallbackRequest{ new CallbackRequestFunction([&state = this->state, address]() { state.guest_forward.arrived(address); }) });
    }
}

bool VKSurfaceCache::sync_surface_for_gpu_read(Address address, uint32_t size) {
    if (!state.features.enable_memory_mapping)
        return false;
    bring_back(address, static_cast<uint64_t>(address) + std::max<uint32_t>(size, 1), false);

    // Range-based lookup: find the surface whose base address is <= address
    auto it = color_address_lookup.upper_bound(address);
    if (it == color_address_lookup.begin())
        return false;
    --it;

    // A smaller surface can shadow a larger one; check one entry back if needed.
    if (it->first != address) {
        const bool first_contained = address >= it->first
            && static_cast<uint64_t>(address) + size <= static_cast<uint64_t>(it->first) + it->second->total_bytes;
        if (!first_contained && it != color_address_lookup.begin()) {
            --it;
        }
    }

    auto &surface = *it->second;
    if (it->first != address) {
        constexpr uint32_t min_surface_read_size = KiB(16);
        const bool contained = address >= it->first
            && static_cast<uint64_t>(address) + size <= static_cast<uint64_t>(it->first) + surface.total_bytes;
        const bool engaged = contained && (size == 0 || size >= min_surface_read_size);
        if (!engaged)
            return false;
    }

    VKContext &context = *static_cast<VKContext *>(state.context);
    // if the surface has not been rendered recently, its memory content is as up to date as it gets
    if (surface.last_frame_rendered + MAX_FRAMES_RENDERING <= context.frame_timestamp)
        return false;

    // once need_surface_sync is set, the end-of-scene sync in perform_surface_sync keeps the
    // memory up to date every time the surface is rendered, so only the first read needs this
    if (!*surface.need_surface_sync) {
        // GPU-only readers don't need the data written back to guest RAM
        surface.gpu_read_sync_only = true;
        submit_immediate_surface_sync(surface, nullptr);
    }

    return true;
}

Address VKSurfaceCache::color_surface_limit(const Address address) const {
    auto it = color_address_lookup.upper_bound(address);
    const Address next_surface = it == color_address_lookup.end()
        ? std::numeric_limits<Address>::max()
        : it->first;

    for (auto previous = it; previous != color_address_lookup.begin();) {
        --previous;
        const uint64_t surface_begin = previous->first;
        const uint64_t surface_end = surface_begin + previous->second->total_bytes;
        if (static_cast<uint64_t>(address) >= surface_begin && static_cast<uint64_t>(address) < surface_end)
            return address;
    }
    return next_surface;
}

uint64_t VKSurfaceCache::color_surface_end(const Address address) const {
    for (auto it = color_address_lookup.upper_bound(address); it != color_address_lookup.begin();) {
        --it;
        if (const uint64_t end = uint64_t{ it->first } + it->second->total_bytes; address < end)
            return end;
    }
    return 0;
}

static constexpr std::chrono::milliseconds repack_sync_window{ 25 };

void VKSurfaceCache::sync_owed_surfaces(VKContext &context, const bool at_once) {
    if (!any_sync_owed)
        return;
    any_sync_owed = false;
    const auto now = std::chrono::steady_clock::now();
    for (const auto &[address, info] : color_address_lookup) {
        if (!info->repack_sync_owed)
            continue;
        // the scene that is open still draws into it and writes it back itself
        const bool open = !context.between_scenes && info == last_written_surface;
        if (open || (!at_once && now - info->last_repack_sync_time < repack_sync_window)) {
            any_sync_owed = true;
            continue;
        }
        submit_immediate_surface_sync(*info, nullptr);
        info->repack_sync_owed = false;
    }
}

#if ECV_ORACLE && defined(__ANDROID__)
// lab: `setprop debug.ecv.nosync 1` while a game runs leaves the copies of finished pictures into memory out: what they cost the GPU
static bool lab_leaves_syncs_out() {
    static uint32_t calls = 0;
    static bool out = false;
    if (calls++ % 64 == 0) {
        char text[PROP_VALUE_MAX] = {};
        const bool now_out = __system_property_get("debug.ecv.nosync", text) > 0 && text[0] == '1';
        if (now_out != out)
            __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "copies of finished pictures: %s", now_out ? "left out" : "made");
        out = now_out;
    }
    return out;
}
#endif

ColorSurfaceCacheInfo *VKSurfaceCache::perform_surface_sync() {
    // surface sync is supported only if memory mapping is enabled
    if (!state.features.enable_memory_mapping)
        return nullptr;
#if ECV_ORACLE && defined(__ANDROID__)
    if (lab_leaves_syncs_out())
        return nullptr;
#endif

    if (last_written_surface == nullptr || !*last_written_surface->need_surface_sync)
        return nullptr;

    if (!may_write_whole(last_written_surface->swizzled_use, sync_whole_surface))
        return nullptr;

    if (!left_ranges.empty())
        forget_ordered(drawn_picture(*last_written_surface));
    if (!sync_whole_surface && leave_on_gpu(*last_written_surface)) {
        ColorSurfaceCacheInfo *const left = std::exchange(last_written_surface, nullptr);
        left->repack_sync_owed = false;
#if ECV_LAB_PROF
        ecv::oracle::prof::count(ecv::oracle::prof::C_pictures_left);
#endif
        left->need_buffer_sync = true;
        left->need_post_surface_sync = false;
        left->post_sync_from_mirror = false;
        return left;
    }
    const bool ordered = ordered_on_request(*last_written_surface);
    if (ordered && !sync_whole_surface && unread_pictures.unread(last_written_surface->data.address(), static_cast<VKContext *>(state.context)->frame_timestamp, 0))
        return nullptr; // it cannot wait for a reader, and there has been none
    last_written_surface->post_sync_ordered = ordered;
    // It was left there until now, and somebody has looked beside it: this write-back brings all of it, not only what this scene has drawn
    const bool comes_back = last_written_surface->left_on_gpu;
    if (comes_back) {
        const Address address = last_written_surface->data.address();
        last_written_surface->left_on_gpu = false;
        std::erase_if(left_ranges, [&](const LeftRange &left) { return left.begin == address; });
        arriving.push_back(address);
    }
    const bool whole = sync_whole_surface || comes_back;

    // repack-format surfaces (CPU-converted writeback) sync at most once per 25ms
    if (surface_sync_needs_cpu_repack(*last_written_surface)) {
        const auto now = std::chrono::steady_clock::now();
        if (!whole && now - last_written_surface->last_repack_sync_time < repack_sync_window) {
            last_written_surface->repack_sync_owed = true;
            any_sync_owed = true;
            return nullptr;
        }
        last_written_surface->last_repack_sync_time = now;
        last_written_surface->repack_sync_owed = false;
    }

    VKContext *context = reinterpret_cast<VKContext *>(state.context);
    vk::CommandBuffer cmd_buffer = context->render_cmd;

    const bool sync_from_raw = last_written_surface->raw_image && !last_written_surface->content_is_blended;
    vk::Image image_to_copy = sync_from_raw ? last_written_surface->raw_image->image : last_written_surface->texture.image;
    const vk::Format sync_format = sync_from_raw ? vk::Format::eR16G16B16A16Uint : last_written_surface->texture.format;
    vk::ImageLayout image_layout = vk::ImageLayout::eGeneral;

    {
        vkutil::Image &sync_src_image = sync_from_raw ? *last_written_surface->raw_image : last_written_surface->texture;
        vkutil::sync::Batch batch;
        sync_src_image.use_in_place(batch, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferRead);
        batch.flush(cmd_buffer);
    }

    // this works for surface swizzles
    bool is_swizzle_identity = last_written_surface->swizzle.r == vk::ComponentSwizzle::eR;
    if (!is_swizzle_identity && !format_support_swizzle(last_written_surface->format)) {
        LOG_WARN_ONCE("Surface sync with swizzle not support on {}", vk::to_string(last_written_surface->texture.format));

        is_swizzle_identity = true;
    }

    const uint32_t pixel_stride = (last_written_surface->stride_bytes * 8) / gxm::bits_per_pixel(last_written_surface->format);
    const bool needs_copy_buffer = format_need_additional_memory(last_written_surface->format) || surface_sync_needs_u4u4u4u4_repack(*last_written_surface) || surface_sync_needs_cpu_repack(*last_written_surface) || ordered;

    // For macrotile-sync surfaces at non-integer scale factors, clamp the sync
    // to only the rendered macroblocks.
    bool clamp_sync = false;
    int32_t sync_x0 = 0, sync_y0 = 0;
    uint32_t sync_w = last_written_surface->original_width;
    uint32_t sync_h = last_written_surface->original_height;

    if (!whole && state.res_multiplier != 1.0f
        && context->render_target && context->render_target->has_macroblock_sync
        && &last_written_surface->texture == context->current_color_base_image
        && !sync_from_raw && !needs_copy_buffer
        && context->rendered_rect_x1 > context->rendered_rect_x0
        && context->rendered_rect_y1 > context->rendered_rect_y0) {
        int32_t nx0 = static_cast<int32_t>(context->rendered_rect_x0 / state.res_multiplier);
        int32_t ny0 = static_cast<int32_t>(context->rendered_rect_y0 / state.res_multiplier);
        int32_t nx1 = static_cast<int32_t>(context->rendered_rect_x1 / state.res_multiplier);
        int32_t ny1 = static_cast<int32_t>(context->rendered_rect_y1 / state.res_multiplier);

        if (nx0 > 0 || ny0 > 0
            || nx1 < static_cast<int32_t>(last_written_surface->original_width)
            || ny1 < static_cast<int32_t>(last_written_surface->original_height)) {
            clamp_sync = true;
            sync_x0 = nx0;
            sync_y0 = ny0;
            sync_w = static_cast<uint32_t>(nx1 - nx0);
            sync_h = static_cast<uint32_t>(ny1 - ny0);
        }
    }

    // guest write-backs are bounded by the render-target extent the surface was rendered with
    bool rt_clamped = false;
    if (!sync_from_raw && !needs_copy_buffer
        && last_written_surface->rendered_w > 0 && last_written_surface->rendered_h > 0
        && (last_written_surface->rendered_w < last_written_surface->original_width || last_written_surface->rendered_h < last_written_surface->original_height)) {
        const int32_t lim_x1 = static_cast<int32_t>(last_written_surface->rendered_w);
        const int32_t lim_y1 = static_cast<int32_t>(last_written_surface->rendered_h);
        const int32_t cur_x1 = sync_x0 + static_cast<int32_t>(sync_w);
        const int32_t cur_y1 = sync_y0 + static_cast<int32_t>(sync_h);
        const int32_t new_x1 = std::min(cur_x1, lim_x1);
        const int32_t new_y1 = std::min(cur_y1, lim_y1);
        if (new_x1 < cur_x1 || new_y1 < cur_y1) {
            sync_w = static_cast<uint32_t>(std::max(0, new_x1 - sync_x0));
            sync_h = static_cast<uint32_t>(std::max(0, new_y1 - sync_y0));
            clamp_sync = true;
            rt_clamped = true;
        }
    }
    bool skip_writeback = false;
    if (!sync_from_raw && !needs_copy_buffer) {
        const ColorSurfaceCacheInfo &ws = *last_written_surface;
        if (ws.written_x1 <= ws.written_x0 || ws.written_y1 <= ws.written_y0) {
            // nothing was ever drawn into it: the GPU changed no memory, there is nothing to write back
            skip_writeback = true;
        } else {
            const int32_t cur_x0 = sync_x0, cur_y0 = sync_y0;
            const int32_t cur_x1 = sync_x0 + static_cast<int32_t>(sync_w), cur_y1 = sync_y0 + static_cast<int32_t>(sync_h);
            const int32_t nx0 = std::max(cur_x0, ws.written_x0), ny0 = std::max(cur_y0, ws.written_y0);
            const int32_t nx1 = std::min(cur_x1, ws.written_x1), ny1 = std::min(cur_y1, ws.written_y1);
            if (nx1 <= nx0 || ny1 <= ny0) {
                skip_writeback = true;
            } else if (nx0 != cur_x0 || ny0 != cur_y0 || nx1 != cur_x1 || ny1 != cur_y1) {
                sync_x0 = nx0;
                sync_y0 = ny0;
                sync_w = static_cast<uint32_t>(nx1 - nx0);
                sync_h = static_cast<uint32_t>(ny1 - ny0);
                clamp_sync = true;
                rt_clamped = true;
            }
        }
    }
    bool partial_scene_sync = false;
    if (!whole && is_small_linear_writeback_surface(*last_written_surface)) {
        const ColorSurfaceCacheInfo &surface = *last_written_surface;
        const bool covers_surface = surface.written_x0 <= 0 && surface.written_y0 <= 0
            && surface.written_x1 >= static_cast<int32_t>(surface.original_width)
            && surface.written_y1 >= static_cast<int32_t>(surface.original_height);
        const bool identity_swizzle = surface.swizzle.r == vk::ComponentSwizzle::eR;
        if (surface_partial_writeback_eligible(true, needs_copy_buffer, covers_surface, identity_swizzle)) {
            const auto rect = intersect_surface_rects(
                { sync_x0, sync_y0, sync_x0 + static_cast<int32_t>(sync_w), sync_y0 + static_cast<int32_t>(sync_h) },
                { surface.scene_x0, surface.scene_y0, surface.scene_x1, surface.scene_y1 },
                surface.original_width,
                surface.original_height);
            if (!rect)
                return nullptr;
            sync_x0 = rect->x0;
            sync_y0 = rect->y0;
            sync_w = static_cast<uint32_t>(rect->x1 - rect->x0);
            sync_h = static_cast<uint32_t>(rect->y1 - rect->y0);
            clamp_sync = true;
            rt_clamped = true;
            partial_scene_sync = true;
        }
    }
    if (skip_writeback || sync_w == 0 || sync_h == 0)
        return nullptr;

    if (state.res_multiplier != 1.0f) {
        // scale back the image using a blit command first

        if (!last_written_surface->blit_image)
            last_written_surface->blit_image = std::make_unique<vkutil::Image>();

        vkutil::Image &blit_image = *last_written_surface->blit_image;

        if (blit_image.image && blit_image.format != sync_format) {
            state.frame().destroy_queue.add_image(blit_image);
            blit_image = vkutil::Image();
        }

        if (!blit_image.image) {
            blit_image.format = sync_format;
            blit_image.width = last_written_surface->original_width;
            blit_image.height = last_written_surface->original_height;

            // blit destination here and blit source of the guest content upload: blit_draw_usages in case the blit has to be drawn (blit_or_copy)
            blit_image.init_image(vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst | blit_draw_usages(blit_image.format));
            blit_image.transition_to(cmd_buffer, vkutil::ImageLayout::TransferDst);
        } else {
            if (clamp_sync)
                blit_image.transition_to(cmd_buffer, vkutil::ImageLayout::TransferDst);
            else
                blit_image.transition_to_discard(cmd_buffer, vkutil::ImageLayout::TransferDst);
        }

        int32_t src_x0 = 0, src_y0 = 0;
        int32_t src_x1 = last_written_surface->width, src_y1 = last_written_surface->height;
        int32_t dst_x0 = 0, dst_y0 = 0;
        int32_t dst_x1 = last_written_surface->original_width, dst_y1 = last_written_surface->original_height;

        if (clamp_sync) {
            if (rt_clamped) {
                src_x0 = static_cast<int32_t>(sync_x0 * state.res_multiplier);
                src_y0 = static_cast<int32_t>(sync_y0 * state.res_multiplier);
                src_x1 = static_cast<int32_t>((sync_x0 + static_cast<int32_t>(sync_w)) * state.res_multiplier);
                src_y1 = static_cast<int32_t>((sync_y0 + static_cast<int32_t>(sync_h)) * state.res_multiplier);
            } else {
                src_x0 = context->rendered_rect_x0;
                src_y0 = context->rendered_rect_y0;
                src_x1 = context->rendered_rect_x1;
                src_y1 = context->rendered_rect_y1;
            }
            dst_x0 = sync_x0;
            dst_y0 = sync_y0;
            dst_x1 = sync_x0 + static_cast<int32_t>(sync_w);
            dst_y1 = sync_y0 + static_cast<int32_t>(sync_h);
        }

        vk::ImageBlit blit{
            .srcSubresource = vkutil::color_subresource_layer,
            .srcOffsets = std::array<vk::Offset3D, 2>{ vk::Offset3D{ src_x0, src_y0, 0 }, vk::Offset3D{ src_x1, src_y1, 1 } },
            .dstSubresource = vkutil::color_subresource_layer,
            .dstOffsets = std::array<vk::Offset3D, 2>{ vk::Offset3D{ dst_x0, dst_y0, 0 }, vk::Offset3D{ dst_x1, dst_y1, 1 } },
        };
        const vk::Filter sync_filter = sync_from_raw ? vk::Filter::eNearest : vk::Filter::eLinear;
        const vkutil::Image &sync_src = sync_from_raw ? *last_written_surface->raw_image : last_written_surface->texture;
        blit_or_copy(cmd_buffer, image_to_copy, sync_src.format, vk::Extent2D{ sync_src.width, sync_src.height }, image_layout, blit_image.image, blit_image.format, vk::ImageLayout::eTransferDstOptimal, blit, sync_filter, "surface sync downscale");

        blit_image.transition_to(cmd_buffer, vkutil::ImageLayout::TransferSrc);
        image_to_copy = blit_image.image;
        image_layout = vk::ImageLayout::eTransferSrcOptimal;
    }

    vk::Buffer buffer = nullptr;
    uint32_t offset = 0;

    if (needs_copy_buffer) {
        if (!last_written_surface->copy_buffer)
            last_written_surface->copy_buffer = std::make_shared<vkutil::Buffer>();

        vkutil::Buffer &copy_buffer = *last_written_surface->copy_buffer;

        if (!copy_buffer.buffer) {
            copy_buffer.size = static_cast<vk::DeviceSize>(pixel_stride) * last_written_surface->original_height * vk::blockSize(last_written_surface->texture.format);
            // the CPU repack reads this whole buffer back so it must be host-cached. Reading write-combined memory costs ~60ms for a 4MB surface.
            copy_buffer.init_buffer(vk::BufferUsageFlagBits::eTransferDst, vkutil::vma_readback_alloc);
        }

        buffer = copy_buffer.buffer;
        offset = 0;

        last_written_surface->need_buffer_sync = false;
        last_written_surface->need_post_surface_sync = true;
        last_written_surface->post_sync_from_mirror = false;
    } else if (is_swizzle_identity || state.mapping_method != MappingMethod::DoubleBuffer) {
        last_written_surface->need_buffer_sync = !last_written_surface->gpu_read_sync_only;
        last_written_surface->need_post_surface_sync = !is_swizzle_identity;
        last_written_surface->post_sync_from_mirror = false;
    } else {
        // copied and put in the order of the guest at once
        last_written_surface->need_buffer_sync = false;
        last_written_surface->need_post_surface_sync = !last_written_surface->gpu_read_sync_only;
        last_written_surface->post_sync_from_mirror = true;
    }

    // the written rect: the clamped sync rect, or the whole surface
    const uint32_t block_size = static_cast<uint32_t>(vk::blockSize(sync_format));
    const uint32_t rect_x = clamp_sync ? static_cast<uint32_t>(sync_x0) : 0;
    const uint32_t rect_y = clamp_sync ? static_cast<uint32_t>(sync_y0) : 0;
    const uint32_t rect_w = clamp_sync ? sync_w : last_written_surface->original_width;
    const uint32_t rect_h = clamp_sync ? sync_h : last_written_surface->original_height;
    // (buffer, region) of every buffer copy: one into the copy buffer, or one per mapping the rect lies in. A surface can span
    // adjacent mappings, and a single copy into the first one's buffer wrote past its end (VUID-vkCmdCopyImageToBuffer-pRegions-00183).
    std::vector<std::pair<vk::Buffer, vk::BufferImageCopy>> copies;
    const auto region = [&](uint64_t buffer_offset, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
        return vk::BufferImageCopy{
            .bufferOffset = buffer_offset,
            .bufferRowLength = pixel_stride,
            .bufferImageHeight = 0,
            .imageSubresource = vkutil::color_subresource_layer,
            .imageOffset = { static_cast<int32_t>(x), static_cast<int32_t>(y), 0 },
            .imageExtent = { w, h, 1 }
        };
    };
    const uint64_t buffer_pitch = static_cast<uint64_t>(pixel_stride) * block_size;
    if (needs_copy_buffer) {
        copies.emplace_back(buffer, region(offset + rect_y * buffer_pitch + static_cast<uint64_t>(rect_x) * block_size, rect_x, rect_y, rect_w, rect_h));
    } else {
        const uint64_t base = last_written_surface->data.address();
        const std::vector<WritebackPiece> pieces = split_writeback_by_mapping(
            base, buffer_pitch, block_size, rect_x, rect_y, rect_w, rect_h,
            [this](uint64_t a) { return state.mapping_span_at(a); }, [this](uint64_t a) { return state.next_mapping_start(a); });
        uint64_t covered = 0;
        for (const WritebackPiece &piece : pieces) {
            const auto mapping = state.mapped_memories.find(static_cast<Address>(piece.mapping.start));
            if (mapping == state.mapped_memories.end())
                continue;
            const uint64_t first = base + piece.y * buffer_pitch + static_cast<uint64_t>(piece.x) * block_size;
            // buffer_offset: where the guest range starts inside its buffer (zero-copy mappings line guest and host pages up)
            copies.emplace_back(mapping->second.buffer, region(first - piece.mapping.start + mapping->second.buffer_offset, piece.x, piece.y, piece.width, piece.height));
            covered += static_cast<uint64_t>(piece.width) * piece.height;
        }
        if (rect_x == 0 && rect_y == 0 && rect_w == last_written_surface->original_width && rect_h == last_written_surface->original_height
            && pixel_stride == rect_w && is_swizzle_identity && covered == static_cast<uint64_t>(rect_w) * rect_h)
            last_written_surface->mirror_complete = true;
        if (covered != static_cast<uint64_t>(rect_w) * rect_h)
            LOG_WARN_ONCE("Surface write-back at {}: {} of {} texels are not in mapped memory and are not written back",
                log_hex(last_written_surface->data.address()), static_cast<uint64_t>(rect_w) * rect_h - covered, static_cast<uint64_t>(rect_w) * rect_h);
    }

    last_written_surface->post_sync_x0 = sync_x0;
    last_written_surface->post_sync_y0 = sync_y0;
    last_written_surface->post_sync_width = sync_w;
    last_written_surface->post_sync_height = sync_h;
    last_written_surface->partial_write_back = partial_scene_sync;
#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::surf_sync_gpu(last_written_surface->data.address(), last_written_surface->total_bytes,
            static_cast<uint32_t>(last_written_surface->format), sync_x0, sync_y0, sync_w, sync_h, partial_scene_sync);
#endif

    for (const auto &[copy_buffer, copy] : copies) {
        {
            // consecutive scenes write the same mirror buffer: WAW dependency (sync validation: WRITE_AFTER_WRITE between two vkCmdCopyImageToBuffer)
            vkutil::sync::Batch mirror_batch;
            mirror_batch.use_buffer(mirror_buffer_sync[reinterpret_cast<uint64_t>(static_cast<VkBuffer>(copy_buffer))], copy_buffer, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferWrite);
            mirror_batch.flush(cmd_buffer);
        }
        cmd_buffer.copyImageToBuffer(image_to_copy, image_layout, copy_buffer, copy);
    }

    ColorSurfaceCacheInfo *return_value = last_written_surface;
    last_written_surface = nullptr;
#if ECV_LAB_PROF
    if (ecv::oracle::prof::on()) {
        ecv::oracle::prof::count(ecv::oracle::prof::C_surface_syncs);
        ecv::oracle::prof::count(ecv::oracle::prof::C_surface_sync_bytes, return_value->total_bytes);
        ecv::oracle::prof::surf_read(ecv::oracle::prof::RK_GUEST_SYNC, return_value->data.address());
    }
#endif

    return return_value;
}

template <typename T>
static void swizzle_text_T_2(T *pixels, uint32_t nb_pixel) {
    uint32_t i = 0;
#if defined(__aarch64__)
    if constexpr (sizeof(T) == 1) {
        uint8_t *p = reinterpret_cast<uint8_t *>(pixels);
        for (; i + 8 <= nb_pixel; i += 8)
            vst1q_u8(p + 2 * i, vrev16q_u8(vld1q_u8(p + 2 * i)));
    } else if constexpr (sizeof(T) == 2) {
        uint16_t *p = reinterpret_cast<uint16_t *>(pixels);
        for (; i + 4 <= nb_pixel; i += 4)
            vst1q_u16(p + 2 * i, vrev32q_u16(vld1q_u16(p + 2 * i)));
    } else if constexpr (sizeof(T) == 4) {
        uint32_t *p = reinterpret_cast<uint32_t *>(pixels);
        for (; i + 2 <= nb_pixel; i += 2)
            vst1q_u32(p + 2 * i, vrev64q_u32(vld1q_u32(p + 2 * i)));
    }
#endif
    for (; i < nb_pixel; i++) {
        std::swap(pixels[2 * i], pixels[2 * i + 1]);
    }
}

template <typename T, size_t type>
static void swizzle_text_T_4(T *pixels, uint32_t nb_pixel) {
    uint32_t i = 0;
#if defined(__aarch64__)
    auto permute_vec = [](auto &v) {
        if constexpr (type == 0) {
            std::swap(v.val[0], v.val[2]);
        } else if constexpr (type == 1) {
            std::swap(v.val[0], v.val[3]);
            std::swap(v.val[1], v.val[2]);
        } else {
            const auto tmp = v.val[3];
            v.val[3] = v.val[2];
            v.val[2] = v.val[1];
            v.val[1] = v.val[0];
            v.val[0] = tmp;
        }
    };
    if constexpr (sizeof(T) == 1) {
        uint8_t *p = reinterpret_cast<uint8_t *>(pixels);
        for (; i + 16 <= nb_pixel; i += 16) {
            uint8x16x4_t v = vld4q_u8(p + 4 * i);
            permute_vec(v);
            vst4q_u8(p + 4 * i, v);
        }
    } else if constexpr (sizeof(T) == 2) {
        uint16_t *p = reinterpret_cast<uint16_t *>(pixels);
        for (; i + 8 <= nb_pixel; i += 8) {
            uint16x8x4_t v = vld4q_u16(p + 4 * i);
            permute_vec(v);
            vst4q_u16(p + 4 * i, v);
        }
    } else if constexpr (sizeof(T) == 4) {
        uint32_t *p = reinterpret_cast<uint32_t *>(pixels);
        for (; i + 4 <= nb_pixel; i += 4) {
            uint32x4x4_t v = vld4q_u32(p + 4 * i);
            permute_vec(v);
            vst4q_u32(p + 4 * i, v);
        }
    }
#endif
    for (; i < nb_pixel; i++) {
        if constexpr (type == 0) {
            // BGRA
            std::swap(pixels[4 * i], pixels[4 * i + 2]);
        } else if constexpr (type == 1) {
            // ABGR
            std::swap(pixels[4 * i], pixels[4 * i + 3]);
            std::swap(pixels[4 * i + 1], pixels[4 * i + 2]);
        } else {
            // ARGB
            T copy[] = { pixels[4 * i],
                pixels[4 * i + 1],
                pixels[4 * i + 2],
                pixels[4 * i + 3] };
            pixels[4 * i] = copy[3];
            pixels[4 * i + 1] = copy[0];
            pixels[4 * i + 2] = copy[1];
            pixels[4 * i + 3] = copy[2];
        }
    }
}

template <typename T>
static void swizzle_text_T(T *pixels, uint32_t nb_pixel, const PostSurfaceSync &job) {
    // there can only be 2 or 4 component textures here
    if (vk::componentCount(job.host_format) == 2) {
        swizzle_text_T_2<T>(pixels, nb_pixel);
    } else {
        // find the swizzle
        // swizzles are inversed
        switch (job.swizzle_r) {
        case vk::ComponentSwizzle::eB:
            // BGRA
            swizzle_text_T_4<T, 0>(pixels, nb_pixel);
            break;
        case vk::ComponentSwizzle::eA:
            // ABGR
            swizzle_text_T_4<T, 1>(pixels, nb_pixel);
            break;
        case vk::ComponentSwizzle::eG:
            // ARGB
            swizzle_text_T_4<T, 2>(pixels, nb_pixel);
            break;
        }
    }
}

// The guest's bytes are made of the ones in the readback buffer, row by row
static bool made_from_readback(const PostSurfaceSync &job) {
    return surface_sync_needs_u4u4u4u4_repack(job.format, job.host_format) || surface_sync_needs_f10_repack(job.format, job.host_format)
        || surface_sync_needs_se5_repack(job.format, job.host_format) || surface_fallback_repack(job.format, job.host_format) != colourmodel::Repack::None;
}

// `pixels` in the order the components have on the GPU get the order the guest expects
static void order_components(uint8_t *pixels, const uint32_t pixel_count, const PostSurfaceSync &job) {
    switch (vk::componentBits(job.host_format, 0)) {
    case 8:
        swizzle_text_T<uint8_t>(pixels, pixel_count, job);
        break;
    case 16:
        swizzle_text_T<uint16_t>(reinterpret_cast<uint16_t *>(pixels), pixel_count, job);
        break;
    case 32:
        swizzle_text_T<uint32_t>(reinterpret_cast<uint32_t *>(pixels), pixel_count, job);
        break;
    }
}

// What the GPU has written there, copied first where reading it in small steps would be slow
static const uint8_t *finished_readback(const PostSurfaceSync &job, const size_t offset, const size_t size) {
    if (job.readback_needs_invalidate && job.readback_allocation)
        vkutil::invalidate_allocation(job.readback_allocation, offset, size);
    const uint8_t *const from = static_cast<const uint8_t *>(job.readback) + offset;
    if (!job.readback_uncached)
        return from;
    thread_local std::vector<uint8_t> cached;
    if (cached.size() < size)
        cached.resize(size);
    std::memcpy(cached.data(), from, size);
    return cached.data();
}

// the guest's bytes of these pixels, for the formats made_from_readback()
static void convert_rows(const PostSurfaceSync &job, uint8_t *to, const uint8_t *from, const uint32_t pixel_stride, const uint32_t rows) {
    const uint32_t pixels = pixel_stride * rows;
    if (surface_sync_needs_u4u4u4u4_repack(job.format, job.host_format)) {
        pack_rgba8_to_r4g4b4a4(to, from, pixel_stride, rows);
    } else if (surface_sync_needs_f10_repack(job.format, job.host_format)) {
        pack_rgba16f_to_u2f10f10f10(to, from, pixel_stride, rows);
    } else if (surface_sync_needs_se5_repack(job.format, job.host_format)) {
        pack_rgba16f_to_se5m9m9m9(to, from, pixel_stride, rows);
    } else if (const colourmodel::Repack fallback = surface_fallback_repack(job.format, job.host_format);
        colourmodel::host_to_guest_extra(fallback, to, from, pixels, gxm::bits_per_pixel(job.format) / 8)) {
        // component swizzles of the plain component formats are applied on the guest data after the repack
        // (only two and four component surfaces have a component swizzle to apply)
        const uint32_t host_components = vk::componentCount(job.host_format);
        const bool identity = job.swizzle_r == vk::ComponentSwizzle::eR || (host_components != 2 && host_components != 4);
        if (!identity && (fallback == colourmodel::Repack::Unorm16_F32 || fallback == colourmodel::Repack::Snorm16_F32))
            swizzle_text_T<uint16_t>(reinterpret_cast<uint16_t *>(to), pixels, job);
        else if (!identity && fallback == colourmodel::Repack::Snorm8_F16)
            swizzle_text_T<uint8_t>(to, pixels, job);
        else if (!identity && fallback == colourmodel::Repack::F32_F16)
            swizzle_text_T<uint32_t>(reinterpret_cast<uint32_t *>(to), pixels, job);
    }
}

// `to` gets stride_bytes for each row
static void make_guest_rows(const PostSurfaceSync &job, uint8_t *to, const uint32_t first_row, const uint32_t rows) {
    const uint32_t pixel_stride = (job.stride_bytes * 8) / gxm::bits_per_pixel(job.format);
    const size_t host_row_bytes = static_cast<size_t>(pixel_stride) * vk::blockSize(job.host_format);
    if (pixel_stride * rows != 0)
        convert_rows(job, to, finished_readback(job, first_row * host_row_bytes, rows * host_row_bytes), pixel_stride, rows);
}

// The memory of a swizzled or tiled picture, chunk by chunk, out of the rows the GPU has copied
static GuestForward::Rows ordered_rows(const PostSurfaceSync &job) {
    const PixelOrder order(job.tiling == SurfaceTiling::Swizzled, job.width, job.height);
    const uint32_t guest_bytes = gxm::bits_per_pixel(job.format) / 8, chunk_bytes = order.chunk_pixels() * guest_bytes;
    return { static_cast<const uint8_t *>(job.readback), job.address, chunk_bytes, chunk_bytes, order.chunks(),
        std::make_shared<const GuestForward::Make>([job, order, guest_bytes, chunk_bytes](uint8_t *to, const uint32_t first, const uint32_t count) {
            const uint32_t host_bytes = static_cast<uint32_t>(vk::blockSize(job.host_format)), side = order.side();
            const bool convert = made_from_readback(job), reorder = !convert && job.swizzle_r != vk::ComponentSwizzle::eR && format_support_swizzle(job.format);
            if (job.readback_needs_invalidate && job.readback_allocation)
                vkutil::invalidate_allocation(job.readback_allocation, 0, job.readback_size);
            alignas(16) std::array<uint8_t, PixelOrder::kSide * 16> copied, line;
            for (uint32_t chunk = first; chunk < first + count; chunk++, to += chunk_bytes) {
                const auto [x, y] = order.corner(chunk);
                for (uint32_t row = 0; row < side; row++) {
                    copy_from_shared(copied.data(), static_cast<const uint8_t *>(job.readback) + (static_cast<size_t>(y + row) * job.width + x) * host_bytes, static_cast<size_t>(side) * host_bytes);
                    if (convert)
                        convert_rows(job, line.data(), copied.data(), side, 1);
                    else if (reorder)
                        order_components(copied.data(), side, job);
                    order.place_row(to, row, convert ? line.data() : copied.data(), guest_bytes);
                }
            }
        }) };
}

// The part of the guest's memory that was drawn
static GuestForward::Rows written_rows(const PostSurfaceSync &job) {
    const uint32_t pixel_bytes = gxm::bits_per_pixel(job.format) / 8;
    const bool part = job.rect_x0 >= 0 && job.rect_y0 >= 0 && job.rect_width > 0 && job.rect_height > 0
        && static_cast<uint32_t>(job.rect_x0) + job.rect_width <= job.width && static_cast<uint32_t>(job.rect_y0) + job.rect_height <= job.height;
    const uint32_t x = part ? static_cast<uint32_t>(job.rect_x0) : 0, y = part ? static_cast<uint32_t>(job.rect_y0) : 0;
    return { nullptr, job.address + y * job.stride_bytes + x * pixel_bytes, job.stride_bytes,
        std::min((part ? job.rect_width : job.width) * pixel_bytes, job.stride_bytes), part ? job.rect_height : job.height };
}

bool VKSurfaceCache::defer_post_surface_sync(const PostSurfaceSync &job) {
    if (job.tiling != SurfaceTiling::Linear && job.address && job.readback && job.readback_buffer)
        return state.guest_forward.defer(ordered_rows(job));
    if (job.from_mirror && job.address && job.stride_bytes != 0 && job.height != 0) {
        GuestForward::Rows drawn = written_rows(job);
        drawn.source = state.mirror_of(drawn.first, drawn.end() - drawn.first);
        if (!drawn.source)
            return false;
        drawn.make = std::make_shared<const GuestForward::Make>([job, source = drawn.source, stride = drawn.stride, row_bytes = drawn.row_bytes](uint8_t *to, const uint32_t first_row, const uint32_t rows) {
            const uint32_t pixels = row_bytes / (gxm::bits_per_pixel(job.format) / 8);
            for (uint32_t row = 0; row < rows; row++) {
                uint8_t *const line = to + static_cast<size_t>(row) * stride;
                copy_from_shared(line, source + static_cast<size_t>(first_row + row) * stride, row_bytes);
                order_components(line, pixels, job);
            }
        });
        return state.guest_forward.defer(drawn);
    }
    if (!job.address || job.stride_bytes == 0 || job.height == 0 || !job.readback || !job.readback_buffer || !made_from_readback(job))
        return false;
    uint32_t first_row = 0, rows = job.height;
    if (job.rect_height > 0 && job.rect_y0 >= 0 && static_cast<uint32_t>(job.rect_y0) + job.rect_height <= job.height) {
        first_row = static_cast<uint32_t>(job.rect_y0);
        rows = job.rect_height;
    }
    const size_t host_row_bytes = static_cast<size_t>((job.stride_bytes * 8) / gxm::bits_per_pixel(job.format)) * vk::blockSize(job.host_format);
    const uint32_t row_bytes = std::min<uint32_t>(job.width * gxm::bits_per_pixel(job.format) / 8, job.stride_bytes);
    return state.guest_forward.defer({ static_cast<const uint8_t *>(job.readback) + first_row * host_row_bytes, job.address + first_row * job.stride_bytes,
        job.stride_bytes, row_bytes, rows, std::make_shared<const GuestForward::Make>([job, first_row](uint8_t *to, const uint32_t row, const uint32_t count) { make_guest_rows(job, to, first_row + row, count); }) });
}

void VKSurfaceCache::perform_post_surface_sync(const MemState &mem, const PostSurfaceSync &job) {
    if (!job.address || job.stride_bytes == 0 || job.height == 0)
        return;
#if ECV_LAB_PROF
    // CPU time of the write-back conversions (repack / component swizzle / swscale) on the thread that runs them
    const ecv::oracle::prof::Timer prof_timer(ecv::oracle::prof::C_surface_wb_ns);
    ecv::oracle::prof::count(ecv::oracle::prof::C_surface_wb_calls);
    ecv::oracle::prof::count(ecv::oracle::prof::C_surface_wb_bytes, job.total_bytes);
#endif
#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::surf_writeback(job.address, job.total_bytes, static_cast<uint32_t>(job.format),
            job.rect_x0, job.rect_y0, job.rect_width, job.rect_height);
#endif

    const uint32_t pixel_stride = (job.stride_bytes * 8) / gxm::bits_per_pixel(job.format);
    uint8_t *pixels = Ptr<uint8_t>(job.address).get(mem);

    const bool needs_additional_mem = format_need_additional_memory(job.format);
    const bool needs_readback = needs_additional_mem || made_from_readback(job);
    if (needs_readback && job.readback == nullptr) {
        LOG_ERROR("Surface write-back at {} has no readback buffer", log_hex(job.address));
        return;
    }

    const auto there = [&mem](const uint64_t from, const uint64_t to) { return to <= UINT32_MAX && is_valid_addr_range(mem, static_cast<Address>(from), static_cast<Address>(to)); };
    if (job.tiling != SurfaceTiling::Linear) {
        if (!job.readback)
            return;
        const GuestForward::Rows drawn = ordered_rows(job);
        std::vector<uint8_t> chunk(drawn.stride);
        for (uint32_t i = 0; i < drawn.count; i++) {
            const uint64_t at = drawn.first + static_cast<uint64_t>(i) * drawn.stride;
            if (!there(at, at + drawn.stride))
                continue;
            (*drawn.make)(chunk.data(), i, 1);
            std::memcpy(Ptr<uint8_t>(static_cast<Address>(at)).get(mem), chunk.data(), chunk.size());
        }
        return;
    }
    if (!needs_readback) {
        // only the order of the components is different
        if (job.swizzle_r == vk::ComponentSwizzle::eR)
            return;
        const GuestForward::Rows drawn = written_rows(job);
        const uint32_t pixel_bytes = gxm::bits_per_pixel(job.format) / 8;
        for_present_rows(
            drawn.count, drawn.row_bytes,
            [&](const uint32_t row, const uint32_t count) {
                const Address at = drawn.first + row * drawn.stride;
                if (job.from_mirror)
                    return state.copy_mirrors_to_guest(mem, at, drawn.stride, drawn.row_bytes, count);
                if (count == 1)
                    return present_bytes(at, drawn.row_bytes, there);
                return there(at, static_cast<uint64_t>(at) + static_cast<uint64_t>(count - 1) * drawn.stride + drawn.row_bytes) ? static_cast<uint64_t>(count) * drawn.row_bytes : 0;
            },
            [&](const uint32_t row, const uint32_t bytes) { order_components(Ptr<uint8_t>(drawn.first + row * drawn.stride).get(mem), bytes / pixel_bytes, job); });
        return;
    }

    uint32_t y0 = 0;
    uint32_t rows = job.height;
    if (!needs_additional_mem && job.rect_height > 0 && job.rect_y0 >= 0
        && static_cast<uint32_t>(job.rect_y0) + job.rect_height <= job.height) {
        y0 = static_cast<uint32_t>(job.rect_y0);
        rows = job.rect_height;
    }
    // the memory may end before the surface does (present_rows.h)
    rows = static_cast<uint32_t>(present_bytes(static_cast<uint64_t>(job.address) + static_cast<uint64_t>(y0) * job.stride_bytes, static_cast<uint64_t>(rows) * job.stride_bytes, there) / job.stride_bytes);
    if (rows == 0)
        return;

    const uint32_t slice_pixels = pixel_stride * rows;
    uint8_t *dst_slice = pixels + static_cast<size_t>(y0) * job.stride_bytes;

    if (needs_readback && !needs_additional_mem) {
        make_guest_rows(job, dst_slice, y0, rows);
        return;
    }

    if (needs_additional_mem) {
        // special case, use a custom function. The converter is owned by the converting thread (the wait thread,
        // or the render thread for a synchronous write-back) and rebuilt only when the surface layout changes.
        struct SwsHolder {
            SwsContext *context = nullptr;
            ~SwsHolder() { sws_freeContext(context); }
        };
        thread_local SwsHolder sws;
        const bool is_swizzle_identity = job.swizzle_r == vk::ComponentSwizzle::eR;
        const AVPixelFormat dst_fmt = is_swizzle_identity ? AV_PIX_FMT_RGB24 : AV_PIX_FMT_BGR24;
        sws.context = sws_getCachedContext(sws.context, job.width, job.height, AV_PIX_FMT_RGB0, job.width, job.height, dst_fmt, 0, nullptr, nullptr, nullptr);
        if (!sws.context)
            return;

        const uint8_t *src_slice = finished_readback(job, 0, static_cast<size_t>(slice_pixels) * vk::blockSize(job.host_format));
        int src_stride = pixel_stride * 4;
        int dst_stride = pixel_stride * 3;
        sws_scale(sws.context, &src_slice, &src_stride, 0, rows, &dst_slice, &dst_stride);
    }
}

void VKSurfaceCache::destroy_associated_framebuffers(const VKRenderTarget *render_target) {
    if (!render_target)
        return;

    destroy_framebuffers(render_target->color.view);
    destroy_framebuffers(render_target->depthstencil.view);
}

vk::ImageView VKSurfaceCache::sourcing_color_surface_for_presentation(Ptr<const void> address, uint32_t pitch, Viewport &viewport, PresentSurfaceInfo *present_info) {
    // get closest surface with an address below address
    auto ite = color_address_lookup.upper_bound(address.address());
    if (ite == color_address_lookup.begin()) {
        return nullptr;
    }
    --ite;

    ColorSurfaceCacheInfo &info = *ite->second;
    if (info.data.address() + info.total_bytes <= address.address())
        // they do not overlap
        return nullptr;

    if (info.stride_bytes == pitch * 4) {
        // In assumption the format is RGBA8
        const size_t data_delta = address.address() - ite->first;
        uint32_t limited_height = viewport.height;
        if ((data_delta % (pitch * 4)) == 0) {
            uint32_t start_sourced_line = static_cast<uint32_t>((data_delta / (pitch * 4)) * state.res_multiplier);
            if ((start_sourced_line + viewport.height) > info.height) {
                // Sometimes the surface is just missing a little bit of lines
                if (start_sourced_line < info.height) {
                    // Just limit the height and display it
                    limited_height = info.height - start_sourced_line;
                } else {
                    LOG_ERROR("Trying to present non-existent segment in cached color surface!");
                    return nullptr;
                }
            }

            // Compute position in texture
            viewport.offset_x = 0;
            viewport.offset_y = start_sourced_line;
            viewport.width = std::min(viewport.width, static_cast<uint32_t>(info.width));
            viewport.height = limited_height;
            viewport.texture_width = info.width;
            viewport.texture_height = info.height;

            if (present_info) {
                present_info->image = info.texture.image;
                present_info->plain_rgba8 = (info.swizzle == vkutil::rgba_mapping && info.texture.format == vk::Format::eR8G8B8A8Unorm);
            }

            if (info.swizzle == vkutil::rgba_mapping && info.texture.format == vk::Format::eR8G8B8A8Unorm) {
                return info.texture.view;
            }

            // the right order of components and no gamma correction
            return surface_view(info, vk::Format::eR8G8B8A8Unorm, vkutil::color_to_texture_swizzle(info.swizzle, vkutil::rgba_mapping));
        }
    }

    return nullptr;
}

std::vector<uint32_t> VKSurfaceCache::dump_frame(Ptr<const void> address, uint32_t width, uint32_t height, uint32_t pitch) {
    // get closest surface with an address below address
    auto ite = color_address_lookup.upper_bound(address.address());
    if (ite == color_address_lookup.begin()) {
        return {};
    }
    --ite;

    const ColorSurfaceCacheInfo &info = *ite->second;

    const uint32_t data_delta = address.address() - ite->first;
    const uint32_t pitch_byte = pitch * 4;
    if (info.stride_bytes != pitch_byte || data_delta % pitch_byte != 0 || info.width < width)
        return {};

    const uint32_t line_delta = static_cast<uint32_t>((data_delta / pitch_byte) * state.res_multiplier);
    if (line_delta >= info.height)
        return {};

    const uint32_t real_height = std::min(height, info.height - line_delta);

    std::vector<uint32_t> frame(width * height, 0);

    // we need a temporary buffer and command buffer for this
    // this is a raii buffer, it will be destroyed at the end of this function
    vkutil::Buffer temp_buff(width * height * 4);
    temp_buff.init_buffer(vk::BufferUsageFlagBits::eTransferDst, vkutil::vma_mapped_alloc);
    vk::CommandBuffer cmd_buffer = vkutil::create_single_time_command(state.device, state.general_command_pool);

    // layout is general, we can directly copy from it
    vk::BufferImageCopy image_copy{
        .bufferOffset = 0,
        .bufferRowLength = width,
        .bufferImageHeight = height,
        .imageSubresource = vkutil::color_subresource_layer,
        .imageOffset = { 0, static_cast<int>(line_delta), 0 },
        .imageExtent = { width, real_height, 1 }
    };
    cmd_buffer.copyImageToBuffer(info.texture.image, vk::ImageLayout::eGeneral, temp_buff.buffer, image_copy);

    // this will cause a waitIdle, not an issue
    vkutil::end_single_time_command(state.device, state.general_queue, state.general_command_pool, cmd_buffer);

    // on non-coherent staging memory the CPU would read stale data without an explicit invalidate
    const vk::MemoryPropertyFlags dump_mem_props = state.allocator.getAllocationMemoryProperties(temp_buff.allocation);
    if (!(dump_mem_props & vk::MemoryPropertyFlagBits::eHostCoherent))
        state.allocator.invalidateAllocation(temp_buff.allocation, 0, VK_WHOLE_SIZE);

    memcpy(frame.data(), temp_buff.mapped_data, frame.size() * 4);

    return frame;
}

void VKSurfaceCache::ensure_reinterpret_pipeline() {
    if (reinterpret_pipeline)
        return;

    const fs::path shader_path = state.static_assets / "shaders-builtin/vulkan" / "surface_cast_reinterpret.comp.spv";
    reinterpret_shader = vkutil::load_shader(state.device, shader_path);

    // point sampler used only so the shader can texelFetch the store
    vk::SamplerCreateInfo sampler_info{
        .magFilter = vk::Filter::eNearest,
        .minFilter = vk::Filter::eNearest,
        .mipmapMode = vk::SamplerMipmapMode::eNearest,
        .addressModeU = vk::SamplerAddressMode::eClampToEdge,
        .addressModeV = vk::SamplerAddressMode::eClampToEdge,
        .addressModeW = vk::SamplerAddressMode::eClampToEdge
    };
    reinterpret_sampler = state.device.createSampler(sampler_info);

    // set 0: binding 0 = store (combined image sampler), binding 1 = cast (storage image)
    std::array<vk::DescriptorSetLayoutBinding, 2> bindings{};
    bindings[0] = vk::DescriptorSetLayoutBinding{
        .binding = 0,
        .descriptorType = vk::DescriptorType::eCombinedImageSampler,
        .descriptorCount = 1,
        .stageFlags = vk::ShaderStageFlagBits::eCompute
    };
    bindings[1] = vk::DescriptorSetLayoutBinding{
        .binding = 1,
        .descriptorType = vk::DescriptorType::eStorageImage,
        .descriptorCount = 1,
        .stageFlags = vk::ShaderStageFlagBits::eCompute
    };
    vk::DescriptorSetLayoutCreateInfo layout_info{};
    layout_info.setBindings(bindings);
    reinterpret_desc_layout = state.device.createDescriptorSetLayout(layout_info);

    vk::PushConstantRange push_range{
        .stageFlags = vk::ShaderStageFlagBits::eCompute,
        .offset = 0,
        .size = sizeof(WordSplit)
    };
    vk::PipelineLayoutCreateInfo pl_info{};
    pl_info.setSetLayouts(reinterpret_desc_layout);
    pl_info.setPushConstantRanges(push_range);
    reinterpret_pipeline_layout = state.device.createPipelineLayout(pl_info);

    vk::PipelineShaderStageCreateInfo stage{
        .stage = vk::ShaderStageFlagBits::eCompute,
        .module = reinterpret_shader,
        .pName = "main"
    };
    vk::ComputePipelineCreateInfo pipeline_info{
        .stage = stage,
        .layout = reinterpret_pipeline_layout
    };
    reinterpret_pipeline = state.device.createComputePipeline(state.pipeline_cache.driver_cache().handle, pipeline_info).value;

    constexpr uint32_t NB_SETS = REINTERPRET_SETS_PER_FRAME * 4; // more frames than are ever on their way
    std::array<vk::DescriptorPoolSize, 2> pool_sizes{
        vk::DescriptorPoolSize{ vk::DescriptorType::eCombinedImageSampler, NB_SETS },
        vk::DescriptorPoolSize{ vk::DescriptorType::eStorageImage, NB_SETS }
    };
    vk::DescriptorPoolCreateInfo pool_info{ .maxSets = NB_SETS };
    pool_info.setPoolSizes(pool_sizes);
    reinterpret_desc_pool = state.device.createDescriptorPool(pool_info);

    std::vector<vk::DescriptorSetLayout> layouts(NB_SETS, reinterpret_desc_layout);
    vk::DescriptorSetAllocateInfo alloc_info{ .descriptorPool = reinterpret_desc_pool };
    alloc_info.setSetLayouts(layouts);
    reinterpret_desc_sets = state.device.allocateDescriptorSets(alloc_info);
    reinterpret_desc_idx = 0;
}

} // namespace renderer::vulkan
