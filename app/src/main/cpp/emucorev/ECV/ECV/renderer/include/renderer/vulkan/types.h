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

#include <renderer/release_slots.h>
#include <renderer/texture_answers.h>
#include <renderer/texture_cache.h>
#include <renderer/vulkan/texture_sets.h>
#include <renderer/vulkan/msaa.h>
#include <renderer/vulkan/surface_cache.h>

#include <renderer/types.h>
#include <renderer/vulkan/depth_stencil_model.h>
#include <renderer/vulkan/raster_model.h>
#include <renderer/vulkan/scene_writes.h>
#include <renderer/vulkan/surface_sync.h>
#include <renderer/vulkan/bound_sets.h>
#include <renderer/vulkan/guest_copies.h>
#include <renderer/vulkan/guest_span_set.h>
#include <renderer/vulkan/piece_copies.h>
#include <renderer/vulkan/recent_entries.h>
#include <renderer/vulkan/stencil_once.h>
#include <renderer/vulkan/buffer_store_model.h>
#include <renderer/vulkan/visibility_model.h>
#include <shader/fetch_lift.h>
#include <shader/uniform_block.h>
#include <renderer/vulkan/frame_command_buffer_cursor.h>
#include <renderer/vulkan/texture_memory.h>
#include <renderer/vulkan/tex_decode.h>
#include <renderer/vulkan/yuv_convert.h>
#include <renderer/vulkan/vertex_stream.h>
#include <atomic>
#include <chrono>
#include <memory>
#include <unordered_map>
#include <vkutil/objects.h>

struct MemState;

namespace renderer::vulkan {

struct VertexInputDynamicCache {
    std::vector<vk::VertexInputBindingDescription2EXT> bindings;
    std::vector<vk::VertexInputAttributeDescription2EXT> attributes;
};

struct VKState;
struct VKRenderTarget;

constexpr int NB_TEXTURE_STAGING_BUFFERS = 16;

constexpr bool is_frame_timestamp_in_flight(const uint64_t frame_timestamp, const uint64_t current_frame_timestamp) {
    return frame_timestamp != ~uint64_t{ 0 }
    && frame_timestamp <= current_frame_timestamp
        && current_frame_timestamp - frame_timestamp < MAX_FRAMES_RENDERING;
}

struct TextureStagingBuffer {
    vkutil::Buffer buffer;
    uint32_t used_so_far = 0;
    uint64_t scene_timestamp = ~0;
    uint64_t frame_timestamp = ~0;
    vk::Fence waiting_fence;
    // timeline tracking: a scene can be recorded and submitted in several parts, each with its own fence (waiting_fence only names
    // the first), so the buffer carries its own stamp. `unsubmitted` = used by commands recorded since the last submit; that submit
    // (on_scene_submitted) stamps it with its timeline value, and the GPU is done with the buffer once the timeline reached it.
    bool unsubmitted = false;
    uint64_t submit_value = 0;
};

struct TextureImage {
    vkutil::Image texture;
    bool is_cube = false;
    uint16_t mip_count = 1;
    uint32_t memory_needed = 0;
    // staging bytes of one upload of the whole texture: memory_needed plus the guest bytes the GPU decode stages next to the pixels
    uint32_t staging_needed = 0;
};

struct TextureCacheEntry {
    // the image may serve other entries with the same content too (shared_images.h); its bytes (VMA) count against the texture budget
    // (texture_memory.h). Null: none yet
    SharedImages<TextureImage>::Node *shared = nullptr;
    TextureImage &image() const { return shared->image; }
    // GPU side of a YUV texture (null for every other texture)
    std::unique_ptr<YuvEntryData> yuv;
};

// Handles of a texture image the cache dropped, destroyed once the GPU completed every submit that could read it.
struct RetiredImage {
    vk::Image image;
    vk::ImageView view;
    vk::Sampler sampler;
    vma::Allocation allocation;
};

// What sync_texture binds for one texture of the guest
struct TextureAnswer {
    vk::ImageView view;
    vk::Sampler sampler;
    vk::ImageLayout layout{};
    SceGxmTextureFormat guest_format{};
    bool is_typeless_cast = false;
    bool cast_phase_hi = false;
    bool is_raw_bits = false;

    bool operator==(const TextureAnswer &) const = default;
};

struct VKTextureCache : public TextureCache {
    VKState &state;

    TextureAnswers<TextureAnswer> answers;

    uint64_t release_all_cached_textures();

    // destroys every cached GPU image/sampler and clears the host-side lookup tables
    void reset();

    TextureStagingBuffer staging_buffers[NB_TEXTURE_STAGING_BUFFERS];
    uint32_t staging_idx = 0;
    uint64_t last_waited_scene = 0;
    uint64_t current_scene_timestamp;

