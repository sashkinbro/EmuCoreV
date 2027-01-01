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

#include <renderer/fetch_watch.h>
#include <renderer/state.h>
#include <renderer/types.h>

#include <renderer/vulkan/colour_format_model.h>
#include <renderer/vulkan/depth_stencil_model.h>
#include <renderer/vulkan/gpu_caps.h>
#include <renderer/vulkan/memory_stock.h>
#include <renderer/vulkan/msaa.h>
#include <renderer/vulkan/overlay_renderer.h>
#include <renderer/vulkan/decode_cost.h>
#include <renderer/vulkan/pipeline_cache.h>
#include <renderer/vulkan/sampler_support.h>
#include <renderer/vulkan/screen_renderer.h>
#include <renderer/vulkan/guest_forward.h>
#include <renderer/vulkan/surface_cache.h>
#include <renderer/vulkan/surface_sync.h>
#include <renderer/vulkan/types.h>
#include <threads/recycler.h>

#include <atomic>
#include <mutex>
#include <optional>
#include <unordered_map>

struct Config;

namespace renderer::vulkan {

enum class LinuxSurfaceType {
    Unknown,
    Wayland,
    Xlib,
    Xcb
};

struct Viewport {
    uint32_t offset_x;
    uint32_t offset_y;
    uint32_t width;
    uint32_t height;
    uint32_t texture_width;
    uint32_t texture_height;
};

struct VKState : public renderer::State {
    MemState *mem;

    // 0 = automatic, > 0 = order in instance.enumeratePhysicalDevices
    int gpu_idx;

    VKSurfaceCache surface_cache;
    MsaaState msaa_state;
    PipelineCache pipeline_cache;
    VKTextureCache texture_cache;

    vk::Instance instance;
    vk::Device device;
    bool support_device_fault = false;
    // VK_EXT_memory_budget enabled and VMA created with it: live heap budget/usage (texture cache budget, texture_memory.h)
    bool support_memory_budget = false;
    // capability layer + the path table chosen from it at device creation (gpu_caps.h)
    GpuCaps gpu_caps;
    Strategy gpu_strategy;
    // the forced lower tiers the strategy was chosen with (debug flag files / ECV_FORCE_PATHS); kept for a re-choice after a start-up self-test
    ForcedPaths gpu_forced;
    // zero-copy mapping start-up self-test (native_buffer.cpp, gpu_caps.h judge_zero_copy): verdict, where it came from
    // (selftest / cache / forced / unsupported) and the measurement; `mapping_paths` are the mapping keys of the ECVLAB paths line
    ZeroCopyVerdict zero_copy_verdict = ZeroCopyVerdict::NotRun;
    std::string zero_copy_source = "unsupported";
    ZeroCopyMeasurement zero_copy;
    std::string mapping_paths;
    // RenderPath::DynamicRendering: scenes use vkCmdBeginRendering (+ local read), no VkRenderPass/VkFramebuffer objects
    bool use_dynamic_rendering = false;
    // The driver executes secondary command buffers (tried at start-up). MaliSX2 skips them without an error: every pass of a game was lost and
    // the screen stayed black. Without them a pass is a primary command buffer of its own, begun before its draws (VKContext::begin_deferred_pass).
    bool secondary_passes = true;
    bool custom_driver = false; // the one the user chose runs, not the system's
    // Strategy::extended_dynamic_state: cull mode is dynamic state set per draw (pipeline_cache.cpp, scene.cpp)
    bool use_extended_dynamic_state = false;
    // DriverFacts::stencil_ops_lost: the dynamic stencil state is recorded before every draw that uses the stencil
    bool stencil_ops_lost = false;
    // Full EDS1 (topology class + depth/stencil dynamic state)
    bool use_extended_dynamic_state_full = false;
    // Fine-grained EDS1 mask (EdsDynamicBits in pipeline_fast_key.h)
    uint32_t eds_dynamic_mask = 0;
    // VK_EXT_pipeline_creation_cache_control: non-blocking probe on async path when pipeline is already in VkPipelineCache
    bool use_pipeline_cache_control = false;
    // VK_EXT_vertex_input_dynamic_state: bind vertex input state dynamically per draw, deduplicating vertex layout permutations
    bool use_vertex_input_dynamic_state = false;
    // VK_EXT_graphics_pipeline_library: modular precompiled libraries + fast-link + async LTO
    bool use_graphics_pipeline_library = false;

