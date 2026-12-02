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

// CPU vs GPU parity of the texture decode compute shaders (renderer/src/vulkan/tex_decode_shaders): the same random guest data goes
// through the CPU reference decoder (what the OpenGL backend still uses) and through the shader on a software Vulkan driver
// (lavapipe, libvulkan_lvp.dll from the Android emulator; directory in ECV_LVP_DIR). The outputs must match byte for byte.
// The tests skip when no Vulkan driver can be loaded.
// Build and run with run-core-host-tests.ps1 -Target tex_decode_host_tests.

#include <gtest/gtest.h>

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include "pvrt-dec.h"
#include <renderer/bc_decode.h>

#include <algorithm>
#include <chrono>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <map>
#include <random>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

#include "tex_decode_shaders.inc"
#include "tex_decode_shaders_bounds.inc"

// ---- a minimal compute runner ---------------------------------------------------------------------------------------

struct Gpu {
    bool ok = false;
    std::string why;
    PFN_vkGetInstanceProcAddr gipa = nullptr;
    VkInstance instance = nullptr;
    VkPhysicalDevice phys = nullptr;
    VkDevice device = nullptr;
    VkQueue queue = nullptr;
    uint32_t family = 0;
    VkPhysicalDeviceMemoryProperties mem{};
    PFN_vkGetDeviceProcAddr gdpa = nullptr;
#define VKFN(name) PFN_##name name = nullptr;
    VKFN(vkCreateDevice) VKFN(vkEnumeratePhysicalDevices) VKFN(vkGetPhysicalDeviceQueueFamilyProperties)
    VKFN(vkGetPhysicalDeviceMemoryProperties) VKFN(vkGetDeviceQueue) VKFN(vkCreateBuffer) VKFN(vkGetBufferMemoryRequirements)
    VKFN(vkAllocateMemory) VKFN(vkBindBufferMemory) VKFN(vkMapMemory) VKFN(vkCreateShaderModule) VKFN(vkCreateDescriptorSetLayout)
    VKFN(vkCreatePipelineLayout) VKFN(vkCreateComputePipelines) VKFN(vkCreateDescriptorPool) VKFN(vkAllocateDescriptorSets)
    VKFN(vkUpdateDescriptorSets) VKFN(vkCreateCommandPool) VKFN(vkAllocateCommandBuffers) VKFN(vkBeginCommandBuffer)
    VKFN(vkEndCommandBuffer) VKFN(vkCmdBindPipeline) VKFN(vkCmdBindDescriptorSets) VKFN(vkCmdPushConstants) VKFN(vkCmdDispatch)
    VKFN(vkQueueSubmit) VKFN(vkQueueWaitIdle) VKFN(vkDestroyDevice) VKFN(vkDestroyBuffer) VKFN(vkFreeMemory)
    VKFN(vkDestroyPipeline) VKFN(vkDestroyPipelineLayout) VKFN(vkDestroyDescriptorSetLayout) VKFN(vkDestroyShaderModule)
    VKFN(vkDestroyDescriptorPool) VKFN(vkDestroyCommandPool)
#undef VKFN

