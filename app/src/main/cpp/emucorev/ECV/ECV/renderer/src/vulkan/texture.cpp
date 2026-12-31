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

#include <algorithm>
#include <util/prepared_work.h>
#include <array>
#include <bit>
#include <chrono>
#include <cpu/functions.h>
#include <renderer/vulkan/functions.h>

#include <renderer/vulkan/gxm_to_vulkan.h>
#include <renderer/yuv.h>

#include <vulkan/vulkan_format_traits.hpp>

#include <gxm/functions.h>
#include <gxm/types.h>
#include <renderer/functions.h>
#include <util/align.h>
#include <vkutil/vkutil.h>
#if ECV_ORACLE
#include <ecv_gpu_trace.h>
#endif
#if ECV_ORACLE || ECV_LAB_PROF
#include <cstdlib>
#ifdef __ANDROID__
#include <android/log.h>
#include <sys/system_properties.h>
#endif
#endif
#if ECV_LAB_PROF
#include <ecv_prof.h>
#endif

namespace renderer::vulkan {

// return if this format can be used to read a depth stencil buffer
// Only return the formats we support and make sense for now
// (technically we can read a D24S8 or D32 as R8R8R8R8, but it is not implemented
// yet and no game I am aware of does it)
static bool is_depth_stencil_compatible_format(SceGxmTextureBaseFormat format, bool &can_be_depth) {
    switch (format) {
        // D16 format
    case SCE_GXM_TEXTURE_BASE_FORMAT_U16:
        // D32 format
    case SCE_GXM_TEXTURE_BASE_FORMAT_F32:
        // D32M format
    case SCE_GXM_TEXTURE_BASE_FORMAT_F32M:
        // D24S8 format
    case SCE_GXM_TEXTURE_BASE_FORMAT_X8U24:
        can_be_depth = true;
        [[fallthrough]];
        // 8bit stencil
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8:
    case SCE_GXM_TEXTURE_BASE_FORMAT_S8:
        return true;
    default:
        return false;
    }
}

VKTextureCache::VKTextureCache(VKState &state)
    : state(state)
    , yuv_converter(state)
    , tex_decoder(state) {}

uint64_t VKTextureCache::release_all_cached_textures() {
    ++changes;
    const uint64_t before = resident_bytes();
    for (auto &item : texture_queue.items) {
        TextureCacheInfo &info = item.content;
        if (info.texture_size == 0)
            continue;

        texture_lookup.erase(std::bit_cast<TextureGxmDataRepr>(info.texture));
        info.texture_size = 0;
        reset_tracking(info);

        TextureCacheEntry &entry = textures[info.index];
        // retired, not destroyed: the GPU may still read them and the caller does not wait for it (no stall)
        drop_image(entry);
        drop_yuv(entry);
    }
    current_texture = nullptr;
    gxm_texture = nullptr;
    images.trim(0, [&](TextureImage &image, uint64_t bytes) { retire_image(image, bytes); });
    return before - resident_bytes();
}

static void destroy_retired_image(VKState &state, RetiredImage &r) {
    if (r.sampler)
        state.device.destroySampler(r.sampler);
    if (r.view)
        state.device.destroyImageView(r.view);
    if (r.image)
        state.allocator.destroyImage(r.image, r.allocation);
}

// Highest timeline value the GPU has completed (0 = no timeline tracking or the query failed).
static uint64_t completed_submit_value(VKState &state) {
    if (!state.submit_timeline)
        return 0;
    try {
        return state.device.getSemaphoreCounterValueKHR(state.submit_timeline);
    } catch (const vk::SystemError &) {
        // device lost: nothing completes any more, the wait thread reports the error
        return 0;
    }
}

// Bounded wait (abort-aware) until the GPU completed `value`. False when aborted or failed.
static bool wait_submit_value(VKState &state, uint64_t value) {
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
        state.signal_fatal_error("texture cache: waitSemaphoresKHR: device lost", true);
    } catch (const vk::SystemError &e) {
        LOG_ERROR("texture cache: waitSemaphoresKHR failed: {}", e.what());
    }
    return false;
}

void VKTextureCache::drop_yuv(TextureCacheEntry &entry) {
    if (!entry.yuv)
        return;
    yuv_converter.destroy_entry(*entry.yuv);
    entry.yuv.reset();
}

void VKTextureCache::drop_image(TextureCacheEntry &entry) {
    if (!entry.shared)
        return;
    const auto retire = [&](TextureImage &image, uint64_t bytes) { retire_image(image, bytes); };
    images.release(std::exchange(entry.shared, nullptr), retire);
    images.trim(std::max<uint64_t>(texmem::unused_limit(static_budget_bytes), 1), retire);
}

TextureImage &VKTextureCache::new_image(TextureCacheEntry &entry) {
    entry.shared = images.add();
    return entry.image();
}

bool VKTextureCache::use_image_with(const ImageContent &content) {
#if ECV_ORACLE
    if (ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_TEX_OWN))
        return false;
#endif
    SharedImages<TextureImage>::Node *const found = images.take(content);
    if (!found)
        return false;
    drop_yuv(*current_texture);
    drop_image(*current_texture);
    current_texture->shared = found;
    return true;
}

bool VKTextureCache::image_may_be_written() {
    if (current_texture->shared->users() != 1)
        return false;
    images.forget(current_texture->shared);
    return true;
}

void VKTextureCache::image_holds(const ImageContent &content) {
    images.learn(current_texture->shared, content);
}

void VKTextureCache::retire_image(TextureImage &retired, const uint64_t bytes) {
    vkutil::Image &image = retired.texture;
    if (!image.image && !image.view && !image.sampler)
        return;
    retired_total++;
    if (state.submit_timeline) {
        retired_images.retire(RetiredImage{ image.image, image.view, image.sampler, image.allocation }, bytes);
        image.image = nullptr;
        image.view = nullptr;
        image.sampler = nullptr;
        image.allocation = nullptr;
    } else {
        // fence tracking: the frame slot's queue is destroyed after that slot's fences were waited for
        state.frame().destroy_queue.add_image(image);
    }
}

void VKTextureCache::on_scene_submitted(uint64_t timeline_value) {
    stamp_staging(timeline_value);
    retired_images.stamp(timeline_value);
    collect_retired();
}

void VKTextureCache::stamp_staging(uint64_t timeline_value) {
    // every staging buffer the recordings since the previous submit used is read / written by this submit (or one before it)
    for (TextureStagingBuffer &staging : staging_buffers) {
        if (staging.unsubmitted) {
            staging.unsubmitted = false;
            staging.submit_value = timeline_value;
        }
    }
}

bool VKTextureCache::wait_staging_idle(TextureStagingBuffer &staging) {
    if (staging.submit_value == 0)
        return true;
    if (completed_submit_value(state) < staging.submit_value && !wait_submit_value(state, staging.submit_value))
        return false;
    staging.submit_value = 0;
    return true;
}

void VKTextureCache::collect_retired(size_t max_objects) {
    if (retired_images.empty())
        return;
    const uint64_t completed = completed_submit_value(state);
    retired_images.collect(completed, max_objects, [&](RetiredImage &r) { destroy_retired_image(state, r); });
}

