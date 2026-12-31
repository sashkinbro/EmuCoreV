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

#include <algorithm>
#include <gxm/types.h>
#include <mem/ptr.h>
#include <renderer/mip_downscales.h>
#include <renderer/repeated_copy.h>
#include <renderer/transfer_model.h>
#include <renderer/gxm_types.h>
#include <renderer/vulkan/parked_images.h>
#include <renderer/vulkan/surface_policy.h>
#include <renderer/vulkan/swizzled_part.h>
#include <renderer/vulkan/unread_pictures.h>
#include <renderer/vulkan/word_split.h>
#include <util/containers.h>
#include <vkutil/objects.h>

#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>

struct SwsContext;

namespace renderer::vulkan {

struct VKContext;
struct VKRenderTarget;
struct VKState;
struct Viewport;
using CallbackRequestFunction = std::function<void()>;

enum struct SurfaceTiling {
    Linear,
    Swizzled,
    Tiled
};


struct SurfaceCacheInfo {
    vkutil::Image texture;
    SurfaceTiling tiling;
    // for d32s8 surfaces, this is the size of the depth part
    uint32_t total_bytes;
};

struct Framebuffer {
    // standard framebuffer, used most of the time
    vk::Framebuffer standard;
    // framebuffer used with shader interlock
    vk::Framebuffer shader_interlock;
    // base color image used by the framebuffer
    vkutil::Image *base_image;
    // framebuffer dimensions — the render area must never exceed them
    uint32_t width;
    uint32_t height;
    vkutil::Image *raw_image = nullptr;
    std::shared_ptr<vkutil::Image> shell_fetch_snapshot;
    // depth-stencil image used by the framebuffer (tracked by the sync tracker around render passes)
    vkutil::Image *ds_image = nullptr;
};

struct CastedTexture {
    vkutil::Image texture;
    // only used if an image to image copy is not possible (cropped/partial reads)
    vkutil::Buffer transition_buffer;
    // storage view of the texture, used as the compute de-interleave output when the texture's format (and every view of it)
    // supports storage (reinterpret_direct); otherwise the de-interleave writes reinterpret_scratch (R32_UINT) and copies it over
    vk::ImageView reinterpret_view = nullptr;
    vkutil::Image reinterpret_scratch;
    bool reinterpret_direct = false;
    // view with the opposite gamma to the image's format (UNORM base <-> sRGB view)
    vk::ImageView alt_gamma_view = nullptr;
    uint64_t scene_timestamp = 0;
    // The picture of the surface it holds a copy of (vkutil::sync::State::content_id, 0: not known) but for what passes have drawn since:
    // only that has to be copied again. source_raw: it was taken from the raw image of the surface.
    uint64_t source_id = 0;
    bool source_raw = false;
    vkutil::sync::IRect source_dirty{};
    // The draws of the scene `scene_timestamp` the copy is behind (SceneWrites::mark), when it is a copy of the surface that scene renders to
    size_t scene_point = 0;
    vk::ComponentMapping requested_swizzle{};
    uint32_t source_offset = 0;
    uint32_t cropped_x = 0;
    uint32_t cropped_y = 0;
    uint32_t cropped_width = 0;
    uint32_t cropped_height = 0;
    SceGxmColorBaseFormat format;
    // levels of the texture: the first is the surface's picture, the others are halved from it as the game did in its memory
    uint32_t mip_levels = 1;
    // squares of a swizzled surface, with the levels the game has drawn itself (retrieve_swizzled_part): source_offset counts points
    bool swizzled_part = false;
};

// written by the memory-trap callback (fault thread), read by the render thread
struct GuestTrapState {
    std::atomic<bool> fired{ false };
    // a write fault whose address lies inside the surface bytes
    std::atomic<bool> write_inside{ false };
    // the surface has an arm-time hash and is not kept in sync by the GPU: bytes, not the fault, decide
    std::atomic<bool> verify_by_hash{ false };
    // a write fault raised by the emulator's own surface write-back (not a guest write)
    std::atomic<bool> emulator_wrote{ false };
    // a read fault fired while the surface had read-trapping armed
    std::atomic<bool> read_fired{ false };
};

// a new frame waits until the GPU has finished the one this many before it
constexpr int MAX_FRAMES_RENDERING = 3;
constexpr uint32_t REINTERPRET_SETS_PER_FRAME = 64; // pictures of 32 bits written out of surfaces of 64 (word_split.h)

// One staging buffer per frame in flight: the GPU may still read the one of the frame before.
struct SurfaceUploadStaging {
    struct Slot {
        std::unique_ptr<vkutil::Buffer> buffer;
        uint64_t frame = ~0ull; // the frame it was filled in
    };
    std::array<Slot, MAX_FRAMES_RENDERING> slots;
};

struct ColorSurfaceCacheInfo : public SurfaceCacheInfo {
    uint16_t width;
    uint16_t height;
    uint16_t original_width;
    uint16_t original_height;
    uint32_t stride_bytes;
    uint64_t last_frame_rendered;
    uint64_t last_scene_rendered = 0;
    // scene_timestamp of the last scene that wrote this surface on the GPU (draws or a GPU transfer); ~0 = unknown (not written since it was created or restored)
    uint64_t last_write_scene = ~0ull;
    // VKSurfaceCache::op_seq when a scene (or a GPU transfer) last wrote this surface: orders it against the CPU transfers queued behind it
    uint64_t last_render_seq = 0;
    // last frame/scene that rendered into OR sampled this surface (eviction must not take a surface
    // the scene being recorded still uses)
    uint64_t last_used_frame = 0;
    uint64_t last_used_scene = 0;
    uint16_t rendered_w = 0;
    uint16_t rendered_h = 0;
    int32_t written_x0 = INT32_MAX;
    int32_t written_y0 = INT32_MAX;
    int32_t written_x1 = 0;
    int32_t written_y1 = 0;
    int32_t scene_x0 = 0;
    int32_t scene_y0 = 0;
    int32_t scene_x1 = 0;
    int32_t scene_y1 = 0;
    int32_t post_sync_x0 = 0;
    int32_t post_sync_y0 = 0;
    uint32_t post_sync_width = 0;
    uint32_t post_sync_height = 0;
    bool partial_write_back = false;

