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

#include <util/frame_pacing.h>
#include "renderer/vulkan/screen_renderer.h"
#include "renderer/vulkan/surface_capability_selection.h"

#include "renderer/vulkan/state.h"
#include "util/log.h"
#include "vkutil/vkutil.h"
#include "emucorev/shaders/vulkan_shader_chain.h"
#include "emucorev/shaders/shader_preset_bridge.h"
#if ECV_ORACLE
#include <ecv_lab.h>
#endif

#include <array>
#include <cstdint>
#include <cstring>
#ifdef __ANDROID__
#include <pthread.h>
#endif
#include <cmath>
#include <exception>

#ifdef _WIN32
#include <vulkan/vulkan_win32.h>
#elif defined(__APPLE__)
#include <vkutil/native_surface.h>
#include <vulkan/vulkan_metal.h>
#elif defined(__linux__) && !defined(__ANDROID__)
#if defined(HAVE_X11)
#include <vulkan/vulkan_xlib.h>
#if defined(VK_USE_PLATFORM_XCB_KHR)
#include <vulkan/vulkan_xcb.h>
#endif
#endif
#if defined(HAVE_WAYLAND)
#include <vulkan/vulkan_wayland.h>
#endif
#endif

#ifdef __ANDROID__
#include <config/standard_picture.h>
#include <hostio/hostio.h>
#include <sys/system_properties.h>
#include <vulkan/vulkan_android.h>
#endif