void VKTextureCache::make_room(uint64_t incoming) {
    if (static_budget_bytes == 0) {
        static_budget_bytes = texmem::static_budget(state.gpu_caps.device_local_heap_bytes);
#if ECV_ORACLE || ECV_LAB_PROF
        // lab: a fixed budget, whatever memory this machine has left: small as on a device short of memory (the picture has to stay the
        // same), or large (a captured scene does not hold all memory of the game, so it must not load its textures twice)
        if (const char *text = std::getenv("ECV_TEXTURE_BUDGET_KIB")) {
            static_budget_bytes = std::max<uint64_t>(std::strtoull(text, nullptr, 10), 1) * 1024;
            state.support_memory_budget = false;
        }
#endif
        LOG_WARN("Texture cache budget: {} MiB (device-local heap {} MiB, live heap budget {}, retirement {})", static_budget_bytes / texmem::MiB,
            state.gpu_caps.device_local_heap_bytes / texmem::MiB, state.support_memory_budget ? "on" : "off",
            state.submit_timeline ? "timeline" : "frame queue");
    }
    if (state.support_memory_budget && (misses_since_heap_query == 0 || misses_since_heap_query >= budget_refresh_misses)) {
        // the heap the cache images live in: the largest device-local one (the one GpuCaps measured)
        const std::vector<vma::Budget> budgets = state.allocator.getHeapBudgets();
        heap_state = {};
        for (uint32_t i = 0; i < state.physical_device_memory.memoryHeapCount && i < budgets.size(); i++) {
            const vk::MemoryHeap &heap = state.physical_device_memory.memoryHeaps[i];
            if ((heap.flags & vk::MemoryHeapFlagBits::eDeviceLocal) && heap.size == state.gpu_caps.device_local_heap_bytes) {
                heap_state.valid = true;
                heap_state.budget = budgets[i].budget;
                heap_state.usage = budgets[i].usage;
                break;
            }
        }
        misses_since_heap_query = 0;
    }
    misses_since_heap_query++;
    const uint64_t budget = texmem::effective_budget(static_budget_bytes, resident_bytes(), heap_state, learned_cap_bytes);

    // images nobody uses go first
    if (const uint64_t wanted = resident_bytes() + incoming; wanted > budget && images.unused_bytes() != 0) {
        const uint64_t excess = wanted - budget;
        images.trim(images.unused_bytes() > excess ? images.unused_bytes() - excess : 0, [&](TextureImage &image, uint64_t bytes) { retire_image(image, bytes); });
    }
    if (texmem::over_budget(resident_bytes(), incoming, budget)) {
        // walk from the least recently used slot towards the most recent one
        lru::Item<TextureCacheInfo> *const head = texture_queue.head;
        lru::Item<TextureCacheInfo> *cursor = head->prev;
        bool walked_all = false;
        TextureCacheInfo *slot_info = nullptr;
        texmem::SlotView view;
        auto next = [&]() -> const texmem::SlotView * {
            if (walked_all || !cursor)
                return nullptr;
            lru::Item<TextureCacheInfo> *item = cursor;
            walked_all = item == head;
            cursor = item->prev;
            slot_info = &item->content;
            const TextureCacheEntry &entry = textures[slot_info->index];
            view.protected_slot = slot_info == current_info;
            view.resident = slot_info->texture_size > 0 && entry.shared && entry.shared->bytes > 0;
            view.used_by_current_scene = !view.protected_slot && current_scene != 0 && slot_info->validated_scene == current_scene;
            // the memory of an image comes back with its last user
            view.bytes = view.resident && entry.shared->users() == 1 ? entry.shared->bytes : 0;
            return &view;
        };
        texmem::evict_lru(resident_bytes(), incoming, budget, texmem::max_evictions_per_miss, next, [&](const texmem::SlotView &) {
            TextureCacheInfo &info = *slot_info;
            texture_lookup.erase(std::bit_cast<TextureGxmDataRepr>(info.texture));
            info.texture_size = 0;
            info.is_imported = false;
            reset_tracking(info);
            TextureCacheEntry &entry = textures[info.index];
            if (entry.shared->users() == 1)
                images.forget(entry.shared); // its memory is what this is about
            drop_image(entry);
            drop_yuv(entry);
            evictions_total++;
            // the empty slot is the next one a miss takes
            texture_queue.set_as_lru(&info);
        });
    }

    // the GPU is far behind the retirements: wait for the oldest submitted one instead of growing the peak further
    if (retired_images.pending_bytes() > budget / texmem::pending_budget_divisor) {
        const uint64_t oldest = retired_images.oldest_stamp();
        if (oldest != 0 && completed_submit_value(state) < oldest)
            wait_submit_value(state, oldest);
    }
    collect_retired();
}

void VKTextureCache::log_memory_state() {
    const auto now = std::chrono::steady_clock::now();
    if (now < next_memory_log)
        return;
    const uint64_t resident = resident_bytes();
    const uint64_t moved = resident > last_logged_resident ? resident - last_logged_resident : last_logged_resident - resident;
    if (moved < 32 * texmem::MiB && retired_images.pending_bytes() < 32 * texmem::MiB)
        return;
    next_memory_log = now + std::chrono::seconds(2);
    last_logged_resident = resident;
    uint64_t vma_usage = 0, vma_budget = 0;
    try {
        for (const vma::Budget &b : state.allocator.getHeapBudgets()) {
            vma_usage += b.usage;
            vma_budget += b.budget;
        }
    } catch (const vk::SystemError &) {
    }
    const uint64_t budget = texmem::effective_budget(static_budget_bytes, resident_bytes(), heap_state, learned_cap_bytes);
    LOG_WARN("texmem: resident {} MiB / budget {} MiB (static {}, learned cap {}), retired pending {} MiB ({} objects), evicted {}, retired {}, "
             "alloc failures {}, heap {} usage {} / budget {} MiB, VMA usage {} / budget {} MiB",
        resident / texmem::MiB, budget / texmem::MiB, static_budget_bytes / texmem::MiB, learned_cap_bytes / texmem::MiB,
        retired_images.pending_bytes() / texmem::MiB, retired_images.size(), evictions_total, retired_total, alloc_failures_total,
        heap_state.valid ? "live" : "n/a", heap_state.usage / texmem::MiB, heap_state.budget / texmem::MiB, vma_usage / texmem::MiB,
        vma_budget / texmem::MiB);
}

void VKTextureCache::create_texture_image(vkutil::Image &image, const vk::ImageCreateInfo &image_info) {
    prepared_work::note(prepared_work::Kind::Image);
#if ECV_LAB_PROF
    const ecv::oracle::prof::Timer prof_image_timer(ecv::oracle::prof::C_tex_image_ns);
#endif
    for (int attempt = 0;; attempt++) {
        try {
            std::tie(image.image, image.allocation) = state.allocator.createImage(image_info, vkutil::vma_auto_alloc);
            break;
        } catch (const vk::SystemError &e) {
            const bool out_of_memory = e.code() == vk::make_error_code(vk::Result::eErrorOutOfDeviceMemory)
                || e.code() == vk::make_error_code(vk::Result::eErrorOutOfHostMemory);
            if (!out_of_memory || attempt >= 1) {
                LOG_ERROR("Texture image allocation failed ({}x{}, {} MiB resident, {} MiB retired): {}", image_info.extent.width,
                    image_info.extent.height, resident_bytes() / texmem::MiB, retired_images.pending_bytes() / texmem::MiB, e.what());
                throw;
            }
            alloc_failures_total++;
            // out of memory: lower the budget below what was resident, evict down to it, let the GPU finish with the dropped
            // images and destroy them all, then try once more
            learned_cap_bytes = texmem::learned_cap_after_failure(resident_bytes());
            LOG_WARN("Texture image allocation out of memory with {} MiB resident: texture budget capped to {} MiB", resident_bytes() / texmem::MiB,
                learned_cap_bytes / texmem::MiB);
            const uint64_t incoming = static_cast<uint64_t>(image_info.extent.width) * image_info.extent.height * 4;
            for (size_t round = 0; round < TextureCacheSize / texmem::max_evictions_per_miss; round++) {
                const uint64_t before = resident_bytes();
                make_room(incoming);
                if (resident_bytes() == before)
                    break;
            }
            const uint64_t newest = retired_images.newest_stamp();
            if (newest != 0)
                wait_submit_value(state, newest);
            collect_retired(retired_images.size());
        }
    }
    images.set_bytes(current_texture->shared, state.allocator.getAllocationInfo(image.allocation).size);
}

bool VKTextureCache::gpu_may_write_guest_range(uint32_t begin, uint32_t end) const {
    return state.surface_cache.gpu_writes_guest_range(begin, end);
}

