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

#pragma once

#include <renderer/vulkan/types.h>
#include <vkutil/objects.h>

#include "screen_filters.h"
#include <renderer/vulkan/frame_gen.h>
#include "emucorev/shaders/vulkan_shader_chain.h"
#include <util/frame_pacing.h>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace renderer::vulkan {

struct VKState;

#ifdef __ANDROID__
bool has_android_surface();
#endif

class ScreenRenderer {
public:
    VKState &state;

    vk::SurfaceKHR surface;
    vk::SwapchainKHR swapchain;

    vk::SurfaceCapabilitiesKHR surface_capabilities;
    vk::SurfaceFormatKHR surface_format;
    vk::PresentModeKHR present_mode{};
    // v-sync setting, applied to the present mode on the next swapchain (re)build
    bool vsync_enabled = true;
    void select_present_mode();
    // window-orientation size every screen pass renders at
    vk::Extent2D extent;
    uint32_t swapchain_size{};
    // The render targets of the screen passes, one per swapchain image, in the window's orientation: the
    // swapchain images themselves, or with pre-rotation the images the final pass rotates into them.
    std::vector<vk::Image> swapchain_images;
    std::vector<vk::ImageView> swapchain_views;
    std::vector<vk::Framebuffer> swapchain_framebuffers;
    std::vector<vk::CommandBuffer> command_buffers;
    std::vector<vk::Fence> fences;
    std::vector<vk::Semaphore> image_acquired_semaphores;
    std::vector<vk::Semaphore> image_ready_semaphores;
    // when the display gave the picture back, for the time the GPU is said to work (DisplayReleaseRequest)
    DisplayReleaseSlots release_slots;
    std::array<vk::Fence, 4> release_fences{};
    std::optional<size_t> release_slot; // of the picture acquired last
    void take_release_slot();
    bool swapchain_has_storage = false;

    // renderpass used when no effect is done previously (clear the swapchain content)
    vk::RenderPass default_render_pass;
    // renderpass used after a post-processing pass clearing the swapchain, compatible with the default render pass
    vk::RenderPass post_filter_render_pass;
    // renderpass used to (partially) prevent a driver bug using stock adreno drivers
    vk::RenderPass stock_adreno_pass;

    std::unique_ptr<ScreenFilter> filter;

    std::vector<vkutil::Image> vita_surface;
    // where the CPU puts the picture for it: the GPU may still read the one of the frame before
    std::vector<vkutil::Buffer> vita_surface_staging;

    vk::CommandBuffer current_cmd_buffer;

    // these are used by the gui
    uint32_t swapchain_image_idx = ~0;
    // between 0 and swapchain_size - 1, used as the index for semaphores
    int current_frame = 0;
    // set when the swapchain needs to be rebuilt before the next acquire
    bool need_rebuild = false;
    // a size disagreement that lasts one frame should not cause a swapchain rebuild
    int size_mismatch_frames = 0;
    // why the last rebuild happened, for the log
    const char *rebuild_reason = "initial";
    // the swapchain images were created with eTransferDst (required by render_transfer)
    bool support_swapchain_transfer_dst = false;

    // set when we also need to recreate the surface before rebuilding swapchain
    bool need_surface_recreate = false;

    // the frame between two frames of the game; holds nothing while off
    FrameGenerator generator;
    // how long after it is handed over the next picture is shown (the present thread waits, never the render thread)
    std::chrono::nanoseconds present_delay{ 0 };
    // or when it is to be seen (steady clock, 0 = at once): the system holds it back, and no thread of ours waits
    int64_t present_at = 0;
    bool present_learns = false; // and what became of it goes into present_lead
    std::atomic<int64_t> present_lead{ frame_gen::Lead{}.get() };
    bool takes_times() const;
    std::chrono::nanoseconds image_wait{ 0 }; // render thread: waited for pictures of the screen, for frame generation
    bool has_present_thread() const {
        return present_thread.joinable();
    }
    // waits until no present is queued or running (before the swapchain, its semaphores, our images or the device go away);
    // a picture that is being held back goes out at once
    void drain_present();

    ScreenRenderer(VKState &state);

    bool create();
    // called after the logical device has been created
    bool setup();
    void cleanup();