    Gpu() {
#ifdef _WIN32
        const char *dir = std::getenv("ECV_LVP_DIR");
        const std::string base = dir ? dir : "C:\\Users\\SBRO\\AppData\\Local\\Android\\Sdk\\emulator\\lib64\\vulkan";
        HMODULE module = LoadLibraryExA((base + "\\libvulkan_lvp.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!module) {
            why = "libvulkan_lvp.dll not found (set ECV_LVP_DIR)";
            return;
        }
        gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(module, "vk_icdGetInstanceProcAddr"));
#endif
        if (!gipa) {
            why = "no Vulkan driver";
            return;
        }
        auto create_instance = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
        VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo ici{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
        ici.pApplicationInfo = &app;
        if (create_instance(&ici, nullptr, &instance) != VK_SUCCESS) {
            why = "vkCreateInstance failed";
            return;
        }
#define LOADI(name) name = reinterpret_cast<PFN_##name>(gipa(instance, #name))
        LOADI(vkCreateDevice);
        LOADI(vkEnumeratePhysicalDevices);
        LOADI(vkGetPhysicalDeviceQueueFamilyProperties);
        LOADI(vkGetPhysicalDeviceMemoryProperties);
        gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(instance, "vkGetDeviceProcAddr"));
#undef LOADI
        uint32_t count = 1;
        vkEnumeratePhysicalDevices(instance, &count, &phys);
        if (!phys) {
            why = "no physical device";
            return;
        }
        uint32_t qcount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(phys, &qcount, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qcount);
        vkGetPhysicalDeviceQueueFamilyProperties(phys, &qcount, qf.data());
        bool found = false;
        for (uint32_t i = 0; i < qcount; i++) {
            if (qf[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
                family = i;
                found = true;
                break;
            }
        }
        if (!found) {
            why = "no compute queue";
            return;
        }
        float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
        qci.queueFamilyIndex = family;
        qci.queueCount = 1;
        qci.pQueuePriorities = &prio;
        VkDeviceCreateInfo dci{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        if (vkCreateDevice(phys, &dci, nullptr, &device) != VK_SUCCESS) {
            why = "vkCreateDevice failed";
            return;
        }
#define LOADD(name) name = reinterpret_cast<PFN_##name>(gdpa(device, #name))
        LOADD(vkGetDeviceQueue); LOADD(vkCreateBuffer); LOADD(vkGetBufferMemoryRequirements); LOADD(vkAllocateMemory);
        LOADD(vkBindBufferMemory); LOADD(vkMapMemory); LOADD(vkCreateShaderModule); LOADD(vkCreateDescriptorSetLayout);
        LOADD(vkCreatePipelineLayout); LOADD(vkCreateComputePipelines); LOADD(vkCreateDescriptorPool);
        LOADD(vkAllocateDescriptorSets); LOADD(vkUpdateDescriptorSets); LOADD(vkCreateCommandPool);
        LOADD(vkAllocateCommandBuffers); LOADD(vkBeginCommandBuffer); LOADD(vkEndCommandBuffer); LOADD(vkCmdBindPipeline);
        LOADD(vkCmdBindDescriptorSets); LOADD(vkCmdPushConstants); LOADD(vkCmdDispatch); LOADD(vkQueueSubmit);
        LOADD(vkQueueWaitIdle); LOADD(vkDestroyDevice); LOADD(vkDestroyBuffer); LOADD(vkFreeMemory); LOADD(vkDestroyPipeline);
        LOADD(vkDestroyPipelineLayout); LOADD(vkDestroyDescriptorSetLayout); LOADD(vkDestroyShaderModule);
        LOADD(vkDestroyDescriptorPool); LOADD(vkDestroyCommandPool);
#undef LOADD
        vkGetDeviceQueue(device, family, 0, &queue);
        vkGetPhysicalDeviceMemoryProperties(phys, &mem);
        ok = true;
    }

    // runs `spv` over `words` (read and written in place), one storage buffer at binding 0
    bool run(const uint32_t *spv, size_t spv_bytes, const void *push, uint32_t push_bytes, std::vector<uint32_t> &words, uint32_t groups_x, uint32_t groups_y) {
        VkBufferCreateInfo bci{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bci.size = words.size() * 4;
        bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        VkBuffer buffer;
        vkCreateBuffer(device, &bci, nullptr, &buffer);
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(device, buffer, &req);
        uint32_t type = ~0u;
        for (uint32_t i = 0; i < mem.memoryTypeCount; i++) {
            const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            if ((req.memoryTypeBits & (1u << i)) && (mem.memoryTypes[i].propertyFlags & want) == want) {
                type = i;
                break;
            }
        }
        if (type == ~0u)
            return false;
        VkMemoryAllocateInfo mai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = type;
        VkDeviceMemory memory;
        vkAllocateMemory(device, &mai, nullptr, &memory);
        vkBindBufferMemory(device, buffer, memory, 0);
        void *mapped = nullptr;
        vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped);
        std::memcpy(mapped, words.data(), words.size() * 4);

        // the pipelines are kept (the shader compile of lavapipe takes about a second): one per shader and push constant size
        struct Pipe {
            VkShaderModule module;
            VkDescriptorSetLayout set_layout;
            VkPipelineLayout layout;
            VkPipeline pipeline;
        };
        static std::map<std::pair<const uint32_t *, uint32_t>, Pipe> pipes;
        Pipe &pp = pipes[{ spv, push_bytes }];
        if (!pp.pipeline) {
            VkShaderModuleCreateInfo smi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
            smi.codeSize = spv_bytes;
            smi.pCode = spv;
            vkCreateShaderModule(device, &smi, nullptr, &pp.module);
            VkDescriptorSetLayoutBinding binding{ 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
            VkDescriptorSetLayoutCreateInfo dsli{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
            dsli.bindingCount = 1;
            dsli.pBindings = &binding;
            vkCreateDescriptorSetLayout(device, &dsli, nullptr, &pp.set_layout);
            VkPushConstantRange range{ VK_SHADER_STAGE_COMPUTE_BIT, 0, push_bytes };
            VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
            pli.setLayoutCount = 1;
            pli.pSetLayouts = &pp.set_layout;
            pli.pushConstantRangeCount = 1;
            pli.pPushConstantRanges = &range;
            vkCreatePipelineLayout(device, &pli, nullptr, &pp.layout);
            VkComputePipelineCreateInfo cpi{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
            cpi.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, pp.module, "main", nullptr };
            cpi.layout = pp.layout;
            vkCreateComputePipelines(device, nullptr, 1, &cpi, nullptr, &pp.pipeline);
        }
        VkDescriptorSetLayout set_layout = pp.set_layout;
        VkPipelineLayout layout = pp.layout;
        VkPipeline pipeline = pp.pipeline;

        VkDescriptorPoolSize psize{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
        VkDescriptorPoolCreateInfo dpi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        dpi.maxSets = 1;
        dpi.poolSizeCount = 1;
        dpi.pPoolSizes = &psize;
        VkDescriptorPool pool;
        vkCreateDescriptorPool(device, &dpi, nullptr, &pool);
        VkDescriptorSetAllocateInfo dsai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        dsai.descriptorPool = pool;
        dsai.descriptorSetCount = 1;
        dsai.pSetLayouts = &set_layout;
        VkDescriptorSet set;
        vkAllocateDescriptorSets(device, &dsai, &set);
        VkDescriptorBufferInfo dbi{ buffer, 0, VK_WHOLE_SIZE };
        VkWriteDescriptorSet write{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        write.dstSet = set;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &dbi;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);

        VkCommandPoolCreateInfo cpci{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        cpci.queueFamilyIndex = family;
        VkCommandPool cmd_pool;
        vkCreateCommandPool(device, &cpci, nullptr, &cmd_pool);
        VkCommandBufferAllocateInfo cbai{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cbai.commandPool = cmd_pool;
        cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbai.commandBufferCount = 1;
        VkCommandBuffer cmd;
        vkAllocateCommandBuffers(device, &cbai, &cmd);
        VkCommandBufferBeginInfo cbbi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        vkBeginCommandBuffer(cmd, &cbbi);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, push_bytes, push);
        vkCmdDispatch(cmd, groups_x, groups_y, 1);
        vkEndCommandBuffer(cmd);
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        vkQueueSubmit(queue, 1, &si, nullptr);
        vkQueueWaitIdle(queue);
        std::memcpy(words.data(), mapped, words.size() * 4);

        vkDestroyCommandPool(device, cmd_pool, nullptr);
        vkDestroyDescriptorPool(device, pool, nullptr);
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, memory, nullptr);
        return true;
    }
};

Gpu &gpu() {
    static Gpu g;
    return g;
}


// Runs the bounds checked build of a shader (every access to the buffer is checked against the regions the host staged) on the same initial
// buffer and requires the same result and no violation. `after` is the buffer after the normal run.
struct Regions {
    uint32_t raw_lo, raw_hi, pal_lo, pal_hi, out_lo, out_hi;
};

void check_bounds(Gpu &g, const uint32_t *spv, size_t spv_bytes, const void *push, uint32_t push_bytes, std::vector<uint32_t> initial, const Regions &r,
    uint32_t groups_x, uint32_t groups_y, const std::vector<uint32_t> &after, const std::string &what) {
    // the flag word is the last word of the buffer, the shader also gets the regions
    initial.push_back(0);
    std::vector<uint8_t> big(push_bytes + 7 * 4);
    std::memcpy(big.data(), push, push_bytes);
    const uint32_t extra[7] = { r.raw_lo, r.raw_hi, r.pal_lo, r.pal_hi, r.out_lo, r.out_hi, static_cast<uint32_t>(initial.size() - 1) };
    std::memcpy(big.data() + push_bytes, extra, sizeof(extra));
    ASSERT_TRUE(g.run(spv, spv_bytes, big.data(), static_cast<uint32_t>(big.size()), initial, groups_x, groups_y));
    EXPECT_EQ(initial.back(), 0u) << what << ": out of bounds access (1 = read, 2 = write)";
    initial.pop_back();
    ASSERT_EQ(initial.size(), after.size());
    EXPECT_TRUE(initial == after) << what << ": the bounds checked build gives another result";
}

// ---- PVRTC ---------------------------------------------------------------------------------------------------------

struct PvrtcPush {
    uint32_t src_word, dst_word, stored, bpp, ii, true_w, true_h, out_w, out_h, groups_x;
};

// decodes with the shader the way TexDecoder::decode_pvrtc does (same push constants), returns RGBA8 width x height
std::vector<uint8_t> pvrtc_gpu(Gpu &g, const std::vector<uint8_t> &data, bool two_bpp, bool ii, uint32_t width, uint32_t height) {
    const uint32_t true_w = std::max(width, two_bpp ? 16u : 8u);
    const uint32_t true_h = std::max(height, 8u);
    const uint32_t word_w = two_bpp ? 8 : 4;
    const uint32_t calls = (true_w / word_w) * (true_h / 4);
    const uint32_t raw_words = static_cast<uint32_t>((data.size() + 15) / 16 * 4);
    std::vector<uint32_t> words(raw_words + width * height + 64, 0xDEADBEEFu);
    std::memset(words.data(), 0, raw_words * 4);
    std::memcpy(words.data(), data.data(), data.size());
    const uint32_t groups = (calls + 63) / 64;
    const uint32_t groups_x = std::min(groups, 65535u);
    const uint32_t groups_y = (groups + groups_x - 1) / groups_x;
    const PvrtcPush push{ 0, raw_words, static_cast<uint32_t>(data.size() / 4), two_bpp ? 2u : 4u, ii ? 1u : 0u, true_w, true_h, width, height, groups_x * 64 };
    const std::vector<uint32_t> initial = words;
    EXPECT_TRUE(g.run(tex_decode_pvrtc_spv, sizeof(tex_decode_pvrtc_spv), &push, sizeof(push), words, groups_x, groups_y));
    check_bounds(g, tex_decode_pvrtc_spv_bounds, sizeof(tex_decode_pvrtc_spv_bounds), &push, sizeof(push), initial,
        { 0, static_cast<uint32_t>(data.size() / 4), 0, 0, raw_words, raw_words + width * height }, groups_x, groups_y, words, "pvrtc");
    std::vector<uint8_t> out(width * height * 4);
    std::memcpy(out.data(), words.data() + raw_words, out.size());
    return out;
}

void check_pvrtc(bool two_bpp, bool ii, uint32_t width, uint32_t height, uint32_t seed) {
    Gpu &g = gpu();
    if (!g.ok)
        GTEST_SKIP() << g.why;
    const uint32_t word_w = two_bpp ? 8 : 4;
    const size_t stored = static_cast<size_t>((width + word_w - 1) / word_w) * ((height + 3) / 4) * 8;
    std::mt19937 rng(seed);
    for (int round = 0; round < 3; round++) {
        std::vector<uint8_t> data(stored);
        for (uint8_t &b : data)
            b = static_cast<uint8_t>(rng());
        if (round == 1) {
            // the colour words with the opaque / mode bits mostly set (the second 32 bit word of every 8 byte word)
            for (size_t i = 0; i + 8 <= stored; i += 8)
                data[i + 7] |= 0x80, data[i + 3] |= 0x00;
        } else if (round == 2) {
            // only the opaque bit of colour B cleared (the transparent colour modes)
            for (size_t i = 0; i + 8 <= stored; i += 8)
                data[i + 7] &= 0x7f, data[i + 5] &= 0x7f;
        }
        std::vector<uint8_t> cpu(width * height * 4, 0xCD);
        pvr::PVRTDecompressPVRTC(data.data(), two_bpp ? 1 : 0, width, height, ii ? 1 : 0, cpu.data());
        const std::vector<uint8_t> gpu_out = pvrtc_gpu(g, data, two_bpp, ii, width, height);
        ASSERT_EQ(cpu.size(), gpu_out.size());
        size_t diff = 0;
        size_t first = 0;
        for (size_t i = 0; i < cpu.size(); i++) {
            if (cpu[i] != gpu_out[i]) {
                if (!diff)
                    first = i;
                diff++;
            }
        }
        EXPECT_EQ(diff, 0u) << (two_bpp ? "2bpp" : "4bpp") << (ii ? " II " : " ") << width << "x" << height << " round " << round
                            << ": first differing byte " << first << " cpu " << int(cpu[first]) << " gpu " << int(gpu_out[first]);
    }
}

struct PvrtcCase {
    bool two_bpp;
    bool ii;
    uint32_t w, h;
};

class PvrtcParity : public testing::TestWithParam<PvrtcCase> {};

TEST_P(PvrtcParity, MatchesCpuDecoder) {
    const PvrtcCase c = GetParam();
    check_pvrtc(c.two_bpp, c.ii, c.w, c.h, 1234u + c.w * 31u + c.h);
}

std::vector<PvrtcCase> pvrtc_cases() {
    std::vector<PvrtcCase> v;
    const std::pair<uint32_t, uint32_t> sizes[] = { { 8, 8 }, { 16, 8 }, { 16, 16 }, { 32, 8 }, { 8, 32 }, { 64, 64 }, { 128, 32 }, { 32, 128 }, { 256, 256 },
        // levels smaller than the decoder minimum (padded)
        { 4, 4 }, { 8, 4 }, { 2, 2 }, { 1, 1 }, { 16, 4 }, { 4, 16 } };
    for (const bool two : { false, true })
        for (const bool ii : { false, true })
            for (const auto &s : sizes)
                v.push_back({ two, ii, s.first, s.second });
    return v;
}

INSTANTIATE_TEST_SUITE_P(Sizes, PvrtcParity, testing::ValuesIn(pvrtc_cases()));


// ---- BC1..BC5 ------------------------------------------------------------------------------------------------------

// reference Z-order resolve (the CPU code the renderer used before the GPU gather: resolve_z_order_compressed_image)
uint32_t compact_one_by_one(uint32_t x) {
    x &= 0x55555555;
    x = (x ^ (x >> 1)) & 0x33333333;
    x = (x ^ (x >> 2)) & 0x0f0f0f0f;
    x = (x ^ (x >> 4)) & 0x00ff00ff;
    x = (x ^ (x >> 8)) & 0x0000ffff;
    return x;
}

void zorder_reference(uint32_t width, uint32_t height, const uint8_t *src, uint8_t *dest, const uint32_t block_size) {
    uint32_t block_count_x = (width + 3) / 4;
    uint32_t block_count_y = (height + 3) / 4;
    uint32_t min = std::min(block_count_x, block_count_y);
    uint32_t k = std::bit_width(min) - 1;
    uint32_t block_count = block_count_x * block_count_y;
    for (uint32_t i = 0; i < block_count; i++) {
        uint32_t x = compact_one_by_one(i >> 1) & (min - 1);
        uint32_t y = compact_one_by_one(i) & (min - 1);
        uint32_t upper_bits = (i >> (2 * k)) << k;
        if (block_count_x >= block_count_y)
            x |= upper_bits;
        else
            y |= upper_bits;
        std::memcpy(dest + (y * block_count_x + x) * block_size, src + i * block_size, block_size);
    }
}

struct BcPush {
    uint32_t src_word, dst_word, blocks_x, blocks_y, grid_y, fmt, swizzled, block_words, groups_x;
};

struct BcCase {
    uint32_t fmt; // 0 = gather only (BC1 sized blocks), 1..7 decode, 8 = gather of 16 byte blocks
    bool swizzled;
    uint32_t w, h;
};

class BcParity : public testing::TestWithParam<BcCase> {};

TEST_P(BcParity, MatchesCpu) {
    Gpu &g = gpu();
    if (!g.ok)
        GTEST_SKIP() << g.why;
    const BcCase c = GetParam();
    const uint32_t fmt_id = c.fmt == 8 ? 0 : c.fmt; // 0 gathers
    const bool small_block = c.fmt == 0 || c.fmt == 1 || c.fmt == 4 || c.fmt == 5;
    const uint32_t block_bytes = small_block ? 8 : 16;
    const uint32_t bx = c.w / 4, by = c.h / 4;
    // only the first half of the block rows when there are several (partial upload)
    const uint32_t rows = by > 1 ? by / 2 : by;
    std::mt19937 rng(77u + c.fmt * 13u + c.w * 7u + c.h);
    std::vector<uint8_t> blocks(static_cast<size_t>(bx) * by * block_bytes);
    for (uint8_t &b : blocks)
        b = static_cast<uint8_t>(rng());

    // CPU: Z-order resolve then (decode)
    std::vector<uint8_t> linear(blocks.size());
    if (c.swizzled)
        zorder_reference(c.w, c.h, blocks.data(), linear.data(), block_bytes);
    else
        linear = blocks;
    const uint32_t element = (c.fmt >= 1 && c.fmt <= 3) ? 4 : (c.fmt >= 4 && c.fmt <= 5) ? 1 : 2;
    std::vector<uint8_t> expect;
    if (fmt_id == 0) {
        expect.assign(linear.begin(), linear.begin() + static_cast<size_t>(bx) * rows * block_bytes);
    } else {
        std::vector<uint8_t> full(static_cast<size_t>(c.w) * c.h * element + 16);
        renderer::texture::decompress_bc_image(c.w, c.h, linear.data(), reinterpret_cast<uint32_t *>(full.data()), static_cast<uint8_t>(fmt_id));
        expect.assign(full.begin(), full.begin() + static_cast<size_t>(c.w) * rows * 4 * element);
    }

    const uint32_t src_words = static_cast<uint32_t>(blocks.size() / 4);
    const uint32_t out_words = static_cast<uint32_t>((expect.size() + 3) / 4);
    std::vector<uint32_t> words(src_words + out_words + 16, 0xDEADBEEFu);
    std::memcpy(words.data(), blocks.data(), blocks.size());
    const uint32_t invocations = bx * rows;
    const uint32_t groups = (invocations + 63) / 64;
    const BcPush push{ 0, src_words, bx, rows, by, fmt_id, c.swizzled ? 1u : 0u, block_bytes / 4, groups * 64 };
    const std::vector<uint32_t> initial = words;
    ASSERT_TRUE(g.run(tex_decode_bc_spv, sizeof(tex_decode_bc_spv), &push, sizeof(push), words, groups, 1));
    check_bounds(g, tex_decode_bc_spv_bounds, sizeof(tex_decode_bc_spv_bounds), &push, sizeof(push), initial, { 0, src_words, 0, 0, src_words, src_words + out_words }, groups, 1,
        words, "bc");
    const uint8_t *got = reinterpret_cast<const uint8_t *>(words.data() + src_words);
    size_t diff = 0, first = 0;
    for (size_t i = 0; i < expect.size(); i++) {
        if (got[i] != expect[i]) {
            if (!diff)
                first = i;
            diff++;
        }
    }
    EXPECT_EQ(diff, 0u) << "fmt " << c.fmt << (c.swizzled ? " swizzled " : " linear ") << c.w << "x" << c.h << " first " << first;
    // the guard words after the output stay untouched
    for (uint32_t i = 0; i < 16 - (out_words * 4 - expect.size()) / 4 && i < 16; i++)
        EXPECT_EQ(words[src_words + out_words + i], 0xDEADBEEFu);
}

std::vector<BcCase> bc_cases() {
    std::vector<BcCase> v;
    const std::pair<uint32_t, uint32_t> sizes[] = { { 4, 4 }, { 8, 4 }, { 4, 16 }, { 16, 16 }, { 64, 32 }, { 32, 128 }, { 128, 128 } };
    for (uint32_t fmt = 0; fmt <= 8; fmt++)
        for (const bool sw : { false, true })
            for (const auto &s : sizes)
                v.push_back({ fmt, sw, s.first, s.second });
    return v;
}

INSTANTIATE_TEST_SUITE_P(Formats, BcParity, testing::ValuesIn(bc_cases()));

// ---- swizzle / tiled / palette / RGB8 / A1R5G5B5 ---------------------------------------------------------------------

// CPU references: the converters of renderer/src/texture/format.cpp and palette.cpp that the GPU gather replaced
void swizzled_reference(uint8_t *dest, const uint8_t *src, uint16_t width, uint16_t height, uint8_t bits_per_pixel) {
    const uint8_t bytes_per_pixel = (bits_per_pixel + 7) >> 3;
    const uint32_t min = std::min<uint32_t>(width, height);
    const uint32_t k = std::bit_width(min) - 1;
    for (uint32_t i = 0; i < width * static_cast<uint32_t>(height); i++) {
        uint32_t x = compact_one_by_one(i >> 1) & (min - 1);
        uint32_t y = compact_one_by_one(i) & (min - 1);
        const uint32_t upper_bits = (i >> (2 * k)) << k;
        if (width >= height)
            x |= upper_bits;
        else
            y |= upper_bits;
        std::memcpy(dest + (y * width + x) * bytes_per_pixel, src + i * bytes_per_pixel, bytes_per_pixel);
    }
}

void tiled_reference(uint8_t *dest, const uint8_t *src, uint16_t width, uint16_t height, uint8_t bits_per_pixel) {
    const uint32_t bpp = bits_per_pixel >> 3;
    const uint32_t width_in_tiles = (width + 31) >> 5;
    for (uint16_t y = 0; y < height; y++) {
        for (uint16_t x = 0; x < width; x++) {
            const uint32_t texel_offset_in_tile = (x & 0b11111) | ((y & 0b11111) << 5);
            const uint32_t tile_address = (x >> 5) + width_in_tiles * (y >> 5);
            const uint32_t offset = ((tile_address << 10) | (texel_offset_in_tile)) * bpp;
            std::memcpy(dest + ((y * width) + x) * bpp, src + offset, bpp);
        }
    }
}

struct GatherPush {
    uint32_t src_word, dst_word, pal_word, width, height, out_rows, esz, layout_id, op, src_words, groups_x;
};

struct GatherCase {
    uint32_t op;     // 0 copy, 1 P8, 2 P4, 3 RGB8, 4 A1R5G5B5
    uint32_t esz;    // guest texel bytes (op 0)
    uint32_t layout; // 0 linear, 1 swizzled, 2 tiled
    uint32_t w, h;
};

class GatherParity : public testing::TestWithParam<GatherCase> {};

TEST_P(GatherParity, MatchesCpu) {
    Gpu &g = gpu();
    if (!g.ok)
        GTEST_SKIP() << g.why;
    const GatherCase c = GetParam();
    const uint32_t texel = c.op == 0 ? c.esz : (c.op == 1 ? 1 : (c.op == 3 ? 3 : (c.op == 4 ? 2 : 0)));
    const uint32_t raw_bytes = c.op == 2 ? c.w * c.h / 2 : c.w * c.h * texel;
    std::mt19937 rng(991u + c.op * 17u + c.esz * 5u + c.layout * 3u + c.w + c.h);
    std::vector<uint8_t> raw(raw_bytes);
    for (uint8_t &b : raw)
        b = static_cast<uint8_t>(rng());
    std::vector<uint32_t> palette(256);
    for (uint32_t &p : palette)
        p = rng();

    auto relayout = [&](const std::vector<uint8_t> &in, uint32_t bits) {
        std::vector<uint8_t> out(in.size());
        if (c.layout == 1)
            swizzled_reference(out.data(), in.data(), c.w, c.h, static_cast<uint8_t>(bits));
        else if (c.layout == 2)
            tiled_reference(out.data(), in.data(), c.w, c.h, static_cast<uint8_t>(bits));
        else
            out = in;
        return out;
    };

    std::vector<uint8_t> expect;
    if (c.op == 0) {
        expect = relayout(raw, c.esz * 8);
    } else if (c.op == 1 || c.op == 2) {
        // palette_texture_to_rgba_8 / _4 on the raw (row major) data, then the layout change of the 32 bit texels
        std::vector<uint8_t> expanded(static_cast<size_t>(c.w) * c.h * 4);
        uint32_t *dst = reinterpret_cast<uint32_t *>(expanded.data());
        for (uint32_t y = 0; y < c.h; y++) {
            for (uint32_t x = 0; x < c.w; x++) {
                if (c.op == 1) {
                    dst[y * c.w + x] = palette[raw[y * c.w + x]];
                } else if ((x & 1) == 0) {
                    const uint8_t lohi = raw[y * (c.w / 2) + x / 2];
                    dst[y * c.w + x] = palette[lohi & 0xf];
                    dst[y * c.w + x + 1] = palette[lohi >> 4];
                }
            }
        }
        expect = relayout(expanded, 32);
    } else if (c.op == 3) {
        const std::vector<uint8_t> lin = relayout(raw, 24);
        expect.resize(static_cast<size_t>(c.w) * c.h * 4);
        for (size_t i = 0; i < static_cast<size_t>(c.w) * c.h; i++) {
            expect[i * 4] = lin[i * 3];
            expect[i * 4 + 1] = lin[i * 3 + 1];
            expect[i * 4 + 2] = lin[i * 3 + 2];
            expect[i * 4 + 3] = 255;
        }
    } else {
        const std::vector<uint8_t> lin = relayout(raw, 16);
        expect.resize(lin.size());
        for (size_t i = 0; i < lin.size() / 2; i++) {
            const uint16_t v = static_cast<uint16_t>(lin[i * 2] | (lin[i * 2 + 1] << 8));
            const uint16_t r = static_cast<uint16_t>((v >> 1) | (v << 15));
            expect[i * 2] = static_cast<uint8_t>(r);
            expect[i * 2 + 1] = static_cast<uint8_t>(r >> 8);
        }
    }
    // only the first rows are uploaded
    const uint32_t out_rows = c.h > 8 ? c.h - 3 : c.h;
    const uint32_t out_texel = static_cast<uint32_t>(expect.size() / (c.w * c.h));
    expect.resize(static_cast<size_t>(c.w) * out_rows * out_texel);

    const uint32_t raw_words = (raw_bytes + 3) / 4;
    const uint32_t pal_words = 256;
    const uint32_t out_words = static_cast<uint32_t>((expect.size() + 3) / 4);
    std::vector<uint32_t> words(raw_words + pal_words + out_words + 8, 0xDEADBEEFu);
    std::memset(words.data(), 0, raw_words * 4);
    std::memcpy(words.data(), raw.data(), raw.size());
    std::memcpy(words.data() + raw_words, palette.data(), 1024);
    const uint32_t groups = (out_words + 63) / 64;
    const GatherPush push{ 0, raw_words + pal_words, raw_words, c.w, c.h, out_rows, c.esz ? c.esz : texel, c.layout, c.op, raw_words, groups * 64 };
    const std::vector<uint32_t> initial = words;
    ASSERT_TRUE(g.run(tex_decode_gather_spv, sizeof(tex_decode_gather_spv), &push, sizeof(push), words, groups, 1));
    check_bounds(g, tex_decode_gather_spv_bounds, sizeof(tex_decode_gather_spv_bounds), &push, sizeof(push), initial,
        { 0, raw_words, raw_words, raw_words + pal_words, raw_words + pal_words, raw_words + pal_words + out_words }, groups, 1, words, "gather");
    const uint8_t *got = reinterpret_cast<const uint8_t *>(words.data() + raw_words + pal_words);
    size_t diff = 0, first = 0;
    for (size_t i = 0; i < expect.size(); i++) {
        if (got[i] != expect[i]) {
            if (!diff)
                first = i;
            diff++;
        }
    }
    EXPECT_EQ(diff, 0u) << "op " << c.op << " esz " << c.esz << " layout " << c.layout << " " << c.w << "x" << c.h << " first " << first;
    EXPECT_EQ(words[raw_words + pal_words + out_words], 0xDEADBEEFu);
}

std::vector<GatherCase> gather_cases() {
    std::vector<GatherCase> v;
    const std::pair<uint32_t, uint32_t> pow2[] = { { 8, 8 }, { 16, 8 }, { 8, 32 }, { 64, 64 }, { 32, 128 }, { 128, 32 }, { 256, 256 } };
    const std::pair<uint32_t, uint32_t> tiled[] = { { 32, 32 }, { 64, 32 }, { 32, 96 }, { 96, 64 }, { 128, 128 } };
    for (uint32_t layout = 0; layout <= 2; layout++) {
        const auto *list = layout == 2 ? tiled : pow2;
        const size_t count = layout == 2 ? std::size(tiled) : std::size(pow2);
        for (size_t i = 0; i < count; i++) {
            const uint32_t w = list[i].first, h = list[i].second;
            for (const uint32_t esz : { 1u, 2u, 4u, 8u, 16u })
                v.push_back({ 0, esz, layout, w, h });
            for (const uint32_t op : { 1u, 2u, 3u, 4u })
                v.push_back({ op, 0, layout, w, h });
        }
    }
    return v;
}

INSTANTIATE_TEST_SUITE_P(Layouts, GatherParity, testing::ValuesIn(gather_cases()));

// Timing of the biggest decodes seen in the captures (printed, for judging the GPU cost; no limit asserted)
TEST(TexDecodeSpeed, BigPvrtc) {
    Gpu &g = gpu();
    if (!g.ok)
        GTEST_SKIP() << g.why;
    for (const bool two : { true, false }) {
        const uint32_t size = 2048;
        std::vector<uint8_t> data(static_cast<size_t>(size) * size / (two ? 4 : 2));
        std::mt19937 rng(5);
        for (uint8_t &b : data)
            b = static_cast<uint8_t>(rng());
        // a tiny decode first: pipeline creation (the shader compile) costs the same for both
        std::vector<uint8_t> tiny(64, 0x5a);
        const auto tt0 = std::chrono::steady_clock::now();
        pvrtc_gpu(g, tiny, two, true, 8, 8);
        const double tiny_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tt0).count();
        const auto t0 = std::chrono::steady_clock::now();
        const std::vector<uint8_t> out = pvrtc_gpu(g, data, two, true, size, size);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("PVRTC %s 2048x2048: %.1f ms, a tiny decode %.1f ms (pipeline creation)\n", two ? "2bpp" : "4bpp", ms, tiny_ms);
        EXPECT_EQ(out.size(), static_cast<size_t>(size) * size * 4);
    }
}

// ---- the decodes of the capture library ------------------------------------------------------------------------------
// data/tex_decode_recorded_calls.txt holds the dispatch parameters (pipeline, staging buffer size, output offset / size, push constants) of the
// decodes the renderer issued for the captures of the library (DOA5, Killzone, ...), with the extreme positions in the staging buffer. Every one
// runs with the bounds checked shaders on a buffer of exactly the staging size: no access may leave the staged regions.
TEST(TexDecodeRecorded, NoAccessLeavesTheStagedRegions) {
    Gpu &g = gpu();
    if (!g.ok)
        GTEST_SKIP() << g.why;
    std::ifstream in(TEX_DECODE_CALLS);
    ASSERT_TRUE(in.good()) << TEX_DECODE_CALLS;
    std::vector<uint32_t> noise;
    uint32_t state = 0x9e3779b9u;
    size_t count = 0;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        uint64_t v[13];
        for (uint64_t &x : v)
            ls >> x;
        if (!ls)
            continue;
        const uint32_t pipe = static_cast<uint32_t>(v[0]);
        const uint64_t staging = v[1];
        const uint32_t out_bytes = static_cast<uint32_t>(v[3]);
        uint32_t p[11] = {};
        for (int i = 0; i < 9; i++)
            p[i] = static_cast<uint32_t>(v[4 + i]);
        const uint32_t out_words = (out_bytes + 3) / 4;
        Regions r{};
        uint32_t invocations = 0;
        const uint32_t *spv = nullptr, *spv_b = nullptr;
        size_t spv_size = 0, spv_b_size = 0;
        uint32_t push_bytes = 0;
        if (pipe == 0) {
            // src, dst, stored, bpp, ii, true_w, true_h, out_w, out_h, groups_x
            r = { p[0], p[0] + p[2], 0, 0, p[1], p[1] + out_words };
            invocations = (p[5] / (p[3] == 2 ? 8 : 4)) * (p[6] / 4);
            spv = tex_decode_pvrtc_spv, spv_size = sizeof(tex_decode_pvrtc_spv), spv_b = tex_decode_pvrtc_spv_bounds, spv_b_size = sizeof(tex_decode_pvrtc_spv_bounds);
            push_bytes = 40;
        } else if (pipe == 1) {
            // src, dst, blocks_x, blocks_y, grid_y, fmt, swizzled, block_words, groups_x
            r = { p[0], p[0] + p[2] * p[4] * p[7], 0, 0, p[1], p[1] + out_words };
            invocations = p[2] * p[3];
            spv = tex_decode_bc_spv, spv_size = sizeof(tex_decode_bc_spv), spv_b = tex_decode_bc_spv_bounds, spv_b_size = sizeof(tex_decode_bc_spv_bounds);
            push_bytes = 36;
        } else {
            // src, dst, pal, width, height, out_rows, esz, layout, op, groups_x
            const uint64_t texels = static_cast<uint64_t>(p[3]) * p[4];
            const uint64_t raw_bytes = p[8] == 2 ? texels / 2 : (p[8] == 1 ? texels : (p[8] == 3 ? texels * 3 : (p[8] == 4 ? texels * 2 : texels * p[6])));
            p[9] = static_cast<uint32_t>((raw_bytes + 3) / 4);
            r = { p[0], p[0] + p[9], p[2], p[2] + (p[8] == 2 ? 16u : 256u), p[1], p[1] + out_words };
            invocations = out_words;
            spv = tex_decode_gather_spv, spv_size = sizeof(tex_decode_gather_spv), spv_b = tex_decode_gather_spv_bounds, spv_b_size = sizeof(tex_decode_gather_spv_bounds);
            push_bytes = 44;
        }
        (void)spv;
        (void)spv_size;
        const uint32_t groups = std::max(1u, (invocations + 63) / 64);
        const uint32_t groups_x = std::min(groups, 65535u);
        const uint32_t groups_y = (groups + groups_x - 1) / groups_x;
        if (pipe == 1)
            p[8] = groups_x * 64;
        else if (pipe == 0)
            p[9] = groups_x * 64;
        else
            p[10] = groups_x * 64;
        const size_t words = static_cast<size_t>(staging / 4);
        if (noise.size() < words) {
            const size_t old = noise.size();
            noise.resize(words);
            for (size_t i = old; i < words; i++) {
                state = state * 1664525u + 1013904223u;
                noise[i] = state;
            }
        }
        std::vector<uint32_t> initial(noise.begin(), noise.begin() + words);
        // the buffer ends exactly where the staging buffer does
        std::vector<uint32_t> after = initial;
        ASSERT_TRUE(g.run(spv, spv_size, p, push_bytes, after, groups_x, groups_y));
        check_bounds(g, spv_b, spv_b_size, p, push_bytes, initial, r, groups_x, groups_y, after, "recorded call " + std::to_string(count) + ": " + line);
        count++;
    }
    EXPECT_GT(count, 100u);
}

// ---- layouts that do not fit their dimensions -------------------------------------------------------------------------
// A Z-order texture that is not a power of two makes the Z-order index leave the texture. The CPU converter scattered such a texture
// (its output had holes), the GPU gathers: the result of these textures is unspecified, but no access may leave the staged data.
TEST(TexDecodeRobust, SwizzledGatherOfNonPowerOfTwoStaysInside) {
    Gpu &g = gpu();
    if (!g.ok)
        GTEST_SKIP() << g.why;
    const std::pair<uint32_t, uint32_t> sizes[] = { { 96, 96 }, { 24, 40 }, { 100, 36 }, { 3, 5 }, { 1, 7 }, { 80, 8 } };
    for (const auto &sz : sizes) {
        for (const uint32_t op : { 0u, 1u, 2u, 3u, 4u }) {
            const uint32_t w = sz.first, h = sz.second, esz = op == 0 ? 4 : 0;
            const uint32_t texel = op == 0 ? esz : (op == 1 ? 1 : (op == 3 ? 3 : (op == 4 ? 2 : 0)));
            const uint32_t raw_bytes = op == 2 ? (w * h + 1) / 2 : w * h * texel;
            const uint32_t raw_words = (raw_bytes + 3) / 4;
            const uint32_t out_texel = op == 0 ? esz : (op == 4 ? 2 : 4);
            const uint32_t out_words = (w * h * out_texel + 3) / 4;
            std::vector<uint32_t> words(raw_words + 256 + out_words + 4, 0x5a5a5a5au);
            const uint32_t groups = (out_words + 63) / 64;
            const GatherPush push{ 0, raw_words + 256, raw_words, w, h, h, op == 0 ? esz : texel, 1, op, raw_words, groups * 64 };
            std::vector<uint32_t> after = words;
            ASSERT_TRUE(g.run(tex_decode_gather_spv, sizeof(tex_decode_gather_spv), &push, sizeof(push), after, groups, 1));
            check_bounds(g, tex_decode_gather_spv_bounds, sizeof(tex_decode_gather_spv_bounds), &push, sizeof(push), words,
                { 0, raw_words, raw_words, raw_words + 256, raw_words + 256, raw_words + 256 + out_words }, groups, 1, after,
                "gather op " + std::to_string(op) + " " + std::to_string(w) + "x" + std::to_string(h));
        }
    }
}

TEST(TexDecodeRobust, SwizzledBcGridOfNonPowerOfTwoStaysInside) {
    Gpu &g = gpu();
    if (!g.ok)
        GTEST_SKIP() << g.why;
    const std::pair<uint32_t, uint32_t> grids[] = { { 6, 6 }, { 3, 5 }, { 12, 4 }, { 1, 3 } };
    for (const auto &grid : grids) {
        for (const uint32_t fmt : { 0u, 1u, 3u, 4u, 6u }) {
            const uint32_t bw = (fmt == 0 || fmt == 1 || fmt == 4) ? 2 : 4;
            const uint32_t src_words = grid.first * grid.second * bw;
            const uint32_t out_words = fmt == 0 ? src_words : grid.first * grid.second * 16 * (fmt <= 3 ? 4 : (fmt <= 5 ? 1 : 2)) / 4;
            std::vector<uint32_t> words(src_words + out_words + 4, 0x7e7e7e7eu);
            const uint32_t groups = (grid.first * grid.second + 63) / 64;
            const BcPush push{ 0, src_words, grid.first, grid.second, grid.second, fmt, 1, bw, groups * 64 };
            std::vector<uint32_t> after = words;
            ASSERT_TRUE(g.run(tex_decode_bc_spv, sizeof(tex_decode_bc_spv), &push, sizeof(push), after, groups, 1));
            check_bounds(g, tex_decode_bc_spv_bounds, sizeof(tex_decode_bc_spv_bounds), &push, sizeof(push), words, { 0, src_words, 0, 0, src_words, src_words + out_words }, groups, 1,
                after, "bc fmt " + std::to_string(fmt) + " grid " + std::to_string(grid.first) + "x" + std::to_string(grid.second));
        }
    }
}

} // namespace