void VKTextureCache::cleanup() {
    ++changes;
    // the device is idle here (reset() waits, the renderer cleanup runs after the contexts are gone)
    retired_images.flush([&](RetiredImage &r) { destroy_retired_image(state, r); });
    images.clear([](TextureImage &image) {
        if (image.texture.image)
            image.texture.destroy();
    });
    learned_cap_bytes = 0;
    heap_state = {};
    misses_since_heap_query = 0;
    for (auto &entry : textures) {
        entry.shared = nullptr;
        if (entry.yuv) {
            yuv_converter.destroy_entry_now(*entry.yuv);
            entry.yuv.reset();
        }
    }
    yuv_converter.cleanup();
    tex_decoder.cleanup();

    for (auto &sampler : samplers)
        state.device.destroy(sampler);
    samplers.clear();

    for (auto &staging : staging_buffers) {
        staging.buffer.destroy();
        // Buffer::destroy clears its handle, but retains the old capacity and
        // mapped pointer. They must not advertise a reusable freed allocation.
        staging.buffer.allocation = nullptr;
        staging.buffer.mapped_data = nullptr;
        staging.buffer.size = 0;
        staging.used_so_far = 0;
        staging.waiting_fence = nullptr;
        staging.unsubmitted = false;
        staging.submit_value = 0;
        staging.scene_timestamp = ~0;
        staging.frame_timestamp = ~0;
    }

    staging_idx = 0;
    last_waited_scene = 0;
    current_texture = nullptr;
    gxm_texture = nullptr;
    cmd_buffer = nullptr;
    is_texture_transfer_ready = false;
}

void VKTextureCache::reset() {
    const size_t sampler_cache_size = sampler_queue.items.size();
    // cleanup() destroys views, images and samplers immediately: wait for submitted work using them
    state.wait_device_idle();
    cleanup();
    texture_lookup.clear();
    texture_queue.init(TextureCacheSize);
    for (size_t i = 0; i < TextureCacheSize; i++)
        texture_queue.items[i].content.index = static_cast<int>(i);
    sampler_lookup.clear();
    // cleanup releases the old handles and clears storage. Queue slots remain
    // usable after reset, so recreate matching empty handle slots too.
    samplers.resize(sampler_cache_size);
    if (sampler_cache_size > 0) {
        sampler_queue.init(sampler_cache_size);
        for (size_t i = 0; i < sampler_cache_size; i++)
            sampler_queue.items[i].content.index = static_cast<int>(i);
    }
    available_textures_hash.clear();
    exported_textures_hash.clear();
    current_info = nullptr;
}

#if ECV_ORACLE || ECV_LAB_PROF
// lab: how a texture named again is bound. 1 (always, unless told otherwise): by the answer it got; 0: the whole way every time;
// 2: the whole way, and what comes out is compared with the answer. `setprop debug.ecv.texknown N`, on the PC the environment ECV_TEXKNOWN
static int lab_texture_answers() {
    static uint32_t calls = 0;
    static int mode = 1;
    if (calls++ % 8192 == 0) {
#ifdef __ANDROID__
        char text[PROP_VALUE_MAX] = {};
        const int now = __system_property_get("debug.ecv.texknown", text) > 0 ? std::atoi(text) : 1;
        if (now != mode)
            __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "textures named again: %s", now == 0 ? "left out" : now == 2 ? "compared" : "made");
        mode = now;
#else
        const char *text = std::getenv("ECV_TEXKNOWN");
        mode = text ? std::atoi(text) : 1;
#endif
    }
    return mode;
}

static void lab_compare_answers(const TextureAnswer &answer, const TextureAnswer &found, const std::array<uint32_t, 4> &key) {
    static uint64_t same = 0, other = 0;
    const bool right = answer == found;
    ++(right ? same : other);
    if ((!right && other <= 50) || same + other == 100 || (same + other) % 100000 == 0) {
        const std::string line = fmt::format("texture answers: {} the same, {} WRONG{}", same, other,
            right ? std::string{} : fmt::format("; this one {:08x} {:08x} {:08x} {:08x}", key[0], key[1], key[2], key[3]));
        LOG_WARN("{}", line);
#ifdef __ANDROID__
        __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "%s", line.c_str());
#endif
    }
}
#endif

