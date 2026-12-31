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

#include <renderer/program_source.h>
#include <renderer/vulkan/functions.h>

#include <algorithm>
#include <bit>
#include <xxhash.h>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <iterator>
#include <limits>
#include <span>
#include <unordered_map>
#include <vector>

#include <gxm/functions.h>
#include <mem/functions.h>
#include <renderer/depth_window.h>
#include <renderer/functions.h>
#include <renderer/vulkan/gxm_to_vulkan.h>
#include <renderer/vulkan/stencil_dynamic.h>
#include <renderer/vulkan/uniform_slack.h>
#include <renderer/vulkan/vertex_stream.h>
#include <shader/fetch_lift.h>
#include <shader/hint_use.h>
#include <shader/spirv_recompiler.h>
#include <shader/uniform_block.h>
#include <shader/vertex_pull.h>

#include <config/state.h>
#include <spdlog/fmt/bin_to_hex.h>

#include <util/log.h>
#if ECV_ORACLE
#include <ecv_gpu_trace.h>
#include <ecv_read_watch.h> // oracle: guest memory read/write watch (debug builds only)
#endif
#if ECV_LAB_PROF
#include <ecv_prof.h>
#endif

#if ECV_ORACLE && defined(__ANDROID__)
#include <android/log.h>
#endif

namespace renderer::vulkan {

// Some shaders index a uniform buffer beyond its declared span. Mirror a small,
// bounded amount of adjacent guest data only for buffers identified by analysis.
constexpr uint32_t uniform_slack_window = 16 * 1024;

static void copy_uniform_slack(VKContext &context, MemState &mem, const Address address, const uint32_t declared) {
#if ECV_ORACLE
    if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_NO_SLACK))
        return;
#endif
    VKState &state = context.state;
    const auto mapping = state.mapped_memories.lower_bound(address);
    if (mapping == state.mapped_memories.end() || address < mapping->first)
        return;

    const vkutil::Buffer *buffer = std::get_if<vkutil::Buffer>(&mapping->second.buffer_impl);
    const uint8_t *guest = Ptr<const uint8_t>(address).get(mem);
    if (!buffer || !buffer->mapped_data || !guest)
        return;

    const uint64_t mapping_offset = static_cast<uint64_t>(address) - mapping->first;
    if (mapping_offset > mapping->second.size)
        return;

    const auto copy_range = uniform_slack_copy_range(address, declared,
        mapping->second.size - mapping_offset, state.surface_cache.color_surface_limit(address), uniform_slack_window);
    if (!copy_range)
        return;

    uint8_t *mirror = reinterpret_cast<uint8_t *>(buffer->mapped_data) + mapping_offset;
    std::memcpy(mirror + copy_range->offset, guest + copy_range->offset, static_cast<size_t>(copy_range->size));
}

// The part of a uniform buffer that the draw brings to its program (shader/draw_constants.h) goes into the info block
template <typename Block>
static void take_draw_constants(VKContext &context, MemState &mem, Block &block, const bool vertex_shader, const int block_num, const shader::DrawConstants::Part &part, const Address data, const bool gpu_written) {
    // the program drops the two low bits of the addresses it computes
    const uint64_t from = static_cast<uint64_t>(data & ~3u) + part.from;
    const std::optional<GuestSpan> span = context.state.mapping_span_at(data);
    const uint32_t size = span && from < span->end ? static_cast<uint32_t>(std::min<uint64_t>(part.size, span->end - from)) : 0;
    if (size != 0) {
        block.set_constants(part.offset, Ptr<const uint8_t>(static_cast<Address>(from)).get(mem), size);
        if (gpu_written)
            context.gpu_constants.push_back({ vertex_shader, static_cast<Address>(from), size, part.offset });
    }
    block.clear_constants(part.offset + size, part.size - size);
    context.constants_set[vertex_shader ? 0 : 1] |= 1u << block_num;
}

// The constants of the draw are complete: the parts of buffers the game never set are zero
template <typename Block>
static void finish_draw_constants(VKContext &context, Block &block, const bool vertex_shader, const shader::DrawConstants &constants) {
    if (constants.size != 0) {
        for (size_t i = 0; i < constants.parts.size(); i++) {
            if (constants.parts[i].size != 0 && !(context.constants_set[vertex_shader ? 0 : 1] & (1u << i)))
                block.clear_constants(constants.parts[i].offset, constants.parts[i].size);
        }
    }
    block.set_constants_size(constants.size);
}

// What the GPU wrote itself is only in the mapping: it copies it into the block of this draw. True: the block differs from what the CPU knows
static bool copy_gpu_constants(VKContext &context, const vkutil::HostRingBuffer &ring, const bool vertex_shader, const uint32_t constants_offset) {
    if (std::none_of(context.gpu_constants.begin(), context.gpu_constants.end(), [&](const VKContext::GpuConstants &part) { return part.vertex_shader == vertex_shader; }))
        return false;
    vkutil::sync::Batch before;
    before.global(vkutil::sync::S::eAllCommands, vkutil::sync::A::eMemoryWrite, vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferRead);
    before.flush(context.prerender_cmd);
    for (const VKContext::GpuConstants &part : context.gpu_constants) {
        if (part.vertex_shader != vertex_shader)
            continue;
        const auto [buffer, offset] = context.state.get_matching_mapping(Ptr<void>(part.address));
        if (buffer)
            context.prerender_cmd.copyBuffer(buffer, ring.handle(), vk::BufferCopy{ .srcOffset = offset, .dstOffset = ring.data_offset + constants_offset + part.offset, .size = part.size });
    }
    vkutil::sync::Batch after;
    after.global(vkutil::sync::S::eTransfer, vkutil::sync::A::eTransferWrite,
        vertex_shader ? vkutil::sync::S::eVertexShader : vkutil::sync::S::eFragmentShader, vkutil::sync::A::eUniformRead);
    after.flush(context.prerender_cmd);
    return true;
}

void set_uniform_buffer(VKContext &context, MemState &mem, const ShaderProgram *program, const bool vertex_shader, const int block_num, const int size, Ptr<uint8_t> data) {
    auto offset = program->uniform_buffer_data_offsets.at(block_num);
    if (offset == static_cast<std::uint32_t>(-1)) {
        return;
    }

    const uint32_t data_size_upload = std::min<uint32_t>(size, program->uniform_buffer_sizes.at(block_num) * 4);
#if ECV_ORACLE
    if (ecv::oracle::gpu::draws_enabled())
        ecv::oracle::gpu::ub_bind(vertex_shader, block_num, data.address(), std::min<uint32_t>(size, program->uniform_buffer_sizes.at(block_num) * 4));
    if (ecv::oracle::gpu::uniforms_enabled() && data.address())
        ecv::oracle::gpu::ub_data(vertex_shader, block_num, data.address(), std::min<uint32_t>(size, program->uniform_buffer_sizes.at(block_num) * 4), data.get(mem));
#endif
    if (context.state.features.enable_memory_mapping) {
        // a long buffer ends at the latest where a picture of the GPU begins: its bytes are not the program's data
        const bool long_buffer = data_size_upload >= PieceCopies::long_buffer;
        uint32_t reach = data_size_upload;
        PieceCopies::PictureReach in_picture;
        if (long_buffer) {
            const VKSurfaceCache &surfaces = context.state.surface_cache;
            if (const Address limit = surfaces.color_surface_limit(data.address()); limit > data.address()) {
                reach = std::min(reach, limit - data.address());
            } else if (const uint64_t end = surfaces.color_surface_end(data.address()); end <= std::numeric_limits<Address>::max()) {
                in_picture = PieceCopies::picture_reach(data.address(), reach, end, surfaces.color_surface_limit(static_cast<Address>(end)));
            }
        }
        const bool aliases_surface = context.state.surface_cache.sync_surface_for_gpu_read(data.address(), in_picture.picture != 0 ? in_picture.picture : reach);
        // Such a length says how far the program could reach, not what it reads or writes. Constants the GPU made go a slower way: only
        // the bytes the draw takes out of a long buffer count, and only the begin of one that is written to
        const shader::DrawConstants::Part &taken = program->constants.parts[block_num];
        const bool shader_written = long_buffer ? context.stored_spans.touches(uint64_t{ data.address() } + taken.from, taken.size)
                                                : context.stored_spans.touches(data.address(), reach);
        if (program->stores_buffers)
            context.stored_spans.add(data.address(), std::min(reach, PieceCopies::long_buffer));

        if (const shader::DrawConstants &constants = program->constants; constants.size != 0 && constants.parts[block_num].size != 0) {
            if (vertex_shader)
                take_draw_constants(context, mem, context.curr_vert_ublock, true, block_num, constants.parts[block_num], data.address(), aliases_surface || shader_written);
            else
                take_draw_constants(context, mem, context.curr_frag_ublock, false, block_num, constants.parts[block_num], data.address(), aliases_surface || shader_written);
        }
        // nothing of the buffer is read from memory: no mirror of it, and its address does not change the block
        if ((program->constants.whole & (1u << block_num)) && !shader_written) {
            if (vertex_shader)
                context.curr_vert_ublock.set_buffer_address(block_num, 0);
            else
                context.curr_frag_ublock.set_buffer_address(block_num, 0);
            return;
        }

        if (!aliases_surface && context.state.mapping_method == MappingMethod::DoubleBuffer
            && (long_buffer || program->stores_buffers || context.state.buffer_trapping.pieces.holds(data.address(), reach))) {
            context.state.buffer_trapping.bring_pieces(data.address(), reach, program->stores_buffers, mem);
        } else if (aliases_surface && in_picture.behind != 0 && context.state.mapping_method == MappingMethod::DoubleBuffer) {
            context.state.buffer_trapping.bring_pieces(data.address() + in_picture.picture, in_picture.behind, program->stores_buffers, mem);
        } else if (!aliases_surface && context.state.mapping_method == MappingMethod::DoubleBuffer) {
            TrappedBuffer *oracle_ub = context.state.buffer_trapping.access_buffer(data.address(), reach, mem, false, true);
#if ECV_ORACLE
            if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_UB_CHECK) && oracle_ub && oracle_ub->mapped_location && oracle_ub->size)
                ecv::oracle::gpu::mirror_check(vertex_shader ? "uv" : "uf", data.address(), std::min<uint32_t>(oracle_ub->size, reach),
                    oracle_ub->mapped_location, data.get(mem));
            if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_MIRROR_VERIFY) && oracle_ub && oracle_ub->size)
                ecv::oracle::gpu::mirror_note(vertex_shader ? "uv" : "uf", data.address(), std::min<uint32_t>(oracle_ub->size, reach), oracle_ub->mapped_location);
#else
            (void)oracle_ub;
#endif
            if (block_num >= 0 && block_num < 32
                && (program->dynamic_uniform_buffers & (1u << block_num)) && !context.state.has_shader_store)
                copy_uniform_slack(context, mem, data.address(), reach);
        }

        uint64_t buffer_address = context.state.get_matching_device_address(data.address());
#if ECV_ORACLE
        if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_UB_SNAPSHOT) && data.address()) {
            // debug A/B: give the GPU a private per-draw snapshot of the uniform data (+16 KiB slack)
            static vkutil::Buffer *oracle_ring = nullptr;
            static uint64_t oracle_ring_addr = 0;
            static uint32_t oracle_cursor = 0;
            static uint64_t oracle_renderer = 0;
            constexpr uint32_t oracle_cap = 96u * 1024 * 1024;
            if (oracle_ring && oracle_renderer != context.state.identity) {
                // A later session in this process has a new device; the old ring died with
                // the old allocator (its wrapper is dropped, never freed through it) (B151).
                oracle_ring = nullptr;
                oracle_cursor = 0;
            }
            if (!oracle_ring) {
                oracle_renderer = context.state.identity;
                oracle_ring = new vkutil::Buffer(oracle_cap + 64 * 1024);
                constexpr vma::AllocationCreateInfo oracle_alloc = {
                    .flags = vma::AllocationCreateFlagBits::eHostAccessRandom | vma::AllocationCreateFlagBits::eMapped,
                    .usage = vma::MemoryUsage::eAutoPreferHost,
                    .requiredFlags = vk::MemoryPropertyFlagBits::eHostCoherent,
                };
                oracle_ring->init_buffer(vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress, oracle_alloc);
                oracle_ring_addr = context.state.device.getBufferAddress(vk::BufferDeviceAddressInfo{ .buffer = oracle_ring->buffer });
            }
            auto oracle_map = context.state.mapped_memories.lower_bound(data.address());
            if (oracle_map != context.state.mapped_memories.end() && data.address() < oracle_map->first + oracle_map->second.size) {
                const uint32_t remaining = oracle_map->first + oracle_map->second.size - data.address();
                const uint32_t copy_size = std::min<uint32_t>(remaining, reach + 16 * 1024);
                if (oracle_cursor + copy_size > oracle_cap)
                    oracle_cursor = 0;
                std::memcpy(reinterpret_cast<uint8_t *>(oracle_ring->mapped_data) + oracle_cursor, data.get(mem), copy_size);
                buffer_address = oracle_ring_addr + oracle_cursor;
                oracle_cursor = (oracle_cursor + copy_size + 255u) & ~255u;
            }
        }
#endif

        if (vertex_shader) {
            context.curr_vert_ublock.set_buffer_address(block_num, buffer_address);
        } else {
            context.curr_frag_ublock.set_buffer_address(block_num, buffer_address);
        }
    } else {
        const uint32_t offset_start_upload = offset * 4;
        // copied for every draw: more than this of a buffer that is declared without an end would stop the game
        const uint32_t copied_size = std::min(data_size_upload, 2 * PieceCopies::long_buffer);

        if (vertex_shader) {
            if (!context.vertex_uniform_storage_allocated) {
                // Allocate a region for it. Don't worry though, when the shader program is changed
                context.vertex_uniform_stream_ring_buffer.allocate(program->max_total_uniform_buffer_storage * 4);
                context.vertex_uniform_storage_allocated = true;
            }

            context.vertex_uniform_stream_ring_buffer.copy(context.prerender_cmd, copied_size, data.get(mem), offset_start_upload);
            buffer_store::note_block(context.draw_store_blocks, { data.address(), copied_size, offset_start_upload, 0, buffer_store::Vertex, block_num });
#if ECV_LAB_PROF
            ecv::oracle::prof::count(ecv::oracle::prof::C_uniform_upload_bytes, copied_size);
#endif
        } else {
            if (!context.fragment_uniform_storage_allocated) {
                // Allocate a region for it. Don't worry though, when the shader program is changed
                context.fragment_uniform_stream_ring_buffer.allocate(program->max_total_uniform_buffer_storage * 4);
                context.fragment_uniform_storage_allocated = true;
            }

            context.fragment_uniform_stream_ring_buffer.copy(context.prerender_cmd, copied_size, data.get(mem), offset_start_upload);
            buffer_store::note_block(context.draw_store_blocks, { data.address(), copied_size, offset_start_upload, 0, buffer_store::Fragment, block_num });
#if ECV_LAB_PROF
            ecv::oracle::prof::count(ecv::oracle::prof::C_uniform_upload_bytes, copied_size);
#endif
        }
    }
}