    SceGxmColorBaseFormat format;
    vk::ComponentMapping swizzle;

    Ptr<void> data;
    std::vector<CastedTexture> casted_textures;
    // use a unique_ptr for the following objects as they may not be used

    // The same image seen in another format or with its components in another order: one view for each such use, a scene that draws
    // with the other gamma, a texture and the screen each need their own.
    struct View {
        vk::Format format;
        vk::ComponentMapping mapping;
        vk::ImageView view;
    };
    std::vector<View> other_views;
    bool has_view(const vk::ImageView view) const {
        return view == texture.view || std::ranges::any_of(other_views, [&](const View &other) { return other.view == view; });
    }

    // R32G32_UINT view of this surface, used as the raw-word input to the
    // typeless reinterpret compute pass. Only created if that path is taken.
    vk::ImageView reinterpret_store_view = nullptr;

    // only used when upscaling is enabled, to downscale the image first
    std::unique_ptr<vkutil::Image> blit_image;

    // parallel R16G16B16A16Uint image written by fragment shaders alongside the float image
    std::unique_ptr<vkutil::Image> raw_image;
    // whether any blending draw rendered into this surface
    bool content_is_blended = false;
    // which image the cached reinterpret_store_view was created on (it must follow the choice)
    bool reinterpret_view_is_raw = false;
    // the game has bound a cast view byte-addressed at a non-zero word of this store
    bool has_phase_view = false;

    // only used for 3-component rgb textures which can't be copied directly
    std::shared_ptr<vkutil::Buffer> copy_buffer;

    // staging buffers used to load guest memory content into the surface image
    SurfaceUploadStaging upload_staging;

    // Levels: the game makes the levels of a texture in the memory of this swizzled surface. It is declared far larger than what it holds, other
    // data lies behind that. total_bytes ends where its levels end.
    SwizzledUse swizzled_use = SwizzledUse::Unknown;
    bool holds_levels() const { return swizzled_use == SwizzledUse::Levels; }

    // a surface sync has written every byte of the surface to the mapped buffer (render thread only)
    bool mirror_complete = false;

    // pointer shared with the memory trap indicating if this surface sync is needed
    std::shared_ptr<bool> need_surface_sync;

    // do we need some CPU convert/unswizzling part for surface sync
    bool need_post_surface_sync = false;

    // repack-format surfaces (CPU-converted writeback) sync at most once per throttle window
    std::chrono::steady_clock::time_point last_repack_sync_time{};
    // it was rendered within that window: the guest does not have these pixels yet
    bool repack_sync_owed = false;

    // only for double buffer, do we need to sync the two views?
    bool need_buffer_sync = false;
    // the post step makes the guest's bytes out of the mapped buffer itself (its components are in another order there)
    bool post_sync_from_mirror = false;
    // the post step puts the pixels in the order of a swizzled or tiled surface (VKSurfaceCache::ordered_on_request)
    bool post_sync_ordered = false;

    // the surface is synced only for GPU raw buffer reads: keep the data in the mapped
    // GPU buffer but skip the write-back to guest RAM (a CPU-side write-back would trip the
    // surface's own dirty trap and force a full re-upload of the surface every frame)
    bool gpu_read_sync_only = false;
    // The newest picture is only in the image: neither the mapped buffer nor the guest has it (VKSurfaceCache::bring_back)
    bool left_on_gpu = false;
    // the frame this surface was made in
    uint64_t first_frame = 0;
    std::shared_ptr<bool> dirty = std::make_shared<bool>(false);

    // CPU-write tracking state shared with the memory trap callback (see GuestTrapState / B131)
    std::shared_ptr<GuestTrapState> guest_trap;
    // XXH3 of the surface's guest bytes taken when the trap was armed (0 and invalid above the size limit)
    uint64_t guest_hash = 0;
    bool guest_hash_valid = false;