    bool eds_has_topo() const { return (eds_dynamic_mask & EDS_PRIMITIVE_TOPO) != 0; }
    bool eds_has_depth() const { return (eds_dynamic_mask & EDS_DEPTH_STATE) != 0; }
    bool eds_has_stencil() const { return (eds_dynamic_mask & EDS_STENCIL_STATE) != 0; }
    // FbFetchPath::CopySnapshot: framebuffer-fetch draws read a snapshot copy of the attachment (set from the strategy or the start-up self-test verdict)
    bool use_copy_snapshot = false;
    // SubmitTracking::TimelineSemaphore: every scene submit signals ++submit_counter (render thread only); null when fences are used
    vk::Semaphore submit_timeline = nullptr;
    uint64_t submit_counter = 0;
    DecodeCostMeter decode_cost;
    // While a loaded state prepares its first frames the render thread lets the GPU finish each submit before it queues the next one:
    // the burst of the first scene reaches the GPU in portions, never as one backlog (set by the savestate load warm-up).
    std::atomic<bool> submit_backpressure{ false };
    void wait_submit_if_backpressure(uint64_t value) {
        if (!submit_backpressure.load(std::memory_order_relaxed) || !submit_timeline || value == 0)
            return;
        const vk::SemaphoreWaitInfo wait{ .semaphoreCount = 1, .pSemaphores = &submit_timeline, .pValues = &value };
        while (!render_abort.load(std::memory_order_relaxed)) {
            const vk::Result result = device.waitSemaphoresKHR(wait, 100'000'000ULL);
            if (result != vk::Result::eTimeout)
                break;
        }
    }
    // Submits the GPU has not finished yet (render thread only; 0 when submits are tracked by fences)
    uint64_t submit_lag() const {
        if (!submit_timeline)
            return 0;
        try {
            const uint64_t done = device.getSemaphoreCounterValueKHR(submit_timeline);
            return submit_counter > done ? submit_counter - done : 0;
        } catch (const vk::SystemError &) {
            return ~0ull;
        }
    }

    ScreenRenderer screen_renderer;
    OverlayRenderer overlay_renderer;

    // Used for memory allocation and general query later.
    vk::PhysicalDevice physical_device;
    vk::PhysicalDeviceProperties physical_device_properties;
    vk::PhysicalDeviceFeatures physical_device_features;
    vk::PhysicalDeviceMemoryProperties physical_device_memory;
    std::vector<vk::QueueFamilyProperties> physical_device_queue_families;
    // combined depth+stencil format for attachments with no guest surface behind them (and the fallback of everything else)
    vk::Format deep_stencil_use;
    // host format of a GXM colour base format as probed at start up (GpuCaps::colour_format, P7); nothing for a format the renderer does not render to,
    // the legacy mapping while the probe has not run
    std::optional<colourmodel::SurfaceFormatTable::Entry> colour_entry(const SceGxmColorBaseFormat base) const {
        const colourmodel::Fmt f = colourmodel::fmt_of(base);
        if (f == colourmodel::Fmt::Count)
            return std::nullopt;
        const GpuCaps::ColourFormatCap &cap = gpu_caps.colour_format[static_cast<size_t>(f)];
        if (cap.host_format == 0)
            return colourmodel::SurfaceFormatTable()[f];
        return colourmodel::SurfaceFormatTable::Entry{ static_cast<vk::Format>(cap.host_format), static_cast<colourmodel::Repack>(cap.repack), cap.blend_ok, cap.lossy, cap.forced };
    }
    // host format of each GXM depth/stencil class, chosen from the probed format features (screen_renderer.cpp setup)
    std::array<vk::Format, static_cast<size_t>(dsmodel::DsClass::Count)> ds_class_format{};