void mid_scene_flush(VKContext &context, const SceGxmNotification notification, bool force_submit) {
    // two cases :
    // notification.addr is 0: this means that the mid scene flush must be used as a barrier in the renderpass
    // notification.addr is not 0: this means the app is waiting for this part to be finished to re-use the resources

    // Note: however, when testing, the barrier inside a pipeline does not work (or not entirely, depending on the GPU)
    // maybe because I'm writing using buffer device addresses, not sure...
    // so for the time being always restart the render pass
    // const bool restart_render_pass = notification.address.address() != 0;
    const bool restart_render_pass = true;
    context.state.buffer_trapping.copies.begin_scene();

#if ECV_ORACLE
    ecv::oracle::gpu::rp_reason("mid_scene_flush");
#endif
#if ECV_LAB_PROF
    ecv::oracle::prof::pass_reason(ecv::oracle::prof::PR_MID_SCENE_FLUSH);
#endif
    if (restart_render_pass && context.in_renderpass)
        context.stop_render_pass();

    // in case there is no notification, this will happen in the render pass
    {
        // shader stores through device addresses cannot be attributed to a tracked buffer: explicit global dependency
        vkutil::sync::Batch batch;
        batch.global(vkutil::sync::S::eVertexShader, vkutil::sync::A::eShaderWrite,
            vkutil::sync::S::eVertexInput, vkutil::sync::A::eVertexAttributeRead);
        // the vertex shader also reads the streams it pulls itself
        batch.global(vkutil::sync::S::eVertexShader, vkutil::sync::A::eShaderWrite,
            vkutil::sync::S::eVertexShader, vkutil::sync::A::eShaderRead);
        batch.flush(context.render_cmd);
    }

    if (restart_render_pass) {
        SceGxmNotification empty_notification = { Ptr<uint32_t>(0), 0 };
        const bool submit = force_submit || notification.address.address() != 0;
        context.stop_recording(notification, empty_notification, submit);
        context.start_recording();
        context.scene_timestamp++;
        context.scene_has_drawn = false;
    }
}

// when needed, how many descriptor sets of the given size we allocate for each frame at once
static constexpr uint32_t DESCRIPTOR_PACK_SIZE = 64;

// The set of the running frame that holds these textures; it is written only when no set does yet
static vk::DescriptorSet texture_set(VKContext &context, const bool is_vertex, const uint16_t count, const gxp::TextureInfo &used, const vk::DescriptorImageInfo *textures) {
    if (count == 0)
        return context.empty_set;

    VKState &state = context.state;
    // some default sampler in case a slot has never been set and we read a slot with higher idx
    const vk::DescriptorImageInfo default_image_info{
        .sampler = state.default_image.sampler,
        .imageView = state.default_image.view,
        .imageLayout = vk::ImageLayout::eGeneral
    };
    std::array<vk::DescriptorImageInfo, 16> infos;
    std::array<BoundTexture, 16> bound;
    for (uint32_t i = 0; i < count; i++) {
        infos[i] = (used[i] && textures[i].sampler) ? textures[i] : default_image_info;
        bound[i] = BoundTexture(std::bit_cast<uint64_t>(infos[i].sampler), std::bit_cast<uint64_t>(infos[i].imageView), static_cast<uint32_t>(infos[i].imageLayout));
    }

    TextureSets<vk::DescriptorSet> &sets = is_vertex ? state.frame().vert_descriptors[count - 1] : state.frame().frag_descriptors[count - 1];
    TextureSets<vk::DescriptorSet>::Result found;
    if (!sets.find(bound.data(), found)) {
        // no set left in this frame: create a bunch of new ones for this specific layout
        vk::DescriptorPoolSize pool_size{
            .type = vk::DescriptorType::eCombinedImageSampler,
            .descriptorCount = count * DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING
        };

        vk::DescriptorPoolCreateInfo descriptor_pool_info{
            .maxSets = DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING
        };
        descriptor_pool_info.setPoolSizes(pool_size);

        vk::DescriptorPool descriptor_pool = state.device.createDescriptorPool(descriptor_pool_info);
        state.frame_descriptor_pools.push_back(descriptor_pool);

        // allocate all the descriptor sets
        const vk::DescriptorSetLayout set_layout = is_vertex ? state.pipeline_cache.vertex_textures_layout[count] : state.pipeline_cache.fragment_textures_layout[count];
        std::vector<vk::DescriptorSetLayout> layouts(DESCRIPTOR_PACK_SIZE * MAX_FRAMES_RENDERING, set_layout);
        vk::DescriptorSetAllocateInfo descr_set_info{
            .descriptorPool = descriptor_pool
        };
        descr_set_info.setSetLayouts(layouts);
        const auto descriptor_sets = state.device.allocateDescriptorSets(descr_set_info);

        // distribute them among all frames
        for (int frame_idx = 0; frame_idx < MAX_FRAMES_RENDERING; frame_idx++) {
            FrameObject &frame = state.frames[frame_idx];
            (is_vertex ? frame.vert_descriptors : frame.frag_descriptors)[count - 1].add(descriptor_sets.data() + frame_idx * DESCRIPTOR_PACK_SIZE, DESCRIPTOR_PACK_SIZE, count);
        }
        sets.find(bound.data(), found);
    }

    if (found.write) {
        std::array<vk::WriteDescriptorSet, 16> writes;
        for (uint32_t i = 0; i < count; i++) {
            writes[i] = vk::WriteDescriptorSet{
                .dstSet = found.set,
                .dstBinding = i,
                .dstArrayElement = 0,
                .descriptorType = vk::DescriptorType::eCombinedImageSampler,
            };
            writes[i].setImageInfo(infos[i]);
        }
        state.device.updateDescriptorSets(count, writes.data(), 0, nullptr);
#if ECV_LAB_PROF
        if (ecv::oracle::prof::on())
            ecv::oracle::prof::descriptor_set_written(is_vertex, XXH3_64bits(infos.data(), sizeof(infos[0]) * count));
#endif
    }
    return found.set;
}

static void draw_bind_descriptors(VKContext &context, MemState &mem) {
#if ECV_LAB_PROF
    const ecv::oracle::prof::Timer prof_timer(ecv::oracle::prof::C_descriptor_ns);
#endif
    VKState &state = context.state;

    std::array<vk::DescriptorSet, 4> descriptors;
    descriptors[0] = context.global_set;
    descriptors[1] = context.rendertarget_set;

    const uint16_t vertex_textures_count = context.record.vertex_program.get(mem)->renderer_data->texture_count;
    const uint16_t fragment_texture_count = context.record.fragment_program.get(mem)->renderer_data->texture_count;
    // texture_count is the highest used unit + 1: a unit inside that range the program does not sample is not synced for this draw,
    // so its context entry may name an image view or sampler destroyed long ago (texture cache eviction, surface cache) and must
    // not be written into the set (B158: a stale view in such a gap is invalid usage; the Mali driver faulted on it)
    const gxp::TextureInfo vertex_textures_used = context.record.vertex_program.get(mem)->renderer_data->textures_used;
    const gxp::TextureInfo fragment_textures_used = context.record.fragment_program.get(mem)->renderer_data->textures_used;

    vk::PipelineLayout pipeline_layout = state.pipeline_cache.pipeline_layouts[vertex_textures_count][fragment_texture_count];

    // try to use last descriptor if it still matches
    const uint32_t vert_used_mask = static_cast<uint32_t>(vertex_textures_used.to_ulong());
    const uint32_t frag_used_mask = static_cast<uint32_t>(fragment_textures_used.to_ulong());
    bool need_vert_descr = (vertex_textures_count != context.last_vert_texture_count) || vert_used_mask != context.last_vert_textures_used;
    bool need_frag_descr = (fragment_texture_count != context.last_frag_texture_count) || frag_used_mask != context.last_frag_textures_used;
    context.last_vert_textures_used = vert_used_mask;
    context.last_frag_textures_used = frag_used_mask;

    context.last_vert_texture_count = vertex_textures_count;
    context.last_frag_texture_count = fragment_texture_count;

    if (need_vert_descr)
        context.last_vert_texture_descriptor = texture_set(context, true, vertex_textures_count, vertex_textures_used, context.vertex_textures);
    descriptors[2] = context.last_vert_texture_descriptor;
    if (need_frag_descr)
        context.last_frag_texture_descriptor = texture_set(context, false, fragment_texture_count, fragment_textures_used, context.fragment_textures);
    descriptors[3] = context.last_frag_texture_descriptor;

    BoundSets<vk::DescriptorSet> next{ .sets = descriptors, .offset_count = state.features.enable_memory_mapping ? 2U : 4U, .vertex_textures = vertex_textures_count, .fragment_textures = fragment_texture_count };
    // GXMRenderVertUniformBlock, GXMRenderFragUniformBlock
    next.offsets[0] = context.vertex_info_uniform_buffer.data_offset;
    next.offsets[1] = context.fragment_info_uniform_buffer.data_offset;
    // vertex ssbo, fragment ssbo
    if (next.offset_count == 4) {
        next.offsets[2] = context.vertex_uniform_stream_ring_buffer.data_offset;
        next.offsets[3] = context.fragment_uniform_stream_ring_buffer.data_offset;
    }

    const auto range = context.bound_descriptors_valid ? context.bound_descriptors.changed(next) : BoundSets<vk::DescriptorSet>::Range{ 0, 4 };
    if (range.count == 0)
        return;

    context.render_cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipeline_layout, range.first,
        range.count, next.sets.data() + range.first, range.first == 0 ? next.offset_count : 0, next.offsets.data());
    context.bound_descriptors_valid = true;
    context.bound_descriptors = next;
#if ECV_LAB_PROF
    if (ecv::oracle::prof::on()) {
        uint64_t prof_sets[4];
        for (size_t i = 0; i < 4; i++)
            prof_sets[i] = reinterpret_cast<uint64_t>(static_cast<VkDescriptorSet>(descriptors[i]));
        ecv::oracle::prof::bind_descriptors(reinterpret_cast<uint64_t>(static_cast<VkCommandBuffer>(context.render_cmd)),
            reinterpret_cast<uint64_t>(static_cast<VkPipelineLayout>(pipeline_layout)), prof_sets, next.offsets.data(), next.offset_count);
    }
#endif
}

// highest index of an index buffer (the vertex extent of the draw)
static uint32_t scan_max_index(const void *indices, SceGxmIndexFormat format, size_t count) {
#if ECV_LAB_PROF
    const ecv::oracle::prof::Timer prof_timer(ecv::oracle::prof::C_max_index_ns);
    ecv::oracle::prof::count(ecv::oracle::prof::C_max_index_scans);
    ecv::oracle::prof::count(ecv::oracle::prof::C_max_index_bytes, count * (format == SCE_GXM_INDEX_FORMAT_U16 ? 2 : 4));
#endif
    return gxm::max_draw_index(indices, format, count);
}

// What bind_vertex_streams derives from the vertex program alone (its attributes and streams never change): computed on the first draw
// that uses the program and kept with its renderer data. Without memory mapping a stream with misaligned attributes is repacked to an
// aligned layout when it is uploaded.
struct VertexStreamLayout {
    bool memory_mapping = false;
    int max_stream_idx = 0; // highest stream index read by the shader + 1
    std::array<std::vector<VertexAttributeRange>, SCE_GXM_MAX_VERTEX_STREAMS> attribute_ranges;
    std::array<std::vector<VertexFetchAttribute>, SCE_GXM_MAX_VERTEX_STREAMS> fetch_attributes;
    // some attribute of the stream is read by the vertex shader / is fetched by the vertex input
    std::array<bool, SCE_GXM_MAX_VERTEX_STREAMS> pulled{};
    std::array<bool, SCE_GXM_MAX_VERTEX_STREAMS> fetched{};
    // the vertex input can fetch the stream only from a multiple of this
    std::array<uint32_t, SCE_GXM_MAX_VERTEX_STREAMS> alignment{};
    std::array<RealignedVertexLayout, SCE_GXM_MAX_VERTEX_STREAMS> realigned;
};

static const VertexStreamLayout &vertex_stream_layout(VertexProgram &vkvert, const SceGxmVertexProgram &vertex_program, bool memory_mapping, bool computed) {
    if (vkvert.stream_layout && vkvert.stream_layout->memory_mapping == memory_mapping)
        return *vkvert.stream_layout;

    auto layout = std::make_shared<VertexStreamLayout>();
    layout->memory_mapping = memory_mapping;
    int max_stream_idx = -1;
    for (const SceGxmVertexAttribute &attribute : vertex_program.attributes) {
        if (!vkvert.attribute_infos.contains(attribute.regIndex))
            continue;
        max_stream_idx = std::max<int>(max_stream_idx, attribute.streamIndex);
        if (memory_mapping && shader::vertex_attribute_is_pulled(attribute, vertex_program.streams)) {
            layout->pulled[attribute.streamIndex] = true;
            continue;
        }
        // the compute shader of the program reads all of them itself, the vertex shader does not
        if (computed)
            layout->pulled[attribute.streamIndex] = true;
        layout->fetched[attribute.streamIndex] = true;
        const uint32_t component_size = gxm::attribute_format_size(static_cast<SceGxmAttributeFormat>(attribute.format));
        layout->attribute_ranges[attribute.streamIndex].push_back({ attribute.offset, component_size * attribute.componentCount });
        layout->fetch_attributes[attribute.streamIndex].push_back({ attribute.offset, component_size * attribute.componentCount, component_size });
    }
    layout->max_stream_idx = max_stream_idx + 1;
    for (int i = 0; i < layout->max_stream_idx; i++)
        layout->alignment[i] = vertex_stream_alignment(layout->fetch_attributes[i]);
    if (!memory_mapping) {
        for (int i = 0; i < layout->max_stream_idx; i++)
            layout->realigned[i] = make_realigned_vertex_layout(i < static_cast<int>(vertex_program.streams.size()) ? vertex_program.streams[i].stride : 0, layout->fetch_attributes[i]);
    }
    vkvert.stream_layout = std::move(layout);
    return *vkvert.stream_layout;
}

