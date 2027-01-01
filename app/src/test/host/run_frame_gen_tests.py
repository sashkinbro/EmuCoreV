#!/usr/bin/env python3
"""Run the frame generation shaders (the built .spv and the pass list of frame_gen_model.h) on this PC's GPU and compare
the generated frame with the true middle frame of synthetic pictures."""
# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
from pathlib import Path
import os
import shutil
import subprocess

root = Path(__file__).resolve().parents[4]
ecv = root / "app/src/main/cpp/emucorev/ECV/ECV"
out = Path(os.environ.get("ECV_TEST_OUT", root / "app/build/frame-gen-probe"))
out.mkdir(parents=True, exist_ok=True)

# the Vulkan headers of the NDK, alone: the rest of its sysroot must not reach the host compiler
ndk = Path(os.environ.get("ANDROID_NDK_HOME", Path(os.environ["LOCALAPPDATA"]) / "Android/Sdk/ndk/28.2.13676358"))
sysroot = ndk / "toolchains/llvm/prebuilt/windows-x86_64/sysroot/usr/include"
for name in ("vulkan", "vk_video"):
    shutil.copytree(sysroot / name, out / "include" / name, dirs_exist_ok=True)

source = out / "probe.cpp"
source.write_text(r'''
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <vulkan/vulkan.h>
#include <renderer/frame_gen_model.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace renderer::frame_gen;

#define VK_FUNCTIONS(X) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceQueueFamilyProperties) \
    X(vkGetPhysicalDeviceMemoryProperties) X(vkCreateDevice) X(vkGetDeviceQueue) X(vkCreateImage) X(vkGetImageMemoryRequirements) \
    X(vkAllocateMemory) X(vkBindImageMemory) X(vkCreateImageView) X(vkCreateBuffer) X(vkGetBufferMemoryRequirements) \
    X(vkBindBufferMemory) X(vkMapMemory) X(vkCreateSampler) X(vkCreateDescriptorSetLayout) X(vkCreatePipelineLayout) \
    X(vkCreateShaderModule) X(vkCreateComputePipelines) X(vkCreateDescriptorPool) X(vkAllocateDescriptorSets) \
    X(vkUpdateDescriptorSets) X(vkResetDescriptorPool) X(vkCreateCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) \
    X(vkEndCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) \
    X(vkCmdDispatch) X(vkCmdFillBuffer) X(vkCmdCopyBufferToImage) X(vkCmdCopyImageToBuffer) X(vkQueueSubmit) X(vkQueueWaitIdle)
#define DECLARE(f) static PFN_##f f;
VK_FUNCTIONS(DECLARE)

#define CHECK(x) do { if ((x) != VK_SUCCESS) { std::printf("FAIL: %s\n", #x); std::exit(1); } } while (0)

static VkDevice device;
static VkQueue queue;
static VkPhysicalDeviceMemoryProperties memory_properties;

static VkDeviceMemory allocate(VkMemoryRequirements need, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < memory_properties.memoryTypeCount; i++)
        if ((need.memoryTypeBits >> i & 1) && (memory_properties.memoryTypes[i].propertyFlags & want) == want) {
            VkMemoryAllocateInfo info{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, need.size, i };
            VkDeviceMemory memory;
            CHECK(vkAllocateMemory(device, &info, nullptr, &memory));
            return memory;
        }
    std::exit(1);
}

struct Image {
    VkImage image{};
    VkImageView view{};
    Size size;
};

static Image make_image(Size size, bool vectors) {
    Image result;
    result.size = size;
    const VkFormat format = vectors ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM;
    VkImageCreateInfo info{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = { size.width, size.height, 1 };
    info.mipLevels = info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    CHECK(vkCreateImage(device, &info, nullptr, &result.image));
    VkMemoryRequirements need;
    vkGetImageMemoryRequirements(device, result.image, &need);
    CHECK(vkBindImageMemory(device, result.image, allocate(need, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0));
    VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    view.image = result.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    CHECK(vkCreateImageView(device, &view, nullptr, &result.view));
    return result;
}

static VkBuffer make_buffer(VkDeviceSize size, void **mapped) {
    VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    info.size = size;
    info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buffer;
    CHECK(vkCreateBuffer(device, &info, nullptr, &buffer));
    VkMemoryRequirements need;
    vkGetBufferMemoryRequirements(device, buffer, &need);
    VkDeviceMemory memory = allocate(need, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    CHECK(vkBindBufferMemory(device, buffer, memory, 0));
    CHECK(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, mapped));
    return buffer;
}

// ---- synthetic pictures ----
struct Rgba {
    uint8_t r, g, b, a;
};
using Picture = std::vector<Rgba>;
constexpr Size game{ 960, 544 };

static uint8_t noise(int x, int y, int seed) {
    const auto at = [seed](int x, int y) {
        uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return float((h >> 24) & 255);
    };
    // smooth noise, 16 pixel cells: texture a block matcher can hold on to
    const int cx = (x + 4096) / 16, cy = (y + 4096) / 16;
    const float fx = float((x + 4096) % 16) / 16, fy = float((y + 4096) % 16) / 16;
    return uint8_t((at(cx, cy) * (1 - fx) + at(cx + 1, cy) * fx) * (1 - fy) + (at(cx, cy + 1) * (1 - fx) + at(cx + 1, cy + 1) * fx) * fy);
}

static bool hud(int x, int y) {
    return x >= 20 && x < 260 && y >= 20 && y < 60;
}
// stripes like text on a panel
static Rgba hud_pixel(int x, int y) {
    const bool ink = ((x / 3) % 3 == 0) || ((y / 5) % 4 == 0);
    return ink ? Rgba{ 250, 250, 250, 255 } : Rgba{ 20, 20, 60, 255 };
}

// t: 0 previous, 0.5 middle, 1 current
static Picture square_scene(float t) {
    Picture p(game.width * game.height);
    const int sx = 300 + int(std::lround(24 * t)), sy = 200 + int(std::lround(12 * t));
    for (int y = 0; y < int(game.height); y++)
        for (int x = 0; x < int(game.width); x++) {
            const uint8_t v = noise(x, y, 1);
            Rgba c{ v, uint8_t(v / 2 + 40), uint8_t(255 - v), 255 };
            if (x >= sx && x < sx + 128 && y >= sy && y < sy + 128) {
                const uint8_t w = noise(x - sx, y - sy, 7);
                c = { uint8_t(128 + w / 2), w, 30, 255 };
            }
            if (hud(x, y))
                c = hud_pixel(x, y);
            p[y * game.width + x] = c;
        }
    return p;
}

static Picture pan_scene(float t, int seed = 1) {
    Picture p(game.width * game.height);
    const int dx = int(std::lround(32 * t)), dy = int(std::lround(8 * t));
    for (int y = 0; y < int(game.height); y++)
        for (int x = 0; x < int(game.width); x++) {
            const uint8_t v = noise(x - dx, y - dy, seed);
            p[y * game.width + x] = hud(x, y) ? hud_pixel(x, y) : Rgba{ v, v, uint8_t(255 - v), 255 };
        }
    return p;
}

// around the square of square_scene, where something moves
static float square_error(const Picture &a, const Picture &b) {
    double sum = 0;
    size_t n = 0;
    for (int y = 190; y < 350; y++)
        for (int x = 290; x < 460; x++) {
            const Rgba &p = a[y * game.width + x], &q = b[y * game.width + x];
            sum += std::abs(p.r - q.r) + std::abs(p.g - q.g) + std::abs(p.b - q.b);
            n += 3;
        }
    return float(sum / n);
}

static float error(const Picture &a, const Picture &b, bool only_hud, bool inner) {
    double sum = 0;
    size_t n = 0;
    for (int y = 0; y < int(game.height); y++)
        for (int x = 0; x < int(game.width); x++) {
            if (only_hud && !hud(x, y))
                continue;
            if (inner && (x < 48 || x >= int(game.width) - 48 || y < 48 || y >= int(game.height) - 48 || hud(x, y)))
                continue;
            const Rgba &p = a[y * game.width + x], &q = b[y * game.width + x];
            sum += std::abs(p.r - q.r) + std::abs(p.g - q.g) + std::abs(p.b - q.b);
            n += 3;
        }
    return float(sum / n);
}

int main(int argc, char **argv) {
    const std::string shaders = argv[1];
    HMODULE library = LoadLibraryA("vulkan-1.dll");
    if (!library) {
        std::puts("FAIL: no Vulkan loader");
        return 1;
    }
    const auto get = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(library, "vkGetInstanceProcAddr"));
    const auto create_instance = reinterpret_cast<PFN_vkCreateInstance>(get(nullptr, "vkCreateInstance"));
    VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo instance_info{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    instance_info.pApplicationInfo = &app;
    VkInstance instance;
    CHECK(create_instance(&instance_info, nullptr, &instance));
#define LOAD(f) f = reinterpret_cast<PFN_##f>(get(instance, #f));
    VK_FUNCTIONS(LOAD)

    uint32_t count = 8;
    VkPhysicalDevice physical[8];
    vkEnumeratePhysicalDevices(instance, &count, physical);
    if (!count) {
        std::puts("FAIL: no Vulkan device");
        return 1;
    }
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(physical[0], &properties);
    std::printf("GPU: %s\n", properties.deviceName);
    vkGetPhysicalDeviceMemoryProperties(physical[0], &memory_properties);
    uint32_t families = 16;
    VkQueueFamilyProperties family[16];
    vkGetPhysicalDeviceQueueFamilyProperties(physical[0], &families, family);
    uint32_t chosen = 0;
    while (!(family[chosen].queueFlags & VK_QUEUE_COMPUTE_BIT))
        chosen++;
    const float priority = 1;
    VkDeviceQueueCreateInfo queue_info{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, chosen, 1, &priority };
    VkDeviceCreateInfo device_info{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    CHECK(vkCreateDevice(physical[0], &device_info, nullptr, &device));
    vkGetDeviceQueue(device, chosen, 0, &queue);

    VkSamplerCreateInfo sampler_info{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sampler_info.magFilter = sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.addressModeU = sampler_info.addressModeV = sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler;
    CHECK(vkCreateSampler(device, &sampler_info, nullptr, &sampler));

    const VkDescriptorType types[7] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER };
    VkDescriptorSetLayoutBinding bindings[7];
    for (uint32_t i = 0; i < 7; i++)
        bindings[i] = { i, types[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo set_layout_info{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 7, bindings };
    VkDescriptorSetLayout set_layout;
    CHECK(vkCreateDescriptorSetLayout(device, &set_layout_info, nullptr, &set_layout));
    VkPushConstantRange range{ VK_SHADER_STAGE_COMPUTE_BIT, 0, 16 };
    VkPipelineLayoutCreateInfo layout_info{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &set_layout;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &range;
    VkPipelineLayout layout;
    CHECK(vkCreatePipelineLayout(device, &layout_info, nullptr, &layout));

    VkPipeline pipelines[shader_count];
    for (uint32_t i = 0; i < shader_count; i++) {
        FILE *file = std::fopen((shaders + "/" + shader_files[i]).c_str(), "rb");
        if (!file) {
            std::printf("FAIL: missing %s\n", shader_files[i]);
            return 1;
        }
        std::vector<uint32_t> code;
        uint32_t word;
        while (std::fread(&word, 4, 1, file) == 1)
            code.push_back(word);
        std::fclose(file);
        VkShaderModuleCreateInfo module_info{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, code.size() * 4, code.data() };
        VkShaderModule module;
        CHECK(vkCreateShaderModule(device, &module_info, nullptr, &module));
        VkComputePipelineCreateInfo info{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        info.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr };
        info.layout = layout;
        CHECK(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipelines[i]));
    }

    VkDescriptorPoolSize sizes[3] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64 }, { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 32 }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 16 } };
    VkDescriptorPoolCreateInfo pool_info{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, max_passes, 3, sizes };
    VkDescriptorPool pool;
    CHECK(vkCreateDescriptorPool(device, &pool_info, nullptr, &pool));
    VkCommandPoolCreateInfo command_pool_info{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, chosen };
    VkCommandPool command_pool;
    CHECK(vkCreateCommandPool(device, &command_pool_info, nullptr, &command_pool));
    VkCommandBufferAllocateInfo command_info{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, command_pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
    VkCommandBuffer cmd;
    CHECK(vkAllocateCommandBuffers(device, &command_info, &cmd));

    void *staging_data, *stats_data;
    const VkBuffer staging = make_buffer(game.width * game.height * 4, &staging_data);
    const VkBuffer stats = make_buffer(sizeof(Stats), &stats_data);

    const auto everything = [&] {
        VkMemoryBarrier barrier{ VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT };
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
    };
    const auto submit = [&] {
        vkEndCommandBuffer(cmd);
        VkSubmitInfo info{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        info.commandBufferCount = 1;
        info.pCommandBuffers = &cmd;
        CHECK(vkQueueSubmit(queue, 1, &info, VK_NULL_HANDLE));
        CHECK(vkQueueWaitIdle(queue));
    };
    const auto begin = [&] {
        VkCommandBufferBeginInfo info{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        CHECK(vkBeginCommandBuffer(cmd, &info));
    };
    const auto region = [](Size size) {
        VkBufferImageCopy copy{};
        copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        copy.imageExtent = { size.width, size.height, 1 };
        return copy;
    };

    int failures = 0;
    for (const Mode mode : { Mode::Performance, Mode::Quality }) {
        Image images[image_count];
        images[source_image] = make_image(game, false);
        for (int i = 1; i < image_count; i++) {
            const ImageShape shape = image_shape(picture_size(game), i);
            if (shape.size.width)
                images[i] = make_image(shape.size, shape.vectors);
        }
        begin();
        for (const Image &image : images) {
            if (!image.image)
                continue;
            VkImageMemoryBarrier barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            barrier.dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image.image;
            barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        }
        submit();

        uint32_t current = 0;
        // one frame the way the renderer does it; returns the generated picture
        const auto frame = [&](const Picture &picture, bool make_middle) {
            std::memcpy(staging_data, picture.data(), picture.size() * 4);
            vkResetDescriptorPool(device, pool, 0);
            begin();
            VkBufferImageCopy copy = region(game);
            vkCmdCopyBufferToImage(cmd, staging, images[source_image].image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
            const Stats fresh = fresh_stats();
            std::memcpy(stats_data, &fresh, sizeof(fresh));
            everything();
            const PassList list = passes(mode, picture_size(game), current, make_middle);
            for (uint32_t n = 0; n < list.count; n++) {
                const Pass &pass = list.pass[n];
                VkDescriptorSetAllocateInfo allocate_info{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &set_layout };
                VkDescriptorSet set;
                CHECK(vkAllocateDescriptorSets(device, &allocate_info, &set));
                VkDescriptorImageInfo image_infos[4];
                VkDescriptorBufferInfo buffer_info{ stats, 0, VK_WHOLE_SIZE };
                VkWriteDescriptorSet writes[5];
                uint32_t used = 0;
                const auto write = [&](uint32_t binding) {
                    writes[used] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, binding, 0, 1, types[binding], nullptr, nullptr, nullptr };
                    return &writes[used++];
                };
                for (uint32_t b = 0; b < 3; b++)
                    if (pass.read[b] >= 0) {
                        image_infos[b] = { sampler, images[pass.read[b]].view, VK_IMAGE_LAYOUT_GENERAL };
                        write(b)->pImageInfo = &image_infos[b];
                    }
                if (pass.write >= 0) {
                    image_infos[3] = { VK_NULL_HANDLE, images[pass.write].view, VK_IMAGE_LAYOUT_GENERAL };
                    write(4)->pImageInfo = &image_infos[3];
                }
                write(6)->pBufferInfo = &buffer_info;
                vkUpdateDescriptorSets(device, used, writes, 0, nullptr);
                float push[4] = { pass.flags[0], pass.flags[1], 0, 0 };
                if (pass.shader == Shader::Copy) {
                    push[0] = push[1] = 0;
                    push[2] = push[3] = 1;
                }
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines[int(pass.shader)]);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
                vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 16, push);
                const Size groups = group_count(pass.pixels);
                vkCmdDispatch(cmd, groups.width, groups.height, 1);
                everything();
            }
            VkBufferImageCopy back = region(game);
            vkCmdCopyImageToBuffer(cmd, images[middle_image].image, VK_IMAGE_LAYOUT_GENERAL, staging, 1, &back);
            submit();
            current ^= 1;
            Picture result(picture.size());
            std::memcpy(result.data(), staging_data, result.size() * 4);
            return result;
        };
        const auto scene_of = [&] {
            return classify(*static_cast<const Stats *>(stats_data));
        };
        const char *name = mode == Mode::Quality ? "quality" : "performance";
        const auto expect = [&](bool ok, const char *what) {
            if (!ok) {
                std::printf("FAIL %s: %s\n", name, what);
                failures++;
            }
        };
        const auto pair = [&](const Picture &before, const Picture &after) {
            frame(before, false);
            return frame(after, true);
        };

        for (const bool pan : { false, true }) {
            const Picture before = pan ? pan_scene(0) : square_scene(0), truth = pan ? pan_scene(.5f) : square_scene(.5f),
                          after = pan ? pan_scene(1) : square_scene(1);
            const Picture middle = pair(before, after);
            const float made = pan ? error(middle, truth, false, true) : square_error(middle, truth),
                        newest = pan ? error(after, truth, false, true) : square_error(after, truth), panel = error(middle, truth, true, false);
            std::printf("%s %s: error to the true middle frame %.2f (newest frame alone %.2f), interface %.3f, unmatched %u\n", name,
                pan ? "pan" : "square", made, newest, panel, static_cast<Stats *>(stats_data)->unmatched);
            expect(made < newest * 0.35f, "the generated frame is not close to the middle");
            expect(panel == 0.f, "the static interface changed");
            expect(scene_of() == Scene::Motion, "motion not seen as motion");
        }
        const Picture same = square_scene(0);
        expect(error(pair(same, same), same, false, false) == 0.f && scene_of() == Scene::Unchanged, "unchanged picture");
        const Picture other = pan_scene(0, 99);
        const float cut = error(pair(square_scene(0), other), other, false, false);
        std::printf("%s cut to an equally bright picture: %.2f from the new picture\n", name, cut);
        std::printf("%s cut: %u of %u blocks unmatched\n", name, static_cast<Stats *>(stats_data)->unmatched, static_cast<Stats *>(stats_data)->blocks);
        expect(cut == 0.f && scene_of() == Scene::Cut, "scene cut");

        // night scenes: little difference between any two places, but a cut is still a cut and a movement a movement
        const auto dark = [](Picture p) {
            for (Rgba &c : p)
                c = { uint8_t(c.r / 6), uint8_t(c.g / 6), uint8_t(c.b / 6), 255 };
            return p;
        };
        const Picture night = dark(other);
        const float night_cut = error(pair(dark(square_scene(0)), night), night, false, false);
        expect(night_cut == 0.f && scene_of() == Scene::Cut, "cut between two dark pictures");
        const Picture night_middle = pair(dark(pan_scene(0)), dark(pan_scene(1)));
        const float night_made = error(night_middle, dark(pan_scene(.5f)), false, true), night_newest = error(dark(pan_scene(1)), dark(pan_scene(.5f)), false, true);
        std::printf("%s night: cut %.2f, pan %.2f (newest frame alone %.2f)\n", name, night_cut, night_made, night_newest);
        expect(scene_of() == Scene::Motion && night_made < night_newest * 0.35f, "movement in a dark picture");
    }
    std::puts(failures ? "FAILED" : "PASS: frame generation shaders");
    return failures ? 1 : 0;
}
''', encoding="utf-8")

compiler = shutil.which("clang++") or str(Path.home() / "tools/llvm-mingw/bin/x86_64-w64-mingw32-clang++.exe")
if not Path(compiler).exists():
    compiler = shutil.which("g++") or "C:/msys64/ucrt64/bin/g++.exe"
exe = out / "probe.exe"
env = os.environ.copy()
env["PATH"] = str(Path(compiler).parent) + os.pathsep + env["PATH"]
subprocess.run([compiler, "-std=c++20", "-O2", "-static", "-I" + str(out / "include"), "-I" + str(ecv / "renderer/include"),
                str(source), "-o", str(exe)], check=True, env=env)
subprocess.run([str(exe), str(ecv / "shaders-builtin/vulkan")], check=True, env=env)
