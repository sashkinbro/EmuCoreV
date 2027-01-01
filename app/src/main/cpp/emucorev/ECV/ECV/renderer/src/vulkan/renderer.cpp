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

#ifdef __ANDROID__
// must be first
#define __ANDROID_UNAVAILABLE_SYMBOLS_ARE_WEAK__
#endif

#include <cstdio>
#include <renderer/compile_stats.h>
#include <renderer/functions.h>
#include <renderer/shared_memory_read.h>
#include <renderer/types.h>
#include <renderer/shaders.h>
#include <renderer/vulkan/mapped_tail.h>
#include <renderer/vulkan/functions.h>
#include <renderer/vulkan/finish_wait.h>
#include <renderer/vulkan/gpu_caps_probe.h>
#include <renderer/vulkan/state.h>
#include <renderer/vulkan/frame_runtime_reset.h>
#include <renderer/vulkan/gpu_caps_selftest.h>
#include <renderer/vulkan/surface_capability_selection.h>

#include <chrono>
#include <future>
#include <thread>
#include <vector>

#include <config/state.h>
#include <renderer/vulkan/native_buffer.h>
#include <renderer/vulkan/native_buffer_memory.h>
#include <emucorev/branding.h>
#include <display/state.h>
#include <kernel/state.h>
#include <mem/functions.h>
#include <shader/spirv_recompiler.h>
#include <util/align.h>
#include <util/android_driver.h>
#include <util/log.h>
#include <util/mem_snapshot.h>
#include <util/warning.h>
#include <vkutil/vkutil.h>
#if ECV_ORACLE && defined(__ANDROID__)
#include <android/log.h>
#endif

#include <overlay/display_manager.h>

#include <algorithm>
#include <fstream>
#include <mutex>
#include <optional>
#include <unordered_set>

#include <xxhash.h>

#if ECV_ORACLE
#include <ecv_gpu_trace.h>
#include <ecv_nanbits.h>
#endif
#if ECV_LAB_PROF
#include <ecv_prof.h>
#endif

#ifdef __APPLE__
#include <MoltenVK/mvk_vulkan.h>
#endif

#ifdef __ANDROID__
#include <android/api-level.h>
#include <dlfcn.h>
#include <sys/mman.h>
#include <util/float_to_half.h>

#ifdef USE_ADRENO_TOOLS
#include <adrenotools/bcenabler.h>
#include <adrenotools/driver.h>
#include <cstdlib>
#endif

#include <sys/system_properties.h>
#endif

#ifndef NDEBUG
static void debug_log_message(std::string_view msg) {
    static const char *ignored_errors[] = {
        "VUID-vkCmdDrawIndexed-None-02721", // using r8g8b8a8 with non-multiple of 4 stride
        "VUID-VkImageViewCreateInfo-usage-02275", // srgb does not support the storage format
        "VUID-VkImageCreateInfo-imageCreateMaxMipLevels-02251", // srgb does not support the storage format
        "VUID-vkCmdPipelineBarrier-pDependencies-02285", // shader write -> vertex input read self-dependency, wrong error
        "VUID-vkCmdDrawIndexed-None-09003", // reading from color attachment, works on most GPUs with a general layout
        "VUID-vkCmdDrawIndexed-None-06538", // reading from color attachment
        "VUID-vkCmdDrawIndexed-None-09000", // reading from color attachment
        "VKDBGUTILWARN003", // Some Adreno warning
        "VK_FORMAT_BC", // BCn patch
        "VUID-vkCmdCopyBufferToImage-dstImage-01997" // BCn patch
    };

    bool log_error = true;
    for (auto ignored_error : ignored_errors) {
        if (msg.contains(ignored_error)) {
            log_error = false;
            break;
        }
    }

    if (log_error) {
        // lab gate: `validation_hazards` must be 0 in a sync-validation run (ECVLAB sync line, result.json)
        // sync validation prints "<WRITE_AFTER_READ|READ_AFTER_WRITE|WRITE_AFTER_WRITE|...> hazard detected"; older layers used SYNC-HAZARD-* ids
        if (vkutil::sync::is_sync_hazard_message(msg))
            vkutil::sync::stats().validation_hazards++;
        else
            vkutil::sync::stats().validation_errors++;
        LOG_ERROR("Validation layer: {}", msg);
    }
}

static vk::DebugUtilsMessengerEXT debug_messenger;
static VKAPI_ATTR VkBool32 VKAPI_CALL debug_util_callback(
    vk::DebugUtilsMessageSeverityFlagBitsEXT message_severity,
    vk::DebugUtilsMessageTypeFlagsEXT message_type,
    const vk::DebugUtilsMessengerCallbackDataEXT *callback_data,
    void *pUserData) {
    if (message_severity >= vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning
        // for now we are not interested by performance warnings
        && (message_type & ~vk::DebugUtilsMessageTypeFlagBitsEXT::ePerformance)) {
        debug_log_message(callback_data->pMessage);
    }
    return VK_FALSE;
}

static vk::DebugReportCallbackEXT debug_report;
static VKAPI_ATTR VkBool32 VKAPI_CALL debug_report_callback(
    vk::DebugReportFlagsEXT flags,
    vk::DebugReportObjectTypeEXT objectType,
    uint64_t object,
    size_t location,
    int32_t messageCode,
    const char *layerPrefix,
    const char *message,
    void *pUserData) {
    std::string msg = fmt::format(
        "Validation layer: Vk{}:{}[0x{:X}]:I{}:L{}: {}",
        layerPrefix,
        vk::to_string(objectType),
        object,
        messageCode,
        location,
        message);

    debug_log_message(msg);

    return VK_FALSE;
}

#endif

// Android 17 rejects an instance that asks for Vulkan 1.0 when the loader advertises 1.1+
// Every view and sampler the core destroys goes through the dispatcher: the descriptor sets that remember one learn it here (texture_sets.h)
static void watch_destroyed_handles() {
    static PFN_vkDestroyImageView destroy_view;
    static PFN_vkDestroySampler destroy_sampler;
    destroy_view = VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroyImageView;
    destroy_sampler = VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroySampler;
    VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroyImageView = [](VkDevice device, VkImageView view, const VkAllocationCallbacks *callbacks) VKAPI_ATTR {
        renderer::vulkan::descriptor_handles.destroyed(reinterpret_cast<uint64_t>(view));
        destroy_view(device, view, callbacks);
    };
    VULKAN_HPP_DEFAULT_DISPATCHER.vkDestroySampler = [](VkDevice device, VkSampler sampler, const VkAllocationCallbacks *callbacks) VKAPI_ATTR {
        renderer::vulkan::descriptor_handles.destroyed(reinterpret_cast<uint64_t>(sampler));
        destroy_sampler(device, sampler, callbacks);
    };
}

static uint32_t instance_api_version(const vk::detail::DispatchLoaderDynamic &dispatch) {
    uint32_t version = VK_API_VERSION_1_0;
    if (!dispatch.vkEnumerateInstanceVersion || dispatch.vkEnumerateInstanceVersion(&version) != VK_SUCCESS)
        return VK_API_VERSION_1_0;
    return std::min<uint32_t>(version, VK_API_VERSION_1_1);
}