    vk::Format ds_format_for(dsmodel::DsClass c) const {
        const vk::Format f = ds_class_format[static_cast<size_t>(c)];
        return f == vk::Format::eUndefined ? deep_stencil_use : f;
    }

    vma::Allocator allocator;
    // the memory blocks the allocator cuts images and buffers out of (create_allocator)
    MemoryStock<VkDeviceMemory> memory_stock;

    uint32_t general_family_index = 0;
    uint32_t transfer_family_index = 0;
    uint32_t general_queue_last = 0;
    uint32_t transfer_queue_last = 0;
    vk::Queue general_queue;
    vk::Queue transfer_queue;
    // Second queue of the general family when the device exposes one: the present thread presents on it
    // so a blocking vkQueuePresentKHR never holds up submissions. Equals general_queue when the family has a
    // single queue (the screen renderer then presents on the render thread).
    vk::Queue present_queue;
    // Held by the present thread around vkQueuePresentKHR and by wait_device_idle(): vkDeviceWaitIdle
    // needs every queue externally synchronised.
    std::mutex present_queue_mutex;
    void wait_device_idle();

    // These might be merged into one queue, but for now they are different.
    vk::CommandPool general_command_pool;
    // Transfer pool has transient bit set.
    vk::CommandPool transfer_command_pool;
    // command pool which can be used from multiple thread
    vk::CommandPool multithread_command_pool;
    std::mutex multithread_pool_mutex;

    // objects for which one copy is needed for every frame being rendered at the same time
    std::array<FrameObject, MAX_FRAMES_RENDERING> frames;
    // To reset the pools of a frame takes a driver up to a tenth of the frame: it gives every block of every command buffer back one by one.
    // A frame that begins takes clean ones instead.
    Recycler<FrameCommands> frame_commands;
    // start at 1 because last_frame_waited is set to 0
    int current_frame_idx = 1;
    // Monotonic epoch for shared frame-slot pool resets; context frame counters are local.
    uint64_t frame_epoch = 1;

    // vector of descriptor pools used for the frame descriptor, they are not really used anywhere
    // but it's better to keep a reference to them somewhere
    std::deque<vk::DescriptorPool> frame_descriptor_pools;

    // only used when memory mapping is enabled
    std::map<Address, MappedMemory, std::greater<Address>> mapped_memories;

#ifdef __ANDROID__
    struct CachedNativeBuffer {
        MappedMemory mapping;
        void *mapped_location;
    };
    std::unordered_map<uint64_t, CachedNativeBuffer> native_buffer_cache;
    uint64_t native_buffer_cache_bytes = 0;
    void release_cached_native_buffer(CachedNativeBuffer &cached);
    void trim_native_buffer_cache(uint64_t budget);
#endif
    // used with double buffer memory trapping
    BufferTrapping buffer_trapping;
    GuestForward guest_forward;
    MemState *memory_that_asks = nullptr; // its before_open leads here
    std::atomic<bool> mirrors_are_cached{ true }; // the memory of the mapped buffers of DoubleBuffer, for the processor
    // modify the behavior of trapping on vertex buffers if there are shader stores
    bool has_shader_store = false;
    // DriverFacts::fetches_unaligned_vertices of the GPU in use
    bool fetches_unaligned_vertices = false;
    // DriverFacts::converting_copies_allocate
    bool converting_copies_allocate = false;

    // queue where we put requests that need to wait for the GPU
    Queue<WaitThreadRequest> request_queue;
    std::atomic<size_t> gpu_request_reader_count{ 0 };

    // fatal GPU error: stop accepting GPU wait requests so waiters are released
    void abort_backend_queues() override {
        request_queue.abort();
    }

    vkutil::Image default_image;
    vkutil::Image default_raw_image;
    vkutil::Buffer default_buffer;

    // mirror-clamp / YCbCr capabilities and sampler limits chosen at device creation (P4/P6)
    SamplerDeviceSupport sampler_device_support;
    renderer::SamplerSupport sampler_support;