    std::array<TextureCacheEntry, TextureCacheSize> textures;
    std::vector<vk::Sampler> samplers;

    // ---- memory policy (texture_memory.h, B158) ----
    // dropped images waiting for the GPU (timeline submit tracking; with fences they go to the frame destroy queue)
    texmem::RetireQueue<RetiredImage> retired_images;
    // every image the cache currently owns, those kept for a content that may come back included
    SharedImages<TextureImage> images;
    uint64_t resident_bytes() const { return images.total_bytes(); }
    // budget from the probed device-local heap, and the cap learned from an allocation failure (0 = none)
    uint64_t static_budget_bytes = 0;
    uint64_t learned_cap_bytes = 0;
    // live heap budget (VK_EXT_memory_budget), refreshed every budget_refresh_misses misses
    texmem::HeapState heap_state;
    uint32_t misses_since_heap_query = 0;
    static constexpr uint32_t budget_refresh_misses = 16;
    // diagnostics (WARN line every few seconds while memory moves, see log_memory_state)
    uint64_t evictions_total = 0;
    uint64_t retired_total = 0;
    uint64_t alloc_failures_total = 0;
    uint64_t last_logged_resident = 0;
    std::chrono::steady_clock::time_point next_memory_log{};
    // once per frame: one WARN line with the cache budget state and the VMA heap usage when it changed by >= 32 MiB
    void log_memory_state();

    // a scene submit signalled `timeline_value`: the images dropped since the previous submit are covered by it
    void on_scene_submitted(uint64_t timeline_value);
    // a submit that only carries prerender commands signalled `timeline_value`: the staging buffers used so far are covered by it
    void stamp_staging(uint64_t timeline_value);
    // waits for the submit that last used the staging buffer, so it can be reset / resized / rewritten. False when aborted.
    bool wait_staging_idle(TextureStagingBuffer &staging);
    // destroys at most max_objects dropped images the GPU is done with
    void collect_retired(size_t max_objects = texmem::max_destroys_per_collect);
    // the cache slot uses its image no more; it goes with the last user, or later (texmem::unused_limit)
    void drop_image(TextureCacheEntry &entry);
    // the slot gets an image of its own, not created yet
    TextureImage &new_image(TextureCacheEntry &entry);
    // destroys an image nobody uses (deferred, tied to GPU completion)
    void retire_image(TextureImage &image, uint64_t bytes);
    void drop_yuv(TextureCacheEntry &entry);
    // evicts least recently used slots until `incoming` more bytes fit the budget
    void make_room(uint64_t incoming);
    // creates the image of the slot being configured; an out-of-memory failure evicts, waits for retired memory and retries
    void create_texture_image(vkutil::Image &image, const vk::ImageCreateInfo &image_info);

    TextureCacheEntry *current_texture = nullptr;
    const SceGxmTexture *gxm_texture = nullptr;
    vk::CommandBuffer cmd_buffer = nullptr;
    bool is_texture_transfer_ready = false;

    // YUV textures are converted on the GPU when the device allows it (see yuv_convert.h)
    YuvConverter yuv_converter;
    // PVRTC (and other guest texture formats) are decoded by compute shaders into the staging buffer (see tex_decode.h)
    TexDecoder tex_decoder;

    VKTextureCache(VKState &state);
    // get an available staging buffer, wait for one if all are busy
    void prepare_staging_buffer(bool is_configure = false);

    bool init(const fs::path &texture_folder, const std::string_view game_id);
    void select(size_t index, const SceGxmTexture &texture) override;
    void configure_texture(const SceGxmTexture &texture) override;
    void upload_texture_impl(SceGxmTextureBaseFormat base_format, uint32_t width, uint32_t height, uint32_t mip_index, const void *pixels, int face, uint32_t pixels_per_stride) override;
    void upload_done() override;
    bool use_image_with(const ImageContent &content) override;
    bool image_may_be_written() override;
    void image_holds(const ImageContent &content) override;
    bool supports_partial_upload() const override { return true; }
    bool gpu_may_write_guest_range(uint32_t begin, uint32_t end) const override;
    bool upload_yuv_gpu(const SceGxmTexture &texture, SceGxmTextureBaseFormat base_format, const uint8_t *src, uint32_t width, uint32_t height, uint32_t stride_pixels, uint32_t layout_width, uint32_t layout_height) override;
    bool upload_pvrtc_gpu(SceGxmTextureBaseFormat base_format, const uint8_t *src, uint32_t stored_bytes, uint32_t width, uint32_t memory_height,
        uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face) override;
    bool upload_bc_gpu(SceGxmTextureBaseFormat base_format, const uint8_t *src, uint32_t stored_bytes, uint32_t width, uint32_t memory_height,
        uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face, bool swizzled, bool decode) override;
    bool upload_gather_gpu(const uint8_t *src, uint32_t stored_bytes, const uint32_t *palette, uint32_t palette_bytes, uint32_t width, uint32_t memory_height,
        uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face, uint32_t layout, uint32_t op, uint32_t texel_bytes) override;
    void configure_sampler(size_t index, const SceGxmTexture &texture, bool no_linear) override;

