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

#include <renderer/vulkan/native_buffer.h>

#include <renderer/vulkan/native_buffer_memory.h>
#include <renderer/vulkan/state.h>
#include <renderer/vulkan/zero_copy_selftest_spv.h>

#include <mem/functions.h>
#include <mem/util.h>
#include <util/log.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>

#ifdef __ANDROID__
#include <android/hardware_buffer.h>
#include <dlfcn.h>
#include <sched.h>
#include <unistd.h>
#endif

namespace renderer::vulkan::native_buffer {

const char *to_string(ImportResult r) {
    switch (r) {
    case ImportResult::Ok: return "ok";
    case ImportResult::Unavailable: return "unavailable";
    case ImportResult::Allocate: return "allocate";
    case ImportResult::Lock: return "lock";
    case ImportResult::Atomics: return "atomics";
    case ImportResult::NoCoherentType: return "no-coherent-type";
    case ImportResult::NativeHandle: return "native-handle";
    case ImportResult::Vulkan: return "vulkan";
    }
    return "?";
}

#ifdef __ANDROID__

namespace {

// minimal native_handle_t layout (cutils), for the opaque-fd import of drivers without the AHardwareBuffer import extension
struct NativeHandle {
    int version;
    int numFds;
    int numInts;
    int data[1]; // numFds + numInts ints follow; only data[0] (the first fd) is read
};

struct Api {
    decltype(AHardwareBuffer_allocate) *allocate = nullptr;
    decltype(AHardwareBuffer_lock) *lock = nullptr;
    decltype(AHardwareBuffer_unlock) *unlock = nullptr;
    decltype(AHardwareBuffer_release) *release = nullptr;
    const NativeHandle *(*get_native_handle)(const AHardwareBuffer *) = nullptr;
    bool loaded = false;
};

Api &api() {
    static Api a = [] {
        Api r;
        void *libandroid = dlopen("libandroid.so", RTLD_LAZY);
        if (libandroid == nullptr)
            return r;
        r.allocate = reinterpret_cast<decltype(r.allocate)>(dlsym(libandroid, "AHardwareBuffer_allocate"));
        r.lock = reinterpret_cast<decltype(r.lock)>(dlsym(libandroid, "AHardwareBuffer_lock"));
        r.unlock = reinterpret_cast<decltype(r.unlock)>(dlsym(libandroid, "AHardwareBuffer_unlock"));
        r.release = reinterpret_cast<decltype(r.release)>(dlsym(libandroid, "AHardwareBuffer_release"));
        r.get_native_handle = reinterpret_cast<decltype(r.get_native_handle)>(dlsym(libandroid, "AHardwareBuffer_getNativeHandle"));
        r.loaded = r.allocate && r.lock && r.unlock && r.release;
        return r;
    }();
    return a;
}

} // namespace

bool load_api() {
    return api().loaded;
}

void release_hardware_buffer(void *hardware_buffer) {
    if (hardware_buffer == nullptr || !api().loaded)
        return;
    AHardwareBuffer *buffer = static_cast<AHardwareBuffer *>(hardware_buffer);
    api().unlock(buffer, nullptr);
    api().release(buffer);
}

void release(VKState &state, Import &imp) {
    if (imp.buffer)
        state.device.destroyBuffer(imp.buffer);
    if (imp.memory)
        state.device.freeMemory(imp.memory);
    release_hardware_buffer(imp.hardware_buffer);
    imp = Import{};
}

ImportResult import(VKState &state, uint64_t bytes, vk::BufferUsageFlags usage, bool check_atomics, Import &out, std::string &detail) {
    out = Import{};
    if (!api().loaded || bytes == 0 || bytes > UINT32_MAX || (!state.support_android_buffer_import && !state.support_unix_fd_import)) {
        detail = "no AHardwareBuffer import on this device";
        return ImportResult::Unavailable;
    }
    const Api &a = api();
    const AHardwareBuffer_Desc desc{
        .width = static_cast<uint32_t>(bytes),
        .height = 1,
        .layers = 1,
        .format = AHARDWAREBUFFER_FORMAT_BLOB,
        .usage = AHARDWAREBUFFER_USAGE_GPU_DATA_BUFFER | AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
    };
    AHardwareBuffer *buffer = nullptr;
    int err = a.allocate(&desc, &buffer);
    if (err != 0 || buffer == nullptr) {
        detail = fmt::format("AHardwareBuffer_allocate({} bytes) error {}", bytes, err);
        return ImportResult::Allocate;
    }
    void *cpu = nullptr;
    err = a.lock(buffer, AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, nullptr, &cpu);
    if (err != 0 || cpu == nullptr) {
        detail = fmt::format("AHardwareBuffer_lock error {}", err);
        a.release(buffer);
        return ImportResult::Lock;
    }
    out.hardware_buffer = buffer;
    out.cpu = static_cast<uint8_t *>(cpu);
    out.bytes = bytes;
    const auto fail = [&](ImportResult r, std::string why) {
        detail = std::move(why);
        release(state, out);
        return r;
    };
    if (check_atomics && !test_arm64_atomics_on(cpu))
        return fail(ImportResult::Atomics, "ARM64 atomics fault on the AHardwareBuffer mapping");

    try {
        // every guest write goes straight through the CPU pointer and the GPU must see it without a flush: host-coherent types only
        // (Mali-G52 27.0.0 reports none for AHardwareBuffer imports)
        if (state.support_android_buffer_import) {
            const vk::AndroidHardwareBufferPropertiesANDROID props = state.device.getAndroidHardwareBufferPropertiesANDROID(*buffer);
            out.memory_type = props.memoryTypeBits ? native_buffer_memory_type(state.physical_device_memory, props.memoryTypeBits) : -1;
            if (out.memory_type < 0)
                return fail(ImportResult::NoCoherentType, fmt::format("AHardwareBuffer import types 0x{:X} have no host-coherent type", props.memoryTypeBits));
            vk::StructureChain<vk::MemoryAllocateInfo, vk::ImportAndroidHardwareBufferInfoANDROID, vk::MemoryAllocateFlagsInfo> alloc_info{
                vk::MemoryAllocateInfo{ .allocationSize = props.allocationSize, .memoryTypeIndex = static_cast<uint32_t>(out.memory_type) },
                vk::ImportAndroidHardwareBufferInfoANDROID{ .buffer = buffer },
                vk::MemoryAllocateFlagsInfo{ .flags = vk::MemoryAllocateFlagBits::eDeviceAddress }
            };
            out.memory = state.device.allocateMemory(alloc_info.get());
        } else {
            const NativeHandle *handle = a.get_native_handle ? a.get_native_handle(buffer) : nullptr;
            if (handle == nullptr || handle->numFds == 0 || handle->data[0] == -1)
                return fail(ImportResult::NativeHandle, "AHardwareBuffer has no native handle fd");
            const vk::MemoryFdPropertiesKHR fd_props = state.device.getMemoryFdPropertiesKHR(vk::ExternalMemoryHandleTypeFlagBits::eOpaqueFd, handle->data[0]);
            out.memory_type = fd_props.memoryTypeBits ? native_buffer_memory_type(state.physical_device_memory, fd_props.memoryTypeBits) : -1;
            if (out.memory_type < 0)
                return fail(ImportResult::NoCoherentType, fmt::format("dma-buf fd import types 0x{:X} have no host-coherent type", fd_props.memoryTypeBits));
            // a successful import owns the fd it is given: hand it a duplicate, the hardware buffer keeps (and releases) its own
            const int fd = dup(handle->data[0]);
            if (fd < 0)
                return fail(ImportResult::NativeHandle, "dup of the dma-buf fd failed");
            vk::StructureChain<vk::MemoryAllocateInfo, vk::ImportMemoryFdInfoKHR, vk::MemoryAllocateFlagsInfo> alloc_info{
                vk::MemoryAllocateInfo{ .allocationSize = bytes, .memoryTypeIndex = static_cast<uint32_t>(out.memory_type) },
                vk::ImportMemoryFdInfoKHR{ .handleType = vk::ExternalMemoryHandleTypeFlagBits::eOpaqueFd, .fd = fd },
                vk::MemoryAllocateFlagsInfo{ .flags = vk::MemoryAllocateFlagBits::eDeviceAddress }
            };
            try {
                out.memory = state.device.allocateMemory(alloc_info.get());
            } catch (...) {
                close(fd);
                throw;
            }
        }

        const vk::StructureChain<vk::BufferCreateInfo, vk::ExternalMemoryBufferCreateInfoKHR> buffer_info{
            vk::BufferCreateInfo{ .size = bytes, .usage = usage | vk::BufferUsageFlagBits::eShaderDeviceAddress, .sharingMode = vk::SharingMode::eExclusive },
            vk::ExternalMemoryBufferCreateInfoKHR{ .handleTypes = state.support_android_buffer_import ? vk::ExternalMemoryHandleTypeFlagBits::eAndroidHardwareBufferANDROID : vk::ExternalMemoryHandleTypeFlagBits::eOpaqueFd }
        };
        out.buffer = state.device.createBuffer(buffer_info.get());
        state.device.bindBufferMemory(out.buffer, out.memory, 0);
        out.device_address = state.device.getBufferAddress(vk::BufferDeviceAddressInfoKHR{ .buffer = out.buffer });
    } catch (const std::exception &e) {
        return fail(ImportResult::Vulkan, e.what());
    }
    return ImportResult::Ok;
}

namespace {

// Bandwidth kernels: four independent accumulators / plain stores of a non-zero pattern (no DC ZVA memset idiom, which is not
// allowed on every memory type). The result goes to a volatile sink so the reads stay.
__attribute__((noinline)) uint64_t read_words(const uint64_t *p, size_t n) {
    uint64_t a = 0, b = 0, c = 0, d = 0;
    for (size_t i = 0; i + 4 <= n; i += 4) {
        a += p[i];
        b ^= p[i + 1];
        c += p[i + 2];
        d ^= p[i + 3];
    }
    return a ^ b ^ c ^ d;
}
__attribute__((noinline)) void write_words(uint64_t *p, size_t n, uint64_t salt) {
    for (size_t i = 0; i < n; i++)
        p[i] = (i * 0x9E3779B97F4A7C15ull) ^ salt;
    asm volatile("" : : "r"(p) : "memory");
}
volatile uint64_t g_bandwidth_sink = 0;

double seconds_of(const std::chrono::steady_clock::time_point &a, const std::chrono::steady_clock::time_point &b) {
    return std::chrono::duration<double>(b - a).count();
}

// read and write ratio of `mapped` against ordinary process memory: same size, same core, interleaved, best of several passes
void measure_cpu_speed(uint8_t *mapped, size_t bytes, ZeroCopyMeasurement &m) {
    const size_t n = bytes / sizeof(uint64_t);
    std::vector<uint64_t> plain(n);
    uint64_t *ahb = reinterpret_cast<uint64_t *>(mapped);

    cpu_set_t previous;
    CPU_ZERO(&previous);
    const bool have_affinity = sched_getaffinity(0, sizeof(previous), &previous) == 0;
    const int cpu = sched_getcpu();
    if (have_affinity && cpu >= 0) {
        cpu_set_t one;
        CPU_ZERO(&one);
        CPU_SET(cpu, &one);
        sched_setaffinity(0, sizeof(one), &one);
    }
    // first touch (page faults) outside the timed passes
    write_words(plain.data(), n, 1);
    write_words(ahb, n, 1);
    double plain_read = 1e9, ahb_read = 1e9, plain_write = 1e9, ahb_write = 1e9;
    for (int pass = 0; pass < 4; pass++) {
        auto t0 = std::chrono::steady_clock::now();
        g_bandwidth_sink = g_bandwidth_sink + read_words(plain.data(), n);
        auto t1 = std::chrono::steady_clock::now();
        g_bandwidth_sink = g_bandwidth_sink + read_words(ahb, n);
        auto t2 = std::chrono::steady_clock::now();
        plain_read = std::min(plain_read, seconds_of(t0, t1));
        ahb_read = std::min(ahb_read, seconds_of(t1, t2));
        t0 = std::chrono::steady_clock::now();
        write_words(plain.data(), n, pass + 2);
        t1 = std::chrono::steady_clock::now();
        write_words(ahb, n, pass + 2);
        t2 = std::chrono::steady_clock::now();
        plain_write = std::min(plain_write, seconds_of(t0, t1));
        ahb_write = std::min(ahb_write, seconds_of(t1, t2));
    }
    if (have_affinity)
        sched_setaffinity(0, sizeof(previous), &previous);
    m.read_ratio = ahb_read > 0 ? plain_read / ahb_read : 0.0;
    m.write_ratio = ahb_write > 0 ? plain_write / ahb_write : 0.0;
}

uint32_t pattern_word(uint32_t i, uint32_t round) {
    uint32_t x = i * 0x9E3779B1u ^ (round + 1) * 0x85EBCA77u ^ 0xA5A5A5A5u;
    x ^= x >> 15;
    return x * 0x2C1B3C6Du;
}

} // namespace

ZeroCopyMeasurement run_selftest(VKState &state, double &ms, std::string &note) {
    ZeroCopyMeasurement m;
    const auto start = std::chrono::steady_clock::now();
    const auto finish = [&]() {
        ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return m;
    };
    if (!load_api()) {
        note = "libandroid has no AHardwareBuffer entry points";
        return finish();
    }
    m.ran = true;

    // 8 MiB: past the per-core caches, so the bandwidth pass sees the memory type; the first 64 KiB (fits the caches) is the coherency
    // window, a page after it the trap probe, the word after that the atomics probe
    constexpr uint64_t buffer_bytes = MiB(8);
    constexpr uint32_t window_words = 16384;
    constexpr uint32_t rounds = 6;
    const size_t host_page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    const size_t trap_offset = (window_words * sizeof(uint32_t) + host_page - 1) / host_page * host_page;

    Import imp;
    std::string detail;
    const ImportResult imported = import(state, buffer_bytes, vk::BufferUsageFlagBits::eStorageBuffer, false, imp, detail);
    if (imported != ImportResult::Ok) {
        note = fmt::format("import {}: {}", to_string(imported), detail);
        return finish();
    }
    m.imported = true;

    vk::Device device = state.device;
    vk::Buffer result_buffer;
    vk::DeviceMemory result_memory;
    vk::ShaderModule module;
    vk::PipelineLayout layout;
    vk::Pipeline pipeline;
    vk::CommandPool pool;
    vk::Fence fence;
    const auto cleanup = [&]() {
        if (fence) device.destroyFence(fence);
        if (pool) device.destroyCommandPool(pool);
        if (pipeline) device.destroyPipeline(pipeline);
        if (layout) device.destroyPipelineLayout(layout);
        if (module) device.destroyShaderModule(module);
        if (result_buffer) device.destroyBuffer(result_buffer);
        if (result_memory) device.freeMemory(result_memory);
        release(state, imp);
    };

    try {
        // host-visible result buffer the shader copies what it read into
        result_buffer = device.createBuffer(vk::BufferCreateInfo{ .size = window_words * sizeof(uint32_t),
            .usage = vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eShaderDeviceAddress, .sharingMode = vk::SharingMode::eExclusive });
        const vk::MemoryRequirements req = device.getBufferMemoryRequirements(result_buffer);
        int type = -1;
        bool coherent = false;
        for (uint32_t i = 0; i < state.physical_device_memory.memoryTypeCount; i++) {
            const auto f = state.physical_device_memory.memoryTypes[i].propertyFlags;
            if (!(req.memoryTypeBits & (1u << i)) || !(f & vk::MemoryPropertyFlagBits::eHostVisible))
                continue;
            const bool c = static_cast<bool>(f & vk::MemoryPropertyFlagBits::eHostCoherent);
            if (type < 0 || (c && !coherent)) {
                type = static_cast<int>(i);
                coherent = c;
            }
        }
        if (type < 0) {
            note = "no host-visible memory for the result buffer";
            cleanup();
            m.ran = false;
            return finish();
        }
        const vk::StructureChain<vk::MemoryAllocateInfo, vk::MemoryAllocateFlagsInfo> result_alloc{
            vk::MemoryAllocateInfo{ .allocationSize = req.size, .memoryTypeIndex = static_cast<uint32_t>(type) },
            vk::MemoryAllocateFlagsInfo{ .flags = vk::MemoryAllocateFlagBits::eDeviceAddress }
        };
        result_memory = device.allocateMemory(result_alloc.get());
        device.bindBufferMemory(result_buffer, result_memory, 0);
        const uint64_t result_address = device.getBufferAddress(vk::BufferDeviceAddressInfoKHR{ .buffer = result_buffer });
        const uint32_t *result_words = static_cast<const uint32_t *>(device.mapMemory(result_memory, 0, VK_WHOLE_SIZE));

        module = device.createShaderModule(vk::ShaderModuleCreateInfo{ .codeSize = sizeof(spv::zero_copy_comp), .pCode = spv::zero_copy_comp });
        const vk::PushConstantRange range{ .stageFlags = vk::ShaderStageFlagBits::eCompute, .offset = 0, .size = 24 };
        layout = device.createPipelineLayout(vk::PipelineLayoutCreateInfo{ .pushConstantRangeCount = 1, .pPushConstantRanges = &range });
        const vk::ComputePipelineCreateInfo pipeline_info{
            .stage = vk::PipelineShaderStageCreateInfo{ .stage = vk::ShaderStageFlagBits::eCompute, .module = module, .pName = "main" },
            .layout = layout
        };
        pipeline = device.createComputePipeline(nullptr, pipeline_info).value;
        pool = device.createCommandPool(vk::CommandPoolCreateInfo{ .flags = vk::CommandPoolCreateFlagBits::eTransient | vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
            .queueFamilyIndex = state.general_family_index });
        const vk::CommandBuffer cmd = device.allocateCommandBuffers(vk::CommandBufferAllocateInfo{ .commandPool = pool, .level = vk::CommandBufferLevel::ePrimary, .commandBufferCount = 1 })[0];
        fence = device.createFence({});

        uint32_t *window = reinterpret_cast<uint32_t *>(imp.cpu);
        volatile uint32_t prime_sink = 0;
        for (uint32_t round = 0; round < rounds; round++) {
            const uint32_t key = 0x5BD1E995u * (round + 1);
            // pull the window into the CPU caches, then dirty it: a mapping whose CPU and GPU views are not coherent shows stale words
            uint32_t prime = 0;
            for (uint32_t i = 0; i < window_words; i++)
                prime += window[i];
            prime_sink = prime_sink + prime;
            for (uint32_t i = 0; i < window_words; i++)
                window[i] = pattern_word(i, round);

            const struct {
                uint32_t mapped_lo, mapped_hi, result_lo, result_hi, count, key;
            } pc{ static_cast<uint32_t>(imp.device_address), static_cast<uint32_t>(imp.device_address >> 32), static_cast<uint32_t>(result_address),
                static_cast<uint32_t>(result_address >> 32), window_words, key };
            static_assert(sizeof(pc) == 24);
            cmd.reset();
            cmd.begin(vk::CommandBufferBeginInfo{ .flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit });
            cmd.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline);
            cmd.pushConstants(layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(pc), &pc);
            cmd.dispatch(window_words / 64, 1, 1);
            // the shader's writes -> host reads after the fence (the renderer ends its submits with the same dependency)
            const vk::MemoryBarrier to_host{ .srcAccessMask = vk::AccessFlagBits::eShaderWrite, .dstAccessMask = vk::AccessFlagBits::eHostRead };
            cmd.pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader, vk::PipelineStageFlagBits::eHost, {}, to_host, {}, {});
            cmd.end();
            state.general_queue.submit(vk::SubmitInfo{ .commandBufferCount = 1, .pCommandBuffers = &cmd }, fence);
            if (device.waitForFences(fence, VK_TRUE, 2'000'000'000ull) != vk::Result::eSuccess) {
                note = fmt::format("GPU round {} did not finish; ", round);
                device.waitIdle();
                m.rounds = 0; // nothing proven
                break;
            }
            device.resetFences(fence);
            if (!coherent)
                device.invalidateMappedMemoryRanges(vk::MappedMemoryRange{ .memory = result_memory, .offset = 0, .size = VK_WHOLE_SIZE });
            for (uint32_t i = 0; i < window_words; i++) {
                const uint32_t expected = pattern_word(i, round);
                m.cpu_to_gpu_mismatches += result_words[i] != expected ? 1u : 0u;
                m.gpu_to_cpu_mismatches += window[i] != (expected ^ key) ? 1u : 0u;
            }
            m.rounds++;
        }
        device.unmapMemory(result_memory);

        bool probed = false;
        if (trap_offset + host_page <= imp.bytes)
            probed = probe_host_page_traps(imp.cpu + trap_offset, host_page, m.read_trap, m.write_trap);
        if (!probed)
            note += "trap probe could not run; ";
        m.atomics = trap_offset + host_page + 64 <= imp.bytes && test_arm64_atomics_on(imp.cpu + trap_offset + host_page);
        measure_cpu_speed(imp.cpu, static_cast<size_t>(imp.bytes), m);
        note += fmt::format("memory type {} ({})", imp.memory_type, vk::to_string(state.physical_device_memory.memoryTypes[imp.memory_type].propertyFlags));
    } catch (const std::exception &e) {
        note += fmt::format("Vulkan error: {}", e.what());
        try {
            device.waitIdle();
        } catch (...) {
        }
    }
    cleanup();
    return finish();
}

#else // !__ANDROID__

bool load_api() {
    return false;
}
void release_hardware_buffer(void *) {}
void release(VKState &, Import &imp) {
    imp = Import{};
}
ImportResult import(VKState &, uint64_t, vk::BufferUsageFlags, bool, Import &out, std::string &detail) {
    out = Import{};
    detail = "AHardwareBuffer is Android only";
    return ImportResult::Unavailable;
}
ZeroCopyMeasurement run_selftest(VKState &, double &ms, std::string &note) {
    ms = 0;
    note = "AHardwareBuffer is Android only";
    return {};
}

#endif

} // namespace renderer::vulkan::native_buffer