// A GPU whose vertex stage cannot write memory (every Mali): a vertex program that stores runs as a compute shader as well, once for
// each index, ahead of the passes of the scene. Its draw goes on without the stores. The console has the vertices of a scene computed
// before the first pixel too, and a game that reads them waits for another scene.
static void compute_vertices(VKContext &context, MemState &mem, const SceGxmVertexProgram &vertex_program, const uint64_t indices, const uint32_t count, const uint32_t instance_count, const SceGxmIndexFormat format) {
    VKState &state = context.state;
    const uint16_t texture_count = vertex_program.renderer_data->texture_count;
    const PipelineCache::ComputedVertices program = state.pipeline_cache.retrieve_computed_vertices(vertex_program, context.shader_hints, mem);
    if (!program.pipeline || indices == 0)
        return;

    namespace sync = vkutil::sync;
    // after the draws that still read the vertices of the last time, the uploads, and the programs before this one
    sync::Batch before;
    before.global(sync::S::eTransfer | sync::S::eComputeShader | sync::S::eVertexInput | sync::S::eVertexShader, sync::A::eTransferWrite | sync::A::eShaderWrite,
        sync::S::eComputeShader, sync::A::eShaderRead | sync::A::eShaderWrite | sync::A::eUniformRead);
    before.flush(context.prerender_cmd);

    context.prerender_cmd.bindPipeline(vk::PipelineBindPoint::eCompute, program.pipeline);
    const std::array<uint32_t, 4> offsets{ context.vertex_info_uniform_buffer.data_offset, context.fragment_info_uniform_buffer.data_offset };
    context.prerender_cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, program.layout, 0, 1, &context.global_set, 2, offsets.data());
    if (texture_count != 0)
        context.prerender_cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, program.layout, 2, 1, &context.last_vert_texture_descriptor, 0, nullptr);

    shader::ComputedVerticesConstants constants{ .indices = indices, .index_count = count, .wide = format == SCE_GXM_INDEX_FORMAT_U32 };
    const uint64_t total = uint64_t{ count } * instance_count;
    const uint64_t most = uint64_t{ state.physical_device_properties.limits.maxComputeWorkGroupCount[0] } * shader::COMPUTED_VERTICES_GROUP;
    for (uint64_t first = 0; first < total; first += most) {
        const uint64_t part = std::min(total - first, most);
        constants.first = static_cast<uint32_t>(first);
        constants.end = static_cast<uint32_t>(first + part);
        context.prerender_cmd.pushConstants(program.layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(constants), &constants);
        context.prerender_cmd.dispatch(static_cast<uint32_t>((part + shader::COMPUTED_VERTICES_GROUP - 1) / shader::COMPUTED_VERTICES_GROUP), 1, 1);
    }
    context.vertices_computed = true;
}

// max_index: known for the double buffer (its index buffer trap caches it); the other mapped methods scan the index buffer only when a
// stream is copied (outside mapped memory): the vertex extent is needed for that copy alone
//
// The attributes Vulkan cannot fetch (stride or offset not a multiple of the component size, shader::vertex_attribute_is_pulled) are
// read by the vertex shader from the guest memory itself (the vertex pulling, only with memory mapping): this stores where each such
// stream is and how many bytes of it can be read (the stream info of the vertex render block, uploaded with the draw's uniforms)
static bool bind_vertex_streams(VKContext &context, MemState &mem, uint32_t instance_count, uint32_t max_index,
    const void *indices, SceGxmIndexFormat index_format, size_t index_count) {
    GxmRecordState &state = context.record;
    const SceGxmVertexProgram &vertex_program = *state.vertex_program.get(mem);
    VertexProgram *vkvert = vertex_program.renderer_data.get();
    const bool memory_mapping = context.state.features.enable_memory_mapping;

    const VertexStreamLayout &layout = vertex_stream_layout(*vkvert, vertex_program, memory_mapping, vkvert->stores_buffers && context.state.features.compute_vertex_stores());
    const int max_stream_idx = layout.max_stream_idx;
    const auto &stream_attribute_ranges = layout.attribute_ranges;
    const auto &fetch_attributes = layout.fetch_attributes;
    const auto &pulled = layout.pulled;
    const auto &fetched = layout.fetched;
#if ECV_ORACLE && defined(__ANDROID__)
    {
        // lab: how much of the vertices the shaders read by themselves (render thread only)
        static uint64_t draws, vertices, pulling_draws, pulling_vertices;
        const bool pulls = std::any_of(pulled.begin(), pulled.end(), [](const bool stream) { return stream; });
        draws++;
        vertices += index_count * instance_count;
        pulling_draws += pulls;
        pulling_vertices += pulls ? index_count * instance_count : 0;
        if (draws == 20000) {
            __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "vertices read by shaders: %.1f%% of draws, %.1f%% of vertices", pulling_draws * 100.0 / draws, pulling_vertices * 100.0 / std::max<uint64_t>(vertices, 1));
            draws = vertices = pulling_draws = pulling_vertices = 0;
        }
    }
#endif
    const auto &realigned = layout.realigned;

    // With memory mapping the HLE sends the streams without their length (the GPU reads them in place): the extent is derived here when it
    // is needed, i.e. always for the double buffer (its mirror copy) and, with the zero-copy methods, when a stream is copied instead of
    // read in place because it does not start in mapped memory (uploaded below)
    const bool double_buffer = context.state.mapping_method == MappingMethod::DoubleBuffer;
    // begins where this GPU cannot fetch it: an aligned copy is fetched. Not of vertices that a program may have computed: only the
    // mapping has those (the double buffer knows which ones they are)
    const auto begins_odd = [&](const int i) {
        return memory_mapping && !context.state.fetches_unaligned_vertices && state.vertex_streams[i].data && fetched[i]
            && (double_buffer || !context.state.has_shader_store)
            && vertex_stream_needs_aligned_copy(state.vertex_streams[i].data.address(), state.vertex_streams[i].size, layout.alignment[i]);
    };
    std::array<bool, SCE_GXM_MAX_VERTEX_STREAMS> aligned_copy{};
    bool extent_needed = false;
    if (memory_mapping && !double_buffer) {
        bool copy_all = false;
#if ECV_ORACLE
        copy_all = ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_VB_COPY);
#endif
        for (int i = 0; i < max_stream_idx; i++) {
            if (!state.vertex_streams[i].data)
                continue;
            extent_needed |= copy_all || begins_odd(i) || !context.state.mapping_span_at(state.vertex_streams[i].data.address());
        }
    }
    if (double_buffer || extent_needed) {
        if (!double_buffer)
            max_index = scan_max_index(indices, index_format, index_count);
        for (int i = 0; i < max_stream_idx; i++)
            state.vertex_streams[i].size = 0;

        // same as in SceGxm.cpp
        for (const SceGxmVertexAttribute &attribute : vertex_program.attributes) {
            const SceGxmAttributeFormat attribute_format = static_cast<SceGxmAttributeFormat>(attribute.format);
            const size_t attribute_size = gxm::attribute_format_size(attribute_format) * attribute.componentCount;
            const SceGxmVertexStream &stream = vertex_program.streams[attribute.streamIndex];
            const SceGxmIndexSource index_source = static_cast<SceGxmIndexSource>(stream.indexSource);
            const size_t data_passed_length = gxm::is_stream_instancing(index_source) ? ((instance_count - 1) * stream.stride) : (max_index * stream.stride);
            const size_t data_length = attribute.offset + data_passed_length + attribute_size;
            state.vertex_streams[attribute.streamIndex].size = std::max<size_t>(state.vertex_streams[attribute.streamIndex].size, data_length);
        }
    }
    if (!double_buffer) {
        for (int i = 0; i < max_stream_idx; i++)
            aligned_copy[i] = begins_odd(i);
    }
    if (double_buffer) {
        for (int i = 0; i < max_stream_idx; i++) {
            if (state.vertex_streams[i].data) {
                // vertices that a program has computed: the guest's memory has older ones
                if (BufferTrapping &trapping = context.state.buffer_trapping; trapping.pieces.holds(state.vertex_streams[i].data.address(), static_cast<uint32_t>(state.vertex_streams[i].size))) {
                    trapping.bring_pieces(state.vertex_streams[i].data.address(), static_cast<uint32_t>(state.vertex_streams[i].size), false, mem);
                    continue;
                }
                aligned_copy[i] = begins_odd(i);
                if (aligned_copy[i])
                    continue;
                // on the PS Vita, shader stores are used most of the time to write to a vertex buffer
                TrappedBuffer *oracle_tb = context.state.buffer_trapping.access_buffer(state.vertex_streams[i].data.address(), static_cast<uint32_t>(state.vertex_streams[i].size), mem, context.state.has_shader_store);
#if ECV_ORACLE
                if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_UB_CHECK) && oracle_tb && oracle_tb->mapped_location && oracle_tb->size)
                    ecv::oracle::gpu::mirror_check("vb", state.vertex_streams[i].data.address(), std::min<uint32_t>(oracle_tb->size, static_cast<uint32_t>(state.vertex_streams[i].size)),
                        oracle_tb->mapped_location, state.vertex_streams[i].data.cast<const uint8_t>().get(mem));
                if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_MIRROR_VERIFY) && oracle_tb && oracle_tb->size)
                    ecv::oracle::gpu::mirror_note("vb", state.vertex_streams[i].data.address(), std::min<uint32_t>(oracle_tb->size, static_cast<uint32_t>(state.vertex_streams[i].size)), oracle_tb->mapped_location);
#else
                (void)oracle_tb;
#endif
            }
        }
    }

    if (max_stream_idx == 0)
        return true;

    bool mapped = memory_mapping;
#if ECV_ORACLE
    if (mapped && ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_VB_COPY))
        mapped = false;
#endif
    // a stream is read from its mapping only when the mapping holds all of it; one outside mapped memory (or running past a
    // mapping's end) is uploaded like an unmapped one, instead of binding no buffer (VUID-vkCmdBindVertexBuffers-pBuffers-04001)
    // or reading past the mapping's buffer
    std::array<bool, SCE_GXM_MAX_VERTEX_STREAMS> from_mapping{};
    // bytes of the mapping from the start of the stream: what the vertex shader may read of a stream that is read in place
    std::array<uint64_t, SCE_GXM_MAX_VERTEX_STREAMS> mapping_room{};
    for (int i = 0; i < max_stream_idx; i++) {
        if (!mapped || !state.vertex_streams[i].data)
            continue;
        const uint64_t start = state.vertex_streams[i].data.address();
        const std::optional<GuestSpan> span = context.state.mapping_span_at(start);
        from_mapping[i] = !aligned_copy[i] && span && start + state.vertex_streams[i].size <= span->end;
        if (from_mapping[i])
            mapping_room[i] = span->end - start;
        if (!from_mapping[i] && (state.vertex_streams[i].size == 0 || start + state.vertex_streams[i].size > std::numeric_limits<Address>::max()
                                    || !is_valid_addr_range(mem, static_cast<Address>(start), static_cast<Address>(start + state.vertex_streams[i].size)))) {
            // no extent known (only the double-buffer mapping derives it) or not guest memory: nothing to upload and nothing mapped to read
            LOG_WARN_ONCE("Skipping draw: vertex stream at {} ({} bytes) is neither in mapped nor in valid guest memory", log_hex(static_cast<uint32_t>(start)),
                state.vertex_streams[i].size);
            return false;
        }
        if (!from_mapping[i] && !aligned_copy[i])
            LOG_WARN_ONCE("Vertex stream at {} ({} bytes) is not inside one mapping: uploaded", log_hex(static_cast<uint32_t>(start)), state.vertex_streams[i].size);
    }
    std::array<bool, SCE_GXM_MAX_VERTEX_STREAMS> restride_streams{};
    std::array<size_t, SCE_GXM_MAX_VERTEX_STREAMS> upload_sizes{};
    std::array<size_t, SCE_GXM_MAX_VERTEX_STREAMS> batch_stream_sizes{};
    size_t batch_stream_count = 0;
    for (int i = 0; i < max_stream_idx; i++) {
        if (!state.vertex_streams[i].data || from_mapping[i])
            continue;

        const uint32_t stride = i < static_cast<int>(vertex_program.streams.size()) ? vertex_program.streams[i].stride : 0;
        // the pipeline (pipeline_cache.cpp) chose its stride by the same rule
        restride_streams[i] = !realigned[i].needed && fetched[i] && should_restride_vertex_stream(memory_mapping, stride, stream_attribute_ranges[i]);
        size_t upload_size = realigned[i].needed
            ? realigned_vertex_stream_size(state.vertex_streams[i].size, stride, realigned[i])
            : restride_streams[i]
            ? restrided_vertex_stream_size(state.vertex_streams[i].size, stride)
            : state.vertex_streams[i].size;
        // the vertex shader reads whole 32-bit words: the last one stays inside the allocation
        if (pulled[i])
            upload_size = (upload_size + 3) & ~static_cast<size_t>(3);
        upload_sizes[i] = upload_size;
        batch_stream_sizes[batch_stream_count++] = upload_size;
    }

    // memory mapping normally uploads no vertex data: create the ring on the first stream that has to be uploaded
    if (batch_stream_count > 0 && !context.vertex_stream_ring_buffer.handle())
        context.vertex_stream_ring_buffer.create();
    if (batch_stream_count > 0 && !vertex_stream_batch_fits(
                       context.vertex_stream_ring_buffer.cursor_bytes(),
                       context.vertex_stream_ring_buffer.capacity_bytes(),
                       context.vertex_stream_ring_buffer.alignment,
                       std::span<const size_t>(batch_stream_sizes.data(), batch_stream_count))) {
        LOG_WARN("Skipping draw: vertex stream allocations exceed available ring capacity");
        return false;
    }

    for (int i = 0; i < max_stream_idx; i++) {
        if (!state.vertex_streams[i].data) {
            // nothing to read: the shader gets no bytes (all zero)
            if (pulled[i]) {
                context.curr_vert_ublock.set_stream_info(i, 0, 0);
                if (!fetched[i]) {
                    context.vertex_stream_buffers[i] = context.state.default_buffer.buffer;
                    context.vertex_stream_offsets[i] = 0;
                }
            }
            continue;
        }

        const uint32_t stride = i < static_cast<int>(vertex_program.streams.size()) ? vertex_program.streams[i].stride : 0;
        if (from_mapping[i]) {
            if (fetched[i]) {
                auto [buffer, offset] = context.state.get_matching_mapping(state.vertex_streams[i].data.cast<void>());

                context.vertex_stream_offsets[i] = offset;
                context.vertex_stream_buffers[i] = buffer;
            }
            if (pulled[i]) {
                context.curr_vert_ublock.set_stream_info(i, context.state.get_matching_device_address(state.vertex_streams[i].data.address()),
                    static_cast<uint32_t>(std::min<uint64_t>(mapping_room[i], 0x7FFFFFFFu)));
            }
            if (!fetched[i]) {
                // no vertex input reads this stream: a buffer that is valid for the bind
                context.vertex_stream_buffers[i] = context.state.default_buffer.buffer;
                context.vertex_stream_offsets[i] = 0;
            }
        } else {
            auto &ring = context.vertex_stream_ring_buffer;
            const uint8_t *stream = state.vertex_streams[i].data.get(mem);
            uint32_t stream_size = state.vertex_streams[i].size;
            if (realigned[i].needed) {
                // no buffer device addresses: repack to an aligned layout (see vertex_stream.h), straight into the ring
                const uint32_t packed_size = static_cast<uint32_t>(upload_sizes[i]);
                ring.allocate(packed_size);
#if ECV_LAB_PROF
                ecv::oracle::prof::count(ecv::oracle::prof::C_vertex_upload_bytes, packed_size);
#endif
                realign_vertex_stream_into(std::span<const uint8_t>(stream, stream_size), stride, fetch_attributes[i], realigned[i], ring.write_ptr());
                ring.flush_written(packed_size);
            } else {
                std::vector<uint8_t> repacked;
                if (restride_streams[i]) {
                    repacked = restride_vertex_stream(std::span<const uint8_t>(stream, stream_size), stride);
                    stream = repacked.data();
                    stream_size = static_cast<uint32_t>(repacked.size());
                }
                ring.allocate(static_cast<uint32_t>(upload_sizes[i]));
                ring.copy(context.prerender_cmd, stream_size, stream);
#if ECV_LAB_PROF
                ecv::oracle::prof::count(ecv::oracle::prof::C_vertex_upload_bytes, stream_size);
#endif
            }
            context.vertex_stream_offsets[i] = ring.data_offset;
            context.vertex_stream_buffers[i] = ring.handle();
            if (pulled[i]) {
                if (!context.vertex_stream_ring_address)
                    context.vertex_stream_ring_address = context.state.device.getBufferAddress(vk::BufferDeviceAddressInfo{ .buffer = ring.handle() });
                context.curr_vert_ublock.set_stream_info(i, context.vertex_stream_ring_address + ring.data_offset, stream_size);
            }
        }

        state.vertex_streams[i].data = nullptr;
        state.vertex_streams[i].size = 0;
    }

    context.render_cmd.bindVertexBuffers(0, max_stream_idx, context.vertex_stream_buffers, context.vertex_stream_offsets);
    return true;
}