    bool format_supports_linear_filter(vk::Format format);
    std::unordered_map<VkFormat, bool> linear_filter_support_cache;

    bool format_supports_sampled_image(vk::Format format);
    std::unordered_map<VkFormat, bool> sampled_image_support_cache;

    void import_configure_impl(SceGxmTextureBaseFormat base_format, uint32_t width, uint32_t height, bool is_srgb, uint16_t nb_components, uint16_t mipcount, bool swap_rb) override;

    vk::Sampler get_retrieved_sampler() const {
        return samplers[last_bound_sampler_index];
    }

    void cleanup();
};

struct FrameDescriptor {
    std::vector<vk::DescriptorSet> sets;
    int descriptors_idx = 0;
};

// The command pools of a frame and what was allocated from them
struct FrameCommands {
    vk::CommandPool render_pool;
    vk::CommandPool prerender_pool;

    // One pair for every scene of a frame, whatever it draws into, reused every frame. There are never more of them than a frame has needed:
    // the driver goes through all command buffers of a pool to reset it, also through those that nobody has recorded.
    struct SceneCommands {
        vk::CommandBuffer render, prerender;
    };
    std::vector<SceneCommands> scene_cmds;
    size_t scene_cursor = 0;
    // secondary command buffers of the deferred pass recording (allocated from render_pool, reused every frame)
    std::vector<vk::CommandBuffer> secondary_cmds;
    size_t secondary_cursor = 0;
    // extra prerender command buffers of the scenes that were split into several submits (allocated from prerender_pool, reused every frame)
    std::vector<vk::CommandBuffer> split_cmds;
    size_t split_cursor = 0;
};

struct FrameObject : FrameCommands {
    std::vector<vk::Fence> rendered_fences;
    // highest timeline value signalled by this frame slot's scene submits (0 = none / timeline tracking off)
    uint64_t rendered_timeline_value = 0;
    // Changes whenever this shared frame slot's command pools are reset.
    uint64_t pool_epoch = 0;

    // there are at most 16 different textures for a given stage
    // stage_descriptor[i] is the descriptor when using (i+1) textures
    TextureSets<vk::DescriptorSet> vert_descriptors[16];
    TextureSets<vk::DescriptorSet> frag_descriptors[16];

    // descriptor for the color surface
    FrameDescriptor color_descriptor;

    // destroy gpu objects MAX_FRAMES_RENDERING frames later to make sure they are no longer being used
    vkutil::DestroyQueue destroy_queue;
};

struct MappedMemoryBuffer {
    vk::DeviceMemory memory;
    vk::Buffer buffer;
};

struct ExternalBuffer {
    vk::DeviceMemory memory;
    void *extra;
};

struct MappedMemory {
    Address address;
    std::variant<ExternalBuffer, vkutil::Buffer> buffer_impl;
    vk::Buffer buffer;
    uint32_t size;
    uint64_t buffer_address; // device address of the guest range's first byte
    // offset of the guest range's first byte inside `buffer` (the zero-copy mappings place it so that guest and host pages line up)
    uint32_t buffer_offset = 0;
};

enum struct BufferType {
    Storage,
    Vertex,
    Index16,
    Index32
};

struct TrappedBuffer {
    uint32_t size = 0;
    // used by the index buffer to keep the max index
    uint32_t extra = ~0u;
    uint64_t edge_hash = 0;
    bool edge_hash_valid = false;
    // set by the write-protection callback (guest thread, fault handler) and read by the render thread. Shared with the
    // callback so that a protection outliving this entry (erased / cleared map) never writes freed memory.
    std::shared_ptr<std::atomic<bool>> dirty = std::make_shared<std::atomic<bool>>(false);
    uint8_t *mapped_location = nullptr;
    // the write-protected part [protect_begin, protect_end); the bytes of the buffer outside it (partial edge pages) are
    // compared with the mirror on every access instead
    Address protect_begin = 0;
    Address protect_end = 0;
    // the scene (GuestCopies) in which those bytes were brought up to date
    uint32_t edges_time = 0;

    TrappedBuffer() {}
};

// structure to track which buffer were trapped and if they have been modified
// this is used for: storage buffers, index buffers and vertex buffers
struct BufferTrapping {
    std::map<Address, TrappedBuffer> trapped_buffers;
    // the way to an entry without a walk through the map: thousands of draws a frame ask for the same few thousand buffers
    RecentEntries<TrappedBuffer> recent;
    // Used when no buffer trapping is applied
    TrappedBuffer temp_buffer;
    // the small buffers, copied without buffer trapping
    GuestCopies copies;
    // the uniform buffers that programs store to, and those from 64 KiB on
    PieceCopies pieces;