namespace renderer::vulkan {

namespace {

bool window_has_drawable_size(const VKState &state) {
    const auto *frame_host = static_cast<const renderer::State &>(state).frame;
    return frame_host->drawable_width() > 0 && frame_host->drawable_height() > 0;
}

} // namespace

#ifdef __ANDROID__
bool has_android_surface() {
    return hostio::window_present();
}
#endif

ScreenRenderer::ScreenRenderer(VKState &state)
    : state(state)
    , generator(state) {
}

bool ScreenRenderer::create() {
    if (this->surface) {
        state.instance.destroySurfaceKHR(this->surface);
        this->surface = nullptr;
    }

    auto *frame_host = static_cast<renderer::State &>(state).frame;

    const renderer::DisplayHandle display_handle = frame_host->handle();
    bool surface_created = false;

    if (const auto *handle = std::get_if<renderer::Win32DisplayHandle>(&display_handle)) {
#ifdef _WIN32
        vk::Win32SurfaceCreateInfoKHR create_info{};
        create_info.hinstance = GetModuleHandle(nullptr);
        create_info.hwnd = reinterpret_cast<HWND>(handle->hwnd);
        this->surface = state.instance.createWin32SurfaceKHR(create_info);
        surface_created = true;
#endif
    } else if (const auto *handle = std::get_if<renderer::MacOSDisplayHandle>(&display_handle)) {
#ifdef __APPLE__
        void *metal_layer = get_metal_layer_from_view(handle->view);
        if (!metal_layer) {
            LOG_ERROR("Failed to get CAMetalLayer from NSView");
            return false;
        }

        vk::MetalSurfaceCreateInfoEXT create_info{};
        create_info.pLayer = static_cast<const CAMetalLayer *>(metal_layer);
        this->surface = state.instance.createMetalSurfaceEXT(create_info);
        surface_created = true;
#endif
    } else if (const auto *handle = std::get_if<renderer::AndroidDisplayHandle>(&display_handle)) {
#ifdef __ANDROID__
        if (!handle->window) {
            LOG_WARN("The Android window is not ready yet; deferring Vulkan surface recreation");
            return false;
        }

        VkAndroidSurfaceCreateInfoKHR create_info{ VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR };
        create_info.window = static_cast<ANativeWindow *>(handle->window.get());
        const auto create_surface = reinterpret_cast<PFN_vkCreateAndroidSurfaceKHR>(
            state.instance.getProcAddr("vkCreateAndroidSurfaceKHR"));
        VkSurfaceKHR surface_handle = VK_NULL_HANDLE;
        if (!create_surface || create_surface(static_cast<VkInstance>(state.instance), &create_info, nullptr, &surface_handle) != VK_SUCCESS) {
            LOG_WARN("vkCreateAndroidSurfaceKHR failed");
            return false;
        }

        this->surface = surface_handle;
        surface_created = true;
#if ECV_LAB_PROF
        surfaces_made++;
#endif
#endif
    } else if (const auto *handle = std::get_if<renderer::WaylandDisplayHandle>(&display_handle)) {
#if defined(HAVE_WAYLAND)
        vk::WaylandSurfaceCreateInfoKHR create_info{};
        create_info.display = static_cast<struct wl_display *>(handle->display);
        create_info.surface = static_cast<struct wl_surface *>(handle->surface);
        this->surface = state.instance.createWaylandSurfaceKHR(create_info);
        surface_created = true;
#endif
    } else if (const auto *handle = std::get_if<renderer::X11DisplayHandle>(&display_handle)) {
#if defined(HAVE_X11)
        if (state.linux_surface_type == LinuxSurfaceType::Xlib && handle->display) {
            vk::XlibSurfaceCreateInfoKHR create_info{};
            create_info.dpy = static_cast<Display *>(handle->display);
            create_info.window = static_cast<Window>(handle->window);
            this->surface = state.instance.createXlibSurfaceKHR(create_info);
            surface_created = true;
        }
#if defined(VK_USE_PLATFORM_XCB_KHR)
        else if (state.linux_surface_type == LinuxSurfaceType::Xcb && handle->connection) {
            vk::XcbSurfaceCreateInfoKHR create_info{};
            create_info.connection = static_cast<xcb_connection_t *>(handle->connection);
            create_info.window = static_cast<xcb_window_t>(handle->window);
            this->surface = state.instance.createXcbSurfaceKHR(create_info);
            surface_created = true;
        }
#endif
#endif
    }

    if (!surface_created) {
        LOG_ERROR("Failed to create Vulkan surface from frame host");
        return false;
    }

    if (!this->surface) {
        LOG_ERROR("Failed to create Vulkan surface from native window handle");
        return false;
    }

    return true;
}

bool ScreenRenderer::setup() {
    const auto surface_formats = state.physical_device.getSurfaceFormatsKHR(surface);
    if (!select_surface_format(surface_formats, surface_format)) {
        LOG_ERROR("Vulkan surface reports no supported formats");
        return false;
    }

    // Probe every depth/stencil format a GXM surface can map to (attachment + sampled: the guest reads its depth as a texture)
    // and pick the host format of each GXM class from the features, see dsmodel::select_host_format.
    dsmodel::HostDsSupport ds_support;
    for (const vk::Format candidate : dsmodel::host_candidates)
        ds_support.set(candidate, dsmodel::format_usable(state.physical_device.getFormatProperties(candidate).optimalTilingFeatures));

    state.deep_stencil_use = dsmodel::select_combined_format(ds_support);
    if (state.deep_stencil_use == vk::Format::eUndefined) {
        // the spec guarantees D16 attachment + sampling; reaching this means a broken driver
        LOG_WARN_ONCE("Your device reports no usable depth/stencil format, using D16 anyway");
        state.deep_stencil_use = vk::Format::eD16Unorm;
    } else if (!dsmodel::host_has_stencil(state.deep_stencil_use)) {
        LOG_WARN_ONCE("Your device has no depth/stencil format with a stencil aspect: the stencil test of the guest is lost");
    } else {
        LOG_INFO_ONCE("Depth/stencil host format (combined): {}", vk::to_string(state.deep_stencil_use));
    }
    for (size_t i = 0; i < state.ds_class_format.size(); i++) {
        const vk::Format f = dsmodel::select_host_format(static_cast<dsmodel::DsClass>(i), ds_support);
        // nothing usable for this class (stencil class on a device without stencil): use the combined format
        state.ds_class_format[i] = f == vk::Format::eUndefined ? state.deep_stencil_use : f;
        LOG_INFO("Depth/stencil class {} -> {}", i, vk::to_string(state.ds_class_format[i]));
    }

    // Probe the host format of every colour surface format (attachment, sampling, blending), see colourmodel::select_host_format
    {
        std::array<std::pair<vk::Format, colourmodel::FormatSupport>, 24> probed{};
        size_t probed_count = 0;
        const auto supports = [&](const vk::Format format) {
            for (size_t i = 0; i < probed_count; i++)
                if (probed[i].first == format)
                    return probed[i].second;
            const vk::FormatFeatureFlags f = state.physical_device.getFormatProperties(format).optimalTilingFeatures;
            colourmodel::FormatSupport s;
            s.attach = (f & vk::FormatFeatureFlagBits::eColorAttachment) && (f & vk::FormatFeatureFlagBits::eSampledImage);
            s.blend = s.attach && (f & vk::FormatFeatureFlagBits::eColorAttachmentBlend);
            if (probed_count < probed.size())
                probed[probed_count++] = { format, s };
            return s;
        };
        for (size_t i = 0; i < colourmodel::fmt_count; i++) {
            const auto entry = colourmodel::select_host_format(static_cast<colourmodel::Fmt>(i), supports);
            state.gpu_caps.colour_format[i] = { static_cast<uint32_t>(entry.format), static_cast<uint8_t>(entry.repack), entry.blend_ok, entry.lossy, entry.forced };
            const colourmodel::Chain &chain = colourmodel::chain_of(static_cast<colourmodel::Fmt>(i));
            if (entry.format != chain.list[0].format || !entry.blend_ok || entry.forced)
                LOG_WARN("Colour surface format {}: host {}{}{}{}", i, vk::to_string(entry.format), entry.blend_ok ? "" : ", no blending on this format",
                    entry.lossy ? ", reduced precision" : "", entry.forced ? ", NOT supported by the device (primary format forced)" : "");
        }
    }

    // the swapchain below picks its present mode from the configured v-sync
    if (const int initial_vsync = state.pending_vsync.exchange(-1, std::memory_order_relaxed); initial_vsync >= 0)
        vsync_enabled = initial_vsync != 0;

    create_render_pass();

    if (!create_swapchain())
        return false;

    // these functions do not need to be called when the swapchain is resized
    create_surface_image();

    filter = std::make_unique<BilinearScreenFilter>(*this);
    filter->init();
    emucorev::shaders::registerScreenRenderer(this);

    start_present_thread();
    return true;
}

void ScreenRenderer::select_present_mode() {
    // v-sync on (the default): FIFO, one image per panel refresh, never drops or tears, which is what
    // an even frame cadence needs. v-sync off: the best mode that does not tear (mailbox), then the rest.
    frame_pacing::PresentModeSupport support;
    for (const auto &mode : state.physical_device.getSurfacePresentModesKHR(surface)) {
        support.mailbox |= mode == vk::PresentModeKHR::eMailbox;
        support.immediate |= mode == vk::PresentModeKHR::eImmediate;
        support.fifo_relaxed |= mode == vk::PresentModeKHR::eFifoRelaxed;
    }
    const vk::PresentModeKHR previous = present_mode;
#ifdef __ANDROID__
    constexpr bool allow_immediate = false; // IMMEDIATE exhausts the BufferQueue on Android
#else
    constexpr bool allow_immediate = true;
#endif
    bool effective_vsync = vsync_enabled;
#if ECV_ORACLE
    if (ecv::oracle::lab::uncapped_mode(state.vita_fs_path.string().c_str()))
        effective_vsync = false;
#endif
    switch (frame_pacing::choose_present_mode(effective_vsync, support, allow_immediate)) {
    case frame_pacing::PresentMode::Mailbox: present_mode = vk::PresentModeKHR::eMailbox; break;
    case frame_pacing::PresentMode::Immediate: present_mode = vk::PresentModeKHR::eImmediate; break;
    case frame_pacing::PresentMode::FifoRelaxed: present_mode = vk::PresentModeKHR::eFifoRelaxed; break;
    case frame_pacing::PresentMode::Fifo: present_mode = vk::PresentModeKHR::eFifo; break;
    }
    if (present_mode != previous)
        LOG_INFO("Present mode: {} (v-sync {})", vk::to_string(present_mode), vsync_enabled ? "on" : "off");
}

bool ScreenRenderer::create_swapchain() {
    select_present_mode();
    surface_capabilities = state.physical_device.getSurfaceCapabilitiesKHR(surface);
    SwapchainCapabilitiesSelection capabilities_selection;
    if (!select_swapchain_capabilities(surface_capabilities, !state.swapchain_storage_unsupported, capabilities_selection)) {
        LOG_ERROR("Vulkan surface has no supported swapchain capability combination");
        return false;
    }

    if (surface_capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
        extent = surface_capabilities.currentExtent;
    } else {
        auto *frame_host = static_cast<renderer::State &>(state).frame;
        extent.width = std::clamp<uint32_t>(static_cast<uint32_t>(frame_host->drawable_width()), surface_capabilities.minImageExtent.width, surface_capabilities.maxImageExtent.width);
        extent.height = std::clamp<uint32_t>(static_cast<uint32_t>(frame_host->drawable_height()), surface_capabilities.minImageExtent.height, surface_capabilities.maxImageExtent.height);
    }

    if (extent.width == 0 || extent.height == 0)
        return false;

    // Pre-rotation: the surface reports its current extent in the window's orientation and the rotation
    // between that and the panel as currentTransform.
    created_surface_transform = surface_capabilities.currentTransform;
    {
        frame_pacing::PreRotation current = frame_pacing::PreRotation::None;
        switch (surface_capabilities.currentTransform) {
        case vk::SurfaceTransformFlagBitsKHR::eRotate90: current = frame_pacing::PreRotation::Rotate90; break;
        case vk::SurfaceTransformFlagBitsKHR::eRotate180: current = frame_pacing::PreRotation::Rotate180; break;
        case vk::SurfaceTransformFlagBitsKHR::eRotate270: current = frame_pacing::PreRotation::Rotate270; break;
        default: break;
        }
        const auto &caps = surface_capabilities;
        pre_rotation = frame_pacing::choose_pre_rotation(current,
            static_cast<bool>(caps.supportedTransforms & caps.currentTransform), { extent.width, extent.height },
            { caps.minImageExtent.width, caps.minImageExtent.height }, { caps.maxImageExtent.width, caps.maxImageExtent.height });
        if (pre_rotation != frame_pacing::PreRotation::None && !create_pre_rotation_pipeline())
            pre_rotation = frame_pacing::PreRotation::None;
        const frame_pacing::Extent presented = frame_pacing::pre_rotated_extent(pre_rotation, { extent.width, extent.height });
        swapchain_extent = vk::Extent2D{ presented.width, presented.height };
        if (current != frame_pacing::PreRotation::None && pre_rotation == frame_pacing::PreRotation::None)
            LOG_WARN("Present: surface rotation {} left to the presentation engine", vk::to_string(caps.currentTransform));
    }

    swapchain_size = surface_capabilities.minImageCount + 1;
    if (surface_capabilities.maxImageCount != 0)
        swapchain_size = std::min(swapchain_size, surface_capabilities.maxImageCount);

    // Create Swapchain
    {
        const vk::ImageUsageFlags surface_usage = capabilities_selection.image_usage;
        support_swapchain_transfer_dst = capabilities_selection.transfer_dst;
        swapchain_has_storage = capabilities_selection.storage;

        const vk::SurfaceTransformFlagBitsKHR pre_transform = pre_rotation != frame_pacing::PreRotation::None
            ? surface_capabilities.currentTransform
            : capabilities_selection.pre_transform;
        LOG_WARN("swapchain: format={} colorspace={} extent={}x{} image={}x{} supportedUsage=0x{:X} chosenUsage=0x{:X} images={} currentTransform={} usedTransform={}",
            vk::to_string(surface_format.format), vk::to_string(surface_format.colorSpace), extent.width, extent.height,
            swapchain_extent.width, swapchain_extent.height,
            static_cast<uint32_t>(surface_capabilities.supportedUsageFlags), static_cast<uint32_t>(surface_usage),
            swapchain_size, vk::to_string(surface_capabilities.currentTransform),
            vk::to_string(pre_transform));

        vk::SwapchainCreateInfoKHR swapchain_info{
            .surface = surface,
            .minImageCount = swapchain_size,
            .imageFormat = surface_format.format,
            .imageColorSpace = surface_format.colorSpace,
            .imageExtent = swapchain_extent,
            .imageArrayLayers = 1,
            .imageUsage = surface_usage,
            .imageSharingMode = vk::SharingMode::eExclusive,
            .preTransform = pre_transform,
            .compositeAlpha = capabilities_selection.composite_alpha,
            .presentMode = present_mode,
            .clipped = true,
        };

        swapchain = state.device.createSwapchainKHR(swapchain_info);
    }

    // Get Swapchain Images
    swapchain_images = state.device.getSwapchainImagesKHR(swapchain);
    swapchain_size = swapchain_images.size();
    if (pre_rotation != frame_pacing::PreRotation::None) {
        // the screen passes render into window-orientation images; the swapchain images are only presented
        present_images = std::move(swapchain_images);
        if (!create_pre_rotation_targets(capabilities_selection.image_usage))
            return false;
    }

    // Get Image views
    swapchain_views.resize(swapchain_size);
    for (uint32_t i = 0; i < swapchain_size; i++) {
        vk::ImageViewCreateInfo view_info{
            .image = swapchain_images[i],
            .viewType = vk::ImageViewType::e2D,
            .format = surface_format.format,
            .components = vkutil::default_comp_mapping,
            .subresourceRange = vkutil::color_subresource_range
        };

        swapchain_views[i] = state.device.createImageView(view_info);
    }

    swapchain_framebuffers.resize(swapchain_size);
    for (uint32_t i = 0; i < swapchain_size; i++) {
        vk::FramebufferCreateInfo fb_info{
            .renderPass = default_render_pass,
            .width = extent.width,
            .height = extent.height,
            .layers = 1
        };
        fb_info.setAttachments(swapchain_views[i]);

        swapchain_framebuffers[i] = state.device.createFramebuffer(fb_info);
    }

    if (filter) {
        if (command_buffers.size() < swapchain_size) {
            // if the swapchain size increased, we need to reset the filter
            std::string filter_name{ filter->get_name() };
            filter.reset();
            set_filter(filter_name);
        } else {
            filter->on_resize();
        }
    }

    create_layout_sync();
    return true;
}

void ScreenRenderer::destroy_swapchain() {
    for (vk::Framebuffer framebuffer : swapchain_framebuffers)
        state.device.destroy(framebuffer);
    swapchain_framebuffers.clear();

    for (vk::ImageView view : swapchain_views)
        state.device.destroy(view);
    swapchain_views.clear();
    destroy_pre_rotation_targets();

    if (swapchain) {
        state.device.destroySwapchainKHR(swapchain);
        swapchain = nullptr;
    }
}

void ScreenRenderer::cleanup() {
    emucorev::shaders::unregisterScreenRenderer(this);
    stop_present_thread();
    state.wait_device_idle();

    shader_chain.destroy();
    filter.reset();
    generator.destroy();

    for (auto &img : vita_surface)
        img.destroy();
    vita_surface.clear();

    for (auto &staging : vita_surface_staging)
        staging.destroy();
    vita_surface_staging.clear();

    for (vk::Framebuffer fb : swapchain_framebuffers)
        state.device.destroy(fb);
    swapchain_framebuffers.clear();

    state.device.destroy(default_render_pass);
    default_render_pass = nullptr;
    state.device.destroy(post_filter_render_pass);
    post_filter_render_pass = nullptr;

#ifdef __ANDROID__
    state.device.destroy(stock_adreno_pass);
    stock_adreno_pass = nullptr;
#endif

    for (vk::ImageView view : swapchain_views)
        state.device.destroy(view);
    swapchain_views.clear();
    destroy_pre_rotation_targets();
    destroy_pre_rotation_pipeline();

    state.device.destroy(swapchain);
    swapchain = nullptr;

    for (vk::Fence fence : fences) {
        if (fence)
            state.device.destroy(fence);
    }
    fences.clear();

    // the threads that looked at them are gone
    for (vk::Fence &fence : release_fences) {
        if (fence)
            state.device.destroy(std::exchange(fence, vk::Fence()));
    }

    for (vk::Semaphore semaphore : image_acquired_semaphores) {
        if (semaphore)
            state.device.destroy(semaphore);
    }
    image_acquired_semaphores.clear();

    for (vk::Semaphore semaphore : image_ready_semaphores) {
        if (semaphore)
            state.device.destroy(semaphore);
    }
    image_ready_semaphores.clear();

    command_buffers.clear();

    state.instance.destroy(surface);
    surface = nullptr;
}

// Bounded so a stalled presentation engine cannot block the render thread forever: the waits below
// are retried until they succeed or the session is aborted.
static constexpr uint64_t next_image_timeout = 100'000'000ULL; // 100 ms
// A swapchain that gives no image for this long (3 s) will not give one any more: a new surface takes its place.
static constexpr int acquire_waits_before_new_surface = 30;

void ScreenRenderer::replace_surface(const char *reason) {
    need_rebuild = true;
    need_surface_recreate = true;
    rebuild_reason = reason;
}

void ScreenRenderer::take_release_slot() {
    release_slot.reset();
    if (state.gpu_request_reader_count.load(std::memory_order_relaxed) == 0)
        return;
    const auto slot = release_slots.take([&](const size_t i) { return state.device.getFenceStatus(release_fences[i]) == vk::Result::eSuccess; });
    if (!slot)
        return;
    if (!release_fences[slot->index])
        release_fences[slot->index] = state.device.createFence({});
    else if (slot->used)
        state.device.resetFences(release_fences[slot->index]);
    release_slot = slot->index;
}

bool ScreenRenderer::acquire_swapchain_image() {
    if (!window_has_drawable_size(state)) {
        need_rebuild = true;
        current_cmd_buffer = nullptr;
        swapchain_image_idx = 0xDEADBEAF;
        return false;
    }

    vk::Result acquire_result = vk::Result::eErrorOutOfDateKHR;

    // vkAcquireNextImageKHR and vkQueuePresentKHR both need the swapchain externally synchronised, and
    // with minImageCount + 1 images the next image may only become available once the previous one is
    // presented: the previous present finishes first. The present thread overlaps it with everything
    // the render thread does between swap_window() and this acquire (the next guest frame).
    drain_present();
    // outcome of the last present made by the present thread
    if (const int async_result = present_async_result.exchange(0, std::memory_order_acquire); async_result != 0)
        handle_present_result(static_cast<vk::Result>(async_result));

    current_frame++;
    if (current_frame == swapchain_size + 1)
        current_frame = 0;

    if (!ensure_swapchain()) {
        current_cmd_buffer = nullptr;
        swapchain_image_idx = 0xDEADBEAF;
        return false;
    }

    if (swapchain) {
        int waits = 0;
        take_release_slot();
        const vk::Fence released = release_slot ? release_fences[*release_slot] : vk::Fence();
        const auto asked = std::chrono::steady_clock::now();
        do {
            acquire_result = state.device.acquireNextImageKHR(swapchain,
                next_image_timeout, image_acquired_semaphores[current_frame], released, &swapchain_image_idx);
            // a timeout leaves the semaphore unsignaled, so retrying with it is valid
        } while (acquire_result == vk::Result::eTimeout && ++waits < acquire_waits_before_new_surface && !state.render_abort.load(std::memory_order_relaxed));
        image_wait += std::chrono::steady_clock::now() - asked;
        if (acquire_result == vk::Result::eTimeout && waits >= acquire_waits_before_new_surface)
            replace_surface("acquire: no image comes back");
    }

    const bool has_acquired_image = acquire_result == vk::Result::eSuccess || acquire_result == vk::Result::eSuboptimalKHR;
    if (!has_acquired_image)
        release_slot.reset(); // its fence was not handed over
    else if (release_slot)
        release_slots.arm(*release_slot);
    if (!has_acquired_image) {
        if (acquire_result == vk::Result::eTimeout || acquire_result == vk::Result::eNotReady) {
            current_cmd_buffer = nullptr;
            swapchain_image_idx = 0xDEADBEAF;
            return false;
        }
        if (acquire_result == vk::Result::eErrorOutOfDateKHR
            || acquire_result == vk::Result::eErrorSurfaceLostKHR) {
            need_rebuild = true;
            rebuild_reason = acquire_result == vk::Result::eErrorOutOfDateKHR ? "acquire: out of date" : "acquire: surface lost";
            need_surface_recreate = acquire_result == vk::Result::eErrorSurfaceLostKHR;
        } else {
            LOG_WARN("Failed to get next image. Error: {}", vk::to_string(acquire_result));
            replace_surface("acquire: error"); // staying with it would leave the screen black for the rest of the session
        }

        current_cmd_buffer = nullptr;
        swapchain_image_idx = 0xDEADBEAF;
        return false;
    }

    if (acquire_result == vk::Result::eSuboptimalKHR && surface_transform_changed()) {
        need_rebuild = true;
        rebuild_reason = "suboptimal: surface rotation changed";
    } else if (acquire_result == vk::Result::eSuboptimalKHR && note_size_mismatch(!surface_matches_window_size())) {
        need_rebuild = true;
        rebuild_reason = "suboptimal + persistent size mismatch";
    }

    // wait for the previous frame using this image to finish
    vk::Result result;
    do {
        result = state.device.waitForFences(fences[swapchain_image_idx], VK_TRUE, next_image_timeout);
    } while (result == vk::Result::eTimeout && !state.render_abort.load(std::memory_order_relaxed));
    if (result != vk::Result::eSuccess) {
        if (result != vk::Result::eTimeout)
            LOG_ERROR("Could not wait for fences: {}", vk::to_string(result));
        // The image was acquired and its semaphore is signaled but will never be waited on. Reusing that
        // semaphore (or the frame index) would signal it twice, so drop the whole swapchain: it is
        // rebuilt (images and semaphores recreated) before the next acquire.
        if (release_slot)
            release_slots.let_go(*std::exchange(release_slot, std::nullopt));
        need_rebuild = true;
        rebuild_reason = "acquire: fence wait failed";
        current_cmd_buffer = nullptr;
        swapchain_image_idx = 0xDEADBEAF;
        return false;
    }
    state.device.resetFences(fences[swapchain_image_idx]);

    // begin the render command
    current_cmd_buffer = command_buffers[swapchain_image_idx];
    current_cmd_buffer.reset();

    {
        vk::CommandBufferBeginInfo begin_info{
            .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit
        };
        current_cmd_buffer.begin(begin_info);
    }

    return true;
}

void ScreenRenderer::begin_default_render_pass() {
    vk::RenderPassBeginInfo pass_info{
        .renderPass = default_render_pass,
        .framebuffer = swapchain_framebuffers[swapchain_image_idx],
        .renderArea = {
            .offset = { 0, 0 },
            .extent = extent }
    };
    vk::ClearValue clear_color{
        .color = { std::array<float, 4>{ 0.0f, 0.0f, 0.0f, 1.0f } }
    };
    pass_info.setClearValues(clear_color);
    current_cmd_buffer.beginRenderPass(pass_info, vk::SubpassContents::eInline);
}

#if ECV_LAB_PROF && defined(__ANDROID__)
// lab: `setprop debug.ecv.black N`, a screen that stays black for the watch of the shell (PictureWatch.kt) to notice.
// 1 until a new surface is made, 2 with a custom driver, 3 with the settings of the user, 4 always
static bool lab_black(const VKState &state, const int surfaces_made) {
    static const int mode = [] {
        char text[PROP_VALUE_MAX]{};
        return __system_property_get("debug.ecv.black", text) > 0 ? text[0] - '0' : 0;
    }();
    switch (mode) {
    case 1: return surfaces_made < 2;
    case 2: return state.custom_driver;
    case 3: return !config::standard_picture_wanted.load(std::memory_order_relaxed);
    case 4: return true;
    default: return false;
    }
}
#endif

void ScreenRenderer::render(vk::ImageView image_view, vk::ImageLayout layout, const Viewport &viewport,
    const emucorev::shaders::ShaderChainImage *shader_source) {
    if (swapchain_image_idx == ~0 && !acquire_swapchain_image())
        return;

#if ECV_LAB_PROF && defined(__ANDROID__)
    if (lab_black(state, surfaces_made)) {
        begin_default_render_pass();
        return;
    }
#endif

    std::string shader_error;
    const bool shader_chain_ready = shader_chain.applyPending(
        static_cast<VkInstance>(state.instance),
        static_cast<VkPhysicalDevice>(state.physical_device),
        static_cast<VkDevice>(state.device),
        static_cast<VkQueue>(state.general_queue),
        VULKAN_HPP_DEFAULT_DISPATCHER.vkGetInstanceProcAddr,
        [this] {
            state.wait_device_idle();
            return std::unique_lock<std::mutex>(state.present_queue_mutex);
        },
        shader_error);
    if (!shader_error.empty())
        LOG_ERROR("RetroArch shader preset could not be loaded: {}", shader_error);

    const bool source_is_full_rgba_frame = shader_source && shader_source->image
        && shader_source->format == VK_FORMAT_R8G8B8A8_UNORM
        && viewport.offset_x == 0 && viewport.offset_y == 0
        && viewport.width == viewport.texture_width && viewport.height == viewport.texture_height;
    if (shader_chain_ready && source_is_full_rgba_frame) {
        // Librashader records the complete multi-pass chain outside a render pass. Clear
        // first so aspect-preserving output retains the same black letterbox as built-in
        // filters, then provide the acquired swapchain image as the final pass target.
        begin_default_render_pass();
        current_cmd_buffer.endRenderPass();

        const vk::Image source_image{ shader_source->image };
        const vk::Image target_image = swapchain_images[swapchain_image_idx];
        const auto source_read_layout = vk::ImageLayout::eShaderReadOnlyOptimal;
        namespace sync = vkutil::sync;
        const vk::ImageSubresourceRange whole_color{ vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1 };
        // the source image is owned by the caller (its layout arrives as a parameter): explicit barrier through the emitter
        if (layout != source_read_layout) {
            const bool general = layout == vk::ImageLayout::eGeneral;
            sync::explicit_barrier(current_cmd_buffer, source_image, whole_color,
                { general ? sync::S::eAllCommands : sync::Stage{}, sync::S::eFragmentShader,
                    general ? sync::A::eMemoryWrite | sync::A::eMemoryRead : sync::Access{}, sync::A::eShaderRead, layout, source_read_layout, true });
        }

        sync::explicit_barrier(current_cmd_buffer, target_image, whole_color,
            { sync::Stage{}, sync::S::eColorAttachmentOutput, sync::Access{}, sync::A::eColorAttachmentRead | sync::A::eColorAttachmentWrite,
                vk::ImageLayout::ePresentSrcKHR, vk::ImageLayout::eColorAttachmentOptimal, true });

        const vk::Viewport viewport_rect = display_viewport();
        emucorev::shaders::ShaderChainImage target{
            static_cast<VkImage>(target_image),
            static_cast<VkFormat>(surface_format.format),
            extent.width,
            extent.height
        };
        const emucorev::shaders::ShaderChainViewport output_view{
            viewport_rect.x,
            viewport_rect.y,
            static_cast<uint32_t>(std::lround(viewport_rect.width)),
            static_cast<uint32_t>(std::lround(viewport_rect.height))
        };
        const bool shader_rendered = shader_chain.frame(
            static_cast<VkCommandBuffer>(current_cmd_buffer), *shader_source, target, output_view, shader_error);

        if (layout != source_read_layout) {
            const bool general = layout == vk::ImageLayout::eGeneral;
            sync::explicit_barrier(current_cmd_buffer, source_image, whole_color,
                { sync::S::eFragmentShader, general ? sync::S::eAllCommands : sync::Stage{}, sync::A::eShaderRead,
                    general ? sync::A::eMemoryRead | sync::A::eMemoryWrite : sync::Access{}, source_read_layout, layout, true });
        }

        if (shader_rendered) {
            sync::explicit_barrier(current_cmd_buffer, target_image, whole_color,
                { sync::S::eColorAttachmentOutput, sync::S::eColorAttachmentOutput, sync::A::eColorAttachmentWrite,
                    sync::A::eColorAttachmentRead | sync::A::eColorAttachmentWrite, vk::ImageLayout::eColorAttachmentOptimal,
                    vk::ImageLayout::eGeneral, true });
            vk::RenderPassBeginInfo pass_info{
                .renderPass = post_filter_render_pass,
                .framebuffer = swapchain_framebuffers[swapchain_image_idx],
                .renderArea = { .offset = { 0, 0 }, .extent = extent }
            };
            current_cmd_buffer.beginRenderPass(pass_info, vk::SubpassContents::eInline);
        } else {
            LOG_ERROR("RetroArch shader frame failed; using the selected built-in screen filter: {}", shader_error);
            begin_default_render_pass();
            filter->render(false, image_view, layout, viewport);
        }

#ifdef __ANDROID__
        const bool keep_single_pass = state.mapping_method == MappingMethod::PageTable
            || state.mapping_method == MappingMethod::NativeBuffer;
        if (state.present_gui_in_own_pass && !keep_single_pass) {
            current_cmd_buffer.endRenderPass();
            vk::RenderPassBeginInfo stock_pass_info{
                .renderPass = stock_adreno_pass,
                .framebuffer = swapchain_framebuffers[swapchain_image_idx],
                .renderArea = { .offset = { 0, 0 }, .extent = extent }
            };
            current_cmd_buffer.beginRenderPass(stock_pass_info, vk::SubpassContents::eInline);
        }
#endif
        return;
    }

    // we need to apply the screen filter at the right moment (before or after we start the render pass depending on it)
    filter->render(true, image_view, layout, viewport);

    const auto render_pass = filter->need_post_processing_render_pass() ? post_filter_render_pass : default_render_pass;
    vk::RenderPassBeginInfo pass_info{
        .renderPass = render_pass,
        .framebuffer = swapchain_framebuffers[swapchain_image_idx],
        .renderArea = {
            .offset = { 0, 0 },
            .extent = extent }
    };
    vk::ClearValue clear_color{
        .color = { std::array<float, 4>{ 0.0f, 0.0f, 0.0f, 1.0f } }
    };
    pass_info.setClearValues(clear_color);
    current_cmd_buffer.beginRenderPass(pass_info, vk::SubpassContents::eInline);

    filter->render(false, image_view, layout, viewport);

#ifdef __ANDROID__
    // stock adreno driver bug
    // if there is too much load on the GPU, it just drops any render pass with ImGui graphics in it....
    // I still don't know exactly why
    // so as a partial fix, render the gui and screen in different render passes
    const bool keep_single_pass = state.mapping_method == MappingMethod::PageTable
        || state.mapping_method == MappingMethod::NativeBuffer;
    if (state.present_gui_in_own_pass && !keep_single_pass) {
        current_cmd_buffer.endRenderPass();
        pass_info.renderPass = stock_adreno_pass;
        current_cmd_buffer.beginRenderPass(pass_info, vk::SubpassContents::eInline);
    }
#endif
}

vk::Viewport ScreenRenderer::display_viewport() const {
    vk::Viewport viewport{};
    const float window_aspect = static_cast<float>(extent.width) / extent.height;
    constexpr float vita_aspect = static_cast<float>(DEFAULT_RES_WIDTH) / DEFAULT_RES_HEIGHT;
    if (state.stretch_the_display_area) {
        viewport.width = static_cast<float>(extent.width);
        viewport.height = static_cast<float>(extent.height);
        viewport.x = 0.0f;
        viewport.y = 0.0f;
    } else if (window_aspect > vita_aspect) {
        viewport.width = extent.height * vita_aspect;
        viewport.height = static_cast<float>(extent.height);
        viewport.x = (extent.width - viewport.width) / 2.0f;
        viewport.y = 0.0f;
    } else {
        viewport.width = static_cast<float>(extent.width);
        viewport.height = extent.width / vita_aspect;
        viewport.x = 0.0f;
        viewport.y = (extent.height - viewport.height) / 2.0f;
    }
    return viewport;
}

bool ScreenRenderer::swap_window() {
    if (!current_cmd_buffer) {
        swapchain_image_idx = ~0;
        return false;
    }

    // first submit the command buffer. The submit always happens, even when the present below is dropped
    // (rebuild pending, failed present): the frame's GPU work and its fence never depend on the present.
    current_cmd_buffer.endRenderPass();
    if (pre_rotation != frame_pacing::PreRotation::None)
        record_pre_rotation();
    current_cmd_buffer.end();
    vk::SubmitInfo submit_info{};
    std::array<vk::Semaphore, 1> wait_semaphores = { image_acquired_semaphores[current_frame] };
    std::array<vk::PipelineStageFlags, 1> dst_masks
        = { vk::PipelineStageFlagBits::eColorAttachmentOutput | vk::PipelineStageFlagBits::eTransfer };
    submit_info.setWaitSemaphores(wait_semaphores);
    submit_info.setWaitDstStageMask(dst_masks);
    submit_info.setSignalSemaphores(image_ready_semaphores[swapchain_image_idx]);
    submit_info.setCommandBuffers(current_cmd_buffer);
    state.general_queue.submit(submit_info, fences[swapchain_image_idx]);
    if (const auto slot = std::exchange(release_slot, std::nullopt); slot && !state.request_queue.try_push(DisplayReleaseRequest{ release_fences[*slot], &release_slots, *slot }))
        release_slots.let_go(*slot);

    PresentRequest request{ swapchain, swapchain_image_idx, image_ready_semaphores[swapchain_image_idx] };
    request.seen_at = std::exchange(present_at, 0);
    request.learns = std::exchange(present_learns, false);
    if (const auto delay = std::exchange(present_delay, std::chrono::nanoseconds{ 0 }); delay.count() > 0 && !request.seen_at)
        request.not_before = std::chrono::steady_clock::now() + delay;
    swapchain_image_idx = ~0;
    current_cmd_buffer = nullptr;

    if (present_thread.joinable()) {
        // hand the present to the present thread; its outcome is applied on the next acquire
        std::unique_lock<std::mutex> lock(present_mutex);
        present_cv.wait(lock, [this] { return !present_pending.has_value(); });
        present_pending = request;
        lock.unlock();
        present_cv.notify_all();
        return true;
    }
    return handle_present_result(present_now(request));
}

// The time is read on CLOCK_MONOTONIC, the steady clock of Android. Only a queue that shows every picture can keep one back.
bool ScreenRenderer::takes_times() const {
#ifdef __ANDROID__
    return state.support_display_timing && present_thread.joinable() && present_mode == vk::PresentModeKHR::eFifo;
#else
    return false;
#endif
}

vk::Result ScreenRenderer::present_now(const PresentRequest &request) {
    vk::PresentInfoKHR present_info{
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &request.wait_semaphore,
        .swapchainCount = 1,
        .pSwapchains = &request.swapchain,
        .pImageIndices = &request.image_index,
    };
    const vk::PresentTimeGOOGLE time{ .presentID = request.learns ? 1u : 0u, .desiredPresentTime = static_cast<uint64_t>(request.seen_at) };
    const vk::PresentTimesInfoGOOGLE times{ .swapchainCount = 1, .pTimes = &time };
    if (request.seen_at)
        present_info.pNext = &times;
    const std::lock_guard<std::mutex> lock(state.present_queue_mutex);
    return state.present_queue.presentKHR(&present_info);
}

void ScreenRenderer::learn_lead(vk::SwapchainKHR from) {
    if (refresh_of != from) {
        vk::RefreshCycleDurationGOOGLE refresh{};
        if (state.device.getRefreshCycleDurationGOOGLE(from, &refresh) != vk::Result::eSuccess)
            return;
        refresh_ns = static_cast<int64_t>(refresh.refreshDuration);
        refresh_of = from;
    }
    std::array<vk::PastPresentationTimingGOOGLE, 16> past;
    uint32_t count = static_cast<uint32_t>(past.size());
    const vk::Result result = state.device.getPastPresentationTimingGOOGLE(from, &count, past.data());
    if (result != vk::Result::eSuccess && result != vk::Result::eIncomplete)
        return;
    for (uint32_t i = 0; i < count; i++) {
        if (past[i].presentID != 1)
            continue;
        lead.shown(static_cast<int64_t>(past[i].desiredPresentTime), static_cast<int64_t>(past[i].actualPresentTime), static_cast<int64_t>(past[i].presentMargin), refresh_ns);
#if ECV_LAB_PROF
        static int shown = 0;
        if (++shown % 150 == 0)
            LOG_LAB("ECVFRAMEGEN lead {} us, seen {} us after its time, {} us to spare, refresh {} us", lead.get() / 1000,
                (static_cast<int64_t>(past[i].actualPresentTime) - static_cast<int64_t>(past[i].desiredPresentTime)) / 1000, past[i].presentMargin / 1000, refresh_ns / 1000);
#endif
    }
    present_lead.store(lead.get(), std::memory_order_relaxed);
}

bool ScreenRenderer::handle_present_result(vk::Result result) {
    if (result == vk::Result::eSuboptimalKHR) {
        if (surface_transform_changed()) {
            need_rebuild = true;
            rebuild_reason = "present: surface rotation changed";
        } else if (note_size_mismatch(!surface_matches_window_size())) {
            need_rebuild = true;
            rebuild_reason = "present: suboptimal + persistent size mismatch";
        }
    } else if (result == vk::Result::eErrorOutOfDateKHR || result == vk::Result::eErrorSurfaceLostKHR) {
        need_rebuild = true;
        rebuild_reason = result == vk::Result::eErrorOutOfDateKHR ? "present: out of date" : "present: surface lost";
        need_surface_recreate = result == vk::Result::eErrorSurfaceLostKHR;
    } else if (result != vk::Result::eSuccess) {
        LOG_ERROR("Could not present: {}", vk::to_string(result));
        replace_surface("present: error");
        return false;
    }
    return result == vk::Result::eSuccess || result == vk::Result::eSuboptimalKHR;
}

void ScreenRenderer::start_present_thread() {
    // Capability driven: a second queue of the general family exists. With a single queue every submit and
    // present would have to be serialised against the render thread, which buys nothing.
    if (present_thread.joinable())
        return;
    if (state.present_queue == state.general_queue) {
        LOG_WARN("Present: on the render thread (the general queue family has a single queue)");
        return;
    }
    present_quit = false;
    present_thread = std::thread([this] { present_thread_main(); });
    LOG_WARN("Present: dedicated present thread on queue 1 of family {}", state.general_family_index);
}

void ScreenRenderer::stop_present_thread() {
    if (!present_thread.joinable())
        return;
    drain_present();
    {
        const std::lock_guard<std::mutex> lock(present_mutex);
        present_quit = true;
    }
    present_cv.notify_all();
    present_thread.join();
}

void ScreenRenderer::drain_present() {
    if (!present_thread.joinable())
        return;
    std::unique_lock<std::mutex> lock(present_mutex);
    present_hurry = true;
    present_cv.notify_all();
    present_cv.wait(lock, [this] { return !present_pending.has_value() && !present_busy; });
    present_hurry = false;
}

void ScreenRenderer::present_thread_main() {
#ifdef __ANDROID__
    pthread_setname_np(pthread_self(), "ecv-present");
#endif
    std::unique_lock<std::mutex> lock(present_mutex);
    for (;;) {
        present_cv.wait(lock, [this] { return present_pending.has_value() || present_quit; });
        if (!present_pending.has_value())
            return;
        const PresentRequest request = *present_pending;
        present_pending.reset();
        present_busy = true;
        present_cv.notify_all();
        if (request.not_before != std::chrono::steady_clock::time_point{})
            present_cv.wait_until(lock, request.not_before, [this] { return present_hurry || present_quit; });
        lock.unlock();

        const vk::Result result = present_now(request);
        if (request.learns && result == vk::Result::eSuccess)
            learn_lead(request.swapchain);
        if (result != vk::Result::eSuccess)
            present_async_result.store(static_cast<int>(result), std::memory_order_release);

        lock.lock();
        present_busy = false;
        present_cv.notify_all();
    }
}

void ScreenRenderer::set_filter(const std::string_view &filter) {
    if (this->filter && filter == this->filter->get_name())
        return;

    this->filter.reset();
    if (filter == "FSR")
        this->filter = std::make_unique<FSRScreenFilter>(*this);
    else if (filter == "FXAA")
        this->filter = std::make_unique<FXAAScreenFilter>(*this);
    else if (filter == "Bicubic")
        this->filter = std::make_unique<BicubicScreenFilter>(*this);
    else if (filter == "Nearest")
        this->filter = std::make_unique<NearestScreenFilter>(*this);
    else
        this->filter = std::make_unique<BilinearScreenFilter>(*this);

    this->filter->init();
}

void ScreenRenderer::set_retroarch_shader_preset(std::string absolute_path) {
    shader_chain.requestPreset(std::move(absolute_path));
}

void ScreenRenderer::set_retroarch_shader_parameter(std::string name, float value) {
    shader_chain.setParameter(std::move(name), value);
}

void ScreenRenderer::clear_retroarch_shader_parameters() {
    shader_chain.clearParameters();
}

std::string ScreenRenderer::retroarch_shader_error() const {
    return shader_chain.lastError();
}

void ScreenRenderer::create_layout_sync() {
    if (command_buffers.size() >= swapchain_size)
        return;

    const uint32_t previous_size = command_buffers.size();
    const uint32_t to_add = swapchain_size - previous_size;

    vk::CommandBufferAllocateInfo cmd_buffer_info{
        .commandPool = state.general_command_pool,
        .level = vk::CommandBufferLevel::ePrimary,
        .commandBufferCount = to_add
    };
    auto new_cmd_buffers = state.device.allocateCommandBuffers(cmd_buffer_info);
    command_buffers.insert(command_buffers.end(), new_cmd_buffers.begin(), new_cmd_buffers.end());

    // create fences (in signaled state) and semaphores
    vk::FenceCreateInfo fence_info{
        .flags = vk::FenceCreateFlagBits::eSignaled
    };
    fences.resize(swapchain_size);

    // add one more semaphore for synchronisation reasons
    image_acquired_semaphores.resize(swapchain_size + 1);
    image_ready_semaphores.resize(swapchain_size + 1);
    for (uint32_t i = previous_size; i <= swapchain_size; i++) {
        if (i != swapchain_size)
            fences[i] = state.device.createFence(fence_info);

        image_acquired_semaphores[i] = state.device.createSemaphore({});
        image_ready_semaphores[i] = state.device.createSemaphore({});
    }
}

void ScreenRenderer::create_render_pass() {
    vk::AttachmentDescription color_attachment{
        .format = surface_format.format,
        .samples = vk::SampleCountFlagBits::e1,
        .loadOp = vk::AttachmentLoadOp::eClear,
        .storeOp = vk::AttachmentStoreOp::eStore,
        .stencilLoadOp = vk::AttachmentLoadOp::eDontCare,
        .stencilStoreOp = vk::AttachmentStoreOp::eDontCare,
        .initialLayout = vk::ImageLayout::eUndefined,
        .finalLayout = vk::ImageLayout::ePresentSrcKHR
    };
    vk::AttachmentReference attachment_ref{
        .attachment = 0,
        .layout = vk::ImageLayout::eColorAttachmentOptimal
    };
    vk::SubpassDescription subpass{
        .pipelineBindPoint = vk::PipelineBindPoint::eGraphics
    };
    subpass.setColorAttachments(attachment_ref);

    std::array<vk::SubpassDependency, 2> dependencies{ {
        vk::SubpassDependency{
            .srcSubpass = VK_SUBPASS_EXTERNAL,
            .dstSubpass = 0,
            .srcStageMask = vk::PipelineStageFlagBits::eColorAttachmentOutput | vk::PipelineStageFlagBits::eComputeShader,
            .dstStageMask = vk::PipelineStageFlagBits::eColorAttachmentOutput,
            .srcAccessMask = vk::AccessFlags(),
            // don't forget blending
            .dstAccessMask = vk::AccessFlagBits::eColorAttachmentRead | vk::AccessFlagBits::eColorAttachmentWrite
        },
        // Explicit outgoing tile-flush dependency: required on some Mali drivers (e.g., MediaTek Dimensity)
        // when subsequent pre-rotation or transfer reads consume the pass output.
        vk::SubpassDependency{
            .srcSubpass = 0,
            .dstSubpass = VK_SUBPASS_EXTERNAL,
            .srcStageMask = vk::PipelineStageFlagBits::eColorAttachmentOutput,
            .dstStageMask = vk::PipelineStageFlagBits::eFragmentShader | vk::PipelineStageFlagBits::eTransfer | vk::PipelineStageFlagBits::eBottomOfPipe,
            .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
            .dstAccessMask = vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eTransferRead
        },
    } };

    vk::RenderPassCreateInfo pass_info{};
    pass_info.setAttachments(color_attachment);
    pass_info.setSubpasses(subpass);
    pass_info.setDependencies(dependencies);

    default_render_pass = state.device.createRenderPass(pass_info);

    // renderpass after post processing filter
    color_attachment
        .setLoadOp(vk::AttachmentLoadOp::eLoad)
        .setInitialLayout(vk::ImageLayout::eGeneral);
    post_filter_render_pass = state.device.createRenderPass(pass_info);

    if (state.present_gui_in_own_pass) {
        // used to fix an adreno driver bug
        color_attachment.setInitialLayout(vk::ImageLayout::ePresentSrcKHR);
        stock_adreno_pass = state.device.createRenderPass(pass_info);
    }
}

void ScreenRenderer::create_surface_image() {
    // a swapchain that is made again can have more images
    if (vita_surface.size() < swapchain_size)
        vita_surface.resize(swapchain_size);
    if (vita_surface_staging.size() < swapchain_size)
        vita_surface_staging.resize(swapchain_size);
}

bool ScreenRenderer::ensure_swapchain() {
    if (!window_has_drawable_size(state))
        return false;

    // The v-sync setting can change while the game runs; the present mode is a swapchain property.
    const int pending_vsync = state.pending_vsync.exchange(-1, std::memory_order_relaxed);
    if (pending_vsync >= 0 && (pending_vsync != 0) != vsync_enabled) {
        vsync_enabled = pending_vsync != 0;
        need_rebuild = true;
        rebuild_reason = "v-sync setting changed";
    }
    if (state.new_surface_wanted.exchange(false, std::memory_order_relaxed)) {
        LOG_WARN("Present: the shell sees no picture, a new surface is made");
        replace_surface("no picture on the screen");
    }

    if (!need_rebuild && !need_surface_recreate && swapchain) {
        // A one-frame disagreement between what Vulkan reports as the surface extent and what the window reports as its client size is not a resize
        if (!note_size_mismatch(!surface_matches_window_size()))
            return true;
        rebuild_reason = "persistent window size mismatch";
    }

    if (!rebuild_swapchain_if_visible()) {
        need_rebuild = true;
        return false;
    }

    need_rebuild = false;
    need_surface_recreate = false;
    return true;
}

bool ScreenRenderer::note_size_mismatch(bool mismatched) {
    if (!mismatched) {
        size_mismatch_frames = 0;
        return false;
    }
    return ++size_mismatch_frames >= 4;
}

bool ScreenRenderer::rebuild_swapchain_if_visible() {
    if (!window_has_drawable_size(state))
        return false;

    // This is the most expensive thing the emulator does outside loading
    // it idles the device, which stalls the vblank thread too
    drain_present();
    state.wait_device_idle();
    destroy_swapchain();

    try {
#ifdef __ANDROID__
        if (!create())
            return false;
#else
        if (need_surface_recreate && !create())
            return false;
#endif

        if (!create_swapchain())
            return false;
    } catch (const vk::DeviceLostError &) {
        throw;
    } catch (const vk::SystemError &e) {
        // the window went away or changed while the swapchain was made for it: the next frame tries again
        LOG_WARN("Swapchain not made: {}", e.what());
        state.wait_device_idle();
        destroy_swapchain();
        need_surface_recreate = true;
        return false;
    }
    create_surface_image();
    size_mismatch_frames = 0;
    return static_cast<bool>(swapchain);
}

bool ScreenRenderer::surface_matches_window_size() {
    auto *frame_host = static_cast<renderer::State &>(state).frame;
    if (frame_host->drawable_width() == 0 || frame_host->drawable_height() == 0)
        return true;

    return extent.width == static_cast<uint32_t>(frame_host->drawable_width())
        && extent.height == static_cast<uint32_t>(frame_host->drawable_height());
}


// ---------------------------------------------------------------------------------------------
// Pre-rotation
// ---------------------------------------------------------------------------------------------

namespace {
// the vertex layout of render_main.vert (the built-in screen quad shader)
struct PreRotationVertex {
    float pos[3];
    float uv[2];
};
constexpr uint32_t pre_rotation_vertex_count = 4;
} // namespace

bool ScreenRenderer::create_pre_rotation_pipeline() {
    if (pre_rotation_pipeline)
        return true;
    vk::Device device = state.device;
    try {
        // the built-in screen quad shaders: one exact texel per presented pixel (nearest, 1:1 size)
        const fs::path builtin_shaders_path = state.static_assets / "shaders-builtin/vulkan";
        pre_rotation_vertex_shader = vkutil::load_shader(device, builtin_shaders_path / "render_main.vert.spv");
        pre_rotation_fragment_shader = vkutil::load_shader(device, builtin_shaders_path / "render_main.frag.spv");
        if (!pre_rotation_vertex_shader || !pre_rotation_fragment_shader) {
            destroy_pre_rotation_pipeline();
            return false;
        }

        vk::SamplerCreateInfo sampler_info{
            .magFilter = vk::Filter::eNearest,
            .minFilter = vk::Filter::eNearest,
            .mipmapMode = vk::SamplerMipmapMode::eNearest,
            .addressModeU = vk::SamplerAddressMode::eClampToEdge,
            .addressModeV = vk::SamplerAddressMode::eClampToEdge,
            .addressModeW = vk::SamplerAddressMode::eClampToEdge,
        };
        pre_rotation_sampler = device.createSampler(sampler_info);

        vk::DescriptorSetLayoutBinding binding{
            .binding = 0,
            .descriptorType = vk::DescriptorType::eCombinedImageSampler,
            .descriptorCount = 1,
            .stageFlags = vk::ShaderStageFlagBits::eFragment,
        };
        vk::DescriptorSetLayoutCreateInfo set_layout_info{};
        set_layout_info.setBindings(binding);
        pre_rotation_set_layout = device.createDescriptorSetLayout(set_layout_info);

        vk::PipelineLayoutCreateInfo layout_info{};
        layout_info.setSetLayouts(pre_rotation_set_layout);
        pre_rotation_pipeline_layout = device.createPipelineLayout(layout_info);

        std::array<vk::PipelineShaderStageCreateInfo, 2> stages{
            vk::PipelineShaderStageCreateInfo{ .stage = vk::ShaderStageFlagBits::eVertex, .module = pre_rotation_vertex_shader, .pName = "main" },
            vk::PipelineShaderStageCreateInfo{ .stage = vk::ShaderStageFlagBits::eFragment, .module = pre_rotation_fragment_shader, .pName = "main" },
        };
        vk::VertexInputBindingDescription vertex_binding{
            .binding = 0,
            .stride = sizeof(PreRotationVertex),
            .inputRate = vk::VertexInputRate::eVertex
        };
        std::array<vk::VertexInputAttributeDescription, 2> attributes{
            vk::VertexInputAttributeDescription{ .location = 0, .binding = 0, .format = vk::Format::eR32G32B32Sfloat, .offset = offsetof(PreRotationVertex, pos) },
            vk::VertexInputAttributeDescription{ .location = 1, .binding = 0, .format = vk::Format::eR32G32Sfloat, .offset = offsetof(PreRotationVertex, uv) },
        };
        vk::PipelineVertexInputStateCreateInfo vertex_input{};
        vertex_input.setVertexBindingDescriptions(vertex_binding);
        vertex_input.setVertexAttributeDescriptions(attributes);
        vk::PipelineInputAssemblyStateCreateInfo input_assembly{ .topology = vk::PrimitiveTopology::eTriangleStrip };
        vk::PipelineViewportStateCreateInfo viewport_state{ .viewportCount = 1, .scissorCount = 1 };
        vk::PipelineRasterizationStateCreateInfo rasterizer{
            .polygonMode = vk::PolygonMode::eFill,
            .cullMode = vk::CullModeFlagBits::eNone,
            .frontFace = vk::FrontFace::eClockwise,
            .lineWidth = 1.0f
        };
        vk::PipelineMultisampleStateCreateInfo multisampling{ .rasterizationSamples = vk::SampleCountFlagBits::e1 };
        vk::PipelineColorBlendAttachmentState blend_attachment{
            .blendEnable = VK_FALSE,
            .colorWriteMask = vkutil::default_color_mask
        };
        vk::PipelineColorBlendStateCreateInfo color_blending{};
        color_blending.setAttachments(blend_attachment);
        static constexpr std::array dynamic_states{ vk::DynamicState::eViewport, vk::DynamicState::eScissor };
        vk::PipelineDynamicStateCreateInfo dynamic_info{};
        dynamic_info.setDynamicStates(dynamic_states);
        vk::GraphicsPipelineCreateInfo pipeline_info{
            .pVertexInputState = &vertex_input,
            .pInputAssemblyState = &input_assembly,
            .pViewportState = &viewport_state,
            .pRasterizationState = &rasterizer,
            .pMultisampleState = &multisampling,
            .pColorBlendState = &color_blending,
            .pDynamicState = &dynamic_info,
            .layout = pre_rotation_pipeline_layout,
            .renderPass = default_render_pass,
            .subpass = 0
        };
        pipeline_info.setStages(stages);
        const auto result = device.createGraphicsPipeline(VK_NULL_HANDLE, pipeline_info);
        if (result.result != vk::Result::eSuccess) {
            destroy_pre_rotation_pipeline();
            return false;
        }
        pre_rotation_pipeline = result.value;

        pre_rotation_quad = vkutil::Buffer(sizeof(PreRotationVertex) * pre_rotation_vertex_count);
        pre_rotation_quad.init_buffer(vk::BufferUsageFlagBits::eVertexBuffer, vkutil::vma_mapped_alloc);
        if (!pre_rotation_quad.mapped_data) {
            destroy_pre_rotation_pipeline();
            return false;
        }
    } catch (const std::exception &exception) {
        LOG_ERROR("Present: pre-rotation pipeline could not be created: {}", exception.what());
        destroy_pre_rotation_pipeline();
        return false;
    }
    return true;
}

void ScreenRenderer::destroy_pre_rotation_pipeline() {
    vk::Device device = state.device;
    pre_rotation_quad.destroy();
    if (pre_rotation_pipeline)
        device.destroy(pre_rotation_pipeline);
    if (pre_rotation_pipeline_layout)
        device.destroy(pre_rotation_pipeline_layout);
    if (pre_rotation_set_layout)
        device.destroy(pre_rotation_set_layout);
    if (pre_rotation_sampler)
        device.destroy(pre_rotation_sampler);
    if (pre_rotation_vertex_shader)
        device.destroy(pre_rotation_vertex_shader);
    if (pre_rotation_fragment_shader)
        device.destroy(pre_rotation_fragment_shader);
    pre_rotation_pipeline = nullptr;
    pre_rotation_pipeline_layout = nullptr;
    pre_rotation_set_layout = nullptr;
    pre_rotation_sampler = nullptr;
    pre_rotation_vertex_shader = nullptr;
    pre_rotation_fragment_shader = nullptr;
}

bool ScreenRenderer::create_pre_rotation_targets(vk::ImageUsageFlags usage) {
    vk::Device device = state.device;
    // The screen passes use the targets exactly as they would use swapchain images (render passes, FSR transfer and
    // storage writes, the RetroArch chain), and the final pass samples them.
    if (usage & vk::ImageUsageFlagBits::eStorage) {
        const vk::FormatProperties properties = state.physical_device.getFormatProperties(surface_format.format);
        if (!(properties.optimalTilingFeatures & vk::FormatFeatureFlagBits::eStorageImage)) {
            usage &= ~vk::ImageUsageFlags(vk::ImageUsageFlagBits::eStorage);
            swapchain_has_storage = false;
        }
    }
    usage |= vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled;

    try {
        swapchain_images.resize(swapchain_size);
        pre_rotation_sources.clear();
        pre_rotation_sources.reserve(swapchain_size);
        for (uint32_t i = 0; i < swapchain_size; i++) {
            vkutil::Image &source = pre_rotation_sources.emplace_back(extent.width, extent.height, surface_format.format);
            source.init_image(usage);
            swapchain_images[i] = source.image;
        }

        present_views.resize(swapchain_size);
        present_framebuffers.resize(swapchain_size);
        for (uint32_t i = 0; i < swapchain_size; i++) {
            vk::ImageViewCreateInfo view_info{
                .image = present_images[i],
                .viewType = vk::ImageViewType::e2D,
                .format = surface_format.format,
                .components = vkutil::default_comp_mapping,
                .subresourceRange = vkutil::color_subresource_range
            };
            present_views[i] = device.createImageView(view_info);
            vk::FramebufferCreateInfo fb_info{
                .renderPass = default_render_pass,
                .width = swapchain_extent.width,
                .height = swapchain_extent.height,
                .layers = 1
            };
            fb_info.setAttachments(present_views[i]);
            present_framebuffers[i] = device.createFramebuffer(fb_info);
        }

        vk::DescriptorPoolSize pool_size{
            .type = vk::DescriptorType::eCombinedImageSampler,
            .descriptorCount = swapchain_size
        };
        vk::DescriptorPoolCreateInfo pool_info{ .maxSets = swapchain_size };
        pool_info.setPoolSizes(pool_size);
        pre_rotation_descriptor_pool = device.createDescriptorPool(pool_info);
        std::vector<vk::DescriptorSetLayout> set_layouts(swapchain_size, pre_rotation_set_layout);
        vk::DescriptorSetAllocateInfo set_info{ .descriptorPool = pre_rotation_descriptor_pool };
        set_info.setSetLayouts(set_layouts);
        pre_rotation_sets = device.allocateDescriptorSets(set_info);
        for (uint32_t i = 0; i < swapchain_size; i++) {
            vk::DescriptorImageInfo image_info{
                .sampler = pre_rotation_sampler,
                .imageView = pre_rotation_sources[i].view,
                .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal,
            };
            vk::WriteDescriptorSet write{
                .dstSet = pre_rotation_sets[i],
                .dstBinding = 0,
                .descriptorType = vk::DescriptorType::eCombinedImageSampler,
            };
            write.setImageInfo(image_info);
            device.updateDescriptorSets(write, {});
        }
    } catch (const std::exception &exception) {
        LOG_ERROR("Present: pre-rotation targets could not be created: {}", exception.what());
        return false;
    }

    // The quad covers the whole presented image (triangle strip, Vulkan NDC: y = -1 is the top); every corner samples
    // the window-orientation coordinate that the rotation puts there.
    constexpr std::array<std::array<float, 2>, pre_rotation_vertex_count> corners{ {
        { 1.f, -1.f }, { -1.f, -1.f }, { 1.f, 1.f }, { -1.f, 1.f } } };
    std::array<PreRotationVertex, pre_rotation_vertex_count> quad{};
    for (uint32_t i = 0; i < pre_rotation_vertex_count; i++) {
        const float pu = (corners[i][0] + 1.f) * 0.5f;
        const float pv = (corners[i][1] + 1.f) * 0.5f;
        const frame_pacing::Uv uv = frame_pacing::pre_rotation_source_uv(pre_rotation, pu, pv);
        quad[i] = PreRotationVertex{ { corners[i][0], corners[i][1], 0.f }, { uv.u, uv.v } };
    }
    std::memcpy(pre_rotation_quad.mapped_data, quad.data(), sizeof(quad));
    LOG_WARN("Present: pre-rotation {} quarter turn(s), {}x{} frame into {}x{} swapchain images",
        static_cast<int>(pre_rotation), extent.width, extent.height, swapchain_extent.width, swapchain_extent.height);
    return true;
}

void ScreenRenderer::destroy_pre_rotation_targets() {
    vk::Device device = state.device;
    for (vk::Framebuffer framebuffer : present_framebuffers)
        device.destroy(framebuffer);
    present_framebuffers.clear();
    for (vk::ImageView view : present_views)
        device.destroy(view);
    present_views.clear();
    present_images.clear();
    if (pre_rotation_descriptor_pool)
        device.destroy(pre_rotation_descriptor_pool);
    pre_rotation_descriptor_pool = nullptr;
    pre_rotation_sets.clear();
    // swapchain_images holds the targets' handles while they exist
    if (!pre_rotation_sources.empty())
        swapchain_images.clear();
    pre_rotation_sources.clear();
}

void ScreenRenderer::record_pre_rotation() {
    namespace sync = vkutil::sync;
    const uint32_t index = swapchain_image_idx;
    // every screen pass ends in the default render pass family (final layout PRESENT_SRC); FSR also writes by
    // transfer or compute before it
    sync::explicit_barrier(current_cmd_buffer, swapchain_images[index], vkutil::color_subresource_range,
        // oldLayout ePresentSrcKHR requires empty srcAccessMask per Vulkan validation; the explicit outgoing subpass
        // dependency in create_render_pass() already makes tile color writes available before this barrier's stage order.
        { sync::S::eColorAttachmentOutput | sync::S::eComputeShader | sync::S::eTransfer, sync::S::eFragmentShader,
            sync::Access{}, sync::A::eShaderRead,
            vk::ImageLayout::ePresentSrcKHR, vk::ImageLayout::eShaderReadOnlyOptimal, true });

    vk::RenderPassBeginInfo pass_info{
        .renderPass = default_render_pass,
        .framebuffer = present_framebuffers[index],
        .renderArea = { .offset = { 0, 0 }, .extent = swapchain_extent }
    };
    vk::ClearValue clear_color{ .color = { std::array<float, 4>{ 0.0f, 0.0f, 0.0f, 1.0f } } };
    pass_info.setClearValues(clear_color);
    current_cmd_buffer.beginRenderPass(pass_info, vk::SubpassContents::eInline);
    const vk::Viewport viewport{
        .x = 0.0f,
        .y = 0.0f,
        .width = static_cast<float>(swapchain_extent.width),
        .height = static_cast<float>(swapchain_extent.height),
        .minDepth = 0.0f,
        .maxDepth = 1.0f
    };
    current_cmd_buffer.setViewport(0, viewport);
    current_cmd_buffer.setScissor(0, vk::Rect2D{ .offset = { 0, 0 }, .extent = swapchain_extent });
    current_cmd_buffer.bindPipeline(vk::PipelineBindPoint::eGraphics, pre_rotation_pipeline);
    current_cmd_buffer.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pre_rotation_pipeline_layout, 0, pre_rotation_sets[index], {});
    current_cmd_buffer.bindVertexBuffers(0, pre_rotation_quad.buffer, vk::DeviceSize{ 0 });
    current_cmd_buffer.draw(pre_rotation_vertex_count, 1, 0, 0);
    current_cmd_buffer.endRenderPass();
}

bool ScreenRenderer::surface_transform_changed() {
    // without pre-rotation the presentation engine applies whatever rotation the surface has
    if (pre_rotation == frame_pacing::PreRotation::None || !surface)
        return false;
    try {
        return state.physical_device.getSurfaceCapabilitiesKHR(surface).currentTransform != created_surface_transform;
    } catch (const std::exception &) {
        return false;
    }
}

} // namespace renderer::vulkan
