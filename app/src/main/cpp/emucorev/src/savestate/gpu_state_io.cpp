#include <emucorev/savestate/gpu_state_io.h>
#include <emucorev/savestate/scoped_gpu_context.h>
#include <emucorev/savestate/physical_gpu_contexts.h>
#include <emucorev/savestate/archive.h>
#include <emucorev/savestate/mapped_buffers.h>
#include <emucorev/savestate/memory_image.h>
#include <emucorev/savestate/state_io.h>
#include <emucorev/savestate/gxm_state_io.h>
#include <emuenv/state.h>
#include <gxm/savestate.h>
#include <mem/ptr.h>
#include <renderer/vulkan/state.h>
#include <util/log.h>
#include <vulkan/vulkan_format_traits.hpp>
#include <renderer/vulkan/frame_runtime_reset.h>
#include <renderer/vulkan/snapshot_request_barrier.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>

namespace emucorev::savestate {
namespace {
constexpr uint32_t page_size = 4096;
constexpr uint32_t max_objects = 4096;

vkutil::ImageSnapshotDevice image_device(renderer::vulkan::VKState &state) {
    return { state.physical_device, state.device, state.general_queue, state.general_command_pool };
}

void write_bytes(BufferWriter &writer, const std::vector<uint8_t> &bytes) {
    writer.u32(static_cast<uint32_t>(bytes.size()));
    writer.append(bytes.data(), bytes.size());
}
bool read_bytes(BufferReader &reader, std::vector<uint8_t> &bytes) {
    const auto size = reader.u32();
    if (!reader.ok() || size > reader.remaining())
        return false;
    bytes.resize(size);
    return reader.bytes(bytes.data(), size);
}
void write_image(BufferWriter &writer, const vkutil::ImageSnapshot &image) {
    writer.u32(image.width);
    writer.u32(image.height);
    writer.u32(static_cast<uint32_t>(image.format));
    writer.u32(static_cast<uint32_t>(image.layout));
    write_bytes(writer, image.bytes);
}
bool read_image(BufferReader &reader, vkutil::ImageSnapshot &image, std::string &error) {
    image.width = reader.u32();
    image.height = reader.u32();
    image.format = static_cast<vk::Format>(reader.u32());
    image.layout = static_cast<vkutil::ImageLayout>(reader.u32());
    return read_bytes(reader, image.bytes) && vkutil::validate_image_snapshot(image, error);
}
// Every blob carries a u32 length, and the whole section must stay inside the container's format bound.
bool fits_gpu_section(const GpuSnapshot &snapshot, const std::vector<uint8_t> &surfaces, uint64_t size, std::string &error) {
    bool blobs_fit = surfaces.size() <= UINT32_MAX;
    for (const auto &target : snapshot.targets)
        blobs_fit = blobs_fit && target.color.bytes.size() <= UINT32_MAX && target.depth_stencil.bytes.size() <= UINT32_MAX;
    if (!blobs_fit || size > kMaxSectionRawSize) {
        error = "GPU snapshot exceeds the save-state format bound";
        return false;
    }
    return true;
}
bool count(BufferReader &reader, uint32_t &value, size_t minimum) {
    value = reader.u32();
    return reader.ok() && value <= max_objects && value <= reader.remaining() / minimum;
}
void write_context(BufferWriter &writer, const renderer::vulkan::VKContextSnapshot &context) {
    writer.u32(context.context_address);
    writer.u32(context.render_target_address);
    writer.boolean(context.recording_open);
    writer.boolean(context.scene_wrote_depth);
    writer.boolean(context.scene_has_drawn);
    writer.boolean(context.scene_macroblock_flushed);
    writer.boolean(context.is_first_scene_draw);
    writer.value(context.surface_downscale);
    writer.value(context.viewport_x);
    writer.value(context.viewport_y);
    writer.value(context.viewport_width);
    writer.value(context.viewport_height);
    writer.value(context.viewport_min_depth);
    writer.value(context.viewport_max_depth);
    writer.i32(context.scissor_x);
    writer.i32(context.scissor_y);
    writer.u32(context.scissor_width);
    writer.u32(context.scissor_height);
    writer.u16(context.last_macroblock_x);
    writer.u16(context.last_macroblock_y);
    writer.boolean(context.ignore_macroblock);
    writer.i32(context.rendered_rect_x0);
    writer.i32(context.rendered_rect_y0);
    writer.i32(context.rendered_rect_x1);
    writer.i32(context.rendered_rect_y1);
    writer.i32(context.draw_rect_x0);
    writer.i32(context.draw_rect_y0);
    writer.i32(context.draw_rect_x1);
    writer.i32(context.draw_rect_y1);
    writer.u32(context.visibility_buffer_address);
    writer.u32(context.visibility_stride);
    writer.i32(context.visibility_query_index);
    writer.boolean(context.visibility_query_increment);
    writer.i32(context.visibility_back_query_index);
    writer.boolean(context.visibility_back_query_increment);
}
bool read_context(BufferReader &reader, renderer::vulkan::VKContextSnapshot &context, std::string &error) {
    context.context_address = reader.u32();
    context.render_target_address = reader.u32();
    context.recording_open = reader.boolean();
    context.scene_wrote_depth = reader.boolean();
    context.scene_has_drawn = reader.boolean();
    context.scene_macroblock_flushed = reader.boolean();
    context.is_first_scene_draw = reader.boolean();
    context.surface_downscale = reader.value<float>();
    context.viewport_x = reader.value<float>();
    context.viewport_y = reader.value<float>();
    context.viewport_width = reader.value<float>();
    context.viewport_height = reader.value<float>();
    context.viewport_min_depth = reader.value<float>();
    context.viewport_max_depth = reader.value<float>();
    context.scissor_x = reader.i32();
    context.scissor_y = reader.i32();
    context.scissor_width = reader.u32();
    context.scissor_height = reader.u32();
    context.last_macroblock_x = reader.u16();
    context.last_macroblock_y = reader.u16();
    context.ignore_macroblock = reader.boolean();
    context.rendered_rect_x0 = reader.i32();
    context.rendered_rect_y0 = reader.i32();
    context.rendered_rect_x1 = reader.i32();
    context.rendered_rect_y1 = reader.i32();
    context.draw_rect_x0 = reader.i32();
    context.draw_rect_y0 = reader.i32();
    context.draw_rect_x1 = reader.i32();
    context.draw_rect_y1 = reader.i32();
    context.visibility_buffer_address = reader.u32();
    context.visibility_stride = reader.u32();
    context.visibility_query_index = reader.i32();
    context.visibility_query_increment = reader.boolean();
    context.visibility_back_query_index = reader.i32();
    context.visibility_back_query_increment = reader.boolean();
    return reader.ok() && renderer::vulkan::validate_vk_context_snapshot(context, error);
}
}

bool capture_gpu_buffer_pages(const uint8_t *cpu, const uint8_t *gpu, uint32_t mapping_size,
    uint64_t allocation_size, uint64_t byte_budget, std::vector<GpuBufferPage> &pages, std::string &error,
    uint64_t *required_payload_bytes) {
    if (!cpu || !gpu || !mapping_size || mapping_size % page_size
        || mapping_size > UINT32_MAX - page_size || allocation_size != uint64_t(mapping_size) + page_size) {
        error = "invalid GPU buffer snapshot layout";
        return false;
    }
    std::vector<GpuBufferPage> staged;
    uint64_t copied = 0;
    for (uint64_t offset = 0; offset < allocation_size; offset += page_size) {
        const bool differs = offset == mapping_size
            ? std::any_of(gpu + offset, gpu + offset + page_size, [](uint8_t byte) { return byte != 0; })
            : std::memcmp(gpu + offset, cpu + offset, page_size) != 0;
        if (!differs) continue;
        if (byte_budget - std::min(byte_budget, copied) < page_size) {
            if (required_payload_bytes)
                *required_payload_bytes = copied + page_size;
            std::ostringstream message;
            message << "GPU buffer snapshot exceeds size limit (first over-budget page at mapping offset "
                    << offset << ')';
            error = message.str();
            return false;
        }
        copied += page_size;
        staged.push_back({ static_cast<uint32_t>(offset), { gpu + offset, gpu + offset + page_size } });
    }
    pages = std::move(staged);
    return true;
}

bool capture_gpu_buffer_pages_to_store(const uint8_t *cpu, const uint8_t *gpu, uint32_t mapping_size,
    uint64_t allocation_size, uint64_t max_payload_bytes, GpuPageStore &store,
    std::vector<GpuBufferPage> &pages, std::string &error) {
    if (!cpu || !gpu || !mapping_size || mapping_size % page_size
        || mapping_size > UINT32_MAX - page_size || allocation_size != uint64_t(mapping_size) + page_size) {
        error = "invalid GPU buffer snapshot layout";
        return false;
    }
    std::vector<GpuBufferPage> staged;
    for (uint64_t offset = 0; offset < allocation_size; offset += page_size) {
        const bool differs = offset == mapping_size
            ? std::any_of(gpu + offset, gpu + offset + page_size, [](uint8_t byte) { return byte != 0; })
            : std::memcmp(gpu + offset, cpu + offset, page_size) != 0;
        if (!differs)
            continue;
        if (store.size() > max_payload_bytes || page_size > max_payload_bytes - store.size()) {
            error = "GPU buffer page payload exceeds validated mapping bound";
            return false;
        }
        uint64_t staged_offset = UINT64_MAX;
        if (!store.append(gpu + offset, page_size, staged_offset, error))
            return false;
        staged.push_back({ static_cast<uint32_t>(offset), {}, staged_offset });
    }
    pages = std::move(staged);
    return true;
}

bool validate_gpu_gxm_references(const GpuSnapshot &gpu, const GxmSnapshot &gxm, std::string &error) {
    const auto fail = [&] { error = "GPU snapshot does not match GXM objects"; return false; };
    if (!std::isfinite(gpu.resolution) || gpu.resolution <= 0 || gpu.resolution > 16) return fail();
    if (gpu.targets.size() != gxm.render_targets.size()) return fail();
    std::map<Address, const gxm::RenderTargetSnapshot *> targets;
    for (const auto &target : gxm.render_targets) targets.emplace(target.address, &target);
    std::set<Address> target_addresses;
    for (const auto &target : gpu.targets) {
        const auto entry = targets.find(target.address);
        if (entry == targets.end() || !target_addresses.insert(target.address).second) return fail();
        const auto &params = entry->second->params;
        if (params.flags & SCE_GXM_RENDER_TARGET_MACROTILE_SYNC) {
            const uint32_t nx = (params.flags >> 8) & 7, ny = (params.flags >> 12) & 7;
            if (!nx || nx > 4 || !ny || ny > 4) return fail();
            const double macro_width = double(params.width / nx) * gpu.resolution;
            const double macro_height = double(params.height / ny) * gpu.resolution;
            if (macro_width < 1 || macro_height < 1 || macro_width >= 65536 || macro_height >= 65536) return fail();
        }
        const uint32_t width = static_cast<uint32_t>(params.width * gpu.resolution);
        const uint32_t height = static_cast<uint32_t>(params.height * gpu.resolution);
        const uint32_t ds_scale = params.multisampleMode == SCE_GXM_MULTISAMPLE_4X ? 2 : 1;
        if (target.color.width != width || target.color.height != height || target.color.format != vk::Format::eR8G8B8A8Unorm
            || target.depth_stencil.width != width * ds_scale || target.depth_stencil.height != height * ds_scale) return fail();
    }
    std::set<Address> contexts;
    for (const auto &context : gxm.contexts) if (!context.deferred) contexts.insert(context.address);
    if (contexts.size() != gpu.clocks.size()) return fail();
    for (const auto &clock : gpu.clocks) if (contexts.erase(clock.address) != 1) return fail();
    for (const auto &context : gxm.contexts) if (!context.deferred) contexts.insert(context.address);
    if (contexts.size() != gpu.contexts.size()) return fail();
    for (const auto &context : gpu.contexts) {
        if (contexts.erase(context.context_address) != 1
            || (context.render_target_address && !targets.contains(context.render_target_address))) return fail();
    }
    if (gpu.mapping_method == static_cast<uint32_t>(MappingMethod::DoubleBuffer)) {
        std::map<Address, uint32_t> mappings;
        for (const auto &[address, info] : gxm.regions) if (info.size) mappings.emplace(address, info.size);
        if (mappings.size() != gpu.buffers.size()) return fail();
        for (const auto &buffer : gpu.buffers) {
            const auto found = mappings.find(buffer.address);
            if (found == mappings.end() || found->second != buffer.size) return fail();
            mappings.erase(found);
        }
    } else if (!gpu.buffers.empty()) return fail();
    return true;
}

bool capture_gpu_state(EmuEnvState &env, GpuSnapshot &snapshot, std::string &error) {
    auto &state = static_cast<renderer::vulkan::VKState &>(*env.renderer);
    GpuSnapshot staged;
    staged.schema_version = 3;
    staged.mapping_method = static_cast<uint32_t>(state.mapping_method);
    staged.resolution = state.res_multiplier;
    staged.last_scene = state.last_scene_id;
    staged.current_frame = state.current_frame_idx;
    std::map<renderer::RenderTarget *, Address> target_addresses;
    for (const auto &[address, target] : gxm::runtime_render_targets(env)) target_addresses.emplace(target, address);
    for (const auto &[address, context_ptr] : physical_gpu_contexts<renderer::vulkan::VKContext>(gxm::runtime_contexts(env))) {
        auto &context = *context_ptr;
        const auto target = target_addresses.find(context.render_target);
        if (context.render_target && target == target_addresses.end()) { error = "untracked GPU render target"; return false; }
        renderer::vulkan::VKContextSnapshot checkpoint;
        if (!renderer::vulkan::prepare_vk_context_snapshot(context, error)
            || !renderer::vulkan::capture_vk_context_snapshot(context, address,
                target == target_addresses.end() ? 0 : target->second, checkpoint, error)) return false;
        staged.contexts.push_back(checkpoint);
        staged.clocks.push_back({ address, context.frame_timestamp, context.scene_timestamp });
    }
    // B156: the GPU section is streamed (no buffered-section cap), so every render target is saved as it is and
    // the surface cache keeps all its images up to the codec's format bound; only beyond that are surfaces
    // written back to guest RAM and left out. The section size never fails a save.
    renderer::vulkan::SurfaceCacheSnapshotStats surface_stats;
    if (!renderer::vulkan::capture_surface_cache_snapshot(state.surface_cache, env.mem, image_device(state),
            renderer::vulkan::surface_cache_snapshot_capture_budget, staged.surfaces, error, &surface_stats))
        return false;
    if (surface_stats.dropped)
        LOG_INFO("[savestate] surface cache: {} images ({} MiB) saved, {} surfaces left to guest memory ({} written back)",
            surface_stats.images, surface_stats.image_bytes >> 20, surface_stats.dropped, surface_stats.written_back);
    // Entries whose guest memory the game has since freed are dead; do not save dangling references.
    drop_unmapped_surface_cache_entries(staged.surfaces, [&env](uint64_t address, uint64_t size) {
        return size == 0 || (address + size <= UINT32_MAX && is_valid_addr_range(env.mem, static_cast<Address>(address), static_cast<Address>(address + size)));
    });
    for (const auto &[address, target_ptr] : gxm::runtime_render_targets(env)) {
        auto &target = static_cast<renderer::vulkan::VKRenderTarget &>(*target_ptr);
        GpuTargetSnapshot target_snapshot;
        target_snapshot.address = address;
        if (!vkutil::capture_image_snapshot(image_device(state), target.color, target_snapshot.color, error)
            || !vkutil::capture_image_snapshot(image_device(state), target.depthstencil, target_snapshot.depth_stencil, error))
            return false;
        staged.targets.push_back(std::move(target_snapshot));
    }
    if (state.mapping_method == MappingMethod::DoubleBuffer) {
        uint64_t maximum_page_payload = 0;
        uint64_t previous_mapping_end = 0;
        std::vector<Address> mapping_addresses;
        mapping_addresses.reserve(state.mapped_memories.size());
        for (const auto &[address, _] : state.mapped_memories)
            mapping_addresses.push_back(address);
        std::sort(mapping_addresses.begin(), mapping_addresses.end());
        for (size_t i = 0; i < mapping_addresses.size(); ++i) {
            const auto address = mapping_addresses[i];
            const auto &mapping = state.mapped_memories.at(address);
            const uint64_t mapping_end = uint64_t(address) + mapping.size;
            const uint64_t mapping_payload = uint64_t(mapping.size) + page_size;
            if (!mapping.size || mapping.size % page_size || mapping.size > UINT32_MAX - page_size
                || (i && address < previous_mapping_end)
                || mapping_end > (uint64_t{1} << 32)
                || mapping_payload > ((uint64_t{1} << 32) + uint64_t(max_objects) * page_size) - maximum_page_payload) {
                error = "invalid GPU mapped-buffer directory for snapshot";
                return false;
            }
            maximum_page_payload += mapping_payload;
            previous_mapping_end = mapping_end;
        }
        if (!state.mapped_memories.empty()) {
            staged.page_store = std::make_shared<GpuPageStore>();
            if (!staged.page_store->open(env.cache_path / "savestate-staging", error))
                return false;
        }
        for (const auto &[address, mapping] : state.mapped_memories) {
            const auto *buffer = std::get_if<vkutil::Buffer>(&mapping.buffer_impl);
            if (!buffer || !buffer->mapped_data || buffer->size != uint64_t(mapping.size) + page_size) {
                error = "GPU mapped buffer is unavailable";
                return false;
            }
            GpuBufferSnapshot saved{ address, mapping.size, {} };
            const auto *gpu = static_cast<const uint8_t *>(buffer->mapped_data);
            const auto *cpu = Ptr<const uint8_t>(address).get(env.mem);
            if (!capture_gpu_buffer_pages_to_store(cpu, gpu, mapping.size, buffer->size,
                    maximum_page_payload, *staged.page_store, saved.pages, error)) {
                std::ostringstream message;
                message << error << " (mapping address=0x" << std::hex << std::uppercase << address << std::dec
                        << ", mapping size=" << mapping.size << " bytes, allocation size=" << buffer->size
                        << " bytes, staged pages=" << staged.page_store->size() / page_size
                        << ", validated page bound=" << maximum_page_payload << " bytes)";
                error = message.str();
                return false;
            }
            staged.buffers.push_back(std::move(saved));
        }
        sort_gpu_snapshot_buffers(staged.buffers);
    }
    snapshot = std::move(staged);
    return true;
}

bool encode_gpu_state(const GpuSnapshot &snapshot, std::vector<uint8_t> &data, std::string &error) {
    std::vector<uint8_t> surfaces;
    if (!renderer::vulkan::encode_surface_cache_snapshot(snapshot.surfaces, surfaces, error))
        return false;
    uint64_t size = surfaces.size() + 64 + snapshot.clocks.size() * 20 + snapshot.contexts.size() * 116; // upper bound of write_context
    for (const auto &target : snapshot.targets)
        size += 44 + target.color.bytes.size() + target.depth_stencil.bytes.size();
    for (const auto &buffer : snapshot.buffers) {
        size += 12;
        for (const auto &page : buffer.pages) size += 8 + page.bytes.size();
    }
    if (!fits_gpu_section(snapshot, surfaces, size, error))
        return false;
    BufferWriter writer;
    writer.u32(2);
    writer.u32(snapshot.mapping_method);
    writer.value(snapshot.resolution);
    writer.i32(snapshot.last_scene);
    writer.i32(snapshot.current_frame);
    write_bytes(writer, surfaces);
    writer.u32(static_cast<uint32_t>(snapshot.targets.size()));
    for (const auto &target : snapshot.targets) {
        writer.u32(target.address);
        write_image(writer, target.color);
        write_image(writer, target.depth_stencil);
    }
    writer.u32(static_cast<uint32_t>(snapshot.buffers.size()));
    for (const auto &buffer : snapshot.buffers) {
        writer.u32(buffer.address);
        writer.u32(buffer.size);
        writer.u32(static_cast<uint32_t>(buffer.pages.size()));
        for (const auto &page : buffer.pages) {
            writer.u32(page.offset);
            write_bytes(writer, page.bytes);
        }
    }
    writer.u32(static_cast<uint32_t>(snapshot.clocks.size()));
    for (const auto &clock : snapshot.clocks) {
        writer.u32(clock.address);
        writer.u64(clock.frame);
        writer.u64(clock.scene);
    }
    writer.u32(static_cast<uint32_t>(snapshot.contexts.size()));
    for (const auto &context : snapshot.contexts) write_context(writer, context);
    data = std::move(writer.data());
    return true;
}

bool encode_gpu_state_metadata(const GpuSnapshot &snapshot, std::vector<uint8_t> &data, std::string &error) {
    std::vector<uint8_t> surfaces;
    if (!renderer::vulkan::encode_surface_cache_snapshot(snapshot.surfaces, surfaces, error))
        return false;
    uint64_t size = surfaces.size() + 64 + snapshot.clocks.size() * 20 + snapshot.contexts.size() * 116; // upper bound of write_context
    for (const auto &target : snapshot.targets)
        size += 44 + target.color.bytes.size() + target.depth_stencil.bytes.size();
    size += snapshot.buffers.size() * 12;
    if (!fits_gpu_section(snapshot, surfaces, size, error))
        return false;
    BufferWriter writer;
    writer.u32(3);
    writer.u32(snapshot.mapping_method);
    writer.value(snapshot.resolution);
    writer.i32(snapshot.last_scene);
    writer.i32(snapshot.current_frame);
    write_bytes(writer, surfaces);
    writer.u32(static_cast<uint32_t>(snapshot.targets.size()));
    for (const auto &target : snapshot.targets) {
        writer.u32(target.address);
        write_image(writer, target.color);
        write_image(writer, target.depth_stencil);
    }
    writer.u32(static_cast<uint32_t>(snapshot.buffers.size()));
    for (const auto &buffer : snapshot.buffers) {
        writer.u32(buffer.address);
        writer.u32(buffer.size);
        writer.u32(static_cast<uint32_t>(buffer.pages.size()));
    }
    writer.u32(static_cast<uint32_t>(snapshot.clocks.size()));
    for (const auto &clock : snapshot.clocks) {
        writer.u32(clock.address);
        writer.u64(clock.frame);
        writer.u64(clock.scene);
    }
    writer.u32(static_cast<uint32_t>(snapshot.contexts.size()));
    for (const auto &context : snapshot.contexts)
        write_context(writer, context);
    data = std::move(writer.data());
    return true;
}

uint64_t gpu_buffer_page_payload_bound(const GpuSnapshot &snapshot) {
    uint64_t total = 0;
    for (const auto &buffer : snapshot.buffers) {
        const uint64_t maximum = uint64_t(buffer.size) + page_size;
        if (maximum > UINT64_MAX - total)
            return UINT64_MAX;
        total += maximum;
    }
    return total;
}

bool write_gpu_buffer_pages(Writer &writer, const GpuSnapshot &snapshot, std::string &error) {
    return write_gpu_buffer_page_section(writer, snapshot.buffers, snapshot.page_store.get(),
        gpu_buffer_page_payload_bound(snapshot), error);
}

bool parse_gpu_buffer_pages(SectionReader &reader, GpuSnapshot &snapshot,
    const fs::path &staging_directory, std::string &error) {
    if (snapshot.schema_version != 3) {
        error = "GPU page stream requires schema 3 metadata";
        return false;
    }
    return read_gpu_buffer_page_section(reader, snapshot.buffers, snapshot.page_store,
        staging_directory, gpu_buffer_page_payload_bound(snapshot), error);
}

bool parse_gpu_state(const std::vector<uint8_t> &data, GpuSnapshot &snapshot, std::string &error) {
    BufferReader reader(data.data(), data.size());
    GpuSnapshot staged;
    staged.schema_version = reader.u32();
    if (staged.schema_version != 2 && staged.schema_version != 3) { error = "unsupported GPU snapshot schema"; return false; }
    staged.mapping_method = reader.u32();
    staged.resolution = reader.value<float>();
    staged.last_scene = reader.i32();
    staged.current_frame = reader.i32();
    std::vector<uint8_t> surfaces;
    if (!read_bytes(reader, surfaces)
        || !renderer::vulkan::decode_surface_cache_snapshot(surfaces, staged.surfaces, error))
        return false;
    uint32_t amount;
    if (!count(reader, amount, 44)) return false;
    staged.targets.resize(amount);
    for (auto &target : staged.targets) {
        target.address = reader.u32();
        if (!read_image(reader, target.color, error) || !read_image(reader, target.depth_stencil, error)) return false;
    }
    if (!count(reader, amount, 12)) return false;
    staged.buffers.resize(amount);
    uint64_t declared_page_total = 0;
    for (auto &buffer : staged.buffers) {
        buffer.address = reader.u32();
        buffer.size = reader.u32();
        const auto pages = reader.u32();
        const uint64_t page_limit = (uint64_t(buffer.size) + page_size) / page_size;
        if (!reader.ok() || pages > page_limit
            || (staged.schema_version == 2 && pages > reader.remaining() / (page_size + 8))) return false;
        declared_page_total += pages;
        if (declared_page_total > ((uint64_t{1} << 32) + uint64_t(max_objects) * page_size) / page_size) {
            error = "GPU snapshot page count exceeds mapped guest memory bound";
            return false;
        }
        if (staged.schema_version == 2) {
            buffer.pages.resize(pages);
        } else {
            buffer.expected_page_count = pages;
        }
        if (staged.schema_version == 2) {
            for (auto &page : buffer.pages) {
                page.offset = reader.u32();
                if (!read_bytes(reader, page.bytes) || page.bytes.size() != page_size) return false;
            }
        }
    }
    if (!count(reader, amount, 20)) return false;
    staged.clocks.resize(amount);
    for (auto &clock : staged.clocks) {
        clock.address = reader.u32();
        clock.frame = reader.u64();
        clock.scene = reader.u64();
    }
    if (!count(reader, amount, 112)) return false;
    staged.contexts.resize(amount);
    for (auto &context : staged.contexts) if (!read_context(reader, context, error)) return false;
    if (!reader.ok() || reader.remaining()) { error = "invalid GPU snapshot"; return false; }
    snapshot = std::move(staged);
    return true;
}

size_t drop_unmapped_surface_cache_entries(renderer::vulkan::SurfaceCacheSnapshot &surfaces,
    const std::function<bool(uint64_t address, uint64_t size)> &mapped) {
    constexpr uint8_t no_slot = 0xFF;
    size_t dropped = 0;
    for (size_t slot = 0; slot < surfaces.colors.size(); ++slot) {
        auto &color = surfaces.colors[slot];
        if (!color.active || mapped(color.guest_address, color.total_bytes))
            continue;
        color = {};
        if (surfaces.last_written_color_slot == slot)
            surfaces.last_written_color_slot = no_slot;
        ++dropped;
    }
    for (size_t slot = 0; slot < surfaces.depth_stencil.size(); ++slot) {
        auto &ds = surfaces.depth_stencil[slot];
        if (!ds.active || surfaces.pending_depth_stencil_slot == slot)
            continue;
        // Same lookup keys validate_gpu_state() checks for a depth surface.
        const bool depth_mapped = !ds.surface.depth_data || mapped(ds.surface.depth_data.address(), 4);
        const bool stencil_mapped = !ds.surface.stencil_data || mapped(ds.surface.stencil_data.address(), 4);
        if (depth_mapped && stencil_mapped)
            continue;
        ds = {};
        ++dropped;
    }
    return dropped;
}

bool drop_dead_gpu_memory(GpuSnapshot &snapshot, const MemoryImage &memory) {
    std::erase_if(snapshot.buffers, [&](const GpuBufferSnapshot &buffer) { return !memory.contains(buffer.address, buffer.size); });
    for (auto &context : snapshot.contexts) {
        if (context.visibility_buffer_address && !memory.contains(context.visibility_buffer_address, context.visibility_stride)) {
            context.visibility_buffer_address = 0;
            context.visibility_stride = 0;
        }
    }
    return true;
}

bool validate_gpu_state(const GpuSnapshot &snapshot, const MemoryImage &memory, std::string &error) {
    error.clear();
    const auto fail = [&](const std::string &reason) {
        error = "invalid GPU snapshot references: " + reason;
        return false;
    };
    const auto address_text = [](Address address) {
        std::ostringstream out;
        out << "0x" << std::hex << std::uppercase << address;
        return out.str();
    };
    if (snapshot.schema_version != 2 && snapshot.schema_version != 3)
        return fail("unsupported schema version");
    if (snapshot.mapping_method > static_cast<uint32_t>(MappingMethod::NativeBuffer))
        return fail("mapping method is out of range");
    if (!std::isfinite(snapshot.resolution) || snapshot.resolution <= 0 || snapshot.resolution > 16)
        return fail("resolution is invalid");
    if (snapshot.current_frame < 0 || snapshot.current_frame >= renderer::vulkan::MAX_FRAMES_RENDERING)
        return fail("current frame is out of range");
    if (snapshot.targets.size() > max_objects || snapshot.buffers.size() > max_objects || snapshot.clocks.size() > max_objects)
        return fail("GPU object count exceeds limit");
    if (snapshot.contexts.size() != snapshot.clocks.size())
        return fail("context and clock counts differ");
    std::set<Address> addresses;
    for (const auto &target : snapshot.targets) {
        if (!addresses.insert(target.address).second)
            return fail("duplicate render target address " + address_text(target.address));
        if (!memory.contains(target.address, 4))
            return fail("render target address is outside saved memory: " + address_text(target.address));
        if (!vkutil::validate_image_snapshot(target.color, error))
            return fail("render target color image at " + address_text(target.address) + ": " + error);
        if (!vkutil::validate_image_snapshot(target.depth_stencil, error))
            return fail("render target depth image at " + address_text(target.address) + ": " + error);
    }
    addresses.clear();
    std::map<Address, uint32_t> ranges;
    for (const auto &buffer : snapshot.buffers) {
        if (!buffer.size || buffer.size % page_size)
            return fail("mapped buffer has zero or unaligned size at " + address_text(buffer.address));
        if (buffer.size > UINT32_MAX - page_size)
            return fail("mapped buffer exceeds size limit at " + address_text(buffer.address));
        if (!ranges.emplace(buffer.address, buffer.size).second)
            return fail("duplicate mapped buffer address " + address_text(buffer.address));
        const uint64_t declared_page_count = snapshot.schema_version == 3
            ? buffer.expected_page_count : buffer.pages.size();
        if (declared_page_count > (uint64_t(buffer.size) + page_size) / page_size)
            return fail("mapped buffer page count exceeds allocation at " + address_text(buffer.address));
        if (snapshot.schema_version == 3 && !snapshot.page_store) {
            if (!buffer.pages.empty())
                return fail("schema-v3 mapped buffer has pages before page stream at " + address_text(buffer.address));
            continue;
        }
        // (before the pages are read, a buffer whose memory is gone is still needed to walk their stream)
        if (!memory.contains(buffer.address, buffer.size))
            return fail("mapped buffer is outside saved memory at " + address_text(buffer.address));
        if (snapshot.schema_version == 3 && buffer.expected_page_count)
            return fail("schema-v3 mapped buffer retains an expected page count at " + address_text(buffer.address));
        uint64_t end = 0;
        for (const auto &page : buffer.pages) {
            const bool legacy_payload = snapshot.schema_version == 2 && page.bytes.size() == page_size;
            const bool staged_payload = snapshot.schema_version == 3 && page.bytes.empty()
                && page.staged_offset != UINT64_MAX && snapshot.page_store
                && page.staged_offset <= snapshot.page_store->size()
                && page_size <= snapshot.page_store->size() - page.staged_offset;
            if (page.offset % page_size)
                return fail("mapped buffer page offset is unaligned at " + address_text(buffer.address));
            if (page.offset < end)
                return fail("mapped buffer pages overlap or are unordered at " + address_text(buffer.address));
            if (!legacy_payload && !staged_payload)
                return fail("mapped buffer page payload is missing at " + address_text(buffer.address));
            if (uint64_t(page.offset) + page_size > uint64_t(buffer.size) + page_size)
                return fail("mapped buffer page exceeds allocation at " + address_text(buffer.address));
            end = uint64_t(page.offset) + page_size;
        }
    }
    uint64_t previous_end = 0;
    for (const auto &[address, size] : ranges) {
        if (address < previous_end)
            return fail("mapped buffer ranges overlap at " + address_text(address));
        previous_end = uint64_t(address) + size;
    }
    if (snapshot.mapping_method != static_cast<uint32_t>(MappingMethod::DoubleBuffer) && !snapshot.buffers.empty())
        return fail("mapped buffers are present for a non-double-buffer mapping method");
    for (const auto &clock : snapshot.clocks) {
        if (!addresses.insert(clock.address).second)
            return fail("clock address is duplicated: " + address_text(clock.address));
        if (!memory.contains(clock.address, 4))
            return fail("clock address is outside saved memory: " + address_text(clock.address));
        if (!clock.frame || clock.frame == UINT64_MAX)
            return fail("clock frame is zero or reserved at " + address_text(clock.address));
        if (!clock.scene || clock.scene == UINT64_MAX)
            return fail("clock scene is zero or reserved at " + address_text(clock.address));
    }
    for (const auto &context : snapshot.contexts) {
        if (addresses.erase(context.context_address) != 1)
            return fail("context address has no matching clock: " + address_text(context.context_address));
        if (!renderer::vulkan::validate_vk_context_snapshot(context, error))
            return fail("context at " + address_text(context.context_address) + ": " + error);
        if (context.visibility_buffer_address
            && !memory.contains(context.visibility_buffer_address, context.visibility_stride))
            return fail("visibility buffer is outside saved memory at " + address_text(context.visibility_buffer_address));
    }
    for (const auto &color : snapshot.surfaces.colors)
        if (color.active && !memory.contains(color.guest_address, color.total_bytes))
            return fail("color surface is outside saved memory at " + address_text(color.guest_address));
    for (const auto &ds : snapshot.surfaces.depth_stencil) {
        if (!ds.active) continue;
        if (ds.memory_width < 0 || ds.memory_height < 0)
            return fail("depth surface has negative dimensions at " + address_text(ds.surface.depth_data.address()));
        if (!ds.stride_samples)
            return fail("depth surface has zero stride at " + address_text(ds.surface.depth_data.address()));
        if (ds.stride_samples != ds.surface.get_stride())
            return fail("depth surface stride does not match guest descriptor at " + address_text(ds.surface.depth_data.address()));
        const auto format = ds.surface.get_format();
        uint32_t depth_bytes;
        switch (format) {
        case SCE_GXM_DEPTH_STENCIL_FORMAT_S8: depth_bytes = 1; break;
        case SCE_GXM_DEPTH_STENCIL_FORMAT_D16: depth_bytes = 2; break;
        case SCE_GXM_DEPTH_STENCIL_FORMAT_DF32:
        case SCE_GXM_DEPTH_STENCIL_FORMAT_DF32_S8:
        case SCE_GXM_DEPTH_STENCIL_FORMAT_DF32M:
        case SCE_GXM_DEPTH_STENCIL_FORMAT_DF32M_S8:
        case SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24: depth_bytes = 4; break;
        default: return fail("depth surface format is unsupported at " + address_text(ds.surface.depth_data.address()));
        }
        // memory_width describes the GPU target allocation, not the guest row
        // pitch. The cache producer sizes physical storage from pitch and height.
        const uint64_t samples = uint64_t(ds.stride_samples) * ds.memory_height;
        if (uint64_t(ds.total_bytes) != samples * depth_bytes)
            return fail("depth surface byte count does not match dimensions at " + address_text(ds.surface.depth_data.address()));
        if (ds.multisample_mode != SCE_GXM_MULTISAMPLE_NONE) {
            if (ds.memory_height % 2)
                return fail("multisampled depth surface has an odd physical height at "
                    + address_text(ds.surface.depth_data.address()));
        }
        // Depth cache contents are restored from the captured Vulkan image, not
        // guest RAM. depth_content_stored means that image retains a scene's
        // depth; it does not request a guest-memory writeback. An LRU entry can
        // retain a larger image after the guest reuses its address for a smaller
        // surface. Validate its lookup keys here; live GXM surface extents are
        // validated separately against their current render targets.
        if (ds.surface.depth_data) {
            const Address address = ds.surface.depth_data.address();
            if (!memory.contains(address, 4))
                return fail("depth surface address is outside saved memory: " + address_text(address));
        }
        if (ds.surface.stencil_data) {
            const Address address = ds.surface.stencil_data.address();
            if (!memory.contains(address, 4))
                return fail("stencil surface address is outside saved memory: " + address_text(address));
        }
    }
    if (!renderer::vulkan::validate_surface_cache_snapshot(snapshot.surfaces, error))
        return fail("surface cache: " + error);
    return true;
}

bool prepare_gpu_teardown(EmuEnvState &env, std::string &error) {
    auto &state = static_cast<renderer::vulkan::VKState &>(*env.renderer);
    if (!state.prepare_state_restore_teardown(error)) return false;
    std::vector<std::thread *> workers;
    for (const auto &[address, context] : physical_gpu_contexts<renderer::vulkan::VKContext>(gxm::runtime_contexts(env)))
        workers.push_back(&context->gpu_request_wait_thread);
    return renderer::vulkan::join_gpu_request_workers_after_stop(workers, error);
}

bool prepare_gpu_state_restore(EmuEnvState &env, std::string &error) {
    return static_cast<renderer::vulkan::VKState &>(*env.renderer).reset_frame_runtime_for_restore(error);
}

bool restore_gpu_state(EmuEnvState &env, const GpuSnapshot &snapshot, std::string &error) {
    auto &state = static_cast<renderer::vulkan::VKState &>(*env.renderer);
    // a state of one mapped method restores under another one (gpu_caps.h mapping_snapshot_compatible): guest RAM is the truth, the
    // double buffer's mirror pages are only applied to a double buffer
    if (!renderer::vulkan::mapping_snapshot_compatible(static_cast<int>(snapshot.mapping_method), static_cast<int>(state.mapping_method))
        || state.res_multiplier != snapshot.resolution) {
        error = "GPU configuration differs from save state";
        return false;
    }
    const bool live_mirrors = state.mapping_method == MappingMethod::DoubleBuffer;
    const bool saved_mirrors = snapshot.mapping_method == static_cast<uint32_t>(MappingMethod::DoubleBuffer);
    std::map<Address, renderer::RenderTarget *> targets;
    for (const auto &entry : gxm::runtime_render_targets(env)) targets.insert(entry);
    const auto contexts = physical_gpu_contexts<renderer::vulkan::VKContext>(gxm::runtime_contexts(env));
    if (targets.size() != snapshot.targets.size() || contexts.size() != snapshot.clocks.size()
        || contexts.size() != snapshot.contexts.size()) {
        std::ostringstream message;
        message << "GPU runtime object tables differ from save state: render targets " << targets.size() << " of " << snapshot.targets.size()
                << ", contexts " << contexts.size() << " of " << snapshot.contexts.size() << ", clocks " << snapshot.clocks.size();
        error = message.str();
        return false;
    }
    std::vector<const GpuBufferSnapshot *> saved_buffers;
    if (live_mirrors && saved_mirrors && !buffers_of_mappings(state.mapped_memories, snapshot.buffers, saved_buffers, error))
        return false;
    if (live_mirrors && !saved_mirrors) {
        // recorded with a zero-copy method: every mirror starts as a copy of guest RAM
        for (const auto &[address, mapping] : state.mapped_memories) {
            const auto *buffer = std::get_if<vkutil::Buffer>(&mapping.buffer_impl);
            if (!buffer || !buffer->mapped_data || buffer->size != uint64_t(mapping.size) + page_size) { error = "invalid restored GPU mapping"; return false; }
        }
    }
    for (const auto &target : snapshot.targets) {
        if (!targets.contains(target.address)) { error = "missing saved GPU render target"; return false; }
        const auto &live = static_cast<const renderer::vulkan::VKRenderTarget &>(*targets.at(target.address));
        const auto compatible = [](const vkutil::Image &image, const vkutil::ImageSnapshot &saved) {
            return image.width == saved.width && image.height == saved.height && image.format == saved.format;
        };
        if (!compatible(live.color, target.color) || !compatible(live.depthstencil, target.depth_stencil)) {
            error = "saved GPU target dimensions or format differ"; return false;
        }
    }
    for (const GpuBufferSnapshot *const entry_saved : saved_buffers) {
        const GpuBufferSnapshot &saved = *entry_saved;
        const auto entry = state.mapped_memories.find(saved.address);
        const auto *buffer = std::get_if<vkutil::Buffer>(&entry->second.buffer_impl);
        if (!buffer || !buffer->mapped_data || buffer->size != uint64_t(saved.size) + page_size) { error = "invalid restored GPU mapping"; return false; }
    }
    for (const auto &clock : snapshot.clocks)
        if (!contexts.contains(clock.address)) { error = "missing saved GPU context"; return false; }
    for (const auto &checkpoint : snapshot.contexts) {
        if (!contexts.contains(checkpoint.context_address)
            || (checkpoint.render_target_address && !targets.contains(checkpoint.render_target_address))
            || !renderer::vulkan::validate_vk_context_snapshot(checkpoint, error)) {
            error = "invalid restored GPU context checkpoint"; return false;
        }
    }
    for (const auto &target : snapshot.targets) {
        if (!targets.contains(target.address)) { error = "missing saved GPU render target"; return false; }
        auto &live = static_cast<renderer::vulkan::VKRenderTarget &>(*targets.at(target.address));
        if (!vkutil::restore_image_snapshot(image_device(state), live.color, target.color, error)
            || !vkutil::restore_image_snapshot(image_device(state), live.depthstencil, target.depth_stencil, error)) return false;
    }
    if (!renderer::vulkan::restore_surface_cache_snapshot(state.surface_cache, env.mem, image_device(state), snapshot.surfaces, error)) return false;
    if (live_mirrors && !saved_mirrors) {
        for (auto &[address, mapping] : state.mapped_memories) {
            auto *buffer = std::get_if<vkutil::Buffer>(&mapping.buffer_impl);
            auto *gpu = static_cast<uint8_t *>(buffer->mapped_data);
            std::memcpy(gpu, Ptr<const void>(address).get(env.mem), mapping.size);
            std::memset(gpu + mapping.size, 0, page_size);
            state.allocator.flushAllocation(buffer->allocation, 0, buffer->size);
        }
    }
    for (const GpuBufferSnapshot *const entry_saved : saved_buffers) {
        const GpuBufferSnapshot &saved = *entry_saved;
        const auto entry = state.mapped_memories.find(saved.address);
        auto *buffer = std::get_if<vkutil::Buffer>(&entry->second.buffer_impl);
        if (!buffer || !buffer->mapped_data || buffer->size != uint64_t(saved.size) + page_size) { error = "invalid restored GPU mapping"; return false; }
        auto *gpu = static_cast<uint8_t *>(buffer->mapped_data);
        std::memcpy(gpu, Ptr<const void>(saved.address).get(env.mem), saved.size);
        std::memset(gpu + saved.size, 0, page_size);
        std::array<uint8_t, page_size> staged_page{};
        for (const auto &page : saved.pages) {
            if (page.bytes.size() == page_size) {
                std::memcpy(gpu + page.offset, page.bytes.data(), page.bytes.size());
            } else if (snapshot.page_store
                && snapshot.page_store->read(page.staged_offset, staged_page.data(), staged_page.size(), error)) {
                std::memcpy(gpu + page.offset, staged_page.data(), staged_page.size());
            } else {
                if (error.empty())
                    error = "GPU snapshot page payload is unavailable during restore";
                return false;
            }
        }
        state.allocator.flushAllocation(buffer->allocation, 0, buffer->size);
    }
    for (const auto &clock : snapshot.clocks) {
        if (!contexts.contains(clock.address)) { error = "missing saved GPU context"; return false; }
        auto &context = *contexts.at(clock.address);
        context.frame_timestamp = clock.frame;
        context.scene_timestamp = clock.scene;
        context.last_frame_waited = clock.frame;
    }
    state.last_scene_id = snapshot.last_scene;
    state.current_frame_idx = snapshot.current_frame;
    for (const auto &checkpoint : snapshot.contexts) {
        auto &context = *contexts.at(checkpoint.context_address);
        auto *target = checkpoint.render_target_address
            ? static_cast<renderer::vulkan::VKRenderTarget *>(targets.at(checkpoint.render_target_address)) : nullptr;
        const ScopedGpuContextSelection selection(state.context, context);
        if (!renderer::vulkan::restore_vk_context_snapshot(context, env.mem, target, checkpoint, state.features, error)) return false;
    }
    return true;
}

bool wait_gpu_snapshot_idle(EmuEnvState &env, std::string &error) {
    auto &state = static_cast<renderer::vulkan::VKState &>(*env.renderer);
    try {
        // transfers recorded since the last scene go out first: what they write to guest memory belongs into the state
        for (const auto &[_, context] : physical_gpu_contexts<renderer::vulkan::VKContext>(gxm::runtime_contexts(env)))
            context->submit_between_scenes();
        state.wait_device_idle();
    } catch (const std::exception &exception) {
        error = std::string("Vulkan device idle wait failed: ") + exception.what();
        return false;
    }

    const auto contexts = physical_gpu_contexts<renderer::vulkan::VKContext>(gxm::runtime_contexts(env));
    size_t worker_count = 0;
    for (const auto &[_, context] : contexts)
        if (context->gpu_request_wait_thread.joinable()) ++worker_count;
    try {
        if (!renderer::vulkan::wait_for_gpu_snapshot_requests(state.request_queue, worker_count,
                std::chrono::seconds(5), error)) return false;
    } catch (const std::exception &exception) {
        error = std::string("GPU request snapshot barrier failed: ") + exception.what();
        return false;
    }
    error.clear();
    return true;
}
}