    ColorSurfaceCacheInfo() = default;
    ~ColorSurfaceCacheInfo() = default;
};

// One queued write-back of a colour surface into guest memory (PostSurfaceSyncRequest, B165).
// It is captured on the render thread when the request is queued and the wait thread only reads this copy:
// the surface slot can be evicted, destroyed or reused for another surface before the wait thread gets to
// the request, so the request must never look at the slot again. `readback` is the mapped readback buffer
// the GPU copy wrote (copy-buffer formats only). The request holds that buffer, and so does whatever waits for
// the guest to look at the bytes (GuestForward), long after the surface may be gone.
struct PostSurfaceSync {
    Address address = 0;
    uint32_t total_bytes = 0;
    SceGxmColorBaseFormat format = SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8;
    vk::Format host_format = vk::Format::eUndefined;
    vk::ComponentSwizzle swizzle_r = vk::ComponentSwizzle::eIdentity;
    uint32_t stride_bytes = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    bool from_mirror = false; // ColorSurfaceCacheInfo::post_sync_from_mirror
    SurfaceTiling tiling = SurfaceTiling::Linear; // the order the bytes are to be put in
    // written rectangle
    int32_t rect_x0 = 0;
    int32_t rect_y0 = 0;
    uint32_t rect_width = 0;
    uint32_t rect_height = 0;
    const void *readback = nullptr;
    std::shared_ptr<vkutil::Buffer> readback_buffer;
    vma::Allocation readback_allocation = nullptr;
    vk::DeviceSize readback_size = 0;
    bool readback_needs_invalidate = false;
    bool readback_uncached = false;
};

inline PostSurfaceSync make_post_surface_sync(const ColorSurfaceCacheInfo &surface) {
    PostSurfaceSync job;
    job.address = surface.data.address();
    job.total_bytes = surface.total_bytes;
    job.format = surface.format;
    job.host_format = surface.texture.format;
    job.swizzle_r = surface.swizzle.r;
    job.stride_bytes = surface.stride_bytes;
    job.width = surface.original_width;
    job.height = surface.original_height;
    job.rect_x0 = surface.post_sync_x0;
    job.rect_y0 = surface.post_sync_y0;
    job.rect_width = surface.post_sync_width;
    job.rect_height = surface.post_sync_height;
    job.from_mirror = surface.post_sync_from_mirror;
    job.tiling = surface.post_sync_ordered ? surface.tiling : SurfaceTiling::Linear;
    if (surface.copy_buffer) {
        job.readback = surface.copy_buffer->mapped_data;
        job.readback_buffer = surface.copy_buffer;
        job.readback_allocation = surface.copy_buffer->allocation;
        job.readback_size = surface.copy_buffer->size;
        job.readback_needs_invalidate = !surface.copy_buffer->is_coherent;
        job.readback_uncached = !surface.copy_buffer->is_cached;
    }
    return job;
}

// set while the emulator itself writes surface data back to guest memory, so the
// surface write traps can tell emulator write-backs apart from genuine guest writes
extern thread_local bool surface_sync_internal_write;
// this thread is one of those that bring a picture from the GPU into memory: it can never wait for one
extern thread_local bool brings_pictures;

struct DepthSurfaceView {
    vkutil::Image depth_view;
    // only contains an image view with the stencil aspect
    vkutil::Image stencil_view;
    // used so that we copy the depth stencil at most once per scene
    uint64_t scene_timestamp;
    uint32_t delta_col;
    uint32_t delta_row;
};

struct DepthStencilSurfaceCacheInfo : public SurfaceCacheInfo {
    SceGxmDepthStencilSurface surface;
    // dimensions of the depth buffer in memory
    int32_t memory_width;
    int32_t memory_height;
    // stride in samples
    uint32_t stride_samples;
    SceGxmMultisampleMode multisample_mode;
    uint64_t last_used_frame = 0;
    uint64_t last_used_scene = 0;

    bool depth_content_stored = true;
    Address last_scene_color_addr = 0;

    // used when reading from this depth stencil in a shader with texture viewport enabled
    vk::ImageView depth_view = nullptr;
    vk::ImageView stencil_view = nullptr;

    // used when texture viewport is not enabled
    std::vector<DepthSurfaceView> read_surfaces;

    // Resampled view of this surface for a pass that rasterises at a lower rate than the pass which filled it
    std::unique_ptr<vkutil::Image> sample_rate_copy;
};

// result when looking in the surface cache for a texture
struct TextureLookupResult {
    vk::ImageView view;
    vkutil::ImageLayout layout;
    vk::Format format;
    bool is_typeless_cast = false;
    bool cast_phase_hi = false;
    bool is_raw_bits = false;
};

// result when trying to retrieve a surface from the surface cache
struct SurfaceRetrieveResult {
    vk::ImageView view;
    vkutil::Image *base_image;
    vkutil::Image *raw_image = nullptr;
};

class VKSurfaceCache {
private:
    friend struct SurfaceCacheSnapshotAccess;
    friend struct SurfaceCacheLifecycleTestAccess;

    VKState &state;

    // slot count of the colour and the depth queue; the memory they may hold is bounded by the byte budget
    static constexpr uint32_t max_surfaces_allowed = surface_policy::max_cache_slots;

    // memory budget of the colour surfaces (bytes), derived from the device-local heap on first use
    uint64_t surface_budget = 0;
    // ranges whose surface was retired with a write-back: new surfaces there start from guest memory
    std::vector<surface_policy::PreservedRange> preserved_ranges;
    // every surface has been written back and the images are about to go (flush_all_surfaces): the new ones start from guest memory
    bool all_written_back = false;
    // pictures that were left on the GPU and are on their way with the write-back of their scene: told behind it (tell_arrived)
    std::vector<Address> arriving;
    // set while a surface is written back for eviction: the sync must cover the surface's own written
    // region, not the rect of the scene that happens to be recording
    // the write-back that runs now takes the whole surface, not only what the current scene drew, and is never put off
    bool sync_whole_surface = false;
    bool any_sync_owed = false;

    std::map<Address, ColorSurfaceCacheInfo *> color_address_lookup;

    std::map<Address, DepthStencilSurfaceCacheInfo *> depth_address_lookup;
    std::map<Address, DepthStencilSurfaceCacheInfo *> stencil_address_lookup;

    // structure allowing to set the lru surface with a good complexity
    lru::Queue<ColorSurfaceCacheInfo> color_surface_queue;
    lru::Queue<DepthStencilSurfaceCacheInfo> ds_surface_queue;

    std::map<std::pair<vk::ImageView, vk::ImageView>, Framebuffer> framebuffer_array;