namespace renderer::vulkan {
// What the allocator calls instead of vkAllocateMemory and vkFreeMemory: ordinary blocks come from the stock. The functions of Vulkan
// carry no pointer of ours, and there is one device at a time.
static MemoryStock<VkDeviceMemory> *block_stock = nullptr;

// The kinds the stock can prepare: nothing chained, or only the flags every block of the allocator has
static std::optional<MemoryKind> stock_kind(const VkMemoryAllocateInfo &info) {
    MemoryKind kind{ .type = info.memoryTypeIndex, .size = info.allocationSize };
    if (info.pNext) {
        const auto &flags = *static_cast<const VkMemoryAllocateFlagsInfo *>(info.pNext);
        if (flags.sType != VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO || flags.pNext || flags.deviceMask != 0)
            return std::nullopt;
        kind.flags = flags.flags;
    }
    return kind;
}

static VKAPI_ATTR VkResult VKAPI_CALL allocate_block(VkDevice device, const VkMemoryAllocateInfo *info, const VkAllocationCallbacks *callbacks, VkDeviceMemory *memory) {
#if ECV_LAB_PROF
    const ecv::oracle::prof::Timer prof_block_timer(ecv::oracle::prof::C_mem_block_ns);
    ecv::oracle::prof::count(ecv::oracle::prof::C_mem_block_bytes, info->allocationSize);
#endif
    const std::optional<MemoryKind> kind = stock_kind(*info);
    if (kind && block_stock->pick(*kind, *memory))
        return VK_SUCCESS;
    const VkResult result = VULKAN_HPP_DEFAULT_DISPATCHER.vkAllocateMemory(device, info, callbacks, memory);
    if (result == VK_SUCCESS && kind)
        block_stock->taken(*kind, *memory);
    return result;
}

static VKAPI_ATTR void VKAPI_CALL free_block(VkDevice device, VkDeviceMemory memory, const VkAllocationCallbacks *callbacks) {
    if (memory != VK_NULL_HANDLE && !block_stock->release(memory))
        VULKAN_HPP_DEFAULT_DISPATCHER.vkFreeMemory(device, memory, callbacks);
}


#if defined(__ANDROID__) && defined(USE_ADRENO_TOOLS)
// need to avoid patching bcn per custom driver more than once
static bool patch_bcn_once(void *function_to_patch) {
    static std::unordered_set<void *> patched_functions;

    if (patched_functions.find(function_to_patch) != patched_functions.end()) {
        LOG_INFO("BCeNabler patch already applied");
        return true;
    }

    if (!adrenotools_patch_bcn(function_to_patch))
        return false;

    patched_functions.insert(function_to_patch);
    return true;
}

static bool detect_patch_bcn(bool *support_dxt) {
    // some Adreno GPUs support BCn textures even though they say they don't
    // and we might need to patch a function for it to work

    // create an instance to get the patch address
    vk::ApplicationInfo application_info{
        .apiVersion = instance_api_version(VULKAN_HPP_DEFAULT_DISPATCHER)
    };
    vk::InstanceCreateInfo instance_info{
        .pApplicationInfo = &application_info
    };

    // Keep the temporary instance on its own dispatcher. Overwriting the global
    // dispatcher's instance-specific entry points leaves the real instance with
    // pointers bound to a destroyed instance, and custom drivers (MaliSX2) then
    // report no physical devices at all.
    vk::detail::DispatchLoaderDynamic patch_dispatch;
    patch_dispatch.init(VULKAN_HPP_DEFAULT_DISPATCHER.vkGetInstanceProcAddr);
    vk::UniqueInstance instance = vk::createInstanceUnique(instance_info, nullptr, patch_dispatch);
    patch_dispatch.init(instance.get());

    const std::vector<vk::PhysicalDevice> physical_devices = instance->enumeratePhysicalDevices(patch_dispatch);
    if (physical_devices.empty())
        return true;

    // assume there is only one gpu
    vk::PhysicalDevice gpu = physical_devices.front();
    vk::PhysicalDeviceProperties properties = gpu.getProperties(patch_dispatch);

    const auto type = adrenotools_get_bcn_type(VK_VERSION_MAJOR(properties.driverVersion), VK_VERSION_MINOR(properties.driverVersion), properties.vendorID);
    if (type == ADRENOTOOLS_BCN_PATCH) {
        void *function_to_patch = reinterpret_cast<void *>(patch_dispatch.vkGetInstanceProcAddr(instance.get(), "vkGetPhysicalDeviceFormatProperties"));
        if (patch_bcn_once(function_to_patch)) {
            LOG_INFO("Applied BCeNabler patch");
            *support_dxt = true;
        } else {
            // the driver works without it, compressed textures are decoded then
            LOG_WARN("Failed to apply BCeNabler");
        }
    } else if (type == ADRENOTOOLS_BCN_BLOB) {
        LOG_INFO("BCeNabler skipped, blob BCN support is present");
        *support_dxt = true;
    }

    return true;
}
#endif

#if defined(__linux__) && !defined(__ANDROID__)
static bool has_instance_extension(const std::vector<vk::ExtensionProperties> &available_extensions, const std::string_view target_name) {
    return std::find_if(available_extensions.begin(), available_extensions.end(), [&](const vk::ExtensionProperties &ext) {
        return std::string_view(ext.extensionName.data()) == target_name;
    }) != available_extensions.end();
}

static bool select_linux_surface_extension(VKState &vk_state, const renderer::DisplayHandle &display_handle, std::vector<const char *> &instance_extensions) {
    const auto available_extensions = vk::enumerateInstanceExtensionProperties();

#if defined(HAVE_WAYLAND)
    if (std::holds_alternative<renderer::WaylandDisplayHandle>(display_handle)) {
        if (!has_instance_extension(available_extensions, vk::KHRWaylandSurfaceExtensionName)) {
            LOG_ERROR("Could not find Vulkan instance extension {}", vk::KHRWaylandSurfaceExtensionName);
            return false;
        }
        vk_state.linux_surface_type = LinuxSurfaceType::Wayland;
        instance_extensions.push_back(vk::KHRWaylandSurfaceExtensionName);
        return true;
    }
#endif

#if defined(HAVE_X11)
    if (const auto *x11 = std::get_if<renderer::X11DisplayHandle>(&display_handle)) {
        if (has_instance_extension(available_extensions, vk::KHRXlibSurfaceExtensionName)) {
            vk_state.linux_surface_type = LinuxSurfaceType::Xlib;
            instance_extensions.push_back(vk::KHRXlibSurfaceExtensionName);
            return true;
        }
#if defined(VK_USE_PLATFORM_XCB_KHR)
        if (x11->connection && has_instance_extension(available_extensions, "VK_KHR_xcb_surface")) {
            vk_state.linux_surface_type = LinuxSurfaceType::Xcb;
            instance_extensions.push_back("VK_KHR_xcb_surface");
            LOG_INFO("Falling back to XCB Vulkan surface extension");
            return true;
        }
#endif
        LOG_ERROR("Could not find a supported Vulkan surface extension for X11 (tried xlib then xcb)");
        return false;
    }
#endif

    LOG_ERROR("Unsupported display handle on Linux");
    return false;
}
#endif

// Maintenance1 and storage_buffer_storage_class were promoted to Vulkan 1.1
// core. A 1.1+ driver (Mesa/PanVK) may stop advertising them as extensions, so
// only require the extension names when the device is still a Vulkan 1.0 one.
static std::vector<const char *> required_device_extensions_for(const vk::PhysicalDeviceProperties &properties) {
    std::vector<const char *> extensions{ vk::KHRSwapchainExtensionName };
    if (properties.apiVersion < VK_API_VERSION_1_1) {
        extensions.push_back(vk::KHRMaintenance1ExtensionName);
        extensions.push_back(vk::KHRStorageBufferStorageClassExtensionName);
    }
    return extensions;
}

static bool device_is_compatible(const vk::PhysicalDevice &device) {
    const vk::PhysicalDeviceProperties properties = device.getProperties();
    const std::vector<vk::ExtensionProperties> available_extensions = device.enumerateDeviceExtensionProperties();
    const std::vector<const char *> required = required_device_extensions_for(properties);

    std::set<std::string> required_extensions(required.begin(), required.end());
    for (const auto &extension : available_extensions)
        required_extensions.erase(extension.extensionName);

    return required_extensions.empty();
}

static bool select_queues(VKState &vk_state,
    std::vector<vk::DeviceQueueCreateInfo> &queue_infos, std::vector<std::vector<float>> &queue_priorities) {
    // TODO: Better queue allocation.

    /**
     * Here's the idea:
     *  - Dedicated queues to a task (e.g. with only graphics bit set) are faster.
     *  - Queues that appear first in the list are faster.
     *  - We really just need a queue for Graphics and Transfer right now afaik.
     *  - Multiple queues families can do the same thing.
     *  - Multiple different queues should be chosen if available.
     * The current algorithm only picks the first one it finds, a new algorithm should be made that takes everything into account.
     */

    bool found_graphics = false, found_transfer = false;

    for (uint32_t i = 0; i < vk_state.physical_device_queue_families.size(); i++) {
        const auto &queue_family = vk_state.physical_device_queue_families[i];

        // MoltenVK does not accept nullptr a pPriorities for some reason.
        std::vector<float> &priorities = queue_priorities.emplace_back(queue_family.queueCount, 1.0f);

        // Only one DeviceQueueCreateInfo should be created per family.
        if (!found_graphics && (queue_family.queueFlags & vk::QueueFlagBits::eGraphics)
#ifndef __ANDROID__
            && (queue_family.queueFlags & vk::QueueFlagBits::eTransfer)
#endif
            && vk_state.physical_device.getSurfaceSupportKHR(i, vk_state.screen_renderer.surface)) {
            vk::DeviceQueueCreateInfo queue_create_info{
                .queueFamilyIndex = i,
                .queueCount = queue_family.queueCount,
                .pQueuePriorities = priorities.data()
            };
            queue_infos.emplace_back(std::move(queue_create_info));
            vk_state.general_family_index = i;
            vk_state.transfer_family_index = i;
            found_graphics = true;
            found_transfer = true;
        }
        // for now use the same queue for graphics and transfer, to be improved on later
        /* else if (!found_transfer && queue_family.queueFlags&vk::QueueFlagBits::eTransfer) {
            vk::DeviceQueueCreateInfo queue_create_info{
                .queueFamilyIndex = i,
                .queueCount = queue_family.queueCount,
                .pQueuePriorities = priorities.data()
            };
            queue_infos.emplace_back(std::move(queue_create_info));
            vk_state.transfer_family_index = i;
            found_transfer = true;
        }
        */

        if (found_graphics && found_transfer)
            break;
    }

    return found_graphics && found_transfer;
}

// Adapted from https://github.com/SaschaWillems/vulkan.gpuinfo.org/blob/master/includes/functions.php
static std::string get_driver_version(uint32_t vendor_id, uint32_t version_raw) {
    // NVIDIA
    if (vendor_id == 4318)
        return fmt::format("{}.{}.{}.{}", (version_raw >> 22) & 0x3ff, (version_raw >> 14) & 0x0ff, (version_raw >> 6) & 0x0ff, version_raw & 0x003f);

#ifdef _WIN32
    // Intel drivers on Windows
    if (vendor_id == 0x8086)
        return fmt::format("{}.{}", version_raw >> 14, version_raw & 0x3fff);
#endif

    // Use Vulkan version conventions if vendor mapping is not available
    return fmt::format("{}.{}.{}", (version_raw >> 22) & 0x3ff, (version_raw >> 12) & 0x3ff, version_raw & 0xfff);
}

bool create(std::unique_ptr<renderer::State> &state, const Config &config) {
    auto &vk_state = dynamic_cast<VKState &>(*state);

    return vk_state.create(state, config);
}

VKState::VKState(int gpu_idx)
    : gpu_idx(gpu_idx)
    , surface_cache(*this)
    , pipeline_cache(*this)
    , texture_cache(*this)
    , screen_renderer(*this)
    , buffer_trapping(*this) {
}

bool VKState::init() {
    shader_version = fmt::format("v{}", shader::CURRENT_VERSION);
    return true;
}

bool VKState::create(std::unique_ptr<renderer::State> &state, const Config &config) {
#ifdef __ANDROID__
    const bool custom_driver_requested = !config.current_config.custom_driver_name.empty();
#endif

    // Create Instance
    {
#if defined(__ANDROID__) && defined(USE_ADRENO_TOOLS)
        PFN_vkGetInstanceProcAddr vk_get_instance_proc_addr = android_driver::resolve_vk_get_instance_proc_addr(config.current_config.custom_driver_name);
        if (!vk_get_instance_proc_addr)
            return false;

        VULKAN_HPP_DEFAULT_DISPATCHER.init(vk_get_instance_proc_addr);

        if (!detect_patch_bcn(&texture_cache.support_dxt))
            return false;
#else
        VULKAN_HPP_DEFAULT_DISPATCHER.init();
#endif

        vk::ApplicationInfo app_info{
            .pApplicationName = emucorev::branding::product_name, // App Name
            .applicationVersion = VK_MAKE_API_VERSION(0, 0, 0, 1), // App Version
            .pEngineName = emucorev::branding::product_name, // Engine Name
            .engineVersion = VK_MAKE_API_VERSION(0, 0, 0, 1), // Engine Version
            .apiVersion = instance_api_version(VULKAN_HPP_DEFAULT_DISPATCHER)
        };

        std::vector<const char *> instance_extensions;
        instance_extensions.reserve(8);
        instance_extensions.push_back(vk::KHRSurfaceExtensionName);
#ifdef _WIN32
        instance_extensions.push_back(vk::KHRWin32SurfaceExtensionName);
#elif defined(__APPLE__)
        instance_extensions.push_back(vk::EXTMetalSurfaceExtensionName);
#elif defined(__ANDROID__)
        instance_extensions.push_back(vk::KHRAndroidSurfaceExtensionName);
#else
        auto *frame_host = this->renderer::State::frame;
        if (!select_linux_surface_extension(*this, frame_host->handle(), instance_extensions))
            return false;
#endif

        const std::set<std::string> optional_instance_extensions = {
            vk::KHRGetPhysicalDeviceProperties2ExtensionName,
            vk::KHRExternalMemoryCapabilitiesExtensionName,
            vk::KHRDeviceGroupCreationExtensionName,
#ifdef __APPLE__
            vk::KHRPortabilityEnumerationExtensionName,
            vk::EXTLayerSettingsExtensionName,
#endif
        };
        bool has_layer_settings_extension = false;
        for (const vk::ExtensionProperties &prop : vk::enumerateInstanceExtensionProperties()) {
            auto ite = optional_instance_extensions.find(prop.extensionName);
            if (ite != optional_instance_extensions.end()) {
                instance_extensions.push_back(ite->c_str());
#ifdef __APPLE__
                if (*ite == vk::EXTLayerSettingsExtensionName)
                    has_layer_settings_extension = true;
#endif
            }
        }

        std::vector<const char *> instance_layers;
#ifdef NDEBUG
        constexpr bool use_validation_layer = false;
#else
        // look if we can use the validation layer
        bool has_validation_layer = false;
        const std::array<const std::string, 2> debug_extensions = { VK_EXT_DEBUG_UTILS_EXTENSION_NAME,
            VK_EXT_DEBUG_REPORT_EXTENSION_NAME };
        // use a string, not a string view, on some mali devices the memory gets modified
        std::string found_debug_extension;
        for (const vk::ExtensionProperties &prop : vk::enumerateInstanceExtensionProperties()) {
            const std::string_view extension(prop.extensionName.data());
            for (const auto &debug_ext : debug_extensions) {
                if (debug_ext == extension)
                    found_debug_extension = extension;
            }
        }
        const std::string validation_layer = "VK_LAYER_KHRONOS_validation";
        for (const vk::LayerProperties &layer : vk::enumerateInstanceLayerProperties()) {
            if (std::string_view(layer.layerName.data()) == validation_layer) {
                has_validation_layer = true;
                break;
            }
        }

        // debug-only: <files dir>/vk-sync-validation turns on the validation layer with synchronization validation
        bool oracle_sync_validation = false;
#if ECV_ORACLE
        {
            fs::path oracle_root = vita_fs_path;
            if (!oracle_root.has_filename())
                oracle_root = oracle_root.parent_path();
            oracle_sync_validation = fs::exists(oracle_root.parent_path() / "vk-sync-validation");
            if (oracle_sync_validation)
                LOG_WARN("vk-sync-validation flag file present (layer found: {})", has_validation_layer);
        }
#endif
        const bool use_validation_layer = has_validation_layer && !found_debug_extension.empty() && (config.validation_layer || oracle_sync_validation);
        if (has_validation_layer && !found_debug_extension.empty()) {
            if (config.validation_layer)
                LOG_INFO("Enabling vulkan validation layers (has a performance impact but allows better error messages)");
            else
                LOG_INFO("Disabling Vulkan validation layers (may improve performance but provides limited error messages)");
        }
        if (use_validation_layer)
            instance_layers.push_back(validation_layer.c_str());
        if (use_validation_layer) {
            instance_extensions.push_back(found_debug_extension.data());
        }
        // required for the VkValidationFeaturesEXT chain (synchronization validation) below
        bool has_validation_features_ext = false;
        if (use_validation_layer) {
            for (const vk::ExtensionProperties &prop : vk::enumerateInstanceExtensionProperties(std::string(validation_layer))) {
                if (std::string_view(prop.extensionName.data()) == VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME) {
                    instance_extensions.push_back(VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME);
                    has_validation_features_ext = true;
                    break;
                }
            }
            if (!has_validation_features_ext)
                LOG_WARN("VK_EXT_validation_features not available: synchronization validation cannot be enabled");
        }

#endif
#ifdef __APPLE__
        const VkBool32 full_image_swizzle = VK_TRUE;
        const VkBool32 resume_lost_device = VK_TRUE;
#ifndef NDEBUG
        const VkBool32 debug = VK_TRUE;
        const int32_t log_level = 4;
#endif
        vk::LayerSettingEXT layer_settings[] = {
            { kMVKMoltenVKDriverLayerName, "MVK_CONFIG_FULL_IMAGE_VIEW_SWIZZLE", vk::LayerSettingTypeEXT::eBool32, 1,
                &full_image_swizzle },
            { kMVKMoltenVKDriverLayerName, "MVK_CONFIG_RESUME_LOST_DEVICE", vk::LayerSettingTypeEXT::eBool32, 1,
                &resume_lost_device },
#ifndef NDEBUG
            { kMVKMoltenVKDriverLayerName, "MVK_CONFIG_DEBUG", vk::LayerSettingTypeEXT::eBool32, 1, &debug },
            { kMVKMoltenVKDriverLayerName, "MVK_CONFIG_LOG_LEVEL", vk::LayerSettingTypeEXT::eInt32, 1, &log_level },
#endif
        };

        vk::LayerSettingsCreateInfoEXT layer_settings_info = {
            .pNext = nullptr,
            .settingCount = static_cast<uint32_t>(std::size(layer_settings)),
            .pSettings = layer_settings,
        };
        const void *instance_create_pnext = has_layer_settings_extension ? &layer_settings_info : nullptr;
#endif

#ifndef NDEBUG
        static const std::array<vk::ValidationFeatureEnableEXT, 2> enabled_val_features = {
            vk::ValidationFeatureEnableEXT::eSynchronizationValidation,
            vk::ValidationFeatureEnableEXT::eBestPractices,
        };
        vk::ValidationFeaturesEXT validation_features{};
        validation_features.setEnabledValidationFeatures(enabled_val_features);
#endif

        vk::InstanceCreateInfo instance_info{
#ifdef __APPLE__
            .flags = vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR,
            .pNext = instance_create_pnext,
#endif
            .pApplicationInfo = &app_info,
        };
        instance_info.setPEnabledLayerNames(instance_layers);
        instance_info.setPEnabledExtensionNames(instance_extensions);
#if !defined(__APPLE__) && !defined(NDEBUG)
        if (use_validation_layer && has_validation_features_ext && (std::getenv("ECV_SYNC_VALIDATION") || oracle_sync_validation)) {
            validation_features.pNext = instance_info.pNext;
            instance_info.pNext = &validation_features;
            LOG_INFO("Synchronization validation + best-practices enabled (ECV_SYNC_VALIDATION)");
        }
#endif

        instance = vk::createInstance(instance_info);
        VULKAN_HPP_DEFAULT_DISPATCHER.init(instance);

#ifndef NDEBUG
        if (use_validation_layer) {
            // we support two debugging extensions
            if (found_debug_extension == VK_EXT_DEBUG_UTILS_EXTENSION_NAME) {
                vk::DebugUtilsMessengerCreateInfoEXT debug_info{
                    .messageSeverity = vk::DebugUtilsMessageSeverityFlagBitsEXT::eWarning | vk::DebugUtilsMessageSeverityFlagBitsEXT::eError,
                    .messageType = vk::DebugUtilsMessageTypeFlagBitsEXT::eGeneral
                        | vk::DebugUtilsMessageTypeFlagBitsEXT::eValidation | vk::DebugUtilsMessageTypeFlagBitsEXT::ePerformance,
                    .pfnUserCallback = debug_util_callback
                };
                debug_messenger = instance.createDebugUtilsMessengerEXT(debug_info);

            } else if (found_debug_extension == VK_EXT_DEBUG_REPORT_EXTENSION_NAME) {
                vk::DebugReportCallbackCreateInfoEXT report_info{
                    .flags = vk::DebugReportFlagBitsEXT::eError | vk::DebugReportFlagBitsEXT::eWarning,
                    .pfnCallback = debug_report_callback
                };
                debug_report = instance.createDebugReportCallbackEXT(report_info);
            }
        } else if (config.validation_layer && found_debug_extension.empty()) {
            LOG_WARN("Neither VK_EXT_debug_utils nor VK_EXT_debug_report is available: validation messages are unavailable");
        }
#endif
    }

    // Create Surface
    if (!screen_renderer.create())
        return false;

    // Select Physical Device
    {
        std::vector<vk::PhysicalDevice> physical_devices = instance.enumeratePhysicalDevices();

        if (gpu_idx > 0 && gpu_idx <= physical_devices.size()) {
            // force choose the gpu
            physical_device = physical_devices[gpu_idx - 1];
        } else {
            // choose a suitable gpu
            for (const auto &device : physical_devices) {
                if (!device_is_compatible(device))
                    continue;

                using enum vk::PhysicalDeviceType;
                const auto device_type = device.getProperties().deviceType;
                if (!physical_device)
                    physical_device = device;
                else if (physical_device.getProperties().deviceType != device_type) {
                    if (device_type == eDiscreteGpu || device_type == eIntegratedGpu)
                        physical_device = device;
                }

                // if it is not a discrete gpu, try to find a discrete one
                if (device_type == eDiscreteGpu)
                    break;
            }
        }

        if (!physical_device) {
            LOG_ERROR("Failed to select Vulkan physical device.");
            return false;
        }

        physical_device_properties = physical_device.getProperties();
        physical_device_features = physical_device.getFeatures();
        physical_device_memory = physical_device.getMemoryProperties();
        physical_device_queue_families = physical_device.getQueueFamilyProperties();

#ifdef __ANDROID__
        if (custom_driver_requested) {
            custom_driver = android_driver::is_custom_driver_loaded(
                config.current_config.custom_driver_name,
                physical_device_properties.vendorID,
                physical_device_properties.driverVersion,
                physical_device_properties.deviceName.data());
            if (custom_driver)
                LOG_INFO("Custom GPU driver {} injected successfully", config.current_config.custom_driver_name);
            else
                LOG_WARN("Custom Vulkan driver {} fell back to the system Vulkan loader", config.current_config.custom_driver_name);
        }
#endif

        LOG_INFO("Vulkan device: {}", physical_device_properties.deviceName.data());
        LOG_INFO("Driver version: {}", get_driver_version(physical_device_properties.vendorID, physical_device_properties.driverVersion));
    }

    bool support_dedicated_allocations = false;
    // Create Device
    {
        std::vector<vk::DeviceQueueCreateInfo> queue_infos;
        std::vector<std::vector<float>> queue_priorities;
        if (!select_queues(*this, queue_infos, queue_priorities)) {
            LOG_ERROR("Failed to select proper Vulkan queues. This is likely a bug.");
            return false;
        }

        if (!physical_device.getSurfaceSupportKHR(
                general_family_index, screen_renderer.surface)) {
            LOG_ERROR("Failed to select a Vulkan queue that supports presentation. This is likely a bug.");
            return false;
        }

        // use these features (because they are used by the vita GPU) if they are available
        vk::PhysicalDeviceFeatures enabled_features{
            .independentBlend = physical_device_features.independentBlend,
            // programs that blend by themselves (shader/fetch_blend.h)
            .dualSrcBlend = physical_device_features.dualSrcBlend,
            // per-sample framebuffer fetch of multisampled scenes (B140)
            .sampleRateShading = physical_device_features.sampleRateShading,
            // depth range tier ClampClipDistance (gpu_caps.h DepthRangePath)
            .depthClamp = physical_device_features.depthClamp,
            // P1: features the code relies on (BCn/ASTC/ETC2 texture formats, depth bias clamp) are enabled whenever the driver has them;
            // formats are still gated per-format by vkGetPhysicalDeviceFormatProperties
            .depthBiasClamp = physical_device_features.depthBiasClamp,
            .fillModeNonSolid = physical_device_features.fillModeNonSolid,
            .largePoints = physical_device_features.largePoints,
            .wideLines = physical_device_features.wideLines,
            .samplerAnisotropy = physical_device_features.samplerAnisotropy,
            .textureCompressionETC2 = physical_device_features.textureCompressionETC2,
            .textureCompressionASTC_LDR = physical_device_features.textureCompressionASTC_LDR,
            .textureCompressionBC = physical_device_features.textureCompressionBC,
            .occlusionQueryPrecise = physical_device_features.occlusionQueryPrecise,
            .vertexPipelineStoresAndAtomics = physical_device_features.vertexPipelineStoresAndAtomics,
            .fragmentStoresAndAtomics = physical_device_features.fragmentStoresAndAtomics,
            .shaderStorageImageExtendedFormats = physical_device_features.shaderStorageImageExtendedFormats,
            .shaderClipDistance = physical_device_features.shaderClipDistance,
            .shaderInt16 = physical_device_features.shaderInt16,
        };
#if ECV_LAB_PROF
        // lab recorder: per pass instance fragment-shader invocations (overdraw). Only when asked for at boot (<files dir>/lab-prof-stats
        // or ECV_PROF_STATS=1 in the host replay), so a normal debug session runs with exactly the product feature set.
        bool prof_stats_enabled = false;
        {
            fs::path prof_root = vita_fs_path;
            if (!prof_root.has_filename())
                prof_root = prof_root.parent_path();
            if (physical_device_features.pipelineStatisticsQuery && ecv::oracle::prof::want_pipeline_stats(prof_root.parent_path().string().c_str())) {
                enabled_features.pipelineStatisticsQuery = VK_TRUE;
                prof_stats_enabled = true;
            }
        }
#endif

        // look for optional extensions
        std::vector<const char *> device_extensions = required_device_extensions_for(physical_device_properties);
        bool temp_bool;
        bool support_half_floats = false;
        bool support_buffer_device_address = false;
        bool support_external_memory = false;
        bool support_shader_interlock = false;
        bool support_sync2 = false;
        bool support_timeline = false;
        bool support_dyn_rendering = false;
        bool support_ext_dyn_state = false;
        bool support_pipeline_cache_control = false;
        bool support_vertex_input_dynamic_state = false;
        bool support_pipeline_library = false;
        bool support_gpl = false;
        bool support_local_read = false;
        bool support_float_controls = false;
        const std::map<std::string_view, bool *> optional_extensions = {
            // SignedZeroInfNanPreserve for the programs that test for NaN (core in Vulkan 1.2)
            { VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME, &support_float_controls },
            { vk::KHRGetMemoryRequirements2ExtensionName, &temp_bool },
            // can be used by vma to improve performance
            { vk::KHRDedicatedAllocationExtensionName, &support_dedicated_allocations },
            // used to tell the driver this application is high priority
            // can be used to specify which format will be used by mutable images
            { vk::KHRImageFormatListExtensionName, &surface_cache.support_image_format_specifier },
            { vk::KHRExternalMemoryExtensionName, &temp_bool },
            { vk::KHRDeviceGroupExtensionName, &temp_bool },
            // can host memory directly be used for gxm memory
            { vk::EXTExternalMemoryHostExtensionName, &support_external_memory },
            // also needed for reading mapped memory in the shader
            { vk::KHRBufferDeviceAddressExtensionName, &support_buffer_device_address },
            // needed for uniform uvec2 arrays not to take twice the size
            { vk::KHRUniformBufferStandardLayoutExtensionName, &support_standard_layout },
            // needed for FSR and for the F16 instructions of the shaders
            { vk::KHRShaderFloat16Int8ExtensionName, &support_half_floats },
            // used for accurate programmable blending on desktop GPUs
            { vk::EXTFragmentShaderInterlockExtensionName, &support_shader_interlock },
            { vk::EXTDeviceFaultExtensionName, &support_device_fault },
            // live per-heap budget/usage: the texture cache gives memory back before the heap runs out (texture_memory.h)
            { VK_EXT_MEMORY_BUDGET_EXTENSION_NAME, &support_memory_budget },
            // barrier granularity of the sync tracker (vkutil/sync_tracker.h); legacy masks otherwise
            { vk::KHRSynchronization2ExtensionName, &support_sync2 },
            // submit/frame completion tracking through one timeline semaphore (strategy table: SubmitTracking)
            { VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME, &support_timeline },
            // cull mode as dynamic state (strategy: extended_dynamic_state)
            { VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME, &support_ext_dyn_state },
            // non-blocking pipeline cache hit check in async mode
            { VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME, &support_pipeline_cache_control },
            // dynamic vertex input state to eliminate stride/offset pipeline permutations
            { VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME, &support_vertex_input_dynamic_state },
            // modular pipeline libraries for near-zero link hitches + async LTO (Adreno 840 etc.)
            { VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME, &support_pipeline_library },
            { VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME, &support_gpl },
            // dynamic rendering + local read (RenderPath::DynamicRendering) and the extensions they depend on on a Vulkan 1.1 instance
            { VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME, &support_dyn_rendering },
            { VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME, &support_local_read },
            { VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME, &temp_bool },
            { VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME, &temp_bool },
            { VK_KHR_MULTIVIEW_EXTENSION_NAME, &temp_bool },
            { VK_KHR_MAINTENANCE_2_EXTENSION_NAME, &temp_bool },
#ifdef __APPLE__
            // Needed to create the MoltenVK device
            { vk::KHRPortabilitySubsetExtensionName, &temp_bool },
#endif
            // used for coherent framebuffer fetch. Mali drivers predating the EXT promotion expose the original ARM name instead
            { VK_EXT_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME, &support_rasterized_order_access },
            { VK_ARM_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME, &support_rasterized_order_access },
#ifdef __ANDROID__
            // dependencies of VK_ANDROID_external_memory_android_hardware_buffer
            { VK_KHR_BIND_MEMORY_2_EXTENSION_NAME, &temp_bool },
            { VK_KHR_SAMPLER_YCBCR_CONVERSION_EXTENSION_NAME, &temp_bool },
            { VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME, &temp_bool },
            // used for memory trapping in android
            { VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME, &support_android_buffer_import },
            { VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, &support_unix_fd_import },
            { VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME, &support_display_timing },
#endif
        };

#ifndef NDEBUG
        std::string available_extensions;
        uint32_t available_extension_count = 0;
#endif
        for (const vk::ExtensionProperties &ext : physical_device.enumerateDeviceExtensionProperties()) {
#ifndef NDEBUG
            available_extension_count++;
            available_extensions += (available_extensions.empty() ? "" : ", ") + std::string(ext.extensionName.data());
#endif
            auto it = optional_extensions.find(ext.extensionName.data());
            if (it != optional_extensions.end()) {
                // this extension is available on the GPU
                *it->second = true;
                device_extensions.push_back(it->first.data());
            }
        }

#ifndef NDEBUG
        {
            std::string enabled;
            for (const char *ext : device_extensions)
                enabled += (enabled.empty() ? "" : ", ") + std::string(ext);
            LOG_INFO("Device extensions: {} available, {} enabled: {}", available_extension_count, device_extensions.size(), enabled);
            LOG_INFO("All available device extensions: {}", available_extensions);
        }
#endif

        // mirror-clamp address mode and YCbCr conversion (P4/P6), see sampler_support.cpp
        vk::PhysicalDeviceSamplerYcbcrConversionFeatures ycbcr_features{};
        select_sampler_device_support(physical_device, physical_device.enumerateDeviceExtensionProperties(), device_extensions, sampler_device_support, ycbcr_features);

        bool support_memory_mapping = true;
        const bool has_features2_khr = VULKAN_HPP_DEFAULT_DISPATCHER.vkGetPhysicalDeviceFeatures2KHR != nullptr;
        support_buffer_device_address &= has_features2_khr;
        support_sync2 &= has_features2_khr;
        if (support_sync2) {
            auto sync2_features = physical_device.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceSynchronization2Features>();
            support_sync2 = static_cast<bool>(sync2_features.get<vk::PhysicalDeviceSynchronization2Features>().synchronization2);
        }
        support_standard_layout &= has_features2_khr;
        if (support_buffer_device_address) {
            auto features = physical_device.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceBufferDeviceAddressFeatures>();
            support_buffer_device_address &= static_cast<bool>(features.get<vk::PhysicalDeviceBufferDeviceAddressFeatures>().bufferDeviceAddress);
        }
        support_memory_mapping &= support_buffer_device_address;

        if (support_standard_layout) {
            auto features = physical_device.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceUniformBufferStandardLayoutFeatures>();
            support_standard_layout &= static_cast<bool>(features.get<vk::PhysicalDeviceUniformBufferStandardLayoutFeatures>().uniformBufferStandardLayout);
        }
        support_memory_mapping &= support_standard_layout;

#ifdef __APPLE__
        // we need to make a copy of the vertex buffer for moltenvk, so disable memory mapping
        support_memory_mapping = false;
#endif

#ifdef __ANDROID__
        support_android_buffer_import &= android_get_device_api_level() >= 26;
        support_unix_fd_import &= android_get_device_api_level() >= 26;
#endif

        bool has_cached_host_memory = false;
        for (uint32_t i = 0; i < physical_device_memory.memoryTypeCount; i++) {
            const vk::MemoryPropertyFlags f = physical_device_memory.memoryTypes[i].propertyFlags;
            const bool visible = static_cast<bool>(f & vk::MemoryPropertyFlagBits::eHostVisible);
            const bool coherent = static_cast<bool>(f & vk::MemoryPropertyFlagBits::eHostCoherent);
            const bool cached = static_cast<bool>(f & vk::MemoryPropertyFlagBits::eHostCached);
            LOG_INFO("memory type {}: heap {} visible={} coherent={} cached={} device_local={}", i, physical_device_memory.memoryTypes[i].heapIndex, visible, coherent, cached, static_cast<bool>(f & vk::MemoryPropertyFlagBits::eDeviceLocal));
            if (visible && coherent && cached)
                has_cached_host_memory = true;
        }
        if (!has_cached_host_memory)
            LOG_WARN("No host-cached Vulkan memory type: Page Table is unavailable; Native Buffer checks the actual AHardwareBuffer CPU mapping");

        // Find which memory mapping methods are supported by the GPU
        supported_mapping_methods_mask = (1 << static_cast<int>(MappingMethod::Disabled));
        if (support_memory_mapping) {
            // No additional check needed for these methods
            mapping_method = MappingMethod::DoubleBuffer;
            supported_mapping_methods_mask |= (1 << static_cast<int>(MappingMethod::DoubleBuffer));
            if (has_cached_host_memory)
                supported_mapping_methods_mask |= (1 << static_cast<int>(MappingMethod::PageTable));

            if (support_external_memory) {
                // disable this extension on GPUs with an alignment requirement higher than 4096 (should only
                // concern a few intel iGPUs)
                auto props = physical_device.getProperties2KHR<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceExternalMemoryHostPropertiesEXT>();
                support_external_memory = (props.get<vk::PhysicalDeviceExternalMemoryHostPropertiesEXT>().minImportedHostPointerAlignment <= 4096);
            }

            if (support_external_memory)
                supported_mapping_methods_mask |= (1 << static_cast<int>(MappingMethod::ExernalHost));

#ifdef __ANDROID__
            if (native_buffer_supported(support_memory_mapping, support_android_buffer_import, support_unix_fd_import))
                supported_mapping_methods_mask |= (1 << static_cast<int>(MappingMethod::NativeBuffer));
#endif
        }

        // The queues keep the priority every application has. With a high one the GPU does nothing for anybody else while a heavy game keeps it
        // busy: the menu over the game and the system's own bars wait for seconds, until Android says that they do not answer.

        if (support_half_floats) {
            // the extension may offer 8-bit integers only
            auto props = physical_device.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceShaderFloat16Int8Features>();
            support_half_floats = static_cast<bool>(props.get<vk::PhysicalDeviceShaderFloat16Int8Features>().shaderFloat16);
        }
        support_fsr = support_half_floats && physical_device_features.shaderInt16;

        if (support_rasterized_order_access) {
            auto props = physical_device.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT>();
            support_rasterized_order_access = static_cast<bool>(props.get<vk::PhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT>().rasterizationOrderColorAttachmentAccess);
            // although both should never be supported at the same time, rasterized order access is far better than shader interlock
            support_shader_interlock = false;
        }

        support_shader_interlock &= static_cast<bool>(physical_device_features.fragmentStoresAndAtomics);

        // ---- capability layer: probe once, pick every path from what the driver exposes (gpu_caps.h) ----
        {
            gpu_caps = probe_gpu_caps(physical_device, physical_device.enumerateDeviceExtensionProperties(), has_features2_khr);
            {
                const DriverFacts facts = driver_facts(gpu_caps.identity);
                present_gui_in_own_pass = facts.present_gui_in_own_pass;
                swapchain_storage_unsupported = facts.swapchain_storage_unsupported;
            }
            gpu_caps.sync2 = support_sync2;
            gpu_caps.roaa_color = support_rasterized_order_access;
            gpu_caps.shader_interlock = support_shader_interlock;
            gpu_caps.input_attachment_self_dependency = true;
            ForcedPaths forced = read_forced_paths(std::string()); // ECV_FORCE_PATHS environment variable (debug builds, host replay)
#if ECV_ORACLE
            {
                fs::path oracle_root = vita_fs_path;
                if (!oracle_root.has_filename())
                    oracle_root = oracle_root.parent_path();
                forced = read_forced_paths(oracle_root.parent_path().string());
                // <files dir>/ecv-sync-log: one log line per emitted barrier with its hazard class (hazard logger)
                // vk-sync-validation / ecv-sync-observe: the lab gate runs also count samples that need a barrier the pass dependencies do not give
                if (fs::exists(oracle_root.parent_path() / "vk-sync-validation") || fs::exists(oracle_root.parent_path() / "ecv-sync-observe"))
                    vkutil::sync::config().observe_samples = true;
                if (fs::exists(oracle_root.parent_path() / "ecv-sync-log")) {
                    vkutil::sync::config().log_hazards = true;
                    vkutil::sync::config().log = [](const char *line) { LOG_INFO("{}", line); };
                }
            }
#endif
#ifndef NDEBUG
            if (std::getenv("ECV_SYNC_FULL"))
                vkutil::sync::config().full_barrier = true; // every tracker barrier widened to ALL_COMMANDS (host A/B for missing barriers)
            if (std::getenv("ECV_SYNC_LOG")) {
                vkutil::sync::config().log_hazards = true;
                vkutil::sync::config().log = [](const char *line) { LOG_INFO("{}", line); };
            }
#endif
            // sampled-surface hazard check: only for runs that look for hazards (no per-draw cost otherwise)
#ifndef NDEBUG
            vkutil::sync::config().observe_samples |= std::getenv("ECV_SYNC_OBSERVE") != nullptr || vkutil::sync::config().log_hazards;
#endif
            gpu_forced = forced;
#ifndef NDEBUG
            if (forced.sync_compile) {
                pipeline_cache.set_async_compilation(false); // a config value set before init (VKState::set_async_compilation) is overridden here
                LOG_WARN("GPU paths: forced sync-compile: async pipeline compilation off (lab)");
#if ECV_ORACLE && defined(__ANDROID__)
                __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "paths sync_compile=1");
#endif
            }
#endif
            gpu_strategy = choose_strategy(gpu_caps, forced);
            // apply the table: the existing renderer paths follow the strategy instead of their own ad-hoc probes
            // ROAA stays on for the dynamic path too (it makes the pipeline blend state coherent); only the input-attachment / copy rungs turn it off
            support_rasterized_order_access = gpu_caps.roaa_color && gpu_strategy.fbfetch != FbFetchPath::InputAttachmentBarrier && gpu_strategy.fbfetch != FbFetchPath::CopySnapshot;
            support_shader_interlock = gpu_strategy.use_shader_interlock;
            support_sync2 = gpu_strategy.barriers == BarrierStyle::Sync2;
            support_timeline = gpu_strategy.submit == SubmitTracking::TimelineSemaphore;
            support_dyn_rendering = support_local_read = gpu_strategy.render_path == RenderPath::DynamicRendering;
            use_dynamic_rendering = support_dyn_rendering;
            // USSE buffer stores need the stage's stores-and-atomics feature (the translator drops a store the device cannot run)
            features.support_vertex_stores = gpu_caps.vertex_stores_and_atomics && !forced.no_vertex_stores;
            features.support_fragment_stores = gpu_caps.fragment_stores_and_atomics;
            // the GXM mask bit (one per sample, written by mask update programs, tested by every fragment of the scene) is a storage
            // image the fragment stage writes
            features.use_mask_bit = gpu_caps.fragment_stores_and_atomics;
            support_ext_dyn_state = gpu_strategy.extended_dynamic_state;
            if (support_pipeline_cache_control && has_features2_khr) {
                const auto pccc = physical_device.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDevicePipelineCreationCacheControlFeatures>();
                support_pipeline_cache_control = static_cast<bool>(pccc.get<vk::PhysicalDevicePipelineCreationCacheControlFeatures>().pipelineCreationCacheControl);
            } else {
                support_pipeline_cache_control = false;
            }
            if (support_vertex_input_dynamic_state && has_features2_khr) {
                const auto vids = physical_device.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceVertexInputDynamicStateFeaturesEXT>();
                support_vertex_input_dynamic_state = static_cast<bool>(vids.get<vk::PhysicalDeviceVertexInputDynamicStateFeaturesEXT>().vertexInputDynamicState);
            } else {
                support_vertex_input_dynamic_state = false;
            }
            use_pipeline_cache_control = support_pipeline_cache_control;
            // Qualcomm proprietary drivers misconfigure integer vertex attribute formats
            // (e.g. P4G 2D UI U16 texcoords emulated as R16G16Uint) under vkCmdSetVertexInputEXT.
            // ARM proprietary drivers lack safe VIDS as well. Turnip / desktop keep dynamic VIDS.
            use_vertex_input_dynamic_state = support_vertex_input_dynamic_state
                && !is_arm_proprietary(gpu_caps.identity)
                && !is_qualcomm_proprietary(gpu_caps.identity);
            eds_dynamic_mask = support_ext_dyn_state ? EDS_ALL_FULL : EDS_NONE;
            stencil_ops_lost = driver_facts(gpu_caps.identity).stencil_ops_lost;
            fetches_unaligned_vertices = driver_facts(gpu_caps.identity).fetches_unaligned_vertices;
            converting_copies_allocate = driver_facts(gpu_caps.identity).converting_copies_allocate || gpu_forced.copies_by_buffer;
#if ECV_ORACLE
            {
                fs::path eds_root = vita_fs_path;
                if (!eds_root.has_filename())
                    eds_root = eds_root.parent_path();
                if (std::FILE *eds_f = std::fopen((eds_root.parent_path() / "lab-eds-mask").string().c_str(), "rb")) {
                    char buf[32]{};
                    const size_t n = std::fread(buf, 1, sizeof(buf) - 1, eds_f);
                    std::fclose(eds_f);
                    if (n > 0 && support_ext_dyn_state) {
                        const uint32_t forced_mask = static_cast<uint32_t>(std::strtoul(buf, nullptr, 0)) & EDS_ALL_FULL;
                        eds_dynamic_mask = forced_mask;
                        LOG_WARN("lab-eds-mask: forcing eds_dynamic_mask=0x{:x}", eds_dynamic_mask);
                    }
                }
            }
#endif
            use_extended_dynamic_state = (eds_dynamic_mask != EDS_NONE);
            use_extended_dynamic_state_full = (eds_dynamic_mask == EDS_ALL_FULL);
            bool gpl_feature = false;
            bool gpl_fast_linking = false;
            if (support_pipeline_library && support_gpl && has_features2_khr) {
                const auto gpl_feats = physical_device.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceGraphicsPipelineLibraryFeaturesEXT>();
                gpl_feature = static_cast<bool>(gpl_feats.get<vk::PhysicalDeviceGraphicsPipelineLibraryFeaturesEXT>().graphicsPipelineLibrary);
                const auto gpl_props = physical_device.getProperties2KHR<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceGraphicsPipelineLibraryPropertiesEXT>();
                gpl_fast_linking = static_cast<bool>(gpl_props.get<vk::PhysicalDeviceGraphicsPipelineLibraryPropertiesEXT>().graphicsPipelineLibraryFastLinking);
            }
            use_graphics_pipeline_library = support_pipeline_library && support_gpl && gpl_feature && gpl_fast_linking
                && use_extended_dynamic_state_full && !features.support_shader_interlock;
#if ECV_ORACLE
            {
                fs::path gpl_root = vita_fs_path;
                if (!gpl_root.has_filename())
                    gpl_root = gpl_root.parent_path();
                if (use_graphics_pipeline_library && fs::exists(gpl_root.parent_path() / "lab-no-gpl")) {
                    use_graphics_pipeline_library = false;
                    LOG_WARN("lab-no-gpl: forcing use_graphics_pipeline_library=false");
                }
            }
#endif
            use_copy_snapshot = gpu_strategy.fbfetch == FbFetchPath::CopySnapshot;
            // the optional-extension map enables everything the driver lists; extensions of paths that were not selected stay off
            // multisampled GXM scenes (B140, msaa.cpp) need render pass 2 + depth/stencil resolve on the VkRenderPass path
            const bool msaa_wanted = gpu_caps.render_pass2 && gpu_strategy.msaa_resolve == MsaaResolvePath::ResolveAttachment && !use_dynamic_rendering;
            const bool has_ext_roaa = std::any_of(device_extensions.begin(), device_extensions.end(), [](const char *e) {
                return std::string_view(e) == VK_EXT_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME;
            });
            std::erase_if(device_extensions, [&](const char *e) {
                const std::string_view n(e);
                if (!use_dynamic_rendering && (n == VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME || n == VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME))
                    return true;
                if (!use_dynamic_rendering && !msaa_wanted
                    && (n == VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME || n == VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME
                        || n == VK_KHR_MULTIVIEW_EXTENSION_NAME || n == VK_KHR_MAINTENANCE_2_EXTENSION_NAME))
                    return true;
                if ((n == VK_EXT_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME || n == VK_ARM_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME)
                    && !support_rasterized_order_access)
                    return true;
                if (has_ext_roaa && n == VK_ARM_RASTERIZATION_ORDER_ATTACHMENT_ACCESS_EXTENSION_NAME)
                    return true;
                if (!support_ext_dyn_state && n == VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME)
                    return true;
                if (!use_pipeline_cache_control && n == VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME)
                    return true;
                if (!use_vertex_input_dynamic_state && n == VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME)
                    return true;
                if (!use_graphics_pipeline_library && (n == VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME || n == VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME))
                    return true;
                return !support_timeline && n == VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME;
            });
            vkutil::sync::config().use_sync2 = support_sync2;
            LOG_INFO("GPU paths: {}", describe(gpu_caps, gpu_strategy));
            publish_paths_line(describe(gpu_caps, gpu_strategy) + mapping_paths);
            LOG_INFO("GPU caps: sync2={} timeline={} roaa={} interlock={} dyn_rendering={} local_read={} tile_image={} ds_resolve={} (depth modes 0x{:X}) "
                     "lazy_memory={} msaa_color=0x{:X} msaa_depth=0x{:X} host_coherent={} host_coherent_cached={} max_sets={} input_attachments={} pccc={} vids={} eds_mask=0x{:x} gpl={}",
                gpu_caps.sync2, gpu_caps.timeline_semaphore, gpu_caps.roaa_color, gpu_caps.shader_interlock, gpu_caps.dynamic_rendering,
                gpu_caps.dynamic_rendering_local_read, gpu_caps.shader_tile_image, gpu_caps.depth_stencil_resolve, gpu_caps.ds_resolve_depth_modes,
                gpu_caps.lazily_allocated_memory, gpu_caps.framebuffer_color_sample_counts, gpu_caps.framebuffer_depth_sample_counts,
                gpu_caps.host_visible_coherent, gpu_caps.host_visible_coherent_cached, gpu_caps.max_bound_descriptor_sets,
                gpu_caps.max_per_stage_input_attachments, use_pipeline_cache_control, use_vertex_input_dynamic_state, eds_dynamic_mask, use_graphics_pipeline_library);
            if (gpu_strategy.force_rejected)
                LOG_WARN("A forced GPU path is not supported/implemented here; the table above is what actually runs");
        }

        // support_shader_interlock = false; // Nick - Useful for testing as RenderDoc won't always let you debug a shader with this on

        if (support_shader_interlock) {
            auto props = physical_device.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceFragmentShaderInterlockFeaturesEXT>();
            support_shader_interlock = static_cast<bool>(props.get<vk::PhysicalDeviceFragmentShaderInterlockFeaturesEXT>().fragmentShaderSampleInterlock);
            features.support_shader_interlock = support_shader_interlock;
        }

        const vk::FormatFeatureFlags raw_u16_feats = physical_device.getFormatProperties(vk::Format::eR16G16B16A16Uint).optimalTilingFeatures;
        const bool raw_u16_supported = (raw_u16_feats & vk::FormatFeatureFlagBits::eStorageImage)
            && (raw_u16_feats & vk::FormatFeatureFlagBits::eColorAttachment);
        dual_source_blend = physical_device_features.dualSrcBlend && physical_device_properties.limits.maxFragmentDualSrcAttachments >= 1;
        features.preserve_f16_nan_as_u16 = static_cast<bool>(physical_device_features.independentBlend) && raw_u16_supported;
        if (physical_device_features.independentBlend && !raw_u16_supported)
            LOG_WARN("Disabling preserve_f16_nan_as_u16: R16G16B16A16Uint lacks storage/color-attachment support (features 0x{:X})", static_cast<uint32_t>(raw_u16_feats));

        // Programs that test for NaN declare SignedZeroInfNanPreserve (shader/spirv_recompiler.cpp). Without it a driver may assume NaN
        // and Inf never occur and fold the test away (Adreno 840 stock: NaN from the Uncharted wall shader reached the HDR buffer).
        if (support_float_controls || physical_device_properties.apiVersion >= VK_API_VERSION_1_2) {
            const auto float_controls = physical_device.getProperties2KHR<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceFloatControlsProperties>();
            features.preserve_float_nan = static_cast<bool>(float_controls.get<vk::PhysicalDeviceFloatControlsProperties>().shaderSignedZeroInfNanPreserveFloat32);
            features.preserve_half_nan = static_cast<bool>(float_controls.get<vk::PhysicalDeviceFloatControlsProperties>().shaderSignedZeroInfNanPreserveFloat16);
        }

        features.half_arithmetic = support_half_floats;

        // the Vita depth range rule (gpu_caps.h DepthRangePath)
        features.support_clip_distance = gpu_strategy.depth_range == DepthRangePath::ClampClipDistance;

        // a vertex program's own clip planes are unrelated to the depth clamp so they only need the device feature
        features.support_gxm_clip_planes = static_cast<bool>(physical_device_features.shaderClipDistance);

        vk::StructureChain<vk::DeviceCreateInfo,
            vk::PhysicalDeviceBufferDeviceAddressFeatures,
            vk::PhysicalDeviceUniformBufferStandardLayoutFeatures,
            vk::PhysicalDeviceShaderFloat16Int8Features,
            vk::PhysicalDeviceFragmentShaderInterlockFeaturesEXT,
            vk::PhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT,
            vk::PhysicalDeviceFaultFeaturesEXT,
            vk::PhysicalDeviceSynchronization2Features,
            vk::PhysicalDeviceTimelineSemaphoreFeatures,
            vk::PhysicalDeviceExtendedDynamicStateFeaturesEXT,
            vk::PhysicalDevicePipelineCreationCacheControlFeatures,
            vk::PhysicalDeviceVertexInputDynamicStateFeaturesEXT,
            vk::PhysicalDeviceGraphicsPipelineLibraryFeaturesEXT,
            vk::PhysicalDeviceDynamicRenderingFeatures,
            vk::PhysicalDeviceDynamicRenderingLocalReadFeatures>
            device_info{
                vk::DeviceCreateInfo{
                    .pEnabledFeatures = &enabled_features },
                vk::PhysicalDeviceBufferDeviceAddressFeatures{
                    .bufferDeviceAddress = VK_TRUE },
                vk::PhysicalDeviceUniformBufferStandardLayoutFeatures{
                    .uniformBufferStandardLayout = VK_TRUE },
                vk::PhysicalDeviceShaderFloat16Int8Features{
                    .shaderFloat16 = VK_TRUE },
                vk::PhysicalDeviceFragmentShaderInterlockFeaturesEXT{
                    .fragmentShaderSampleInterlock = VK_TRUE },
                vk::PhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT{
                    .rasterizationOrderColorAttachmentAccess = VK_TRUE },
                vk::PhysicalDeviceFaultFeaturesEXT{
                    .deviceFault = VK_TRUE },
                vk::PhysicalDeviceSynchronization2Features{
                    .synchronization2 = VK_TRUE },
                vk::PhysicalDeviceTimelineSemaphoreFeatures{
                    .timelineSemaphore = VK_TRUE },
                vk::PhysicalDeviceExtendedDynamicStateFeaturesEXT{
                    .extendedDynamicState = VK_TRUE },
                vk::PhysicalDevicePipelineCreationCacheControlFeatures{
                    .pipelineCreationCacheControl = VK_TRUE },
                vk::PhysicalDeviceVertexInputDynamicStateFeaturesEXT{
                    .vertexInputDynamicState = VK_TRUE },
                vk::PhysicalDeviceGraphicsPipelineLibraryFeaturesEXT{
                    .graphicsPipelineLibrary = VK_TRUE },
                vk::PhysicalDeviceDynamicRenderingFeatures{
                    .dynamicRendering = VK_TRUE },
                vk::PhysicalDeviceDynamicRenderingLocalReadFeatures{
                    .dynamicRenderingLocalRead = VK_TRUE }
            };
        device_info.get().setQueueCreateInfos(queue_infos);
        device_info.get().setPEnabledExtensionNames(device_extensions);

        if (!support_memory_mapping)
            device_info.unlink<vk::PhysicalDeviceBufferDeviceAddressFeatures>();

        if (!support_standard_layout)
            device_info.unlink<vk::PhysicalDeviceUniformBufferStandardLayoutFeatures>();

        if (!support_rasterized_order_access)
            device_info.unlink<vk::PhysicalDeviceRasterizationOrderAttachmentAccessFeaturesEXT>();

        if (!support_half_floats)
            device_info.unlink<vk::PhysicalDeviceShaderFloat16Int8Features>();

        if (!support_shader_interlock)
            device_info.unlink<vk::PhysicalDeviceFragmentShaderInterlockFeaturesEXT>();

        if (support_device_fault) {
            const auto supported_fault = physical_device.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceFaultFeaturesEXT>();
            support_device_fault = supported_fault.get<vk::PhysicalDeviceFaultFeaturesEXT>().deviceFault;
        }
        if (!support_device_fault)
            device_info.unlink<vk::PhysicalDeviceFaultFeaturesEXT>();
        if (!support_sync2)
            device_info.unlink<vk::PhysicalDeviceSynchronization2Features>();
        if (!support_timeline)
            device_info.unlink<vk::PhysicalDeviceTimelineSemaphoreFeatures>();
        if (!support_ext_dyn_state)
            device_info.unlink<vk::PhysicalDeviceExtendedDynamicStateFeaturesEXT>();
        if (!use_pipeline_cache_control)
            device_info.unlink<vk::PhysicalDevicePipelineCreationCacheControlFeatures>();
        if (!use_vertex_input_dynamic_state)
            device_info.unlink<vk::PhysicalDeviceVertexInputDynamicStateFeaturesEXT>();
        if (!use_graphics_pipeline_library)
            device_info.unlink<vk::PhysicalDeviceGraphicsPipelineLibraryFeaturesEXT>();
        if (!support_dyn_rendering) {
            device_info.unlink<vk::PhysicalDeviceDynamicRenderingFeatures>();
            device_info.unlink<vk::PhysicalDeviceDynamicRenderingLocalReadFeatures>();
        }

        if (sampler_device_support.ycbcr_conversion) {
            ycbcr_features.pNext = const_cast<void *>(device_info.get().pNext);
            device_info.get().pNext = &ycbcr_features;
        }

        device = physical_device.createDevice(device_info.get());
        VULKAN_HPP_DEFAULT_DISPATCHER.init(device);
        watch_destroyed_handles();
        if (use_vertex_input_dynamic_state && !VULKAN_HPP_DEFAULT_DISPATCHER.vkCmdSetVertexInputEXT) {
            LOG_WARN("Disabling vertex_input_dynamic_state: vkCmdSetVertexInputEXT function pointer unavailable");
            use_vertex_input_dynamic_state = false;
        }
        sampler_support = make_sampler_support(physical_device_properties, enabled_features, sampler_device_support);
#if ECV_LAB_PROF
        ecv::oracle::prof::gpu_device(reinterpret_cast<uint64_t>(static_cast<VkDevice>(device)),
            general_family_index < physical_device_queue_families.size() ? physical_device_queue_families[general_family_index].timestampValidBits : 0,
            physical_device_properties.limits.timestampPeriod, prof_stats_enabled, physical_device_properties.deviceName.data());
#endif
        if (support_timeline) {
            const vk::SemaphoreTypeCreateInfo type_info{ .semaphoreType = vk::SemaphoreType::eTimeline, .initialValue = 0 };
            const vk::SemaphoreCreateInfo sem_info{ .pNext = &type_info };
            submit_timeline = device.createSemaphore(sem_info);
            submit_counter = 0;
        }
    }

#if ECV_ORACLE
    if (std::FILE *off = std::fopen("/sdcard/Android/data/com.sbro.emucorev/files/lab-nodecodecost", "rb")) {
        std::fclose(off); // lab A/B switch: no decode timestamps
    } else
#endif
    if (!driver_facts(gpu_caps.identity).fixed_texture_decode_budget) {
        decode_cost.init(device, submit_timeline,
            general_family_index < physical_device_queue_families.size() ? physical_device_queue_families[general_family_index].timestampValidBits : 0,
            physical_device_properties.limits.timestampPeriod);
    }

