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

#include <renderer/depth_window.h>
#include <renderer/vulkan/functions.h>

#include <renderer/vulkan/gxm_to_vulkan.h>

#include <gxm/functions.h>
#include <renderer/functions.h>

#include <util/log.h>

#if ECV_ORACLE
#include <ecv_read_watch.h> // oracle: guest memory read/write watch (debug builds only)
#endif

namespace renderer::vulkan {

void sync_clipping(VKContext &context) {
    if (!context.render_target)
        return;

    const float res_multiplier = context.state.res_multiplier * context.surface_downscale;

    const int scissor_x = context.record.region_clip_min.x;
    const int scissor_y = context.record.region_clip_min.y;

    const unsigned int scissor_w = std::max(context.record.region_clip_max.x - context.record.region_clip_min.x + 1, 0);
    const unsigned int scissor_h = std::max(context.record.region_clip_max.y - context.record.region_clip_min.y + 1, 0);

    switch (context.record.region_clip_mode) {
    case SCE_GXM_REGION_CLIP_NONE:
        // make the scissor the size of the framebuffer
        context.scissor = vk::Rect2D{ { 0, 0 }, { context.render_target->width, context.render_target->height } };
        break;
    case SCE_GXM_REGION_CLIP_ALL:
        context.scissor = vk::Rect2D{};
        break;
    case SCE_GXM_REGION_CLIP_OUTSIDE:
        context.scissor = vk::Rect2D{
            { static_cast<int32_t>(scissor_x * res_multiplier), static_cast<int32_t>(scissor_y * res_multiplier) },
            { static_cast<uint32_t>(scissor_w * res_multiplier), static_cast<uint32_t>(scissor_h * res_multiplier) }
        };
        break;
    case SCE_GXM_REGION_CLIP_INSIDE:
        // the pixels inside the region are clipped: the whole target is the scissor of the state, the draws are repeated
        // once per rectangle of the target outside the region (see draw)
        context.scissor = vk::Rect2D{ { 0, 0 }, { context.render_target->width, context.render_target->height } };
        context.inside_clip = raster::outside_of_hole(context.render_target->width, context.render_target->height,
            static_cast<int64_t>(scissor_x * res_multiplier), static_cast<int64_t>(scissor_y * res_multiplier),
            static_cast<int64_t>((scissor_x + static_cast<int>(scissor_w)) * res_multiplier), static_cast<int64_t>((scissor_y + static_cast<int>(scissor_h)) * res_multiplier));
        break;
    }
    if (context.record.region_clip_mode != SCE_GXM_REGION_CLIP_INSIDE)
        context.inside_clip.count = 0;

    // Vulkan does not allow the offset to be negative
    if (context.scissor.offset.x < 0) {
        context.scissor.extent.width = std::max(context.scissor.extent.width - context.scissor.offset.x, 0U);
        context.scissor.offset.x = 0;
    }

    if (context.scissor.offset.y < 0) {
        context.scissor.extent.height = std::max(context.scissor.extent.height - context.scissor.offset.y, 0U);
        context.scissor.offset.y = 0;
    }

    if (!context.is_recording)
        return;

    context.render_cmd.setScissor(0, context.scissor);
}

void sync_stencil_func(VKContext &context, const bool is_back) {
    if (!context.is_recording)
        return;

    vk::StencilFaceFlags face;
    GxmStencilStateValues *state;
    if (context.record.two_sided == SCE_GXM_TWO_SIDED_DISABLED) {
        // the back state is not used when two sided is disabled
        if (is_back)
            return;

        face = vk::StencilFaceFlagBits::eFrontAndBack;
        state = &context.record.front_stencil_state_values;
    } else {
        face = is_back ? vk::StencilFaceFlagBits::eBack : vk::StencilFaceFlagBits::eFront;
        state = is_back ? &context.record.back_stencil_state_values : &context.record.front_stencil_state_values;
    }

    context.render_cmd.setStencilCompareMask(face, state->compare_mask);
    context.render_cmd.setStencilReference(face, state->ref);
    context.render_cmd.setStencilWriteMask(face, state->write_mask);
}

void apply_depth_bias(VKContext &context, const bool back) {
    if (!context.is_recording)
        return;

    const dsmodel::DepthBias &bias = context.depth_bias.face(back);
    if (context.applied_bias_valid && context.applied_bias == bias && context.applied_bias_scale == context.ds_bias_units_scale)
        return;
    context.applied_bias = bias;
    context.applied_bias_scale = context.ds_bias_units_scale;
    context.applied_bias_valid = true;

    // units are multiples of the smallest step of the guest depth format: follow the precision of the host format.
    // The slope factor applies per raster pixel
    context.render_cmd.setDepthBias(static_cast<float>(bias.units) * context.ds_bias_units_scale, 0.0, static_cast<float>(bias.factor) * context.state.res_multiplier);
}

void sync_depth_bias(VKContext &context) {
    // the front values of the record are the reference (a restored save state fills them, not the context)
    context.depth_bias.front = dsmodel::DepthBias{ context.record.depth_bias_slope, context.record.depth_bias_unit };
    apply_depth_bias(context, context.face_plan == dsmodel::FacePlan::Back);
}

void sync_depth_data(VKContext &context) {
    if (context.record.depth_stencil_surface.force_load)
        return;

    vk::ClearDepthStencilValue clear_value{
        .depth = context.record.depth_stencil_surface.background_depth
    };
    vk::ClearAttachment clear_attachment{
        .aspectMask = vk::ImageAspectFlagBits::eDepth,
        .clearValue = { .depthStencil = clear_value }
    };
    vk::ClearRect clear_rect{
        .rect = vk::Rect2D{
            .offset = { 0, 0 },
            .extent = { context.render_target->width, context.render_target->height } },
        .baseArrayLayer = 0,
        .layerCount = 1
    };
    if (context.instance_draws == 0 && context.in_renderpass)
        context.inst_depth_overwritten = true; // covers the whole render target, so the whole render area of the instance
    context.inst_ds_clear_rect.add({ 0, 0, static_cast<int32_t>(context.render_target->width), static_cast<int32_t>(context.render_target->height) });
    context.render_cmd.clearAttachments(clear_attachment, clear_rect);
}

void sync_stencil_data(VKContext &context, const MemState &mem) {
    if (context.record.depth_stencil_surface.force_load)
        return;

    vk::ClearDepthStencilValue clear_value{
        .stencil = context.record.depth_stencil_surface.stencil
    };
    vk::ClearAttachment clear_attachment{
        .aspectMask = vk::ImageAspectFlagBits::eStencil,
        .clearValue = { .depthStencil = clear_value }
    };
    vk::ClearRect clear_rect{
        .rect = vk::Rect2D{
            .offset = { 0, 0 },
            .extent = { context.render_target->width, context.render_target->height } },
        .baseArrayLayer = 0,
        .layerCount = 1
    };
    if (context.instance_draws == 0 && context.in_renderpass)
        context.inst_stencil_overwritten = true;
    context.inst_ds_clear_rect.add({ 0, 0, static_cast<int32_t>(context.render_target->width), static_cast<int32_t>(context.render_target->height) });
    context.render_cmd.clearAttachments(clear_attachment, clear_rect);
}

void sync_point_line_width(VKContext &context, const bool is_front) {
    if (!context.is_recording)
        return;

    if (is_front && context.state.physical_device_features.wideLines)
        context.render_cmd.setLineWidth(context.record.line_width * context.state.res_multiplier);
}

void sync_viewport_flat(VKContext &context) {
    context.viewport = vk::Viewport{
        .x = 0.0f,
        .y = 0.0f,
        .width = static_cast<float>(context.render_target->width),
        .height = static_cast<float>(context.render_target->height),
        .minDepth = 0.0f,
        .maxDepth = 1.0f
    };

    if (!context.is_recording)
        return;
    constexpr bool log_gxm_scene_viewport = false; // pairs with log_gxm_scene_state in context.cpp
    if (log_gxm_scene_viewport && !context.gxmscene_viewport_logged) {
        context.gxmscene_viewport_logged = true;
        LOG_INFO("[GXMSCENE]   FLAT viewport x={} y={} w={} h={}",
            context.viewport.x, context.viewport.y, context.viewport.width, context.viewport.height);
    }
    context.render_cmd.setViewport(0, context.viewport);
}

void sync_viewport_real(VKContext &context, const float xOffset, const float yOffset, const float zOffset,
    const float xScale, const float yScale, const float zScale) {
    if (xScale < 0)
        LOG_ERROR("Game is using a viewport with negative width!");

    const float w = std::abs(2 * xScale);
    const float h = 2 * yScale;
    const float x = xOffset - std::abs(xScale);
    const float y = yOffset - yScale;

    const float res_multiplier = context.state.res_multiplier * context.surface_downscale;

    // https://registry.khronos.org/vulkan/specs/1.3-extensions/man/html/VkViewport.html
    // https://registry.khronos.org/vulkan/specs/1.3-extensions/html/vkspec.html#vertexpostproc-viewport
    // on gxm: x_f = xOffset + xScale * (x / w)
    // on vulkan: x_f = (x + width/2) + width/2 * (x / w)
    const DepthWindow depth = depth_window(zOffset, zScale); // the other half is in the vertex shader
    context.viewport = vk::Viewport{
        .x = x * res_multiplier,
        .y = y * res_multiplier,
        .width = w * res_multiplier,
        .height = h * res_multiplier,
        .minDepth = depth.min_depth,
        .maxDepth = depth.max_depth
    };

    if (!context.is_recording)
        return;
    constexpr bool log_gxm_scene_viewport = false; // pairs with log_gxm_scene_state in context.cpp
    if (log_gxm_scene_viewport && !context.gxmscene_viewport_logged) {
        context.gxmscene_viewport_logged = true;
        LOG_INFO("[GXMSCENE]   GUEST viewport x={} y={} w={} h={} (xOffset={} yOffset={} xScale={} yScale={}) rt extent={}x{}",
            context.viewport.x, context.viewport.y, context.viewport.width, context.viewport.height,
            xOffset, yOffset, xScale, yScale,
            context.render_target ? context.render_target->width : 0,
            context.render_target ? context.render_target->height : 0);
    }
    context.render_cmd.setViewport(0, context.viewport);
}

void sync_visibility_buffer(VKContext &context, Ptr<uint32_t> buffer, uint32_t stride) {
    if (!buffer) {
        context.current_visibility_buffer = nullptr;
        return;
    }

#if ECV_ORACLE
    ecv::oracle::rw::on_vis_buffer(buffer.address(), stride);
#endif
    const uint32_t entries = stride / sizeof(uint32_t);
    const uint32_t pool_size = entries + visibility::spare_slots;
    auto ite = context.visibility_buffers.find(buffer.address());
    if (ite != context.visibility_buffers.end() && ite->second.pool_size < pool_size) {
        // the guest uses a bigger buffer at the same address: the old pool cannot be destroyed under queued work
        if (ite->second.scene.empty()) {
            if (context.is_in_query && context.current_visibility_buffer == &ite->second) {
                context.render_cmd.endQuery(ite->second.query_pool, context.running_query_slot);
                context.is_in_query = false;
            }
            context.retired_query_pools.push_back(ite->second.query_pool);
            context.visibility_buffers.erase(ite);
            ite = context.visibility_buffers.end();
            context.current_visibility_buffer = nullptr;
        } else {
            LOG_WARN_ONCE("Visibility buffer at {} grows in the middle of a scene: keeping its size until the scene ends", log_hex(buffer.address()));
        }
    }
    if (ite == context.visibility_buffers.end()) {
        vk::QueryPoolCreateInfo pool_info{
            .queryType = vk::QueryType::eOcclusion,
            .queryCount = pool_size
        };
        vk::QueryPool query_pool = context.state.device.createQueryPool(pool_info);
        ite = context.visibility_buffers.insert_or_assign(buffer.address(), VisibilityBuffer{ buffer.address(), entries, query_pool, pool_size, {} }).first;
    } else {
        // same pool, the guest may use a smaller or equal range of it
        ite->second.size = std::min(entries, ite->second.pool_size - visibility::spare_slots);
    }

    if (context.is_in_query && context.current_visibility_buffer != &ite->second) {
        context.render_cmd.endQuery(context.current_visibility_buffer->query_pool, context.running_query_slot);
        context.is_in_query = false;
    }
    context.current_visibility_buffer = &ite->second;
}

// Both faces only store their state here: a query is begun (and ended) by the draws, see activate_visibility in scene.cpp
void sync_visibility_index(VKContext &context, bool enable, uint32_t index, bool is_increment) {
    context.current_query_idx = enable ? static_cast<int>(index) : -1;
    context.is_query_op_increment = is_increment;
}

void sync_visibility_index_back(VKContext &context, bool enable, uint32_t index, bool is_increment) {
    context.back_query_idx = enable ? static_cast<int>(index) : -1;
    context.back_query_op_increment = is_increment;
}

void refresh_pipeline(VKContext &context) {
    context.refresh_pipeline = true;
}

} // namespace renderer::vulkan