// Begin or end the occlusion query so that the next draw counts into the entry of the face it hits (P8). Every activation
// takes a fresh slot of the pool: a slot must not be begun twice between resets, and the CPU adds the slots of an entry up.
static void activate_visibility(VKContext &context, const bool is_back) {
    VisibilityBuffer *buffer = context.current_visibility_buffer;
    const visibility::Face front{ context.current_query_idx, context.is_query_op_increment };
    const visibility::Face back{ context.back_query_idx, context.back_query_op_increment };
    const visibility::Face &face = visibility::effective_face(front, back, is_back, context.record.two_sided == SCE_GXM_TWO_SIDED_ENABLED);
    const bool wanted = buffer != nullptr && face.enabled();
    if (wanted)
        context.visibility_activations_seen++;

    if (context.is_in_query && (!wanted || !(context.running_query_face == face))) {
        context.render_cmd.endQuery(buffer->query_pool, context.running_query_slot);
        context.is_in_query = false;
    }
    if (!wanted || context.is_in_query)
        return;

    const int32_t slot = buffer->scene.begin(static_cast<uint32_t>(face.index), face.increment, buffer->size, buffer->pool_size);
    if (slot < 0) {
        LOG_WARN_ONCE("Visibility entry {} is outside the buffer ({} entries) or the query pool is exhausted: not counted", face.index, buffer->size);
        return;
    }
    context.visibility_max_used_idx = slot;
    const vk::QueryControlFlags control_flags = (face.increment && context.state.gpu_caps.occlusion_query_precise) ? vk::QueryControlFlagBits::ePrecise : vk::QueryControlFlags();
    context.render_cmd.beginQuery(buffer->query_pool, static_cast<uint32_t>(slot), control_flags);
    context.is_in_query = true;
    context.instance_queries++;
    context.running_query_face = face;
    context.running_query_slot = slot;
}

// Two consecutive triangles of an index list that share exactly one edge (two vertex indices, the other vertex differs) cannot overlap, like the
// two triangles of a strip pair: they need no barrier between them (a quad list: 0 1 2, 2 1 3).
template <typename T>
static bool triangle_pair_shares_edge(const T *tri) {
    int shared = 0;
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            shared += tri[a] == tri[3 + b];
    return shared == 2 && tri[0] != tri[1] && tri[1] != tri[2] && tri[0] != tri[2] && tri[3] != tri[4] && tri[4] != tri[5] && tri[3] != tri[5];
}

// render pass self-dependency (dependencies[3] in pipeline_cache.cpp): pixels written by earlier draws (or earlier primitives of a serialised
// draw) -> input attachment read. Recorded inside the pass, so it is an explicit by-region barrier and does not change the tracked image state.
static void fbfetch_self_dependency(VKContext &context) {
    namespace sync = vkutil::sync;
    const sync::Barrier self_dep{ sync::S::eColorAttachmentOutput, sync::S::eFragmentShader, sync::A::eColorAttachmentWrite,
        sync::A::eInputAttachmentRead, vk::ImageLayout::eGeneral, vk::ImageLayout::eGeneral, true };
    sync::Batch batch;
    batch.set_by_region(true);
    const bool ms = context.ms_scene.active;
    batch.explicit_image(ms ? context.ms_scene.color_ms->image : context.current_color_base_image->image, vkutil::color_subresource_range, self_dep);
    if (ms ? context.ms_scene.raw_ms != nullptr : context.current_color_raw_image != nullptr)
        batch.explicit_image(ms ? context.ms_scene.raw_ms->image : context.current_color_raw_image->image, vkutil::color_subresource_range, self_dep);
#if ECV_ORACLE
    if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_FB_NOBARRIER)) {
        // debug A/B: no barrier at all (batch dropped)
    } else {
        if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_FB_NOREGION))
            batch.set_by_region(false);
        batch.flush(context.render_cmd);
    }
#else
    batch.flush(context.render_cmd);
#endif
}

// GXM mask bit (features.use_mask_bit). The mask image is written by mask update draws (fragment stage storage writes) and read
// by the draws of a masked scene: between them the pass instance ends and a barrier orders the accesses (a storage image access
// has no rasterisation order). The restarted instance loads the depth/stencil (the scene-begin clear must not run twice).
static void mask_barrier_outside_pass(VKContext &context, vk::PipelineStageFlags src_stage, vk::AccessFlags src_access) {
    vk::ImageMemoryBarrier barrier{
        .srcAccessMask = src_access,
        .dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite,
        .oldLayout = vk::ImageLayout::eGeneral,
        .newLayout = vk::ImageLayout::eGeneral,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = context.mask_image->image,
        .subresourceRange = vkutil::color_subresource_range
    };
    context.render_cmd.pipelineBarrier(src_stage, vk::PipelineStageFlagBits::eFragmentShader, {}, {}, {}, barrier);
}

static void restart_pass_for_mask(VKContext &context, const std::function<void()> &between) {
    const bool was_in_pass = context.in_renderpass;
    const auto scene_dyn_pass = context.dyn_pass;
    if (was_in_pass) {
        context.dyn_pass.depth_load = context.dyn_pass.stencil_load = true;
        context.stop_render_pass();
    }
    between();
    if (was_in_pass) {
        context.start_render_pass();
        context.dyn_pass = scene_dyn_pass;
    }
}

// The scene's mask starts at the depth/stencil surface's background mask: cleared once the scene first needs it
static void prepare_mask(VKContext &context) {
    restart_pass_for_mask(context, [&] {
        const float value = context.mask_background ? 1.0f : 0.0f;
        vk::ImageMemoryBarrier to_clear{
            .srcAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eShaderWrite,
            .dstAccessMask = vk::AccessFlagBits::eTransferWrite,
            .oldLayout = vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eGeneral,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = context.mask_image->image,
            .subresourceRange = vkutil::color_subresource_range
        };
        context.render_cmd.pipelineBarrier(vk::PipelineStageFlagBits::eFragmentShader, vk::PipelineStageFlagBits::eTransfer, {}, {}, {}, to_clear);
        const vk::ClearColorValue clear{ std::array<float, 4>{ value, value, value, value } };
        context.render_cmd.clearColorImage(context.mask_image->image, vk::ImageLayout::eGeneral, clear, vkutil::color_subresource_range);
        mask_barrier_outside_pass(context, vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferWrite);
    });
    context.mask_initialised = true;
}

// A draw with an active visibility test that is dropped (its pipeline is still compiling, invalid state, ...) would leave its entry at
// "nothing passed": the game takes that for "occluded" and stops drawing the object. The occlusion result of a draw that never ran is
// unknown, and unknown must read "visible" (the test is only an optimisation). Used by draw(): the guard sees whether the draw got as far as
// activating its queries.
namespace {
struct AssumeVisibleIfSkipped {
    VKContext &context;
    const uint64_t seen;
    const size_t count;
    ~AssumeVisibleIfSkipped() {
        VisibilityBuffer *buffer = context.current_visibility_buffer;
        if (!buffer || count == 0 || context.visibility_activations_seen != seen)
            return;
        bool noted = false;
        if (context.current_query_idx >= 0) {
            buffer->scene.assume_visible(static_cast<uint32_t>(context.current_query_idx), context.is_query_op_increment, buffer->size);
            noted = true;
        }
        if (context.record.two_sided == SCE_GXM_TWO_SIDED_ENABLED && context.back_query_idx >= 0) {
            buffer->scene.assume_visible(static_cast<uint32_t>(context.back_query_idx), context.back_query_op_increment, buffer->size);
            noted = true;
        }
        if (noted && context.visibility_max_used_idx < 0)
            context.visibility_max_used_idx = 0;
    }
};
} // namespace

// the renderer's fragment block of this draw (draw() fills it before the upload; the fetch lift reads it before the pipeline lookup)
static void fill_frag_ublock(VKContext &context) {
    auto &frag_ublock = context.curr_frag_ublock.base_block;
    frag_ublock.writing_mask = context.record.writing_mask;
    frag_ublock.res_multiplier = context.state.res_multiplier;
    frag_ublock.dither_enabled = context.record.color_surface.dither ? 1.0f : 0.0f;
    const raster::PointUv point_uv = raster::point_uv(context.record.front_polygon_mode);
    frag_ublock.point_uv_runs = point_uv.runs ? 1.0f : 0.0f;
    frag_ublock.point_flip_v = point_uv.flip_v ? 1.0f : 0.0f;
    frag_ublock.use_raw_image = (context.state.features.preserve_f16_nan_as_u16
                                    && context.record.color_base_format == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16
                                    && context.state.surface_cache.current_surface_raw_is_valid())
        ? 1.0f
        : 0.0f;
}

// host pixels of the scene per pixel of its colour surface
static float fragment_res_multiplier(const VKContext &context) {
    const bool has_msaa = context.render_target->multisample_mode;
    const bool has_downscale = context.record.color_surface.downscale;
    const float multiplier = context.state.res_multiplier;
    if (has_msaa && !has_downscale)
        return multiplier * 2;
    if (!has_msaa && has_downscale)
        return multiplier / 2;
    return multiplier;
}

// whether a texture the fragment program samples needs the corrections behind SAMPLER_CASTS_SPECIALIZATION_ID
static bool needs_sampler_casts(const VKContext &context, const FragmentProgram &program) {
    const uint32_t used = static_cast<uint32_t>(program.textures_used.to_ulong());
    const auto &block = context.curr_frag_ublock;
    return (block.raw_cast_bits & used) != 0 || ((block.cast_sampler_bits & used) != 0 && fragment_res_multiplier(context) != 1.0f);
}

// the part of the block filled after the debug overrides of fill_frag_ublock's values
static void fill_frag_ublock_late(VKContext &context) {
    auto &frag_ublock = context.curr_frag_ublock.base_block;
    frag_ublock.res_multiplier = fragment_res_multiplier(context);

    // Cast-sampler UV re-anchor inputs
    frag_ublock.cast_sampler_mask = static_cast<float>(context.curr_frag_ublock.cast_sampler_bits);
    frag_ublock.cast_phase_mask = static_cast<float>(context.curr_frag_ublock.cast_phase_bits);
    frag_ublock.raw_cast_mask = static_cast<float>(context.curr_frag_ublock.raw_cast_bits);
    frag_ublock.inv_frag_width = 1.0f / static_cast<float>(context.render_target->width);
    frag_ublock.inv_frag_height = 1.0f / static_cast<float>(context.render_target->height);
}

static bool is_half_colour(const vk::Format format) {
    return format == vk::Format::eR16G16B16A16Sfloat || format == vk::Format::eR16G16Sfloat || format == vk::Format::eR16Sfloat;
}

static bool is_unorm_colour(vk::Format format) {
    switch (format) {
    case vk::Format::eR8G8B8A8Unorm:
    case vk::Format::eB8G8R8A8Unorm:
    case vk::Format::eA8B8G8R8UnormPack32:
    case vk::Format::eR8Unorm:
    case vk::Format::eR8G8Unorm:
    case vk::Format::eR5G6B5UnormPack16:
    case vk::Format::eB5G6R5UnormPack16:
    case vk::Format::eR4G4B4A4UnormPack16:
    case vk::Format::eB4G4R4A4UnormPack16:
    case vk::Format::eR5G5B5A1UnormPack16:
    case vk::Format::eB5G5R5A1UnormPack16:
    case vk::Format::eA1R5G5B5UnormPack16:
    case vk::Format::eA2B10G10R10UnormPack32:
    case vk::Format::eA2R10G10B10UnormPack32:
    case vk::Format::eR16Unorm:
    case vk::Format::eR16G16Unorm:
    case vk::Format::eR16G16B16A16Unorm:
        return true;
    default:
        return false;
    }
}

#if ECV_ORACLE
static shader::FetchLiftResult fetch_lift_refusal; // the last answer, for the log
#endif