    // used with check_for_surface
    // contains the addresses of the surfaces that are the target
    // of a transfer operation from a surface in the GPU in the current frame
    // use a vector instead of a set because expect it to be always quite small
    std::vector<Address> cpu_surfaces_changed;

    // [first, end) written by a CPU transfer that check_for_surface queued behind its source's write-back and the wait thread has not
    // run yet (the wait thread removes the range when the transfer is done); read by the render thread's texture binding
    std::mutex pending_transfer_mutex;
    surface_policy::PendingTransferWrites pending_transfer_writes;
    // deferred transfers not yet run by the wait thread (0: the texture binding skips the mutex)
    std::atomic<uint32_t> pending_transfer_count{ 0 };
    // the queued CPU transfers by order: pending_transfers (under pending_transfer_mutex) holds each one's range and the op_seq it was queued at
    struct PendingTransfer {
        uint64_t id;
        Address first;
        Address end;
        uint64_t seq;
    };
    std::vector<PendingTransfer> pending_transfers;
    uint64_t op_seq = 0; // render thread: ++ per surface render use and per queued CPU transfer
    uint64_t next_pending_transfer_id = 0;

    // The pixels a deferred RGBA8 transfer copied out of a GPU colour surface, kept as an image of their own (blit recorded in the
    // transfer's place in the command stream). A texture bound from exactly those bytes while the CPU copy is still queued samples
    // this image instead of waiting for the GPU and the wait thread (render thread only).
    struct TransferSnapshot {
        Address first = 0; // first pixel of the destination image
        Address end = 0; // one past its last byte
        uint32_t stride_bytes = 0;
        vk::ComponentMapping color_swizzle; // of the source surface the pixels were copied from
        SceGxmColorBaseFormat color_format = SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8;
        // views of the image by component mapping: the first is the image's own
        std::vector<std::pair<vk::ComponentMapping, vk::ImageView>> views;
        uint32_t width = 0; // guest pixels
        uint32_t height = 0;
        vkutil::Image image;
    };
    std::vector<TransferSnapshot> transfer_snapshots;

    // Images of one texel, what fills are blitted from: a game uses the same few colours again and again
    struct FillTexel {
        vk::Format format = vk::Format::eUndefined;
        std::array<float, 4> color{};
        vkutil::Image image;
    };
    static constexpr size_t max_fill_texels = 8;
    std::vector<std::unique_ptr<FillTexel>> fill_texels; // the one used last comes last
    vkutil::Image &fill_texel(vk::CommandBuffer cmd, vk::Format format, const std::array<float, 4> &color);
    // Ends the open render pass and gives the command buffer for a transfer between scenes; null: there is none
    vk::CommandBuffer transfer_commands(VKContext &context);
    std::array<vk::Offset3D, 2> scaled_rect(const ColorSurfaceCacheInfo &surface, const transfer::PixelRect &rect) const;
    // The GPU has got commands that change this part of the surface: with `write_back` guest memory gets it like at the end of a scene
    void note_transfer_write(ColorSurfaceCacheInfo &surface, const transfer::PixelRect &rect, bool write_back);
    MipDownscales mip_downscales;
    // drops (to the destroy queue) the snapshots whose CPU copy has run
    void sweep_transfer_snapshots();
    void retire_transfer_snapshot(TransferSnapshot &snapshot);

    // The image of a surface that another one at the same address replaced. A game that draws two pictures of different formats in one
    // buffer in every frame gets the same two images again and again instead of new memory, views and framebuffers per frame.
    struct ParkedSurface {
        vkutil::Image texture;
        std::unique_ptr<vkutil::Image> raw_image; // framebuffers of the texture hold its view as well: they go when it changes
        std::unique_ptr<vkutil::Image> blit_image;
        SurfaceUploadStaging upload_staging;
        // The scene and the frame it was parked in. The new content is recorded in a prerender command buffer, which runs ahead of the
        // draws of its own scene: only a later scene may take the image.
        uint64_t scene = 0;
        uint64_t frame = 0;
    };
    static constexpr size_t max_parked_surfaces = 4;
    static constexpr uint64_t parked_surface_lifetime_frames = 8;
    std::vector<ParkedSurface> parked_surfaces;
    ParkedImages<vkutil::Image> parked_depths;
    void retire_parked_depth(vkutil::Image &image);
#if ECV_ORACLE
public:
    // bytes of new surfaces that came out of the mapped buffer (GPU) and out of guest memory (CPU)
    uint64_t content_from_gpu = 0, content_from_cpu = 0;

private:
#endif

    VKRenderTarget *target = nullptr;
    ColorSurfaceCacheInfo *last_written_surface = nullptr;

    DepthStencilSurfaceCacheInfo *pending_ds_scene = nullptr;
    bool pending_ds_scene_stores = false;

    struct PendingCast {
        vk::ImageView view;
        vk::ImageView alt_view;
        ColorSurfaceCacheInfo *info;
        std::function<void(vk::CommandBuffer, bool in_order)> record; // in_order: behind everything recorded before (not ahead of the scene)
        vkutil::sync::IRect read; // the part of the surface it copies
        size_t casted_index;
    };
    std::vector<PendingCast> pending_casts;

    void record_pending_cast(PendingCast &cast, VKContext &context);

    // destroy all framebuffers using view as their color or depth-stencil
    void destroy_framebuffers(vk::ImageView view);

