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

#include <renderer/pvrt-dec.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

#include "tex_decode_shaders.inc"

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

        VkShaderModuleCreateInfo smi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
        smi.codeSize = spv_bytes;
        smi.pCode = spv;
        VkShaderModule module;
        vkCreateShaderModule(device, &smi, nullptr, &module);
        VkDescriptorSetLayoutBinding binding{ 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo dsli{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        dsli.bindingCount = 1;
        dsli.pBindings = &binding;
        VkDescriptorSetLayout set_layout;
        vkCreateDescriptorSetLayout(device, &dsli, nullptr, &set_layout);
        VkPushConstantRange range{ VK_SHADER_STAGE_COMPUTE_BIT, 0, push_bytes };
        VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pli.setLayoutCount = 1;
        pli.pSetLayouts = &set_layout;
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges = &range;
        VkPipelineLayout layout;
        vkCreatePipelineLayout(device, &pli, nullptr, &layout);
        VkComputePipelineCreateInfo cpi{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        cpi.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr };
        cpi.layout = layout;
        VkPipeline pipeline;
        vkCreateComputePipelines(device, nullptr, 1, &cpi, nullptr, &pipeline);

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
        vkDestroyPipeline(device, pipeline, nullptr);
        vkDestroyPipelineLayout(device, layout, nullptr);
        vkDestroyDescriptorSetLayout(device, set_layout, nullptr);
        vkDestroyShaderModule(device, module, nullptr);
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, memory, nullptr);
        return true;
    }
};

Gpu &gpu() {
    static Gpu g;
    return g;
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
    EXPECT_TRUE(g.run(tex_decode_pvrtc_spv, sizeof(tex_decode_pvrtc_spv), &push, sizeof(push), words, groups_x, groups_y));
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

} // namespace