// Fetch multiply lift (shader/fetch_lift.h): a fetching draw whose program only scales the colour by a value that is the same for the whole
// draw (o = dst * F) is drawn with a variant that outputs F and blends dst * F. The blend unit orders overlapping primitives by itself, so the
// draw needs no input attachment read, no self-dependency and no per-primitive split. Proven per draw from the translated program and the
// draw's own uniform data; any doubt keeps the exact fetch path.
// A program that does an ordinary blend by itself (o = s + dst * f) is likewise given to the blend unit, with two sources (fetch_blend.h).
// large: the draw has so many primitives that reading the colour in their order costs more than the draw itself (serialize_fbfetch_primitives)
static shader::FetchLift decide_fetch_lift_impl(VKContext &context, MemState &mem, const SceGxmFragmentProgram &gxm_fragment_program, const SceGxmProgram &fragment_program_gxp, const bool large, const char *&why) {
    VKState &state = context.state;
    const GxmRecordState &record = context.record;
    if (!state.features.direct_fragcolor || !state.features.enable_memory_mapping || !fragment_program_gxp.is_frag_color_used())
        return (why = "path", shader::FetchLift::None);
    if ((context.shell_fetch_snapshot && !context.ms_scene.active) || context.ms_scene.raw_ms || context.current_color_raw_image)
        return (why = "pass", shader::FetchLift::None);
    // Where the hardware orders the attachment reads of a pass, a blend with two sources wins nothing. A multisampled scene has no such pass.
    const bool ordered_reads = state.pipeline_cache.uses_coherent_framebuffer_fetch() && !context.ms_scene.active;
    // a masked scene keeps its mask test (the lifted variant discards the same fragments: the test does not read the colour)
    if (gxm_fragment_program.is_maskupdate)
        return (why = "mask update", shader::FetchLift::None);
    if (dsmodel::fragment_stage(record.two_sided == SCE_GXM_TWO_SIDED_ENABLED, record.front_side_fragment_program_mode, record.back_side_fragment_program_mode) != dsmodel::FragmentStage::On)
        return (why = "disabled", shader::FetchLift::None);
    if ((fragment_program_gxp.program_flags & SCE_GXM_PROGRAM_FLAG_OUTPUT_UNDEFINED) || fragment_program_gxp.has_no_effect())
        return (why = "no output", shader::FetchLift::None);
    const VKFragmentProgram &vk_fragment = *reinterpret_cast<const VKFragmentProgram *>(gxm_fragment_program.renderer_data.get());
    if (vk_fragment.blending.blendEnable || !vk_fragment.blending.colorWriteMask)
        return (why = "gxm blend", shader::FetchLift::None);
    // Light that the program adds to a float surface by itself (fetch_add.h): nothing depends on the values, so nothing else has to be known
    // Smoke and rays that it lays over such a surface (make_fetch_slope) are a blend with two sources, whatever their values are. Where the
    // attachment read is ordered by the hardware, there is nothing to win.
    if (const auto entry = state.colour_entry(record.color_base_format); entry && entry->blend_ok && is_half_colour(entry->format)) {
        const shader::FloatFetch use = state.pipeline_cache.float_fetch(gxm_fragment_program, fragment_program_gxp);
        if (use == shader::FloatFetch::Adds)
            return shader::FetchLift::Add;
        if (use == shader::FloatFetch::Mixes && state.dual_source_blend && !ordered_reads)
            return shader::FetchLift::Mix;
    }
    if (std::any_of(context.gpu_constants.begin(), context.gpu_constants.end(), [](const VKContext::GpuConstants &part) { return !part.vertex_shader; }))
        return (why = "constants written by the GPU", shader::FetchLift::None);
    if (record.color_surface.colorFormat == SCE_GXM_COLOR_FORMAT_U8_A
        || (state.features.preserve_f16_nan_as_u16 && record.color_base_format == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16))
        return (why = "format", shader::FetchLift::None);
    // dst must lie in [0, 1], and the blend clamps F to [0, 1] like the attachment clamps the program's output
    const auto colour_entry = state.colour_entry(record.color_base_format);
    if (!colour_entry || !colour_entry->blend_ok || !is_unorm_colour(colour_entry->format))
        return (why = "host format", shader::FetchLift::None);
    // a gamma corrected surface is the sRGB view of R8G8B8A8 (context.cpp): the fetch reads and the blend works on the same linear values.
    // Any other gamma surface is not lifted.
    if (record.is_gamma_corrected && colour_entry->format != vk::Format::eR8G8B8A8Unorm)
        return (why = "gamma format", shader::FetchLift::None);

    const SceGxmVertexProgram &gxm_vertex_program = *record.vertex_program.get(mem);
    shader::Hints hints = context.shader_hints;
    hints.color_format = record.color_surface.colorFormat;
    hints.vertex_output_mask = gxm_vertex_program.renderer_data->varying_location_mask;
    hints.raw_color_attachment_input = false;
    hints.ms_color_input = false;
    hints.fetch_as_one = false;
    hints.fetch_as_blend = false;
    hints.fetch_watched = false;
    hints.fetch_slope = false;
    hints.sampler_casts = false; // a sampled colour is unknown to the analysis, corrected or not
    // like the pipeline of the lifted variant (compile_pipeline): bytes that the program packs its colour to are left to the attachment
    const bool rounding_target = attachment_rounds(state, record);
    std::shared_ptr<shader::FetchLiftModule> &slot = state.pipeline_cache.fetch_lift_slot(fragment_program_gxp, vk_fragment, hints, rounding_target);
    if (!slot)
        return (why = "analysis", shader::FetchLift::None);

    // the data the GPU reads for this draw: the renderer's fragment block and the guest memory behind the buffer addresses in it
    fill_frag_ublock(context);
    fill_frag_ublock_late(context);
    using Block = shader::RenderFragUniformBlockExtended;
    alignas(8) uint8_t block[Block::get_max_size()] = {};
    std::memcpy(block, &context.curr_frag_ublock.base_block, sizeof(context.curr_frag_ublock.base_block));
    // The guest rotates its uniform buffers: the program is shown a fixed address per buffer slot instead (only the two low bits of the real
    // one, which the translated program looks at), so draws with the same data read the same places and share the module's answer.
    constexpr uint32_t slot_shift = 40;
    constexpr uint64_t slot_middle = 1ull << (slot_shift - 1); // offsets are signed 32-bit values
    const auto &real_addresses = context.curr_frag_ublock.buffer_addresses;
    uint64_t shown_addresses[std::size(real_addresses)];
    static_assert(sizeof(shown_addresses) == sizeof(real_addresses));
    for (size_t i = 0; i < std::size(real_addresses); i++)
        shown_addresses[i] = real_addresses[i] ? ((i + 1) << slot_shift) + slot_middle + (real_addresses[i] & 3) : 0;
    const uint16_t buffer_count = vk_fragment.buffer_count;
    std::memcpy(block + Block::get_buffer_addresses_offset(buffer_count), shown_addresses, buffer_count * sizeof(shown_addresses[0]));
    std::memcpy(block + Block::get_constants_offset(buffer_count), context.curr_frag_ublock.constants, vk_fragment.constants.size);
    shader::FetchLiftIo io;
    io.block_decides_per_draw = false;
    io.block_draw_data = Block::get_constants_offset(buffer_count);
    io.can_watch = state.fetch_watch.ready();
    // the analysis runs the colour path only: the mask test and the shader gamma (interlock only) are off. A sampled colour is unknown to it
    // with and without the cast corrections.
    io.spec_constant = [rounding_target](uint32_t spec_id, uint32_t &value) {
        if (spec_id != shader::MASK_TEST_SPECIALIZATION_ID && spec_id != shader::GAMMA_CORRECTION_SPECIALIZATION_ID && spec_id != shader::SAMPLER_CASTS_SPECIALIZATION_ID
            && spec_id != shader::ROUNDING_TARGET_SPECIALIZATION_ID)
            return false;
        value = spec_id == shader::ROUNDING_TARGET_SPECIALIZATION_ID && rounding_target ? 1 : 0;
        return true;
    };
    io.read_block = [&](uint32_t set, uint32_t binding, uint32_t offset, uint32_t size, void *out) {
        if (set != 0 || binding != 1 || offset > sizeof(block) || size > sizeof(block) - offset)
            return false;
        std::memcpy(out, block + offset, size);
        return true;
    };
    // the reads of one draw mostly stay in one mapping: the last one is tried first
    struct {
        uint64_t begin = 0, size = 0;
        const uint8_t *bytes = nullptr;
    } last;
    const auto read_mapped = [&](uint64_t shown, uint32_t size, void *out) {
        const uint64_t slot = shown >> slot_shift;
        if (slot == 0 || slot > std::size(real_addresses) || !real_addresses[slot - 1])
            return false;
        const uint64_t address = real_addresses[slot - 1] + (shown - shown_addresses[slot - 1]);
        if (address - last.begin >= last.size) {
            const auto found = std::find_if(state.mapped_memories.begin(), state.mapped_memories.end(), [&](const auto &entry) {
                return address >= entry.second.buffer_address && address - entry.second.buffer_address < entry.second.size;
            });
            if (found == state.mapped_memories.end())
                return false;
            const auto &[guest, mapping] = *found;
            const vkutil::Buffer *mirror = std::get_if<vkutil::Buffer>(&mapping.buffer_impl);
            const uint8_t *bytes = (mirror && mirror->mapped_data) ? reinterpret_cast<const uint8_t *>(mirror->mapped_data)
                                                                   : Ptr<const uint8_t>(static_cast<Address>(guest)).get(mem);
            if (!bytes)
                return false;
            last = { mapping.buffer_address, mapping.size, bytes };
        }
        const uint64_t offset = address - last.begin;
        if (size > last.size - offset)
            return false;
        std::memcpy(out, last.bytes + offset, size);
        return true;
    };
    io.read_memory = std::cref(read_mapped);
    // the translator binds the textures of a fragment program to set 3. A view of a surface of another format is not looked at closely.
    io.unit_texture = [&](uint32_t set, uint32_t binding) {
        return set == 3 && binding < SCE_GXM_MAX_TEXTURE_UNITS && !record.sampler_casts && shader::texture_is_unit(context.shader_hints.fragment_textures[binding]);
    };
    io.unit_inputs = shader::VARYING_COLOR_LOCATIONS;
    const uint32_t write_mask = static_cast<uint32_t>(vk_fragment.blending.colorWriteMask);
    const shader::FetchLiftResult result = slot->evaluate(io, write_mask);
#if ECV_ORACLE
    fetch_lift_refusal = result;
#endif
    if (result.status == shader::FetchLiftStatus::Refused) {
        slot.reset();
        return (why = "refused", shader::FetchLift::None);
    }
    if (result.status == shader::FetchLiftStatus::Blend) {
        // Where the attachment read is ordered by the hardware and needs no barrier, there is nothing to win
        if (!state.dual_source_blend || ordered_reads) {
            if (++slot->idle_answers >= shader::FetchLiftModule::idle_limit)
                slot.reset();
            return (why = "blend: device", shader::FetchLift::None);
        }
        return slot->can_blend() ? shader::FetchLift::Blend : (why = "blend: program", shader::FetchLift::None);
    }
    if (result.status == shader::FetchLiftStatus::Unproven) {
        // An ordinary blend whose light nobody bounds: worth a try where the other way is one primitive after the other
        if (!large)
            return (why = "watched: small", shader::FetchLift::None);
        if (!slot->can_watch())
            return (why = "watched: program", shader::FetchLift::None);
        if (!state.fetch_watch.trusts(slot->watch_word)) {
#ifndef NDEBUG
            static std::unordered_set<uint32_t> named;
            if (named.insert(slot->watch_word).second)
                LOG_WARN("fetch lift: program {:02x}{:02x}{:02x}{:02x} left the bounds of the blend", vk_fragment.hash[0], vk_fragment.hash[1], vk_fragment.hash[2], vk_fragment.hash[3]);
#endif
            return (why = "watched: left the bounds", shader::FetchLift::None);
        }
        const uint64_t word = state.fetch_watch.address_of(slot->watch_word);
        auto &watch = context.curr_frag_ublock.base_block;
        watch.watch_mask = write_mask;
        watch.watch_address[0] = static_cast<uint32_t>(word);
        watch.watch_address[1] = static_cast<uint32_t>(word >> 32);
#ifndef NDEBUG
        static std::unordered_set<uint32_t> named;
        if (named.insert(slot->watch_word).second)
            LOG_WARN("fetch lift: program {:02x}{:02x}{:02x}{:02x} is blended on trust", vk_fragment.hash[0], vk_fragment.hash[1], vk_fragment.hash[2], vk_fragment.hash[3]);
#endif
        return shader::FetchLift::Watched;
    }
    if (result.status != shader::FetchLiftStatus::Lift)
        return (why = "refused for draw", shader::FetchLift::None);
    for (uint32_t c = 0; c < 4; c++) {
        // the attachment clamps dst * F to [0, 1]; the blend clamps F first: the same unless F > 1
        if ((write_mask & (1u << c)) && !(result.factor[c] <= 1.0f))
            return (why = "factor > 1", shader::FetchLift::None);
    }
    slot->idle_answers = 0;
    return shader::FetchLift::Scale;
}

static shader::FetchLift decide_fetch_lift(VKContext &context, MemState &mem, const SceGxmFragmentProgram &gxm_fragment_program, const SceGxmProgram &fragment_program_gxp, const bool large) {
    const char *why = "";
    const shader::FetchLift lift = decide_fetch_lift_impl(context, mem, gxm_fragment_program, fragment_program_gxp, large, why);
#if ECV_ORACLE || !defined(NDEBUG)
    // debug builds: log each distinct (program, reason) decision at most once per session
    if (fragment_program_gxp.is_frag_color_used()) {
        static std::unordered_set<uint64_t> logged;
        uint64_t key = 0;
        std::memcpy(&key, gxm_fragment_program.renderer_data->hash.data(), sizeof(key));
        const char *now = lift == shader::FetchLift::Scale ? "lifted" : lift == shader::FetchLift::Blend ? "blended" : lift == shader::FetchLift::Watched ? "blended on trust" : lift == shader::FetchLift::Add ? "added" : lift == shader::FetchLift::Mix ? "mixed" : why;
        const uint64_t pair_key = key ^ (reinterpret_cast<uintptr_t>(now) * 0x9e3779b97f4a7c15ull);
        if (logged.size() < 4096 && logged.insert(pair_key).second) {
            LOG_WARN("fetch lift {:016x}: {}", key, now);
#ifdef __ANDROID__
            __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "fetch lift %016llx: %s, target %08X format %08X, textures %08X %08X, channel %u s %g..%g f %g..%g", static_cast<unsigned long long>(key), now,
                context.record.color_surface.data.address(), static_cast<uint32_t>(context.record.color_surface.colorFormat), static_cast<uint32_t>(context.shader_hints.fragment_textures[0]),
                static_cast<uint32_t>(context.shader_hints.fragment_textures[1]), fetch_lift_refusal.refused_channel, fetch_lift_refusal.refused_bounds[0], fetch_lift_refusal.refused_bounds[1],
                fetch_lift_refusal.refused_bounds[2], fetch_lift_refusal.refused_bounds[3]);
#endif
        }
    }
#endif
    return lift;
}