void sync_texture(VKContext &context, MemState &mem, std::size_t index, SceGxmTexture texture, const Config &config) {
    // A save-state load can resume mid-scene: there is no render target until
    // the guest starts its next scene, so skip the texture sync.
    if (!context.render_target)
        return;
#if ECV_LAB_PROF
    const ecv::oracle::prof::Timer prof_timer(ecv::oracle::prof::C_texture_sync_ns);
    ecv::oracle::prof::count(ecv::oracle::prof::C_texture_syncs);
#endif

    // Textures are synced right before the draw, so the scissor is already the one of that draw: what it may read of its own surface
    // depends on the macroblock it draws to.
    context.enter_macroblock();

#if ECV_ORACLE
    ecv::oracle::gpu::tex_begin();
#endif
    bool is_vertex = index >= SCE_GXM_MAX_TEXTURE_UNITS;

    const auto bind = [&](const TextureAnswer &bound) {
        vk::DescriptorImageInfo &image_info = is_vertex
            ? context.vertex_textures[index - SCE_GXM_MAX_TEXTURE_UNITS]
            : context.fragment_textures[index];
        if (image_info.sampler != bound.sampler || image_info.imageView != bound.view) {
            image_info = vk::DescriptorImageInfo{
                .sampler = bound.sampler,
                .imageView = bound.view,
                .imageLayout = bound.layout
            };
            // invalidate last descriptor set
            if (is_vertex)
                context.last_vert_texture_count = ~0;
            else
                context.last_frag_texture_count = ~0;
        }

        if (!is_vertex) {
            context.curr_frag_ublock.set_cast_sampler_bit(index, bound.is_typeless_cast, bound.cast_phase_hi);
            context.curr_frag_ublock.set_raw_cast_bit(index, bound.is_raw_bits);
        }
    };

    // The same texture as a moment ago in this scene, and nothing has changed since
    const auto key = std::bit_cast<std::array<uint32_t, 4>>(texture);
    auto &answers = context.state.texture_cache.answers;
    const auto current_changes = [&]() { return context.state.texture_cache.changes + context.state.surface_cache.changes + context.state.other_commands; };
    answers.enter(context.scene_timestamp, current_changes());
    const TextureAnswer *known = answers.find(key);
#if ECV_ORACLE || ECV_LAB_PROF
    std::optional<TextureAnswer> compare;
    int lab = lab_texture_answers();
#if ECV_ORACLE
    if (lab == 1 && ecv::oracle::gpu::enabled())
        lab = 0; // a trace holds every bind
#endif
    if (lab != 1) {
        if (lab == 2 && known)
            compare = *known;
        known = nullptr;
    }
#endif
    if (known) {
        if (is_vertex)
            context.shader_hints.vertex_textures[index - SCE_GXM_MAX_TEXTURE_UNITS] = known->guest_format;
        else
            context.shader_hints.fragment_textures[index] = known->guest_format;
        bind(*known);
#if ECV_LAB_PROF
        ecv::oracle::prof::count(ecv::oracle::prof::C_tex_known);
#endif
        return;
    }

    // A CPU transfer that check_for_surface deferred (its source is a GPU surface) runs on the wait thread behind the write-back of that
    // source. This texture is read from guest memory right here on the render thread: without waiting it would read the bytes the
    // transfer is about to replace (Jak 3 copies the scene into a texture every frame and draws it right after: the post-process read
    // the previous frame's copy and fed its own output back, the stripes).
    // The pixels of such a transfer taken from a GPU surface exist as an image already (retrieve_transfer_snapshot): a texture bound from
    // exactly them samples it and does not wait.
    std::optional<TextureLookupResult> lookup_result = std::nullopt;
    const bool texture_is_cube = texture.texture_type() == SCE_GXM_TEXTURE_CUBE || texture.texture_type() == SCE_GXM_TEXTURE_CUBE_ARBITRARY;
    if (context.state.surface_cache.has_transfer_snapshots() && !texture_is_cube)
        lookup_result = context.state.surface_cache.retrieve_transfer_snapshot(texture);
    const auto wait_for_pending_transfers = [&]() {
#if ECV_LAB_PROF
        const ecv::oracle::prof::Timer prof_wait_timer(ecv::oracle::prof::C_tex_wait_ns);
#endif
        const Address texture_address = texture.data_addr << 2;
        const uint32_t texture_bytes = std::max<uint32_t>(gxm::texture_size_first_mip(texture), 1);
        context.state.surface_cache.wait_pending_transfer_writes(texture_address, static_cast<Address>(std::min<uint64_t>(static_cast<uint64_t>(texture_address) + texture_bytes, std::numeric_limits<Address>::max())));
    };

    const SceGxmTextureFormat format = gxm::get_format(texture);
    const SceGxmTextureBaseFormat base_format = gxm::get_base_format(format);
    if (gxm::is_paletted_format(base_format) && texture.palette_addr == 0) {
        LOG_WARN("Ignoring null palette texture");
        return;
    }

    if (index >= SCE_GXM_MAX_TEXTURE_UNITS) {
        // Vertex textures
        context.shader_hints.vertex_textures[index - SCE_GXM_MAX_TEXTURE_UNITS] = format;
    } else {
        context.shader_hints.fragment_textures[index] = format;
    }

    SceGxmColorBaseFormat format_target_of_texture;

    // surface-cache views are always 2D, so a cube texture must skip it or the shader samples a cube sampler through a 2D view
#if ECV_LAB_PROF
    std::optional<ecv::oracle::prof::Timer> prof_lookup_timer(std::in_place, ecv::oracle::prof::C_tex_lookup_ns);
#endif
    bool color_convertible = renderer::texture::convert_base_texture_format_to_base_color_format(base_format, format_target_of_texture);
    // A colour surface written after the transfers still queued over the texture's bytes shows what the guest sees: no wait. Any other
    // texture is read from guest memory (or a surface a transfer may have overwritten): behind those transfers.
    if (!lookup_result.has_value() && !(color_convertible && !texture_is_cube && context.state.surface_cache.color_surface_newer_than_pending_transfers(texture, format_target_of_texture)))
        wait_for_pending_transfers();
    if (!lookup_result.has_value() && color_convertible && !texture_is_cube) {
        // try to retrieve it from the color surface cache
        lookup_result = context.state.surface_cache.retrieve_color_surface_as_texture(texture, format_target_of_texture);
    }

#if ECV_ORACLE
    const bool oracle_color_hit = lookup_result.has_value();
#endif
    // the surface did not serve it (a CPU write made it stale, or none matches): guest memory is read, so wait for the transfers
    // that were skipped above (no-op when already waited)
    if (!lookup_result.has_value())
        wait_for_pending_transfers();
#if ECV_LAB_PROF
    const bool prof_color_hit = lookup_result.has_value();
    prof_lookup_timer.reset();
    const ecv::oracle::prof::Timer prof_bind_timer(ecv::oracle::prof::C_tex_bind_ns);
#endif
    bool is_depth_surface = false;
    // What the answer holds until the end of the scene for: an image of the texture cache, a depth surface nobody draws to now
    bool lasting = !lookup_result.has_value() && !gxm::is_yuv_format(base_format);
    if (!lookup_result.has_value() && !texture_is_cube && is_depth_stencil_compatible_format(base_format, is_depth_surface)) {
        // Try to retrieve depth/stencil cache
        lookup_result = context.state.surface_cache.retrieve_depth_stencil_as_texture(texture);
    }

#if ECV_ORACLE
    const int oracle_source = oracle_color_hit ? 2 : (lookup_result.has_value() ? 3 : 1);
#endif
#if ECV_LAB_PROF
    const ecv::oracle::prof::TexSource prof_source = prof_color_hit ? ecv::oracle::prof::TS_COLOR_SURFACE
        : lookup_result.has_value()                                  ? ecv::oracle::prof::TS_DEPTH_SURFACE
                                                                     : ecv::oracle::prof::TS_CACHE;
#endif
    if (lookup_result.has_value()) {
        // (a copy of the depth being drawn is another matter: it may have to end the drawing first)
        lasting = lasting && lookup_result->layout == vkutil::ImageLayout::DepthStencilReadOnly;
        const bool needs_nearest = surface_policy::read_without_filter(lookup_result->is_raw_bits, context.state.texture_cache.format_supports_linear_filter(lookup_result->format));
        context.state.texture_cache.cache_and_bind_sampler(texture, needs_nearest);
    } else {
        const Address first = texture.data_addr << 2;
        context.state.surface_cache.bring_back(first, static_cast<uint64_t>(first) + gxm::texture_size_first_mip(texture), true);
        context.state.texture_cache.current_scene = context.scene_timestamp;
        context.state.texture_cache.cache_and_bind_texture(texture, mem);
        auto &image = context.state.texture_cache.current_texture->image().texture;
        lookup_result = TextureLookupResult{
            image.view,
            image.layout,
            image.format
        };
    }

    const TextureAnswer bound{
        .view = lookup_result->view,
        .sampler = context.state.texture_cache.get_retrieved_sampler(),
        .layout = vkutil::get_underlying_layout(lookup_result->layout),
        .guest_format = format,
        .is_typeless_cast = lookup_result->is_typeless_cast,
        .cast_phase_hi = lookup_result->cast_phase_hi,
        .is_raw_bits = lookup_result->is_raw_bits
    };
#if ECV_ORACLE || ECV_LAB_PROF
    if (compare)
        lab_compare_answers(*compare, bound, key);
#endif
    bind(bound);
    if (lasting) {
        // the way here may have changed something itself: a new image, a new sampler
        answers.enter(context.scene_timestamp, current_changes());
        answers.learn(key, bound);
    }
#if ECV_ORACLE
    if (ecv::oracle::gpu::enabled())
        ecv::oracle::gpu::tex_bind(static_cast<uint32_t>(index), texture, oracle_source,
            false, 1.0f, 1.0f, 0.0f, 0.0f);
#endif
#if ECV_LAB_PROF
    if (ecv::oracle::prof::on())
        ecv::oracle::prof::tex(static_cast<uint32_t>(index), texture.data_addr << 2, static_cast<uint32_t>(base_format), gxm::get_width(texture),
            gxm::get_height(texture), prof_source);
#endif
}

