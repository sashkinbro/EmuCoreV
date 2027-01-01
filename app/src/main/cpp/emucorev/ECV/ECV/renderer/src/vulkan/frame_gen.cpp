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

#include <renderer/vulkan/frame_gen.h>

#include <renderer/vulkan/state.h>
#if ECV_LAB_PROF
#include <fmt/ranges.h>
#endif
#include <util/log.h>
#include <vkutil/vkutil.h>

#include <cstring>

namespace renderer::vulkan {

using namespace renderer::frame_gen;

namespace {

constexpr uint32_t binding_count = 7;

vk::DescriptorType binding_type(uint32_t binding) {
    if (binding < 4)
        return vk::DescriptorType::eCombinedImageSampler;
    return binding < 6 ? vk::DescriptorType::eStorageImage : vk::DescriptorType::eStorageBuffer;
}

void memory_barrier(vk::CommandBuffer cmd, vk::PipelineStageFlags from, vk::AccessFlags written, vk::PipelineStageFlags to, vk::AccessFlags read) {
    const vk::MemoryBarrier barrier{ .srcAccessMask = written, .dstAccessMask = read };
    cmd.pipelineBarrier(from, to, {}, barrier, {}, {});
}

} // namespace

Plan FrameGenerator::next_frame(Mode wanted, bool new_frame, bool paused, int64_t panel_milli_hz, bool can_delay, int64_t waited_ns) {
    if (wanted != mode) {
        if (mode != Mode::Off) {
            state.screen_renderer.drain_present();
            state.wait_device_idle();
            destroy();
        }
        mode = wanted;
        guard.reset();
        failed = false;
    }
    if (mode == Mode::Off || failed)
        return {};
    if (paused) {
        pacer.reset();
        guard.reset();
        recorded_number = 0;
        return {};
    }
    // the same picture once more, for what lies on top of it
    if (!new_frame)
        return {};

    frame_number++;
#if ECV_LAB_PROF
    game_frames++;
#endif
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    Plan plan = pacer.on_frame(now, panel_milli_hz, waited_ns);
    const bool allowed = guard.allow(now, plan.analyse);
#if ECV_LAB_PROF
    // what the last frames looked like whenever it begins or stops
    lab_frames.push_back(fmt::format("{:.0f}{}{}", (now - lab_last) / 1e6, plan.generate ? "g" : plan.analyse ? "a" : "", waited_ns > 1'000'000 ? fmt::format("w{}", waited_ns / 1'000'000) : ""));
    lab_last = now;
    if (lab_frames.size() > 40)
        lab_frames.erase(lab_frames.begin());
    if (allowed != lab_allowed)
        logging::lab_error(logging::lab_text("ECVFRAMEGEN {} at {} ms: {}", allowed ? "begins" : "stops", now / 1000000, fmt::join(lab_frames, " ")));
    lab_allowed = allowed;
#endif
    if (!allowed) {
#if ECV_LAB_PROF
        resting++;
#endif
        return {};
    }
    // Without a present thread the two pictures go out back to back, one refresh apart: right only when that is half a frame.
    if (plan.generate && !can_delay) {
        if ((plan.delay_ns + 2'000'000) * panel_milli_hz > 1'100'000'000'000LL)
            plan.generate = false;
        plan.delay_ns = 0;
    }
    return plan;
}

bool FrameGenerator::create_pipelines() {
    const vk::Device device = state.device;
    sampler = device.createSampler({
        .magFilter = vk::Filter::eLinear,
        .minFilter = vk::Filter::eLinear,
        .addressModeU = vk::SamplerAddressMode::eClampToEdge,
        .addressModeV = vk::SamplerAddressMode::eClampToEdge,
        .addressModeW = vk::SamplerAddressMode::eClampToEdge,
    });

    std::array<vk::DescriptorSetLayoutBinding, binding_count> bindings;
    for (uint32_t i = 0; i < binding_count; i++)
        bindings[i] = { .binding = i, .descriptorType = binding_type(i), .descriptorCount = 1, .stageFlags = vk::ShaderStageFlagBits::eCompute };
    vk::DescriptorSetLayoutCreateInfo set_info{};
    set_info.setBindings(bindings);
    set_layout = device.createDescriptorSetLayout(set_info);

    const vk::PushConstantRange push{ .stageFlags = vk::ShaderStageFlagBits::eCompute, .offset = 0, .size = 4 * sizeof(float) };
    vk::PipelineLayoutCreateInfo layout_info{};
    layout_info.setSetLayouts(set_layout);
    layout_info.setPushConstantRanges(push);
    pipeline_layout = device.createPipelineLayout(layout_info);

    for (uint32_t i = 0; i < shader_count; i++) {
        const vk::ShaderModule module = vkutil::load_shader(device, state.static_assets / "shaders-builtin/vulkan" / shader_files[i]);
        if (!module)
            return false;
        const vk::ComputePipelineCreateInfo info{
            .stage = { .stage = vk::ShaderStageFlagBits::eCompute, .module = module, .pName = "main" },
            .layout = pipeline_layout
        };
        const auto result = device.createComputePipeline(state.pipeline_cache.driver_cache().handle, info);
        device.destroy(module);
        if (result.result != vk::Result::eSuccess)
            return false;
        pipelines[i] = result.value;
    }
    return true;
}

void FrameGenerator::create_images(Size picture) {
    size = picture;
    for (int i = colour_image; i < image_count; i++) {
        images[i].destroy();
        const ImageShape shape = image_shape(picture, i);
        if (!shape.size.width)
            continue;
        images[i] = vkutil::Image(shape.size.width, shape.size.height, shape.vectors ? vk::Format::eR16G16B16A16Sfloat : vk::Format::eR8G8B8A8Unorm);
        // TransferSrc: a RetroArch shader preset may copy the picture it is given
        images[i].init_image(vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferSrc);
    }
}

FrameGenerator::Slot &FrameGenerator::slot_at(uint32_t slot) {
    if (slot >= slots.size())
        slots.resize(slot + 1);
    Slot &s = slots[slot];
    if (s.pool)
        return s;

    const std::array<vk::DescriptorPoolSize, 3> sizes{ {
        { vk::DescriptorType::eCombinedImageSampler, 4 * max_passes },
        { vk::DescriptorType::eStorageImage, 2 * max_passes },
        { vk::DescriptorType::eStorageBuffer, max_passes },
    } };
    vk::DescriptorPoolCreateInfo pool_info{ .maxSets = max_passes };
    pool_info.setPoolSizes(sizes);
    s.pool = state.device.createDescriptorPool(pool_info);
    s.stats = vkutil::Buffer(sizeof(Stats));
    s.stats.init_buffer(vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst, vkutil::vma_readback_alloc);
#if ECV_LAB_PROF
    if (state.physical_device_properties.limits.timestampComputeAndGraphics)
        s.times = state.device.createQueryPool({ .queryType = vk::QueryType::eTimestamp, .queryCount = max_passes + 1 });
#endif
    return s;
}

// what the last work recorded for this slot found
void FrameGenerator::read_back(Slot &slot) {
    if (std::exchange(slot.stats_written, false)) {
        slot.stats.invalidate();
        Stats stats;
        std::memcpy(&stats, slot.stats.mapped_data, sizeof(stats));
        unchanged_in_a_row = classify(stats) == Scene::Unchanged ? unchanged_in_a_row + 1 : 0;
#if ECV_LAB_PROF
        scenes[static_cast<int>(classify(stats))]++;
#endif
    }
#if ECV_LAB_PROF
    if (const uint32_t count = std::exchange(slot.timed_count, 0)) {
        std::array<uint64_t, max_passes + 1> ticks{};
        if (state.device.getQueryPoolResults(slot.times, 0, count + 1, sizeof(ticks), ticks.data(), sizeof(uint64_t), vk::QueryResultFlagBits::e64) == vk::Result::eSuccess) {
            for (uint32_t n = 0; n < count; n++)
                shader_ms[slot.timed[n]] += double(ticks[n + 1] - ticks[n]) * state.physical_device_properties.limits.timestampPeriod * 1e-6;
            gpu_samples++;
        }
    }
#endif
}

bool FrameGenerator::record(vk::CommandBuffer cmd, uint32_t slot_index, vk::ImageView source, vk::ImageLayout layout, const Viewport &viewport, bool make_middle) {
    if (!pipeline_layout && !create_pipelines()) {
        LOG_ERROR("Frame generation: its shaders could not be loaded, it stays off");
        destroy();
        failed = true;
        return false;
    }
    Slot &slot = slot_at(slot_index);
    read_back(slot);

    const Size picture = picture_size({ viewport.width, viewport.height });
    // the frame before this one has to be the one kept
    bool have_before = recorded_number + 1 == frame_number;
    if (picture != size) {
        state.screen_renderer.drain_present();
        state.wait_device_idle();
        create_images(picture);
        have_before = false;
    }
    recorded_number = frame_number;
    // a picture that stands still is only looked at
    make_middle = make_middle && have_before && unchanged_in_a_row < 2;

    state.device.resetDescriptorPool(slot.pool);
    cmd.updateBuffer<Stats>(slot.stats.buffer, 0, fresh_stats());
    slot.stats_written = have_before;

    for (int i = colour_image; i < image_count; i++)
        if (images[i].image && images[i].layout != vkutil::ImageLayout::StorageImage)
            images[i].transition_to(cmd, vkutil::ImageLayout::StorageImage);

    using Stage = vk::PipelineStageFlagBits;
    using Access = vk::AccessFlagBits;
    // the game's picture is written, and our images of the frame before are read, by work submitted earlier
    memory_barrier(cmd, Stage::eAllCommands, Access::eMemoryWrite, Stage::eComputeShader, Access::eShaderRead | Access::eShaderWrite);

    const PassList list = passes(mode, picture, current, make_middle);
#if ECV_LAB_PROF
    // after the barrier: the work of the game in front of it is not ours
    if (slot.times) {
        cmd.resetQueryPool(slot.times, 0, max_passes + 1);
        cmd.writeTimestamp(Stage::eComputeShader, slot.times, 0);
        slot.timed_count = list.count;
    }
#endif
    for (uint32_t n = 0; n < list.count; n++) {
        const Pass &pass = list.pass[n];
        const vk::DescriptorSet set = state.device.allocateDescriptorSets(vk::DescriptorSetAllocateInfo{
            .descriptorPool = slot.pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout })[0];

        std::array<vk::DescriptorImageInfo, 4> image_infos;
        const vk::DescriptorBufferInfo buffer_info{ .buffer = slot.stats.buffer, .offset = 0, .range = VK_WHOLE_SIZE };
        std::array<vk::WriteDescriptorSet, 5> writes;
        uint32_t used = 0;
        const auto write = [&](uint32_t binding) -> vk::WriteDescriptorSet & {
            writes[used] = { .dstSet = set, .dstBinding = binding, .descriptorCount = 1, .descriptorType = binding_type(binding) };
            return writes[used++];
        };
        for (uint32_t b = 0; b < 3; b++) {
            const int image = pass.read[b];
            if (image < 0)
                continue;
            image_infos[b] = { .sampler = sampler,
                .imageView = image == source_image ? source : images[image].view,
                .imageLayout = image == source_image ? layout : vk::ImageLayout::eGeneral };
            write(b).pImageInfo = &image_infos[b];
        }
        if (pass.write >= 0) {
            image_infos[3] = { .imageView = images[pass.write].view, .imageLayout = vk::ImageLayout::eGeneral };
            write(4).pImageInfo = &image_infos[3];
        }
        write(6).pBufferInfo = &buffer_info;
        state.device.updateDescriptorSets(used, writes.data(), 0, nullptr);

        std::array<float, 4> push{ pass.flags[0], pass.flags[1], 0.f, 0.f };
        if (pass.shader == Shader::Copy)
            push = { float(viewport.offset_x) / viewport.texture_width, float(viewport.offset_y) / viewport.texture_height,
                float(viewport.width) / viewport.texture_width, float(viewport.height) / viewport.texture_height };
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute, pipelines[static_cast<int>(pass.shader)]);
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, pipeline_layout, 0, set, {});
        cmd.pushConstants(pipeline_layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), push.data());
        const Size groups = group_count(pass.pixels);
        cmd.dispatch(groups.width, groups.height, 1);
        memory_barrier(cmd, Stage::eComputeShader, Access::eShaderWrite, Stage::eComputeShader, Access::eShaderRead | Access::eShaderWrite);