void draw(VKContext &context, SceGxmPrimitiveType type, SceGxmIndexFormat format,
    Ptr<void> indices, size_t count, uint32_t instance_count, MemState &mem, const Config &config) {
    const AssumeVisibleIfSkipped assume_visible_if_skipped{ context, context.visibility_activations_seen, count };
    // drawn or skipped, the constants are those of this draw only
    struct DropConstants {
        VKContext &context;
        ~DropConstants() {
            context.gpu_constants.clear();
            context.constants_set = {};
        }
    } drop_constants{ context };
#if ECV_ORACLE
    ecv::oracle::gpu::dbg_stall_once(ecv::oracle::gpu::DBG_STALL_DRAW, "draw start");
#endif
#if ECV_LAB_PROF
    namespace prof = ecv::oracle::prof;
    const prof::Timer prof_timer(prof::C_draw_ns);
    // the draw's identity for the recorder (programs, primitive, counts, target, guest addresses)
    const auto prof_draw = [&](uint16_t skip) {
        if (!prof::on())
            return;
        const SceGxmFragmentProgram *fp = context.record.fragment_program.get(mem);
        const SceGxmVertexProgram *vp = context.record.vertex_program.get(mem);
        uint64_t vs_hash = 0, fs_hash = 0;
        if (vp && vp->renderer_data)
            std::memcpy(&vs_hash, vp->renderer_data->hash.data(), sizeof(vs_hash));
        if (fp && fp->renderer_data)
            std::memcpy(&fs_hash, fp->renderer_data->hash.data(), sizeof(fs_hash));
        prof::draw(skip, static_cast<uint32_t>(type), static_cast<uint32_t>(count), instance_count, context.record.color_surface.data.address(), vs_hash, fs_hash,
            indices.address(), context.record.vertex_streams[0].data.address());
    };
#endif
    // A save-state load can leave the record pointing at a program whose guest
    // memory was freed: skip such draws instead of dereferencing garbage.
    const SceGxmFragmentProgram *frag_program = context.record.fragment_program.get(mem);
    const SceGxmVertexProgram *vert_program = context.record.vertex_program.get(mem);
    if (!frag_program || !frag_program->renderer_data || !vert_program || !vert_program->renderer_data) {
        LOG_CRITICAL_ONCE("Dropped draw with invalid shader programs");
#if ECV_LAB_PROF
        prof_draw(prof::SK_INVALID_PROGRAM);
#endif
        return;
    }
#if ECV_ORACLE
    ecv::oracle::rw::on_draw(static_cast<uint32_t>(vert_program->key_hash), static_cast<uint32_t>(count), instance_count);
#endif

    // without the mask bit (a device without fragment stores) a mask-update program would just paint writing_mask over the whole target
    if (!context.state.features.use_mask_bit && frag_program->is_maskupdate) {
#if ECV_LAB_PROF
        prof_draw(prof::SK_MASK_UPDATE);
#endif
        return;
    }

    // lines and points whose polygon mode asks for another object are not drawn on the console either
    if (type == SCE_GXM_PRIMITIVE_LINES || type == SCE_GXM_PRIMITIVE_POINTS) {
        const SceGxmPolygonMode mode = context.record.front_polygon_mode;
        const SceGxmProgram *const program = renderer::get_program(*vert_program, mem);
        const bool sized = program && (gxp::get_vertex_outputs(*program) & SCE_GXM_VERTEX_PROGRAM_OUTPUT_PSIZE);
        if (raster::object_of(type, mode, sized) == raster::Object::Nothing) {
            LOG_INFO_ONCE("Primitive {:x} under polygon mode {:x}: nothing to draw", fmt::underlying(type), fmt::underlying(mode));
#if ECV_LAB_PROF
            prof_draw(prof::SK_NONE);
#endif
            return;
        }
    }

    // the fragment shader reads (0,0,0,1) for an input the vertex program does not write (hints.vertex_output_mask)
    {
        const SceGxmVertexProgram *gxm_vp = context.record.vertex_program.get(mem);
        if (gxm_vp && gxm_vp->renderer_data) {
            VertexProgram *vp_data = gxm_vp->renderer_data.get();
            if (vp_data->varying_location_mask == 0xFFFFFFFFu) {
                // normally already set when the program was created (pipeline prewarm)
                const SceGxmProgram *vp_gxp = renderer::get_program(*gxm_vp, mem);
                vp_data->varying_location_mask = vp_gxp ? vertex_varying_location_mask(*vp_gxp) : 0;
            }
        }
    }

    void *indices_ptr = indices.get(mem);

    if (context.record.front_depth_write_mode == SCE_GXM_DEPTH_WRITE_ENABLED
        || (context.record.two_sided == SCE_GXM_TWO_SIDED_ENABLED && context.record.back_depth_write_mode == SCE_GXM_DEPTH_WRITE_ENABLED))
        context.scene_wrote_depth = true;

    // record queued casted-texture copies BEFORE marking the draw, so the placement decision
    // sees whether this scene had drawn prior to this draw
    {
        const uint16_t vert_texture_count = context.record.vertex_program.get(mem)->renderer_data->texture_count;
        const uint16_t frag_texture_count = context.record.fragment_program.get(mem)->renderer_data->texture_count;
        context.state.surface_cache.perform_pending_casts(context, vert_texture_count, frag_texture_count);
    }
    // scissor x viewport bounds what this draw can rasterize. It joins the written rect of the pass instance that records the draw
    // (draw_faces): the instance can still begin or restart below (first draw, snapshot / fbfetch / interlock restarts), and a fresh
    // instance starts with an empty rect, so adding it here lost the first draw of every instance (its content was later CLEARed by
    // the area-aware load choice of the next instance)
    vkutil::sync::IRect draw_area{};
    {
        const int32_t sx0 = context.scissor.offset.x, sy0 = context.scissor.offset.y;
        const int32_t sx1 = sx0 + static_cast<int32_t>(context.scissor.extent.width), sy1 = sy0 + static_cast<int32_t>(context.scissor.extent.height);
        const int32_t vx0 = static_cast<int32_t>(std::floor(std::min(context.viewport.x, context.viewport.x + context.viewport.width)));
        const int32_t vy0 = static_cast<int32_t>(std::floor(std::min(context.viewport.y, context.viewport.y + context.viewport.height)));
        const int32_t vx1 = static_cast<int32_t>(std::ceil(std::max(context.viewport.x, context.viewport.x + context.viewport.width)));
        const int32_t vy1 = static_cast<int32_t>(std::ceil(std::max(context.viewport.y, context.viewport.y + context.viewport.height)));
        // wide points and lines reach out of the viewport, only the scissor cuts them
        const bool filled = type != SCE_GXM_PRIMITIVE_POINTS && type != SCE_GXM_PRIMITIVE_LINES
            && context.record.front_polygon_mode == SCE_GXM_POLYGON_MODE_TRIANGLE_FILL && context.record.back_polygon_mode == SCE_GXM_POLYGON_MODE_TRIANGLE_FILL;
        const int32_t x0 = filled ? std::max(sx0, vx0) : sx0, y0 = filled ? std::max(sy0, vy0) : sy0;
        const int32_t x1 = filled ? std::min(sx1, vx1) : sx1, y1 = filled ? std::min(sy1, vy1) : sy1;
        if (x1 > x0 && y1 > y0) {
            context.draw_rect_x0 = std::min(context.draw_rect_x0, x0);
            context.draw_rect_y0 = std::min(context.draw_rect_y0, y0);
            context.draw_rect_x1 = std::max(context.draw_rect_x1, x1);
            context.draw_rect_y1 = std::max(context.draw_rect_y1, y1);
            draw_area = { x0, y0, x1, y1 };
        }
    }
    context.scene_has_drawn = true;

    // what the draw reads out of pictures of the GPU, before its render pass begins
    if (context.state.surface_cache.anything_left()) {
        const uint64_t first_index = indices.address();
        context.state.surface_cache.bring_back(indices.address(), first_index + uint64_t{ count } * (format == SCE_GXM_INDEX_FORMAT_U16 ? 2 : 4), true);
        for (const auto &stream : context.record.vertex_streams) {
            if (stream.data)
                context.state.surface_cache.bring_back(stream.data.address(), stream.data.address() + std::max<uint64_t>(stream.size, 1), true);
        }
    }
    context.enter_macroblock();

    // B140 test hook (debug builds): end the multisampled pass instance before its 4th draw so the restart path runs
    if (context.in_renderpass && msaa::debug_force_restart(context)) {
        const auto scene_dyn_pass = context.dyn_pass;
        context.dyn_pass.depth_load = context.dyn_pass.stencil_load = true;
#if ECV_LAB_PROF
        prof::pass_reason(prof::PR_MSAA_RESTART);
#endif
        context.stop_render_pass();
        context.start_render_pass();
        context.dyn_pass = scene_dyn_pass;
    }

    bool draws_mask_update = false;
    if (context.state.features.use_mask_bit && context.mask_image) {
        draws_mask_update = frag_program->is_maskupdate;
        if ((draws_mask_update || context.mask_active) && !context.mask_initialised)
            prepare_mask(context);
        // the value a mask update draw writes is selected by the front stencil function (NEVER clears, ALWAYS sets), whichever was
        // set first, the program or the function
        if (draws_mask_update)
            context.record.writing_mask = context.record.front_stencil_state_op.func == SCE_GXM_STENCIL_FUNC_NEVER ? 0.0f : 1.0f;
        // a mask update draw writes the mask, every other draw of a masked scene is tested against it
        const bool mask_test = context.mask_active && !draws_mask_update;
        if (context.record.mask_test != mask_test) {
            context.record.mask_test = mask_test;
            context.refresh_pipeline = true;
        }
    }

    const bool sampler_casts = needs_sampler_casts(context, *frag_program->renderer_data);
    if (context.record.sampler_casts != sampler_casts) {
        context.record.sampler_casts = sampler_casts;
        context.refresh_pipeline = true;
    }

    if (!context.in_renderpass)
        context.start_render_pass();

    // when the render pass restarts within one scene (shader interlock, or a mid-scene
    // interruption such as a casted-texture copy), the re-begin must load the depth-stencil,
    // never re-run the scene-begin clear
    if (context.is_first_scene_draw) {
        // the following instances load the depth and stencil
        context.dyn_pass.depth_load = context.dyn_pass.stencil_load = true;
#if ECV_ORACLE
        if (ecv::oracle::gpu::enabled())
            ecv::oracle::gpu::rp_loads(reinterpret_cast<uint64_t>(static_cast<VkRenderPass>(context.current_render_pass)), "first_draw_upgrade");
#endif
        context.is_first_scene_draw = false;
    }

    const SceGxmFragmentProgram &gxm_fragment_program = *context.record.fragment_program.get(mem);
    const SceGxmProgram &fragment_program_gxp = *renderer::get_program(gxm_fragment_program, mem);
    finish_draw_constants(context, context.curr_vert_ublock, true, context.record.vertex_program.get(mem)->renderer_data->constants);
    finish_draw_constants(context, context.curr_frag_ublock, false, gxm_fragment_program.renderer_data->constants);
#ifndef NDEBUG
    // host replay (debug builds only): small draws are blended on trust as well, so that a few captured frames try more programs
    static const bool trust_small = std::getenv("ECV_DBG_TRUST_SMALL") != nullptr;
#endif
    // a lifted fetching draw (decide_fetch_lift) blends instead of reading the framebuffer: it is not a fetching draw for the pass
    const shader::FetchLift fetch_lift = decide_fetch_lift(context, mem, gxm_fragment_program, fragment_program_gxp,
        context.state.features.serialize_fbfetch_primitives && (instance_count > 1 || count > 24
#ifndef NDEBUG
            || trust_small
#endif
        ));
    if (fetch_lift != context.fetch_lift) {
        context.fetch_lift = fetch_lift;
        context.refresh_pipeline = true;
    }
    // A draw without a fragment stage (the game has switched it off, to draw into the stencil only) reads nothing
    const bool no_fragments = dsmodel::fragment_stage(context.record.two_sided == SCE_GXM_TWO_SIDED_ENABLED, context.record.front_side_fragment_program_mode,
                                  context.record.back_side_fragment_program_mode)
        == dsmodel::FragmentStage::Off;
    const bool fetches = fragment_program_gxp.is_frag_color_used() && !no_fragments && fetch_lift == shader::FetchLift::None;
#if ECV_LAB_PROF
    if (fetch_lift != shader::FetchLift::None)
        prof::count(prof::C_fetch_lifted);
#endif
#if ECV_ORACLE
    if (fragment_program_gxp.is_frag_color_used()) {
        ecv::oracle::gpu::fbfetch_note(vert_program->renderer_data->hash.data(), frag_program->renderer_data->hash.data());
        if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_SKIP_FBFETCH))
            return;
    }
#endif
    if (context.shell_fetch_snapshot && !context.ms_scene.active && fragment_program_gxp.is_frag_color_used()) {
#if ECV_ORACLE
    ecv::oracle::gpu::rp_reason("shell_fetch_snapshot");
#endif
#if ECV_LAB_PROF
        prof::pass_reason(prof::PR_SHELL_SNAPSHOT);
#endif
        // PAF's glow must sample completed pixels, not a simultaneous write to
        // the same attachment on a non-coherent mobile framebuffer-fetch path.
        // The instance that follows the copy continues the scene: it loads the depth-stencil (the scene-begin clear must not run again; a
        // macroblock scene keeps its clear for the next macroblock, so the ops are restored afterwards).
        const auto scene_dyn_pass = context.dyn_pass;
        context.dyn_pass.depth_load = context.dyn_pass.stencil_load = true;
        context.stop_render_pass();
        auto &source = *context.current_color_base_image;
        auto &snapshot = *context.shell_fetch_snapshot;
        source.transition_to(context.render_cmd, vkutil::ImageLayout::TransferSrc);
        snapshot.transition_to(context.render_cmd, vkutil::ImageLayout::TransferDst);
        vk::ImageCopy region{
            .srcSubresource = { vk::ImageAspectFlagBits::eColor, 0, 0, 1 },
            .dstSubresource = { vk::ImageAspectFlagBits::eColor, 0, 0, 1 },
            .extent = { snapshot.width, snapshot.height, 1 }
        };
        context.render_cmd.copyImage(source.image, vk::ImageLayout::eTransferSrcOptimal,
            snapshot.image, vk::ImageLayout::eTransferDstOptimal, region);
        {
            // back to the attachment layout; the snapshot becomes the pass' input attachment
            vkutil::sync::Batch batch;
            source.use(batch, vkutil::sync::S::eColorAttachmentOutput, vkutil::sync::A::eColorAttachmentRead | vkutil::sync::A::eColorAttachmentWrite,
                vk::ImageLayout::eGeneral);
            snapshot.use(batch, vkutil::sync::S::eFragmentShader, vkutil::sync::A::eInputAttachmentRead | vkutil::sync::A::eShaderRead,
                vk::ImageLayout::eGeneral);
            batch.flush(context.render_cmd);
            source.layout = vkutil::ImageLayout::ColorAttachmentReadWrite;
            snapshot.layout = vkutil::ImageLayout::StorageImage;
        }
        context.start_render_pass();
        context.dyn_pass = scene_dyn_pass;
    }

    if (context.state.features.preserve_f16_nan_as_u16) {
        const VKFragmentProgram &vk_frag_program = *reinterpret_cast<VKFragmentProgram *>(gxm_fragment_program.renderer_data.get());
        if (vk_frag_program.blending.blendEnable || fetch_lift == shader::FetchLift::Add || fetch_lift == shader::FetchLift::Mix)
            context.state.surface_cache.mark_current_surface_blended();
    }
    if (context.state.features.direct_fragcolor && fetches && context.state.features.split_fbfetch_between_draws
        && context.in_renderpass && context.prev_draw_fbfetch) {
        // Two consecutive fetching draws inside ONE render pass instance read wrong tile data on some drivers (Adreno 840 stock, B025; proven
        // at start-up by gpu_caps_selftest.h, never guessed from a vendor name): restart the instance (attachments stored, then loaded again).
        // The restarted instance must load the depth-stencil (the scene-begin clear must not run twice) without changing the scene's render
        // pass for the instances that follow (a macroblock change still starts from the scene-begin clear).
        const auto scene_dyn_pass = context.dyn_pass;
        context.dyn_pass.depth_load = context.dyn_pass.stencil_load = true;
#if ECV_LAB_PROF
        prof::pass_reason(prof::PR_FBFETCH_SPLIT);
#endif
        context.stop_render_pass();
        context.start_render_pass();
        context.dyn_pass = scene_dyn_pass;
    }
    context.prev_draw_fbfetch = context.state.features.direct_fragcolor && fetches;
#if ECV_ORACLE
    if (context.state.features.direct_fragcolor && fragment_program_gxp.is_frag_color_used()
        && ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_FB_RESTART) && context.in_renderpass) {
        // debug A/B: every framebuffer-fetch draw starts a fresh render pass instance (attachment LOADed)
#if ECV_LAB_PROF
        prof::pass_reason(prof::PR_DEBUG_RESTART);
#endif
        context.stop_render_pass();
        context.start_render_pass();
    }