    // The live surface that begins at or covers the address of `color`, and whether a scene goes on drawing into it
    struct FramebufferSurface {
        std::map<Address, ColorSurfaceCacheInfo *>::iterator it;
        bool overlaps = false;
        bool reused = false;
    };
    FramebufferSurface find_framebuffer_surface(const SceGxmColorSurface &color);
    bool raw_copy_chosen = true; // choose_raw_copy()
    void drop_raw_image(ColorSurfaceCacheInfo &info);
    void copy_into_raw_image(ColorSurfaceCacheInfo &info, vk::CommandBuffer cmd);

    // Copies points between pictures whose points have the same size, whatever their formats: every bit stays. `to` is in the layout for that.
    // Where the driver needs a buffer for it, `kept` is that buffer, made here and kept by the caller; without it one is made for this copy.
    void copy_bits(vk::CommandBuffer cmd, const vkutil::Image &from, vk::ImageLayout from_layout, const vkutil::Image &to, std::span<const vk::ImageCopy> copies, vkutil::Buffer *kept = nullptr);

    // The picture of a swizzled surface that a larger or smaller one at the same place takes over (swizzled_part.h)
    struct TakenOver {
        vk::Image image = nullptr;
        PictureSize size;
    };
    void take_over_swizzled(ColorSurfaceCacheInfo &info, const TakenOver &old, vk::CommandBuffer cmd);
    std::vector<vk::ImageCopy> swizzled_copies(const SwizzledPart &part, bool from_whole, uint32_t level) const;
    // a texture that is a part of a swizzled surface, with the levels the game has drawn there
    std::optional<TextureLookupResult> retrieve_swizzled_part(const SceGxmTexture &texture, SceGxmColorBaseFormat base_format);

    // `park`: keep the image for the next surface of its size and format (see ParkedSurface)
    void destroy_surface(ColorSurfaceCacheInfo &info, bool park = false);
    void retire_parked_surface(ParkedSurface &parked);
    // Gives an image of this size and format to `info` when one is parked that the scene being recorded has not used.
    // `raw` gets the raw image if there is to be one: it belongs to the surface only once the content is loaded
    bool take_parked_surface(ColorSurfaceCacheInfo &info, std::unique_ptr<vkutil::Image> &raw, uint32_t width, uint32_t height, vk::Format format, bool with_raw);
    void destroy_surface(DepthStencilSurfaceCacheInfo &info);

    // GPU memory held by a colour surface (image + raw image + blit image estimate)
    uint64_t color_surface_gpu_bytes(const ColorSurfaceCacheInfo &info) const;
    uint64_t ensure_surface_budget();
    // Pick (and empty) the slot for a new colour surface of `incoming_bytes`, evicting with write-back.
    ColorSurfaceCacheInfo &claim_color_slot(MemState &mem, uint64_t incoming_bytes);
    // Pick (and empty) the slot for a new depth surface.
    DepthStencilSurfaceCacheInfo &claim_depth_slot();
    // Write the surface content to guest memory when the GPU image is its only up-to-date copy.
    surface_policy::Writeback write_back_before_destroy(ColorSurfaceCacheInfo &info, MemState &mem);
    // Resolve the CPU-write trap and decide whether the GPU image is the only up-to-date copy (B131 rules).
    surface_policy::Writeback writeback_decision(ColorSurfaceCacheInfo &info, MemState &mem);
    // Copy the surface content to guest memory now (synchronous), including double-buffer mirror rows.
    void write_back_now(ColorSurfaceCacheInfo &info, MemState &mem);
    // B156 save states: write a live surface back when the rules say so, leaving its sync flags and the
    // scene association as they were. Returns true when guest memory now holds the surface content.
    bool write_back_for_snapshot(ColorSurfaceCacheInfo &info, MemState &mem);
    // Write back, destroy (or park) and unlink a colour surface; the slot is left empty. Returns whether the mapped buffer holds every
    // byte of it and the CPU has not written there since.
    bool evict_color_surface(ColorSurfaceCacheInfo &info, MemState &mem, bool park = false);
    // Resolve a fired CPU-write trap (hash check), then arm the trap again.
    void refresh_guest_trap(MemState &mem, ColorSurfaceCacheInfo &info);
    // Arm the memory trap and record the arm-time hash of the guest bytes.
    bool arm_guest_trap(MemState &mem, ColorSurfaceCacheInfo &info);
    // Re-register a restored color surface's guest-memory trap after RAM is restored.
    bool protect_cached_surface(MemState &mem, ColorSurfaceCacheInfo &info);

    // Load a surface's guest-memory content into its Vulkan image, all of it (recorded in prerender_cmd). The GPU copies the first
    // `mirror_rows` rows out of the mapped buffer (surface_policy::rows_in_mirror) and those that nobody has touched since the GPU drew
    // them (GuestForward::untouched); the CPU provides the others.
    bool try_upload_guest_content(ColorSurfaceCacheInfo &info, MemState &mem, uint32_t mirror_rows = 0);
    vkutil::Buffer &surface_upload_buffer(SurfaceUploadStaging &staging, vk::DeviceSize size);

    // compute pipeline that re-groups a typeless byte-reinterpret so the wanted
    // 32-bit half is written coherently at fully upscaled resolution, instead of
    // being interleaved every column (which misaligns the sampling)
    vk::ShaderModule reinterpret_shader = nullptr;
    vk::DescriptorSetLayout reinterpret_desc_layout = nullptr;
    vk::PipelineLayout reinterpret_pipeline_layout = nullptr;
    vk::Pipeline reinterpret_pipeline = nullptr;
    vk::DescriptorPool reinterpret_desc_pool = nullptr;
    std::vector<vk::DescriptorSet> reinterpret_desc_sets;
    uint32_t reinterpret_desc_idx = 0;
    uint64_t reinterpret_frame = ~uint64_t{ 0 };
    uint32_t reinterpret_in_frame = 0;
    // point sampler used to texelFetch the store inside the reinterpret shader
    vk::Sampler reinterpret_sampler = nullptr;