void VKTextureCache::prepare_staging_buffer(bool is_configure) {
    assert(!is_texture_transfer_ready);
    VKContext *context = reinterpret_cast<VKContext *>(state.context);

    // a burst of GPU texture decodes goes to the queue in several submits instead of one
    if (context->prerender_decode_bytes >= state.decode_cost.budget_bytes())
        context->split_prerender();

    TextureStagingBuffer *staging_buffer = &staging_buffers[staging_idx];
    // some textures must be 16-bytes aligned, and staging_buffer->buffer.size is 16-bytes aligned
    staging_buffer->used_so_far = align(staging_buffer->used_so_far, 16);
    const bool tracked = state.submit_timeline != nullptr;
    // we can keep using the same buffer as before if there is enough memory left (the fence of a buffer names one scene only)
    bool use_previous_buffer = staging_buffer->buffer.buffer && staging_buffer->buffer.mapped_data
        && (tracked || current_scene_timestamp == staging_buffer->scene_timestamp)
        && staging_buffer->used_so_far <= staging_buffer->buffer.size
        && (staging_buffer->buffer.size - staging_buffer->used_so_far) >= current_texture->image().staging_needed;

    if (!use_previous_buffer) {
        if (tracked) {
            const uint64_t completed = completed_submit_value(state);
            staging_idx = static_cast<uint32_t>(texmem::pick_staging(staging_idx, NB_TEXTURE_STAGING_BUFFERS, current_texture->image().staging_needed, [&](const size_t index) {
                const TextureStagingBuffer &staging = staging_buffers[index];
                return texmem::StagingView{ staging.buffer.buffer && staging.buffer.mapped_data ? static_cast<uint32_t>(staging.buffer.size) : 0,
                    staging.unsubmitted ? ~uint64_t{ 0 } : staging.submit_value > completed ? staging.submit_value : 0 };
            }));
        } else {
            staging_idx = (staging_idx + 1) % NB_TEXTURE_STAGING_BUFFERS;
        }
        staging_buffer = &staging_buffers[staging_idx];
    }

    // if we are not using the previous buffer, we wait if the buffer was used at least once,
    // less than MAX_FRAMES_RENDERING frames ago and we have not yet waited for its fence
    // With timeline submit tracking the buffer's own stamp tells whether the GPU still uses it.
    const bool need_wait = !use_previous_buffer
        && (tracked ? (staging_buffer->unsubmitted || staging_buffer->submit_value != 0)
                    : (is_frame_timestamp_in_flight(staging_buffer->frame_timestamp, context->frame_timestamp)
                        && staging_buffer->scene_timestamp > last_waited_scene));
    const vk::Fence current_fence = context->next_fence;

    // Bounded wait: re-check the abort flag every 100 ms so a lost device or a shutdown cannot hang the
    // render thread. A real failure raises a fatal renderer error instead of leaving the texture empty.
    // Returns false when the caller must give up (aborted or failed).
    auto wait_for_fence = [&](vk::Fence fence) {
        vk::Result result;
        do {
            result = state.device.waitForFences(fence, VK_TRUE, 100'000'000ULL);
            if (result == vk::Result::eTimeout && state.render_abort.load(std::memory_order_relaxed))
                return false;
        } while (result == vk::Result::eTimeout);
        if (result != vk::Result::eSuccess) {
            LOG_ERROR("Could not wait for fences: {}", vk::to_string(result));
            state.signal_fatal_error("texture staging waitForFences failed: " + vk::to_string(result), result == vk::Result::eErrorDeviceLost);
            return false;
        }
        return true;
    };

    if (need_wait) {
        if (tracked ? staging_buffer->unsubmitted : staging_buffer->scene_timestamp == current_scene_timestamp) {
            assert(tracked || current_fence == staging_buffer->waiting_fence);
            // special case, all the staging buffer are occupied by the current scene
            // submit the command buffer and wait for it
            context->end_prerender();
            context->cmdbuffers_to_submit.push_back(context->prerender_cmd);

            vk::SubmitInfo submit_info{};
            submit_info.setCommandBuffers(context->cmdbuffers_to_submit);
            state.general_queue.submit(submit_info, current_fence);
            const bool complete = wait_for_fence(current_fence);
            if (complete)
                state.decode_cost.on_submit(context->cmdbuffers_to_submit, state.submit_counter, true);
            context->cmdbuffers_to_submit.clear();

            if (!complete)
                return;
            state.device.resetFences(current_fence);

            context->begin_next_prerender();

            // then set all buffers as unused
            for (auto &buffer : staging_buffers) {
                buffer.frame_timestamp = ~0;
                buffer.scene_timestamp = ~0;
                buffer.unsubmitted = false;
                buffer.submit_value = 0;
            }
        } else if (tracked) {
            if (!wait_staging_idle(*staging_buffer))
                return;
        } else {
            // wait for the fence, but don't reset it
            if (!wait_for_fence(staging_buffer->waiting_fence))
                return;
            last_waited_scene = staging_buffer->scene_timestamp;
        }
    }

    // then we can use the buffer
    cmd_buffer = context->prerender_cmd;
    // commands recorded from now on use the buffer; the next submit covers them
    staging_buffer->unsubmitted = true;
    if (!use_previous_buffer) {
        staging_buffer->scene_timestamp = current_scene_timestamp;
        staging_buffer->frame_timestamp = context->frame_timestamp;
        staging_buffer->waiting_fence = current_fence;
        staging_buffer->used_so_far = 0;

        uint64_t all_bytes = 0;
        for (const TextureStagingBuffer &staging : staging_buffers)
            all_bytes += staging.buffer.buffer ? staging.buffer.size : 0;
        if (texmem::staging_needs_realloc(staging_buffer->buffer.buffer && staging_buffer->buffer.mapped_data,
                static_cast<uint32_t>(staging_buffer->buffer.size), current_texture->image().staging_needed, all_bytes)) {
#if ECV_LAB_PROF
            const ecv::oracle::prof::Timer prof_staging_timer(ecv::oracle::prof::C_tex_staging_ns);
#endif
            // too small, or an oversized buffer an ordinary upload fits a chunk again (persistent staging stays bounded)
            // destroy the previous one if there is, no need to defer destroy it as we know it is no longer being used
            staging_buffer->buffer.destroy();

            staging_buffer->buffer.size = texmem::staging_size_for(current_texture->image().staging_needed);
            // the storage buffer usage lets the texture decode compute shaders read the guest bytes and write the pixels next to them
            staging_buffer->buffer.init_buffer(vk::BufferUsageFlagBits::eTransferSrc | vk::BufferUsageFlagBits::eStorageBuffer, vkutil::vma_mapped_alloc);
        }
    }

    // now the transition
    vk::ImageSubresourceRange range{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .baseMipLevel = 0,
        .levelCount = current_texture->image().mip_count,
        .baseArrayLayer = 0,
        .layerCount = current_texture->image().is_cube ? 6U : 1U
    };

    // if this is done during configure, layout is undefined, otherwise it is shader read only;
    // a partial upload keeps the rows it does not write
    if (is_configure || partial_upload)
        current_texture->image().texture.transition_to(cmd_buffer, vkutil::ImageLayout::TransferDst, range);
    else
        current_texture->image().texture.transition_to_discard(cmd_buffer, vkutil::ImageLayout::TransferDst, range);

    is_texture_transfer_ready = true;
}

bool VKTextureCache::init(const fs::path &texture_folder, const std::string_view game_id) {
    // set a limit to the number of samplers which can be allocated at the same time
    const size_t max_sampler_used = std::min(state.physical_device_properties.limits.maxSamplerAllocationCount / 2, 512U);

    TextureCache::init(texture_folder, game_id, max_sampler_used);

    samplers.resize(max_sampler_used);

    // check for linear filtering on depth support
    // (depth surfaces use the host format of their GXM class: linear filtering must work on every depth format in use)
    bool depth_linear_ok = true;
    for (const vk::Format ds_format : state.ds_class_format) {
        if (dsmodel::host_has_depth(ds_format))
            depth_linear_ok = depth_linear_ok && static_cast<bool>(state.physical_device.getFormatProperties(ds_format).optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImageFilterLinear);
    }
    const vk::FormatProperties x8d24_support = state.physical_device.getFormatProperties(vk::Format::eX8D24UnormPack32);
    support_depth_linear_filtering = depth_linear_ok;
    support_x8d24 = static_cast<bool>(x8d24_support.optimalTilingFeatures & vk::FormatFeatureFlagBits::eDepthStencilAttachment);

    // other format
    const vk::FormatProperties e5rgb9_support = state.physical_device.getFormatProperties(vk::Format::eE5B9G9R9UfloatPack32);
    support_e5rgb9 = static_cast<bool>(e5rgb9_support.optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImage);

    // PVRTC is mapped to RGBA8, so keep software decoding until native PVRTC formats are mapped.
    support_pvrt = false;

    // check for dxt support
    const vk::FormatProperties dxt_support = state.physical_device.getFormatProperties(vk::Format::eBc1RgbaSrgbBlock);
    // support_dxt might have already been set by the bcn patch on android
    support_dxt |= static_cast<bool>(dxt_support.optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImage);

    // check for astc support
    const vk::FormatProperties astc_support = state.physical_device.getFormatProperties(vk::Format::eAstc4x4SrgbBlock);
    support_astc = static_cast<bool>(astc_support.optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImage);

    yuv_converter.init();
    tex_decoder.prepare();

    return true;
}

void VKTextureCache::select(size_t index, const SceGxmTexture &texture) {
    current_texture = &textures[index];
    is_texture_transfer_ready = false;
}

static vk::Format linear_to_srgb(const vk::Format format) {
    switch (format) {
    case vk::Format::eR8Unorm:
        return vk::Format::eR8Srgb;
    case vk::Format::eR8G8Unorm:
        return vk::Format::eR8G8Srgb;
    case vk::Format::eR8G8B8A8Unorm:
        return vk::Format::eR8G8B8A8Srgb;
    case vk::Format::eBc1RgbaUnormBlock:
        return vk::Format::eBc1RgbaSrgbBlock;
    case vk::Format::eBc2UnormBlock:
        return vk::Format::eBc2SrgbBlock;
    case vk::Format::eBc3UnormBlock:
        return vk::Format::eBc3SrgbBlock;
    case vk::Format::eBc7UnormBlock:
        return vk::Format::eBc7SrgbBlock;
    default: {
        LOG_WARN_ONCE("Trying to use gamma correction with non-compatible format {}", vk::to_string(format));
        return format;
    }
    }
}

static vk::Format bcn_to_rgba8(const vk::Format format) {
    switch (format) {
    case vk::Format::eBc4UnormBlock:
        return vk::Format::eR8Unorm;
    case vk::Format::eBc4SnormBlock:
        return vk::Format::eR8Snorm;
    case vk::Format::eBc5UnormBlock:
        return vk::Format::eR8G8Unorm;
    case vk::Format::eBc5SnormBlock:
        return vk::Format::eR8G8Snorm;
    default:
        // BC1/2/3
        return vk::Format::eR8G8B8A8Unorm;
    }
}