#endif
    if (context.state.features.direct_fragcolor && fetches) {
        // When ROAA is active on subpass + pipeline and we're in a normal single-sample render pass,
        // the hardware orders color attachment writes -> input attachment reads without a barrier.
        const bool needs_self_dep = !context.state.pipeline_cache.uses_coherent_framebuffer_fetch()
            || context.shell_fetch_snapshot || context.ms_scene.active || context.state.use_dynamic_rendering;
        if (needs_self_dep)
            fbfetch_self_dependency(context);
    } else if (context.state.features.support_shader_interlock
        && fragment_program_gxp.is_frag_color_used() != context.last_draw_was_framebuffer_fetch) {
        // restart the render pass to act as a barrier, in the other pass variant (the restarted instance loads the depth stencil)
        const auto scene_dyn_pass = context.dyn_pass;
        context.dyn_pass.depth_load = context.dyn_pass.stencil_load = true;
#if ECV_LAB_PROF
        prof::pass_reason(prof::PR_INTERLOCK);
#endif
        context.stop_render_pass();
        context.interlock_pass_active = fragment_program_gxp.is_frag_color_used();
        context.start_render_pass(false);
        context.dyn_pass = scene_dyn_pass;
        context.last_draw_was_framebuffer_fetch = fragment_program_gxp.is_frag_color_used();
    }

    // do we need to check for a pipeline change?
    const bool prim_changed = context.state.eds_has_topo()
        ? PipelineCache::eds_pipeline_primitive_type(type) != PipelineCache::eds_pipeline_primitive_type(context.last_primitive)
        : type != context.last_primitive;
    if (context.refresh_pipeline || prim_changed) {
        context.refresh_pipeline = false;
        context.last_primitive = type;

        // We don't want to defer cases where we draw a whole quad over the screen as these draws could be necessary
        // to be able to see anything
        // The same goes for vertices that the program computes for other draws: left out, those draw garbage
        const bool draw_at_once = (instance_count == 1 && count <= 6) || vert_program->renderer_data->stores_buffers;

        // The Vita uses the front or the back depth state of the face a primitive hits. Vulkan can not do that per face (stencil
        // aside): if the guest gives the faces different state, draw once per facing with the other facing culled.
        const GxmRecordState &rec = context.record;
        // a different visibility state per face also needs one draw per facing (only when a visibility buffer is in use)
        const visibility::Face query_front = context.current_visibility_buffer ? visibility::Face{ context.current_query_idx, context.is_query_op_increment } : visibility::Face{};
        const visibility::Face query_back = context.current_visibility_buffer ? visibility::Face{ context.back_query_idx, context.back_query_op_increment } : visibility::Face{};
        const dsmodel::FaceState front_face{ rec.front_depth_func, rec.front_depth_write_mode, rec.front_polygon_mode,
            rec.front_side_fragment_program_mode, dsmodel::DepthBias{ rec.depth_bias_slope, rec.depth_bias_unit }, query_front };
        const dsmodel::FaceState back_face{ rec.back_depth_func, rec.back_depth_write_mode, rec.back_polygon_mode,
            rec.back_side_fragment_program_mode, context.depth_bias.back, query_back };
        const dsmodel::FacePlan plan = dsmodel::plan_faces(rec.two_sided == SCE_GXM_TWO_SIDED_ENABLED, rec.cull_mode, front_face, back_face);
        const dsmodel::PassList passes = dsmodel::passes_for(plan);
        if (plan == dsmodel::FacePlan::Split)
            LOG_INFO_ONCE("Two-sided draw with different front/back depth state: drawn once per facing");

#if ECV_LAB_PROF
        const uint64_t prof_lookup_t0 = prof::on() ? prof::now_ns() : 0;
#endif
        vk::Pipeline new_pipeline = context.state.pipeline_cache.retrieve_pipeline(context, type, !draw_at_once, mem, passes.variant[0]);
#if ECV_LAB_PROF
        if (prof_lookup_t0) {
            prof::g_ctr[prof::C_pipeline_lookup_ns].fetch_add(prof::now_ns() - prof_lookup_t0, std::memory_order_relaxed);
            prof::count(prof::C_pipeline_lookups);
            if (new_pipeline && new_pipeline == context.current_pipeline)
                prof::count(prof::C_pipeline_lookup_same);
        }
#endif
        vk::Pipeline new_split = nullptr;
        if (passes.count == 2 && new_pipeline != nullptr) {
            new_split = context.state.pipeline_cache.retrieve_pipeline(context, type, !draw_at_once, mem, passes.variant[1]);
#if ECV_LAB_PROF
            prof::count(prof::C_pipeline_lookups);
#endif
            // both facings must be ready, a half drawn object would be worse than waiting like any other pending pipeline
            if (new_split == nullptr)
                new_pipeline = nullptr;
        }
        context.face_plan = plan;
        context.draw_variant[0] = passes.variant[0];
        context.draw_variant[1] = passes.variant[1];
        context.split_pipeline = new_split;

        if (new_pipeline != context.current_pipeline) {
            context.current_pipeline = new_pipeline;

            if (new_pipeline != nullptr) {
                context.render_cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, context.current_pipeline);
#if ECV_LAB_PROF
                prof::count(prof::C_pipeline_binds);
#endif
            }
        }
        // Still compiling: look it up again on the next draw. Clearing the flag here kept the
        // pipeline null (draws skipped) until some unrelated state change, even long after the
        // asynchronous compile had finished.
        if (new_pipeline == nullptr)
            context.refresh_pipeline = true;
    }

    // can happen with asynchronous pipeline compilation
    if (context.current_pipeline == nullptr) {
#if ECV_ORACLE
        if (ecv::oracle::gpu::enabled())
            ecv::oracle::gpu::pipe_skip(vert_program->renderer_data->hash.data(), frag_program->renderer_data->hash.data());
#endif
#if ECV_LAB_PROF
        prof_draw(prof::SK_PIPELINE_PENDING);
#endif
        return;
    }
#if ECV_LAB_PROF
    // host replay validation only (ECV_PROF_PLANT): drop exactly this draw, the detectors must find it
    if (prof::plant_skip_draw()) {
        prof_draw(prof::SK_DEBUG);
        return;
    }
#endif
#if ECV_ORACLE
    if (ecv::oracle::gpu::dbg_skip_draw(vert_program->renderer_data->hash.data(), frag_program->renderer_data->hash.data())) {
#if ECV_LAB_PROF
        prof_draw(prof::SK_DEBUG);
#endif
        return;
    }
    if (ecv::oracle::gpu::draws_enabled()) {
        for (int i = 0; i < SCE_GXM_MAX_VERTEX_STREAMS; i++)
            if (context.record.vertex_streams[i].data)
                ecv::oracle::gpu::vb_note(i, context.record.vertex_streams[i].data.address(), static_cast<uint32_t>(context.record.vertex_streams[i].size));
        ecv::oracle::gpu::ib_note(indices.address(), static_cast<uint32_t>(count), format == SCE_GXM_INDEX_FORMAT_U16 ? 2u : 4u);
        const GxmRecordState &rec = context.record;
        ecv::oracle::gpu::draw_state(static_cast<uint32_t>(rec.front_depth_func), static_cast<uint32_t>(rec.front_depth_write_mode),
            static_cast<uint32_t>(rec.front_stencil_state_op.func), static_cast<uint32_t>(rec.front_stencil_state_op.stencil_fail),
            static_cast<uint32_t>(rec.front_stencil_state_op.depth_fail), static_cast<uint32_t>(rec.front_stencil_state_op.depth_pass),
            rec.front_stencil_state_values.ref, rec.front_stencil_state_values.compare_mask, rec.front_stencil_state_values.write_mask,
            static_cast<uint32_t>(rec.cull_mode), context.scissor.offset.x, context.scissor.offset.y, context.scissor.extent.width,
            context.scissor.extent.height);
    }
    if (ecv::oracle::gpu::draws_enabled())
        ecv::oracle::gpu::draw(vert_program->renderer_data->hash.data(), frag_program->renderer_data->hash.data(), static_cast<uint32_t>(count), instance_count);
#endif

    if (config.log_active_shaders) {
        LOG_DEBUG("\nVertex  : {}\nFragment: {}",
            hex_string(context.record.vertex_program.get(mem)->renderer_data->hash),
            hex_string(context.record.fragment_program.get(mem)->renderer_data->hash));
        LOG_DEBUG("Vertex default uniform buffer: {}\n", spdlog::to_hex(context.ubo_data[0], 16));
        LOG_DEBUG("Fragment default uniform buffer: {}\n", spdlog::to_hex(context.ubo_data[SCE_GXM_REAL_MAX_UNIFORM_BUFFER + 1], 16));
    }

    const bool use_memory_mapping = context.state.features.enable_memory_mapping;

    // the vertex streams first: the vertex render info below holds the addresses of the streams the vertex shader pulls
    // Upload index data.
    vk::IndexType index_type = (format == SCE_GXM_INDEX_FORMAT_U16) ? vk::IndexType::eUint16 : vk::IndexType::eUint32;
    const size_t index_size = (format == SCE_GXM_INDEX_FORMAT_U16) ? 2 : 4;

    uint32_t max_index = 0;
    // the indices are read from their mapping only when it holds all of them; else they are uploaded (as without mapping)
    const std::optional<GuestSpan> index_span = use_memory_mapping ? context.state.mapping_span_at(indices.address()) : std::nullopt;
    const bool indices_mapped = index_span && static_cast<uint64_t>(indices.address()) + static_cast<uint64_t>(count) * index_size <= index_span->end;
    if (use_memory_mapping && !indices_mapped) {
        const uint64_t index_end = static_cast<uint64_t>(indices.address()) + static_cast<uint64_t>(count) * index_size;
        if (index_end > std::numeric_limits<Address>::max() || !is_valid_addr_range(mem, indices.address(), static_cast<Address>(index_end))) {
            LOG_WARN_ONCE("Skipping draw: index buffer at {} ({} indices) is neither in mapped nor in valid guest memory", log_hex(indices.address()), count);
            context.draw_store_blocks.clear();
            context.vertex_uniform_storage_allocated = false;
            context.fragment_uniform_storage_allocated = false;
            return;
        }
        LOG_WARN_ONCE("Index buffer at {} ({} indices) is not inside one mapping: uploaded", log_hex(indices.address()), count);
        // the mapped path derives the vertex stream extents from the highest index
        max_index = scan_max_index(indices_ptr, format, count);
    }
    if (indices_mapped) {
        auto [buffer, offset] = context.state.get_matching_mapping(indices);
        if (context.state.mapping_method == MappingMethod::DoubleBuffer) {
            TrappedBuffer *trapped_buffer = context.state.buffer_trapping.access_buffer(indices.address(), count * index_size, mem);
            if (trapped_buffer->extra == ~0) {
                trapped_buffer->extra = scan_max_index(indices_ptr, format, count);
                context.state.buffer_trapping.copies.remember_max_index(indices.address(), count * index_size, trapped_buffer->extra);
            }
            max_index = trapped_buffer->extra;
#if ECV_ORACLE
            if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_UB_CHECK) && trapped_buffer->mapped_location && trapped_buffer->size)
                ecv::oracle::gpu::mirror_check("ib", indices.address(), std::min<uint32_t>(trapped_buffer->size, count * index_size),
                    trapped_buffer->mapped_location, indices.cast<const uint8_t>().get(mem));
            if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_MIRROR_VERIFY) && trapped_buffer->size)
                ecv::oracle::gpu::mirror_note("ib", indices.address(), std::min<uint32_t>(trapped_buffer->size, count * index_size), trapped_buffer->mapped_location);
#endif
        }
#if ECV_ORACLE
        if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_IB_COPY)) {
            context.index_stream_ring_buffer.allocate(context.prerender_cmd, index_size * count, indices_ptr);
            context.render_cmd.bindIndexBuffer(context.index_stream_ring_buffer.handle(), context.index_stream_ring_buffer.data_offset, index_type);
        } else
#endif
        context.render_cmd.bindIndexBuffer(buffer, offset, index_type);
    } else {
        const size_t index_buffer_size = index_size * count;
#if ECV_LAB_PROF
        prof::count(prof::C_index_upload_bytes, index_buffer_size);
#endif
        context.index_stream_ring_buffer.allocate(context.prerender_cmd, index_buffer_size, indices_ptr);
        context.render_cmd.bindIndexBuffer(context.index_stream_ring_buffer.handle(), context.index_stream_ring_buffer.data_offset, index_type);
    }

    // bind the vertex streams
    if (!bind_vertex_streams(context, mem, instance_count, max_index, indices_ptr, format, count)) {
#if ECV_LAB_PROF
        prof_draw(prof::SK_RING_FULL);
#endif
        context.draw_store_blocks.clear();
        context.vertex_uniform_storage_allocated = false;
        context.fragment_uniform_storage_allocated = false;
        return;
    }

    // update uniforms if needed
    // first update the buffer and texture count
    auto &vert_render_data = context.record.vertex_program.get(mem)->renderer_data;
    auto &frag_render_data = context.record.fragment_program.get(mem)->renderer_data;

    if (use_memory_mapping) {
        context.curr_vert_ublock.set_buffer_count(vert_render_data->buffer_count);
        context.curr_frag_ublock.set_buffer_count(frag_render_data->buffer_count);
    }

    auto &vert_ublock = context.curr_vert_ublock.base_block;
    vert_ublock.viewport_flip = context.record.viewport_flip;
    vert_ublock.viewport_flag = (context.record.viewport_flat) ? 0.0f : 1.0f;
    const DepthWindow depth = depth_window(context.record.z_offset, context.record.z_scale);
    vert_ublock.z_offset = depth.shader_offset;
    vert_ublock.z_scale = depth.shader_scale;
    vert_ublock.point_size = raster::point_size(context.record.line_width, context.state.res_multiplier, context.state.gpu_caps.large_points,
        context.state.gpu_caps.max_point_size);
    vert_ublock.w_clamp = context.record.w_clamp_off ? 0.0f : context.w_clamp_value;
    vert_ublock.screen_width = context.render_target->width / context.state.res_multiplier;
    vert_ublock.screen_height = context.render_target->height / context.state.res_multiplier;

    // a block with constants from the GPU is good for its own draw only
    const auto upload_block = [&](auto &block, vkutil::HostRingBuffer &ring, const bool vertex_shader) {
        const uint32_t size = block.get_size();
        ring.allocate(size);
        block.copy_to(ring.write_ptr());
        ring.flush_written(size);
        if (!context.gpu_constants.empty())
            block.changed = copy_gpu_constants(context, ring, vertex_shader, block.get_constants_offset(block.buffer_count));
    };
    if (context.curr_vert_ublock.changed || !context.gpu_constants.empty() || memcmp(&context.prev_vert_ublock, &vert_ublock, sizeof(vert_ublock)) != 0) {
        upload_block(context.curr_vert_ublock, context.vertex_info_uniform_buffer, true);
        memcpy(&context.prev_vert_ublock, &vert_ublock, sizeof(vert_ublock));
    }

    auto &frag_ublock = context.curr_frag_ublock.base_block;
    fill_frag_ublock(context);
#if ECV_ORACLE
    if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_NO_RAW))
        frag_ublock.use_raw_image = 0.0f;
    if (renderer::get_program(*context.record.fragment_program.get(mem), mem)->is_frag_color_used())
        ecv::oracle::gpu::fbfetch_state(frag_program->renderer_data->hash.data(), frag_ublock.use_raw_image,
            reinterpret_cast<VKFragmentProgram *>(context.record.fragment_program.get(mem)->renderer_data.get())->blending.blendEnable,
            context.current_color_raw_view != nullptr);