    // lazily build the reinterpret compute pipeline (no-op once built)
    void ensure_reinterpret_pipeline();

    // vkCmdBlitImage where the optimal-tiling format features allow it; otherwise vkCmdCopyImage (same format, unscaled) or
    // blit_draw. src/dst are in src_layout/dst_layout before and after; the caller's barriers target the transfer stage.
    void blit_or_copy(vk::CommandBuffer cmd, vk::Image src, vk::Format src_format, vk::Extent2D src_extent, vk::ImageLayout src_layout,
        vk::Image dst, vk::Format dst_format, vk::ImageLayout dst_layout, const vk::ImageBlit &blit, vk::Filter filter, const char *site);
    // the blit as a draw: samples the source at the blit's sample positions, writes the destination as a colour attachment
    bool blit_draw(vk::CommandBuffer cmd, vk::Image src, vk::Format src_format, vk::Extent2D src_extent, vk::ImageLayout src_layout,
        vk::Image dst, vk::Format dst_format, vk::ImageLayout dst_layout, const vk::ImageBlit &blit, vk::Filter filter, const char *site);
    vk::FormatFeatureFlags optimal_format_features(vk::Format format);
    // usages an image that is a blit source or destination needs for blit_draw (those its format supports)
    vk::ImageUsageFlags blit_draw_usages(vk::Format format);
    std::unordered_map<VkFormat, vk::FormatFeatureFlags> format_features_cache;
    struct BlitDrawPipeline {
        vk::RenderPass render_pass;
        vk::Pipeline pipeline;
    };
    // key: destination format << 2 | shader variant (0 float, 1 uint, 2 sint)
    std::unordered_map<uint64_t, BlitDrawPipeline> blit_draw_pipelines;
    vk::ShaderModule blit_draw_vert = nullptr;
    std::array<vk::ShaderModule, 3> blit_draw_frag{};
    vk::DescriptorSetLayout blit_draw_desc_layout = nullptr;
    vk::PipelineLayout blit_draw_pipeline_layout = nullptr;
    // [0] nearest, [1] linear
    std::array<vk::Sampler, 2> blit_draw_samplers{};

    // record and submit a one-off command buffer that copies the surface image into the
    // mapped memory buffer at its guest address (shared by check_for_surface and
    // sync_surface_for_gpu_read). If mem is non-null, the whole sync (fence wait, guest RAM
    // write-back, post sync) completes synchronously before returning, and only
    // [sync_addr, sync_addr + sync_size) is written to guest RAM: a surface's address range
    // can be a memory pool that also holds CPU-written data (e.g. transfer destinations),
    // which a full-range write-back would clobber with stale image content.
    void submit_immediate_surface_sync(ColorSurfaceCacheInfo &surface, MemState *mem, Address sync_addr = 0, uint32_t sync_size = 0);
    void submit_after_pending(VKContext &context, vk::CommandBuffer surface_cmd, vk::Fence fence);

    UnreadPictures unread_pictures;
    struct LeftRange {
        Address begin;
        uint64_t end;
    };
    std::vector<LeftRange> left_ranges;
    std::mutex asked_mutex;
    std::vector<Address> asked;
    std::atomic<bool> any_asked{ false };
    // the scene that has just ended need not be copied
    bool leave_on_gpu(ColorSurfaceCacheInfo &info);
    // A swizzled or tiled picture is written to memory only where somebody reads it (renderer/pixel_order.h)
    bool ordered_on_request(const ColorSurfaceCacheInfo &info) const;
    // New pictures come over them, nobody has read them: they are not fetched any more
    void forget_ordered(const DrawnPicture &newer);
    static DrawnPicture drawn_picture(const ColorSurfaceCacheInfo &info) {
        return { info.data.address(), info.data.address() + static_cast<uint64_t>(info.total_bytes), info.last_render_seq, info.tiling == SurfaceTiling::Linear };
    }
    void bring_back_left(Address begin, uint64_t end, bool wait);
    void bring_back(ColorSurfaceCacheInfo &info);
    void end_open_segment(VKContext &context);

public:
    // destroys every cached surface/framebuffer and clears the host-side tables
    void reset();

    // Once the write-backs recorded so far are in the request queue: nobody has to wait for these pictures any more
    void tell_arrived();

    // Pictures nobody reads stay in their images (unread_pictures.h). Before anybody uses guest memory or the mapped buffer in [begin, end),
    // they have to be there. With `wait` the CPU can read them when this returns; without, only what the GPU does from now on.
    void bring_back(const Address begin, const uint64_t end, const bool wait) {
        for (const LeftRange &left : left_ranges) {
            if (left.begin < end && begin < left.end) {
                bring_back_left(begin, end, wait);
                return;
            }
        }
    }
    bool anything_left() const { return !left_ranges.empty(); }
    // from any thread; the render thread brings them with its next command
    void ask_for(const std::vector<Address> &pictures);
    void fetch_asked_pictures();

    // write back every cached surface's GPU content into guest RAM (save states)
    void flush_all_surfaces(MemState &mem);

    // fold the scene's drawn rect into the current colour surface's written region
    void note_scene_draw_rect(int32_t x0, int32_t y0, int32_t x1, int32_t y1);