    bool acquire_swapchain_image();
    void begin_default_render_pass();
    void render(vk::ImageView image_view, vk::ImageLayout layout, const Viewport &viewport,
        const emucorev::shaders::ShaderChainImage *shader_source = nullptr);
    bool swap_window();
    void set_filter(const std::string_view &filter);
    void set_retroarch_shader_preset(std::string absolute_path);
    void set_retroarch_shader_parameter(std::string name, float value);
    void clear_retroarch_shader_parameters();
    std::string retroarch_shader_error() const;

private:
    struct PresentRequest {
        vk::SwapchainKHR swapchain;
        uint32_t image_index = 0;
        vk::Semaphore wait_semaphore;
        std::chrono::steady_clock::time_point not_before{};
        int64_t seen_at = 0;
        bool learns = false;
    };

    // Present thread: one request waits in the slot while the previous one is inside vkQueuePresentKHR, so the
    // render thread keeps recording while a FIFO present blocks on the panel.
    void start_present_thread();
    void stop_present_thread();
    void present_thread_main();
    vk::Result present_now(const PresentRequest &request);
    // present thread: when the pictures with a time were really seen
    void learn_lead(vk::SwapchainKHR from);
    frame_gen::Lead lead;
    vk::SwapchainKHR refresh_of;
    int64_t refresh_ns = 0;
    // the next frame gets a new surface and a new swapchain
    void replace_surface(const char *reason);
#if ECV_LAB_PROF
    int surfaces_made = 0;
#endif
    // applies the outcome of a present (the result of the previous asynchronous one when presenting on the thread)
    bool handle_present_result(vk::Result result);

    std::thread present_thread;
    std::mutex present_mutex;
    std::condition_variable present_cv;
    std::optional<PresentRequest> present_pending;
    bool present_busy = false;
    bool present_quit = false;
    bool present_hurry = false;
    // vk::Result of the last failed or suboptimal asynchronous present not yet consumed by the render thread;
    // 0 (success) = none
    std::atomic<int> present_async_result{ 0 };

    // Pre-rotation (frame_pacing::PreRotation): the swapchain is created in the panel's orientation with the
    // surface's current transform as preTransform and the frame, rendered in the window's orientation into
    // pre_rotation_sources, is rotated into the presented image by one draw at the end of the frame.
    frame_pacing::PreRotation pre_rotation = frame_pacing::PreRotation::None;
    // the surface's current transform when the swapchain was created (a change asks for a rebuild)
    vk::SurfaceTransformFlagBitsKHR created_surface_transform = vk::SurfaceTransformFlagBitsKHR::eIdentity;
    // presented image size (the panel's orientation when pre-rotated)
    vk::Extent2D swapchain_extent;
    std::vector<vk::Image> present_images;
    std::vector<vk::ImageView> present_views;
    std::vector<vk::Framebuffer> present_framebuffers;
    std::vector<vkutil::Image> pre_rotation_sources;
    vk::ShaderModule pre_rotation_vertex_shader;
    vk::ShaderModule pre_rotation_fragment_shader;
    vk::Sampler pre_rotation_sampler;
    vk::DescriptorSetLayout pre_rotation_set_layout;
    vk::PipelineLayout pre_rotation_pipeline_layout;
    vk::Pipeline pre_rotation_pipeline;
    vk::DescriptorPool pre_rotation_descriptor_pool;
    std::vector<vk::DescriptorSet> pre_rotation_sets;
    vkutil::Buffer pre_rotation_quad;
    bool create_pre_rotation_pipeline();
    // the window-orientation targets for the swapchain images just created; false when they cannot be made
    bool create_pre_rotation_targets(vk::ImageUsageFlags usage);
    void destroy_pre_rotation_targets();
    void destroy_pre_rotation_pipeline();
    void record_pre_rotation();
    bool surface_transform_changed();

    void create_render_pass();
    void create_layout_sync();
    bool create_swapchain();
    bool note_size_mismatch(bool mismatched);
    vk::Pipeline create_graphics_pipeline_impl(std::array<vk::PipelineShaderStageCreateInfo, 2> &shader_stages);
    bool create_graphics_pipelines();
    void copy_to_vao(const void *data);
    void create_surface_image();
    void destroy_swapchain();
    bool ensure_swapchain();
    bool rebuild_swapchain_if_visible();
    bool surface_matches_window_size();
    vk::Viewport display_viewport() const;
    emucorev::shaders::VulkanShaderChain shader_chain;
};
} // namespace renderer::vulkan