#endif
    fill_frag_ublock_late(context);
    if (context.curr_frag_ublock.changed || !context.gpu_constants.empty() || memcmp(&context.prev_frag_ublock, &frag_ublock, sizeof(frag_ublock)) != 0) {
        upload_block(context.curr_frag_ublock, context.fragment_info_uniform_buffer, false);
        memcpy(&context.prev_frag_ublock, &frag_ublock, sizeof(frag_ublock));
    }

    // create, update and bind descriptors (uniforms and textures)
    draw_bind_descriptors(context, mem);

    if (vert_program->renderer_data->stores_buffers && context.state.features.compute_vertex_stores()) {
        const uint64_t index_address = indices_mapped ? context.state.get_matching_device_address(indices.address())
                                                      : context.state.device.getBufferAddress(vk::BufferDeviceAddressInfo{ .buffer = context.index_stream_ring_buffer.handle() }) + context.index_stream_ring_buffer.data_offset;
        compute_vertices(context, mem, *vert_program, index_address, static_cast<uint32_t>(count), instance_count, format);
    }

    const auto apply_eds_state = [&](dsmodel::PassVariant variant) {
        if (!context.state.use_extended_dynamic_state && !context.state.use_vertex_input_dynamic_state)
            return;
        const GxmRecordState &rec = context.record;
        const vk::CullModeFlags cull_mode = PipelineCache::draw_cull_mode(rec.cull_mode, variant);

        const uint32_t eds_mask = context.state.eds_dynamic_mask;
        auto &eds = context.applied_eds;
        const bool first = !eds.valid;
#if ECV_LAB_PROF
        uint64_t sets = 0;
#endif
        if ((eds_mask & EDS_CULL_MODE) && (first || eds.cull_mode != cull_mode)) {
            context.render_cmd.setCullModeEXT(cull_mode);
            eds.cull_mode = cull_mode;
#if ECV_LAB_PROF
            sets++;
#endif
        }
        if (context.state.use_vertex_input_dynamic_state) {
            if (first || eds.vids_program_addr != rec.vertex_program.address() || eds.vids_program_key != vert_program->key_hash) {
                const auto &vids = context.state.pipeline_cache.get_vertex_input_dynamic(*vert_program, mem);
                context.render_cmd.setVertexInputEXT(vids.bindings, vids.attributes);
                eds.vids_program_addr = rec.vertex_program.address();
                eds.vids_program_key = vert_program->key_hash;
#if ECV_LAB_PROF
                sets++;
#endif
            }
        }
        const bool mask_update = context.state.features.use_mask_bit && frag_program->is_maskupdate;
        const bool back_state = dsmodel::variant_uses_back_state(variant);
        if (eds_mask & EDS_PRIMITIVE_TOPO) {
            const vk::PrimitiveTopology topology = translate_primitive(type);
            if (first || eds.topology != topology) {
                context.render_cmd.setPrimitiveTopologyEXT(topology);
                eds.topology = topology;
#if ECV_LAB_PROF
                sets++;
#endif
            }
        }
        if (eds_mask & EDS_DEPTH_STATE) {
            const bool depth_test = context.ds_depth_test && !mask_update;
            const SceGxmDepthWriteMode face_depth_write = back_state ? rec.back_depth_write_mode : rec.front_depth_write_mode;
            const bool depth_write = depth_test && (face_depth_write == SCE_GXM_DEPTH_WRITE_ENABLED);
            const SceGxmDepthFunc face_depth_func = back_state ? rec.back_depth_func : rec.front_depth_func;
            const vk::CompareOp depth_compare = context.ds_depth_test ? translate_depth_func(face_depth_func) : vk::CompareOp::eAlways;

            if (first || eds.depth_test != depth_test) {
                context.render_cmd.setDepthTestEnableEXT(depth_test ? VK_TRUE : VK_FALSE);
                eds.depth_test = depth_test;
#if ECV_LAB_PROF
                sets++;
#endif
            }
            if (first || eds.depth_write != depth_write) {
                context.render_cmd.setDepthWriteEnableEXT(depth_write ? VK_TRUE : VK_FALSE);
                eds.depth_write = depth_write;
#if ECV_LAB_PROF
                sets++;
#endif
            }
            if (first || eds.depth_compare != depth_compare) {
                context.render_cmd.setDepthCompareOpEXT(depth_compare);
                eds.depth_compare = depth_compare;
#if ECV_LAB_PROF
                sets++;
#endif
            }
        }
        if (eds_mask & EDS_STENCIL_STATE) {
            const bool stencil_test = context.ds_stencil_test && !mask_update;
            const GxmStencilStateOp front_op = rec.front_stencil_state_op;
            const GxmStencilStateOp back_op = (rec.two_sided == SCE_GXM_TWO_SIDED_ENABLED) ? rec.back_stencil_state_op : rec.front_stencil_state_op;

            const bool all = first || stencil_record_again(context.state.stencil_ops_lost, stencil_test, front_op, back_op);
            if (all || eds.stencil_test != stencil_test) {
                context.render_cmd.setStencilTestEnableEXT(stencil_test ? VK_TRUE : VK_FALSE);
                eds.stencil_test = stencil_test;
#if ECV_LAB_PROF
                sets++;
#endif
            }
            if (front_op == back_op) {
                if (all || eds.front_stencil != front_op || eds.back_stencil != back_op) {
                    context.render_cmd.setStencilOpEXT(vk::StencilFaceFlagBits::eFrontAndBack,
                        translate_stencil_op(front_op.stencil_fail), translate_stencil_op(front_op.depth_pass),
                        translate_stencil_op(front_op.depth_fail), translate_stencil_func(front_op.func));
                    eds.front_stencil = front_op;
                    eds.back_stencil = back_op;
#if ECV_LAB_PROF
                    sets++;
#endif
                }
            } else {
                if (all || eds.front_stencil != front_op) {
                    context.render_cmd.setStencilOpEXT(vk::StencilFaceFlagBits::eFront,
                        translate_stencil_op(front_op.stencil_fail), translate_stencil_op(front_op.depth_pass),
                        translate_stencil_op(front_op.depth_fail), translate_stencil_func(front_op.func));
                    eds.front_stencil = front_op;
#if ECV_LAB_PROF
                    sets++;
#endif
                }
                if (all || eds.back_stencil != back_op) {
                    context.render_cmd.setStencilOpEXT(vk::StencilFaceFlagBits::eBack,
                        translate_stencil_op(back_op.stencil_fail), translate_stencil_op(back_op.depth_pass),
                        translate_stencil_op(back_op.depth_fail), translate_stencil_func(back_op.func));
                    eds.back_stencil = back_op;
#if ECV_LAB_PROF
                    sets++;
#endif
                }
            }
        }
#if ECV_LAB_PROF
        if (sets)
            prof::count(prof::C_dynamic_state_sets, sets);
#endif
        eds.valid = true;
    };
    // Overlapping primitives inside one fetching draw are ordered only by ROAA. Where the start-up self-test measured that order broken on the
    // input-attachment rung (features.serialize_fbfetch_primitives, renderer.cpp select_fbfetch_split), the draw is issued one primitive at a
    // time (per instance) with the in-pass self-dependency between them, the barrier that orders consecutive draws. Strips go as two-triangle
    // sub-strips from an even index (winding kept; the pair shares an edge), fans whole (every sub-range would change the centre vertex).
#if ECV_LAB_PROF
    // lab (host replay): issue every fetching draw one primitive at a time in REVERSE order. The picture changes exactly where a fetching
    // draw's result depends on the order of its own overlapping primitives, i.e. where a fetch rung without an in-draw order guarantee races.
    const bool prof_reverse_fetch = prof::fetch_order_reverse();
#else
    constexpr bool prof_reverse_fetch = false;
#endif
    // A draw that cannot modify either color attachment can still read the previous draw, but its
    // own primitives cannot change each other's input. Keep the dependency before the draw.
    const auto &fragment_blending = static_cast<const VKFragmentProgram &>(*frag_program->renderer_data).blending;
    const bool writes_color = !draws_mask_update && !(fragment_program_gxp.program_flags & SCE_GXM_PROGRAM_FLAG_OUTPUT_UNDEFINED)
        && (fragment_blending.colorWriteMask || context.current_color_raw_image || context.ms_scene.raw_ms);
    const bool serialize_prims = ((context.state.features.serialize_fbfetch_primitives && writes_color) || prof_reverse_fetch) && context.state.features.direct_fragcolor
        && fetches && context.in_renderpass
        && !(context.shell_fetch_snapshot && !context.ms_scene.active); // a snapshot input holds the pre-draw pixels whatever the order
    // (nor can they where the stencil lets a pixel be coloured only once: stencil_once.h)
    const bool one_primitive_at_a_time = serialize_prims && (prof_reverse_fetch || draws_mask_update || !context.ds_stencil_test || !context.stencil_once(context.record));
    bool prims_issued = false; // a serialised draw orders every sub-draw after the first one (also across facings, brush and clip repeats)
    const auto issue_draw = [&]() {
        uint32_t step = 0, size = 0, min_size = 0;
        switch (type) {
        case SCE_GXM_PRIMITIVE_TRIANGLES: step = size = min_size = 3; break;
        case SCE_GXM_PRIMITIVE_TRIANGLE_EDGES: step = 4, size = min_size = 3; break; // the fourth index marks edges
        case SCE_GXM_PRIMITIVE_TRIANGLE_STRIP: step = 2, size = 4, min_size = 3; break;
        case SCE_GXM_PRIMITIVE_LINES: step = size = min_size = 2; break;
        case SCE_GXM_PRIMITIVE_POINTS: step = size = min_size = 1; break;
        default: break;
        }
        const uint32_t total = static_cast<uint32_t>(count);
        const bool one_by_one = one_primitive_at_a_time || type == SCE_GXM_PRIMITIVE_TRIANGLE_EDGES;
        if (!one_by_one || (instance_count <= 1 && (step == 0 || total <= size))) {
            if (serialize_prims && prims_issued)
                fbfetch_self_dependency(context);
            prims_issued = true;
            context.render_cmd.drawIndexed(total, instance_count, 0, 0, 0);
#if ECV_LAB_PROF
            prof::count(prof::C_subdraws);
#endif
            return;
        }
        if (one_primitive_at_a_time)
            LOG_INFO_ONCE("Framebuffer fetch without in-draw order: fetching draws are issued one primitive at a time");
        for (uint32_t n = 0; n < instance_count; n++) {
            const uint32_t inst = prof_reverse_fetch ? instance_count - 1 - n : n;
            if (step == 0) {
                if (prims_issued)
                    fbfetch_self_dependency(context);
                prims_issued = true;
                context.render_cmd.drawIndexed(total, 1, 0, 0, inst);
#if ECV_LAB_PROF
                prof::count(prof::C_subdraws);
#endif
                continue;
            }
            if (type == SCE_GXM_PRIMITIVE_TRIANGLES && indices_ptr != nullptr && !prof_reverse_fetch) {
                // one sub-draw per triangle, or per edge-sharing pair (no barrier inside the pair)
                for (uint32_t i = 0; i + 3 <= total;) {
                    uint32_t n = 3;
                    if (i + 6 <= total) {
                        const bool pair = (format == SCE_GXM_INDEX_FORMAT_U16)
                            ? triangle_pair_shares_edge(static_cast<const uint16_t *>(indices_ptr) + i)
                            : triangle_pair_shares_edge(static_cast<const uint32_t *>(indices_ptr) + i);
                        n = pair ? 6 : 3;
                    }
                    if (prims_issued)
                        fbfetch_self_dependency(context);
                    prims_issued = true;
                    context.render_cmd.drawIndexed(n, 1, i, 0, inst);
#if ECV_LAB_PROF
                    prof::count(prof::C_subdraws);
#endif
                    i += n;
                }
                continue;
            }
            const uint32_t last = total >= min_size ? (total - min_size) / step * step : 0;
            for (uint32_t k = 0; k * step + min_size <= total; k++) {
                const uint32_t i = prof_reverse_fetch ? last - k * step : k * step;
                if (serialize_prims && prims_issued)
                    fbfetch_self_dependency(context);
                prims_issued = true;
                context.render_cmd.drawIndexed(std::min(size, total - i), 1, i, 0, inst);
#if ECV_LAB_PROF
                prof::count(prof::C_subdraws);
#endif
            }
        }
    };
    const auto draw_faces = [&]() {
        context.inst_rect.add(draw_area);
        context.note_macroblock_draw(draw_area);
        if (vert_program->renderer_data->texture_count != 0)
            context.instance_vertex_textures = true;
        apply_depth_bias(context, context.face_plan == dsmodel::FacePlan::Back);
        activate_visibility(context, context.face_plan == dsmodel::FacePlan::Back);
        context.instance_draws++;
        apply_eds_state(context.draw_variant[0]);
        issue_draw();

        if (context.split_pipeline != nullptr) {
            // second facing: its own pipeline (same handle when EDS1 covers the difference) and bias
            apply_depth_bias(context, true);
            activate_visibility(context, true);
            const bool need_bind = context.split_pipeline != context.current_pipeline;
            if (need_bind)
                context.render_cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, context.split_pipeline);
            apply_eds_state(context.draw_variant[1]);
            context.instance_draws++;
            issue_draw();
            if (need_bind) {
                context.render_cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, context.current_pipeline);
#if ECV_LAB_PROF
                prof::count(prof::C_pipeline_binds, 2);
#endif
            }
        }
    };

    // Lines wider than one pixel on a device without wideLines: repeat the draw shifted by sub-pixel steps (raster::line_brush)
    std::vector<raster::Offset> brush;
    const float line_pixels = static_cast<float>(context.record.line_width) * context.state.res_multiplier;
    if (type == SCE_GXM_PRIMITIVE_LINES && !context.state.gpu_caps.wide_lines && line_pixels > 1.0f) {
        brush = raster::line_brush(line_pixels);
        LOG_INFO_ONCE("Wide lines without the wideLines feature: drawn as a brush of {} shifted lines", brush.size());
    }
    if (brush.empty()) {
        draw_faces();
    } else {
        for (const raster::Offset &offset : brush) {
            vk::Viewport shifted = context.viewport;
            shifted.x += offset.x;
            shifted.y += offset.y;
            context.render_cmd.setViewport(0, shifted);
            draw_faces();
        }
        context.render_cmd.setViewport(0, context.viewport);
    }
#if ECV_LAB_PROF
    prof_draw(prof::SK_NONE); // issued (recorded after the issue: the pass it went into is known)
#endif

    context.collect_buffer_stores(mem);
    context.vertex_uniform_storage_allocated = false;
    context.fragment_uniform_storage_allocated = false;

    if (draws_mask_update) {
        // the following draws see what this one wrote into the mask
        context.mask_active = true;
        restart_pass_for_mask(context, [&] {
            mask_barrier_outside_pass(context, vk::PipelineStageFlagBits::eFragmentShader, vk::AccessFlagBits::eShaderWrite);
        });
    }
}

} // namespace renderer::vulkan