// get an upper bound on the amount of memory needed to upload this texture
// the bound is only for one face and the base mip
static uint32_t get_image_memory_upper_bound(const SceGxmTexture &gxm_texture, const vk::Format vk_format, const SceGxmTextureBaseFormat base_format) {
    // we only want an upper bound, it doesn't matter if because of some conversions we later get the width instead of the stride
    // aligning to 8 takes care of the default stride values
    uint32_t stride = std::max(next_power_of_two(gxm::get_width(gxm_texture)), 8U);
    uint32_t height = std::max(next_power_of_two(gxm::get_height(gxm_texture)), 8U);

    if (gxm_texture.texture_type() == SCE_GXM_TEXTURE_LINEAR_STRIDED) {
        const uint32_t bpp = (gxm::bits_per_pixel(base_format) + 7) / 8;
        // the max is to handle the case of P4 textures
        stride = std::max<uint32_t>(stride, gxm::get_stride_in_bytes(gxm_texture) / bpp);
    }

    return ((stride * height) / vk::texelsPerBlock(vk_format)) * vk::blockSize(vk_format);
}

void VKTextureCache::configure_texture(const SceGxmTexture &gxm_texture) {
    const SceGxmTextureFormat format = gxm::get_format(gxm_texture);
    const SceGxmTextureBaseFormat base_format = gxm::get_base_format(format);

    const vk::ComponentMapping swizzle = texture::translate_swizzle(format);

    const bool is_cube = (gxm_texture.texture_type() == SCE_GXM_TEXTURE_CUBE || gxm_texture.texture_type() == SCE_GXM_TEXTURE_CUBE_ARBITRARY);

    uint32_t width = gxm::get_width(gxm_texture);
    uint32_t height = gxm::get_height(gxm_texture);

    uint16_t mip_count = renderer::texture::get_upload_mip(gxm_texture.true_mip_count(), width, height);

    vk::Format vk_format = texture::translate_format(base_format);
    if (gxm::is_bcn_format(base_format) && !support_dxt)
        // texture will be decompressed
        vk_format = bcn_to_rgba8(vk_format);
    if (gxm_texture.gamma_mode)
        vk_format = linear_to_srgb(vk_format);

    if (vk_format != vk::Format::eUndefined && !format_supports_sampled_image(vk_format)) {
        vk::Format fallback = texture::translate_format(base_format);
        if (gxm::is_bcn_format(base_format) && !support_dxt)
            fallback = bcn_to_rgba8(fallback);
        if (fallback != vk_format && format_supports_sampled_image(fallback)) {
            LOG_WARN_ONCE("Texture format {} is not sampleable on this GPU - using {} instead (sRGB decode dropped)", vk::to_string(vk_format), vk::to_string(fallback));
            vk_format = fallback;
        } else {
            LOG_ERROR("Texture format {} (base 0x{:X}) is not sampleable on this GPU and has no direct fallback - substituting RGBA8", vk::to_string(vk_format), fmt::underlying(base_format));
            vk_format = gxm_texture.gamma_mode ? vk::Format::eR8G8B8A8Srgb : vk::Format::eR8G8B8A8Unorm;
        }
    }

    // Refuse to hand the gfx driver anything out of range and instead substitute safe values
    {
        const uint32_t max_dim = 16384; // conservative floor of maxImageDimension2D across our GPUs
        const bool format_invalid = (vk_format == vk::Format::eUndefined);
        const bool dims_invalid = (width == 0) || (height == 0) || (width > max_dim) || (height > max_dim);
        const uint32_t max_mips_allowed = static_cast<uint32_t>(std::bit_width(std::max(std::max(width, 1u), std::max(height, 1u))));
        const bool mips_invalid = (mip_count == 0) || (mip_count > max_mips_allowed);
        if (format_invalid || dims_invalid || mips_invalid) {
            LOG_ERROR("Refusing degenerate texture image: {}x{} mips {} format {} (base 0x{:X} type 0x{:X} cube {}) - substituting a safe placeholder",
                width, height, mip_count, vk::to_string(vk_format), fmt::underlying(base_format),
                fmt::underlying(gxm_texture.texture_type()), is_cube);
            if (format_invalid)
                vk_format = vk::Format::eR8G8B8A8Unorm;
            width = std::clamp(width, 1u, max_dim);
            height = std::clamp(height, 1u, max_dim);
            const uint32_t max_mips_fixed = static_cast<uint32_t>(std::bit_width(std::max(width, height)));
            mip_count = static_cast<uint16_t>(std::clamp<uint32_t>(mip_count, 1u, max_mips_fixed));
        }
    }

    // YUV textures are converted on the GPU into the RGBA8 image whenever the device has a route for it
    drop_yuv(*current_texture);
    if (gxm::is_yuv_format(base_format) && !is_cube) {
        const yuv::Kind kind = (base_format == SCE_GXM_TEXTURE_BASE_FORMAT_YUV422) ? yuv::Kind::Packed422
            : (base_format == SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P3 ? yuv::Kind::P3 : yuv::Kind::P2);
        const SceGxmTextureType type = gxm_texture.texture_type();
        // packed 4:2:2 is only converted on the GPU when linear, the other layouts are unswizzled on the CPU first
        const bool layout_ok = kind != yuv::Kind::Packed422 || type == SCE_GXM_TEXTURE_LINEAR || type == SCE_GXM_TEXTURE_LINEAR_STRIDED;
        // the profile is stored in unk2 by renderer::set_texture
        const uint8_t profile = static_cast<uint8_t>(gxm_texture.unk2);
        const uint8_t swizzle = static_cast<uint8_t>(gxm_texture.swizzle_format);
        const yuv::Route route = layout_ok ? yuv_converter.select_route(kind, profile, swizzle) : yuv::Route::Cpu;
        if (route != yuv::Route::Cpu) {
            auto data = std::make_unique<YuvEntryData>();
            if (yuv_converter.create_entry(*data, route, kind, profile, swizzle, width, height)) {
                current_texture->yuv = std::move(data);
                // the converted image is written by a compute pass: single mip, no sRGB view of the storage image
                vk_format = vk::Format::eR8G8B8A8Unorm;
                mip_count = 1;
            }
        }
    }

    uint32_t memory_needed = get_image_memory_upper_bound(gxm_texture, vk_format, base_format);
    if (mip_count > 1)
        // using mips, the overall memory needed will be 4/3 of the base memory
        // round up to 3/2
        memory_needed += memory_needed / 2;
    // the GPU decodes stage the guest bytes next to the converted pixels: the staging buffer needs more than the image
    uint32_t staging_needed = memory_needed;
    if (gxm::is_pvrt_format(base_format))
        // the compressed bytes are at most 1/8 of the RGBA8 pixels
        staging_needed += memory_needed / 4;
    else if (gxm::is_bcn_format(base_format)
        || (gxm_texture.texture_type() != SCE_GXM_TEXTURE_LINEAR && gxm_texture.texture_type() != SCE_GXM_TEXTURE_LINEAR_STRIDED)
        || gxm::is_paletted_format(base_format) || base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8 || base_format == SCE_GXM_TEXTURE_BASE_FORMAT_S8S8S8
        || base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5)
        // a copy / conversion of the guest bytes (BCn blocks, swizzled / tiled layouts, palette, RGB8, A1R5G5B5)
        staging_needed += memory_needed;
    if (is_cube) {
        memory_needed *= 6;
        staging_needed *= 6;
    }
    memory_needed = align(memory_needed, 16);

    // the slot's previous image (cache full, reconfigure): destroyed once nobody uses it and the GPU completed every submit that reads it
    drop_image(*current_texture);
    make_room(memory_needed);
    TextureImage &created = new_image(*current_texture);
    created.mip_count = mip_count;
    created.is_cube = is_cube;
    created.memory_needed = memory_needed;
    created.staging_needed = align(staging_needed, 16);
    vkutil::Image &image = created.texture;

    // manually initialize the image
    image.width = width;
    image.height = height;
    image.format = vk_format;

    // create image
    vk::ImageCreateInfo image_info{
        .flags = is_cube ? vk::ImageCreateFlagBits::eCubeCompatible : vk::ImageCreateFlags(),
        .imageType = vk::ImageType::e2D,
        .format = vk_format,
        .extent = vk::Extent3D{
            .width = width,
            .height = height,
            .depth = 1 },
        .mipLevels = mip_count,
        .arrayLayers = is_cube ? 6U : 1U,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst
            | (current_texture->yuv ? vk::ImageUsageFlagBits::eStorage : vk::ImageUsageFlags()),
        .sharingMode = vk::SharingMode::eExclusive,
        .initialLayout = vk::ImageLayout::eUndefined,
    };

    create_texture_image(image, image_info);

    // create image view
    vk::ImageSubresourceRange range{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .baseMipLevel = 0,
        .levelCount = mip_count,
        .baseArrayLayer = 0,
        .layerCount = is_cube ? 6U : 1U
    };

    vk::ImageViewCreateInfo view_info{
        .image = image.image,
        .viewType = is_cube ? vk::ImageViewType::eCube : vk::ImageViewType::e2D,
        .format = vk_format,
        .components = swizzle,
        .subresourceRange = range
    };
    image.view = state.device.createImageView(view_info);

    prepare_staging_buffer(true);
}