    VKState &state;

    BufferTrapping(VKState &state);
    TrappedBuffer *access_buffer(Address addr, uint32_t size, MemState &mem, bool always_trap = false, bool cover_everything = false);
    void bring_pieces(Address addr, uint32_t size, bool stored, MemState &mem);
    void remove_range(Address start, Address end);
};

// Use vulkan queries to implement visibility buffer
struct VisibilityBuffer {
    Address address;
    uint32_t size; // entries of the guest buffer
    vk::QueryPool query_pool;
    uint32_t pool_size; // query slots of the pool: one per entry plus visibility::spare_slots
    visibility::SceneQueries scene; // the queries begun in the current scene
};

// The slot results of one scene (copied to a host readable buffer) and what they mean; the entries are written to guest memory
// once the GPU has finished (wait thread, or inline without a wait thread).
struct VisibilityResolve {
    Address address = 0;
    std::vector<visibility::Activation> activations;
    std::vector<uint32_t> assumed_visible; // skipped SET draws, see visibility::SceneQueries
    vkutil::Buffer staging;                // not created when the scene has no query slot
};

struct VisibilityResolveRequest {
    std::shared_ptr<VisibilityResolve> resolve;
};

using DisplayReleaseSlots = ReleaseSlots<4>;

struct FenceWaitRequest {
    vk::Fence fence;
    // timeline submit tracking: value the scene submit signals on VKState::submit_timeline (0 = not used, wait on the fence)
    uint64_t timeline_value = 0;
    int64_t submitted_ns = 0; // CLOCK_MONOTONIC
};

// The picture drawn into last is still on the screen until [fence] is signalled, and the work submitted after this request stands behind it.
// Only for the time the GPU is said to work (GpuBusyTime): whoever takes the request out of the queue lets go of the slot.
struct DisplayReleaseRequest {
    vk::Fence fence;
    DisplayReleaseSlots *slots;
    size_t index;
};

// request to trigger a notification after the previous fences have been waited for
struct NotificationRequest {
    SceGxmNotification notifications[2];
};

struct FrameDoneRequest {
    uint64_t frame_timestamp;
};

struct SyncSignalRequest {
    SceGxmSyncObject *sync;
    uint32_t timestamp;
};
struct ColorSurfaceCacheInfo;

struct PostSurfaceSyncRequest {
    // self-contained: the surface slot may be gone or reused when the wait thread runs it (B165)
    PostSurfaceSync job;
};

using CallbackRequestFunction = std::function<void()>;
struct CallbackRequest {
    // use a pointer so the size is similar to other elements of WaitThreadRequest
    // and not to have to mess with move semantics
    CallbackRequestFunction *callback;
    // when true, the wait thread drains all pending GPU fences before firing the callback
    bool wait_for_gpu = false;
};

// only used with the DoubleBuffer Method
// copy the range [location, location+size] from the GPU buffer to the CPU buffer
struct BufferSyncRequest {
    Address location;
    uint32_t size;
    uint32_t row_stride = 0;
    uint32_t row_bytes = 0;
    uint32_t row_count = 0;
    // the GPU buffer does not have them either: the picture stays in its image until somebody asks for it
    bool left_on_gpu = false;
};

// A parallel thread is handling these request and telling other waiting threads
// when they are done
// only used if memory mapping is enabled
typedef std::variant<
    FenceWaitRequest,
    DisplayReleaseRequest,
    NotificationRequest,
    FrameDoneRequest,
    BufferSyncRequest,
    VisibilityResolveRequest,
    PostSurfaceSyncRequest,
    SyncSignalRequest,
    CallbackRequest>
    WaitThreadRequest;

struct VKContext : public renderer::Context {
    // GXM Context Info
    VKState &state;

    MemState &mem;

    uint64_t frame_timestamp = 1;
    uint64_t scene_timestamp = 1;
    std::vector<vk::CommandBuffer> cmdbuffers_to_submit = {};

    bool scene_wrote_depth = false;
    bool scene_has_drawn = false;
    bool gxmscene_viewport_logged = false;
    float surface_downscale = 1.0f;
    // scenes of a macroblock-sync target: what their draws have written (they may sample it)
    SceneWrites scene_writes;

    uint32_t current_fb_width = 0;
    uint32_t current_fb_height = 0;

    // The commands of the scene after the one that begins it, while it begins (null: unknown)
    Command *scene_ahead_first = nullptr;
    Command *scene_ahead_last = nullptr;
    bool raw_dropped = false; // PipelineDsInfo::raw_dropped of the scene

    vk::ImageView current_color_raw_view = nullptr;
    vkutil::Image *current_color_raw_image = nullptr;
    vkutil::Image *shell_fetch_snapshot = nullptr;

