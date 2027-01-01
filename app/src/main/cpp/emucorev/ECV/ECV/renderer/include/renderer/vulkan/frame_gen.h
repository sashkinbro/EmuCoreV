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

#include <renderer/frame_gen_model.h>
#include <vkutil/objects.h>

#include <array>
#include <chrono>
#include <string>
#include <vector>

namespace renderer::vulkan {

struct VKState;
struct Viewport;

// Makes the frame between the last two frames of the game with compute shaders (shaders-builtin/vulkan/framegen_*.comp,
// the list of passes is frame_gen::passes). Holds nothing while frame generation is off. Render thread only.
class FrameGenerator {
public:
    explicit FrameGenerator(VKState &state)
        : state(state) {}

    // Once for every picture about to be shown, before record. new_frame: it is one of the game, no repaint.
    // panel_milli_hz: rate of the screen, 0 unknown. can_delay: the real frame can be held back without blocking this thread.
    // waited_ns: how long this thread waited for pictures of the screen since the last call; lead_ns: frame_gen::Lead
    frame_gen::Plan next_frame(frame_gen::Mode mode, bool new_frame, bool paused, int64_t panel_milli_hz, bool can_delay, int64_t waited_ns, int64_t lead_ns);

    // Records the work on a new frame of the game into cmd, outside a render pass. slot: the swapchain image cmd belongs to,
    // its earlier work is done. source: the picture of the game. true: middle() is a frame to show before this one.
    bool record(vk::CommandBuffer cmd, uint32_t slot, vk::ImageView source, vk::ImageLayout layout, const Viewport &viewport, bool make_middle);

    const vkutil::Image &middle() const {
        return images[frame_gen::middle_image];
    }

    // the device is idle
    void destroy();

private:
    struct Slot {
        vk::DescriptorPool pool;
        vkutil::Buffer stats;
        bool stats_written = false;
#if ECV_LAB_PROF
        vk::QueryPool times;
        std::array<int, frame_gen::max_passes> timed{}; // the shader of every pass timed
        uint32_t timed_count = 0;
#endif
    };

    VKState &state;
    frame_gen::Mode mode = frame_gen::Mode::Off;
    frame_gen::Pacer pacer;
    frame_gen::Guard guard;
    frame_gen::Size size;
    std::array<vkutil::Image, frame_gen::image_count> images;
    std::vector<Slot> slots;
    vk::Sampler sampler;
    vk::DescriptorSetLayout set_layout;
    vk::PipelineLayout pipeline_layout;
    std::array<vk::Pipeline, frame_gen::shader_count> pipelines{};
    uint32_t current = 0; // which of the two kept pictures is written next
    uint64_t frame_number = 0; // of the new frames of the game
    uint64_t recorded_number = 0; // the last one kept
    int unchanged_in_a_row = 0;
    bool failed = false;

#if ECV_LAB_PROF
    std::chrono::steady_clock::time_point logged{};
    uint32_t generated = 0, game_frames = 0, resting = 0;
    std::array<double, frame_gen::shader_count> shader_ms{};
    uint32_t gpu_samples = 0;
    std::array<uint32_t, 3> scenes{}; // unchanged, cut, motion
    std::vector<std::string> lab_frames;
    int64_t lab_last = 0;
    bool lab_allowed = false;
#endif

    bool create_pipelines();
    void create_images(frame_gen::Size picture);
    Slot &slot_at(uint32_t slot);
    void read_back(Slot &slot);
};

} // namespace renderer::vulkan