    bool support_fsr = false;
    // support for the VK_KHR_uniform_buffer_standard_layout extension, needed for memory mapping and texture viewport
    bool support_standard_layout = false;
    bool dual_source_blend = false; // two sources in the blend of one attachment (shader/fetch_blend.h)
    vkutil::Buffer fetch_watch_buffer;
    renderer::FetchWatch fetch_watch;
    bool support_rasterized_order_access = false;
    LinuxSurfaceType linux_surface_type = LinuxSurfaceType::Unknown;

#ifdef __ANDROID__
    bool support_android_buffer_import = false;
    bool support_display_timing = false; // a picture can be told when to be seen
    bool support_unix_fd_import = false;
#endif

    VKState(int gpu_idx);

    bool init() override;
    bool create(std::unique_ptr<renderer::State> &state, const Config &config);
    void late_init(const Config &cfg, const std::string_view game_id, MemState &mem) override;
    void cleanup() override;

    TextureCache *get_texture_cache() override {
        return &texture_cache;
    }

    void render_frame(DisplayState &display, const GxmState &gxm, MemState &mem) override;
    void swap_window() override;
    bool is_present_blocking() const override {
        return screen_renderer.present_mode == vk::PresentModeKHR::eFifo
            || screen_renderer.present_mode == vk::PresentModeKHR::eFifoRelaxed;
    }
    FirstPresentReadiness::Ticket restore_presentation_ticket;
    std::vector<uint32_t> dump_frame(DisplayState &display, uint32_t &width, uint32_t &height) override;

    uint32_t get_features_mask() override;
    int get_supported_filters() override;
    void set_screen_filter(const std::string_view &filter) override;
    int get_max_anisotropic_filtering() override;
    void set_anisotropic_filtering(int anisotropic_filtering) override;
    int get_max_2d_texture_width() override;
    void set_async_compilation(bool enable) override;

    bool map_memory(MemState &mem, Ptr<void> address, uint32_t size) override;
    bool map_memory_page_table_fallback(MemState &mem, Ptr<void> address, uint32_t size);
    void unmap_memory(MemState &mem, Ptr<void> address) override;
    void wait_gpu_idle() override;
    void reset_caches() override;
    // Save-state teardown/reconstruction; no new GPU work may be submitted.
    bool prepare_state_restore_teardown(std::string &error);
    bool reset_frame_runtime_for_restore(std::string &error);
    void flush_surfaces(MemState &mem) override;
    void fetch_asked_pictures() override;
    // return the matching buffer and offset for the memory location
    std::tuple<vk::Buffer, uint32_t> get_matching_mapping(const Ptr<void> address);
    // return the GPU buffer device address matching this one
    uint64_t get_matching_device_address(const Address address);
    // the mapping containing a guest address / the start of the first mapping above it (surface_sync.h for_each_mapped_part)
    std::optional<GuestSpan> mapping_span_at(uint64_t address) const;
    std::optional<uint64_t> next_mapping_start(uint64_t address) const;
    // DoubleBuffer: copies rows of a surface write-back from the mappings' mirror buffers to guest memory, each part from the
    // mapping that holds it (a surface can span adjacent mappings); unmapped bytes are skipped. Returns the bytes copied.
    // where the GPU's copy of this part of the guest's memory is mapped; null if it is not in one mapping
    const uint8_t *mirror_of(Address first, uint64_t size) const;
    uint64_t copy_mirrors_to_guest(const MemState &mem, Address first, uint32_t row_stride, uint32_t row_bytes, uint32_t row_count);
    std::string_view get_gpu_name() override;
    uint32_t get_gpu_version() override;

    void precompile_shader(const ShadersHash &hash) override;
    void preclose_action() override;
    bool game_paused() override;
    // Writes the new pipelines when it is time; now: whatever is new. false: the last save is still being written.
    bool save_pipelines(bool now);

    // dumps the resolved device/driver/feature configuration to the log, once, from late_init
    void log_gpu_configuration(const Config &cfg);
    void log_device_fault();

    inline FrameObject &frame() {
        return frames[current_frame_idx];
    }
};
} // namespace renderer::vulkan