    // Get Queues
    general_queue = device.getQueue(general_family_index, 0);
    transfer_queue = device.getQueue(transfer_family_index, 0);
    // A second queue of the general family (all of the family's queues were created, and every queue of a
    // family presents to the same surfaces) lets presentation run on its own thread.
    present_queue = general_queue;
    if (general_family_index < physical_device_queue_families.size()
        && physical_device_queue_families[general_family_index].queueCount > 1)
        present_queue = device.getQueue(general_family_index, 1);

    // Create Command Pools
    {
        vk::CommandPoolCreateInfo general_pool_info{
            .flags = vk::CommandPoolCreateFlagBits::eResetCommandBuffer, // Flags
            .queueFamilyIndex = general_family_index // Queue Family Index
        };

        vk::CommandPoolCreateInfo transfer_pool_info{
            .flags = vk::CommandPoolCreateFlagBits::eTransient, // Flags
            .queueFamilyIndex = transfer_family_index // Queue Family Index
        };

        general_command_pool = device.createCommandPool(general_pool_info);
        transfer_command_pool = device.createCommandPool(transfer_pool_info);

        general_pool_info.flags |= vk::CommandPoolCreateFlagBits::eTransient;
        multithread_command_pool = device.createCommandPool(general_pool_info);
    }

    // Allocate Memory for Images and Buffers
    {
        const uint64_t block_bytes = memory_block_bytes(config.current_config.resolution_multiplier);
        block_stock = &memory_stock;
        memory_stock.start(
            block_bytes,
            [device = static_cast<VkDevice>(device)](const MemoryKind &kind, VkDeviceMemory &memory) {
                const VkMemoryAllocateFlagsInfo flags{ .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = kind.flags };
                const VkMemoryAllocateInfo info{ .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = kind.flags ? &flags : nullptr,
                    .allocationSize = kind.size, .memoryTypeIndex = kind.type };
                return VULKAN_HPP_DEFAULT_DISPATCHER.vkAllocateMemory(device, &info, nullptr, &memory) == VK_SUCCESS;
            },
            [device = static_cast<VkDevice>(device)](const VkDeviceMemory &memory) { VULKAN_HPP_DEFAULT_DISPATCHER.vkFreeMemory(device, memory, nullptr); },
            [] {
#ifdef __ANDROID__
                pthread_setname_np(pthread_self(), "ecv-gpu-memory");
#endif
            });

        vma::VulkanFunctions vulkan_functions{
            .vkGetInstanceProcAddr = VULKAN_HPP_DEFAULT_DISPATCHER.vkGetInstanceProcAddr,
            .vkGetDeviceProcAddr = VULKAN_HPP_DEFAULT_DISPATCHER.vkGetDeviceProcAddr,
            .vkAllocateMemory = allocate_block,
            .vkFreeMemory = free_block
        };

        vma::AllocatorCreateInfo allocator_info = {
            // Guest mappings, the render worker and presentation can allocate concurrently,
            // including during cold state restoration. Keep VMA's internal locking enabled.
            .flags = {},
            .physicalDevice = physical_device,
            .device = device,
            .preferredLargeHeapBlockSize = block_bytes,
            .pVulkanFunctions = &vulkan_functions,
            .instance = instance,
            .vulkanApiVersion = VK_API_VERSION_1_0,
        };

        if (support_dedicated_allocations)
            allocator_info.flags |= vma::AllocatorCreateFlagBits::eKhrDedicatedAllocation;
        // VMA reads the heap budget through vkGetPhysicalDeviceMemoryProperties2KHR (instance properties2 is required for it)
        if (support_memory_budget && VULKAN_HPP_DEFAULT_DISPATCHER.vkGetPhysicalDeviceMemoryProperties2KHR != nullptr)
            allocator_info.flags |= vma::AllocatorCreateFlagBits::eExtMemoryBudget;
        else
            support_memory_budget = false;

        // if memory mapping is supported
        if (supported_mapping_methods_mask > 1)
            allocator_info.flags |= vma::AllocatorCreateFlagBits::eBufferDeviceAddress;

        allocator = vma::createAllocator(allocator_info);
        vkutil::init(allocator);
    }