    // when creating a mutable image, can we pass as an argument
    // the possible format used for an image view to improve performance ?
    bool support_image_format_specifier = false;

    // can we protect mapped memory ?
    // On Windows this causes no issue, but according to my test
    // It only works with Nvidia drivers on Linux...
    bool can_mprotect_mapped_memory = true;

    explicit VKSurfaceCache(VKState &state);
    void cleanup();

    SurfaceRetrieveResult retrieve_color_surface_for_framebuffer(MemState &mem, SceGxmColorSurface *color);
    // Decides for the scene that begins whether this F16F16F16F16 surface is drawn as whole numbers as well (raw_copy_policy.h).
    // The next retrieve_color_surface_for_framebuffer() follows it.
    bool choose_raw_copy(const SceGxmColorSurface &color, bool blends_ahead);
    // a live colour surface kept in sync with guest memory overlaps [begin, end): the GPU side writes those bytes
    bool gpu_writes_guest_range(Address begin, Address end) const;
    std::optional<TextureLookupResult> retrieve_color_surface_as_texture(const SceGxmTexture &texture, const SceGxmColorBaseFormat base_format);

    SurfaceRetrieveResult retrieve_depth_stencil_for_framebuffer(SceGxmDepthStencilSurface *depth_stencil, const uint32_t width, const uint32_t height);

    // B140 (MSAA, src/vulkan/msaa.cpp): read-only lookup of the cached entry of a depth/stencil surface; would_remake tells
    // whether retrieve_depth_stencil_for_framebuffer would throw the cached image away for this size
    DepthStencilSurfaceCacheInfo *find_depth_stencil_entry(const SceGxmDepthStencilSurface &depth_stencil, uint32_t width, uint32_t height, bool &would_remake) const;
    // B140: the next retrieve_depth_stencil_for_framebuffer must not build the sample rate copy (the scene is multisampled)
    bool msaa_skip_ds_resample = false;

    bool begin_ds_scene_depth_check(const SceGxmDepthStencilSurface &depth_stencil, bool this_scene_stores, Address scene_color_addr);
    void resolve_ds_scene_end(bool scene_wrote_depth);

    void observe_sampled_color(vkutil::Image &image);
    void observe_sampled_depth(vkutil::Image &image);
    // sync state of the guest memory mirror buffers the surface write-back copies into (keyed by VkBuffer)
    std::unordered_map<uint64_t, vkutil::sync::State> mirror_buffer_sync;
    bool try_transfer_depth_gpu(Address src_address, Address dst_address, uint32_t width, uint32_t height);
    // a depth surface with this depth address has a cache entry (its content lives on the GPU; without one it was never written)
    bool has_depth_surface(Address depth_address) const {
        return depth_address_lookup.contains(depth_address);
    }

    // sceGxmTransferCopy / Downscale between cached colour surfaces as image blits (P12). Returns false when
    // the transfer is not exactly expressible (the caller then runs the exact CPU transfer).
    enum class ColorTransferKind { Copy, Downscale };
    bool try_transfer_color_gpu(MemState &mem, ColorTransferKind kind, const SceGxmTransferImage &src, const SceGxmTransferImage &dst, SceGxmTransferType src_type, SceGxmTransferType dst_type);
    // sceGxmTransferFill of a part of a cached colour surface, under the same condition. The guest's bytes are made when it looks at them.
    bool try_fill_gpu(MemState &mem, const SceGxmTransferImage &dst, uint32_t fill_color);
    // Records the pixel snapshot of a plain RGBA8 linear copy whose source is a cached GPU colour surface (call before check_for_surface
    // queues the CPU copy). False: nothing recorded (the texture binding then waits for the CPU copy as before).
    bool record_transfer_snapshot(MemState &mem, const SceGxmTransferImage &src, const SceGxmTransferImage &dst, SceGxmTransferType src_type, SceGxmTransferType dst_type);
    // check_for_surface did not defer the copy: the snapshot just recorded is not needed
    void discard_last_transfer_snapshot();
    // guest bytes [first, end) are about to change by other means: snapshots overlapping them (stride_bytes != 0: only that row stride) are stale
    void drop_transfer_snapshots(Address first, Address end, uint32_t stride_bytes = 0);
    // A queued RGBA8 downscale made a mip level (addresses of the first pixels): a texture whose first level is a cached surface samples it
    void note_mip_downscale(const MipDownscales::Level &level) { mip_downscales.note(level); }
    // Counts everything that can make a texture come from another surface, or from none (texture_answers.h)
    uint64_t changes = 0;
    bool has_transfer_snapshots() const { return !transfer_snapshots.empty(); }
    // the snapshot a texture binds from exactly (address, size, row stride), while its CPU copy is still queued
    std::optional<TextureLookupResult> retrieve_transfer_snapshot(const SceGxmTexture &texture);
    // A transfer's notification / sync object signal means "the transfer is done" (guest memory holds its result). Colour transfers
    // recorded on the GPU since the last submit are submitted now and their guest write-backs queued behind that submission, so that
    // a completion queued on the wait thread after this call fires only once they are in guest memory.
    void submit_recorded_transfers(VKContext &context);

    // a pass has drawn into the surface of the running scene, only inside `written`; the ids are those of its images before the pass
    void note_pass_write(const vkutil::Image &color, uint64_t color_before, const vkutil::Image *raw, uint64_t raw_before, const vkutil::sync::IRect &written);
    void perform_pending_casts(VKContext &context, uint16_t vert_texture_count, uint16_t frag_texture_count);
    void flush_all_pending_casts();