    vkutil::HostRingBuffer vertex_stream_ring_buffer;
    // device address of the vertex stream ring (0 until a stream that the vertex shader pulls is uploaded into it)
    uint64_t vertex_stream_ring_address = 0;
    vkutil::HostRingBuffer index_stream_ring_buffer;
    vkutil::HostRingBuffer vertex_uniform_stream_ring_buffer;
    vkutil::HostRingBuffer fragment_uniform_stream_ring_buffer;
    vkutil::HostRingBuffer vertex_info_uniform_buffer;
    vkutil::HostRingBuffer fragment_info_uniform_buffer;
    std::array<vkutil::HostRingBuffer *, 6> host_ring_buffers() {
        return { &vertex_stream_ring_buffer, &index_stream_ring_buffer, &vertex_uniform_stream_ring_buffer, &fragment_uniform_stream_ring_buffer,
            &vertex_info_uniform_buffer, &fragment_info_uniform_buffer };
    }

    vk::DescriptorImageInfo vertex_textures[SCE_GXM_MAX_TEXTURE_UNITS] = {};
    vk::DescriptorImageInfo fragment_textures[SCE_GXM_MAX_TEXTURE_UNITS] = {};

    bool vertex_uniform_storage_allocated = false;
    bool fragment_uniform_storage_allocated = false;

    vk::Buffer vertex_stream_buffers[SCE_GXM_MAX_VERTEX_STREAMS];
    vk::DeviceSize vertex_stream_offsets[SCE_GXM_MAX_VERTEX_STREAMS] = {};

    shader::RenderVertUniformBlock prev_vert_ublock;
    shader::RenderFragUniformBlock prev_frag_ublock;

    shader::RenderVertUniformBlockExtended curr_vert_ublock;
    shader::RenderFragUniformBlockExtended curr_frag_ublock;

    // The constants of the running draw (shader/draw_constants.h): the buffers whose part is in the info block [vertex, fragment], and the
    // parts the GPU wrote itself: it copies them from the mapping into the block
    std::array<uint32_t, 2> constants_set = {};
    struct GpuConstants {
        bool vertex_shader;
        Address address;
        uint32_t size;
        uint32_t offset; // in the constants
    };
    std::vector<GpuConstants> gpu_constants;
    // guest memory that programs with stores write through their uniform buffers
    GuestSpanSet stored_spans;
    // vertex programs run as compute shaders in this prerender command buffer (scene.cpp compute_vertices): their stores are not visible yet
    bool vertices_computed = false;
    // makes them visible to all that follows and ends the command buffer
    void end_prerender();

    // used to implement the Visibility Buffer
    std::map<Address, VisibilityBuffer> visibility_buffers;
    VisibilityBuffer *current_visibility_buffer = nullptr;
    int visibility_max_used_idx = -1;
    // draws that reached activate_visibility: a draw that did not (it was skipped) reports its entries as visible (scene.cpp draw)
    uint64_t visibility_activations_seen = 0;
    bool is_in_query = false;
    int current_query_idx = -1;
    bool is_query_op_increment = false;
    // back face visibility state (current_query_idx / is_query_op_increment are the front face ones); -1: disabled
    int back_query_idx = -1;
    bool back_query_op_increment = false;
    // the query running right now (face state and slot of the pool of current_visibility_buffer)
    visibility::Face running_query_face;
    int running_query_slot = -1;
    // resolves of the scene segments recorded but not submitted yet
    std::vector<std::shared_ptr<VisibilityResolve>> pending_visibility;
    // no memory mapping, USSE buffer stores (buffer_store_model.h): the uniform blocks uploaded for the draw being recorded, and for the draws of
    // the scene whose shader stores into them: block + the guest bytes at upload time, written back after the scene's fence
    std::vector<buffer_store::Block> draw_store_blocks;
    struct PendingBufferStore {
        buffer_store::Block block;
        std::vector<uint8_t> before;
    };
    std::vector<PendingBufferStore> pending_buffer_stores;
    // collects the blocks of the draw just recorded when its pipeline stores into the guest buffers
    void collect_buffer_stores(MemState &mem);
    // after the scene's fence: writes the bytes the shaders changed back to guest memory
    void apply_buffer_stores(MemState &mem);
    // DoubleBuffer: mirror -> guest forwards of colour transfers recorded since the last submit (pushed behind that submit's fence)
    std::vector<BufferSyncRequest> pending_buffer_syncs;
    // a colour transfer was recorded into the scene stream since the last submit (VKSurfaceCache::submit_recorded_transfers)
    bool transfer_unsubmitted = false;
    // GPU texture decodes recorded into the current prerender command buffer since the last submit
    uint64_t prerender_decode_bytes = 0;
    // Submits the prerender commands recorded so far on their own (no wait) and goes on in a fresh command buffer, so that one submit never
    // carries an unbounded amount of texture decode work (see DecodeCostMeter::budget_bytes: a few ms of measured GPU time)
    void split_prerender();
    // prerender_cmd was submitted: goes on with another command buffer (one is never begun twice in a frame)
    void begin_next_prerender();
    std::optional<BufferSyncRequest> make_buffer_sync_request(const ColorSurfaceCacheInfo &info);
    std::vector<vk::QueryPool> retired_query_pools; // replaced by a bigger pool, destroyed with the context