    // create the default image and buffer
    {
        default_buffer = vkutil::Buffer(KiB(4));
        default_buffer.init_buffer(vk::BufferUsageFlagBits::eVertexBuffer);
        if (supported_mapping_methods_mask > 1 && dual_source_blend && gpu_caps.fragment_stores_and_atomics) { // > 1: the GPU knows addresses
            fetch_watch_buffer = vkutil::Buffer(renderer::FetchWatch::bytes);
            constexpr vma::AllocationCreateInfo watched = {
                .flags = vma::AllocationCreateFlagBits::eHostAccessRandom | vma::AllocationCreateFlagBits::eMapped,
                .usage = vma::MemoryUsage::eAutoPreferHost,
                .requiredFlags = vk::MemoryPropertyFlagBits::eHostCoherent,
            };
            fetch_watch_buffer.init_buffer(vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress, watched);
            fetch_watch.start(static_cast<uint32_t *>(fetch_watch_buffer.mapped_data), device.getBufferAddress(vk::BufferDeviceAddressInfo{ .buffer = fetch_watch_buffer.buffer }));
        }

        // create the default image, it must be cleared then transitioned
        default_image = vkutil::Image(1, 1, vk::Format::eR8G8B8A8Unorm);

        default_image.init_image(vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst);
        vk::CommandBuffer cmd_buffer = vkutil::create_single_time_command(device, general_command_pool);
        default_image.transition_to(cmd_buffer, vkutil::ImageLayout::TransferDst);
        // make it white
        vk::ClearColorValue white{
            .float32 = std::array<float, 4>{ 1.0f, 1.0f, 1.0f, 1.0f }
        };
        cmd_buffer.clearColorImage(default_image.image, vk::ImageLayout::eTransferDstOptimal, white, vkutil::color_subresource_range);
        default_image.transition_to(cmd_buffer, vkutil::ImageLayout::StorageImage);

        if (features.preserve_f16_nan_as_u16) {
            // dummy raw u16 storage image, bound at the raw-color slot when the current surface has no raw alias
            default_raw_image = vkutil::Image(1, 1, vk::Format::eR16G16B16A16Uint);
            default_raw_image.init_image(vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eInputAttachment | vk::ImageUsageFlagBits::eTransferDst);
            default_raw_image.transition_to(cmd_buffer, vkutil::ImageLayout::StorageImage);
        }
        vkutil::end_single_time_command(device, general_queue, general_command_pool, cmd_buffer);

        // create the default sampler
        vk::SamplerCreateInfo sampler_info{
            .magFilter = vk::Filter::eLinear,
            .minFilter = vk::Filter::eLinear,
            .mipmapMode = vk::SamplerMipmapMode::eLinear,
            .addressModeU = vk::SamplerAddressMode::eRepeat,
            .addressModeV = vk::SamplerAddressMode::eRepeat,
            .addressModeW = vk::SamplerAddressMode::eRepeat,
            .minLod = 0.0f,
            .maxLod = 0.0f,
        };
        default_image.sampler = device.createSampler(sampler_info);
    }

    // create the frame objects
    const auto create_frame_commands = [&](FrameCommands &commands) {
        // everything recorded lives for one frame, and only whole pools are reset
        const vk::CommandPoolCreateInfo pool_info{
            .flags = vk::CommandPoolCreateFlagBits::eTransient,
            .queueFamilyIndex = general_family_index
        };
        commands.render_pool = device.createCommandPool(pool_info);
        commands.prerender_pool = device.createCommandPool(pool_info);
    };
    for (FrameObject &frame : frames) {
        create_frame_commands(frame);
        frame.destroy_queue.init(device);
    }
    std::vector<FrameCommands> spare_commands(1);
    create_frame_commands(spare_commands[0]);
    // an exception must not leave the thread: it ends the session with a message, like one of the render thread
    const auto reset_commands = [this](FrameCommands &commands) {
        try {
            reset_frame_commands(device, commands);
        } catch (const vk::DeviceLostError &e) {
            signal_fatal_error(std::string("command pools: ") + e.what(), true);
        } catch (const std::exception &e) {
            signal_fatal_error(std::string("command pools: ") + e.what());
        }
    };
    frame_commands.start(reset_commands, std::move(spare_commands), [] {
#ifdef __ANDROID__
        pthread_setname_np(pthread_self(), "ecv-cmd-reset");
#endif
    });

    if (!screen_renderer.setup())
        return false;

    init_overlay_font_dirs();

    if (!overlay_renderer.init(*this)) {
        LOG_WARN("Failed to initialize Vulkan overlay renderer, overlays will be disabled");
    }

    support_fsr &= supports_fsr_surface(screen_renderer.surface_capabilities);

    return true;
}

// the strategy line + the memory mapping keys: ECVLAB `paths` line, result.json "gpu_paths", capture manifest "gpu_paths"
static void publish_gpu_paths(VKState &s) {
    publish_paths_line(describe(s.gpu_caps, s.gpu_strategy) + s.mapping_paths);
}

// Memory mapping method (gpu_caps.h choose_mapping_method): the zero-copy native buffer where the driver offers the AHardwareBuffer import
// and its start-up self-test passed (native_buffer.cpp: CPU <-> GPU coherency through the real import, mprotect traps, ARM64 atomics, then
// the CPU speed of the mapping), else the double buffer (the real fallback tier), disabled last. The verdict is cached per driver build and
// system build in <files dir>/zero-copy-selftest.cache, so the test runs once per driver/system update. Never a vendor/device-name decision.
static void select_mapping_method(VKState &s, const Config &cfg) {
    constexpr int test_version = 1; // bump when the test or its shader changes
    const int runtime_override = cfg.current_config.memory_mapping_override;
    const int requested = runtime_override >= 0 ? runtime_override : configured_mapping_method(cfg.current_config.memory_mapping);
    s.zero_copy = {};
    s.zero_copy_verdict = ZeroCopyVerdict::NotRun;
    // the zero-copy buffer is the GPU reading guest RAM in place: only safe while the guest waits for its frame (the accurate sync objects,
    // high accuracy on); the hybrid sync of high accuracy off lets the game overwrite data in flight, so it takes the double buffer
    const bool guest_waits_for_gpu = s.features.gpu_sync_signal;
    const int usable_mask = runtime_override >= 0 ? s.supported_mapping_methods_mask
        : usable_mapping_methods(s.supported_mapping_methods_mask, driver_facts(s.gpu_caps.identity).stock_adreno,
            guest_waits_for_gpu || s.gpu_forced.zero_copy);
    if (!(usable_mask & (1 << mapping_method_native_buffer))) {
        s.zero_copy_source = "unsupported";
    } else if (!guest_waits_for_gpu && !s.gpu_forced.zero_copy) {
        s.zero_copy_source = "hybrid-sync";
    } else if (s.gpu_forced.double_buffer || s.gpu_forced.no_mapping || (requested != mapping_method_auto && requested != mapping_method_native_buffer)) {
        s.zero_copy_source = "forced";
    } else {
        fs::path flag_dir = s.vita_fs_path;
        if (!flag_dir.has_filename())
            flag_dir = flag_dir.parent_path();
        flag_dir = flag_dir.parent_path();
        std::string driver_info;
        try {
            const auto chain = s.physical_device.getProperties2KHR<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceDriverProperties>();
            const auto &driver = chain.get<vk::PhysicalDeviceDriverProperties>();
            driver_info = driver_probe_cache_key(std::string(driver.driverName.data()) + "/" + driver.driverInfo.data());
        } catch (...) {
        }
        std::string system_build;
        const char *import_kind = "none";
#ifdef __ANDROID__
        // gralloc and the kernel's dma-buf heaps decide the memory behind the hardware buffer: a system update re-runs the test
        char fingerprint[PROP_VALUE_MAX] = {};
        if (__system_property_get("ro.build.fingerprint", fingerprint) > 0)
            system_build = fingerprint;
        import_kind = s.support_android_buffer_import ? "import" : "fd";
#endif
        const auto &props = s.physical_device_properties;
        const std::string key = fmt::format("v{}|{}|{:x}:{:x}|{}|{}|{}|ahb={}", test_version, props.deviceName.data(), props.vendorID, props.deviceID,
            props.driverVersion, driver_info, system_build, import_kind);
        const fs::path cache_path = flag_dir / "zero-copy-selftest.cache";
        try {
            std::ifstream in(cache_path.string());
            std::string cached_key, cached_verdict, cached_measure;
            if (in && std::getline(in, cached_key) && std::getline(in, cached_verdict) && std::getline(in, cached_measure) && cached_key == key) {
                const ZeroCopyVerdict verdict = zero_copy_verdict_from_string(cached_verdict);
                ZeroCopyMeasurement &z = s.zero_copy;
                unsigned rounds = 0, c2g = 0, g2c = 0;
                int rt = 0, wt = 0, at = 0;
                if (verdict != ZeroCopyVerdict::NotRun && verdict != ZeroCopyVerdict::FailImport
                    && std::sscanf(cached_measure.c_str(), "rd=%lf wr=%lf rounds=%u c2g=%u g2c=%u rt=%d wt=%d at=%d", &z.read_ratio, &z.write_ratio,
                           &rounds, &c2g, &g2c, &rt, &wt, &at)
                        == 8) {
                    z.ran = z.imported = true;
                    z.rounds = rounds;
                    z.cpu_to_gpu_mismatches = c2g;
                    z.gpu_to_cpu_mismatches = g2c;
                    z.read_trap = rt != 0;
                    z.write_trap = wt != 0;
                    z.atomics = at != 0;
                    s.zero_copy_verdict = verdict;
                    s.zero_copy_source = "cache";
                }
            }
        } catch (...) {
        }
        if (s.zero_copy_source != "cache") {
            double ms = 0;
            std::string note;
            s.zero_copy = native_buffer::run_selftest(s, ms, note);
            s.zero_copy_verdict = judge_zero_copy(s.zero_copy);
            s.zero_copy_source = "selftest";
            LOG_WARN("Zero-copy mapping self-test: {} in {:.0f} ms ({} GPU rounds, mismatches cpu->gpu {} gpu->cpu {}, read/write trap {}/{}, atomics {}, "
                     "CPU read/write speed of the mapping {:.2f}/{:.2f} of process memory, minimum {:.2f}); {}",
                to_string(s.zero_copy_verdict), ms, s.zero_copy.rounds, s.zero_copy.cpu_to_gpu_mismatches, s.zero_copy.gpu_to_cpu_mismatches,
                s.zero_copy.read_trap, s.zero_copy.write_trap, s.zero_copy.atomics, s.zero_copy.read_ratio, s.zero_copy.write_ratio, zero_copy_min_cpu_ratio, note);
            // an allocation that failed or a test that could not finish proves nothing: it runs again next session
            if (s.zero_copy_verdict != ZeroCopyVerdict::NotRun && s.zero_copy_verdict != ZeroCopyVerdict::FailImport) {
                try {
                    const ZeroCopyMeasurement &z = s.zero_copy;
                    std::ofstream out(cache_path.string(), std::ios::trunc);
                    out << key << "\n"
                        << to_string(s.zero_copy_verdict) << "\n"
                        << fmt::format("rd={:.4f} wr={:.4f} rounds={} c2g={} g2c={} rt={} wt={} at={}", z.read_ratio, z.write_ratio, z.rounds,
                               z.cpu_to_gpu_mismatches, z.gpu_to_cpu_mismatches, z.read_trap ? 1 : 0, z.write_trap ? 1 : 0, z.atomics ? 1 : 0)
                        << "\n";
                } catch (...) {
                }
            }
        }
    }
    // a passed self-test makes the native buffer selectable; it is chosen by default once zero_copy_mapping_default is on (gpu_caps.h)
    const bool zero_copy_selectable = s.zero_copy_verdict == ZeroCopyVerdict::Pass && (zero_copy_mapping_default || s.gpu_forced.zero_copy)
        && (guest_waits_for_gpu || s.gpu_forced.zero_copy);
    const int chosen = choose_mapping_method(usable_mask, requested, zero_copy_selectable, s.gpu_forced);
    s.mapping_method = static_cast<MappingMethod>(chosen);
    if (requested >= 0 && requested != chosen)
        LOG_WARN("Memory mapping {} requested by {} is unavailable (usable mask 0x{:X}, zero-copy {}); using {}",
            mapping_method_name(requested), runtime_override >= 0 ? "save state" : "settings", usable_mask, to_string(s.zero_copy_verdict), mapping_method_name(chosen));
    s.mapping_paths = fmt::format(" mapping={} zero_copy={} zc_src={} zc_rd={:.2f} zc_wr={:.2f}", mapping_method_name(chosen), to_string(s.zero_copy_verdict),
        s.zero_copy_source, s.zero_copy.read_ratio, s.zero_copy.write_ratio);
    LOG_WARN("Memory mapping: {} (zero-copy {} from {}, supported mask 0x{:X})", mapping_method_name(chosen), to_string(s.zero_copy_verdict), s.zero_copy_source,
        s.supported_mapping_methods_mask);
    publish_gpu_paths(s);
}

// B168: the dynamic-rendering road (local-read fetch) is taken only when the start-up self-test proves its framebuffer fetch on this driver,
// driven exactly as the renderer drives it (gpu_caps_selftest.h, dynamic_rendering). Anything but a pass (wrong reads, the reference path
// disagreeing, the test not running) re-chooses the strategy without dynamic rendering: the VkRenderPass road with its own measured
// rungs (select_fbfetch_split). Runs before anything is built for the render path (msaa::init, pipeline_cache.init). Cached per driver
// build next to the B025 result. Never a vendor/device-name decision.
static void verify_local_read_road(VKState &s) {
    namespace st = renderer::vulkan::selftest;
    constexpr int test_version = 3; // bump when the test or its shaders change (3: the overlap run of small fully overlapping quads)
    fs::path flag_dir = s.vita_fs_path;
    if (!flag_dir.has_filename())
        flag_dir = flag_dir.parent_path();
    flag_dir = flag_dir.parent_path();
    const auto &props = s.physical_device_properties;
    std::string driver_info;
    try {
        const auto chain = s.physical_device.getProperties2KHR<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceDriverProperties>();
        const auto &driver = chain.get<vk::PhysicalDeviceDriverProperties>();
        driver_info = driver_probe_cache_key(std::string(driver.driverName.data()) + "/" + driver.driverInfo.data());
    } catch (...) {
    }
    const std::string key = fmt::format("v{}|{}|{:x}:{:x}|{}|{}|roaa={}|ds={}{}", test_version, props.deviceName.data(), props.vendorID, props.deviceID, props.driverVersion,
        driver_info, s.support_rasterized_order_access ? 1 : 0, vk::to_string(s.deep_stencil_use), s.secondary_passes ? "" : "|primary");
    const fs::path cache_path = flag_dir / "fbfetch-localread-selftest.cache";

    st::Result result = st::Result::NotRun;
    st::FbFetchReport report;
    const char *source = "selftest";
    try {
        std::ifstream in(cache_path.string());
        std::string cached_key, cached_result;
        if (in && std::getline(in, cached_key) && std::getline(in, cached_result) && cached_key == key
            && (cached_result == "pass" || cached_result == "fail")) { // a test that could not run is tried again
            result = cached_result == "pass" ? st::Result::Pass : st::Result::Fail;
            source = "cache";
        }
    } catch (...) {
    }
    if (std::string_view(source) != "cache") {
        if (!s.features.preserve_f16_nan_as_u16) {
            report.note = "no raw attachment on this device: real pass differs, test not run";
        } else {
            st::FbFetchInput in{};
            in.device = s.device;
            in.physical_device = s.physical_device;
            in.queue = s.general_queue;
            in.queue_family = s.general_family_index;
            in.dynamic_rendering = true;
            in.secondary_passes = s.secondary_passes;
            in.depth_stencil_format = s.deep_stencil_use;
            in.rasterization_order_access = s.support_rasterized_order_access; // the dynamic road keeps the ROAA pipeline flag (init)
            report = st::run_fbfetch_selftest(in);
            result = report.result;
        }
        try {
            if (result != st::Result::NotRun) {
                std::ofstream out(cache_path.string(), std::ios::trunc);
                out << key << "\n" << st::to_string(result) << "\n";
            }
        } catch (...) {
        }
    }
    LOG_WARN("Local-read framebuffer-fetch self-test (dynamic rendering road): {} (source {}); mismatch in-pass raw {:.5f} float {:.5f} rgba8 {:.5f} one-draw batch {:.5f} (overlap {:.5f}, rgba8 {:.5f}) split {:.5f}, {:.0f} ms {}",
        st::to_string(result), source, report.mismatch_inplace_raw, report.mismatch_inplace_float, report.mismatch_inplace_rgba8, report.mismatch_batch, report.mismatch_overlap, report.mismatch_overlap8, report.mismatch_split, report.ms, report.note);
#if ECV_ORACLE && defined(__ANDROID__)
    // own key prefix: the lab merges every `paths` line of a run into one table (the VkRenderPass road's self-test line uses the plain keys)
    __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "paths localread_selftest=%s localread_source=%s localread_mismatch_raw=%.5f localread_mismatch_rgba8=%.5f localread_mismatch_batch=%.5f localread_mismatch_overlap=%.5f localread_overlap8=%.5f localread_mismatch_split=%.5f",
        st::to_string(result), source, report.mismatch_inplace_raw, report.mismatch_inplace_rgba8, report.mismatch_batch, report.mismatch_overlap, report.mismatch_overlap8, report.mismatch_split);
#endif
    if (result == st::Result::Pass)
        return;
    // the device keeps the dynamic rendering extensions enabled (unused); render pass 2 / depth-stencil resolve were not removed on this road
    ForcedPaths forced = s.gpu_forced;
    forced.render_pass = true;
    Strategy next = choose_strategy(s.gpu_caps, forced);
    // interlock is a device feature that was not enabled for the dynamic road: the VkRenderPass rungs stand without it
    next.use_shader_interlock = false;
    s.gpu_strategy = next;
    s.use_dynamic_rendering = false;
    s.support_rasterized_order_access = s.gpu_caps.roaa_color && next.fbfetch != FbFetchPath::InputAttachmentBarrier && next.fbfetch != FbFetchPath::CopySnapshot;
    s.use_copy_snapshot = next.fbfetch == FbFetchPath::CopySnapshot;
    LOG_WARN("GPU paths after the local-read self-test: {}", describe(s.gpu_caps, s.gpu_strategy));
    publish_gpu_paths(s);
}