#if ECV_LAB_PROF
        if (slot.times) {
            cmd.writeTimestamp(Stage::eComputeShader, slot.times, n + 1);
            slot.timed[n] = static_cast<int>(pass.shader);
        }
#endif
    }
    // the screen filter samples the middle frame, the CPU reads the counts
    memory_barrier(cmd, Stage::eComputeShader, Access::eShaderWrite, Stage::eFragmentShader | Stage::eComputeShader | Stage::eHost,
        Access::eShaderRead | Access::eHostRead);
    current ^= 1;

#if ECV_LAB_PROF
    generated += make_middle;
    const auto now = std::chrono::steady_clock::now();
    if (now - logged >= std::chrono::seconds(5)) {
        // the measuring build compiles the lower levels out
        double gpu_ms = 0;
        std::string each;
        for (uint32_t n = 0; n < shader_count; n++) {
            gpu_ms += shader_ms[n];
            each += fmt::format(" {:.2f}", gpu_samples ? shader_ms[n] / gpu_samples : 0.0);
        }
        logging::lab_error(logging::lab_text("ECVFRAMEGEN {}x{} mode {}: {} game frames, {} generated, {} shown, GPU {:.2f} ms per frame; unchanged {}, cuts {}, motion {}, resting {}; copy luma stats motion select smooth warp{}", size.width,
            size.height, static_cast<int>(mode), game_frames, generated, game_frames + generated, gpu_samples ? gpu_ms / gpu_samples : 0.0, scenes[0], scenes[1], scenes[2], resting, each));
        scenes = {};
        logged = now;
        game_frames = generated = gpu_samples = resting = 0;
        shader_ms = {};
    }
#endif
    return make_middle;
}

void FrameGenerator::destroy() {
    const vk::Device device = state.device;
    for (auto &image : images)
        image.destroy();
    for (Slot &slot : slots) {
        device.destroy(slot.pool);
        slot.stats.destroy();
#if ECV_LAB_PROF
        device.destroy(slot.times);
#endif
    }
    slots.clear();
    for (auto &pipeline : pipelines) {
        device.destroy(pipeline);
        pipeline = nullptr;
    }
    device.destroy(pipeline_layout);
    device.destroy(set_layout);
    device.destroy(sampler);
    pipeline_layout = nullptr;
    set_layout = nullptr;
    sampler = nullptr;
    size = {};
    pacer.reset();
    recorded_number = 0;
    unchanged_in_a_row = 0;
}

} // namespace renderer::vulkan