    // descriptor pool for dynamic uniforms (allocated once for the whole game)
    vk::DescriptorPool global_descriptor_pool;
    // we will use this descriptor set for all the draws
    vk::DescriptorSet global_set;
    // descriptor set when using 0 textures
    vk::DescriptorSet empty_set;

    // descriptor set used to store the mask and the color attachment
    vk::DescriptorSet rendertarget_set;

    uint16_t last_vert_texture_count = ~0;
    vk::DescriptorSet last_vert_texture_descriptor;
    uint16_t last_frag_texture_count = ~0;
    // unit masks the cached sets were written for: units outside the mask hold the default image, so a program with the same
    // count but other used units must not reuse the set
    uint32_t last_vert_textures_used = 0;
    uint32_t last_frag_textures_used = 0;
    vk::DescriptorSet last_frag_texture_descriptor;
    bool bound_descriptors_valid = false;
    BoundSets<vk::DescriptorSet> bound_descriptors;
    uint64_t last_vertex_program_key_hash = 0;
    uint64_t last_fragment_blending_hash = 0;

    VKRenderTarget *render_target = nullptr;
    vk::Viewport viewport;
    vk::Rect2D scissor;
    SceGxmPrimitiveType last_primitive;

    vk::RenderPass current_render_pass;
    // multisampling of the current scene (B140)
    MsaaScene ms_scene;
    vk::RenderPass current_shader_interlock_pass = nullptr;
    vk::Pipeline current_pipeline;
    // second pipeline of a draw split by facing (see dsmodel::FacePlan), null when the draw is a single pass
    vk::Pipeline split_pipeline = nullptr;
    dsmodel::FacePlan face_plan = dsmodel::FacePlan::Front;

    // P5 depth/stencil model, set when the scene begins from the GXM depth/stencil surface
    vk::Format ds_host_format = vk::Format::eUndefined;
    // the guest surface has a depth / stencil aspect and the host format can hold it (otherwise that test is off, like on the Vita)
    bool ds_depth_test = true;
    bool ds_stencil_test = true;
    StencilOnce stencil_once;
    // GXM bias units -> host bias units (depends on the precision of the host depth format)
    float ds_bias_units_scale = 1.0f;
    // front values are mirrored in record.depth_bias_*, which also survives a save state; the back values only live here
    dsmodel::DepthBiasFaces depth_bias;
    // last bias set on the command buffer, dedupes the per-face updates of split draws
    dsmodel::DepthBias applied_bias;
    float applied_bias_scale = 1.0f;
    bool applied_bias_valid = false;