// add an alpha channel to u8u8u8 textures
void VKTextureCache::upload_texture_impl(SceGxmTextureBaseFormat base_format, uint32_t width, uint32_t height,
    uint32_t mip_index, const void *pixels, int face, uint32_t pixels_per_stride) {
    if (!is_texture_transfer_ready)
        prepare_staging_buffer();
    if (!is_texture_transfer_ready) { // the device is lost or the game is being closed
        upload_failed = true;
        return;
    }

    vkutil::Image &image = current_texture->image().texture;
    TextureStagingBuffer &staging_buffer = staging_buffers[staging_idx];

    if (face > 0)
        face--;

    if (pixels_per_stride == 0)
        pixels_per_stride = width;

    const void *text_data = pixels;

    vk::DeviceSize upload_size;
    uint32_t buffer_height = height;
    if (gxm::is_bcn_format(base_format)) {
        upload_size = renderer::texture::get_compressed_size(base_format, pixels_per_stride, height);
        pixels_per_stride = align(pixels_per_stride, 4);
        buffer_height = align(buffer_height, 4);
    } else if (renderer::texture::is_astc_format(base_format)) {
        upload_size = renderer::texture::get_compressed_size(base_format, pixels_per_stride, height);
        const uint32_t block_height = gxm::get_block_size(base_format).second;
        // align can only be used with powers of 2 (not necessarily the case here)
        buffer_height = (buffer_height + block_height - 1) / block_height * block_height;
    } else {
        size_t bpp = gxm::bits_per_pixel(base_format);
        size_t bytes_per_pixel = (bpp + 7) >> 3;
        upload_size = pixels_per_stride * height * bytes_per_pixel;
    }

    if (staging_buffer.used_so_far + upload_size > staging_buffer.buffer.size) {
        upload_failed = true;
        LOG_ERROR("Staging buffer size left ({}) is too small for texture size {}!", staging_buffer.buffer.size - staging_buffer.used_so_far, upload_size);
#if ECV_ORACLE
        ecv::oracle::gpu::tex_upload_fail(static_cast<uint32_t>(staging_buffer.buffer.size - staging_buffer.used_so_far), upload_size, mip_index, width, height);
#endif
        return;
    }

    memcpy(static_cast<uint8_t *>(staging_buffer.buffer.mapped_data) + staging_buffer.used_so_far, text_data, upload_size);

    vk::ImageSubresourceLayers layer{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .mipLevel = mip_index,
        .baseArrayLayer = static_cast<uint32_t>(face),
        .layerCount = 1
    };
    vk::BufferImageCopy region{
        .bufferOffset = staging_buffer.used_so_far,
        .bufferRowLength = pixels_per_stride,
        .bufferImageHeight = buffer_height,
        .imageSubresource = layer,
        .imageOffset = { 0, static_cast<int32_t>(upload_row_offset), 0 },
        .imageExtent = { width, height, 1 }
    };
    cmd_buffer.copyBufferToImage(staging_buffer.buffer.buffer, image.image, vk::ImageLayout::eTransferDstOptimal, region);
    staging_buffer.used_so_far += upload_size;
}

bool VKTextureCache::upload_pvrtc_gpu(SceGxmTextureBaseFormat base_format, const uint8_t *src, uint32_t stored_bytes, uint32_t width, uint32_t memory_height,
    uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face) {
    return tex_decoder.decode_pvrtc(*this, base_format, src, stored_bytes, width, memory_height, image_width, upload_height, mip_index, face);
}

bool VKTextureCache::upload_bc_gpu(SceGxmTextureBaseFormat base_format, const uint8_t *src, uint32_t stored_bytes, uint32_t width, uint32_t memory_height,
    uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face, bool swizzled, bool decode) {
    return tex_decoder.decode_bc(*this, base_format, src, stored_bytes, width, memory_height, image_width, upload_height, mip_index, face, swizzled, decode);
}

bool VKTextureCache::upload_gather_gpu(const uint8_t *src, uint32_t stored_bytes, const uint32_t *palette, uint32_t palette_bytes, uint32_t width, uint32_t memory_height,
    uint32_t image_width, uint32_t upload_height, uint32_t mip_index, int face, uint32_t layout, uint32_t op, uint32_t texel_bytes) {
    return tex_decoder.decode_gather(*this, src, stored_bytes, palette, palette_bytes, width, memory_height, image_width, upload_height, mip_index, face, layout, op, texel_bytes);
}

void VKTextureCache::upload_done() {
    prepared_work::note(prepared_work::Kind::Texture);
    if (!is_texture_transfer_ready) {
        current_info->image_whole = false;
        LOG_ERROR_ONCE("Texture upload produced no data (see preceding texture errors) - skipping layout transition");
#if ECV_ORACLE
        ecv::oracle::gpu::tex_upload_nodata();
#endif
        return;
    }

    if (current_texture->yuv && current_texture->yuv->pending) {
        // the planes are in place: convert them into the texture (leaves it ready for sampling)
        yuv_converter.finish_upload(*this, *current_texture);
        current_texture->image().texture.layout = vkutil::ImageLayout::SampledImage;
        cmd_buffer = nullptr;
        is_texture_transfer_ready = false;
        return;
    }

    // transition the texture back to read only
    vk::ImageSubresourceRange range{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .baseMipLevel = 0,
        .levelCount = current_texture->image().mip_count,
        .baseArrayLayer = 0,
        .layerCount = current_texture->image().is_cube ? 6U : 1U
    };
    current_texture->image().texture.transition_to(cmd_buffer, vkutil::ImageLayout::SampledImage, range);
    // this should not be necessary
    cmd_buffer = nullptr;
    is_texture_transfer_ready = false;
}

bool VKTextureCache::upload_yuv_gpu(const SceGxmTexture &texture, SceGxmTextureBaseFormat base_format, const uint8_t *src, uint32_t width, uint32_t height, uint32_t stride_pixels, uint32_t layout_width, uint32_t layout_height) {
    TextureCacheEntry &entry = *current_texture;
    if (!entry.yuv || entry.yuv->route == yuv::Route::Cpu)
        return false;

    if (!is_texture_transfer_ready)
        prepare_staging_buffer();
    if (!is_texture_transfer_ready)
        return false;

    return yuv_converter.upload(*this, entry, texture, base_format, src, width, height, stride_pixels, layout_width, layout_height);
}

bool VKTextureCache::format_supports_sampled_image(vk::Format format) {
    auto it = sampled_image_support_cache.find(static_cast<VkFormat>(format));
    if (it != sampled_image_support_cache.end())
        return it->second;
    const vk::FormatProperties props = state.physical_device.getFormatProperties(format);
    constexpr vk::FormatFeatureFlags needed = vk::FormatFeatureFlagBits::eSampledImage | vk::FormatFeatureFlagBits::eTransferDst;
    const bool supported = (props.optimalTilingFeatures & needed) == needed;
    sampled_image_support_cache[static_cast<VkFormat>(format)] = supported;
    return supported;
}

bool VKTextureCache::format_supports_linear_filter(vk::Format format) {
    auto it = linear_filter_support_cache.find(static_cast<VkFormat>(format));
    if (it != linear_filter_support_cache.end())
        return it->second;
    const vk::FormatProperties props = state.physical_device.getFormatProperties(format);
    const bool supported = static_cast<bool>(props.optimalTilingFeatures & vk::FormatFeatureFlagBits::eSampledImageFilterLinear);
    linear_filter_support_cache[static_cast<VkFormat>(format)] = supported;
    if (!supported)
        LOG_INFO("format {} lacks linear-filter support: samplers for it will use nearest", vk::to_string(format));
    return supported;
}

