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

#include <xxh3.h>

#include <renderer/types.h>
#include <renderer/vulkan/functions.h>
#include <renderer/vulkan/gxm_to_vulkan.h>
#include <renderer/vulkan/state.h>

#include <gxm/types.h>

#include <vkutil/vkutil.h>

namespace renderer::vulkan {

VKContext::VKContext(VKState &state, MemState &mem)
    : state(state)
    , mem(mem)
    // with memory mapping the vertex shader reads the streams it pulls (outside the mappings: uploaded here) through their device address
    , vertex_stream_ring_buffer(vk::BufferUsageFlagBits::eVertexBuffer | (state.features.enable_memory_mapping ? vk::BufferUsageFlagBits::eShaderDeviceAddress : vk::BufferUsageFlags{}), MiB(state.features.enable_memory_mapping ? 16 : 64)) // with memory mapping only the few streams that cannot be read in place
    , index_stream_ring_buffer(vk::BufferUsageFlagBits::eIndexBuffer | (state.features.compute_vertex_stores() ? vk::BufferUsageFlagBits::eShaderDeviceAddress : vk::BufferUsageFlags{}), MiB(64))
    , vertex_uniform_stream_ring_buffer(vk::BufferUsageFlagBits::eStorageBuffer, MiB(/*256*/ 64))
    , fragment_uniform_stream_ring_buffer(vk::BufferUsageFlagBits::eStorageBuffer, MiB(/*256*/ 64))
    // the GPU copies the constants it wrote itself into them (scene.cpp copy_gpu_constants)
    , vertex_info_uniform_buffer(vk::BufferUsageFlagBits::eUniformBuffer | vk::BufferUsageFlagBits::eTransferDst, MiB(16))
    , fragment_info_uniform_buffer(vk::BufferUsageFlagBits::eUniformBuffer | vk::BufferUsageFlagBits::eTransferDst, MiB(32)) {
    memset(&prev_vert_ublock, 0, sizeof(shader::RenderVertUniformBlock));
    memset(&prev_frag_ublock, 0, sizeof(shader::RenderFragUniformBlock));

    // specify the alignment
    // for the index buffer, we only have 16 or 32bit types
    index_stream_ring_buffer.alignment = sizeof(uint32_t);
    // for the vertex buffer, nothing should need more alignment than a vec4
    vertex_stream_ring_buffer.alignment = 4 * sizeof(float);

    const uint32_t uniform_alignment = static_cast<uint32_t>(state.physical_device_properties.limits.minUniformBufferOffsetAlignment);
    const uint32_t storage_alignment = static_cast<uint32_t>(state.physical_device_properties.limits.minStorageBufferOffsetAlignment);
    vertex_uniform_stream_ring_buffer.alignment = storage_alignment;
    fragment_uniform_stream_ring_buffer.alignment = storage_alignment;
    vertex_info_uniform_buffer.alignment = uniform_alignment;
    fragment_info_uniform_buffer.alignment = uniform_alignment;

    // a host ring region is rewritten only once the submits that read its previous content completed (abort-aware, bounded waits)
    const auto wait_submit = [&state](uint64_t value) {
        if (!state.submit_timeline || value == 0 || value > state.submit_counter)
            return false;
        const vk::SemaphoreWaitInfo wait_info{ .semaphoreCount = 1, .pSemaphores = &state.submit_timeline, .pValues = &value };
        try {
            while (true) {
                const vk::Result result = state.device.waitSemaphoresKHR(wait_info, 100'000'000ULL);
                if (result == vk::Result::eSuccess)
                    return true;
                if (result != vk::Result::eTimeout || state.render_abort.load(std::memory_order_relaxed))
                    return false;
            }
        } catch (const vk::DeviceLostError &) {
            state.signal_fatal_error("ring buffer: waitSemaphoresKHR: device lost", true);
        } catch (const vk::SystemError &e) {
            LOG_ERROR("ring buffer: waitSemaphoresKHR failed: {}", e.what());
        }
        return false;
    };
    if (state.submit_timeline) {
        for (vkutil::HostRingBuffer *ring : host_ring_buffers())
            ring->wait_submit = wait_submit;
    }

    if (state.features.enable_memory_mapping) {
        // use the default buffer
        std::fill_n(vertex_stream_buffers, SCE_GXM_MAX_VERTEX_STREAMS, state.default_buffer.buffer);
        // the vertex and index rings are made by the first draw whose data is outside the mappings, in every build: a lab build that made
        // them here hid for months that a release build had no index ring at all

        // also initialize the gpu wait thread
        gpu_request_wait_thread = std::thread(&VKContext::wait_thread_function, this, std::ref(mem));
    } else {
        // these are not needed when using memory mapping
        vertex_stream_ring_buffer.create();
        index_stream_ring_buffer.create();
        vertex_uniform_stream_ring_buffer.create();
        fragment_uniform_stream_ring_buffer.create();

        std::fill_n(vertex_stream_buffers, SCE_GXM_MAX_VERTEX_STREAMS, vertex_stream_ring_buffer.handle());
    }

    vertex_info_uniform_buffer.create();
    fragment_info_uniform_buffer.create();

    // default values for the viewport and scissors
    viewport = vk::Viewport{
        .x = 0.f,
        .y = 0.f,
        .width = 960.f * state.res_multiplier,
        .height = 544.f * state.res_multiplier,
        .minDepth = 0.f,
        .maxDepth = 1.f
    };
    scissor = vk::Rect2D{
        .offset = { 0, 0 },
        .extent = { static_cast<uint32_t>(960 * state.res_multiplier), static_cast<uint32_t>(544U * state.res_multiplier) }
    };

    // allocate descriptor pools
    {
        const uint32_t nb_descriptor = state.features.enable_memory_mapping ? 2U : 4U;

        std::array<vk::DescriptorPoolSize, 2> pool_sizes = {
            vk::DescriptorPoolSize{ vk::DescriptorType::eUniformBufferDynamic, 2 },
            vk::DescriptorPoolSize{ vk::DescriptorType::eStorageBufferDynamic, 2 },
        };

        vk::DescriptorPoolCreateInfo descriptor_pool_info{
            // one for the global buffer descriptor, one for the empty descriptor
            .maxSets = 2,
            .poolSizeCount = nb_descriptor / 2,
            .pPoolSizes = pool_sizes.data()
        };

        global_descriptor_pool = state.device.createDescriptorPool(descriptor_pool_info);

        // we can also create the descriptor set now
        vk::DescriptorSetAllocateInfo descr_set_info{
            .descriptorPool = global_descriptor_pool
        };
        descr_set_info.setSetLayouts(state.pipeline_cache.uniforms_layout);
        global_set = state.device.allocateDescriptorSets(descr_set_info)[0];

        descr_set_info.setSetLayouts(state.pipeline_cache.fragment_textures_layout[0]);
        empty_set = state.device.allocateDescriptorSets(descr_set_info)[0];

        // update it now (will not be updated after)
        constexpr uint64_t vert_uniform_size = shader::RenderVertUniformBlockExtended::get_max_size();
        constexpr uint64_t frag_uniform_size = shader::RenderFragUniformBlockExtended::get_max_size();
        static_assert(std::max(vert_uniform_size, frag_uniform_size) <= vkutil::RingBuffer::UNIFORM_TAIL, "the bound range must stay inside the ring");
        std::array<vk::DescriptorBufferInfo, 4> buffers_info = {
            vk::DescriptorBufferInfo{
                .buffer = vertex_info_uniform_buffer.handle(),
                .range = vert_uniform_size },
            vk::DescriptorBufferInfo{
                .buffer = fragment_info_uniform_buffer.handle(),
                .range = frag_uniform_size },
            vk::DescriptorBufferInfo{
                .buffer = vertex_uniform_stream_ring_buffer.handle(),
                // TODO: get max range of buffer
                .range = KB(500) },
            vk::DescriptorBufferInfo{
                .buffer = fragment_uniform_stream_ring_buffer.handle(),
                // TODO: get max range of buffer
                .range = KB(500) },
        };

        std::array<vk::WriteDescriptorSet, 4> write_descr;
        for (uint32_t i = 0; i < 4; i++) {
            write_descr[i] = vk::WriteDescriptorSet{
                .dstSet = global_set,
                .dstBinding = i,
                .dstArrayElement = 0,
                .descriptorType = i < 2 ? vk::DescriptorType::eUniformBufferDynamic : vk::DescriptorType::eStorageBufferDynamic
            };
            write_descr[i].setBufferInfo(buffers_info[i]);
        }

        state.device.updateDescriptorSets(nb_descriptor, write_descr.data(), 0, nullptr);
    }
}

VKContext::~VKContext() {
    if (gpu_request_wait_thread.joinable())
        gpu_request_wait_thread.join();

    for (auto &[addr, vb] : visibility_buffers)
        state.device.destroy(vb.query_pool);
    visibility_buffers.clear();
    for (const vk::QueryPool pool : retired_query_pools)
        state.device.destroy(pool);
    for (auto &resolve : pending_visibility)
        resolve->staging.destroy();
    pending_visibility.clear();

    state.device.destroy(global_descriptor_pool);
    global_descriptor_pool = nullptr;
}

VKRenderTarget::VKRenderTarget(VKState &state, const SceGxmRenderTargetParams &params)
    : device(state.device)
    , color(static_cast<uint32_t>(params.width * state.res_multiplier), static_cast<uint32_t>(params.height * state.res_multiplier), vk::Format::eR8G8B8A8Unorm)
    , depthstencil(static_cast<uint32_t>(params.width * state.res_multiplier), static_cast<uint32_t>(params.height * state.res_multiplier), state.deep_stencil_use) {
    width = static_cast<uint32_t>(params.width * state.res_multiplier);
    height = static_cast<uint32_t>(params.height * state.res_multiplier);
    base_width = width;
    base_height = height;
    guest_width = params.width;
    guest_height = params.height;
    if (params.flags & SCE_GXM_RENDER_TARGET_MACROTILE_SYNC) {
        macroblocks_x = (params.flags >> 8) & 0b111;
        macroblocks_y = (params.flags >> 12) & 0b111;
    }

    vk::ImageUsageFlags color_usage = vk::ImageUsageFlagBits::eColorAttachment
        | vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst;
    if (state.features.support_shader_interlock)
        color_usage |= vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eStorage;
    else
        color_usage |= vk::ImageUsageFlagBits::eInputAttachment;
    color.init_image(color_usage);
    if (params.multisampleMode == SCE_GXM_MULTISAMPLE_4X) {
        // the depth buffer may need to be 4x bigger if we use a texture without downscale
        depthstencil.width *= 2;
        depthstencil.height *= 2;
    }

    depthstencil.init_image(vk::ImageUsageFlagBits::eDepthStencilAttachment
        | vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst);

    // transition images to their right state
    vk::CommandBuffer cmd_buffer = vkutil::create_single_time_command(state.device, state.general_command_pool);
    // color
    color.transition_to_discard(cmd_buffer, vkutil::ImageLayout::ColorAttachmentReadWrite);
    // depth stencil
    depthstencil.transition_to_discard(cmd_buffer, vkutil::ImageLayout::DepthStencilReadOnly, vkutil::ds_subresource_range); // the layout every loading pass declares as initialLayout (pipeline_cache.cpp), see docs/gpu-sync-tracker.md hazard 1
    vkutil::end_single_time_command(state.device, state.general_queue, state.general_command_pool, cmd_buffer);

    constexpr uint16_t SCE_GXM_MAX_SCENES_PER_RENDERTARGET = 8;
    // hopefully this will always be enough
    const uint16_t samples_per_frame = std::min<uint16_t>(params.scenesPerFrame + 2, SCE_GXM_MAX_SCENES_PER_RENDERTARGET);

    // the maximum number of fence we will ever need simultaneously is samples_per_frame * MAX_FRAMES_RENDERING
    fences.resize(samples_per_frame * MAX_FRAMES_RENDERING);
    vk::FenceCreateInfo fence_info{};
    for (int i = 0; i < fences.size(); i++)
        fences[i] = state.device.createFence(fence_info);

    planned_scenes.fill(samples_per_frame);
}

void VKRenderTarget::prepare_resize(VKState &state, float multiplier, ResizedImages &out) const {
    const uint32_t scaled_width = static_cast<uint32_t>(guest_width * multiplier);
    const uint32_t scaled_height = static_cast<uint32_t>(guest_height * multiplier);

    ResizedImages images;
    images.width = static_cast<uint16_t>(scaled_width);
    images.height = static_cast<uint16_t>(scaled_height);
    images.color = vkutil::Image(scaled_width, scaled_height, vk::Format::eR8G8B8A8Unorm);
    images.depthstencil = vkutil::Image(scaled_width, scaled_height, depthstencil.format);

    // same usage as the constructor
    vk::ImageUsageFlags color_usage = vk::ImageUsageFlagBits::eColorAttachment
        | vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst;
    if (state.features.support_shader_interlock)
        color_usage |= vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eStorage;
    else
        color_usage |= vk::ImageUsageFlagBits::eInputAttachment;
    images.color.init_image(color_usage);
    if (multisample_mode == SCE_GXM_MULTISAMPLE_4X) {
        images.depthstencil.width *= 2;
        images.depthstencil.height *= 2;
    }
    images.depthstencil.init_image(vk::ImageUsageFlagBits::eDepthStencilAttachment
        | vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst);

    vk::CommandBuffer cmd_buffer = vkutil::create_single_time_command(state.device, state.general_command_pool);
    images.color.transition_to_discard(cmd_buffer, vkutil::ImageLayout::ColorAttachmentReadWrite);
    images.depthstencil.transition_to_discard(cmd_buffer, vkutil::ImageLayout::DepthStencilReadOnly, vkutil::ds_subresource_range);
    vkutil::end_single_time_command(state.device, state.general_queue, state.general_command_pool, cmd_buffer);

    out = std::move(images);
}

void VKRenderTarget::scale_contents_into(VKState &state, ResizedImages &images) {
    const auto blittable = [&](vk::Format format) {
        const auto features = state.physical_device.getFormatProperties(format).optimalTilingFeatures;
        return (features & vk::FormatFeatureFlagBits::eBlitSrc) && (features & vk::FormatFeatureFlagBits::eBlitDst);
    };
    const auto blit = [](vk::CommandBuffer cmd, vkutil::Image &src, vkutil::Image &dst, const vk::ImageSubresourceRange &range,
                          vkutil::ImageLayout dst_final) {
        if (src.layout == vkutil::ImageLayout::Undefined)
            return; // never written: nothing to carry over
        src.transition_to(cmd, vkutil::ImageLayout::TransferSrc, range);
        dst.transition_to(cmd, vkutil::ImageLayout::TransferDst, range);
        const vk::ImageSubresourceLayers layers{ .aspectMask = range.aspectMask, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1 };
        vk::ImageBlit region{ .srcSubresource = layers, .dstSubresource = layers };
        region.srcOffsets[0] = vk::Offset3D{ 0, 0, 0 };
        region.srcOffsets[1] = vk::Offset3D{ static_cast<int32_t>(src.width), static_cast<int32_t>(src.height), 1 };
        region.dstOffsets[0] = vk::Offset3D{ 0, 0, 0 };
        region.dstOffsets[1] = vk::Offset3D{ static_cast<int32_t>(dst.width), static_cast<int32_t>(dst.height), 1 };
        // nearest: depth/stencil only allows it and packed colour data must not be blended
        cmd.blitImage(src.image, vk::ImageLayout::eTransferSrcOptimal, dst.image, vk::ImageLayout::eTransferDstOptimal, region, vk::Filter::eNearest);
        dst.transition_to(cmd, dst_final, range);
    };

    vk::CommandBuffer cmd_buffer = vkutil::create_single_time_command(state.device, state.general_command_pool);
    if (blittable(color.format) && blittable(images.color.format))
        blit(cmd_buffer, color, images.color, vkutil::color_subresource_range, vkutil::ImageLayout::ColorAttachmentReadWrite);
    if (blittable(depthstencil.format) && blittable(images.depthstencil.format))
        blit(cmd_buffer, depthstencil, images.depthstencil, vkutil::ds_subresource_range, vkutil::ImageLayout::DepthStencilAttachment);
    vkutil::end_single_time_command(state.device, state.general_queue, state.general_command_pool, cmd_buffer);
}

void VKRenderTarget::commit_resize(float multiplier, ResizedImages &&images) {
    // move assignment only overwrites: release the previous images explicitly
    color.destroy();
    depthstencil.destroy();
    color = std::move(images.color);
    depthstencil = std::move(images.depthstencil);
    width = images.width;
    height = images.height;
    base_width = images.width;
    base_height = images.height;
    if (has_macroblock_sync && macroblocks_x && macroblocks_y) {
        macroblock_width = static_cast<uint16_t>((guest_width / macroblocks_x) * multiplier);
        macroblock_height = static_cast<uint16_t>((guest_height / macroblocks_y) * multiplier);
    }
}

VKRenderTarget::~VKRenderTarget() {
    for (auto &fence : fences)
        device.destroy(fence);
    fences.clear();
}

bool create(VKState &state, std::unique_ptr<Context> &context, MemState &mem) {
    context = std::make_unique<VKContext>(state, mem);
    return true;
}

bool create(VKState &state, std::unique_ptr<RenderTarget> &rt, const SceGxmRenderTargetParams &params, const FeatureState &features) {
    rt = std::make_unique<VKRenderTarget>(state, params);
    return true;
}

void destroy(VKState &state, std::unique_ptr<RenderTarget> &rt) {
    if (!rt)
        return;

    VKRenderTarget &render_target = *reinterpret_cast<VKRenderTarget *>(rt.get());
    // the context keeps the target of the last scene: transfers record with it until the next scene begins
    if (auto *const context = static_cast<VKContext *>(state.context); context && context->render_target == &render_target) {
        context->submit_between_scenes();
        state.surface_cache.set_render_target(nullptr);
        context->render_target = nullptr;
        context->current_render_target = nullptr;
    }
    // don't forget to destroy the framebuffers
    state.surface_cache.destroy_associated_framebuffers(&render_target);

    // deferred destroy everything in case some object is still being used
    FrameObject &frame = state.frame();
    frame.destroy_queue.add_image(render_target.color);
    frame.destroy_queue.add_image(render_target.depthstencil);

    for (auto &fence : render_target.fences)
        frame.destroy_queue.add(fence);
}

bool create(std::unique_ptr<VertexProgram> &vp, VKState &state, const SceGxmProgram &program) {
    vp = std::make_unique<VertexProgram>();

    if (program.program_flags & SCE_GXM_PROGRAM_FLAG_BUFFER_STORE)
        state.has_shader_store = true;

    return true;
}

bool create(std::unique_ptr<FragmentProgram> &fp, VKState &state, const SceGxmProgram &program, const SceGxmBlendInfo *blend) {
    fp = std::make_unique<VKFragmentProgram>();

    VKFragmentProgram *fp_vk = reinterpret_cast<VKFragmentProgram *>(fp.get());

    // Translate blending.
    // programs using native color can't use traditional blending
    if (blend != nullptr && !program.is_native_color()) {
        vk::ColorComponentFlags color_mask{};
        if (blend->colorMask & SCE_GXM_COLOR_MASK_R)
            color_mask |= vk::ColorComponentFlagBits::eR;
        if (blend->colorMask & SCE_GXM_COLOR_MASK_G)
            color_mask |= vk::ColorComponentFlagBits::eG;
        if (blend->colorMask & SCE_GXM_COLOR_MASK_B)
            color_mask |= vk::ColorComponentFlagBits::eB;
        if (blend->colorMask & SCE_GXM_COLOR_MASK_A)
            color_mask |= vk::ColorComponentFlagBits::eA;

        const bool color_is_blended = blend->colorFunc != SCE_GXM_BLEND_FUNC_NONE;
        const bool alpha_is_blended = blend->alphaFunc != SCE_GXM_BLEND_FUNC_NONE;

        fp_vk->blending = vk::PipelineColorBlendAttachmentState{
            .blendEnable = color_is_blended || alpha_is_blended,
            .srcColorBlendFactor = color_is_blended ? translate_blend_factor(blend->colorSrc) : vk::BlendFactor::eOne,
            .dstColorBlendFactor = color_is_blended ? translate_blend_factor(blend->colorDst) : vk::BlendFactor::eZero,
            .colorBlendOp = translate_blend_func(blend->colorFunc),
            .srcAlphaBlendFactor = alpha_is_blended ? translate_blend_factor_alpha(blend->alphaSrc) : vk::BlendFactor::eOne,
            .dstAlphaBlendFactor = alpha_is_blended ? translate_blend_factor_alpha(blend->alphaDst) : vk::BlendFactor::eZero,
            .alphaBlendOp = translate_blend_func(blend->alphaFunc),
            .colorWriteMask = color_mask
        };
    } else {
        // default values, only blendEnable and colorWriteMask are useful
        fp_vk->blending = vk::PipelineColorBlendAttachmentState{
            .blendEnable = VK_FALSE,
            .srcColorBlendFactor = vk::BlendFactor::eOne,
            .dstColorBlendFactor = vk::BlendFactor::eZero,
            .colorBlendOp = vk::BlendOp::eAdd,
            .srcAlphaBlendFactor = vk::BlendFactor::eOne,
            .dstAlphaBlendFactor = vk::BlendFactor::eZero,
            .alphaBlendOp = vk::BlendOp::eAdd,
            .colorWriteMask = vk::ColorComponentFlagBits::eR
                | vk::ColorComponentFlagBits::eG
                | vk::ColorComponentFlagBits::eB
                | vk::ColorComponentFlagBits::eA
        };
    }

    // compute blending hash, as it will be used for the pipeline hash
    fp_vk->blending_hash = XXH_INLINE_XXH3_64bits(&fp_vk->blending, sizeof(vk::PipelineColorBlendAttachmentState));
    return true;
}

} // namespace renderer::vulkan