    vk::Framebuffer current_framebuffer;
    vk::Framebuffer current_shader_interlock_framebuffer = nullptr;
    // we need the format or image for some cases
    vkutil::Image *current_color_base_image = nullptr;
    vkutil::Image *current_ds_image = nullptr;
    // the colour attachment is backed by a surface (loaded), not the transient/unbacked one (initial layout Undefined)
    bool current_color_loaded = true;
    // RenderPath::DynamicRendering: what the scene's pass instances begin with (the VkRenderPass objects' loadOp/storeOp/formats)
    struct DynamicPass {
        bool has_raw = false; // second colour attachment (R16G16B16A16_UINT raw bits of an F16 surface)
        bool depth_load = false;
        bool stencil_load = false;
        bool guest_store = false; // the game asked for the depth to be written back (only meaningful with a guest surface behind the depth)
    } dyn_pass, inst_pass;
    // deferred pass recording: draws go into pass_secondary, the instance is begun when it ends
    vk::CommandBuffer primary_cmd{};
    vk::CommandBuffer pass_secondary{};
    // How a pass instance begins. Chosen when it ends; without secondary command buffers (VKState::secondary_passes) already when it begins,
    // with the ops that are right whatever the instance draws.
    struct PassPlan {
        bool store = true;
        bool depth_load = false;
        bool stencil_load = false;
        vkutil::sync::LoadChoice ds_choice = vkutil::sync::LoadChoice::Load;
        vkutil::sync::LoadChoice color_choice = vkutil::sync::LoadChoice::Load;
        vkutil::sync::LoadChoice raw_choice = vkutil::sync::LoadChoice::Load;
        vk::ClearDepthStencilValue ds_clear{};
        vkutil::sync::ClearValue color_cleared{};
        vk::Rect2D covered_area{};
        bool new_ds_value = false; // the load op gives the area another depth/stencil than the one the image is known to be cleared to
    } inst_plan;
    // without secondary command buffers: the finished parts of the scene, in order; render_cmd is the part that is open
    std::vector<vk::CommandBuffer> scene_parts;
    vk::Rect2D pass_area{};
    vk::ClearDepthStencilValue pass_ds_clear{};
    bool interlock_pass_active = false;
    // extended dynamic state (EDS1) last set on the active command buffer
    struct AppliedEdsState {
        bool valid = false;
        vk::CullModeFlags cull_mode{};
        vk::PrimitiveTopology topology = vk::PrimitiveTopology::eTriangleList;
        bool depth_test = false;
        bool depth_write = false;
        vk::CompareOp depth_compare = vk::CompareOp::eAlways;
        bool stencil_test = false;
        GxmStencilStateOp front_stencil{};
        GxmStencilStateOp back_stencil{};
        bool stencil_values_new = false; // a reference or mask was recorded after them (sync_stencil_func)
        uint64_t vids_program_addr = 0;
        uint64_t vids_program_key = 0;
    };
    AppliedEdsState applied_eds;
    dsmodel::PassVariant draw_variant[2] = {};
    // dirty-rect coverage of the running instance: draws recorded so far, and whether a full-area clear came before the first draw (the loaded content is then dead)
    uint32_t instance_draws = 0;
    uint32_t instance_queries = 0;
    bool instance_vertex_textures = false; // a vertex shader of the instance samples a texture
    vkutil::sync::IRect inst_rect{}; // union of scissor x viewport of the draws of the running instance
    vkutil::sync::IRect inst_ds_clear_rect{}; // what clears of depth/stencil recorded in the running instance cover
    bool inst_depth_overwritten = false;
    bool inst_stencil_overwritten = false;
    // restarts of the pass inside the current scene (look-ahead statistics, docs/gpu-sync-tracker.md section 9)
    uint32_t scene_pass_starts = 0;
    bool scene_depth_unbacked = false;
    // sceGxmBeginSceneEx: depth address of the load surface the next scene starts from when its own surface had no cache entry yet
    // (the copy then runs once the scene created it, configure_context_scene). Consumed by the next scene.
    Address pending_ds_load_source = 0;
    // sceGxmBeginSceneEx: the load surface was never written (no cache entry): the next scene starts with initial content
    bool pending_ds_load_none = false;
    // GXM mask bit (features.use_mask_bit): one texel per sample of the framebuffer (RGBA8, >= 0.5 = pass), General layout, bound at
    // set 1 binding 1. Initialised from the depth/stencil surface's background mask once the scene needs it.
    std::unique_ptr<vkutil::Image> mask_image;
    // the scene's mask may reject fragments (background mask clear, or a mask update drew): draws test it
    bool mask_active = false;
    // the mask image holds this scene's mask (cleared to the background value)
    bool mask_initialised = false;
    // background mask of the scene's depth/stencil surface (1 without a surface)
    bool mask_background = true;
    vk::Format current_color_format;
    vk::ImageView current_color_view;
    vk::ImageView current_ds_view;

    bool is_recording = false;
    // no scene is open: what is recorded now (transfers, depth copies) belongs to neither the last scene nor the next one
    bool between_scenes = true;
    // the open recording holds such work: the next scene must not put anything ahead of it
    bool holds_between_scenes_work = false;
    // Submits what was recorded between two scenes, when there is any.
    void submit_between_scenes();
    bool in_renderpass = false;
    bool refresh_pipeline = false;
    bool is_first_scene_draw = false;
    shader::FetchLift fetch_lift = shader::FetchLift::None; // how the current fetching draw is drawn (shader/fetch_lift.h): selects its pipeline variant
    bool prev_draw_fbfetch = false; // the previous draw of this render pass instance read the framebuffer (subpass input)
    // command buffer used to record the current scene
    vk::CommandBuffer render_cmd{};
    // command buffer used for commands that need to be executed before render_cmd (mostly because they can't be done during a render pass)
    vk::CommandBuffer prerender_cmd{};
    // next fence to be used to wait for the current scene
    vk::Fence next_fence{};
    VKRenderTarget *cmd_target = nullptr;

    // used for macroblock sync emulation
    uint16_t last_macroblock_x = ~0;
    uint16_t last_macroblock_y = ~0;
    // the draws of this scene do not keep to one macroblock each: any of them may read what any draw before it wrote
    bool ignore_macroblock = false;

    // used to clamp perform_surface_sync for macrotile targets so that only the rendered macroblocks are written back to guest memory
    int32_t rendered_rect_x0 = INT32_MAX;
    int32_t rendered_rect_y0 = INT32_MAX;
    int32_t rendered_rect_x1 = 0;
    int32_t rendered_rect_y1 = 0;