// Decides features.split_fbfetch_between_draws (B025). The subpass-input fetch path is run once on the real driver (gpu_caps_selftest.h): two
// consecutive fetching draws in one render pass instance against a CPU model. Pass = the split is not needed (it costs a store+load per
// draw, Mali: Rayman 60 -> 31 fps); Fail or "could not run" = split. The result is cached per driver build in
// <files dir>/fbfetch-selftest.cache so the test runs once per driver update.
static void select_fbfetch_split(VKState &s) {
    namespace st = renderer::vulkan::selftest;
    constexpr int test_version = 6; // bump when the test or its shaders change (6: elide in-pass self-dep on ROAA; 5: the overlap run)
    fs::path flag_dir = s.vita_fs_path;
    if (!flag_dir.has_filename())
        flag_dir = flag_dir.parent_path();
    flag_dir = flag_dir.parent_path();

    std::string driver_info;
    try {
        const auto chain = s.physical_device.getProperties2KHR<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceDriverProperties>();
        const auto &driver = chain.get<vk::PhysicalDeviceDriverProperties>();
        driver_info = driver_probe_cache_key(std::string(driver.driverName.data()) + "/" + driver.driverInfo.data());
    } catch (...) {
    }
    const auto &props = s.physical_device_properties;
    const std::string key = fmt::format("v{}|{}|{:x}:{:x}|{}|{}|roaa={}|raw={}", test_version, props.deviceName.data(), props.vendorID, props.deviceID, props.driverVersion, driver_info,
        s.pipeline_cache.uses_coherent_framebuffer_fetch() ? 1 : 0, s.features.preserve_f16_nan_as_u16 ? 1 : 0);
    // A failed ROAA probe retries with an input attachment. Keep both measurements.
    const fs::path cache_path = flag_dir / (s.pipeline_cache.uses_coherent_framebuffer_fetch()
        ? "fbfetch-roaa-selftest.cache"
        : "fbfetch-selftest.cache");

    st::Result result = st::Result::NotRun;
    st::FbFetchReport report;
    const char *source = "selftest";
    bool decided = false;
    bool order_broken = false; // the one-draw run (overlapping primitives inside a draw) disagreed with the model
    bool force_no_split = false;
#if ECV_ORACLE
    if (fs::exists(flag_dir / "dbg-no-fbsplit")) {
        result = st::Result::Pass;
        source = "dbg-no-fbsplit";
        decided = true;
        force_no_split = true;
    } else if (fs::exists(flag_dir / "dbg-force-fbsplit")) {
        result = st::Result::Fail;
        source = "dbg-force-fbsplit";
        decided = true;
    }
#endif
    if (!decided) {
        try {
            std::ifstream in(cache_path.string());
            std::string cached_key, cached_result, cached_order;
            if (in && std::getline(in, cached_key) && std::getline(in, cached_result) && std::getline(in, cached_order) && cached_key == key
                && (cached_order == "order=ok" || cached_order == "order=broken")) {
                result = cached_result == "pass" ? st::Result::Pass : (cached_result == "fail" ? st::Result::Fail : st::Result::NotRun);
                if (result != st::Result::NotRun) {
                    source = "cache";
                    decided = true;
                    order_broken = cached_order == "order=broken";
                }
            }
        } catch (...) {
        }
    }
    if (!decided) {
        if (!s.features.preserve_f16_nan_as_u16) {
            report.note = "no raw attachment on this device: real render pass differs, test not run";
        } else {
            st::FbFetchInput in{};
            in.device = s.device;
            in.physical_device = s.physical_device;
            in.queue = s.general_queue;
            in.queue_family = s.general_family_index;
            in.render_pass = s.pipeline_cache.retrieve_render_pass(vk::Format::eR16G16B16A16Sfloat, true, true, true, false, false, true);
            // the overlap run also on the pass of an RGBA8 surface (no raw attachment): most guest surfaces are RGBA8
            in.render_pass_color8 = s.pipeline_cache.retrieve_render_pass(vk::Format::eR8G8B8A8Unorm, true, true, true, false, false, false);
            in.depth_stencil_format = s.deep_stencil_use;
            in.rasterization_order_access = s.pipeline_cache.uses_coherent_framebuffer_fetch();
            report = st::run_fbfetch_selftest(in);
            result = report.result;
            order_broken = result == st::Result::Fail && report.mismatch_batch > 0.0005;
            // the split only repairs consecutive draws: the result that decides it is the draw-to-draw runs alone (the one-draw run is
            // order_broken, handled by the per-primitive serialisation below)
            if (result == st::Result::Fail && report.mismatch_inplace_raw <= 0.0005 && report.mismatch_inplace_float <= 0.0005)
                result = st::Result::Pass;
            if (result != st::Result::NotRun) {
                try {
                    std::ofstream out(cache_path.string(), std::ios::trunc);
                    out << key << "\n" << st::to_string(result) << "\n" << (order_broken ? "order=broken" : "order=ok") << "\n";
                } catch (...) {
                }
            }
        }
    }
    // ROAA is only worth its flags for the order of overlapping primitives inside one draw (a split fixes consecutive draws on any rung). A
    // ROAA road that gets that order wrong on this driver is not used: the passes are rebuilt without ROAA and the input-attachment rung is
    // measured instead. Same rule as EmuCoreX's failed overlap probe (Adreno 8xx proprietary: stale ROAA reads above basic blending).
    if (order_broken && s.pipeline_cache.uses_coherent_framebuffer_fetch() && !s.use_dynamic_rendering) {
        LOG_WARN("fbfetch: ROAA self-test gets overlapping primitives inside one draw wrong (batch mismatch {:.5f}, source {}): dropping ROAA for the input-attachment rung",
            report.mismatch_batch, source);
        s.pipeline_cache.drop_coherent_framebuffer_fetch();
        s.support_rasterized_order_access = false;
        s.gpu_strategy.fbfetch = FbFetchPath::InputAttachmentBarrier;
        publish_gpu_paths(s);
        select_fbfetch_split(s); // the key now says roaa=0: the input-attachment rung gets its own measurement
        return;
    }
    // B025: Gravity Rush needs the split even when the startup probe passes. Forcing it on other games
    // breaks Uncharted's lighting and can add a large black rectangle during gameplay.
    const std::string_view title_id = s.current_title_id;
    const bool gravity_rush = title_id == "PCSA00011" || title_id == "PCSC00002" || title_id == "PCSD00003"
        || title_id == "PCSD00035" || title_id == "PCSF00024";
    const bool split_for_gravity_rush = gravity_rush && !force_no_split && !s.use_dynamic_rendering
        && needs_adreno_fbfetch_pass_split(s.gpu_caps.identity, props.deviceName.data());
    s.features.split_fbfetch_between_draws = result != st::Result::Pass || split_for_gravity_rush;
    if (split_for_gravity_rush)
        LOG_INFO("Framebuffer fetch: splitting consecutive Gravity Rush draws on the Qualcomm Adreno 8xx Vulkan driver");
    // Overlapping primitives inside ONE fetching draw: without ROAA nothing orders their destination reads (Vulkan leaves it undefined; the Vita
    // reads the latest value). Where the one-draw run disagreed with the model, every fetching draw is issued one primitive at a time with the
    // in-pass self-dependency between them (scene.cpp draw), the barrier the draw-to-draw runs proved. The dynamic road only stands after its
    // own local-read test passed, which includes the one-draw run.
    s.features.serialize_fbfetch_primitives = order_broken && !s.use_dynamic_rendering && !s.features.split_fbfetch_between_draws;
    if (order_broken && s.features.split_fbfetch_between_draws)
        LOG_WARN("fbfetch: overlapping primitives inside one draw stay unordered: the in-pass self-dependency is not coherent on this driver either (split rung)");
#ifndef NDEBUG
    // host replay / lab A/B (debug builds only): act as a driver whose one-draw run failed (lavapipe orders overlapping primitives, the Adreno 750 does not)
    if (std::getenv("ECV_DBG_FBFETCH_UNORDERED") || fs::exists(flag_dir / "dbg-fbfetch-unordered"))
        s.features.serialize_fbfetch_primitives = true;
#endif
    // the split reference path itself disagrees with the CPU model: neither the in-pass fetch nor a split instance can be trusted on this driver,
    // the last rung of the fbfetch ladder reads a snapshot copy of the attachment instead
    if (!decided && result == st::Result::NotRun && report.mismatch_split > 0.0005 && !s.use_dynamic_rendering && !s.use_copy_snapshot) {
        s.use_copy_snapshot = true;
        s.gpu_strategy.fbfetch = FbFetchPath::CopySnapshot;
        publish_gpu_paths(s);
        LOG_WARN("fbfetch: self-test reference path disagrees with the model (mismatch_split {:.5f}): switching to the copy-snapshot rung", report.mismatch_split);
    }
    LOG_WARN("Framebuffer-fetch self-test: {} (source {}), split between consecutive fetching draws = {}, primitives of one draw serialised = {}; mismatch in-pass raw {:.5f} float {:.5f} one-draw batch {:.5f} (overlap {:.5f}, rgba8 {:.5f}) split {:.5f}, {:.0f} ms {}",
        st::to_string(result), source, s.features.split_fbfetch_between_draws, s.features.serialize_fbfetch_primitives, report.mismatch_inplace_raw, report.mismatch_inplace_float, report.mismatch_batch, report.mismatch_overlap, report.mismatch_overlap8, report.mismatch_split, report.ms, report.note);
#if ECV_ORACLE && defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "paths fbfetch=%s fbfetch_split=%d fbfetch_serial=%d selftest=%s source=%s mismatch_raw=%.5f mismatch_float=%.5f mismatch_batch=%.5f mismatch_overlap=%.5f overlap8=%.5f mismatch_split=%.5f ms=%.0f", s.pipeline_cache.uses_coherent_framebuffer_fetch() ? "roaa" : "input-attachment",
        s.features.split_fbfetch_between_draws ? 1 : 0, s.features.serialize_fbfetch_primitives ? 1 : 0, st::to_string(result), source, report.mismatch_inplace_raw, report.mismatch_inplace_float, report.mismatch_batch, report.mismatch_overlap, report.mismatch_overlap8, report.mismatch_split, report.ms);
#endif
}

// One word written by a secondary command buffer. A driver may skip the command without an error, so only the result counts.
static bool try_secondary_commands(VKState &s) {
    constexpr uint32_t word = 0x5EC0D4F1;
    const vk::CommandPool pool = s.device.createCommandPool(vk::CommandPoolCreateInfo{ .flags = vk::CommandPoolCreateFlagBits::eTransient, .queueFamilyIndex = s.general_family_index });
    const vk::Fence fence = s.device.createFence({});
    bool done = false;
    {
        vkutil::Buffer result;
        result.size = sizeof(word);
        result.init_buffer(vk::BufferUsageFlagBits::eTransferDst, vkutil::vma_readback_alloc);
        std::memset(result.mapped_data, 0, sizeof(word));
        const auto allocate = [&](const vk::CommandBufferLevel level) {
            return s.device.allocateCommandBuffers(vk::CommandBufferAllocateInfo{ .commandPool = pool, .level = level, .commandBufferCount = 1 })[0];
        };
        const vk::CommandBuffer primary = allocate(vk::CommandBufferLevel::ePrimary);
        const vk::CommandBuffer secondary = allocate(vk::CommandBufferLevel::eSecondary);
        const vk::CommandBufferInheritanceInfo inherit{};
        secondary.begin(vk::CommandBufferBeginInfo{ .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit, .pInheritanceInfo = &inherit });
        secondary.fillBuffer(result.buffer, 0, sizeof(word), word);
        secondary.end();
        primary.begin(vk::CommandBufferBeginInfo{ .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit });
        primary.executeCommands(secondary);
        const vk::MemoryBarrier to_host{ .srcAccessMask = vk::AccessFlagBits::eTransferWrite, .dstAccessMask = vk::AccessFlagBits::eHostRead };
        primary.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eHost, {}, to_host, {}, {});
        primary.end();
        s.general_queue.submit(vk::SubmitInfo{ .commandBufferCount = 1, .pCommandBuffers = &primary }, fence);
        wait_until_done(s.device, fence);
        result.invalidate();
        uint32_t got = 0;
        std::memcpy(&got, result.mapped_data, sizeof(got));
        done = got == word;
    }
    s.device.destroyFence(fence);
    s.device.destroyCommandPool(pool);
    return done;
}

void VKState::late_init(const Config &cfg, const std::string_view game_id, MemState &mem) {
    this->mem = &mem;
#if ECV_ORACLE
    ecv::oracle::gpu::g_oracle_mem = &mem;
#endif

    // high accuracy off = the faster, less accurate paths (no shader interlock, sync objects signalled when the command is processed);
    // debug flag files ecv-force-path-acc-{interlock,sync,all} switch one mechanism off whatever the option says
    secondary_passes = !gpu_forced.no_secondary && try_secondary_commands(*this);
    if (!secondary_passes)
        LOG_WARN("The driver does not execute secondary command buffers: every pass is a primary one of its own, MSAA is off");
    persist_shader_cache = cfg.current_config.shader_cache;
    const bool use_high_accuracy = cfg.current_config.high_accuracy;
    const bool acc_interlock = use_high_accuracy && !gpu_forced.acc_interlock;
    const bool acc_sync = use_high_accuracy && !gpu_forced.acc_sync;
    features.gpu_sync_signal = acc_sync;

    constexpr bool force_direct_fragcolor_variant = false;
    if (force_direct_fragcolor_variant && features.support_shader_interlock) {
        LOG_WARN("FORCING direct_fragcolor (subpass-input fetch) shader variant for debugging - interlock disabled");
        features.support_shader_interlock = false;
    }

    // shader interlock when the device has it and high accuracy is on (the accurate framebuffer fetch), the subpass input otherwise
    if (features.support_shader_interlock && acc_interlock) {
        LOG_INFO("Using shader interlock for accurate framebuffer fetch emulation");
    } else {
        // We use subpass input to get something similar to direct fragcolor access (there is no difference for the shader)
        features.direct_fragcolor = true;
        features.support_shader_interlock = false;
        // conservative until the start-up self-test (select_fbfetch_split, after pipeline_cache.init) has proven the in-pass fetch coherent
        features.split_fbfetch_between_draws = true;
    }

    // B168: the dynamic-rendering road only after its local-read fetch passed the start-up self-test (falls back to the VkRenderPass road)
    if (features.direct_fragcolor && use_dynamic_rendering)
        verify_local_read_road(*this);

    // B140: multisampling is usable when the strategy's resolve path, sample rate shading and the subpass-input fetch are all there
    msaa::init(*this);

    // the mapping method: zero-copy native buffer after its start-up self-test, else double buffer, else disabled (a save state may
    // request a method; gpu_caps.h choose_mapping_method). Decided before the guest memory is created (app_init.cpp late_init: the
    // zero-copy methods need the guest page table)
    select_mapping_method(*this, cfg);

    features.enable_memory_mapping = mapping_method != MappingMethod::Disabled;
    features.draw_constants = features.enable_memory_mapping && !gpu_forced.memory_constants;

#if defined(__linux__) && !defined(__ANDROID__) // According to my tests (Macdu), mprotect on buffers (mapped with external memory host) only works with Nvidia drivers
    surface_cache.can_mprotect_mapped_memory = mapping_method == MappingMethod::DoubleBuffer
        || driver_facts(gpu_caps.identity).mprotect_on_imported_host_memory;
#endif

    if (use_graphics_pipeline_library && use_dynamic_rendering)
        use_graphics_pipeline_library = false;
    if (use_graphics_pipeline_library)
        LOG_WARN("GPU GPL: enabled (fast_linking=1)");

    pipeline_cache.init(support_rasterized_order_access);

    if (features.direct_fragcolor)
        select_fbfetch_split(*this);

#if ECV_ORACLE
    ecv::oracle::nanbits::run(*this); // does the driver keep NaN-pattern words that travel through float values (debug builds only)
#endif

    texture_cache.init(texture_folder(), game_id);

#ifndef NDEBUG
    log_gpu_configuration(cfg);
#endif
}

// Everything a rendering bug report needs about the host GPU, printed once
void VKState::log_gpu_configuration(const Config &cfg) {
#ifndef NDEBUG
    LOG_INFO("=== GPU CONFIGURATION ===");
    LOG_INFO("  device: {} (type {}, vendor 0x{:X}, device 0x{:X})", physical_device_properties.deviceName.data(),
        vk::to_string(physical_device_properties.deviceType), physical_device_properties.vendorID,
        physical_device_properties.deviceID);
    LOG_INFO("  api version: {}.{}.{}  driver version: 0x{:X}",
        VK_API_VERSION_MAJOR(physical_device_properties.apiVersion),
        VK_API_VERSION_MINOR(physical_device_properties.apiVersion),
        VK_API_VERSION_PATCH(physical_device_properties.apiVersion), physical_device_properties.driverVersion);

    // the instance is created as Vulkan 1.0, so the core 1.1 entry point may not be resolved;
    // the rest of the renderer goes through the KHR alias for the same reason
    if (physical_device_properties.apiVersion >= VK_API_VERSION_1_2
        && VULKAN_HPP_DEFAULT_DISPATCHER.vkGetPhysicalDeviceProperties2KHR) {
        const auto chain = physical_device.getProperties2KHR<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceDriverProperties>();
        const auto &driver = chain.get<vk::PhysicalDeviceDriverProperties>();
        LOG_INFO("  driverID: {}  driverName: {}  driverInfo: {}  conformance: {}.{}.{}.{}",
            vk::to_string(driver.driverID), driver.driverName.data(), driver.driverInfo.data(),
            driver.conformanceVersion.major, driver.conformanceVersion.minor,
            driver.conformanceVersion.subminor, driver.conformanceVersion.patch);
    }

    const vk::PhysicalDeviceLimits &l = physical_device_properties.limits;
    LOG_INFO("  limits: maxColorAttachments={} maxFragmentOutputAttachments={} maxBoundDescriptorSets={} maxPushConstantsSize={}",
        l.maxColorAttachments, l.maxFragmentOutputAttachments, l.maxBoundDescriptorSets, l.maxPushConstantsSize);
    LOG_INFO("  limits: maxVertexInputAttributes={} maxVertexInputBindings={} maxVertexInputAttributeOffset={} maxVertexInputBindingStride={}",
        l.maxVertexInputAttributes, l.maxVertexInputBindings, l.maxVertexInputAttributeOffset, l.maxVertexInputBindingStride);
    LOG_INFO("  limits: maxPerStageDescriptorSampledImages={} maxPerStageDescriptorUniformBuffers={} maxPerStageDescriptorStorageBuffers={} maxImageDimension2D={}",
        l.maxPerStageDescriptorSampledImages, l.maxPerStageDescriptorUniformBuffers,
        l.maxPerStageDescriptorStorageBuffers, l.maxImageDimension2D);
    LOG_INFO("  limits: maxFragmentCombinedOutputResources={} maxFragmentInputComponents={} maxVertexOutputComponents={} subPixelPrecisionBits={}",
        l.maxFragmentCombinedOutputResources, l.maxFragmentInputComponents, l.maxVertexOutputComponents,
        l.subPixelPrecisionBits);

    const vk::PhysicalDeviceFeatures &f = physical_device_features;
    LOG_INFO("  core features: independentBlend={} fragmentStoresAndAtomics={} vertexPipelineStoresAndAtomics={} dualSrcBlend={} logicOp={}",
        static_cast<bool>(f.independentBlend), static_cast<bool>(f.fragmentStoresAndAtomics),
        static_cast<bool>(f.vertexPipelineStoresAndAtomics), static_cast<bool>(f.dualSrcBlend),
        static_cast<bool>(f.logicOp));
    LOG_INFO("  core features: depthClamp={} depthBiasClamp={} depthBounds={} wideLines={} fillModeNonSolid={} largePoints={}",
        static_cast<bool>(f.depthClamp), static_cast<bool>(f.depthBiasClamp), static_cast<bool>(f.depthBounds),
        static_cast<bool>(f.wideLines), static_cast<bool>(f.fillModeNonSolid), static_cast<bool>(f.largePoints));
    LOG_INFO("  core features: shaderInt16={} shaderInt64={} shaderFloat64={} shaderClipDistance={} shaderCullDistance={}",
        static_cast<bool>(f.shaderInt16), static_cast<bool>(f.shaderInt64), static_cast<bool>(f.shaderFloat64),
        static_cast<bool>(f.shaderClipDistance), static_cast<bool>(f.shaderCullDistance));
    LOG_INFO("  core features: shaderStorageImageExtendedFormats={} shaderStorageImageWriteWithoutFormat={} shaderStorageImageReadWithoutFormat={} shaderImageGatherExtended={}",
        static_cast<bool>(f.shaderStorageImageExtendedFormats), static_cast<bool>(f.shaderStorageImageWriteWithoutFormat),
        static_cast<bool>(f.shaderStorageImageReadWithoutFormat), static_cast<bool>(f.shaderImageGatherExtended));
    LOG_INFO("  core features: samplerAnisotropy={} textureCompressionBC={} textureCompressionETC2={} textureCompressionASTC_LDR={} geometryShader={}",
        static_cast<bool>(f.samplerAnisotropy), static_cast<bool>(f.textureCompressionBC),
        static_cast<bool>(f.textureCompressionETC2), static_cast<bool>(f.textureCompressionASTC_LDR),
        static_cast<bool>(f.geometryShader));

    LOG_INFO("  renderer flags: support_rasterized_order_access={} support_fsr={} support_standard_layout={} deep_stencil={}",
        support_rasterized_order_access, support_fsr, support_standard_layout, vk::to_string(deep_stencil_use));
    LOG_INFO("  FeatureState: support_shader_interlock={} support_texture_barrier={} direct_fragcolor={} preserve_f16_nan_as_u16={} independentBlend={}",
        features.support_shader_interlock, features.support_texture_barrier, features.direct_fragcolor,
        features.preserve_f16_nan_as_u16, static_cast<bool>(physical_device_features.independentBlend));
    LOG_INFO("  FeatureState: use_mask_bit={} support_unknown_format={} support_rgb_attributes={} support_scaled_attribute_formats={}",
        features.use_mask_bit, features.support_unknown_format, features.support_rgb_attributes,
        features.support_scaled_attribute_formats);
    LOG_INFO("  FeatureState: enable_memory_mapping={} gpu_sync_signal={} features_mask=0x{:X}",
        features.enable_memory_mapping, features.gpu_sync_signal, get_features_mask());
    LOG_INFO("  derived: should_use_shader_interlock={} should_use_texture_barrier={} programmable_blending={}",
        features.should_use_shader_interlock(), features.should_use_texture_barrier(),
        features.is_programmable_blending_supported());
    LOG_INFO("  build switches: depth_range={} support_clip_distance={} gxm_clip_planes={}", to_string(gpu_strategy.depth_range), features.support_clip_distance, features.support_gxm_clip_planes);

    const char *mapping_names[] = { "Disabled", "DoubleBuffer", "ExternalHost", "PageTable", "NativeBuffer" };
    const int mapping_idx = static_cast<int>(mapping_method);
    LOG_INFO("  session config: mapping_method={} screen_filter={} res_multiplier={} high_accuracy={} validation_layer={}",
        (mapping_idx >= 0 && mapping_idx <= 4) ? mapping_names[mapping_idx] : "?",
        screen_renderer.filter ? screen_renderer.filter->get_name() : "<not created yet>",
        res_multiplier, cfg.current_config.high_accuracy, cfg.validation_layer);
    LOG_INFO("  session config: fullscreen={} stretch_display_area={} swapchain={}x{} present_gui_in_own_pass={} swapchain_storage_unsupported={}",
        fullscreen, stretch_the_display_area,
        screen_renderer.extent.width, screen_renderer.extent.height, present_gui_in_own_pass, swapchain_storage_unsupported);
    // shaders_path is only filled in by set_app(), which runs after this, so it is reported by the
    // pipeline failure dump instead
    LOG_INFO("  shader version: vk{}", shader::CURRENT_VERSION);
    LOG_INFO("=== END GPU CONFIGURATION ===");
#endif
}

void VKState::log_device_fault() {
#ifndef NDEBUG
    if (!support_device_fault) {
        LOG_CRITICAL("[GPU FAULT] VK_EXT_device_fault is unavailable");
        return;
    }
    const auto query = reinterpret_cast<PFN_vkGetDeviceFaultInfoEXT>(device.getProcAddr("vkGetDeviceFaultInfoEXT"));
    if (!query) return;
    VkDeviceFaultCountsEXT counts{VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT};
    const VkResult count_result = query(static_cast<VkDevice>(device), &counts, nullptr);
    if (count_result != VK_SUCCESS || counts.addressInfoCount > 1024 || counts.vendorInfoCount > 1024) {
        LOG_CRITICAL("[GPU FAULT] count query result={} addresses={} vendor={}",
            static_cast<int>(count_result), counts.addressInfoCount, counts.vendorInfoCount);
        return;
    }
    std::vector<VkDeviceFaultAddressInfoEXT> addresses(counts.addressInfoCount);
    std::vector<VkDeviceFaultVendorInfoEXT> vendors(counts.vendorInfoCount);
    VkDeviceFaultInfoEXT info{VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT};
    info.pAddressInfos = addresses.data();
    info.pVendorInfos = vendors.data();
    counts.vendorBinarySize = 0;
    const VkResult result = query(static_cast<VkDevice>(device), &counts, &info);
    LOG_CRITICAL("[GPU FAULT] result={} description={} addresses={} vendor={}",
        static_cast<int>(result), info.description, counts.addressInfoCount, counts.vendorInfoCount);
    for (const auto &address : addresses)
        LOG_CRITICAL("[GPU FAULT] type={} address={:#x} precision={}",
            static_cast<int>(address.addressType), address.reportedAddress, address.addressPrecision);
    for (const auto &vendor : vendors)
        LOG_CRITICAL("[GPU FAULT] vendor={} code={:#x} data={:#x}",
            vendor.description, vendor.vendorFaultCode, vendor.vendorFaultData);
#endif
}