void VKTextureCache::configure_sampler(size_t index, const SceGxmTexture &texture, bool no_linear) {
    vk::Sampler &sampler = samplers[index];
    if (sampler) {
        // the previous one has not been used for a while, we can destroy it
        state.device.destroy(sampler);
    }

    // Strided textures reuse the mip/LOD fields for their byte stride.
    // Their sampler key excludes those fields, so do not interpret them as LOD state.
    const bool is_linear_strided = texture.texture_type() == SCE_GXM_TEXTURE_LINEAR_STRIDED;

    // Unnormalized (texel unit) coordinates: the sampler does them with unnormalizedCoordinates
    const renderer::SamplerSupport &support = state.sampler_support;
    const bool unnormalized = !texture.normalize_mode;

    const SceGxmTextureAddrMode uaddr = static_cast<SceGxmTextureAddrMode>(texture.uaddr_mode);
    const SceGxmTextureAddrMode vaddr = static_cast<SceGxmTextureAddrMode>(texture.vaddr_mode);
    // Note: I don't know what to do with the MIPMAP version of SceGxmTextureFilter
    SceGxmTextureFilter mag_filter = static_cast<SceGxmTextureFilter>(texture.mag_filter);
    SceGxmTextureFilter min_filter = is_linear_strided ? mag_filter : static_cast<SceGxmTextureFilter>(texture.min_filter);

    if (no_linear || unnormalized) {
        // an unnormalizedCoordinates sampler needs the same min and mag filter
        if (no_linear) {
            min_filter = SCE_GXM_TEXTURE_FILTER_POINT;
            mag_filter = SCE_GXM_TEXTURE_FILTER_POINT;
        } else {
            min_filter = mag_filter;
        }
    }

    // Unnormalized textures have no mip chain to select from
    const bool no_mips = is_linear_strided || unnormalized;

    vk::SamplerAddressMode address_u = texture::translate_address_mode(uaddr, support.mirror_clamp_to_edge);
    vk::SamplerAddressMode address_v = texture::translate_address_mode(vaddr, support.mirror_clamp_to_edge);
    if (unnormalized) {
        // the only address modes allowed with unnormalizedCoordinates
        const auto clamp_only = [](vk::SamplerAddressMode mode) {
            return mode == vk::SamplerAddressMode::eClampToBorder ? mode : vk::SamplerAddressMode::eClampToEdge;
        };
        address_u = clamp_only(address_u);
        address_v = clamp_only(address_v);
    }

    // create sampler
    vk::SamplerCreateInfo sampler_info{
        .magFilter = texture::translate_filter(mag_filter),
        .minFilter = texture::translate_filter(min_filter),
        .mipmapMode = !no_mips && texture.mip_filter && !no_linear ? vk::SamplerMipmapMode::eLinear : vk::SamplerMipmapMode::eNearest,
        .addressModeU = address_u,
        .addressModeV = address_v,
        .addressModeW = vk::SamplerAddressMode::eRepeat,
        // the bias must stay inside the device limit
        .mipLodBias = no_mips ? 0.f : renderer::translate_lod_bias(texture.lod_bias, support.max_lod_bias),
        .maxAnisotropy = 1.f,
        .compareEnable = VK_FALSE,
        .minLod = no_mips ? 0.f : static_cast<float>(texture.true_lod_min()),
        .maxLod = unnormalized ? 0.f : VK_LOD_CLAMP_NONE,
        // GXM has no programmable border colour: the border modes sample transparent black (see sampler_state.h)
        .borderColor = vk::BorderColor::eFloatTransparentBlack,
        .unnormalizedCoordinates = unnormalized ? VK_TRUE : VK_FALSE,
    };

    // when using nearest filter, disable anisotropy as the pixels can contain data other than color; single-level
    // textures (LUTs, data) never get it (the sampler key carries the mip-chain bit, see cache.cpp)
    const bool has_mip_chain = !no_mips && texture.true_mip_count() > 1;
    const renderer::AnisotropyPlan anisotropy = renderer::plan_anisotropy(anisotropic_filtering, support,
        sampler_info.magFilter != vk::Filter::eNearest, sampler_info.minFilter != vk::Filter::eNearest, unnormalized, has_mip_chain);
    sampler_info.anisotropyEnable = anisotropy.enable;
    sampler_info.maxAnisotropy = anisotropy.max_anisotropy;

    sampler = state.device.createSampler(sampler_info);
}

void VKTextureCache::import_configure_impl(SceGxmTextureBaseFormat base_format, uint32_t width, uint32_t height, bool is_srgb, uint16_t nb_components, uint16_t mipcount, bool swap_rb) {
    uint32_t texture_size;
    if (renderer::texture::is_astc_format(base_format)) {
        texture_size = renderer::texture::get_compressed_size(base_format, width, height);
    } else {
        const size_t bpp = gxm::bits_per_pixel(base_format);
        texture_size = static_cast<uint32_t>((align(width, 4) * align(height, 4) * bpp) / 8);
    }
    uint32_t memory_needed = align(texture_size, 16);
    if (mipcount > 1)
        memory_needed += memory_needed / 2;

    const bool is_cube = current_info->texture.texture_type() == SCE_GXM_TEXTURE_CUBE || current_info->texture.texture_type() == SCE_GXM_TEXTURE_CUBE_ARBITRARY;
    if (is_cube)
        memory_needed *= 6;

    // the previous image is destroyed once nobody uses it and the GPU is done with it
    drop_image(*current_texture);
    make_room(memory_needed);
    TextureImage &created = new_image(*current_texture);
    created.mip_count = mipcount;
    created.is_cube = is_cube;
    created.memory_needed = created.staging_needed = memory_needed;
    vkutil::Image &image = created.texture;

    vk::Format vk_format = texture::translate_format(base_format);
    if (is_srgb)
        vk_format = linear_to_srgb(vk_format);

    // manually initialize the image
    image.width = width;
    image.height = height;
    image.format = vk_format;

    // create image
    vk::ImageCreateInfo image_info{
        .flags = is_cube ? vk::ImageCreateFlagBits::eCubeCompatible : vk::ImageCreateFlags(),
        .imageType = vk::ImageType::e2D,
        .format = vk_format,
        .extent = vk::Extent3D{
            .width = width,
            .height = height,
            .depth = 1 },
        .mipLevels = mipcount,
        .arrayLayers = is_cube ? 6U : 1U,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst,
        .sharingMode = vk::SharingMode::eExclusive,
        .initialLayout = vk::ImageLayout::eUndefined,
    };

    create_texture_image(image, image_info);

    // create image view
    vk::ImageSubresourceRange range{
        .aspectMask = vk::ImageAspectFlagBits::eColor,
        .baseMipLevel = 0,
        .levelCount = mipcount,
        .baseArrayLayer = 0,
        .layerCount = is_cube ? 6U : 1U
    };

    vk::ComponentMapping swizzle{ vk::ComponentSwizzle::eR, vk::ComponentSwizzle::eG, vk::ComponentSwizzle::eB, vk::ComponentSwizzle::eA };
    if (nb_components == 3) {
        swizzle.a = vk::ComponentSwizzle::eOne;
    } else if (nb_components <= 2) {
        // use the real swizzle
        swizzle = texture::translate_swizzle(gxm::get_format(current_info->texture));
    }

    // u5u6u5 is stored as bgr in vulkan
    if (base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5) {
        swap_rb = !swap_rb;
    }

    // this format is stored as abgr in vulkan
    if (base_format == SCE_GXM_TEXTURE_BASE_FORMAT_U4U4U4U4) {
        std::swap(swizzle.r, swizzle.a);
        std::swap(swizzle.g, swizzle.b);
    }

    if (swap_rb)
        std::swap(swizzle.r, swizzle.b);

    vk::ImageViewCreateInfo view_info{
        .image = image.image,
        .viewType = is_cube ? vk::ImageViewType::eCube : vk::ImageViewType::e2D,
        .format = vk_format,
        .components = swizzle,
        .subresourceRange = range
    };
    image.view = state.device.createImageView(view_info);

    prepare_staging_buffer(true);
}

} // namespace renderer::vulkan