    // union of scissor x viewport of every draw in the scene (scaled coords): the only region the GPU can have written
    int32_t draw_rect_x0 = INT32_MAX;
    int32_t draw_rect_y0 = INT32_MAX;
    int32_t draw_rect_x1 = 0;
    int32_t draw_rect_y1 = 0;

    // used if necessary to restart easily the render pass
    vk::RenderPassBeginInfo curr_renderpass_info;
    // only useful if shader interlock is enabled, to know if we need to transition
    bool last_draw_was_framebuffer_fetch;

    // only used if memory mapping is enabled
    std::mutex new_frame_mutex;
    std::condition_variable new_frame_condv;
    std::thread gpu_request_wait_thread;
    uint64_t last_frame_waited = 0;

    explicit VKContext(VKState &state, MemState &mem);
    // TODO: properly destroy the context
    ~VKContext() override;

    void start_recording(bool first_in_scene = false);
    void start_render_pass(bool create_descriptor_set = true);
    // RenderPath::DynamicRendering: tracker barriers + vkCmdBeginRendering / vkCmdEndRendering + the barriers the pass dependencies used to be
    void begin_deferred_pass();
    void emit_pass(bool scene_end);
    PassPlan plan_pass(bool scene_end, const vkutil::sync::IRect *written_ds) const;
    void record_pass_begin(vk::CommandBuffer cmd, const PassPlan &plan, bool secondary);
    void record_pass_end(vk::CommandBuffer cmd);
    vk::CommandBuffer next_pass_buffer();
    // scene_end: this is the last pass instance of the scene (sceGxmEndScene), not a restart
    void stop_render_pass(bool scene_end = false);
    // drops a recording that has no scene content (live resolution change)
    void abandon_empty_recording();
    void stop_recording(const SceGxmNotification &notif1, const SceGxmNotification &notif2, bool submit = true, bool scene_end = false);
    // Drop an open recording that has no recorded work (an empty scene-segment checkpoint) without
    // submitting it, so the scene can be re-entered with another framebuffer.

    // ---- a scene of a macroblock-sync target may sample the surface it renders to (scene_writes.h) ----
    // finds the macroblock the next draw belongs to (its scissor is the one of that draw)
    void enter_macroblock();
    uint32_t current_macroblock() const;
    // a draw of the open pass that can write `area`
    void note_macroblock_draw(const vkutil::sync::IRect &area);
    // everything drawn so far is behind the commands recorded from now on, those ahead of the scene (prerender_cmd) as well
    void finish_drawn_macroblocks();

private:
    void wait_thread_function(const MemState &mem);
    void wait_thread_body(const MemState &mem);
};

struct VKRenderTarget : public renderer::RenderTarget {
    vk::Device device;
    uint16_t width;
    uint16_t height;
    uint16_t base_width;
    uint16_t base_height;
    vkutil::Image color;
    vkutil::Image depthstencil;

    // guest-space description, kept so the images can be rebuilt when the resolution multiplier changes
    uint16_t guest_width = 0;
    uint16_t guest_height = 0;
    uint16_t macroblocks_x = 0;
    uint16_t macroblocks_y = 0;

    // Replacement images for another resolution multiplier, allocated before anything live is touched.
    struct ResizedImages {
        vkutil::Image color;
        vkutil::Image depthstencil;
        uint16_t width = 0;
        uint16_t height = 0;
    };
    // Throws on allocation failure; the live images stay untouched.
    void prepare_resize(VKState &state, float multiplier, ResizedImages &out) const;
    // The GPU must be idle and every framebuffer that used the old images destroyed.
    void commit_resize(float multiplier, ResizedImages &&images);
    // The GPU must be idle. Blit-scales the current colour and depth/stencil contents into `images` (nearest filter,
    // skipped for a format that cannot be blitted) so a scene continues on the pixels it already had.
    void scale_contents_into(VKState &state, ResizedImages &images);

    // sync objects
    std::vector<vk::Fence> fences;
    // the current fence we're at
    int fence_idx = 0;

    // the scenes of one frame that there are fences for, and those of the frame there have been
    std::array<std::size_t, MAX_FRAMES_RENDERING> planned_scenes{};
    FrameCommandBufferCursor<MAX_FRAMES_RENDERING> scene_counter;

    VKRenderTarget(VKState &state, const SceGxmRenderTargetParams &params);
    ~VKRenderTarget() override;
};

struct VKFragmentProgram : public renderer::FragmentProgram {
    vk::PipelineColorBlendAttachmentState blending;
    uint64_t blending_hash;
    // PipelineCache::adds_to_colour: 0 = not looked at yet, 1 = no, 2 = yes
    uint8_t adds_to_colour = 0;
};
} // namespace renderer::vulkan