void VKState::cleanup() {
    // Renderer creation can fail before a logical device exists (unsupported
    // driver, no physical device, surface failure). Cleanup still runs from the
    // session controller, so never call device entry points in that state.
    if (!device) {
#ifndef NDEBUG
        if (debug_messenger && instance) {
            instance.destroyDebugUtilsMessengerEXT(debug_messenger);
            debug_messenger = nullptr;
        }
        if (debug_report && instance) {
            instance.destroyDebugReportCallbackEXT(debug_report);
            debug_report = nullptr;
        }
#endif
        if (instance)
            instance.destroy();
        return;
    }

    // a cache save still being written reads the driver cache (the render thread is gone: no new one can start)
    flush_shader_cache_writes();

    const auto release_descriptor_sets = [](FrameDescriptor &descriptor) {
        std::vector<vk::DescriptorSet>().swap(descriptor.sets);
        descriptor.descriptors_idx = 0;
    };

    try {
        wait_device_idle();
    } catch (const vk::DeviceLostError &) {
        log_device_fault();
        throw;
    }
#if ECV_LAB_PROF
    // the recorder's query pools go with the device (the device is idle here)
    ecv::oracle::prof::gpu_device_lost_or_destroyed();
#endif

    request_queue.abort();

    // Runtime contexts/readers have already been joined. Dispose submitted
    // resource owners while their fences and command pool are still valid.
    reset_gpu_requests_after_join(request_queue, true);

    context = nullptr;

    for (int i = 0; i < MAX_FRAMES_RENDERING; i++) {
        frames[i].rendered_fences.clear();
        frames[i].rendered_timeline_value = 0;
        for (auto &descriptor : frames[i].vert_descriptors)
            descriptor.clear();
        for (auto &descriptor : frames[i].frag_descriptors)
            descriptor.clear();
        release_descriptor_sets(frames[i].color_descriptor);
    }

    msaa::cleanup(*this);

    pipeline_cache.cleanup();

    for (int i = 0; i < MAX_FRAMES_RENDERING; i++)
        frames[i].destroy_queue.destroy_objects();

    screen_renderer.cleanup();

    overlay_renderer.destroy();

    if (submit_timeline) {
        device.destroySemaphore(submit_timeline);
        submit_timeline = nullptr;
    }

#ifndef NDEBUG
    {
        const auto &st = vkutil::sync::stats();
        LOG_INFO("pass stats: scenes={} depth_unbacked={} restarted={} unbacked_restarted={} (unbacked and not restarted = scenes whose depth store was dead)",
            st.scenes.load(), st.scenes_depth_unbacked.load(), st.scenes_restarted.load(), st.scenes_unbacked_restarted.load());
    }
#endif
    surface_cache.cleanup();

    texture_cache.cleanup();
    decode_cost.destroy();

    for (auto &[addr, mapping] : mapped_memories) {
        if (auto *ext = std::get_if<ExternalBuffer>(&mapping.buffer_impl)) {
            device.destroyBuffer(mapping.buffer);
            device.freeMemory(ext->memory);
            if (mapping_method == MappingMethod::NativeBuffer)
                native_buffer::release_hardware_buffer(ext->extra);
        }
    }
    guest_forward.forget();
    if (memory_that_asks) {
        const std::lock_guard<std::mutex> lock(memory_that_asks->protect_mutex);
        memory_that_asks->before_open.reset();
    }
    mapped_memories.clear();
#ifdef __ANDROID__
    trim_native_buffer_cache(0);
#endif
    buffer_trapping.recent.forget_all();
    buffer_trapping.trapped_buffers.clear();
    buffer_trapping.pieces = {};

    default_image.destroy();
    default_raw_image.destroy();
    default_buffer.destroy();
    fetch_watch.stop();
    fetch_watch_buffer.destroy();

    for (auto &pool : frame_descriptor_pools)
        device.destroy(pool);
    frame_descriptor_pools.clear();

    for (int i = 0; i < MAX_FRAMES_RENDERING; i++) {
        device.destroy(frames[i].render_pool);
        device.destroy(frames[i].prerender_pool);
        // the command buffers go with their pools
        static_cast<FrameCommands &>(frames[i]) = {};
    }
    for (const FrameCommands &commands : frame_commands.stop()) {
        device.destroy(commands.render_pool);
        device.destroy(commands.prerender_pool);
    }

    device.destroy(general_command_pool);
    general_command_pool = nullptr;
    device.destroy(transfer_command_pool);
    transfer_command_pool = nullptr;
    device.destroy(multithread_command_pool);
    multithread_command_pool = nullptr;

    allocator.destroy();
    memory_stock.stop();

    vkutil::deinit();

    device.destroy();

#ifndef NDEBUG
    if (debug_messenger) {
        instance.destroyDebugUtilsMessengerEXT(debug_messenger);
        debug_messenger = nullptr;
    }
    if (debug_report) {
        instance.destroyDebugReportCallbackEXT(debug_report);
        debug_report = nullptr;
    }
#endif

    instance.destroy();

    gxp_ptr_map.clear();
    shaders_cache_hashs.clear();
    request_queue.reset();
    current_frame_idx = 1;
    frame_epoch = 1;
    last_scene_id = 0;
    shaders_count_compiled = 0;
    programs_count_pre_compiled = 0;
    should_display = false;
    render_abort = false;
}

void VKState::render_frame(DisplayState &display, const GxmState &gxm, MemState &mem) {
    restore_presentation_ticket = {};
    // we are displaying this frame, wait for a new one
    const bool was_waiting = should_display.exchange(false);

    DisplayFrameInfo frame;
    FirstPresentReadiness::Ticket frame_ticket;
    {
        std::lock_guard<std::mutex> guard(display.display_info_mutex);
        frame = display.next_rendered_frame;
        frame_ticket = restore_presentation.begin_frame(static_cast<bool>(frame.base));
    }

    update_overlays();
    bool has_overlays = false;
    if (overlay_manager) {
        overlay_manager->lock_shared();
        has_overlays = overlay_manager->has_visible();
        overlay_manager->unlock_shared();
    }

    if (!frame.base && !has_overlays)
        return;

    // A repaint for what lies on top of the game is not a new frame of it. (The count of flips does not tell: a picture foreseen comes before its flip.)
    const bool new_frame = was_waiting && frame.base;
    const frame_gen::Plan plan = screen_renderer.generator.next_frame(static_cast<frame_gen::Mode>(frame_generation.load(std::memory_order_relaxed)),
        new_frame, android_menu_paused.load(std::memory_order_relaxed), display.panel_milli_hz.load(std::memory_order_relaxed),
        screen_renderer.has_present_thread(), std::exchange(screen_renderer.image_wait, {}).count(),
        screen_renderer.present_lead.load(std::memory_order_relaxed));

    if (!screen_renderer.acquire_swapchain_image())
        return;

    // store viewport for touch
    {
        const float fb_w = static_cast<float>(screen_renderer.extent.width);
        const float fb_h = static_cast<float>(screen_renderer.extent.height);
        display.viewport_drawable_w = static_cast<int>(fb_w);
        display.viewport_drawable_h = static_cast<int>(fb_h);
        if (fb_h > 0.0f) {
            const float window_aspect = fb_w / fb_h;
            constexpr float vita_aspect = static_cast<float>(DEFAULT_RES_WIDTH) / DEFAULT_RES_HEIGHT;
            if (stretch_the_display_area) {
                display.viewport_x = 0.0f;
                display.viewport_y = 0.0f;
                display.viewport_w = fb_w;
                display.viewport_h = fb_h;
            } else if (window_aspect > vita_aspect) {
                display.viewport_w = fb_h * vita_aspect;
                display.viewport_h = fb_h;
                display.viewport_x = (fb_w - display.viewport_w) / 2.0f;
                display.viewport_y = 0.0f;
            } else {
                display.viewport_w = fb_w;
                display.viewport_h = fb_w / vita_aspect;
                display.viewport_x = 0.0f;
                display.viewport_y = (fb_h - display.viewport_h) / 2.0f;
            }
        }
    }

    const auto prepare_overlays = [&] {
        if (has_overlays && screen_renderer.current_cmd_buffer) {
            overlay_renderer.prepare(screen_renderer.current_cmd_buffer,
                *overlay_manager,
                display.viewport_w, display.viewport_h,
                screen_renderer.swapchain_image_idx);
        }
    };
    const auto draw_overlays = [&] {
        if (has_overlays && screen_renderer.current_cmd_buffer) {
            overlay_renderer.render(screen_renderer.current_cmd_buffer,
                screen_renderer.default_render_pass,
                screen_renderer.extent,
                display.viewport_x, display.viewport_y,
                display.viewport_w, display.viewport_h);
        }
    };
    prepare_overlays();

    if (frame.base) {
        // Check if the surface exists
        Viewport viewport;
        viewport.width = static_cast<uint32_t>(frame.image_size.x * res_multiplier);
        viewport.height = static_cast<uint32_t>(frame.image_size.y * res_multiplier);

        vk::ImageLayout layout = vk::ImageLayout::eGeneral;
        VKSurfaceCache::PresentSurfaceInfo present_surface{};
        vk::ImageView surface_handle = surface_cache.sourcing_color_surface_for_presentation(
            frame.base, frame.pitch, viewport, &present_surface);
        emucorev::shaders::ShaderChainImage shader_source{};
        bool can_run_shader_chain = false;

        // Stock Adreno drivers drop render passes under sustained GPU load
        static int last_present_path = -1;
        const int present_path = surface_handle ? 1 : 0;
        if (present_path != last_present_path) {
            last_present_path = present_path;
            LOG_INFO("present path changed: {} (filter={})",
                present_path == 1 ? "sampled draw" : "guest-memory fallback",
                screen_renderer.filter ? screen_renderer.filter->get_name() : "none");
        }

        if (!surface_handle) {
            vkutil::Image &vita_surface = screen_renderer.vita_surface[screen_renderer.swapchain_image_idx];
            if (frame.image_size.x != vita_surface.width || frame.image_size.y != vita_surface.height) {
                // re-create the image
                vita_surface.destroy();
                vita_surface = vkutil::Image(frame.image_size.x, frame.image_size.y, vk::Format::eR8G8B8A8Unorm);
                vita_surface.init_image(vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst);
            }

            // copy surface to staging buffer
            const vk::DeviceSize texture_data_size = static_cast<vk::DeviceSize>(frame.pitch) * static_cast<uint32_t>(frame.image_size.y) * 4;
            vkutil::Buffer &staging = screen_renderer.vita_surface_staging[screen_renderer.swapchain_image_idx];
            if (staging.size < texture_data_size) {
                staging.destroy();
                staging.size = texture_data_size;
                staging.init_buffer(vk::BufferUsageFlagBits::eTransferSrc, vkutil::vma_mapped_alloc);
            }
            memcpy(staging.mapped_data, frame.base.get(mem), texture_data_size);

            // copy staging buffer to image
            auto &cmd_buffer = screen_renderer.current_cmd_buffer;
            vita_surface.transition_to_discard(cmd_buffer, vkutil::ImageLayout::TransferDst);
            vk::BufferImageCopy region{
                .bufferOffset = 0,
                .bufferRowLength = frame.pitch,
                .bufferImageHeight = static_cast<uint32_t>(frame.image_size.y),
                .imageSubresource = vkutil::color_subresource_layer,
                .imageOffset = { 0, 0, 0 },
                .imageExtent = { static_cast<uint32_t>(frame.image_size.x), static_cast<uint32_t>(frame.image_size.y), 1 }
            };
            cmd_buffer.copyBufferToImage(staging.buffer, vita_surface.image, vk::ImageLayout::eTransferDstOptimal, region);

            vita_surface.transition_to(cmd_buffer, vkutil::ImageLayout::SampledImage);

            surface_handle = vita_surface.view;
            shader_source = {
                static_cast<VkImage>(vita_surface.image),
                VK_FORMAT_R8G8B8A8_UNORM,
                static_cast<uint32_t>(frame.image_size.x),
                static_cast<uint32_t>(frame.image_size.y)
            };
            can_run_shader_chain = true;
            viewport = {
                .offset_x = 0,
                .offset_y = 0,
                .width = static_cast<uint32_t>(frame.image_size.x),
                .height = static_cast<uint32_t>(frame.image_size.y),
                .texture_width = static_cast<uint32_t>(frame.image_size.x),
                .texture_height = static_cast<uint32_t>(frame.image_size.y)
            };
            layout = vk::ImageLayout::eShaderReadOnlyOptimal;
        } else if (present_surface.plain_rgba8 && present_surface.image) {
            shader_source = {
                static_cast<VkImage>(present_surface.image),
                VK_FORMAT_R8G8B8A8_UNORM,
                viewport.texture_width,
                viewport.texture_height
            };
            can_run_shader_chain = true;
        }

        const bool need_present_order_barrier = (mapping_method == MappingMethod::PageTable || mapping_method == MappingMethod::NativeBuffer)
            && surface_handle && screen_renderer.current_cmd_buffer;
        if (need_present_order_barrier) {
            // the present path reads guest memory written through device addresses: untracked global dependency
            vkutil::sync::Batch batch;
            batch.global(vkutil::sync::S::eAllCommands, vkutil::sync::A::eMemoryWrite,
                vkutil::sync::S::eFragmentShader | vkutil::sync::S::eTransfer, vkutil::sync::A::eShaderRead | vkutil::sync::A::eMemoryRead);
            batch.flush(screen_renderer.current_cmd_buffer);
        }

        // Frame generation. A picture out of guest memory is left out: its image belongs to one swapchain image.
        if (plan.analyse && present_path == 1 && screen_renderer.current_cmd_buffer
            && screen_renderer.generator.record(screen_renderer.current_cmd_buffer, screen_renderer.swapchain_image_idx,
                surface_handle, layout, viewport, plan.generate)) {
            // the frame between goes out now, with the overlays drawn over it, the real one half a frame later
            const vkutil::Image &middle = screen_renderer.generator.middle();
            const emucorev::shaders::ShaderChainImage middle_source{ static_cast<VkImage>(middle.image),
                VK_FORMAT_R8G8B8A8_UNORM, middle.width, middle.height };
            screen_renderer.render(middle.view, vk::ImageLayout::eGeneral,
                Viewport{ 0, 0, middle.width, middle.height, middle.width, middle.height }, &middle_source);
            draw_overlays();
            const bool timed = plan.real_at_ns && screen_renderer.takes_times();
            screen_renderer.present_at = timed ? plan.middle_at_ns : 0;
            screen_renderer.present_learns = timed;
            if (screen_renderer.swap_window())
                generated_frames.fetch_add(1, std::memory_order_relaxed);
            if (!screen_renderer.acquire_swapchain_image())
                return;
            prepare_overlays();
            screen_renderer.present_delay = std::chrono::nanoseconds(plan.delay_ns);
            screen_renderer.present_at = timed ? plan.real_at_ns : 0;
        }

        screen_renderer.render(surface_handle, layout, viewport,
            can_run_shader_chain ? &shader_source : nullptr);
    } else if (has_overlays) {
        screen_renderer.begin_default_render_pass();
    }

    draw_overlays();
    if (frame.base && screen_renderer.current_cmd_buffer)
        restore_presentation_ticket = frame_ticket;
}

void VKState::swap_window() {
    COMPILE_FRAME_END();
    const bool presented = screen_renderer.swap_window();
    restore_presentation.presented(restore_presentation_ticket, presented);
    restore_presentation_ticket = {};

    // Android asked us to give memory back!
    const int trim_level = mem_diag::pending_trim_level.exchange(-1, std::memory_order_relaxed);
    if (trim_level >= 0) {
        // no device-idle wait (that was a visible stall): the images are retired and freed as soon as the GPU is done with them
        const uint64_t freed = texture_cache.release_all_cached_textures();
        LOG_WARN("[ANDROID MEMORY] trim level {}: released {} MiB of cached textures", trim_level, freed / (1024 * 1024));
        logging::flush();
    }

    save_pipelines(false);
}

bool VKState::save_pipelines(const bool now) {
    if (!persist_shader_cache)
        return true;

    const auto time_s = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    pipeline_cache.watch_foreign_blob(static_cast<uint64_t>(time_s));

    // the last save is still being written: whatever is due stays due
    if (pipeline_cache.save_in_progress())
        return false;

    // look once a frame if we need to save the pipeline cache

    uint64_t save_due = pipeline_cache.next_pipeline_cache_save.load();
    if (static_cast<uint64_t>(time_s) >= save_due || (now && save_due != std::numeric_limits<uint64_t>::max())) {
        pipeline_cache.save_pipeline_cache();

        // a worker that compiled a pipeline during the save has set a later deadline: it stays
        pipeline_cache.next_pipeline_cache_save.compare_exchange_strong(save_due, std::numeric_limits<uint64_t>::max());
    } else if (pipeline_cache.pipelines.size() != pipeline_cache.last_saved_pipeline_count
        && time_s >= pipeline_cache.last_save_time_s + 30 && pipeline_cache.last_save_time_s != 0) {
        // new pipelines since the last save and the debounce never fired (compiles keep coming): save at least every 30 s
        pipeline_cache.save_pipeline_cache();
    } else if (pipeline_cache.last_save_time_s == 0) {
        pipeline_cache.last_save_time_s = time_s;
    }
    return true;
}

bool VKState::game_paused() {
    // a game in the background may be swiped away or killed without another word: what it has compiled is on the disk before that
    return shaders_path.empty() || save_pipelines(true);
}

std::vector<uint32_t> VKState::dump_frame(DisplayState &display, uint32_t &width, uint32_t &height) {
    DisplayFrameInfo frame;
    {
        std::lock_guard<std::mutex> guard(display.display_info_mutex);
        frame = display.next_rendered_frame;
    }

    width = static_cast<uint32_t>(frame.image_size.x * res_multiplier);
    height = static_cast<uint32_t>(frame.image_size.y * res_multiplier);
    std::vector<uint32_t> picture = surface_cache.dump_frame(frame.base, width, height, frame.pitch);
    if (!picture.empty() || !frame.base || !mem || frame.image_size.x <= 0 || frame.image_size.y <= 0 || frame.pitch < static_cast<uint32_t>(frame.image_size.x))
        return picture;

    // The GPU did not draw this frame (a film, a menu the processor fills): the screen shows guest memory then, and so does the picture.
    width = static_cast<uint32_t>(frame.image_size.x);
    height = static_cast<uint32_t>(frame.image_size.y);
    const Address base = frame.base.address();
    const uint64_t bytes = static_cast<uint64_t>(frame.pitch) * height * sizeof(uint32_t);
    if (bytes > UINT32_MAX - base || !is_valid_addr_range(*mem, base, base + static_cast<uint32_t>(bytes)))
        return picture;
    picture.resize(static_cast<size_t>(width) * height);
    const uint8_t *const lines = frame.base.cast<const uint8_t>().get(*mem);
    for (uint32_t y = 0; y < height; y++)
        memcpy(&picture[static_cast<size_t>(y) * width], lines + static_cast<size_t>(y) * frame.pitch * sizeof(uint32_t), width * sizeof(uint32_t));
    return picture;
}

uint32_t VKState::get_features_mask() {
    union {
        struct {
            bool use_shader_interlock : 1;
            bool use_memory_mapping : 1;
            bool use_rgb_attributes : 1;
            bool use_scaled_attributes : 1;
            bool use_mask_bit : 1;
            bool preserve_f16_nan_as_u16 : 1;
            bool direct_fragcolor : 1;
            bool support_texture_barrier : 1;
            bool support_unknown_format : 1;
            bool use_clip_distance : 1;
            bool use_gxm_clip_planes : 1;
            bool support_vertex_stores : 1;
            bool support_fragment_stores : 1;
            bool preserve_float_nan : 1;
            bool half_arithmetic : 1;
            bool preserve_half_nan : 1;
            bool draw_constants : 1;
        };
        uint32_t value;
    } features_mask;
    static_assert(sizeof(features_mask) == sizeof(uint32_t));

    features_mask.value = 0;
    features_mask.use_shader_interlock = features.support_shader_interlock;
    features_mask.use_memory_mapping = features.enable_memory_mapping;
    features_mask.use_rgb_attributes = features.support_rgb_attributes;
    features_mask.use_scaled_attributes = pipeline_cache.support_scaled_vertex_attribute;
    features_mask.use_mask_bit = features.use_mask_bit;
    features_mask.preserve_f16_nan_as_u16 = features.preserve_f16_nan_as_u16;
    features_mask.direct_fragcolor = features.direct_fragcolor;
    features_mask.support_texture_barrier = features.support_texture_barrier;
    features_mask.support_unknown_format = features.support_unknown_format;
    features_mask.use_clip_distance = features.support_clip_distance;
    features_mask.use_gxm_clip_planes = features.support_gxm_clip_planes;
    features_mask.support_vertex_stores = features.support_vertex_stores;
    features_mask.support_fragment_stores = features.support_fragment_stores;
    features_mask.preserve_float_nan = features.preserve_float_nan;
    features_mask.half_arithmetic = features.half_arithmetic;
    features_mask.preserve_half_nan = features.preserve_half_nan;
    features_mask.draw_constants = features.draw_constants;

    return features_mask.value;
}

int VKState::get_supported_filters() {
    int filters = static_cast<int>(Filter::NEAREST) | static_cast<int>(Filter::BILINEAR) | static_cast<int>(Filter::BICUBIC) | static_cast<int>(Filter::FXAA);
    if (support_fsr)
        filters |= static_cast<int>(Filter::FSR);
    return filters;
}

void VKState::set_screen_filter(const std::string_view &filter) {
    if (filter == "FSR" && !support_fsr) {
        LOG_WARN("Trying to enable FSR but the GPU does not support it");
        renderer::send_single_command(*this, nullptr, renderer::CommandOpcode::SetScreenFilter, false, new std::string("Bilinear"));
        return;
    }

    renderer::send_single_command(*this, nullptr, renderer::CommandOpcode::SetScreenFilter, false, new std::string(filter));
}

#ifdef __ANDROID__
[[maybe_unused]] static bool range_overlaps_module_segment(KernelState *kernel, Address addr, uint32_t size) {
    if (!kernel)
        return true;
    const std::lock_guard<std::mutex> lock(kernel->mutex);
    for (const auto &[modid, module] : kernel->loaded_modules) {
        if (!module)
            continue;
        for (const auto &segment : module->info.segments) {
            if (segment.memsz == 0)
                continue;
            const Address seg_start = segment.vaddr.address();
            if (addr < seg_start + segment.memsz && seg_start < addr + size)
                return true;
        }
    }
    return false;
}
#endif