    void mark_current_surface_blended() {
        if (last_written_surface)
            last_written_surface->content_is_blended = true;
    }

    bool current_surface_raw_is_valid() const {
        return last_written_surface && last_written_surface->raw_image && !last_written_surface->content_is_blended;
    }

    std::optional<TextureLookupResult> retrieve_depth_stencil_as_texture(const SceGxmTexture &texture);

    Framebuffer &retrieve_framebuffer_handle(MemState &mem, SceGxmColorSurface *color, SceGxmDepthStencilSurface *depth_stencil,
        vk::RenderPass standard_render_pass, vk::RenderPass interlock_render_pass, vk::ImageView &color_view, vk::ImageView &ds_view);

    // Check if the address is one of a used surface
    // If it is the case, this function returns true, moves the callback
    // synchronize the surface back to the RAM then only call the callback
    // if this call is used for a copy or similar operation set the changed address to the destination
    // so that subsequent calls to check_for_surface with the target destination also get delayed
    // target_size: the bytes the callback writes at target_address (0: unknown, the first byte only); see wait_pending_transfer_writes
    bool check_for_surface(MemState &mem, Address source_address, CallbackRequestFunction &callback, Address target_address, uint32_t source_size = 0, uint32_t target_size = 0);
    // A render-thread read of guest bytes [first, end) (a texture the draw samples) must see the CPU transfers deferred by
    // check_for_surface that write there: they run on the wait thread behind the write-back of their source, and the render thread
    // would otherwise read the destination before them (the previous frame's bytes). Blocks until the wait thread has run them.
    void wait_pending_transfer_writes(Address first, Address end);
    // True when the colour surface a texture of this layout would be served by was written after every CPU transfer still queued over the
    // texture's bytes: those transfers cannot have changed what the texture shows, so the binding need not wait for them
    bool color_surface_newer_than_pending_transfers(const SceGxmTexture &texture, SceGxmColorBaseFormat base_format);
    std::map<Address, ColorSurfaceCacheInfo *>::iterator find_color_surface_containing(Address address, uint32_t size);
    // A CPU transfer writing guest bytes [first, end) must land after the GPU write-backs still queued for them (a scene that
    // rendered a surface there, an earlier deferred transfer to it): the Vita order is the scene, then the transfer. Blocks the
    // render thread until the wait thread has run everything queued so far when such a write-back may be pending.
    void wait_pending_writes(Address first, Address end);
    // The renderer wrote guest RAM in [first, end) without going through the GPU (e.g. a transfer
    // fill): flag every cached color surface overlapping it dirty so its next use re-uploads the
    // guest content. Works even where memory protection cannot trap the write.
    void mark_guest_range_written(Address first, Address end);
    // [first, end) belongs, at least in part, to a colour surface: its content may be newer on the GPU than in guest memory
    bool has_color_surface(Address first, Address end) const;
    RepeatedCopies repeated_copies;
    ColorSurfaceCacheInfo *find_transfer_surface(MemState &mem, Address address, bool identity_swizzle_only = true);
    // Called when a guest address is about to be read by the GPU through raw buffer
    // accesses (e.g. a uniform buffer aliasing a rendered surface, like Killzone Mercenary's
    // bloom chain reading its HDR render target). If the address lies inside a
    // recently-rendered color surface, make sure the surface content is synced into the
    // mapped memory buffer so the shader reads up-to-date data. Returns true if the address
    // belongs to such a surface.
    bool sync_surface_for_gpu_read(Address address, uint32_t size);
    // Return the next color-surface boundary after address, or address itself
    // when it already lies in a color surface. Uniform slack mirrors must not
    // copy bytes through a surface owned by the surface cache.
    Address color_surface_limit(Address address) const;
    // Where the color surface ends that begins last before address and holds it; 0: none does
    uint64_t color_surface_end(Address address) const;

    // If non-null, the return value must be sent as a PostSurfaceSyncRequest
    ColorSurfaceCacheInfo *perform_surface_sync();
    vk::ImageView surface_view(ColorSurfaceCacheInfo &info, vk::Format format, const vk::ComponentMapping &mapping);
    // Writes back the converted surfaces whose last scene fell into the throttle window: once it is over, or at once.
    void sync_owed_surfaces(VKContext &context, bool at_once);

    // Called after the render has been done (on the wait thread, or on the render thread for a synchronous write-back)
    void perform_post_surface_sync(const MemState &mem, const PostSurfaceSync &job);
    // The same once the guest looks at the bytes, if it does. False: this one cannot wait.
    bool defer_post_surface_sync(const PostSurfaceSync &job);

    // destroy all framebuffers associated with render_target
    // (meaning their color or depth-stencil surface is not backed by memory)
    void destroy_associated_framebuffers(const VKRenderTarget *render_target);

    // Return the image along with the viewport to be displayed on the screen
    // Viewport should already have its fields width and height filled
    struct PresentSurfaceInfo {
        vk::Image image;
        bool plain_rgba8;
    };
    vk::ImageView sourcing_color_surface_for_presentation(Ptr<const void> address, uint32_t pitch, Viewport &viewport, PresentSurfaceInfo *present_info = nullptr);

    // Dump an rgba8 frame with the given properties to the returned vector
    // if this function fails, the vector will be empty
    std::vector<uint32_t> dump_frame(Ptr<const void> address, uint32_t width, uint32_t height, uint32_t pitch);

    void set_render_target(VKRenderTarget *new_target) {
        target = new_target;
    }

    void clear_surfaces_changed() {
        cpu_surfaces_changed.clear();
    }
};
} // namespace renderer::vulkan