bool VKState::map_memory_page_table_fallback(MemState &mem, Ptr<void> address, uint32_t size) {
    constexpr vk::BufferUsageFlags mapped_memory_flags = vk::BufferUsageFlagBits::eIndexBuffer | vk::BufferUsageFlagBits::eVertexBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress | vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eTransferSrc;
    vkutil::Buffer buffer(mapped_buffer_bytes(size, KiB(4)));
    constexpr vma::AllocationCreateInfo memory_mapped_alloc = {
        .flags = vma::AllocationCreateFlagBits::eMapped | vma::AllocationCreateFlagBits::eHostAccessRandom,
        .usage = vma::MemoryUsage::eAutoPreferHost,
        .requiredFlags = vk::MemoryPropertyFlagBits::eHostCoherent,
        .preferredFlags = vk::MemoryPropertyFlagBits::eHostCached,
    };
    buffer.init_buffer(mapped_memory_flags, memory_mapped_alloc);
#ifdef __ANDROID__
    if (!test_arm64_atomics_on(buffer.mapped_data)) {
        LOG_ERROR("Page-table fallback memory cannot safely execute guest atomics for 0x{:X}", address.address());
        buffer.destroy();
        return false;
    }
#endif
    const uint64_t buffer_ptr_val = std::bit_cast<uint64_t>(buffer.mapped_data);
    const uint64_t buffer_offset = align(buffer_ptr_val, KiB(4)) - buffer_ptr_val;
    buffer.mapped_data = std::bit_cast<void *>(buffer_ptr_val + buffer_offset);

    vk::BufferDeviceAddressInfoKHR address_info{
        .buffer = buffer.buffer
    };
    const uint64_t buffer_address = device.getBufferAddress(address_info) + buffer_offset;
    const vk::Buffer mapped_buffer = buffer.buffer;

    add_external_mapping(mem, address.address(), size, static_cast<uint8_t *>(buffer.mapped_data));
    MappedMemory mapping{ address.address(), std::move(buffer), mapped_buffer, size, buffer_address };
    mapping.buffer_offset = static_cast<uint32_t>(buffer_offset);
    mapped_memories[address.address()] = std::move(mapping);
    return true;
}

bool VKState::map_memory(MemState &mem, Ptr<void> address, uint32_t size) {
    assert(features.enable_memory_mapping);
    // the address should be 4K aligned
    assert((address.address() & 4095) == 0);
    LOG_INFO("map_memory: addr 0x{:X} size 0x{:X} method {}", address.address(), size, static_cast<int>(mapping_method));
    constexpr vk::BufferUsageFlags mapped_memory_flags = vk::BufferUsageFlagBits::eIndexBuffer | vk::BufferUsageFlagBits::eVertexBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress | vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eTransferSrc;

    switch (mapping_method) {
    case MappingMethod::NativeBuffer: {
#ifdef __ANDROID__
        static std::atomic<bool> ahb_atomics_broken{ false };
        // Once a device is known to fault atomics on AHB mappings all ranges go page-table
        if (ahb_atomics_broken.load(std::memory_order_relaxed)) {
            LOG_INFO_ONCE("This device's AHardwareBuffer mappings fault ARM64 atomics - using page-table mapping for every range");
            return map_memory_page_table_fallback(mem, address, size);
        }

        // reuse a previously allocated buffer for this exact range if we kept one
        constexpr bool cache_native_buffers = true;
        const uint64_t cache_key = (static_cast<uint64_t>(address.address()) << 32) | size;
        if (cache_native_buffers) {
            auto cached = native_buffer_cache.find(cache_key);
            if (cached != native_buffer_cache.end()) {
                uint8_t *cached_location = reinterpret_cast<uint8_t *>(cached->second.mapped_location);
                const uint32_t cached_size = cached->second.mapping.size;
                mapped_memories[address.address()] = std::move(cached->second.mapping);
                add_external_mapping(mem, address.address(), size, cached_location);
                native_buffer_cache_bytes -= cached_size;
                native_buffer_cache.erase(cached);
                LOG_INFO_ONCE("Reusing cached AHardwareBuffers across unmap/remap (avoids repeated dma-buf allocation)");
                break;
            }
        }

        // The guest range starts at the same offset inside its host page as in guest addresses, so the host pages of the buffer line
        // up with the host-page grid of guest addresses: an mprotect trap (texture/surface write traps, aligned to host pages in guest
        // addresses) covers exactly the guest bytes it covers in the linear arena. 0 with 4 KiB host pages. The tail behind the
        // range is for reads past its end (mapped_tail.h).
        const uint32_t host_page = static_cast<uint32_t>(std::max<int>(mem.host_page_size, static_cast<int>(KiB(4))));
        const uint32_t page_offset = address.address() % host_page;
        native_buffer::Import imp;
        std::string detail;
        const native_buffer::ImportResult imported = native_buffer::import(*this, mapped_buffer_bytes(size, page_offset), mapped_memory_flags, true, imp, detail);
        if (imported != native_buffer::ImportResult::Ok) {
            if (imported == native_buffer::ImportResult::Atomics)
                ahb_atomics_broken.store(true, std::memory_order_relaxed);
            LOG_ERROR("Native buffer for 0x{:X} (0x{:X} bytes) failed: {} ({}) - this range falls back to a page-table mapping", address.address(), size,
                native_buffer::to_string(imported), detail);
            return map_memory_page_table_fallback(mem, address, size);
        }
        LOG_INFO_ONCE("NativeBuffer: guest ranges imported into memory type {} ({})", imp.memory_type, vk::to_string(physical_device_memory.memoryTypes[imp.memory_type].propertyFlags));
        uint8_t *const mapped_location = imp.cpu + page_offset;
        add_external_mapping(mem, address.address(), size, mapped_location);
        MappedMemory mapping{ address.address(), ExternalBuffer{ imp.memory, imp.hardware_buffer }, imp.buffer, size, imp.device_address + page_offset };
        mapping.buffer_offset = page_offset;
        mapped_memories[address.address()] = std::move(mapping);
#else
        LOG_CRITICAL("Native buffer is only supported on Android!");
#endif
        break;
    }
    case MappingMethod::PageTable: {
        // with the tail behind the range (mapped_tail.h) and 4 KiB to begin at an aligned address
        vkutil::Buffer buffer(mapped_buffer_bytes(size, KiB(4)));
        // HostCached is required, not preferred
        constexpr vma::AllocationCreateInfo memory_mapped_alloc = {
            .flags = vma::AllocationCreateFlagBits::eMapped | vma::AllocationCreateFlagBits::eHostAccessRandom,
            .usage = vma::MemoryUsage::eAutoPreferHost,
            .requiredFlags = vk::MemoryPropertyFlagBits::eHostCoherent | vk::MemoryPropertyFlagBits::eHostCached,
        };
        buffer.init_buffer(mapped_memory_flags, memory_mapped_alloc);
        {
            const vk::MemoryPropertyFlags got = allocator.getAllocationMemoryProperties(buffer.allocation);
            LOG_INFO("PageTable mapping memory: HostCached={} HostCoherent={} DeviceLocal={}",
                static_cast<bool>(got & vk::MemoryPropertyFlagBits::eHostCached),
                static_cast<bool>(got & vk::MemoryPropertyFlagBits::eHostCoherent),
                static_cast<bool>(got & vk::MemoryPropertyFlagBits::eDeviceLocal));
        }
        const uint64_t buffer_ptr_val = std::bit_cast<uint64_t>(buffer.mapped_data);
        const uint64_t buffer_offset = align(buffer_ptr_val, KiB(4)) - buffer_ptr_val;
        buffer.mapped_data = std::bit_cast<void *>(buffer_ptr_val + buffer_offset);

        vk::BufferDeviceAddressInfoKHR address_info{
            .buffer = buffer.buffer
        };
        const uint64_t buffer_address = device.getBufferAddress(address_info) + buffer_offset;
        const vk::Buffer mapped_buffer = buffer.buffer;

        add_external_mapping(mem, address.address(), size, static_cast<uint8_t *>(buffer.mapped_data));
        MappedMemory mapping{ address.address(), std::move(buffer), mapped_buffer, size, buffer_address };
        mapping.buffer_offset = static_cast<uint32_t>(buffer_offset);
        mapped_memories[address.address()] = std::move(mapping);
        break;
    }

    case MappingMethod::ExernalHost: {
        void *host_address = address.get(mem);
        auto host_mem_props = device.getMemoryHostPointerPropertiesEXT(vk::ExternalMemoryHandleTypeFlagBits::eHostAllocationEXT, host_address);
        assert(host_mem_props.memoryTypeBits != 0);

        int mapped_memory_type = -1;
        auto find_mem_type_with_flag = [&](const vk::MemoryPropertyFlags flags) {
            uint32_t host_mem_types = host_mem_props.memoryTypeBits;
            while (host_mem_types != 0) {
                // try to find a cached memory type
                mapped_memory_type = std::countr_zero(host_mem_types);
                host_mem_types -= (1 << mapped_memory_type);

                if ((physical_device_memory.memoryTypes[mapped_memory_type].propertyFlags & flags) == flags)
                    return;
            }

            mapped_memory_type = -1;
        };

        // first try to find a memory that is both coherent and cached
        find_mem_type_with_flag(vk::MemoryPropertyFlagBits::eHostCoherent | vk::MemoryPropertyFlagBits::eHostCached);
        if (mapped_memory_type == -1)
            // then only coherent (lower performance)
            find_mem_type_with_flag(vk::MemoryPropertyFlagBits::eHostCoherent);

        if (mapped_memory_type == -1) {
            LOG_CRITICAL_ONCE("No coherent memory available for memory mapping, this may be caused by an old driver!");
            mapped_memory_type = std::countr_zero(host_mem_props.memoryTypeBits);
        }

        vk::StructureChain<vk::MemoryAllocateInfo, vk::ImportMemoryHostPointerInfoEXT, vk::MemoryAllocateFlagsInfo> alloc_info{
            vk::MemoryAllocateInfo{
                .allocationSize = size,
                .memoryTypeIndex = static_cast<uint32_t>(mapped_memory_type) },
            vk::ImportMemoryHostPointerInfoEXT{
                .handleType = vk::ExternalMemoryHandleTypeFlagBits::eHostAllocationEXT,
                .pHostPointer = host_address },
            vk::MemoryAllocateFlagsInfo{
                .flags = vk::MemoryAllocateFlagBits::eDeviceAddress }
        };
        const vk::DeviceMemory device_memory = device.allocateMemory(alloc_info.get());

        vk::StructureChain<vk::BufferCreateInfo, vk::ExternalMemoryBufferCreateInfoKHR> buffer_info{
            vk::BufferCreateInfo{
                .size = size,
                .usage = mapped_memory_flags,
                .sharingMode = vk::SharingMode::eExclusive },
            vk::ExternalMemoryBufferCreateInfoKHR{
                .handleTypes = vk::ExternalMemoryHandleTypeFlagBits::eHostAllocationEXT }
        };
        const vk::Buffer mapped_buffer = device.createBuffer(buffer_info.get());
        device.bindBufferMemory(mapped_buffer, device_memory, 0);

        vk::BufferDeviceAddressInfoKHR address_info{
            .buffer = mapped_buffer
        };
        const uint64_t buffer_address = device.getBufferAddress(address_info);

        mapped_memories[address.address()] = { address.address(), ExternalBuffer{ device_memory, nullptr }, mapped_buffer, size, buffer_address };
        break;
    }

    case MappingMethod::DoubleBuffer: {
        if (!guest_forward.started() && !mem.use_page_table && can_write_closed_pages()) {
            guest_forward.start({
                .page_size = mem.host_page_size,
                .close = [&mem](Address begin, uint32_t closed_size, ProtectCallback touched, std::weak_ptr<void> owner) {
#if ECV_LAB_PROF
                    const ecv::oracle::prof::Timer prof_close_timer(ecv::oracle::prof::C_forward_close_ns);
                    ecv::oracle::prof::count(ecv::oracle::prof::C_forward_closes);
#endif
                    close_pages(mem, begin, closed_size, std::move(touched), std::move(owner));
                },
                .tell = [&mem](Address begin, uint32_t drawn_size) {
#if ECV_LAB_PROF
                    const ecv::oracle::prof::Timer prof_tell_timer(ecv::oracle::prof::C_forward_tell_ns);
#endif
                    surface_sync_internal_write = true;
                    notify_external_write(mem, begin, drawn_size);
                    surface_sync_internal_write = false;
                },
                .write = [this, &mem](Address to, const uint8_t *from, uint32_t bytes) {
#if ECV_LAB_PROF
                    const ecv::oracle::prof::Timer prof_write_timer(ecv::oracle::prof::C_forward_write_ns);
                    ecv::oracle::prof::count(ecv::oracle::prof::C_forward_write_bytes, bytes);
                    ecv::oracle::prof::count(ecv::oracle::prof::C_forward_writes);
#endif
                    if (mirrors_are_cached.load(std::memory_order_relaxed)) {
                        write_closed_pages(mem, to, from, bytes);
                    } else {
                        // the kernel would read the mirror 8 bytes at a time, each of them from the RAM
                        for_shared_pieces(from, bytes, [&](const size_t at, const uint8_t *piece, const size_t size) {
                            write_closed_pages(mem, to + static_cast<uint32_t>(at), piece, static_cast<uint32_t>(size));
                        });
                    }
                },
                .read = [&mem](Address from, uint8_t *to, uint32_t bytes) { read_closed_pages(mem, from, to, bytes); },
            });
            memory_that_asks = &mem;
            const std::lock_guard<std::mutex> lock(mem.protect_mutex);
            mem.before_open = std::make_shared<const std::function<bool(Address, bool)>>([this](const Address address, const bool may_wait) {
                if (!may_wait)
                    return guest_forward.missing_at(address).empty();
                const auto ask = [this](const std::vector<Address> &pictures) {
                    surface_cache.ask_for(pictures);
                    command_buffer_queue.wake();
                };
                // The threads that bring it cannot wait for it. They look at such a page only by accident: the picture comes right after.
                if (brings_pictures) {
                    ask(guest_forward.missing_at(address));
                    return false;
                }
                const bool there = guest_forward.fetch(address, std::chrono::milliseconds(500), ask);
                if (!there)
                    LOG_ERROR_ONCE("The picture at {} did not come from the GPU in time", log_hex(address));
                return there;
            });
        }
        vkutil::Buffer buffer(mapped_buffer_bytes(size));
        // copied from as well: a new surface over bytes the GPU has just written there (try_upload_guest_content)
        constexpr vk::BufferUsageFlags double_buffer_flags = mapped_memory_flags | vk::BufferUsageFlagBits::eTransferSrc;
        constexpr vma::AllocationCreateInfo double_buffer_alloc = {
            .flags = vma::AllocationCreateFlagBits::eHostAccessRandom | vma::AllocationCreateFlagBits::eMapped,
            .usage = vma::MemoryUsage::eAutoPreferHost,
            .requiredFlags = vk::MemoryPropertyFlagBits::eHostCoherent,
            .preferredFlags = vk::MemoryPropertyFlagBits::eHostCached,
        };
        buffer.init_buffer(double_buffer_flags, double_buffer_alloc);
        mirrors_are_cached.store(buffer.is_cached, std::memory_order_relaxed);

        vk::BufferDeviceAddressInfoKHR address_info{
            .buffer = buffer.buffer
        };
        const uint64_t buffer_address = device.getBufferAddress(address_info);
        const vk::Buffer mapped_buffer = buffer.buffer;
        mapped_memories[address.address()] = { address.address(), std::move(buffer), mapped_buffer, size, buffer_address };
        break;
    }

    default:
        LOG_CRITICAL("Mapping method not handled, report it to the devs!");
        break;
    }

    // memory state right after every mapping - if an LMK kill follows one, the last snapshot is the evidence
    return true;
}

#ifdef __ANDROID__
void VKState::release_cached_native_buffer(CachedNativeBuffer &cached) {
    device.destroyBuffer(cached.mapping.buffer);
    if (auto *ext = std::get_if<ExternalBuffer>(&cached.mapping.buffer_impl)) {
        device.freeMemory(ext->memory);
        native_buffer::release_hardware_buffer(ext->extra);
    }
}

void VKState::trim_native_buffer_cache(uint64_t budget) {
    while (native_buffer_cache_bytes > budget && !native_buffer_cache.empty()) {
        auto victim = native_buffer_cache.begin();
        native_buffer_cache_bytes -= victim->second.mapping.size;
        release_cached_native_buffer(victim->second);
        native_buffer_cache.erase(victim);
    }
}
#endif

void VKState::reset_caches() {
    texture_cache.reset();
    surface_cache.reset();
}

bool VKState::prepare_state_restore_teardown(std::string &error) {
    try {
        stop_gpu_requests_after_idle(request_queue, [&]() { wait_gpu_idle(); });
        return true;
    } catch (const std::exception &exception) {
        error = std::string("GPU restore teardown failed: ") + exception.what();
        return false;
    }
}

bool VKState::reset_frame_runtime_for_restore(std::string &error) {
    if (context || render_thread) {
        error = "GPU frame reset requires destroyed contexts and a stopped renderer";
        return false;
    }
    if (!request_queue.is_aborted()) {
        error = "GPU frame reset requires stopped request workers";
        return false;
    }
    try {
        wait_device_idle();
        reset_frame_runtime_after_idle(frames,
            [](FrameObject &frame) { frame.destroy_queue.destroy_objects(); },
            [&](FrameObject &frame) {
                reset_frame_commands(device, frame);
            });
        current_frame_idx = 1;
        frame_epoch = 1;
        last_scene_id = 0;
        reset_gpu_requests_after_join(request_queue);
        return true;
    } catch (const std::exception &exception) {
        error = std::string("GPU frame reset failed: ") + exception.what();
        return false;
    }
}

void VKState::flush_surfaces(MemState &mem) {
    surface_cache.flush_all_surfaces(mem);
}

void VKState::fetch_asked_pictures() {
    brings_pictures = true;
    surface_cache.fetch_asked_pictures();
}

void VKState::wait_device_idle() {
    const std::lock_guard<std::mutex> lock(present_queue_mutex);
    device.waitIdle();
}

void VKState::wait_gpu_idle() {
    wait_device_idle();
    // Cold launches have no GXM context/request reader yet. GPU completion
    // remains necessary, but no host writeback marker can run in that state.
    if (!features.enable_memory_mapping || !context
        || gpu_request_reader_count.load(std::memory_order_acquire) == 0
        || request_queue.is_aborted())
        return;

    auto promise = std::make_shared<std::promise<void>>();
    std::future<void> future = promise->get_future();
    if (!enqueue_gpu_request_callback(request_queue,
            std::make_unique<CallbackRequestFunction>([promise]() { promise->set_value(); }), false))
        return;

    while (future.wait_for(std::chrono::milliseconds(5)) != std::future_status::ready) {
        if (request_queue.is_aborted())
            return;
    }
}

void VKState::unmap_memory(MemState &mem, Ptr<void> address) {
    assert(features.enable_memory_mapping);

    auto ite = mapped_memories.find(address.address());
    if (ite == mapped_memories.end()) {
        LOG_CRITICAL("Could not find mapped memory to erase");
        return;
    }

    // the guest keeps what the GPU has drawn there
    surface_cache.bring_back(address.address(), static_cast<uint64_t>(address.address()) + ite->second.size, false);

    // we need to wait in case the buffer is being used
    try {
        wait_device_idle();
    } catch (const vk::DeviceLostError &) {
        log_device_fault();
        throw;
    }

    // Save-state teardown already joined every request reader before unmap.
    // Do not allocate a callback for that aborted queue; ordinary unmaps still
    // publish a drain marker while retaining ownership if publication races abort.
    if (!request_queue.is_aborted()) {
        auto promise = std::make_shared<std::promise<void>>();
        std::future<void> future = promise->get_future();
        if (!enqueue_gpu_request_callback(request_queue,
                std::make_unique<CallbackRequestFunction>([promise]() { promise->set_value(); }), false)
            && !request_queue.is_aborted()) {
            LOG_ERROR("Could not enqueue GPU unmap completion barrier");
            return;
        }
        while (future.wait_for(std::chrono::milliseconds(5)) != std::future_status::ready) {
            if (render_abort.load(std::memory_order_relaxed) || request_queue.is_aborted())
                break;
        }
    }

    // A range that fell back to page-table holds a vkutil::Buffer
    if ((mapping_method == MappingMethod::NativeBuffer || mapping_method == MappingMethod::ExernalHost)
        && std::holds_alternative<vkutil::Buffer>(ite->second.buffer_impl)) {
        remove_external_mapping(mem, address.cast<uint8_t>().get(mem), ite->second.size);
        mapped_memories.erase(ite);
        return;
    }

    switch (mapping_method) {
    case MappingMethod::ExernalHost:
        device.destroyBuffer(ite->second.buffer);
        device.freeMemory(std::get<ExternalBuffer>(ite->second.buffer_impl).memory);
        break;

    case MappingMethod::DoubleBuffer:
        remove_external_mapping(mem, address.cast<uint8_t>().get(mem), ite->second.size);
        // remove all the trapping related to these locations
        buffer_trapping.remove_range(address.address(), address.address() + ite->second.size);
        guest_forward.finish(address.address(), static_cast<uint64_t>(address.address()) + ite->second.size);
        break;

#ifdef __ANDROID__
    case MappingMethod::NativeBuffer: {
        uint8_t *mapped_location = address.cast<uint8_t>().get(mem);
        remove_external_mapping(mem, mapped_location, ite->second.size);

        constexpr uint64_t native_buffer_cache_budget = MiB(256);
        constexpr bool cache_native_buffers = true;
        const uint64_t cache_key = (static_cast<uint64_t>(address.address()) << 32) | ite->second.size;
        if (cache_native_buffers && !native_buffer_cache.contains(cache_key)) {
            const uint32_t cached_size = ite->second.size;
            CachedNativeBuffer entry{ std::move(ite->second), mapped_location };
            native_buffer_cache.insert_or_assign(cache_key, std::move(entry));
            native_buffer_cache_bytes += cached_size;
            mapped_memories.erase(ite);
            trim_native_buffer_cache(native_buffer_cache_budget);
            return;
        }

        device.destroyBuffer(ite->second.buffer);
        ExternalBuffer &buffer = std::get<ExternalBuffer>(ite->second.buffer_impl);
        device.freeMemory(buffer.memory);
        // the fd import got its own duplicate of the dma-buf fd (native_buffer.cpp): the hardware buffer is always ours to release
        native_buffer::release_hardware_buffer(buffer.extra);
        break;
    }
#endif

    case MappingMethod::PageTable:
        remove_external_mapping(mem, address.cast<uint8_t>().get(mem), ite->second.size);
        break;

    default:
        LOG_CRITICAL("Mapping method not handled, report it to the devs!");
        break;
    }
    mapped_memories.erase(ite);
}

std::tuple<vk::Buffer, uint32_t> VKState::get_matching_mapping(const Ptr<void> address) {
    auto mapped_memory = mapped_memories.lower_bound(address.address());
    if (mapped_memory == mapped_memories.end()
        || mapped_memory->first + mapped_memory->second.size < address.address()) {
        LOG_ERROR("Could not find matching mapped buffer for vertex stream");
        return { nullptr, 0 };
    }

    return std::make_tuple(mapped_memory->second.buffer, address.address() - mapped_memory->first + mapped_memory->second.buffer_offset);
}

std::optional<GuestSpan> VKState::mapping_span_at(const uint64_t address) const {
    if (address > std::numeric_limits<Address>::max())
        return std::nullopt;
    // mapped_memories is ordered by descending address: lower_bound is the mapping with the highest start <= address
    const auto it = mapped_memories.lower_bound(static_cast<Address>(address));
    if (it == mapped_memories.end() || address >= static_cast<uint64_t>(it->first) + it->second.size)
        return std::nullopt;
    return GuestSpan{ it->first, static_cast<uint64_t>(it->first) + it->second.size };
}

std::optional<uint64_t> VKState::next_mapping_start(const uint64_t address) const {
    if (address > std::numeric_limits<Address>::max())
        return std::nullopt;
    // the element before lower_bound (descending order) has the lowest start above the address
    const auto it = mapped_memories.lower_bound(static_cast<Address>(address));
    if (it == mapped_memories.begin())
        return std::nullopt;
    return static_cast<uint64_t>(std::prev(it)->first);
}

const uint8_t *VKState::mirror_of(const Address first, const uint64_t size) const {
    const auto mapping = mapped_memories.lower_bound(first);
    if (mapping == mapped_memories.end() || first + size > static_cast<uint64_t>(mapping->first) + mapping->second.size)
        return nullptr;
    const auto *const buffer = std::get_if<vkutil::Buffer>(&mapping->second.buffer_impl);
    return buffer && buffer->mapped_data ? static_cast<const uint8_t *>(buffer->mapped_data) + (first - mapping->first) : nullptr;
}

uint64_t VKState::copy_mirrors_to_guest(const MemState &mem, const Address first, const uint32_t row_stride, const uint32_t row_bytes, const uint32_t row_count) {
    uint64_t copied = 0;
    const auto copy_range = [&](uint64_t start, uint64_t size) {
        for_each_mapped_part(
            start, size, [this](uint64_t a) { return mapping_span_at(a); }, [this](uint64_t a) { return next_mapping_start(a); },
            [&](const GuestSpan &span, uint64_t part, uint64_t bytes) {
                const auto it = mapped_memories.find(static_cast<Address>(span.start));
                if (it == mapped_memories.end() || !std::holds_alternative<vkutil::Buffer>(it->second.buffer_impl))
                    return;
                const uint8_t *src = static_cast<const uint8_t *>(std::get<vkutil::Buffer>(it->second.buffer_impl).mapped_data) + (part - span.start);
                copy_from_shared(Ptr<uint8_t>(static_cast<Address>(part)).get(mem), src, bytes);
                copied += bytes;
            });
    };
    if (row_stride == row_bytes)
        copy_range(first, static_cast<uint64_t>(row_count) * row_bytes);
    else
        for (uint32_t row = 0; row < row_count; row++)
            copy_range(static_cast<uint64_t>(first) + static_cast<uint64_t>(row) * row_stride, row_bytes);
    return copied;
}

uint64_t VKState::get_matching_device_address(const Address address) {
    auto mapped_memory = mapped_memories.lower_bound(address);
    if (mapped_memory == mapped_memories.end()
        || mapped_memory->first + mapped_memory->second.size < address) {
        LOG_ERROR("Could not find matching mapped buffer for vertex stream");
        return 0;
    }

    return mapped_memory->second.buffer_address + address - mapped_memory->first;
}

int VKState::get_max_anisotropic_filtering() {
    return static_cast<int>(physical_device_properties.limits.maxSamplerAnisotropy);
}

void VKState::set_anisotropic_filtering(int anisotropic_filtering) {
    texture_cache.anisotropic_filtering = anisotropic_filtering;
}

int VKState::get_max_2d_texture_width() {
    return static_cast<int>(physical_device_properties.limits.maxImageDimension2D);
}

void VKState::set_async_compilation(bool enable) {
#ifndef NDEBUG
    // lab tier bisect (flag file ecv-force-path-sync-compile, ECV_FORCE_PATHS=sync-compile): every pipeline compiles on the render thread,
    // so no draw is skipped while its pipeline compiles (prof SK_PIPELINE_PENDING); the config value is ignored
    if (gpu_forced.sync_compile)
        enable = false;
#endif
    pipeline_cache.set_async_compilation(enable);
}

uint32_t VKState::get_gpu_version() {
    return physical_device_properties.driverVersion;
}

std::string_view VKState::get_gpu_name() {
    return physical_device_properties.deviceName.data();
}

} // namespace renderer::vulkan

static int get_supported_mapping_methods_mask(const vk::PhysicalDevice &gpu, const bool has_properties2, const vk::detail::DispatchLoaderDynamic &dispatch) {
    int mask = (1 << static_cast<int>(MappingMethod::Disabled));

#ifndef __APPLE__
    if (has_properties2) {
        bool support_buffer_device_address = false;
        bool support_standard_layout = false;
        bool support_external_memory = false;
#ifdef __ANDROID__
        bool support_android_buffer_import = false;
        bool support_unix_fd_import = false;
#endif
        for (const vk::ExtensionProperties &ext : gpu.enumerateDeviceExtensionProperties(nullptr, dispatch)) {
            const std::string_view name(ext.extensionName.data());
            if (name == vk::KHRBufferDeviceAddressExtensionName)
                support_buffer_device_address = true;
            else if (name == vk::KHRUniformBufferStandardLayoutExtensionName)
                support_standard_layout = true;
            else if (name == vk::EXTExternalMemoryHostExtensionName)
                support_external_memory = true;
#ifdef __ANDROID__
            else if (name == VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME)
                support_android_buffer_import = true;
            else if (name == VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME)
                support_unix_fd_import = true;
#endif
        }

        bool support_memory_mapping = true;
        if (support_buffer_device_address) {
            auto features = gpu.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceBufferDeviceAddressFeatures>(dispatch);
            support_buffer_device_address = static_cast<bool>(features.get<vk::PhysicalDeviceBufferDeviceAddressFeatures>().bufferDeviceAddress);
        }
        support_memory_mapping &= support_buffer_device_address;

        if (support_standard_layout) {
            auto features = gpu.getFeatures2KHR<vk::PhysicalDeviceFeatures2, vk::PhysicalDeviceUniformBufferStandardLayoutFeatures>(dispatch);
            support_standard_layout = static_cast<bool>(features.get<vk::PhysicalDeviceUniformBufferStandardLayoutFeatures>().uniformBufferStandardLayout);
        }
        support_memory_mapping &= support_standard_layout;

#ifdef __ANDROID__
        support_android_buffer_import &= android_get_device_api_level() >= 26;
        support_unix_fd_import &= android_get_device_api_level() >= 26;
#endif

        if (support_memory_mapping) {
            mask |= (1 << static_cast<int>(MappingMethod::DoubleBuffer));
            mask |= (1 << static_cast<int>(MappingMethod::PageTable));

            if (support_external_memory) {
                auto props = gpu.getProperties2KHR<vk::PhysicalDeviceProperties2, vk::PhysicalDeviceExternalMemoryHostPropertiesEXT>(dispatch);
                support_external_memory = (props.get<vk::PhysicalDeviceExternalMemoryHostPropertiesEXT>().minImportedHostPointerAlignment <= 4096);
            }

            if (support_external_memory)
                mask |= (1 << static_cast<int>(MappingMethod::ExernalHost));

#ifdef __ANDROID__
            if (support_android_buffer_import || support_unix_fd_import)
                mask |= (1 << static_cast<int>(MappingMethod::NativeBuffer));
#endif
        }
    }
#endif // !__APPLE__

    return mask;
}

renderer::VulkanDeviceInfo renderer::enumerate_vulkan_devices(const std::string &custom_driver_name) {
    VulkanDeviceInfo info;
    info.gpu_names.emplace_back("Automatic");
    info.custom_driver_requested = !custom_driver_name.empty();

    try {
        vk::detail::DispatchLoaderDynamic dispatch;
#ifdef __ANDROID__
        PFN_vkGetInstanceProcAddr vk_get_instance_proc_addr = android_driver::resolve_vk_get_instance_proc_addr(custom_driver_name);
        if (!vk_get_instance_proc_addr)
            return info;

        dispatch.init(vk_get_instance_proc_addr);
#else
        dispatch.init();
#endif

        vk::ApplicationInfo app_info{
            .apiVersion = instance_api_version(dispatch)
        };

        std::vector<const char *> instance_extensions;
        bool has_properties2 = false;
        for (const vk::ExtensionProperties &prop : vk::enumerateInstanceExtensionProperties(nullptr, dispatch)) {
            const std::string_view name(prop.extensionName.data());
            if (name == vk::KHRGetPhysicalDeviceProperties2ExtensionName) {
                instance_extensions.push_back(vk::KHRGetPhysicalDeviceProperties2ExtensionName);
                has_properties2 = true;
            }
#ifdef __APPLE__
            else if (name == vk::KHRPortabilityEnumerationExtensionName) {
                instance_extensions.push_back(vk::KHRPortabilityEnumerationExtensionName);
            }
#endif
        }

        vk::InstanceCreateInfo instance_info{
#ifdef __APPLE__
            .flags = vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR,
#endif
            .pApplicationInfo = &app_info,
        };
        instance_info.setPEnabledExtensionNames(instance_extensions);

        vk::UniqueInstance instance = vk::createInstanceUnique(instance_info, nullptr, dispatch);
        dispatch.init(instance.get(), dispatch.vkGetInstanceProcAddr);
        std::vector<vk::PhysicalDevice> physical_devices = instance->enumeratePhysicalDevices(dispatch);

        for (const vk::PhysicalDevice &gpu : physical_devices) {
            const vk::PhysicalDeviceProperties properties = gpu.getProperties(dispatch);
            info.gpu_names.emplace_back(properties.deviceName.data());
            info.mapping_method_masks.push_back(get_supported_mapping_methods_mask(gpu, has_properties2, dispatch));
            info.vendor_ids.push_back(properties.vendorID);
        }

#ifdef __ANDROID__
        if (info.custom_driver_requested && !physical_devices.empty())
            info.custom_driver_loaded = android_driver::is_custom_driver_loaded(
                custom_driver_name,
                physical_devices.front().getProperties(dispatch).vendorID,
                physical_devices.front().getProperties(dispatch).driverVersion,
                physical_devices.front().getProperties(dispatch).deviceName.data());
#endif
    } catch (const std::exception &e) {
        LOG_WARN("Vulkan device enumeration failed: {}", e.what());
    }

    return info;
}

namespace renderer::vulkan {

void VKState::precompile_shader(const ShadersHash &hash) {
    Sha256Hash empty_hash{};
    if (hash.vert != empty_hash) {
        pipeline_cache.precompile_shader(hash.vert);
    }
    if (hash.frag != empty_hash) {
        pipeline_cache.precompile_shader(hash.frag);
    }

    programs_count_pre_compiled++;
    LOG_INFO("Program Compiled {}/{}", programs_count_pre_compiled, shaders_cache_hashs.size());
}

void VKState::preclose_action() {
    // Stop the GPU request wait thread before destruction begins.
    // VKState (owns the queue) is destroyed before VKContext (owns the thread).
    request_queue.abort();

    // make sure we are in a game
    if (shaders_path.empty())
        return;

    log_shader_cache_summary("session end");
    pipeline_cache.save_pipeline_cache();
    pipeline_cache.prewarm_stop();
    flush_shader_cache_writes();
    COMPILE_STATS_LOG("session end");
}

BufferTrapping::BufferTrapping(VKState &state)
    : state(state) {}

TrappedBuffer *BufferTrapping::access_buffer(Address addr, uint32_t size, MemState &mem, bool always_trap, bool cover_everything) {
    if (const GuestCopies::Copy *const copy = always_trap ? nullptr : copies.find(addr, size)) {
        temp_buffer.size = size;
#if ECV_ORACLE
        temp_buffer.mapped_location = ecv::oracle::gpu::dbg(ecv::oracle::gpu::DBG_UB_CHECK | ecv::oracle::gpu::DBG_MIRROR_VERIFY) ? const_cast<uint8_t *>(state.mirror_of(addr, size)) : nullptr;
#endif
        temp_buffer.extra = copy->max_index(size);
        return &temp_buffer;
    }
    // The declared size is an upper bound, not what the game allocated: copy the part that is
    // mapped rather than refusing the whole buffer
    auto mem_it = state.mapped_memories.lower_bound(addr);
    if (mem_it == state.mapped_memories.end() || mem_it->first + mem_it->second.size <= addr) {
        LOG_ERROR("Buffer at address {} is not mapped", log_hex(addr));
        temp_buffer.size = 0;
        temp_buffer.extra = ~0;
        return &temp_buffer;
    }
    const uint32_t available = mem_it->first + mem_it->second.size - addr;
    if (size > available) {
        LOG_WARN_ONCE("Buffer at address {} ({} bytes) runs past its mapped block, copying the {} bytes that are mapped", log_hex(addr), size, available);
        size = available;
    }

    const bool is_buffer_small = (size < 3 * KiB(4));

    if (is_buffer_small && always_trap) {
        // overwise we may end up with trapping nothing
        cover_everything = true;
    } else if (is_buffer_small) {
        // not big enough to apply buffer trapping
        if (mem_it->first + mem_it->second.size < addr + size) {
            LOG_ERROR("Buffer at address {} is not completely mapped", log_hex(addr));
            return &temp_buffer;
        }

        temp_buffer.size = size;
        temp_buffer.mapped_location = reinterpret_cast<uint8_t *>(std::get<vkutil::Buffer>(mem_it->second.buffer_impl).mapped_data);
        temp_buffer.mapped_location += addr - mem_it->first;
        temp_buffer.extra = ~0;

        copies.before_copy(addr, size, [&](const Address address, GuestCopies::Page &page) {
            add_protect(mem, address, KiB(4), MemPerm::ReadOnly, [pages = copies.keeper(), &page](Address, bool) {
                page.closed.store(0, std::memory_order_release);
                return true;
            });
        });
        memcpy(temp_buffer.mapped_location, Ptr<void>(addr).get(mem), size);
        copies.copied(addr, size);
        return &temp_buffer;
    }

    const auto on_guest_write = [](const std::shared_ptr<std::atomic<bool>> &dirty) {
        return [dirty](Address, bool) {
            dirty->store(true, std::memory_order_release);
            return true;
        };
    };
    const auto drop_overlapping_dirty_buffers = [&](std::map<Address, TrappedBuffer>::iterator next_it) {
        next_it++;
        while (next_it != trapped_buffers.end() && next_it->first < addr + size) {
            if (next_it->second.dirty->load(std::memory_order_acquire)) {
                recent.forget(next_it->first);
                next_it = trapped_buffers.erase(next_it);
            } else
                next_it++;
        }
    };

    // nothing changed in the protected pages of this buffer
    const auto bring_edges_up_to_date = [&](TrappedBuffer &buffer) -> TrappedBuffer * {
        if (buffer.edges_time == copies.scene_time())
            return &buffer;
        buffer.edges_time = copies.scene_time();
        // the protected pages are unchanged; the partial edge pages are not protected (a guest write there raises no
        // fault): bring them up to date in the mirror without reading back from uncached write-combined memory
        const Address end = addr + buffer.size;
        Address r0_beg = 0, r0_end = 0, r1_beg = 0, r1_end = 0;
        if (buffer.mapped_location) {
            if (buffer.protect_begin >= buffer.protect_end) {
                r0_beg = addr;
                r0_end = end;
            } else {
                r0_beg = addr;
                r0_end = std::min(buffer.protect_begin, end);
                r1_beg = std::max(buffer.protect_end, addr);
                r1_end = end;
            }
        }
        const uint32_t len0 = (r0_beg < r0_end) ? (r0_end - r0_beg) : 0;
        const uint32_t len1 = (r1_beg < r1_end) ? (r1_end - r1_beg) : 0;
        if (len0 == 0 && len1 == 0)
            return &buffer;

        if (buffer.extra == ~0u) {
            if (len0)
                memcpy(buffer.mapped_location + (r0_beg - addr), Ptr<uint8_t>(r0_beg).get(mem), len0);
            if (len1)
                memcpy(buffer.mapped_location + (r1_beg - addr), Ptr<uint8_t>(r1_beg).get(mem), len1);
            buffer.edge_hash_valid = false;
            return &buffer;
        }

        const uint8_t *guest0 = len0 ? Ptr<uint8_t>(r0_beg).get(mem) : nullptr;
        const uint8_t *guest1 = len1 ? Ptr<uint8_t>(r1_beg).get(mem) : nullptr;
        uint64_t new_hash = 0;
        if (len0 && len1) {
            new_hash = XXH3_64bits(guest0, len0);
            new_hash = XXH3_64bits_withSeed(guest1, len1, new_hash);
        } else if (len0) {
            new_hash = XXH3_64bits(guest0, len0);
        } else {
            new_hash = XXH3_64bits(guest1, len1);
        }
        if (!buffer.edge_hash_valid || new_hash != buffer.edge_hash) {
            if (len0)
                memcpy(buffer.mapped_location + (r0_beg - addr), guest0, len0);
            if (len1)
                memcpy(buffer.mapped_location + (r1_beg - addr), guest1, len1);
            buffer.edge_hash = new_hash;
            buffer.edge_hash_valid = true;
            buffer.extra = ~0u; // derived from the content (max index)
        }
        return &buffer;
    };
    if (TrappedBuffer *const known = recent.find(addr); known && !known->dirty->load(std::memory_order_acquire) && known->size >= size)
        return bring_edges_up_to_date(*known);

    auto it = trapped_buffers.find(addr);
    bool is_new = false;
    if (it != trapped_buffers.end()) {
        // must check if everything match
        TrappedBuffer &buffer = it->second;
        recent.remember(addr, &buffer);
        if (!buffer.dirty->load(std::memory_order_acquire) && buffer.size < size && buffer.mapped_location
            && buffer.protect_begin < buffer.protect_end) {
            // The next draw reaches further into a buffer that did not change (many draws out of one vertex buffer, each with
            // higher indices): only what is new is protected and copied, not the whole buffer once per draw.
            const Address new_begin = std::min(buffer.protect_end, addr + buffer.size);
            const Address new_protect_end = cover_everything ? align(addr + size, KiB(4)) : align_down(addr + size, KiB(4));
            buffer.size = size;
            buffer.extra = ~0u;
            buffer.edge_hash_valid = false;
            buffer.edges_time = 0;
            if (new_protect_end > buffer.protect_end) {
                drop_overlapping_dirty_buffers(it);
                buffer.protect_end = new_protect_end;
                // the whole range again: it stays one segment, so the next write of the game faults once
                add_protect(mem, buffer.protect_begin, buffer.protect_end - buffer.protect_begin, MemPerm::ReadOnly, on_guest_write(buffer.dirty));
            }
            if (buffer.protect_begin > addr)
                memcpy(buffer.mapped_location, Ptr<uint8_t>(addr).get(mem), buffer.protect_begin - addr);
            memcpy(buffer.mapped_location + (new_begin - addr), Ptr<uint8_t>(new_begin).get(mem), addr + size - new_begin);
            return &buffer;
        }
        if (!buffer.dirty->load(std::memory_order_acquire) && buffer.size >= size)
            return bring_edges_up_to_date(buffer);
    } else {
        it = trapped_buffers.emplace(std::piecewise_construct, std::forward_as_tuple(addr), std::forward_as_tuple()).first;
        recent.remember(addr, &it->second);
        is_new = true;
    }

    drop_overlapping_dirty_buffers(it);
    it->second.size = size;
    it->second.dirty->store(false, std::memory_order_release);
    it->second.extra = ~0;
    it->second.edge_hash_valid = false;
    it->second.edges_time = 0;

    if (is_new) {
        if (mem_it->first + mem_it->second.size < addr + size) {
            LOG_ERROR("Buffer at address {} is not completely mapped", log_hex(addr));
            return &it->second;
        }

        it->second.mapped_location = reinterpret_cast<uint8_t *>(std::get<vkutil::Buffer>(mem_it->second.buffer_impl).mapped_data);
        it->second.mapped_location += addr - mem_it->first;
    }

    Address aligned_addr;
    uint32_t aligned_size;
    if (cover_everything) {
        aligned_addr = align_down(addr, KiB(4));
        aligned_size = align(addr + size, KiB(4)) - aligned_addr;
    } else {
        aligned_addr = align(addr, KiB(4));
        aligned_size = align_down(addr + size - aligned_addr, KiB(4));
    }
    it->second.protect_begin = aligned_size != 0 ? aligned_addr : 0;
    it->second.protect_end = aligned_size != 0 ? aligned_addr + aligned_size : 0;
    if (aligned_size != 0) {
        add_protect(mem, aligned_addr, aligned_size, MemPerm::ReadOnly, on_guest_write(it->second.dirty));
    }

    // copy back the data as it was non-existent or dirty
    memcpy(it->second.mapped_location, Ptr<void>(addr).get(mem), size);

    return &it->second;
}

void BufferTrapping::bring_pieces(const Address addr, uint32_t size, const bool stored, MemState &mem) {
    const std::optional<GuestSpan> span = state.mapping_span_at(addr);
    if (!span) {
        LOG_ERROR("Buffer at address {} is not mapped", log_hex(addr));
        return;
    }
    size = static_cast<uint32_t>(std::min<uint64_t>(size, span->end - addr));
    uint8_t *const mirror = const_cast<uint8_t *>(state.mirror_of(static_cast<Address>(span->start), 1));
    if (!mirror)
        return;
    const PieceCopies::Mapped mapped{ span->start, span->end, Ptr<const uint8_t>(static_cast<Address>(span->start)).get(mem), mirror };
    pieces.bring(addr, size, stored, mapped, copies.scene_time(), [&](const uint32_t piece, const uint32_t bytes, const PieceCopies::Written &written) {
        add_protect(mem, piece, bytes, MemPerm::ReadOnly, [written](Address, bool) {
            written->store(true, std::memory_order_release);
            return true;
        });
    });
}

void BufferTrapping::remove_range(Address start, Address end) {
    copies.forget_all();
    pieces.forget(start, end);
    auto it = trapped_buffers.lower_bound(start);
    while (it != trapped_buffers.end() && it->first < end) {
        recent.forget(it->first);
        it = trapped_buffers.erase(it);
    }
}

} // namespace renderer::vulkan
