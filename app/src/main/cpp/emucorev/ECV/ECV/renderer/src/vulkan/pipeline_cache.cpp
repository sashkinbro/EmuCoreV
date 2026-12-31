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

#include <renderer/fast_cores.h>
#include <renderer/vulkan/pipeline_cache.h>

#include <renderer/command_ring.h>
#include <renderer/commands.h>
#include <renderer/vulkan/functions.h>
#if ECV_LAB_PROF
#include <ecv_prof.h>
#endif

#include <cstring>
#include <renderer/vulkan/buffer_store_model.h>
#include <renderer/vulkan/pipeline_cache_file.h>
#include <renderer/vulkan/raw_copy_policy.h>
#include <renderer/vulkan/render_pass_sync.h>

#include <renderer/compile_stats.h>
#include <renderer/functions.h>
#include <renderer/priority_lend.h>
#include <renderer/program_source.h>
#include <renderer/vulkan/gxm_to_vulkan.h>
#include <renderer/vulkan/state.h>
#include <renderer/vulkan/vertex_stream.h>
#include <renderer/vulkan/types.h>

#include <gxm/functions.h>
#include <gxm/types.h>
#include <renderer/shader_cache_file.h>
#include <renderer/shaders.h>
#include <renderer/shader_variant.h>
#include <shader/declared_samplers.h>
#include <shader/fetch_add.h>
#include <shader/fetch_blend.h>
#include <shader/fetch_lift.h>
#include <shader/hint_use.h>
#include <shader/vertex_pull.h>
#include <shader/spirv_recompiler.h>

#include <pipeline_recipe_generated.h>

#include <util/fs.h>
#include <util/hash.h>
#include <util/align.h>
#include <util/log.h>
#include <util/prepared_work.h>

#include <algorithm>
#include <array>
#include <bit>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_map>

#include <thread>

#if defined(__ANDROID__) || defined(__linux__)
#include <cerrno>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#if (ECV_ORACLE || ECV_LAB_PROF) && defined(__ANDROID__)
#include <android/log.h>
#include <sys/system_properties.h>
#endif

namespace {
// Pipeline prewarm threads: nice 10 (background work), capped, so they never compete with the render and guest threads.
constexpr int prewarm_worker_nice = 10;
// ... except while no frame is shown: a loading screen is the time to get ahead of the first draws
constexpr int prewarm_loading_nice = 0;
constexpr int async_compile_nice = 5;
// pipelines drawn to another surface before a named register format is taken to mean that surface
constexpr uint32_t pair_target_evidence = 64;
// ... and before the pairs are built for a further surface as well
constexpr uint32_t further_target_evidence = 3;

uint64_t prewarm_thread_id() {
#if defined(__ANDROID__) || defined(__linux__)
    return static_cast<uint64_t>(syscall(SYS_gettid));
#else
    return 0;
#endif
}

// per-thread nice value on Linux/Android
// the cores for compiles that somebody waits for, 0: any (fast_cores.h)
uint64_t compile_cores() {
#if defined(__ANDROID__) || defined(__linux__)
    static const uint64_t mask = [] {
        std::vector<uint32_t> capacities(std::min(std::thread::hardware_concurrency(), 64u));
        for (size_t i = 0; i < capacities.size(); i++) {
            for (const char *file : { "cpu_capacity", "cpufreq/cpuinfo_max_freq" }) {
                std::ifstream in(fmt::format("/sys/devices/system/cpu/cpu{}/{}", i, file));
                if (in >> capacities[i])
                    break;
                capacities[i] = 0;
            }
        }
        return renderer::fast_core_mask(capacities);
    }();
    return mask;
#else
    return 0;
#endif
}

void set_thread_cores([[maybe_unused]] uint64_t thread_id, [[maybe_unused]] bool fast) {
#if defined(__ANDROID__) || defined(__linux__)
    const uint64_t fast_cores = compile_cores();
    if (!fast_cores || !thread_id)
        return;
    cpu_set_t cores;
    CPU_ZERO(&cores);
    for (unsigned i = 0; i < std::thread::hardware_concurrency(); i++)
        if (!fast || (i < 64 && ((fast_cores >> i) & 1)))
            CPU_SET(i, &cores);
    sched_setaffinity(static_cast<pid_t>(thread_id), sizeof(cores), &cores);
#endif
}

// Priority of a thread that compiles. Work at normal priority is waited for (or will be in a moment) and belongs on the fast cores;
// background work may run anywhere, the small cores included.
void prewarm_set_nice([[maybe_unused]] uint64_t thread_id, [[maybe_unused]] int nice) {
#if defined(__ANDROID__) || defined(__linux__)
    if (thread_id) {
        setpriority(PRIO_PROCESS, static_cast<id_t>(thread_id), nice);
        set_thread_cores(thread_id, nice <= 0);
    }
#endif
}

bool prewarm_get_nice([[maybe_unused]] uint64_t thread_id, [[maybe_unused]] int &nice) {
#if defined(__ANDROID__) || defined(__linux__)
    errno = 0;
    nice = getpriority(PRIO_PROCESS, static_cast<id_t>(thread_id));
    return errno == 0;
#else
    return false;
#endif
}

renderer::PriorityLender &priority_lender() {
    // never destroyed: worker threads may still use it while the process exits
    static auto *lender = new renderer::PriorityLender(prewarm_get_nice, prewarm_set_nice);
    return *lender;
}

// A draw that cannot be skipped waits for the background job of its pipeline: the worker gets the waiting thread's priority
// until its next job (priority inheritance; otherwise the render thread waits on a nice-10 thread that every other thread
// preempts). The worker is the one thread compiling that key, so lending it the priority is the shortest wait: compiling the
// key again on the render thread would only race the worker for the same driver work.
void prewarm_lend_priority(uint64_t worker) {
    priority_lender().lend(prewarm_thread_id(), worker);
}

// The calling thread if it is a background worker others may lend their priority to (id 0: it is not).
struct BackgroundThread {
    uint64_t id = 0;
    int nice = 0; // its own priority
    bool keep_loan = false; // a draw may be waiting for the whole job (prewarm claim), not only for the gate released now
};
thread_local BackgroundThread background_thread;

void start_background_thread(int nice) {
    background_thread = { prewarm_thread_id(), nice, false };
    prewarm_set_nice(background_thread.id, nice);
}

// Takes the gate or waits for the thread that owns it, at no lower priority than the caller's.
template <typename T>
typename renderer::CompileGate<T>::Acquired acquire_gate(renderer::CompileGate<T> &gate) {
    COMPILE_TIMER(wait_timer);
    uint64_t waiter = 0;
    const auto acquired = gate.acquire(background_thread.id, [&](uint64_t owner) {
        COMPILE_TIMER_BEGIN(wait_timer, renderer::gate_wait_event());
        if (!waiter)
            waiter = prewarm_thread_id();
        priority_lender().block(waiter, owner);
    });
    if (waiter)
        priority_lender().unblock(waiter);
    return acquired;
}

// after finish() / fail() of a gate this thread owned: nobody waits for it any more
void drop_gate_loan() {
    if (background_thread.id && !background_thread.keep_loan)
        priority_lender().restore(background_thread.id, background_thread.nice);
}
} // namespace

void renderer::vulkan::keep_this_thread_on_fast_cores() {
    set_thread_cores(prewarm_thread_id(), true);
}

#if defined(__ANDROID__) || defined(__linux__)
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <sys/stat.h>
#endif

// don't use the dispatch version, because we always hash a small amount
// with a known size
#define XXH_INLINE_ALL
#include <xxhash.h>
#if ECV_ORACLE
#include <ecv_gpu_trace.h>
#endif

#if ECV_LAB_PROF
void renderer::log_compile_stats(const char *phase) {
    CompileStats &s = compile_stats();
    std::string line;
    for (size_t i = 0; i < compile_event_count; i++) {
        const CompileStats::Counter &c = s.events[i];
        const uint32_t count = c.count.load();
        if (count)
            line += fmt::format("; {} {}x {:.1f} ms (max {:.1f})", compile_event_name(static_cast<CompileEvent>(i)) + 4, count, c.total_ns.load() / 1e6, c.max_ns.load() / 1e6);
    }
    static std::mutex mutex;
    static std::string last_line;
    const std::lock_guard<std::mutex> guard(mutex);
    if (line.empty() || line == last_line)
        return;
    last_line = line;
    LOG_WARN("compile stats: {}: {} frames, render thread blocked >8/33/100 ms in {}/{}/{}, worst {:.1f} ms{}", phase, s.frames.load(), // WARN: the lab log level hides INFO
        s.frames_over[0].load(), s.frames_over[1].load(), s.frames_over[2].load(), s.worst_frame_ns.load() / 1e6, line);
}

void renderer::log_compile_frame(const CompileStats &stats, uint64_t blocked_ns) {
    std::string line = fmt::format("compile_frame blocked={:.1f}", blocked_ns / 1e6);
    for (size_t i = 0; i < compile_event_count; i++) {
        const uint32_t count = stats.events[i].count.load() - stats.seen_count[i];
        if (count)
            line += fmt::format("; {} {}x {:.1f}", compile_event_name(static_cast<CompileEvent>(i)) + 4, count, (stats.events[i].total_ns.load() - stats.seen_ns[i]) / 1e6);
    }
#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "%s", line.c_str());
#else
    LOG_WARN("{}", line);
#endif
}
#endif

namespace renderer::vulkan {

// Cache status markers are never Vulkan objects and must not reach the driver.
const vk::Pipeline kPipelineCompiling = std::bit_cast<vk::Pipeline, uint64_t>(~0ULL);
// Remember driver refusals so later draws do not repeatedly queue the same failure.
const vk::Pipeline kPipelineFailed = std::bit_cast<vk::Pipeline, uint64_t>(~1ULL);

// Fixed-state prefix used for the pipeline cache key, not the async snapshot extent.
constexpr size_t record_pipeline_len = offsetof(GxmRecordState, vertex_streams);
static_assert(std::is_trivially_copyable_v<GxmRecordState>);

// structure containing everything needed to compile a pipeline
struct CompileRequest {
    // iterator to the pipeline location
    vk::Pipeline *pipeline;

    // this is everything we need to compile the shader on another thread (as the original data will change)
    SceGxmPrimitiveType type;
    vk::RenderPass render_pass;
    SceGxmVertexProgram *vertex_program_gxm;
    SceGxmFragmentProgram *fragment_program_gxm;
    ProgramSource vertex_source;
    ProgramSource fragment_source;
    shader::Hints hints;
    PipelineDsInfo ds;
    dsmodel::PassVariant variant;
    // sample count of the render pass the pipeline is built for (B140)
    vk::SampleCountFlagBits samples = vk::SampleCountFlagBits::e1;

    // Compilation also reads color_surface beyond the hashed fixed-state prefix.
    // Own the full value while the rendering thread advances its live record.
    GxmRecordState record;
    bool already_in_cache = false;

    const GxmRecordState *get_record() {
        return &record;
    }
};

PipelineCache::PipelineCache(VKState &state)
    : state(state)
    , pipeline_compile_queue_token(pipeline_compile_queue) {
}

PipelineCache::~PipelineCache() {
    // before any member goes away: prewarm workers and GPL LTO thread use them
    prewarm_workers.shutdown();
    {
        std::lock_guard<std::mutex> lock(gpl_lto_mutex);
        gpl_lto_stop = true;
    }
    gpl_lto_cv.notify_all();
    if (gpl_lto_thread.joinable())
        gpl_lto_thread.join();
}

void PipelineCache::init(bool support_rasterized_order_access) {
    vk::PipelineCacheCreateInfo pipeline_info{};
    pipeline_cache = state.device.createPipelineCache(pipeline_info);

    // the vertex programs that store run as compute shaders as well, with the sets of the draw
    const vk::ShaderStageFlags vertex_stages = state.features.compute_vertex_stores() ? vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eCompute
                                                                                      : vk::ShaderStageFlags(vk::ShaderStageFlagBits::eVertex);
    // the layout for uniforms buffer can be made here as it will always be the same
    {
        std::array<vk::DescriptorSetLayoutBinding, 4> layout_bindings;
        // Our vertex uniform (GXMRenderVertUniformBlock)
        layout_bindings[0] = vk::DescriptorSetLayoutBinding{
            .binding = 0,
            .descriptorType = vk::DescriptorType::eUniformBufferDynamic,
            .descriptorCount = 1,
            .stageFlags = vertex_stages,
        };
        // Our fragment uniform (GXMRenderFragUniformBlock)
        layout_bindings[1] = vk::DescriptorSetLayoutBinding{
            .binding = 1,
            .descriptorType = vk::DescriptorType::eUniformBufferDynamic,
            .descriptorCount = 1,
            .stageFlags = vk::ShaderStageFlagBits::eFragment,
        };
        // GXM vertex uniform (if no memory mapping)
        layout_bindings[2] = vk::DescriptorSetLayoutBinding{
            .binding = 2,
            .descriptorType = vk::DescriptorType::eStorageBufferDynamic,
            .descriptorCount = 1,
            .stageFlags = vk::ShaderStageFlagBits::eVertex,
        };
        // GXM Fragment uniform (if no memory mapping)
        layout_bindings[3] = vk::DescriptorSetLayoutBinding{
            .binding = 3,
            .descriptorType = vk::DescriptorType::eStorageBufferDynamic,
            .descriptorCount = 1,
            .stageFlags = vk::ShaderStageFlagBits::eFragment,
        };

        vk::DescriptorSetLayoutCreateInfo descriptor_info{
            .bindingCount = state.features.enable_memory_mapping ? 2U : 4U,
            .pBindings = layout_bindings.data()
        };
        uniforms_layout = state.device.createDescriptorSetLayout(descriptor_info);
    }

    {
        // layout for the mask, color attachment as input, being an input attachment or a storage image
        // depending on whether or not we are using shader interlock
        std::array<vk::DescriptorSetLayoutBinding, 3> layout_binding;
        const vk::DescriptorType intput_image_descriptor = state.features.support_shader_interlock
            ? vk::DescriptorType::eStorageImage
            : vk::DescriptorType::eInputAttachment;
        uint32_t binding_count = 0;
        layout_binding[binding_count++] = vk::DescriptorSetLayoutBinding{
            .binding = 0,
            .descriptorType = intput_image_descriptor,
            .descriptorCount = 1,
            .stageFlags = vk::ShaderStageFlagBits::eFragment
        };
        if (state.features.use_mask_bit)
            layout_binding[binding_count++] = vk::DescriptorSetLayoutBinding{
                .binding = 1,
                .descriptorType = vk::DescriptorType::eStorageImage,
                .descriptorCount = 1,
                .stageFlags = vk::ShaderStageFlagBits::eFragment
            };
        if (state.features.preserve_f16_nan_as_u16)
            // raw u16x4 alias of the color attachment (set 1, binding 2 in the shaders)
            layout_binding[binding_count++] = vk::DescriptorSetLayoutBinding{
                .binding = 2,
                .descriptorType = intput_image_descriptor,
                .descriptorCount = 1,
                .stageFlags = vk::ShaderStageFlagBits::eFragment
            };

        vk::DescriptorSetLayoutCreateInfo descriptor_info{
            .bindingCount = binding_count,
            .pBindings = layout_binding.data()
        };
        attachments_layout = state.device.createDescriptorSetLayout(descriptor_info);
    }

    {
        // texture layout

        // empty descriptor
        {
            vk::DescriptorSetLayoutCreateInfo empty_info{};
            vertex_textures_layout[0] = state.device.createDescriptorSetLayout(empty_info);
            fragment_textures_layout[0] = vertex_textures_layout[0];
        }

        // first vertex
        std::array<vk::DescriptorSetLayoutBinding, 16> layout_bindings;
        for (uint32_t i = 0; i < 16; i++) {
            layout_bindings[i] = {
                .binding = i,
                .descriptorType = vk::DescriptorType::eCombinedImageSampler,
                .descriptorCount = 1,
                .stageFlags = vertex_stages
            };
        }
        for (uint32_t i = 1; i <= 16; i++) {
            vk::DescriptorSetLayoutCreateInfo descriptor_info{
                .bindingCount = i,
                .pBindings = layout_bindings.data()
            };
            vertex_textures_layout[i] = state.device.createDescriptorSetLayout(descriptor_info);
        }

        // then fragment
        for (uint32_t i = 0; i < 16; i++) {
            layout_bindings[i].stageFlags = vk::ShaderStageFlagBits::eFragment;
        }
        for (uint32_t i = 1; i <= 16; i++) {
            vk::DescriptorSetLayoutCreateInfo descriptor_info{
                .bindingCount = i,
                .pBindings = layout_bindings.data()
            };
            fragment_textures_layout[i] = state.device.createDescriptorSetLayout(descriptor_info);
        }
    }

    // compute all possible pipeline layouts
    const vk::PipelineLayoutCreateFlags layout_flags = state.use_graphics_pipeline_library
        ? vk::PipelineLayoutCreateFlagBits::eIndependentSetsEXT
        : vk::PipelineLayoutCreateFlags();
    for (uint32_t vert_texture_count = 0; vert_texture_count <= 16; vert_texture_count++) {
        for (uint32_t frag_texture_count = 0; frag_texture_count <= 16; frag_texture_count++) {
            vk::DescriptorSetLayout set_layouts[] = { uniforms_layout, attachments_layout, vertex_textures_layout[vert_texture_count], fragment_textures_layout[frag_texture_count] };
            vk::PipelineLayoutCreateInfo layout_info{
                .flags = layout_flags,
            };
            layout_info.setSetLayouts(set_layouts);
            pipeline_layouts[vert_texture_count][frag_texture_count] = state.device.createPipelineLayout(layout_info);
        }
    }
    if (state.use_graphics_pipeline_library) {
        for (uint32_t i = 0; i <= 16; i++) {
            vk::DescriptorSetLayout vert_sets[] = { uniforms_layout, nullptr, vertex_textures_layout[i], nullptr };
            vk::PipelineLayoutCreateInfo vert_layout_info{ .flags = vk::PipelineLayoutCreateFlagBits::eIndependentSetsEXT };
            vert_layout_info.setSetLayouts(vert_sets);
            gpl_vert_layouts[i] = state.device.createPipelineLayout(vert_layout_info);

            vk::DescriptorSetLayout frag_sets[] = { uniforms_layout, attachments_layout, nullptr, fragment_textures_layout[i] };
            vk::PipelineLayoutCreateInfo frag_layout_info{ .flags = vk::PipelineLayoutCreateFlagBits::eIndependentSetsEXT };
            frag_layout_info.setSetLayouts(frag_sets);
            gpl_frag_layouts[i] = state.device.createPipelineLayout(frag_layout_info);
        }
    }

    {
        // look for rgb vertex attribute support
        // we need to look at each format because it is not the same for all usual 3-component formats (checked on AMD Radeon HD 7800)
        // no need to test for 32-bit types, they are always supported
        vk::Format formats[] = {
            vk::Format::eR16G16B16Unorm, vk::Format::eR16G16B16Snorm,
            vk::Format::eR16G16B16Uscaled, vk::Format::eR16G16B16Sscaled,
            vk::Format::eR16G16B16Uint, vk::Format::eR16G16B16Sint,
            vk::Format::eR16G16B16Sfloat,
            vk::Format::eR8G8B8Unorm, vk::Format::eR8G8B8Snorm,
            vk::Format::eR8G8B8Uscaled, vk::Format::eR8G8B8Sscaled,
            vk::Format::eR8G8B8Uint, vk::Format::eR8G8B8Sint
        };
        for (auto fmt : formats) {
            vk::FormatProperties rgb_property = state.physical_device.getFormatProperties(fmt);
            if (!(rgb_property.bufferFeatures & vk::FormatFeatureFlagBits::eVertexBuffer)) {
                unsupported_rgb_vertex_attribute_formats.emplace(fmt);
            }
        }

        // same for scaled formats
        const vk::FormatProperties scaled_property = state.physical_device.getFormatProperties(vk::Format::eR8G8B8A8Uscaled);
        support_scaled_vertex_attribute = static_cast<bool>(scaled_property.bufferFeatures & vk::FormatFeatureFlagBits::eVertexBuffer);
        state.features.support_scaled_attribute_formats = support_scaled_vertex_attribute;

        // handle interactions between these 2 properties, the scaled support will be applied before the 3-component support
        if (!support_scaled_vertex_attribute) {
            vk::Format scaled_fmt[] = { vk::Format::eR16G16B16Uscaled, vk::Format::eR16G16B16Sscaled, vk::Format::eR8G8B8Uscaled, vk::Format::eR8G8B8Sscaled };
            for (auto fmt : scaled_fmt)
                unsupported_rgb_vertex_attribute_formats.erase(fmt);
        }

        state.features.support_rgb_attributes = unsupported_rgb_vertex_attribute_formats.empty();
    }

    support_coherent_framebuffer_fetch = support_rasterized_order_access;
#if ECV_ORACLE
    {
        fs::path oracle_root = state.vita_fs_path;
        if (!oracle_root.has_filename())
            oracle_root = oracle_root.parent_path();
        if (fs::exists(oracle_root.parent_path() / "dbg-no-roaa")) {
            LOG_WARN("dbg-no-roaa: rasterization-order attachment access disabled");
            support_coherent_framebuffer_fetch = false;
        }
    }
#endif

    const int nb_logical_threads = static_cast<int>(std::thread::hardware_concurrency());
#ifdef __ANDROID__
    if (nb_logical_threads > 8)
        nb_worker_threads = 3;
    else if (nb_logical_threads >= 6)
        nb_worker_threads = 2;
    else
        nb_worker_threads = 1;
#else
    // took this from RPCS3 (slightly modified)
    if (nb_logical_threads > 12)
        nb_worker_threads = 6;
    else if (nb_logical_threads > 8)
        nb_worker_threads = 4;
    else if (nb_logical_threads >= 8)
        nb_worker_threads = 3;
    else if (nb_logical_threads >= 6)
        nb_worker_threads = 2;
    else
        nb_worker_threads = 1;
#endif

    // pipeline prewarm: capped and low priority so it never competes with the render and guest threads
    prewarm_workers.configure(PrewarmWorkers::default_thread_count(std::thread::hardware_concurrency()),
        [this](const PrewarmJob &job) { prewarm_run(job); },
        [] { start_background_thread(prewarm_worker_nice); },
        [this] { return next_guess(); });

    if (state.use_graphics_pipeline_library) {
        {
            std::lock_guard<std::mutex> lock(gpl_lto_mutex);
            gpl_lto_stop = false;
            gpl_lto_queue.clear();
            gpl_lto_enqueued.clear();
        }
        gpl_lto_has_completed.store(false, std::memory_order_relaxed);
        gpl_lto_thread = std::thread(&PipelineCache::gpl_lto_worker, this);
    }

    if (use_async_compilation) {
        // we could not initialize the worker threads previously
        use_async_compilation = false;
        set_async_compilation(true);
    }
}

void PipelineCache::set_async_compilation(bool enable) {
    if (enable == use_async_compilation)
        return;

    use_async_compilation = enable;
    if (nb_worker_threads == 0)
        // not ingame yet
        return;

    if (enable) {
        LOG_INFO("Enabling asynchronous pipeline compilation with {} threads", nb_worker_threads);
        worker_threads.reserve(nb_worker_threads);
        for (int i = 0; i < nb_worker_threads; i++) {
            worker_threads.emplace_back(&PipelineCache::compiler_thread, this, std::ref(*state.mem));
        }
    } else {
        LOG_INFO("Asynchronous pipeline compilation is now disabled");

        for (size_t i = 0; i < worker_threads.size(); i++)
            // if a thread receives nullptr, it exits
            pipeline_compile_queue.enqueue(nullptr);

        for (auto &thread : worker_threads) {
            if (thread.joinable())
                thread.join();
        }
        worker_threads.clear();
    }
}

// magic number put at the beginning of the pipeline cache file
// Identity of the running build: the ELF build id of the module that contains this code (changes with every relink), else a stamp of its file.
static uint64_t current_binary_id() {
#if defined(__ANDROID__) || defined(__linux__)
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void *>(&current_binary_id), &info) && info.dli_fbase) {
        struct Ctx {
            const void *base;
            uint64_t id;
        } ctx{ info.dli_fbase, 0 };
        dl_iterate_phdr([](dl_phdr_info *module, size_t, void *data) -> int {
            auto *c = static_cast<Ctx *>(data);
            for (int i = 0; i < module->dlpi_phnum; i++) {
                const ElfW(Phdr) &ph = module->dlpi_phdr[i];
                if (ph.p_type != PT_LOAD)
                    continue;
                const auto start = module->dlpi_addr + ph.p_vaddr;
                if (reinterpret_cast<uintptr_t>(c->base) < start || reinterpret_cast<uintptr_t>(c->base) >= start + ph.p_memsz)
                    continue;
                // this module: look for the GNU build id note
                for (int j = 0; j < module->dlpi_phnum; j++) {
                    const ElfW(Phdr) &note_ph = module->dlpi_phdr[j];
                    if (note_ph.p_type != PT_NOTE)
                        continue;
                    const uint8_t *p = reinterpret_cast<const uint8_t *>(module->dlpi_addr + note_ph.p_vaddr);
                    const uint8_t *end = p + note_ph.p_memsz;
                    while (p + sizeof(ElfW(Nhdr)) <= end) {
                        const auto *nh = reinterpret_cast<const ElfW(Nhdr) *>(p);
                        const uint8_t *name = p + sizeof(ElfW(Nhdr));
                        const uint8_t *desc = name + ((nh->n_namesz + 3) & ~3u);
                        if (nh->n_type == NT_GNU_BUILD_ID && desc + nh->n_descsz <= end) {
                            c->id = XXH3_64bits(desc, nh->n_descsz);
                            return 1;
                        }
                        p = desc + ((nh->n_descsz + 3) & ~3u);
                    }
                }
                return 1;
            }
            return 0;
        }, &ctx);
        if (ctx.id)
            return ctx.id;
        // no build id note: stamp of the library file
        if (info.dli_fname) {
            struct stat st{};
            if (stat(info.dli_fname, &st) == 0) {
                const uint64_t parts[2] = { static_cast<uint64_t>(st.st_size), static_cast<uint64_t>(st.st_mtime) };
                return XXH3_64bits(parts, sizeof(parts));
            }
        }
    }
#endif
    // host builds (replay): the compile time of this file
    static const char stamp[] = __DATE__ " " __TIME__;
    return XXH3_64bits(stamp, sizeof(stamp));
}

static renderer::vulkan::PipelineCacheIdentity pipeline_cache_identity(VKState &state) {
    const vk::PhysicalDeviceProperties &props = state.physical_device_properties;
    renderer::vulkan::PipelineCacheIdentity id;
    id.binary_id = current_binary_id();
    id.translator_hash = renderer::shader_cache_key(state); // translator sources and the shader-affecting configuration
    id.translator_version = static_cast<uint32_t>(shader::CURRENT_VERSION);
    id.driver_version = props.driverVersion;
    id.api_version = props.apiVersion;
    id.vendor_id = props.vendorID;
    id.device_id = props.deviceID;
    for (size_t i = 0; i < id.uuid.size(); i++)
        id.uuid[i] = props.pipelineCacheUUID[i];
    return id;
}

// one file per driver: switching to a custom driver and back finds the cache of each
static std::string pipeline_cache_prefix() {
    return fmt::format("pipeline-cache-vk{}-", shader::CURRENT_VERSION);
}

static fs::path pipeline_cache_path(const VKState &state) {
    const vk::PhysicalDeviceProperties &props = state.physical_device_properties;
    std::array<uint32_t, 4 + VK_UUID_SIZE / 4> driver{ props.driverVersion, props.apiVersion, props.vendorID, props.deviceID };
    std::memcpy(driver.data() + 4, props.pipelineCacheUUID.data(), VK_UUID_SIZE);
    return state.shaders_path / fmt::format("{}{:016x}.dat", pipeline_cache_prefix(), XXH3_64bits(driver.data(), sizeof(driver)));
}

static std::filesystem::path foreign_blob_marker_path(const VKState &state) {
    return std::filesystem::path((state.shaders_path / foreign_blob_marker_name).native());
}

void PipelineCache::watch_foreign_blob(uint64_t now_s, bool closing) {
    if (foreign_blob_since_s == 0)
        return;
    const renderer::ShaderCacheStats &stats = renderer::shader_cache_stats();
    const uint64_t made = stats.pipelines_compiled.load() + stats.pipelines_cached.load();
    if (!closing && (made < foreign_blob_trusted_pipelines || now_s < foreign_blob_since_s + foreign_blob_trusted_seconds))
        return;
    foreign_blob_since_s = 0;
    renderer::end_shader_cache_warmup(foreign_blob_marker_path(state));
}

void PipelineCache::read_pipeline_cache() {
    using namespace renderer::vulkan;
    prewarm_load_list();
    const fs::path path = pipeline_cache_path(state);
    foreign_blob_since_s = 0;
    renderer::prune_cache_variants(std::filesystem::path(state.shaders_path.native()), "pipeline-cache-vk", pipeline_cache_prefix(), path.filename().string());

    fs::ifstream file(path, std::ios::in | std::ios::binary);
    if (!file.is_open())
        return;

    file.seekg(0, fs::ifstream::end);
    const uint64_t file_size = static_cast<uint64_t>(file.tellg());
    file.seekg(0);

    // Never hand an unvalidated blob to the driver (B148).
    auto discard = [&](CacheReject reason) {
        // lab-checkable: grep "pipeline cache: discarded"
        LOG_WARN("pipeline cache: discarded ({})", to_string(reason));
        file.close();
        boost::system::error_code ignored;
        fs::remove(path, ignored); // rewritten with the right identity at the next save
    };

    PipelineCacheFileHeader header;
    if (file_size < sizeof(header)) {
        discard(CacheReject::TooSmall);
        return;
    }
    file.read(reinterpret_cast<char *>(&header), sizeof(header));
    const PipelineCacheIdentity identity = pipeline_cache_identity(state);
    const CacheReject reject = validate_header(header, identity, file_size);
    if (reject != CacheReject::None) {
        discard(reject);
        return;
    }

    std::vector<uint64_t> keys(header.pipeline_count);
    file.read(reinterpret_cast<char *>(keys.data()), static_cast<std::streamsize>(keys.size() * sizeof(uint64_t)));
    std::vector<char> blob(header.blob_size);
    file.read(blob.data(), static_cast<std::streamsize>(blob.size()));
    if (!file || XXH3_64bits(blob.data(), blob.size()) != header.blob_hash) {
        discard(file ? CacheReject::Corrupt : CacheReject::Truncated);
        return;
    }
    file.close();

    // a marker counts whoever wrote the file: the run that died may have saved the other build's entries as its own
    const std::filesystem::path marker = foreign_blob_marker_path(state);
    if (header.identity.binary_id != identity.binary_id || renderer::read_warmup_marker(marker) > 0) {
        if (!renderer::begin_shader_cache_warmup(marker, nullptr, 1)) {
            renderer::end_shader_cache_warmup(marker);
            discard(CacheReject::Unsafe);
            return;
        }
        foreign_blob_since_s = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    }

    vk::PipelineCacheCreateInfo cache_info{
        .initialDataSize = blob.size(),
        .pInitialData = blob.data()
    };
    {
        std::unique_lock<std::shared_mutex> cache_lock(pipeline_cache_mutex);
        state.device.destroyPipelineCache(pipeline_cache);
        pipeline_cache = state.device.createPipelineCache(cache_info);
    }
    // only now are the keys trusted: they describe pipelines this cache can serve quickly. Another translator may have made other
    // SPIR-V for them
    if (header.identity.translator_hash != identity.translator_hash)
        keys.clear();
    for (const uint64_t key : keys)
        pipelines[key] = nullptr;
    LOG_WARN("pipeline cache: loaded ({} pipelines, {} bytes{})", keys.size(), blob.size(), foreign_blob_since_s ? ", written by another build" : ""); // WARN: the lab log level hides INFO
}

void PipelineCache::save_pipeline_cache() {
    if (!state.persist_shader_cache)
        return;
    using namespace renderer::vulkan;
    COMPILE_SCOPE(CacheSave);
    // first save the shader hashes
    // do a copy for thread safety
    std::vector<ShadersHash> shader_cache_copy;
    {
        std::lock_guard<std::mutex> guard(shaders_mutex);
        shader_cache_copy = state.shaders_cache_hashs;
    }
    renderer::save_shaders_cache_hashs(state, shader_cache_copy);
    prewarm_save_list();
    prewarm_log();
    COMPILE_STATS_LOG("so far");

    if (pipelines.empty())
        return;

    // Serialising the driver cache and writing the file take tens of milliseconds and grow with the cache: the writer thread does
    // both. The keys are copied here, the map belongs to the render thread. A pipeline created after this copy may be
    // saved without its key; the next session then only treats it as new.
    std::vector<uint64_t> keys;
    keys.reserve(pipelines.size());
    for (const auto &[hash, _] : pipelines)
        keys.push_back(hash);
    last_saved_pipeline_count = pipelines.size();
    last_save_time_s = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());

    cache_save_running.store(true, std::memory_order_release);
    const fs::path path = pipeline_cache_path(state);
    renderer::write_shader_cache_file(path, [this, identity = pipeline_cache_identity(state), keys = std::move(keys), path]() -> std::vector<uint8_t> {
        struct Done {
            std::atomic<bool> &running;
            ~Done() { running.store(false, std::memory_order_release); }
        } done{ cache_save_running };
        // writes the file itself, to know whether that worked: nothing left for the caller to write
        write_pipeline_cache(identity, keys, path);
        return {};
    });
}

void PipelineCache::write_pipeline_cache(const PipelineCacheIdentity &identity, const std::vector<uint64_t> &keys, const fs::path &path) {
    // The driver may lock its cache for the whole serialisation, and a compile on the render thread then waits for this thread:
    // normal priority for that part. The file is background work.
    prewarm_set_nice(prewarm_thread_id(), 0);
    const size_t blob_offset = pipeline_cache_blob_offset(keys.size());
    std::vector<uint8_t> file;
    vk::Result result = vk::Result::eIncomplete;
    {
        COMPILE_SCOPE(CacheSerialize);
        // shared: other threads keep compiling into the cache, it only must not be replaced
        std::shared_lock<std::shared_mutex> cache_lock(pipeline_cache_mutex);
        // the cache can grow between the two calls. A blob cut short by that is still valid (the driver writes whole entries)
        for (int attempt = 0; attempt < 4 && result == vk::Result::eIncomplete; attempt++) {
            size_t blob_size = 0;
            result = state.device.getPipelineCacheData(pipeline_cache, &blob_size, nullptr);
            if (result != vk::Result::eSuccess || blob_size == 0)
                break;
            file.resize(blob_offset + blob_size);
            result = state.device.getPipelineCacheData(pipeline_cache, &blob_size, file.data() + blob_offset);
            file.resize(blob_offset + blob_size);
        }
    }
    prewarm_set_nice(prewarm_thread_id(), prewarm_worker_nice);

    bool written = false;
    if ((result == vk::Result::eSuccess || result == vk::Result::eIncomplete) && file.size() > blob_offset) {
        COMPILE_SCOPE(CacheWrite);
        seal_pipeline_cache_file(file, identity, keys, XXH3_64bits(file.data() + blob_offset, file.size() - blob_offset));
        written = renderer::write_file_atomic(std::filesystem::path(path.native()), file);
    }
    if (!written) {
        LOG_WARN("pipeline cache: not saved ({}, {} bytes), keeping the previous file", vk::to_string(result), file.size());
        next_pipeline_cache_save = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()) + 30;
        return;
    }
    LOG_WARN("pipeline cache: saved ({} pipelines, {} bytes)", keys.size(), file.size() - blob_offset);
}

void PipelineCache::cleanup() {
    watch_foreign_blob(0, true);
    // stop scene compile pool before touching pipeline_cache or shaders
    {
        std::unique_lock<std::mutex> lock(scene_compile_pool.mutex);
        scene_compile_pool.stop = true;
        scene_compile_pool.cv_work.notify_all();
    }
    for (std::thread &worker : scene_compile_pool.workers) {
        if (worker.joinable())
            worker.join();
    }
    scene_compile_pool.workers.clear();

    // stop threads
    prewarm_stop();
    if (use_async_compilation)
        set_async_compilation(false);

    {
        std::lock_guard<std::mutex> lock(gpl_lto_mutex);
        gpl_lto_stop = true;
        gpl_lto_queue.clear();
        gpl_lto_enqueued.clear();
    }
    gpl_lto_cv.notify_all();
    if (gpl_lto_thread.joinable())
        gpl_lto_thread.join();
    {
        std::lock_guard<std::mutex> lock(gpl_lto_completed_mutex);
        for (const GplLtoResult &res : gpl_lto_completed) {
            if (res.pipeline)
                destroy_pipeline(res.pipeline);
        }
        gpl_lto_completed.clear();
        gpl_lto_has_completed.store(false, std::memory_order_relaxed);
    }
    for (vk::Pipeline p : gpl_retired_pipelines) {
        if (p)
            destroy_pipeline(p);
    }
    gpl_retired_pipelines.clear();

    for (auto &[hash, pipeline] : pipelines) {
        if (pipeline && pipeline != kPipelineCompiling && pipeline != kPipelineFailed)
            destroy_pipeline(pipeline);
    }
    pipelines.clear();
    for (auto &fast_key : last_pipeline_key)
        fast_key.invalidate();

    {
        std::lock_guard<std::mutex> guard(shaders_mutex);
        for (auto &[hash, gate] : shaders) {
            vk::ShaderModule shader;
            if (gate.try_get(shader))
                state.device.destroy(shader);
        }
        shaders.clear();
    }

    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++)
            for (int k = 0; k < 2; k++)
                for (int l = 0; l < 2; l++) {
                    for (auto &[fmt, pass] : render_passes[i][j][k][l])
                        state.device.destroy(pass);
                    render_passes[i][j][k][l].clear();
                }

    for (auto &[fmt, pass] : shader_interlock_pass)
        state.device.destroy(pass);
    shader_interlock_pass.clear();
    {
        std::lock_guard<std::mutex> guard(render_pass_mutex);
        render_pass_args.clear();
        last_scene_rp_args = {};
    }

    {
        std::lock_guard<std::mutex> guard(gpl_libs_mutex);
        auto destroy_lib_map = [&](unordered_map_stable<uint64_t, CompileGate<vk::Pipeline>> &map) {
            for (auto &[k, gate] : map) {
                vk::Pipeline lib = nullptr;
                if (gate.try_get(lib) && lib)
                    state.device.destroy(lib);
            }
            map.clear();
        };
        destroy_lib_map(gpl_vi_libs);
        destroy_lib_map(gpl_vs_libs);
        destroy_lib_map(gpl_fs_libs);
        destroy_lib_map(gpl_fo_libs);
    }

    for (const auto &[key, pipeline] : computed_vertices)
        state.device.destroy(pipeline);
    computed_vertices.clear();
    for (vk::PipelineLayout &layout : computed_vertices_layouts) {
        state.device.destroy(layout);
        layout = nullptr;
    }
    for (int i = 0; i < 17; i++)
        for (int j = 0; j < 17; j++) {
            state.device.destroy(pipeline_layouts[i][j]);
            pipeline_layouts[i][j] = nullptr;
        }
    for (int i = 0; i < 17; i++) {
        if (gpl_vert_layouts[i]) {
            state.device.destroy(gpl_vert_layouts[i]);
            gpl_vert_layouts[i] = nullptr;
        }
        if (gpl_frag_layouts[i]) {
            state.device.destroy(gpl_frag_layouts[i]);
            gpl_frag_layouts[i] = nullptr;
        }
    }

    state.device.destroy(uniforms_layout);
    uniforms_layout = nullptr;
    state.device.destroy(attachments_layout);
    attachments_layout = nullptr;

    state.device.destroy(vertex_textures_layout[0]);
    vertex_textures_layout[0] = nullptr;
    fragment_textures_layout[0] = nullptr;

    for (int i = 1; i <= 16; i++) {
        state.device.destroy(vertex_textures_layout[i]);
        vertex_textures_layout[i] = nullptr;
        state.device.destroy(fragment_textures_layout[i]);
        fragment_textures_layout[i] = nullptr;
    }

    state.device.destroy(pipeline_cache);
    pipeline_cache = nullptr;

    next_pipeline_cache_save = std::numeric_limits<uint64_t>::max();
    nb_worker_threads = 0;
}

// The specialization constants of the fragment shaders (an entry for a constant a module lacks is ignored). Booleans are 32 bits wide.
static const vk::SpecializationMapEntry fragment_spec_entries[4] = {
    { .constantID = shader::GAMMA_CORRECTION_SPECIALIZATION_ID, .offset = 0, .size = sizeof(vk::Bool32) },
    { .constantID = shader::MASK_TEST_SPECIALIZATION_ID, .offset = sizeof(vk::Bool32), .size = sizeof(vk::Bool32) },
    { .constantID = shader::SAMPLER_CASTS_SPECIALIZATION_ID, .offset = 2 * sizeof(vk::Bool32), .size = sizeof(vk::Bool32) },
    { .constantID = shader::ROUNDING_TARGET_SPECIALIZATION_ID, .offset = 3 * sizeof(vk::Bool32), .size = sizeof(vk::Bool32) },
};

static const vk::SpecializationInfo *resolve_shader_spec_info(bool is_vertex, const FragmentVariantState &variant) {
    using Values = std::array<vk::Bool32, 4>;
    static const std::array<Values, 16> values = [] {
        std::array<Values, 16> all{};
        for (uint32_t i = 0; i < all.size(); i++)
            all[i] = { i & 1, (i >> 1) & 1, (i >> 2) & 1, (i >> 3) & 1 };
        return all;
    }();
    static const std::array<vk::SpecializationInfo, 16> infos = [] {
        std::array<vk::SpecializationInfo, 16> all{};
        for (size_t i = 0; i < all.size(); i++)
            all[i] = { .mapEntryCount = 4, .pMapEntries = fragment_spec_entries, .dataSize = sizeof(Values), .pData = values[i].data() };
        return all;
    }();
    return is_vertex ? nullptr : &infos[variant.bits()];
}

static vk::PipelineShaderStageCreateInfo make_shader_stage_info(bool is_vertex, const vk::SpecializationInfo *spec_info, vk::ShaderModule module) {
    return vk::PipelineShaderStageCreateInfo{
        .stage = is_vertex ? vk::ShaderStageFlagBits::eVertex : vk::ShaderStageFlagBits::eFragment,
        .module = module,
        .pName = is_vertex ? "main_vs" : "main_fs",
        .pSpecializationInfo = spec_info,
    };
}

vk::PipelineShaderStageCreateInfo PipelineCache::try_retrieve_shader(const SceGxmProgram *program, const Sha256Hash &hash, bool is_vertex, bool maskupdate, const shader::Hints &hints, const FragmentVariantState &variant, Sha256Hash *out_variant_hash) {
    const uint32_t used_textures_mask = static_cast<uint32_t>(gxp::get_textures_used(*program).to_ulong());
    const auto variant_hash = vulkan_shader_variant_hash(hash, is_vertex, hints, used_textures_mask, maskupdate);
    if (out_variant_hash)
        *out_variant_hash = variant_hash;
    const vk::SpecializationInfo *spec_info = resolve_shader_spec_info(is_vertex, variant);

    vk::ShaderModule module = nullptr;
    {
        std::lock_guard<std::mutex> lock(shaders_mutex);
        auto it = shaders.find(variant_hash);
        if (it == shaders.end() || !it->second.try_get(module))
            return make_shader_stage_info(is_vertex, spec_info, nullptr);
    }
    return make_shader_stage_info(is_vertex, spec_info, module);
}

vk::PipelineShaderStageCreateInfo PipelineCache::retrieve_shader(const SceGxmProgram *program, const Sha256Hash &hash, bool is_vertex, bool maskupdate, MemState &mem, const shader::Hints &hints, const FragmentVariantState &variant, Sha256Hash *out_variant_hash) {
    // The module identity covers everything convert_gxp reads (see vulkan_shader_variant_key_bytes)
    const uint32_t used_textures_mask = static_cast<uint32_t>(gxp::get_textures_used(*program).to_ulong());
    const auto variant_hash = vulkan_shader_variant_hash(hash, is_vertex, hints, used_textures_mask, maskupdate);
    if (out_variant_hash)
        *out_variant_hash = variant_hash;
    const vk::SpecializationInfo *spec_info = resolve_shader_spec_info(is_vertex, variant);

    // a null module means the shader could not be built, the caller must fail the pipeline
    const auto make_stage = [&](vk::ShaderModule module) {
        return make_shader_stage_info(is_vertex, spec_info, module);
    };

    CompileGate<vk::ShaderModule> *gate;
    {
        // the map is only protected by shaders_mutex, the entries by their own gate
        std::lock_guard<std::mutex> lock(shaders_mutex);
        gate = &shaders.try_emplace(variant_hash).first->second;
    }
    // another thread may be compiling the same exact shader at the same time
    // it's no use re-compiling it, so wait (blocking, not spinning) for the other thread being done
    const auto acquired = acquire_gate(*gate);
    if (acquired.status == CompileGate<vk::ShaderModule>::Status::Failed)
        return make_stage(nullptr);
    if (acquired.status == CompileGate<vk::ShaderModule>::Status::Ready)
        return make_stage(acquired.value);

    // We own the gate: whatever happens it must be released, or waiters would block forever
    vk::ShaderModule module = nullptr;
    bool permanent_failure = false;
    try {
        // precompiled on disk?
        if (state.persist_shader_cache)
            module = load_cached_shader_module(variant_hash);

        if (!module) {
            COMPILE_SCOPE(ShaderTranslate);
            const std::string hash_text = hex_string(variant_hash);

            LOG_INFO("Generating vulkan spv shader {}", hash_text);
            const std::string shader_version = fmt::format("vk{}", shader::CURRENT_VERSION);

            shader::usse::SpirvCode source = load_spirv_shader(*program, state.features, hints, maskupdate, state.shaders_path, state.shaders_log_path, shader_version, false, renderer::shader_cache_key(state), state.persist_shader_cache);

            if (source.empty()) {
                LOG_ERROR("Vulkan shader {} generated no SPIR-V", hash_text);
                permanent_failure = true;
            } else {
                vk::ShaderModuleCreateInfo shader_info{
                    .codeSize = sizeof(uint32_t) * source.size(),
                    .pCode = source.data()
                };

                module = state.device.createShaderModule(shader_info);
                note_module_stores(module, source.data(), source.size());

                std::lock_guard<std::mutex> guard(shaders_mutex);
                // Save shader cache hashes
                // vertex and fragment shaders are not linked together so no need to associate them
                Sha256Hash empty_hash{};
                if (is_vertex) {
                    state.shaders_cache_hashs.push_back({ variant_hash, empty_hash });
                } else {
                    state.shaders_cache_hashs.push_back({ empty_hash, variant_hash });
                }
            }
        }
    } catch (const vk::SystemError &e) {
        // device errors (out of memory, device lost...) may be transient: let a later request retry
        LOG_ERROR("Could not create the vulkan shader module {}: {}", hex_string(variant_hash), e.what());
        module = nullptr;
    } catch (const std::exception &e) {
        LOG_ERROR("Could not generate the vulkan shader {}: {}", hex_string(variant_hash), e.what());
        module = nullptr;
        permanent_failure = true;
    }

    if (module)
        gate->finish(module);
    else
        gate->fail(permanent_failure);
    drop_gate_loan();

    return make_stage(module);
}

void PipelineCache::drop_coherent_framebuffer_fetch() {
    std::lock_guard<std::mutex> guard(render_pass_mutex);
    render_pass_args.clear();
    last_scene_rp_args = {};
    for (auto &a : render_passes)
        for (auto &b : a)
            for (auto &c : b)
                for (auto &m : c) {
                    for (auto &[key, pass] : m)
                        state.device.destroy(pass);
                    m.clear();
                }
    for (auto &a : render_passes_with_raw)
        for (auto &b : a)
            for (auto &m : b) {
                for (auto &[key, pass] : m)
                    state.device.destroy(pass);
                m.clear();
            }
    support_coherent_framebuffer_fetch = false;
}

vk::RenderPass PipelineCache::retrieve_render_pass(vk::Format format, bool depth_load, bool stencil_load, bool force_store, bool is_color_transient, bool no_color, bool has_raw_attachment, vk::Format ds_format) {
    // eUndefined = the combined format used for attachments without a guest surface
    if (ds_format == vk::Format::eUndefined)
        ds_format = state.deep_stencil_use;
    // the prewarm workers ask for passes too
    std::lock_guard<std::mutex> pass_guard(render_pass_mutex);
    const uint64_t pass_key = (static_cast<uint64_t>(format) << 32) | static_cast<uint64_t>(ds_format);
    const bool with_raw_attachment = has_raw_attachment && !no_color && !is_color_transient && state.features.preserve_f16_nan_as_u16 && format == vk::Format::eR16G16B16A16Sfloat;
    bool shell_snapshot = false;
    // the SceShell glow always reads a snapshot (PAF samples completed pixels); the copy-snapshot fbfetch rung does it for every title and format
    shell_snapshot = !no_color && !is_color_transient && !with_raw_attachment
        && (state.use_copy_snapshot || (state.current_title_id == "SceShell" && format == vk::Format::eR8G8B8A8Unorm));

    auto &render_passes_map = no_color
        ? shader_interlock_pass
        : (with_raw_attachment
                  ? render_passes_with_raw[depth_load][stencil_load][force_store]
                  : render_passes[is_color_transient][depth_load][stencil_load][force_store]);

    auto it = render_passes_map.find(pass_key);

    if (it != render_passes_map.end())
        return it->second;

    // create a new render pass for this format

    vk::AttachmentReference color_refs[2] = {
        { .attachment = 0, .layout = vk::ImageLayout::eGeneral },
        { .attachment = 1, .layout = vk::ImageLayout::eGeneral }
    };
    vk::AttachmentReference ds_ref{
        .attachment = no_color ? 0U : (with_raw_attachment ? 2U : 1U),
        .layout = vk::ImageLayout::eDepthStencilAttachmentOptimal
    };
    const vk::AttachmentReference shell_input{ .attachment = 2, .layout = vk::ImageLayout::eGeneral };
    vk::SubpassDescription subpass{
        .pipelineBindPoint = vk::PipelineBindPoint::eGraphics
    };

    subpass.setPDepthStencilAttachment(&ds_ref);
    if (!no_color) {
        if (support_coherent_framebuffer_fetch)
            subpass.flags = vk::SubpassDescriptionFlagBits::eRasterizationOrderAttachmentColorAccessEXT;

        subpass.colorAttachmentCount = with_raw_attachment ? 2 : 1;
        subpass.pColorAttachments = color_refs;
        subpass.inputAttachmentCount = (with_raw_attachment && state.features.direct_fragcolor) ? 2 : 1;
        subpass.pInputAttachments = color_refs;
        if (shell_snapshot)
            subpass.pInputAttachments = &shell_input;
    }

    vk::AttachmentDescription color_attachment{
        .format = format,
        .samples = vk::SampleCountFlagBits::e1,
        .loadOp = is_color_transient ? vk::AttachmentLoadOp::eDontCare : vk::AttachmentLoadOp::eLoad,
        .storeOp = is_color_transient ? vk::AttachmentStoreOp::eDontCare : vk::AttachmentStoreOp::eStore,
        .initialLayout = is_color_transient ? vk::ImageLayout::eUndefined : vk::ImageLayout::eGeneral,
        .finalLayout = vk::ImageLayout::eGeneral
    };

    vk::AttachmentDescription raw_attachment{
        .format = vk::Format::eR16G16B16A16Uint,
        .samples = vk::SampleCountFlagBits::e1,
        .loadOp = vk::AttachmentLoadOp::eLoad,
        .storeOp = vk::AttachmentStoreOp::eStore,
        .initialLayout = vk::ImageLayout::eGeneral,
        .finalLayout = vk::ImageLayout::eGeneral
    };

    vk::AttachmentStoreOp store_op = force_store ? vk::AttachmentStoreOp::eStore : vk::AttachmentStoreOp::eDontCare;
    vk::AttachmentDescription ds_attachment{
        .format = ds_format,
        .samples = vk::SampleCountFlagBits::e1,
        .loadOp = depth_load ? vk::AttachmentLoadOp::eLoad : vk::AttachmentLoadOp::eClear,
        .storeOp = store_op,
        .stencilLoadOp = stencil_load ? vk::AttachmentLoadOp::eLoad : vk::AttachmentLoadOp::eClear,
        .stencilStoreOp = store_op,
        // eUndefined would allow discarding a loaded aspect, so use it only when neither aspect is loaded
        .initialLayout = (depth_load || stencil_load) ? vk::ImageLayout::eDepthStencilReadOnlyOptimal : vk::ImageLayout::eUndefined,
        .finalLayout = vk::ImageLayout::eDepthStencilReadOnlyOptimal
    };

    std::array<vk::SubpassDependency, 5> dependencies;

    // Render targets are sampled directly by later passes (surface cache SURF_COLOR / SURF_DEPTH views, no
    // copy and no pipeline barrier): see render_pass_sync.h for what each external dependency covers.
    const auto target_dependencies = render_target_dependencies(state.features.support_shader_interlock && !no_color);
    dependencies[0] = target_dependencies[0];
    dependencies[1] = target_dependencies[1];
    dependencies[2] = target_dependencies[2];

    // self-dependency
    // this allows us to use a pipeline barrier in the render pass for programmable blending
    dependencies[3] = {
        .srcSubpass = 0,
        .dstSubpass = 0,
        .srcStageMask = vk::PipelineStageFlagBits::eColorAttachmentOutput,
        .dstStageMask = vk::PipelineStageFlagBits::eFragmentShader,
        .srcAccessMask = vk::AccessFlagBits::eColorAttachmentWrite,
        .dstAccessMask = vk::AccessFlagBits::eInputAttachmentRead,
        .dependencyFlags = vk::DependencyFlagBits::eByRegion
    };

    // mid-scene flush
    // unity games use it to write to a buffer in a vertex shader then use it as the vertex input in the next draw
    // (or read it in that vertex shader: the attributes that Vulkan cannot fetch are pulled by the shader)
    dependencies[4] = {
        .srcSubpass = 0,
        .dstSubpass = 0,
        .srcStageMask = vk::PipelineStageFlagBits::eVertexShader,
        .dstStageMask = vk::PipelineStageFlagBits::eVertexInput | vk::PipelineStageFlagBits::eVertexShader,
        .srcAccessMask = vk::AccessFlagBits::eShaderWrite,
        .dstAccessMask = vk::AccessFlagBits::eVertexAttributeRead | vk::AccessFlagBits::eShaderRead
    };

    vk::RenderPassCreateInfo pass_info{};
    vk::AttachmentDescription attachments[] = { color_attachment, with_raw_attachment ? raw_attachment : ds_attachment, ds_attachment };
    pass_info.setAttachments(attachments);
    pass_info.attachmentCount = with_raw_attachment ? 3 : 2;
    if (shell_snapshot) {
        attachments[2] = color_attachment;
        pass_info.attachmentCount = 3;
    }
    pass_info.setSubpasses(subpass);
    pass_info.setDependencies(dependencies);
    if (no_color) {
        // only add the ds attachment
        pass_info.pAttachments = &attachments[2];
        pass_info.attachmentCount = 1;
        // no need for the self-dependency (keep the incoming and outgoing external ones)
        pass_info.setDependencyCount(3);
    }

    const vk::RenderPass pass = state.device.createRenderPass(pass_info);
    render_passes_map[pass_key] = pass;
    RenderPassArgs args;
    args.format = static_cast<uint32_t>(format);
    args.ds_format = static_cast<uint32_t>(ds_format);
    args.depth_load = depth_load;
    args.stencil_load = stencil_load;
    args.force_store = force_store;
    args.is_color_transient = is_color_transient;
    args.no_color = no_color;
    args.has_raw_attachment = has_raw_attachment;
    render_pass_args[static_cast<VkRenderPass>(pass)] = args;

    return pass;
}

// the hints that depend on the vertex program: its attributes and, where the vertex shader pulls misaligned attributes from guest
// memory (memory mapping), its streams
static void set_vertex_hints(shader::Hints &hints, const SceGxmVertexProgram &vertex_program, bool pull_vertex_attributes) {
    hints.attributes = &vertex_program.attributes;
    hints.vertex_streams = pull_vertex_attributes ? &vertex_program.streams : nullptr;
}

PipelineCache::ComputedVertices PipelineCache::retrieve_computed_vertices(const SceGxmVertexProgram &vertex_program, const shader::Hints &draw_hints, MemState &mem) {
    const VertexProgram &program = *vertex_program.renderer_data;
    vk::PipelineLayout &layout = computed_vertices_layouts[program.texture_count];
    // the program with its attributes and streams, and the formats of its textures
    uint64_t key = vertex_program.key_hash ^ program_hash_id(program.hash);
    for (uint32_t i = 0; i < SCE_GXM_MAX_TEXTURE_UNITS; i++) {
        if (program.textures_used[i])
            key = (key ^ (canonical_texture_hint_key(draw_hints.vertex_textures[i]) | (i + 1) << 16)) * 0x9E3779B97F4A7C15ull;
    }
    const auto [known, is_new] = computed_vertices.try_emplace(key);
    if (!is_new)
        return { known->second, layout };

    const SceGxmProgram *const gxp = renderer::get_program(vertex_program, mem);
    if (!gxp)
        return {};
    shader::Hints hints = draw_hints;
    set_vertex_hints(hints, vertex_program, true);
    hints.vertices_computed = true;
    const vk::PipelineShaderStageCreateInfo shader = retrieve_shader(gxp, program.hash, true, false, mem, hints);
    if (!shader.module)
        return {};
    try {
        if (!layout) {
            const std::array<vk::DescriptorSetLayout, 3> sets{ uniforms_layout, attachments_layout, vertex_textures_layout[program.texture_count] };
            const vk::PushConstantRange constants{ .stageFlags = vk::ShaderStageFlagBits::eCompute, .offset = 0, .size = sizeof(shader::ComputedVerticesConstants) };
            vk::PipelineLayoutCreateInfo info{};
            info.setSetLayouts(sets);
            info.setPushConstantRanges(constants);
            layout = state.device.createPipelineLayout(info);
        }
        const vk::ComputePipelineCreateInfo info{
            .stage = { .stage = vk::ShaderStageFlagBits::eCompute, .module = shader.module, .pName = shader.pName },
            .layout = layout
        };
        known->second = state.device.createComputePipeline(state.pipeline_cache.driver_cache().handle, info).value;
        LOG_INFO("Vertex program {:016x} stores to memory: it runs as a compute shader too", program_hash_id(program.hash));
    } catch (const vk::SystemError &e) {
        LOG_ERROR("Could not create the compute shader of the vertex program {:016x}: {}", program_hash_id(program.hash), e.what());
    }
    return { known->second, layout };
}

template <typename AddBinding, typename AddAttr>
static void build_vertex_input_layout(const VKState &state, const std::set<vk::Format> &unsupported_rgb, bool support_scaled, const SceGxmVertexProgram &vertex_program, AddBinding &&add_binding, AddAttr &&add_attr) {
    std::array<std::vector<VertexAttributeRange>, SCE_GXM_MAX_VERTEX_STREAMS> stream_attribute_ranges;

    // Vertex attributes.
    VertexProgram *vkvert = vertex_program.renderer_data.get();

    uint32_t used_streams = 0;

    std::array<std::vector<VertexFetchAttribute>, SCE_GXM_MAX_VERTEX_STREAMS> fetch_attributes;
    for (const SceGxmVertexAttribute &attribute : vertex_program.attributes) {
        if (!vkvert->attribute_infos.contains(attribute.regIndex))
            continue;
        const uint32_t component_size = gxm::attribute_format_size(static_cast<SceGxmAttributeFormat>(attribute.format));
        fetch_attributes[attribute.streamIndex].push_back({ attribute.offset, component_size * attribute.componentCount, component_size });
    }
    // With memory mapping the vertex shader reads the attributes Vulkan cannot fetch from guest memory itself (vertex pulling,
    // shader/vertex_pull.h): they are not in the vertex input. Without it (no buffer device addresses) such a stream is repacked
    // to an aligned layout when it is uploaded (scene.cpp)
    const bool pull_vertex_attributes = state.features.enable_memory_mapping;
    std::array<RealignedVertexLayout, SCE_GXM_MAX_VERTEX_STREAMS> realigned;
    std::array<uint32_t, SCE_GXM_MAX_VERTEX_STREAMS> realigned_attr_index{};
    if (!pull_vertex_attributes) {
        for (unsigned int i = 0; i < SCE_GXM_MAX_VERTEX_STREAMS; i++)
            realigned[i] = make_realigned_vertex_layout(i < vertex_program.streams.size() ? vertex_program.streams[i].stride : 0, fetch_attributes[i]);
    }

    for (const SceGxmVertexAttribute &attribute : vertex_program.attributes) {
        if (!vkvert->attribute_infos.contains(attribute.regIndex))
            continue;
        if (pull_vertex_attributes && shader::vertex_attribute_is_pulled(attribute, vertex_program.streams))
            continue;

        const RealignedVertexLayout &stream_layout = realigned[attribute.streamIndex];
        const uint32_t attribute_offset = stream_layout.needed ? stream_layout.offsets[realigned_attr_index[attribute.streamIndex]] : attribute.offset;
        realigned_attr_index[attribute.streamIndex]++;

        used_streams |= (1 << attribute.streamIndex);
        stream_attribute_ranges[attribute.streamIndex].push_back({
            attribute.offset,
            gxm::attribute_format_size(static_cast<SceGxmAttributeFormat>(attribute.format)) * attribute.componentCount });

        SceGxmAttributeFormat attribute_format = attribute.format;
        shader::usse::AttributeInformation info = vkvert->attribute_infos.at(attribute.regIndex);

        uint8_t component_count = attribute.componentCount;
        // these 2 values are only used when a matrix is used as a vertex attribute
        // this is only supported for regformated attribute for now
        // TODO: add support for matrix input for non-regformated attributes
        uint32_t array_size = 1;
        uint32_t array_element_size = 0;
        vk::Format format;
        if (info.regformat) {
            // use the data from the shader itself
            component_count = info.component_count;
            switch (info.gxm_type) {
            case SCE_GXM_PARAMETER_TYPE_U8:
            case SCE_GXM_PARAMETER_TYPE_S8:
            case SCE_GXM_PARAMETER_TYPE_C10:
                attribute_format = SCE_GXM_ATTRIBUTE_FORMAT_U8;
                break;
            case SCE_GXM_PARAMETER_TYPE_U16:
            case SCE_GXM_PARAMETER_TYPE_S16:
            case SCE_GXM_PARAMETER_TYPE_F16:
                attribute_format = SCE_GXM_ATTRIBUTE_FORMAT_U16;
                break;
            default:
                // U32 format
                attribute_format = SCE_GXM_ATTRIBUTE_FORMAT_UNTYPED;
                break;
            }

            if (info.gxm_type == SCE_GXM_PARAMETER_TYPE_C10)
                // this is 10-bit and not 8-bit
                component_count = (component_count * 10 + 7) / 8;

            if (component_count > 4) {
                // a matrix is used as an attribute, pack everything into an array of vec4
                array_size = (component_count + 3) / 4;
                array_element_size = 4 * gxm::attribute_format_size(attribute_format);
                component_count = 4;
            }

            // regformat attributes are int32
            format = translate_attribute_format(attribute_format, component_count, true, false);
            if (component_count == 3 && unsupported_rgb.contains(format)) {
                component_count = 4;
                format = translate_attribute_format(attribute_format, component_count, true, false);
            }
        } else {
            // some Android GPUs do not support scaled attributes, do the conversion in the GPU instead
            if (!support_scaled)
                info.is_integer = true;

            // some AMD GPUs do not support rgb vertex attributes, so just put it as rgba
            // the 4th component will contain garbage but this is not an issue because the input
            // in the shader will be vec3 (or ivec3) and the 4th component will be discarded
            format = translate_attribute_format(attribute_format, component_count, info.is_integer, info.is_signed);
            if (component_count == 3 && unsupported_rgb.contains(format)) {
                component_count = 4;
                format = translate_attribute_format(attribute_format, component_count, info.is_integer, info.is_signed);
            }
        }

        for (uint32_t i = 0; i < array_size; i++) {
            add_attr(info.location + i, attribute.streamIndex, format, attribute_offset + i * array_element_size);
        }
    }

    for (unsigned int stream_index = 0; stream_index < SCE_GXM_MAX_VERTEX_STREAMS; stream_index++) {
        if (!(used_streams & (1 << stream_index)))
            continue;

        const SceGxmVertexStream &stream = vertex_program.streams[stream_index];

        const bool is_instanced = gxm::is_stream_instancing(static_cast<SceGxmIndexSource>(stream.indexSource));

        const bool restride = should_restride_vertex_stream(
            state.features.enable_memory_mapping, stream.stride, stream_attribute_ranges[stream_index]);
        const uint32_t stride = realigned[stream_index].needed ? realigned[stream_index].stride : (restride ? align(stream.stride, 4) : stream.stride);
        add_binding(stream_index, stride, is_instanced ? vk::VertexInputRate::eInstance : vk::VertexInputRate::eVertex);
    }
}

vk::PipelineVertexInputStateCreateInfo PipelineCache::get_vertex_input_state(const SceGxmVertexProgram &vertex_program, MemState &mem) {
    // pointer to these objects are returned (so it needs to be static)
    // and each thread needs one (hence the thread_local)
    static thread_local std::vector<vk::VertexInputBindingDescription> binding_descr;
    static thread_local std::vector<vk::VertexInputAttributeDescription> attr_descr;
    binding_descr.clear();
    attr_descr.clear();

    build_vertex_input_layout(
        state, unsupported_rgb_vertex_attribute_formats, support_scaled_vertex_attribute, vertex_program,
        [](uint32_t binding, uint32_t stride, vk::VertexInputRate rate) {
            binding_descr.push_back(vk::VertexInputBindingDescription{
                .binding = binding,
                .stride = stride,
                .inputRate = rate });
        },
        [](uint32_t location, uint32_t binding, vk::Format format, uint32_t offset) {
            attr_descr.push_back(vk::VertexInputAttributeDescription{
                .location = location,
                .binding = binding,
                .format = format,
                .offset = offset });
        });

    vk::PipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.setVertexBindingDescriptions(binding_descr);
    vertex_input.setVertexAttributeDescriptions(attr_descr);
    return vertex_input;
}

uint64_t PipelineCache::vertex_vids_key(const SceGxmVertexProgram &vertex_program) {
    VertexProgram &vkvert = *vertex_program.renderer_data;
    if (vkvert.vids_shader_key_ready)
        return vkvert.vids_shader_key;

    std::vector<uint8_t> bytes;
    bytes.reserve(32 + vertex_program.attributes.size() * 16);
    const auto put = [&](uint32_t value, int byte_count) {
        for (int i = 0; i < byte_count; ++i)
            bytes.push_back(static_cast<uint8_t>(value >> (i * 8)));
    };
    put(static_cast<uint32_t>(vertex_program.attributes.size()), 4);
    const bool pull_vertex_attributes = state.features.enable_memory_mapping;
    for (const SceGxmVertexAttribute &attribute : vertex_program.attributes) {
        if (!vkvert.attribute_infos.contains(attribute.regIndex))
            continue;
        put(attribute.regIndex, 2);
        put(static_cast<uint32_t>(attribute.format), 4);
        put(attribute.componentCount, 1);
        if (pull_vertex_attributes && attribute.streamIndex < vertex_program.streams.size()) {
            const SceGxmVertexStream &stream = vertex_program.streams[attribute.streamIndex];
            if (shader::vertex_attribute_is_pulled(attribute, stream)) {
                put(0x50, 1);
                put(attribute.streamIndex, 2);
                put(attribute.offset, 2);
                put(stream.stride, 2);
                put(shader::vertex_stream_is_instanced(stream) ? 1u : 0u, 1);
            }
        }
    }
    vkvert.vids_shader_key = XXH3_64bits(bytes.data(), bytes.size());
    vkvert.vids_shader_key_ready = true;
    return vkvert.vids_shader_key;
}

const VertexInputDynamicCache &PipelineCache::get_vertex_input_dynamic(const SceGxmVertexProgram &vertex_program, MemState &mem) {
    VertexProgram &vkvert = *vertex_program.renderer_data;
    if (!vkvert.vids_cache) {
        auto cache = std::make_shared<VertexInputDynamicCache>();
        build_vertex_input_layout(
            state, unsupported_rgb_vertex_attribute_formats, support_scaled_vertex_attribute, vertex_program,
            [&](uint32_t binding, uint32_t stride, vk::VertexInputRate rate) {
                cache->bindings.push_back(vk::VertexInputBindingDescription2EXT{
                    .binding = binding,
                    .stride = stride,
                    .inputRate = rate,
                    .divisor = 1 });
            },
            [&](uint32_t location, uint32_t binding, vk::Format format, uint32_t offset) {
                cache->attributes.push_back(vk::VertexInputAttributeDescription2EXT{
                    .location = location,
                    .binding = binding,
                    .format = format,
                    .offset = offset });
            });
        vkvert.vids_cache = std::move(cache);
    }
    return *vkvert.vids_cache;
}

void PipelineCache::compiler_thread(MemState &mem) {
    start_background_thread(async_compile_nice);
    moodycamel::ConsumerToken consumer_token(pipeline_compile_queue);

    // just a single loop, waiting for a pipeline compile request and compiling it
    CompileRequest *request;
    while (true) {
        pipeline_compile_queue.wait_dequeue(consumer_token, request);

        if (request == nullptr)
            // use this as an instruction to stop the thread
            break;

        vk::Pipeline pipeline;
        {
            COMPILE_SCOPE(AsyncCompile);
            pipeline = compile_pipeline(request->type, request->render_pass, *request->vertex_program_gxm, *request->fragment_program_gxm, request->vertex_source, request->fragment_source, *request->get_record(), request->hints, mem, request->ds, request->variant, request->samples);
        }
        // mark a refused pipeline as failed rather than leaving it null, which would make every
        // later draw queue the same doomed compilation again
        *request->pipeline = pipeline ? pipeline : kPipelineFailed;

        prepared_work::end(prepared_work::Kind::Pipeline);
        request->vertex_program_gxm->compile_threads_on.fetch_sub(1, std::memory_order_release);
        request->fragment_program_gxm->compile_threads_on.fetch_sub(1, std::memory_order_release);

        const auto time_s = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        next_pipeline_cache_save = time_s + pipeline_cache_save_delay;

        (request->already_in_cache ? renderer::shader_cache_stats().pipelines_cached : renderer::shader_cache_stats().pipelines_compiled)++;
        if (!request->already_in_cache)
            state.shaders_count_compiled++;

        delete request;
    }
}

static vk::StencilOpState convert_op_state(const GxmStencilStateOp &state) {
    return vk::StencilOpState{
        .failOp = translate_stencil_op(state.stencil_fail),
        .passOp = translate_stencil_op(state.depth_pass),
        .depthFailOp = translate_stencil_op(state.depth_fail),
        .compareOp = translate_stencil_func(state.func)
    };
}

static void canonicalize_pipeline_record(uint8_t (&dst)[record_pipeline_len], const GxmRecordState &record, uint32_t eds_mask, dsmodel::PassVariant variant, bool stencil_active) {
    std::memcpy(dst, &record, record_pipeline_len);
    const auto set_field = [&](size_t off, const auto &val) {
        std::memcpy(dst + off, &val, sizeof(val));
    };
    // Fields inside the hashed prefix that compile_pipeline never consumes (always dynamic or uniform)
    set_field(offsetof(GxmRecordState, region_clip_mode), SCE_GXM_REGION_CLIP_OUTSIDE);
    const bool false_val = false;
    set_field(offsetof(GxmRecordState, w_clamp_off), false_val);
    set_field(offsetof(GxmRecordState, front_line_fill_last_pixel), false_val);
    set_field(offsetof(GxmRecordState, back_line_fill_last_pixel), false_val);

    if (eds_mask & EDS_CULL_MODE)
        set_field(offsetof(GxmRecordState, cull_mode), SCE_GXM_CULL_NONE);

    const bool back_state = dsmodel::variant_uses_back_state(variant);
    const bool two_sided = (record.two_sided == SCE_GXM_TWO_SIDED_ENABLED);
    if (eds_mask & EDS_DEPTH_STATE) {
        set_field(offsetof(GxmRecordState, front_depth_func), SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        set_field(offsetof(GxmRecordState, back_depth_func), SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        set_field(offsetof(GxmRecordState, front_depth_write_mode), SCE_GXM_DEPTH_WRITE_ENABLED);
        set_field(offsetof(GxmRecordState, back_depth_write_mode), SCE_GXM_DEPTH_WRITE_ENABLED);
    } else if (!back_state) {
        set_field(offsetof(GxmRecordState, back_depth_func), SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        set_field(offsetof(GxmRecordState, back_depth_write_mode), SCE_GXM_DEPTH_WRITE_ENABLED);
    } else {
        set_field(offsetof(GxmRecordState, front_depth_func), SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        set_field(offsetof(GxmRecordState, front_depth_write_mode), SCE_GXM_DEPTH_WRITE_ENABLED);
    }
    const GxmStencilStateOp default_stencil{};
    if ((eds_mask & EDS_STENCIL_STATE) || !stencil_active) {
        set_field(offsetof(GxmRecordState, front_stencil_state_op), default_stencil);
        set_field(offsetof(GxmRecordState, back_stencil_state_op), default_stencil);
    } else if (!two_sided) {
        set_field(offsetof(GxmRecordState, back_stencil_state_op), default_stencil);
    }
    if ((eds_mask & (EDS_DEPTH_STATE | EDS_STENCIL_STATE)) == (EDS_DEPTH_STATE | EDS_STENCIL_STATE)) {
        const SceGxmPolygonMode active_poly = back_state ? record.back_polygon_mode : record.front_polygon_mode;
        const SceGxmFragmentProgramMode active_frag = back_state ? record.back_side_fragment_program_mode : record.front_side_fragment_program_mode;
        set_field(offsetof(GxmRecordState, two_sided), SCE_GXM_TWO_SIDED_DISABLED);
        set_field(offsetof(GxmRecordState, front_polygon_mode), active_poly);
        set_field(offsetof(GxmRecordState, back_polygon_mode), SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
        set_field(offsetof(GxmRecordState, front_side_fragment_program_mode), active_frag);
        set_field(offsetof(GxmRecordState, back_side_fragment_program_mode), SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    } else if (!back_state) {
        set_field(offsetof(GxmRecordState, back_polygon_mode), SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
        set_field(offsetof(GxmRecordState, back_side_fragment_program_mode), SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    } else {
        set_field(offsetof(GxmRecordState, front_polygon_mode), SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
        set_field(offsetof(GxmRecordState, front_side_fragment_program_mode), SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    }
}

vk::CullModeFlags PipelineCache::draw_cull_mode(SceGxmCullMode guest, dsmodel::PassVariant variant) {
    vk::CullModeFlags cull_mode = translate_cull_mode(guest);
    if (variant == dsmodel::PassVariant::SplitFront)
        cull_mode |= vk::CullModeFlagBits::eBack;
    else if (variant == dsmodel::PassVariant::SplitBack)
        cull_mode |= vk::CullModeFlagBits::eFront;
    return cull_mode;
}

shader::FloatFetch PipelineCache::float_fetch(const SceGxmFragmentProgram &gxm_program, const SceGxmProgram &gxp) {
    if (!gxp.is_frag_color_used() || gxm_program.is_maskupdate || !state.features.direct_fragcolor)
        return shader::FloatFetch::Other;
    VKFragmentProgram &program = *reinterpret_cast<VKFragmentProgram *>(gxm_program.renderer_data.get());
    if (program.float_fetch == shader::FloatFetch::Unknown) {
        program.float_fetch = shader::FloatFetch::Other;
        if (!program.blending.blendEnable && program.blending.colorWriteMask && !(gxp.program_flags & SCE_GXM_PROGRAM_FLAG_OUTPUT_UNDEFINED) && !gxp.has_no_effect()) {
            // the program as it is drawn on a float surface without the copy as whole numbers. The formats of its textures say how they are
            // sampled, not what is done with the old colour: any will do.
            shader::Hints hints{};
            std::fill(std::begin(hints.vertex_textures), std::end(hints.vertex_textures), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
            std::fill(std::begin(hints.fragment_textures), std::end(hints.fragment_textures), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
            hints.color_format = SCE_GXM_COLOR_FORMAT_F16F16F16F16_ABGR;
            hints.vertex_output_mask = 0xFFFFFFFFu;
            shader::canonicalize_fragment_hints(gxp, state.features, hints, true);
            std::vector<uint32_t> spirv = load_spirv_shader(gxp, state.features, hints, false, state.shaders_path, state.shaders_log_path, fmt::format("vk{}", shader::CURRENT_VERSION), false, 0, false);
            if (shader::adds_to_fetched_colour(spirv.data(), spirv.size(), static_cast<uint32_t>(program.blending.colorWriteMask)))
                program.float_fetch = shader::FloatFetch::Adds;
            else if (shader::make_fetch_slope(spirv, static_cast<uint32_t>(program.blending.colorWriteMask)))
                program.float_fetch = shader::FloatFetch::Mixes;
        }
    }
    return program.float_fetch;
}

// The attachment rounds a colour as a program does that packs it to bytes: not one that is encoded for an sRGB attachment
bool attachment_rounds(VKState &state, const GxmRecordState &record) {
    const auto host_colour = state.colour_entry(record.color_base_format);
    return !record.is_gamma_corrected
        && (host_colour ? host_colour->format : color::translate_surface_format(record.color_base_format)) == vk::Format::eR8G8B8A8Unorm;
}

std::shared_ptr<shader::FetchLiftModule> &PipelineCache::fetch_lift_slot(const SceGxmProgram &program, const FragmentProgram &fragment_program, const shader::Hints &hints, const bool rounding_target) {
    FragmentVariantKey key(fragment_program.hash, hints, static_cast<uint32_t>(fragment_program.textures_used.to_ulong()));
    // the answers for an attachment that rounds are not those for another one
    key.flags |= rounding_target ? 1u << 31 : 0u;
    const auto found = fetch_lift_modules.find(key);
    if (found != fetch_lift_modules.end())
        return found->second;
    // the program as the pipeline runs it, with its fetch read from the subpass input (translated once, never written to the cache)
    const std::string shader_version = fmt::format("vk{}", shader::CURRENT_VERSION);
    const std::vector<uint32_t> spirv = load_spirv_shader(program, state.features, hints, false, state.shaders_path, state.shaders_log_path, shader_version, false, 0, false);
    std::shared_ptr<shader::FetchLiftModule> module;
    if (!spirv.empty())
        module = shader::FetchLiftModule::parse(spirv.data(), spirv.size());
    return fetch_lift_modules.emplace(key, std::move(module)).first->second;
}

template <typename Builder>
static vk::Pipeline acquire_or_build_gpl_lib(std::mutex &mtx, unordered_map_stable<uint64_t, CompileGate<vk::Pipeline>> &map, uint64_t key, Builder &&build_fn) {
    CompileGate<vk::Pipeline> *gate = nullptr;
    {
        std::lock_guard<std::mutex> lock(mtx);
        gate = &map.try_emplace(key).first->second;
    }
    const auto acquired = acquire_gate(*gate);
    if (acquired.status == CompileGate<vk::Pipeline>::Status::Ready)
        return acquired.value;
    if (acquired.status == CompileGate<vk::Pipeline>::Status::Failed)
        return nullptr;

    vk::Pipeline lib = nullptr;
    try {
        COMPILE_SCOPE(LibraryBuild);
        lib = build_fn();
    } catch (const vk::SystemError &e) {
        LOG_WARN("GPL library creation failed: {}", e.what());
        lib = nullptr;
    }
    if (lib)
        gate->finish(lib);
    else
        gate->fail(false);
    drop_gate_loan();
    return lib;
}

static uint64_t gpl_rp_compat_key(const RenderPassArgs &args) {
    const uint64_t parts[3] = { args.format, args.ds_format, args.has_raw_attachment };
    return XXH3_64bits(parts, sizeof(parts));
}

vk::Pipeline PipelineCache::gpl_get_vi_lib(vk::PrimitiveTopology topology, const vk::PipelineVertexInputStateCreateInfo *static_vertex_input) {
    uint64_t lib_key = static_cast<uint64_t>(topology);
    if (static_vertex_input) {
        std::vector<uint32_t> words;
        words.reserve(3 + static_vertex_input->vertexBindingDescriptionCount * 3 + static_vertex_input->vertexAttributeDescriptionCount * 4);
        words.push_back(static_cast<uint32_t>(topology));
        words.push_back(static_vertex_input->vertexBindingDescriptionCount);
        words.push_back(static_vertex_input->vertexAttributeDescriptionCount);
        for (uint32_t i = 0; i < static_vertex_input->vertexBindingDescriptionCount; i++) {
            const auto &b = static_vertex_input->pVertexBindingDescriptions[i];
            words.push_back(b.binding);
            words.push_back(b.stride);
            words.push_back(static_cast<uint32_t>(b.inputRate));
        }
        for (uint32_t i = 0; i < static_vertex_input->vertexAttributeDescriptionCount; i++) {
            const auto &a = static_vertex_input->pVertexAttributeDescriptions[i];
            words.push_back(a.location);
            words.push_back(a.binding);
            words.push_back(static_cast<uint32_t>(a.format));
            words.push_back(a.offset);
        }
        lib_key = XXH3_64bits(words.data(), words.size() * sizeof(uint32_t));
    }
    return acquire_or_build_gpl_lib(gpl_libs_mutex, gpl_vi_libs, lib_key, [&] {
        const vk::PipelineVertexInputStateCreateInfo empty_vertex_input{};
        const vk::PipelineVertexInputStateCreateInfo *vi_ptr = static_vertex_input ? static_vertex_input : &empty_vertex_input;
        const vk::PipelineInputAssemblyStateCreateInfo input_assembly{
            .topology = topology
        };
        std::vector<vk::DynamicState> dyn_states;
        if (!static_vertex_input)
            dyn_states.push_back(vk::DynamicState::eVertexInputEXT);
        dyn_states.push_back(vk::DynamicState::ePrimitiveTopologyEXT);
        vk::PipelineDynamicStateCreateInfo dynamic_info{};
        dynamic_info.setDynamicStates(dyn_states);

        const vk::GraphicsPipelineLibraryCreateInfoEXT lib_type{
            .flags = vk::GraphicsPipelineLibraryFlagBitsEXT::eVertexInputInterface,
        };
        const vk::GraphicsPipelineCreateInfo ci{
            .pNext = &lib_type,
            .flags = vk::PipelineCreateFlagBits::eLibraryKHR | vk::PipelineCreateFlagBits::eRetainLinkTimeOptimizationInfoEXT,
            .pVertexInputState = vi_ptr,
            .pInputAssemblyState = &input_assembly,
            .pDynamicState = &dynamic_info,
        };
        std::shared_lock<std::shared_mutex> cache_lock(pipeline_cache_mutex);
        const auto res = state.device.createGraphicsPipeline(pipeline_cache, ci);
        return res.result == vk::Result::eSuccess ? res.value : vk::Pipeline{};
    });
}

vk::Pipeline PipelineCache::gpl_get_vs_lib(const vk::PipelineShaderStageCreateInfo &vertex_shader, const Sha256Hash &vert_variant_hash, uint32_t vert_tex_count, vk::PolygonMode polygon_mode, bool depth_clamp, const RenderPassArgs &rp_args) {
    struct KeyData {
        Sha256Hash hash;
        uint32_t vert_tex_count;
        uint32_t polygon_mode; // the highest bit: with depth clamp
        uint64_t rp_key;
    } kd{ vert_variant_hash, vert_tex_count, static_cast<uint32_t>(polygon_mode) | (depth_clamp ? 0x80000000u : 0u), gpl_rp_compat_key(rp_args) };
    const uint64_t lib_key = XXH3_64bits(&kd, sizeof(kd));

    return acquire_or_build_gpl_lib(gpl_libs_mutex, gpl_vs_libs, lib_key, [&] {
        const vk::RenderPass compat_rp = retrieve_render_pass(
            static_cast<vk::Format>(rp_args.format), false, false, false, false, false,
            rp_args.has_raw_attachment != 0, static_cast<vk::Format>(rp_args.ds_format));
        const vk::PipelineRasterizationStateCreateInfo rasterizer{
            .depthClampEnable = depth_clamp ? VK_TRUE : VK_FALSE,
            .polygonMode = polygon_mode,
            .cullMode = vk::CullModeFlags(),
            .frontFace = vk::FrontFace::eCounterClockwise,
            .depthBiasEnable = VK_TRUE,
            .lineWidth = 1.0f,
        };
        const vk::PipelineViewportStateCreateInfo viewport{
            .viewportCount = 1,
            .scissorCount = 1,
        };
        std::vector<vk::DynamicState> dyn_states = {
            vk::DynamicState::eViewport,
            vk::DynamicState::eScissor,
            vk::DynamicState::eDepthBias,
            vk::DynamicState::eCullModeEXT,
        };
        if (state.physical_device_features.wideLines)
            dyn_states.push_back(vk::DynamicState::eLineWidth);
        vk::PipelineDynamicStateCreateInfo dynamic_info{};
        dynamic_info.setDynamicStates(dyn_states);

        const vk::GraphicsPipelineLibraryCreateInfoEXT lib_type{
            .flags = vk::GraphicsPipelineLibraryFlagBitsEXT::ePreRasterizationShaders,
        };
        const vk::GraphicsPipelineCreateInfo ci{
            .pNext = &lib_type,
            .flags = vk::PipelineCreateFlagBits::eLibraryKHR | vk::PipelineCreateFlagBits::eRetainLinkTimeOptimizationInfoEXT,
            .stageCount = 1,
            .pStages = &vertex_shader,
            .pViewportState = &viewport,
            .pRasterizationState = &rasterizer,
            .pDynamicState = &dynamic_info,
            .layout = gpl_vert_layouts[vert_tex_count],
            .renderPass = compat_rp,
            .subpass = 0,
        };
        std::shared_lock<std::shared_mutex> cache_lock(pipeline_cache_mutex);
        const auto res = state.device.createGraphicsPipeline(pipeline_cache, ci);
        return res.result == vk::Result::eSuccess ? res.value : vk::Pipeline{};
    });
}

vk::Pipeline PipelineCache::gpl_get_fs_lib(const vk::PipelineShaderStageCreateInfo *fragment_shader, const Sha256Hash &frag_variant_hash, const FragmentVariantState &variant, uint32_t frag_tex_count, vk::SampleCountFlagBits samples, bool ms_color_input, const RenderPassArgs &rp_args, const vk::PipelineDepthStencilStateCreateInfo &ds_info) {
    struct KeyData {
        Sha256Hash hash;
        uint8_t has_stage;
        uint8_t variant;
        uint8_t reserved[2];
        uint32_t frag_tex_count;
        uint32_t samples;
        uint32_t ms_color_input;
        uint64_t rp_key;
    } kd{
        fragment_shader ? frag_variant_hash : Sha256Hash{},
        static_cast<uint8_t>(fragment_shader != nullptr),
        static_cast<uint8_t>(fragment_shader ? variant.bits() : 0),
        {},
        frag_tex_count,
        static_cast<uint32_t>(samples),
        ms_color_input ? 1u : 0u,
        gpl_rp_compat_key(rp_args),
    };
    const uint64_t lib_key = XXH3_64bits(&kd, sizeof(kd));

    return acquire_or_build_gpl_lib(gpl_libs_mutex, gpl_fs_libs, lib_key, [&] {
        const vk::RenderPass compat_rp = retrieve_render_pass(
            static_cast<vk::Format>(rp_args.format), false, false, false, false, false,
            rp_args.has_raw_attachment != 0, static_cast<vk::Format>(rp_args.ds_format));
        const vk::PipelineMultisampleStateCreateInfo multisampling{
            .rasterizationSamples = samples,
            .sampleShadingEnable = ms_color_input ? VK_TRUE : VK_FALSE,
            .minSampleShading = ms_color_input ? 1.0f : 0.0f,
        };
        const std::array<vk::DynamicState, 8> dyn_states = {
            vk::DynamicState::eDepthTestEnableEXT,
            vk::DynamicState::eDepthWriteEnableEXT,
            vk::DynamicState::eDepthCompareOpEXT,
            vk::DynamicState::eStencilTestEnableEXT,
            vk::DynamicState::eStencilOpEXT,
            vk::DynamicState::eStencilCompareMask,
            vk::DynamicState::eStencilWriteMask,
            vk::DynamicState::eStencilReference,
        };
        vk::PipelineDynamicStateCreateInfo dynamic_info{};
        dynamic_info.setDynamicStates(dyn_states);

        const vk::GraphicsPipelineLibraryCreateInfoEXT lib_type{
            .flags = vk::GraphicsPipelineLibraryFlagBitsEXT::eFragmentShader,
        };
        const vk::GraphicsPipelineCreateInfo ci{
            .pNext = &lib_type,
            .flags = vk::PipelineCreateFlagBits::eLibraryKHR | vk::PipelineCreateFlagBits::eRetainLinkTimeOptimizationInfoEXT,
            .stageCount = fragment_shader ? 1u : 0u,
            .pStages = fragment_shader,
            .pMultisampleState = &multisampling,
            .pDepthStencilState = &ds_info,
            .pDynamicState = &dynamic_info,
            .layout = gpl_frag_layouts[frag_tex_count],
            .renderPass = compat_rp,
            .subpass = 0,
        };
        std::shared_lock<std::shared_mutex> cache_lock(pipeline_cache_mutex);
        const auto res = state.device.createGraphicsPipeline(pipeline_cache, ci);
        return res.result == vk::Result::eSuccess ? res.value : vk::Pipeline{};
    });
}

vk::Pipeline PipelineCache::gpl_get_fo_lib(const vk::PipelineColorBlendStateCreateInfo &color_blending, vk::SampleCountFlagBits samples, const RenderPassArgs &rp_args) {
    struct KeyData {
        uint32_t blend_flags;
        uint32_t attachment_count;
        vk::PipelineColorBlendAttachmentState attachments[2]{};
        uint32_t samples;
        uint64_t rp_key;
    } kd{};
    kd.blend_flags = static_cast<uint32_t>(color_blending.flags);
    kd.attachment_count = std::min(color_blending.attachmentCount, 2u);
    for (uint32_t i = 0; i < kd.attachment_count; i++)
        kd.attachments[i] = color_blending.pAttachments[i];
    kd.samples = static_cast<uint32_t>(samples);
    kd.rp_key = gpl_rp_compat_key(rp_args);
    const uint64_t lib_key = XXH3_64bits(&kd, sizeof(kd));

    return acquire_or_build_gpl_lib(gpl_libs_mutex, gpl_fo_libs, lib_key, [&] {
        const vk::RenderPass compat_rp = retrieve_render_pass(
            static_cast<vk::Format>(rp_args.format), false, false, false, false, false,
            rp_args.has_raw_attachment != 0, static_cast<vk::Format>(rp_args.ds_format));
        const vk::PipelineMultisampleStateCreateInfo multisampling{
            .rasterizationSamples = samples,
        };
        const vk::GraphicsPipelineLibraryCreateInfoEXT lib_type{
            .flags = vk::GraphicsPipelineLibraryFlagBitsEXT::eFragmentOutputInterface,
        };
        const vk::GraphicsPipelineCreateInfo ci{
            .pNext = &lib_type,
            .flags = vk::PipelineCreateFlagBits::eLibraryKHR | vk::PipelineCreateFlagBits::eRetainLinkTimeOptimizationInfoEXT,
            .pMultisampleState = &multisampling,
            .pColorBlendState = &color_blending,
            .renderPass = compat_rp,
            .subpass = 0,
        };
        std::shared_lock<std::shared_mutex> cache_lock(pipeline_cache_mutex);
        const auto res = state.device.createGraphicsPipeline(pipeline_cache, ci);
        return res.result == vk::Result::eSuccess ? res.value : vk::Pipeline{};
    });
}

void PipelineCache::gpl_lto_worker() {
    prewarm_set_nice(prewarm_thread_id(), prewarm_worker_nice);
    while (true) {
        GplLtoJob job{};
        {
            std::unique_lock<std::mutex> lock(gpl_lto_mutex);
            gpl_lto_cv.wait(lock, [&] { return gpl_lto_stop || !gpl_lto_queue.empty(); });
            if (gpl_lto_stop)
                return;
            job = gpl_lto_queue.front();
            gpl_lto_queue.pop_front();
        }
        try {
            const vk::PipelineLibraryCreateInfoKHR link_info{
                .libraryCount = static_cast<uint32_t>(job.libs.size()),
                .pLibraries = job.libs.data(),
            };
            const vk::GraphicsPipelineCreateInfo lto_ci{
                .pNext = &link_info,
            .flags = vk::PipelineCreateFlagBits::eLinkTimeOptimizationEXT,
            .layout = job.layout,
        };
        COMPILE_SCOPE(LtoLink);
        std::shared_lock<std::shared_mutex> cache_lock(pipeline_cache_mutex);
        const auto res = state.device.createGraphicsPipeline(pipeline_cache, lto_ci);
            if (res.result == vk::Result::eSuccess && res.value) {
                {
                    std::lock_guard<std::mutex> lock(gpl_lto_completed_mutex);
                    gpl_lto_completed.push_back({ job.key, res.value, job.store_stages });
                    gpl_lto_has_completed.store(true, std::memory_order_release);
                }
            }
        } catch (const vk::SystemError &) {
        }
    }
}

void PipelineCache::gpl_drain_completed() {
    std::vector<GplLtoResult> ready;
    {
        std::lock_guard<std::mutex> lock(gpl_lto_completed_mutex);
        ready.swap(gpl_lto_completed);
        gpl_lto_has_completed.store(false, std::memory_order_relaxed);
    }
    if (ready.empty())
        return;

    bool updated = false;
    for (const GplLtoResult &res : ready) {
        const auto it = pipelines.find(res.key);
        if (it != pipelines.end() && it->second && it->second != kPipelineCompiling && it->second != kPipelineFailed) {
            gpl_retired_pipelines.push_back(it->second);
            it->second = res.pipeline;
            if (!state.features.enable_memory_mapping) {
                std::lock_guard<std::mutex> guard(shaders_mutex);
                pipeline_store_stages.created(std::bit_cast<uint64_t>(res.pipeline), res.store_stages);
            }
            updated = true;
        } else {
            state.device.destroy(res.pipeline);
        }
    }
    if (updated) {
        for (auto &fast_key : last_pipeline_key)
            fast_key.invalidate();
    }
}

// The fragment shader's hints of a pipeline (also used by the prewarm's early fragment translation, so both name the same variant)
static shader::Hints derive_fragment_hints(const VKState &state, const shader::Hints &hints, const GxmRecordState &record, const SceGxmProgram &fragment_shader, uint32_t vertex_output_mask, uint32_t fragment_input_mask, vk::SampleCountFlagBits samples, bool raw_dropped, bool &with_raw_attachment) {
    const bool use_shader_interlock = state.features.support_shader_interlock && fragment_shader.is_frag_color_used();
    with_raw_attachment = state.features.preserve_f16_nan_as_u16 && !raw_dropped && !use_shader_interlock
        && record.color_base_format == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16 && record.color_surface.data;
    shader::Hints fragment_hints = hints;
    fragment_hints.raw_color_attachment_input = with_raw_attachment && state.features.direct_fragcolor && fragment_shader.is_frag_color_used();
    // draw() computes this from the paired GXP before queuing a pipeline.
    // Normalize against fragment_input_mask so unconsumed vertex varyings collapse to 0xFFFFFFFFu (matching cold prewarm).
    fragment_hints.vertex_output_mask = (vertex_output_mask & fragment_input_mask) | ~fragment_input_mask;
    // B140: a fetching shader of a multisampled scene reads its (multisampled) input attachment at gl_SampleID
    const bool multisampled = samples != vk::SampleCountFlagBits::e1;
    fragment_hints.ms_color_input = multisampled && state.features.direct_fragcolor && fragment_shader.is_frag_color_used();
    // the lifted fetch variant (fetch_lift.h): only a single-sampled subpass fetch without the raw attachment is lifted
    fragment_hints.fetch_as_one = hints.fetch_as_one && state.features.direct_fragcolor && fragment_shader.is_frag_color_used()
        && !fragment_hints.raw_color_attachment_input && !fragment_hints.ms_color_input;
    fragment_hints.fetch_as_blend = hints.fetch_as_blend && !fragment_hints.fetch_as_one && state.features.direct_fragcolor && fragment_shader.is_frag_color_used()
        && !fragment_hints.raw_color_attachment_input && !fragment_hints.ms_color_input;
    fragment_hints.fetch_watched = hints.fetch_watched && fragment_hints.fetch_as_blend;
    fragment_hints.fetch_slope = hints.fetch_slope && fragment_hints.fetch_as_blend;
    fragment_hints.fetch_as_zero = hints.fetch_as_zero && !fragment_hints.fetch_as_one && !fragment_hints.fetch_as_blend && state.features.direct_fragcolor && fragment_shader.is_frag_color_used()
        && !fragment_hints.raw_color_attachment_input && !fragment_hints.ms_color_input;
    fragment_hints.sampler_casts = record.sampler_casts;
    // formats that change nothing in this program must not make another module of it
    shader::canonicalize_fragment_hints(fragment_shader, state.features, fragment_hints, raw_dropped);
    return fragment_hints;
}

#if ECV_LAB_PROF && defined(__ANDROID__)
// Lab: one line per event of a shader pair (registered, built in the background, compiled for a draw); phone/pairs.py reads them
#define LAB_PAIR(...) __android_log_print(ANDROID_LOG_INFO, "ECVPAIR", __VA_ARGS__)
static double lab_ms(std::chrono::steady_clock::time_point since) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count();
}
#else
#define LAB_PAIR(...) ((void)0)
#endif

vk::Pipeline PipelineCache::compile_pipeline(SceGxmPrimitiveType type, vk::RenderPass render_pass, const SceGxmVertexProgram &vertex_program_gxm, const SceGxmFragmentProgram &fragment_program_gxm, const ProgramSource &vertex_source, const ProgramSource &fragment_source, const GxmRecordState &record, const shader::Hints &hints, MemState &mem, const PipelineDsInfo &ds, dsmodel::PassVariant variant, vk::SampleCountFlagBits samples, bool fail_on_compile_required, uint64_t lto_pipeline_key) {
    const VertexProgram &vertex_program = *vertex_program_gxm.renderer_data;
    const SceGxmProgram *gxm_fragment_shader = fragment_source.get();
    VKFragmentProgram *mutable_fragment_program = reinterpret_cast<VKFragmentProgram *>(
        fragment_program_gxm.renderer_data.get());
    const VKFragmentProgram &fragment_program = *mutable_fragment_program;
    uint32_t fragment_input_mask = fragment_program.varying_input_mask;
    if (fragment_input_mask == 0xFFFFFFFFu) {
        fragment_input_mask = fragment_varying_input_mask(*gxm_fragment_shader);
        mutable_fragment_program->varying_input_mask = fragment_input_mask;
    }

    const bool use_vids = state.use_vertex_input_dynamic_state;
    vk::PipelineVertexInputStateCreateInfo vertex_input{};
    if (!use_vids)
        // the vertex input state must be computed before shader are retrieved in case symbols are stripped
        vertex_input = get_vertex_input_state(vertex_program_gxm, mem);

    const bool use_shader_interlock = state.features.support_shader_interlock && gxm_fragment_shader->is_frag_color_used();
    bool with_raw_attachment = false;
    const shader::Hints fragment_hints = derive_fragment_hints(state, hints, record, *gxm_fragment_shader, vertex_program.varying_location_mask, fragment_input_mask, samples, ds.raw_dropped, with_raw_attachment);

    // what the blend unit gets has to be rounded
    const bool rounding_target = !fragment_program_gxm.is_maskupdate && !fragment_program.blending.blendEnable && attachment_rounds(state, record);
    const FragmentVariantState fragment_variant{
        .is_srgb = record.is_gamma_corrected,
        .mask_test = record.mask_test && !fragment_program_gxm.is_maskupdate,
        .sampler_casts = record.sampler_casts,
        .rounding_target = rounding_target,
    };
    Sha256Hash vert_variant_hash{};
    Sha256Hash frag_variant_hash{};
    const vk::PipelineShaderStageCreateInfo vertex_shader = fail_on_compile_required
        ? try_retrieve_shader(vertex_source.get(), vertex_program.hash, true, fragment_program_gxm.is_maskupdate, hints, {}, &vert_variant_hash)
        : retrieve_shader(vertex_source.get(), vertex_program.hash, true, fragment_program_gxm.is_maskupdate, mem, hints, {}, &vert_variant_hash);
    const vk::PipelineShaderStageCreateInfo fragment_shader = fail_on_compile_required
        ? try_retrieve_shader(gxm_fragment_shader, fragment_program.hash, false, fragment_program_gxm.is_maskupdate, fragment_hints, fragment_variant, &frag_variant_hash)
        : retrieve_shader(gxm_fragment_shader, fragment_program.hash, false, fragment_program_gxm.is_maskupdate, mem, fragment_hints, fragment_variant, &frag_variant_hash);
    const vk::PipelineShaderStageCreateInfo shader_stages[] = { vertex_shader, fragment_shader };
    // disable the fragment shader if gxm asks us to
    // a split draw builds one pipeline per facing: this variant carries the front or the back state of the guest
    const bool back_state = dsmodel::variant_uses_back_state(variant);
    const SceGxmFragmentProgramMode face_fragment_mode = back_state ? record.back_side_fragment_program_mode : record.front_side_fragment_program_mode;
    // a mask update program writes the mask from its fragment stage (it never has a colour effect); a masked scene tests the mask there
    const bool mask_stage = state.features.use_mask_bit && (fragment_program_gxm.is_maskupdate || record.mask_test);
    const bool is_fragment_disabled = face_fragment_mode == SCE_GXM_FRAGMENT_PROGRAM_DISABLED
        || (gxm_fragment_shader->has_no_effect() && !mask_stage);
    const uint32_t shader_stage_count = is_fragment_disabled ? 1U : 2U;
    if (!vertex_shader.module || (!is_fragment_disabled && !fragment_shader.module)) {
        if (!fail_on_compile_required)
            // a shader could not be generated: fail this pipeline instead of passing a null module to the driver
            LOG_ERROR("Pipeline skipped: shader module unavailable");
        return nullptr;
    }

    const uint32_t eds_mask = state.eds_dynamic_mask;
    const SceGxmPrimitiveType pipe_type = (eds_mask & EDS_PRIMITIVE_TOPO) ? eds_pipeline_primitive_type(type) : type;
    const vk::PipelineInputAssemblyStateCreateInfo input_assembly{
        .topology = translate_primitive(pipe_type)
    };

    const bool two_sided = (record.two_sided == SCE_GXM_TWO_SIDED_ENABLED);

    SceGxmPolygonMode face_polygon_mode = back_state ? record.back_polygon_mode : record.front_polygon_mode;
    vk::PolygonMode polygon_mode = translate_polygon_mode(face_polygon_mode);
    if (polygon_mode != vk::PolygonMode::eFill && !state.gpu_caps.fill_mode_non_solid) {
        // line/point rasterisation needs fillModeNonSolid (enabled whenever the device has it)
        LOG_WARN_ONCE("Polygon mode line/point requested but the device has no fillModeNonSolid: drawing filled");
        polygon_mode = vk::PolygonMode::eFill;
    }
    // with extended dynamic state the cull mode is set per draw (draw_cull_mode), the pipeline does not carry it
    const vk::CullModeFlags cull_mode = (eds_mask & EDS_CULL_MODE) ? vk::CullModeFlags() : draw_cull_mode(record.cull_mode, variant);

    const vk::PipelineRasterizationStateCreateInfo rasterizer{
        // only where the rasteriser would not clip in depth as the console does; the clip distances of the shader then do it all
        .depthClampEnable = record.depth_clamp && state.gpu_strategy.depth_range != DepthRangePath::VertexClamp ? VK_TRUE : VK_FALSE,
        .polygonMode = polygon_mode,
        .cullMode = cull_mode,
        // front face is always counter clockwise
        .frontFace = vk::FrontFace::eCounterClockwise,
        .depthBiasEnable = VK_TRUE,
        .lineWidth = 1.0f
    };
    // a fetching shader of a multisampled scene runs once per sample (it reads the multisampled input attachment at gl_SampleID)
    const vk::PipelineMultisampleStateCreateInfo multisampling{
        .rasterizationSamples = samples,
        .sampleShadingEnable = fragment_hints.ms_color_input ? VK_TRUE : VK_FALSE,
        .minSampleShading = fragment_hints.ms_color_input ? 1.0f : 0.0f
    };
    // depth and stencil tests are always enabled on the ps vita as there is almost no cost in doing so
    // on a tiled renderer. The tests are only off when the host format has no such aspect (device without a stencil format).
    const SceGxmDepthFunc face_depth_func = back_state ? record.back_depth_func : record.front_depth_func;
    const SceGxmDepthWriteMode face_depth_write = back_state ? record.back_depth_write_mode : record.front_depth_write_mode;
    // a mask update draw writes only the mask: its stencil function selects the value written (renderer state_set.cpp), the depth
    // and stencil buffers are neither tested nor written
    const bool mask_update = state.features.use_mask_bit && fragment_program_gxm.is_maskupdate;
    const bool dyn_depth = (eds_mask & EDS_DEPTH_STATE) != 0;
    const bool dyn_stencil = (eds_mask & EDS_STENCIL_STATE) != 0;
    const vk::StencilOpState noop_stencil{
        .failOp = vk::StencilOp::eKeep,
        .passOp = vk::StencilOp::eKeep,
        .depthFailOp = vk::StencilOp::eKeep,
        .compareOp = vk::CompareOp::eAlways
    };
    const vk::PipelineDepthStencilStateCreateInfo ds_info{
        .depthTestEnable = dyn_depth ? VK_TRUE : ((ds.depth_test && !mask_update) ? VK_TRUE : VK_FALSE),
        .depthWriteEnable = dyn_depth ? VK_TRUE : ((ds.depth_test && !mask_update && face_depth_write == SCE_GXM_DEPTH_WRITE_ENABLED) ? VK_TRUE : VK_FALSE),
        .depthCompareOp = dyn_depth ? vk::CompareOp::eLessOrEqual : (ds.depth_test ? translate_depth_func(face_depth_func) : vk::CompareOp::eAlways),
        .depthBoundsTestEnable = VK_FALSE,
        .stencilTestEnable = (!dyn_stencil && ds.stencil_test && !mask_update) ? VK_TRUE : VK_FALSE,
        .front = (dyn_stencil || !ds.stencil_test || mask_update) ? noop_stencil : convert_op_state(record.front_stencil_state_op),
        .back = (dyn_stencil || !ds.stencil_test || mask_update) ? noop_stencil : convert_op_state(two_sided ? record.back_stencil_state_op : record.front_stencil_state_op)
    };

    vk::PipelineColorBlendStateCreateInfo color_blending{};
    if (support_coherent_framebuffer_fetch)
        color_blending.flags = vk::PipelineColorBlendStateCreateFlagBits::eRasterizationOrderAttachmentAccessEXT;

    const bool frag_has_no_output = static_cast<bool>(gxm_fragment_shader->program_flags & SCE_GXM_PROGRAM_FLAG_OUTPUT_UNDEFINED);
    std::array<vk::PipelineColorBlendAttachmentState, 2> blend_attachments;
    blend_attachments[1] = vk::PipelineColorBlendAttachmentState{
        .blendEnable = VK_FALSE,
        .colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA
    };
    if (is_fragment_disabled || frag_has_no_output || use_shader_interlock || mask_update) {
        // The write mask must be empty as the lack of a fragment shader results in undefined values
        blend_attachments[0] = vk::PipelineColorBlendAttachmentState{
            .blendEnable = VK_FALSE,
            .colorWriteMask = vk::ColorComponentFlags()
        };
        blend_attachments[1].colorWriteMask = vk::ColorComponentFlags();
    } else {
        blend_attachments[0] = fragment_program.blending;
        if (hints.color_format == SCE_GXM_COLOR_FORMAT_U8_A)
            blend_attachments[0] = translate_alpha_surface_blend(blend_attachments[0]);
        // the host format of this surface cannot blend (probed, P7): the lossless format wins over the blend, see colourmodel
        const auto colour_entry = state.colour_entry(record.color_base_format);
        if (colour_entry && !colour_entry->blend_ok && blend_attachments[0].blendEnable) {
            LOG_WARN_ONCE("Blending on a {} surface is not supported by the device: drawn without blending", vk::to_string(colour_entry->format));
            blend_attachments[0].blendEnable = VK_FALSE;
        }
        if (fragment_hints.fetch_as_one) {
            // fetch_lift.h: the program outputs F (it read 1.0 for the colour) and the result is dst * F, done by the blend unit
            blend_attachments[0].blendEnable = VK_TRUE;
            blend_attachments[0].srcColorBlendFactor = vk::BlendFactor::eZero;
            blend_attachments[0].dstColorBlendFactor = vk::BlendFactor::eSrcColor;
            blend_attachments[0].colorBlendOp = vk::BlendOp::eAdd;
            blend_attachments[0].srcAlphaBlendFactor = vk::BlendFactor::eZero;
            blend_attachments[0].dstAlphaBlendFactor = vk::BlendFactor::eSrcAlpha;
            blend_attachments[0].alphaBlendOp = vk::BlendOp::eAdd;
        } else if (fragment_hints.fetch_as_blend) {
            // fetch_blend.h: the program outputs s and f, the result is s + dst * f
            blend_attachments[0].blendEnable = VK_TRUE;
            blend_attachments[0].srcColorBlendFactor = vk::BlendFactor::eOne;
            blend_attachments[0].dstColorBlendFactor = vk::BlendFactor::eSrc1Color;
            blend_attachments[0].colorBlendOp = vk::BlendOp::eAdd;
            blend_attachments[0].srcAlphaBlendFactor = vk::BlendFactor::eOne;
            blend_attachments[0].dstAlphaBlendFactor = vk::BlendFactor::eSrc1Alpha;
            blend_attachments[0].alphaBlendOp = vk::BlendOp::eAdd;
        } else if (fragment_hints.fetch_as_zero) {
            // fetch_add.h: the program outputs s (it read 0.0 for the colour), the result is s + dst
            blend_attachments[0].blendEnable = VK_TRUE;
            blend_attachments[0].srcColorBlendFactor = blend_attachments[0].dstColorBlendFactor = vk::BlendFactor::eOne;
            blend_attachments[0].srcAlphaBlendFactor = blend_attachments[0].dstAlphaBlendFactor = vk::BlendFactor::eOne;
            blend_attachments[0].colorBlendOp = blend_attachments[0].alphaBlendOp = vk::BlendOp::eAdd;
        }
    }
    color_blending.attachmentCount = with_raw_attachment ? 2 : 1;
    color_blending.pAttachments = blend_attachments.data();

    vk::PipelineLayout pipeline_layout = pipeline_layouts[vertex_program.texture_count][fragment_program.texture_count];

    // all of these can be changed at any time using the vita graphics api (like opengl)
    // Because each one can take a lot of different values, it's better to set them as dynamic
    std::vector<vk::DynamicState> dynamic_states = {
        vk::DynamicState::eViewport,
        vk::DynamicState::eScissor,
        vk::DynamicState::eStencilCompareMask,
        vk::DynamicState::eStencilReference,
        vk::DynamicState::eStencilWriteMask,
        vk::DynamicState::eDepthBias,
    };
    if (eds_mask & EDS_CULL_MODE)
        dynamic_states.push_back(vk::DynamicState::eCullModeEXT);
    if (eds_mask & EDS_PRIMITIVE_TOPO)
        dynamic_states.push_back(vk::DynamicState::ePrimitiveTopologyEXT);
    if (dyn_depth) {
        dynamic_states.push_back(vk::DynamicState::eDepthTestEnableEXT);
        dynamic_states.push_back(vk::DynamicState::eDepthWriteEnableEXT);
        dynamic_states.push_back(vk::DynamicState::eDepthCompareOpEXT);
    }
    if (dyn_stencil) {
        dynamic_states.push_back(vk::DynamicState::eStencilTestEnableEXT);
        dynamic_states.push_back(vk::DynamicState::eStencilOpEXT);
    }
    if (use_vids)
        dynamic_states.push_back(vk::DynamicState::eVertexInputEXT);
    if (state.physical_device_features.wideLines)
        dynamic_states.push_back(vk::DynamicState::eLineWidth);
    vk::PipelineDynamicStateCreateInfo dynamic_info{};
    dynamic_info.setDynamicStates(dynamic_states);

    // we still need to specify the viewport and scissor count even though they are dynamic
    vk::PipelineViewportStateCreateInfo viewport{
        .viewportCount = 1,
        .scissorCount = 1
    };

    vk::GraphicsPipelineCreateInfo pipeline_info{
        .flags = fail_on_compile_required ? vk::PipelineCreateFlagBits::eFailOnPipelineCompileRequiredEXT : vk::PipelineCreateFlags(),
        .stageCount = shader_stage_count,
        .pStages = shader_stages,
        .pVertexInputState = use_vids ? nullptr : &vertex_input,
        .pInputAssemblyState = &input_assembly,
        .pViewportState = &viewport,
        .pRasterizationState = &rasterizer,
        .pMultisampleState = &multisampling,
        .pDepthStencilState = &ds_info,
        .pColorBlendState = &color_blending,
        .pDynamicState = &dynamic_info,
        .layout = pipeline_layout,
        .renderPass = render_pass,
        .subpass = 0
    };

    // RenderPath::DynamicRendering: no VkRenderPass, the attachment formats go through VkPipelineRenderingCreateInfo (same formats the
    // render pass objects would have been created with: retrieve_render_pass)
    vk::PipelineRenderingCreateInfo rendering_info{};
    std::array<vk::Format, 2> rendering_color_formats{};
    if (state.use_dynamic_rendering) {
        const auto colour_entry = state.colour_entry(record.color_base_format);
        vk::Format color_format = colour_entry ? colour_entry->format : color::translate_surface_format(record.color_base_format);
        if (record.is_gamma_corrected && color_format == vk::Format::eR8G8B8A8Unorm)
            color_format = vk::Format::eR8G8B8A8Srgb;
        rendering_color_formats = { color_format, vk::Format::eR16G16B16A16Uint };
        rendering_info.colorAttachmentCount = with_raw_attachment ? 2 : 1;
        rendering_info.pColorAttachmentFormats = rendering_color_formats.data();
        // the depth/stencil host format of this pipeline (P5: PipelineDsInfo::format instead of state.deep_stencil_use)
        const vk::Format ds_format = ds.format;
        rendering_info.depthAttachmentFormat = vkutil::format_has_depth(ds_format) ? ds_format : vk::Format::eUndefined;
        rendering_info.stencilAttachmentFormat = vkutil::format_has_stencil(ds_format) ? ds_format : vk::Format::eUndefined;
        pipeline_info.pNext = &rendering_info;
        pipeline_info.renderPass = nullptr;
    }

    // vulkan.hpp THROWS on an error result here, so a driver refusing the pipeline used to take
    // the whole emulator down before the check below could run. Some drivers (notably Mesa/Turnip)
    // also report an internal shader-compiler rejection as ErrorOutOfHostMemory rather than a
    // specific error.
    if (state.use_graphics_pipeline_library && !fail_on_compile_required && !state.use_dynamic_rendering && samples == vk::SampleCountFlagBits::e1 && render_pass) {
        RenderPassArgs rp_args{};
        bool have_rp_args = false;
        {
            std::lock_guard<std::mutex> guard(render_pass_mutex);
            const auto found = render_pass_args.find(static_cast<VkRenderPass>(render_pass));
            if (found != render_pass_args.end() && !found->second.no_color) {
                rp_args = found->second;
                have_rp_args = true;
                if (rp_args.format != static_cast<uint32_t>(vk::Format::eR8G8B8A8Unorm))
                    last_scene_rp_args = rp_args;
            }
        }
        if (have_rp_args) {
            const vk::Pipeline vi_lib = gpl_get_vi_lib(input_assembly.topology, use_vids ? nullptr : &vertex_input);
            const vk::Pipeline vs_lib = gpl_get_vs_lib(vertex_shader, vert_variant_hash, vertex_program.texture_count, polygon_mode, rasterizer.depthClampEnable, rp_args);
            const vk::Pipeline fs_lib = gpl_get_fs_lib(
                is_fragment_disabled ? nullptr : &fragment_shader, frag_variant_hash, fragment_variant,
                fragment_program.texture_count, samples, fragment_hints.ms_color_input, rp_args, ds_info);
            const vk::Pipeline fo_lib = gpl_get_fo_lib(color_blending, samples, rp_args);
            if (vi_lib && vs_lib && fs_lib && fo_lib) {
                try {
                    const std::array<vk::Pipeline, 4> libs = { vi_lib, vs_lib, fs_lib, fo_lib };
                    const vk::PipelineLibraryCreateInfoKHR link_info{
                        .libraryCount = static_cast<uint32_t>(libs.size()),
                        .pLibraries = libs.data(),
                    };
                    const vk::PipelineCreateFlags link_flags = (lto_pipeline_key == 0)
                        ? vk::PipelineCreateFlagBits::eLinkTimeOptimizationEXT
                        : vk::PipelineCreateFlags();
                    const vk::GraphicsPipelineCreateInfo link_ci{
                        .pNext = &link_info,
                        .flags = link_flags,
                        .layout = pipeline_layout,
                    };
                    vk::ResultValue<vk::Pipeline> result(vk::Result::eErrorUnknown, nullptr);
                    {
                        std::shared_lock<std::shared_mutex> cache_lock(pipeline_cache_mutex);
                        result = state.device.createGraphicsPipeline(pipeline_cache, link_ci);
                    }
                    if (result.result == vk::Result::eSuccess && result.value) {
                        uint8_t stages = 0;
                        if (!state.features.enable_memory_mapping) {
                            std::lock_guard<std::mutex> guard(shaders_mutex);
                            if (container_writable_modules.contains(static_cast<VkShaderModule>(vertex_shader.module)))
                                stages |= buffer_store::Vertex;
                            if (!is_fragment_disabled && container_writable_modules.contains(static_cast<VkShaderModule>(fragment_shader.module)))
                                stages |= buffer_store::Fragment;
                            pipeline_store_stages.created(std::bit_cast<uint64_t>(result.value), stages);
                        }
                        if (lto_pipeline_key != 0) {
                            std::lock_guard<std::mutex> lock(gpl_lto_mutex);
                            if (!gpl_lto_stop && gpl_lto_enqueued.insert(lto_pipeline_key).second) {
                                gpl_lto_queue.push_back({ lto_pipeline_key, libs, pipeline_layout, stages });
                                gpl_lto_cv.notify_one();
                            }
                        }
                        return result.value;
                    }
                } catch (const vk::SystemError &err) {
                    LOG_WARN("GPL link failed, falling back to monolithic pipeline: {}", err.what());
                }
            }
        }
    }

    try {
        vk::ResultValue<vk::Pipeline> result(vk::Result::eErrorUnknown, nullptr);
        {
            std::shared_lock<std::shared_mutex> cache_lock(pipeline_cache_mutex);
#if ECV_LAB_PROF && defined(__ANDROID__)
            const auto lab_start = std::chrono::steady_clock::now();
            const auto lab_cpu_ms = [] { timespec t{}; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; };
            const double lab_cpu_start = lab_cpu_ms();
            const int lab_core = sched_getcpu();
#endif
            result = state.device.createGraphicsPipeline(pipeline_cache, pipeline_info);
#if ECV_LAB_PROF && defined(__ANDROID__)
            const auto &lab_blend = blend_attachments[0];
            LAB_PAIR("C f=%016llx/%llx v=%016llx/%llx ms=%.1f main=1 busy=%.1f core=%d-%d vs=%016llx fs=%016llx stages=%u spec=%u color=%08x base=%08x raw=%d blend=%d,%d,%d,%d,%d,%d,%d mask=%x pass=%llx ds=%d top=%d poly=%d cull=%u depth=%u%u%d stencil=%u",
                static_cast<unsigned long long>(program_hash_id(fragment_program.hash)), static_cast<unsigned long long>(fragment_program.blending_hash),
                static_cast<unsigned long long>(program_hash_id(vertex_program.hash)), static_cast<unsigned long long>(vertex_program_gxm.key_hash), lab_ms(lab_start), lab_cpu_ms() - lab_cpu_start, lab_core, sched_getcpu(),
                static_cast<unsigned long long>(program_hash_id(vert_variant_hash)), static_cast<unsigned long long>(program_hash_id(frag_variant_hash)), shader_stage_count, fragment_variant.bits(),
                static_cast<unsigned>(hints.color_format), static_cast<unsigned>(record.color_base_format), with_raw_attachment,
                static_cast<int>(lab_blend.blendEnable), static_cast<int>(lab_blend.srcColorBlendFactor), static_cast<int>(lab_blend.dstColorBlendFactor), static_cast<int>(lab_blend.colorBlendOp),
                static_cast<int>(lab_blend.srcAlphaBlendFactor), static_cast<int>(lab_blend.dstAlphaBlendFactor), static_cast<int>(lab_blend.alphaBlendOp), static_cast<unsigned>(lab_blend.colorWriteMask),
                static_cast<unsigned long long>(std::bit_cast<uint64_t>(render_pass)), static_cast<int>(ds.format), static_cast<int>(input_assembly.topology), static_cast<int>(polygon_mode),
                static_cast<unsigned>(cull_mode), static_cast<unsigned>(ds_info.depthTestEnable), static_cast<unsigned>(ds_info.depthWriteEnable), static_cast<int>(ds_info.depthCompareOp), static_cast<unsigned>(ds_info.stencilTestEnable));
#endif
        }
        if (result.result != vk::Result::eSuccess) {
            if (!fail_on_compile_required)
                LOG_CRITICAL("Failed to create pipeline: {}", vk::to_string(result.result));
            return nullptr;
        }

        if (!state.features.enable_memory_mapping) {
            uint8_t stages = 0;
            std::lock_guard<std::mutex> guard(shaders_mutex);
            if (container_writable_modules.contains(static_cast<VkShaderModule>(vertex_shader.module)))
                stages |= buffer_store::Vertex;
            if (!is_fragment_disabled && container_writable_modules.contains(static_cast<VkShaderModule>(fragment_shader.module)))
                stages |= buffer_store::Fragment;
            pipeline_store_stages.created(std::bit_cast<uint64_t>(result.value), stages);
        }
        return result.value;
    } catch (const vk::SystemError &err) {
        if (!fail_on_compile_required)
            LOG_CRITICAL("Failed to create pipeline: {}", err.what());
        return nullptr;
    }
}

static std::pair<uint64_t, uint64_t> compute_pipeline_key(
    const uint8_t (&prefix)[record_pipeline_len],
    SceGxmColorFormat color_format,
    uint64_t blending_hash,
    uint64_t pipe_vertex_key,
    SceGxmPrimitiveType pipe_type,
    shader::FetchLift fetch_lift,
    const PipelineDsInfo &ds_info,
    bool pipe_depth_test,
    bool pipe_stencil_test,
    dsmodel::PassVariant pipe_variant,
    vk::SampleCountFlagBits samples,
    uint64_t texture_formats,
    std::unordered_map<uint64_t, uint64_t> &pipeline_checks) {
    const XXH128_hash_t record_hash = XXH3_128bits(prefix, record_pipeline_len);
    uint64_t key = record_hash.low64;
    key = alpha_surface_pipeline_key(key, color_format);

    // the blending, vertex-layout and primitive-type parts are mixed in below with a real hash (P14: they used to be XORed in,
    // so e.g. two different blending/layout pairs with the same XOR collided onto one pipeline)
    const uint64_t parts[5] = { key, blending_hash, pipe_vertex_key, static_cast<uint64_t>(pipe_type), static_cast<uint64_t>(canonical_color_hint_key(color_format)) };
    key = XXH3_64bits(parts, sizeof(parts));
    const uint64_t check_parts[5] = { record_hash.high64, parts[1], parts[2], parts[3], parts[4] };
    uint64_t check = XXH3_64bits_withSeed(check_parts, sizeof(check_parts), 0xC2B2AE3D27D4EB4Full);
    // the lifted fetch variants (fetch_lift.h) are other pipelines of the same state
    if (fetch_lift == shader::FetchLift::Blend) {
        key = XXH3_64bits_withSeed(&key, sizeof(key), 0x71D2B8E4A35F906Dull);
        check ^= 0x2E6B90C4D7F1835Aull;
    } else if (fetch_lift == shader::FetchLift::Watched) {
        key = XXH3_64bits_withSeed(&key, sizeof(key), 0x5B8E13F7C6A2D409ull);
        check ^= 0x73D4A1E80C5F296Bull;
    } else if (fetch_lift == shader::FetchLift::Scale) {
        key = XXH3_64bits_withSeed(&key, sizeof(key), 0x4C1F7A3D9E2B5C47ull);
        check ^= 0x9A3C5E7F1B2D4F61ull;
    } else if (fetch_lift == shader::FetchLift::Add) {
        key = XXH3_64bits_withSeed(&key, sizeof(key), 0x3D9F60B2E7481AC5ull);
        check ^= 0x68E1D7034BC29F5Aull;
    } else if (fetch_lift == shader::FetchLift::Mix) {
        key = XXH3_64bits_withSeed(&key, sizeof(key), 0x86F25D1B49E7A30Cull);
        check ^= 0x1D94B7E26F038AC5ull;
    }
    // the few programs whose code depends on the texture formats
    if (texture_formats) {
        key = XXH3_64bits_withSeed(&key, sizeof(key), texture_formats);
        check ^= texture_formats;
    }
    for (int attempt = 0; attempt < 8; attempt++) {
        const auto found = pipeline_checks.find(key);
        if (found == pipeline_checks.end()) {
            pipeline_checks.emplace(key, check);
            break;
        }
        if (found->second == check)
            break;
        // same 64-bit key, different state: never hand out the other state's pipeline
        LOG_ERROR_ONCE("Pipeline key collision detected, re-keying");
        key = XXH3_64bits_withSeed(&key, sizeof(key), check);
    }

    // the render pass is chosen per scene from the depth/stencil surface: its format and which tests exist change the pipeline,
    // and so does the facing variant of a draw split by facing
    key ^= (static_cast<uint64_t>(ds_info.format) * 0x9E3779B97F4A7C15ull) ^ (static_cast<uint64_t>(pipe_depth_test) << 1) ^ (static_cast<uint64_t>(pipe_stencil_test) << 2)
        ^ (static_cast<uint64_t>(pipe_variant) * 0xC2B2AE3D27D4EB4Full);
    // B140: the sample count of the render pass the pipeline is used in
    if (samples != vk::SampleCountFlagBits::e1)
        key ^= 0x9E3779B97F4A7C15ull * static_cast<uint64_t>(samples);
    if (ds_info.raw_dropped)
        key ^= 0x5D1C7A93E4B8206Full;

    return { key, check };
}

vk::Pipeline PipelineCache::retrieve_pipeline(VKContext &context, SceGxmPrimitiveType &type, bool consider_for_async, MemState &mem, dsmodel::PassVariant variant) {
    if (gpl_lto_has_completed.load(std::memory_order_acquire))
        gpl_drain_completed();
    const GxmRecordState &record = context.record;
    // Same inputs as the previous resolved draw of this pass variant: the same ready pipeline, no hashing and no map lookups.
    // (A pipeline is only destroyed in cleanup(), which drops this.)
    SceGxmFragmentProgram &fragment_program_gxm = *record.fragment_program.get(mem);
    const VKFragmentProgram &fragment_program = *reinterpret_cast<VKFragmentProgram *>(
        fragment_program_gxm.renderer_data.get());
    SceGxmVertexProgram &vertex_program_gxm = *record.vertex_program.get(mem);
    const PipelineDsInfo ds_info{ context.ds_host_format, context.ds_depth_test, context.ds_stencil_test, context.raw_dropped };
    const vk::SampleCountFlagBits samples = context.ms_scene.active ? context.ms_scene.samples : vk::SampleCountFlagBits::e1;
    const uint32_t eds_mask = state.eds_dynamic_mask;
    const bool eds_topo = (eds_mask & EDS_PRIMITIVE_TOPO) != 0;
    const bool eds_depth = (eds_mask & EDS_DEPTH_STATE) != 0;
    const bool eds_stencil = (eds_mask & EDS_STENCIL_STATE) != 0;
    const bool eds_ds_both = eds_depth && eds_stencil;
    const SceGxmPrimitiveType pipe_type = eds_topo ? eds_pipeline_primitive_type(type) : type;
    const dsmodel::PassVariant pipe_variant = eds_ds_both ? dsmodel::PassVariant::Front : variant;
    const bool pipe_depth_test = eds_depth ? false : ds_info.depth_test;
    const bool pipe_stencil_test = eds_stencil ? false : ds_info.stencil_test;
    const bool stencil_active = pipe_stencil_test && !(state.features.use_mask_bit && fragment_program_gxm.is_maskupdate);
    const uint64_t pipe_vertex_key = state.use_vertex_input_dynamic_state ? vertex_vids_key(vertex_program_gxm) : vertex_program_gxm.key_hash;

    const uint64_t texture_formats = fragment_format_key(fragment_program.format_type_units, fragment_program.format_count_units, fragment_program.format_range_units, context.shader_hints.fragment_textures);

    alignas(GxmRecordState) uint8_t prefix[record_pipeline_len];
    canonicalize_pipeline_record(prefix, record, eds_mask, variant, stencil_active);

    PipelineFastKey<vk::Pipeline> &fast_key = last_pipeline_key[static_cast<size_t>(variant) & 3];
    const PipelineFastKey<vk::Pipeline>::Extra fast_extra{
        .fragment_program = record.fragment_program.address(),
        .vertex_program = state.use_vertex_input_dynamic_state ? 0 : record.vertex_program.address(),
        .blending_hash = fragment_program.blending_hash,
        .key_hash = pipe_vertex_key,
        .type = static_cast<uint64_t>(pipe_type),
        .variant = static_cast<uint64_t>(pipe_variant) | (static_cast<uint64_t>(context.fetch_lift) << 8),
        .color_format = static_cast<uint64_t>(canonical_color_hint_key(record.color_surface.colorFormat)),
        .ds_format = static_cast<uint64_t>(ds_info.format),
        .ds_tests = (pipe_depth_test ? 1u : 0u) | (pipe_stencil_test ? 2u : 0u) | (ds_info.raw_dropped ? 4u : 0u),
        .samples = static_cast<uint64_t>(samples),
        .texture_formats = texture_formats,
    };
    if (fast_key.matches(prefix, record_pipeline_len, 0, 0, fast_extra))
        return fast_key.pipeline();

    // get the hash of the current context
    // the pipeline identity: the canonicalized record prefix plus non-dynamic state fields
    const auto [key, check] = compute_pipeline_key(
        prefix, record.color_surface.colorFormat, fragment_program.blending_hash, pipe_vertex_key,
        pipe_type, context.fetch_lift, ds_info, pipe_depth_test, pipe_stencil_test, pipe_variant, samples, texture_formats, pipeline_checks);

    // if the pipeline is in the pipeline cache, we can expect its creation time to be almost instantaneous
    bool already_in_cache = false;

    auto it = pipelines.find(key);
    if (it != pipelines.end()) {
        if (it->second != nullptr) {
            if (it->second == kPipelineCompiling)
                // pipeline is still compiling
                return nullptr;
            else if (it->second == kPipelineFailed) {
                // the driver already rejected this one, don't try again
#if ECV_ORACLE
                ecv::oracle::gpu::pipe_note(2);
#endif
                return nullptr;
            }
            else {
                fast_key.store(prefix, record_pipeline_len, 0, 0, fast_extra, it->second);
                return it->second;
            }
        }
        already_in_cache = true;
    } else {
        // the pipeline hash was not in the cache;
        it = pipelines.insert({ key, kPipelineCompiling }).first;
    }

    // get the correct renderpass here
    const auto vertex_source = capture_program_source(vertex_program_gxm, mem);
    const auto fragment_source = capture_program_source(fragment_program_gxm, mem);
    const SceGxmProgram *gxm_fragment_shader = fragment_source.get();
    const bool use_shader_interlock = state.features.support_shader_interlock && gxm_fragment_shader->is_frag_color_used();
    const vk::RenderPass render_pass = use_shader_interlock ? context.current_shader_interlock_pass : context.current_render_pass;
    // update the shader hints
    context.shader_hints.color_format = record.color_surface.colorFormat;
    set_vertex_hints(context.shader_hints, vertex_program_gxm, state.features.enable_memory_mapping);
    context.shader_hints.fetch_as_one = context.fetch_lift == shader::FetchLift::Scale;
    context.shader_hints.fetch_as_zero = context.fetch_lift == shader::FetchLift::Add;
    context.shader_hints.fetch_watched = context.fetch_lift == shader::FetchLift::Watched;
    context.shader_hints.fetch_slope = context.fetch_lift == shader::FetchLift::Mix;
    context.shader_hints.fetch_as_blend = context.shader_hints.fetch_watched || context.shader_hints.fetch_slope || context.fetch_lift == shader::FetchLift::Blend;

    // A draw skipped while its pipeline compiles is lost for good unless its target is drawn again: only a colour surface that is
    // redrawn continually (can_use_deferred_compilation, surface_cache.cpp) may skip it. A new or rarely rendered target (a one-shot
    // render to texture: shadow / cube / UI atlas) or one already in the loaded VkPipelineCache compiles synchronously.
    const bool sync_window = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()
        < sync_compile_until_ns.load(std::memory_order_acquire);
    const bool compile_pipeline_async = consider_for_async && use_async_compilation && !sync_window && can_use_deferred_compilation && !already_in_cache;

    // First use of this key in the session: the background prewarm may have created it already, or be creating it right now
    // (never twice). Its entry is used only when its state is byte-identical to this draw's, so it is the pipeline this draw
    // would have created.
    {
        PrewarmEntry entry;
        if (state.persist_shader_cache && make_prewarm_entry(entry, key, check, type, render_pass, vertex_program_gxm, fragment_program_gxm, record, context.shader_hints, ds_info, variant, samples)) {
            COMPILE_TIMER(wait_timer);
            const auto claim = prewarm.claim(key, check, entry.state, !compile_pipeline_async, [&](uint64_t worker) {
                prewarm_lend_priority(worker);
                COMPILE_TIMER_BEGIN(wait_timer, CompileEvent::PrewarmWait);
            });
            COMPILE_TIMER_END(wait_timer);
            if (claim.kind == PrewarmScheduler::Claim::Running) {
                // skippable draw: like an async compile, it is drawn once the worker is done
                if (!already_in_cache)
                    pipelines.erase(it);
                return nullptr;
            }
            if (claim.kind == PrewarmScheduler::Claim::Mismatch && claim.handle)
                destroy_pipeline(std::bit_cast<vk::Pipeline>(claim.handle));
            prewarm_note_use(std::move(entry), claim.kind == PrewarmScheduler::Claim::NotListed);
            if (claim.kind == PrewarmScheduler::Claim::Ready) {
                it->second = std::bit_cast<vk::Pipeline>(claim.handle);
                fast_key.store(prefix, record_pipeline_len, 0, 0, fast_extra, it->second);
                return it->second;
            }
        } else {
            std::lock_guard<std::mutex> guard(prewarm_list_mutex);
            prewarm_unrecorded++;
        }
    }

    if (compile_pipeline_async && state.use_pipeline_cache_control) {
        COMPILE_SCOPE(CacheProbe);
        if (const vk::Pipeline fast_hit = compile_pipeline(pipe_type, render_pass, vertex_program_gxm, fragment_program_gxm, vertex_source, fragment_source, record, context.shader_hints, mem, ds_info, variant, samples, true)) {
            renderer::shader_cache_stats().pipelines_cached++;
            it->second = fast_hit;
            fast_key.store(prefix, record_pipeline_len, 0, 0, fast_extra, fast_hit);
            return fast_hit;
        }
    }

    if (compile_pipeline_async) {
        // create the pipeline compile request
        CompileRequest *request = new CompileRequest;
        *request = {
            .pipeline = &it->second,
            .type = pipe_type,
            .render_pass = render_pass,
            .vertex_program_gxm = &vertex_program_gxm,
            .fragment_program_gxm = &fragment_program_gxm,
            .vertex_source = vertex_source,
            .fragment_source = fragment_source,
            .hints = context.shader_hints,
            .ds = ds_info,
            .variant = variant,
            .samples = samples,
            .record = record,
            .already_in_cache = already_in_cache
        };
        it->second = kPipelineCompiling;

        // we must not delete these programs until the worker is done
        vertex_program_gxm.compile_threads_on.fetch_add(1, std::memory_order_relaxed);
        fragment_program_gxm.compile_threads_on.fetch_add(1, std::memory_order_relaxed);

        pipeline_compile_queue.enqueue(pipeline_compile_queue_token, request);
        prepared_work::begin(); // queued: ended by the worker
#if ECV_LAB_PROF
        ecv::oracle::prof::pipe(ecv::oracle::prof::PK_COMPILE_ASYNC, 0, vertex_program_gxm.key_hash, fragment_program.blending_hash);
#endif

        return nullptr;
    } else {
        // can't wait, compile it right now
#if ECV_LAB_PROF
        const uint64_t prof_t0 = ecv::oracle::prof::on() ? ecv::oracle::prof::now_ns() : 0;
#endif
        vk::Pipeline result;
        {
            COMPILE_SCOPE(SyncCompile);
            prepared_work::Scope preparing(prepared_work::Kind::Pipeline);
            const PrewarmWorkers::Hold hold(prewarm_workers);
            settle_pair(vertex_program_gxm, fragment_program_gxm);
            result = compile_pipeline(pipe_type, render_pass, vertex_program_gxm, fragment_program_gxm, vertex_source, fragment_source, record, context.shader_hints, mem, ds_info, variant, samples, false, key);
        }
#if ECV_LAB_PROF
        if (prof_t0)
            ecv::oracle::prof::pipe(ecv::oracle::prof::PK_COMPILE_SYNC, ecv::oracle::prof::now_ns() - prof_t0, vertex_program_gxm.key_hash, fragment_program.blending_hash);
#endif

        const auto time_s = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        next_pipeline_cache_save = time_s + pipeline_cache_save_delay;

        if (!already_in_cache)
            state.shaders_count_compiled++;
        (already_in_cache ? renderer::shader_cache_stats().pipelines_cached : renderer::shader_cache_stats().pipelines_compiled)++;

#if ECV_ORACLE
        if (!result)
            ecv::oracle::gpu::pipe_note(3);
#endif
        it->second = result ? result : kPipelineFailed;
        if (result)
            fast_key.store(prefix, record_pipeline_len, 0, 0, fast_extra, result);

        return result;
    }
}

vk::ShaderModule PipelineCache::load_cached_shader_module(const Sha256Hash &hash) {
    if (!fs_utils::is_there(state.shaders_path) || fs_utils::is_empty(state.shaders_path))
        return nullptr;

    Sha256Hash shader_hash;
    memcpy(shader_hash.data(), hash.data(), sizeof(Sha256Hash));
    const std::string shader_file_name = fmt::format("vk{}-{}.spv", shader::CURRENT_VERSION, hex_string(shader_hash));
    const std::vector<uint32_t> source = renderer::pre_load_shader_spirv(state.shaders_path / shader_file_name, renderer::shader_cache_key(state));

    if (source.empty())
        return nullptr;

    vk::ShaderModuleCreateInfo shader_info{
        .codeSize = sizeof(uint32_t) * source.size(),
        .pCode = source.data()
    };

    const vk::ShaderModule module = state.device.createShaderModule(shader_info);
    note_module_stores(module, source.data(), source.size());
    return module;
}

void PipelineCache::note_module_stores(vk::ShaderModule module, const uint32_t *words, size_t count) {
    // with memory mapping the guest buffers are reached through device addresses and the container does not exist
    if (state.features.enable_memory_mapping || !module || !buffer_store::spirv_has_writable_storage_buffer(words, count))
        return;
    std::lock_guard<std::mutex> guard(shaders_mutex);
    container_writable_modules.insert(static_cast<VkShaderModule>(module));
}

uint8_t PipelineCache::pipeline_buffer_stores(vk::Pipeline pipeline) {
    if (state.features.enable_memory_mapping || !pipeline)
        return 0;
    std::lock_guard<std::mutex> guard(shaders_mutex);
    return pipeline_store_stages.stages(std::bit_cast<uint64_t>(pipeline));
}

void PipelineCache::destroy_pipeline(vk::Pipeline pipeline) {
    if (!pipeline)
        return;
    {
        std::lock_guard<std::mutex> guard(shaders_mutex);
        pipeline_store_stages.destroyed(std::bit_cast<uint64_t>(pipeline));
    }
    state.device.destroy(pipeline);
}

vk::ShaderModule PipelineCache::precompile_shader(const Sha256Hash &hash) {
    // the prewarm threads make pipelines with the same shaders at the same time
    CompileGate<vk::ShaderModule> *gate;
    {
        std::lock_guard<std::mutex> guard(shaders_mutex);
        gate = &shaders.try_emplace(hash).first->second;
    }
    const auto acquired = acquire_gate(*gate);
    if (acquired.status != CompileGate<vk::ShaderModule>::Status::Owner)
        return acquired.value;
    return renderer::fill_gate(
        *gate, [&] { return load_cached_shader_module(hash); }, [&](const std::exception &e) { LOG_ERROR("Could not load the cached shader {}: {}", hex_string(hash), e.what()); });
}

// ---------------------------------------------------------------------------------------------------------
// Pipeline prewarm (renderer/pipeline_prewarm.h)

uint32_t vertex_varying_location_mask(const SceGxmProgram &vertex_program) {
    static constexpr struct {
        SceGxmVertexProgramOutputs vo;
        int location;
    } vo_locations[] = {
        { SCE_GXM_VERTEX_PROGRAM_OUTPUT_POSITION, 0 }, { SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR0, 1 },
        { SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR1, 2 }, { SCE_GXM_VERTEX_PROGRAM_OUTPUT_FOG, 3 },
        { SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD0, 4 }, { SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD1, 5 },
        { SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD2, 6 }, { SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD3, 7 },
        { SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD4, 8 }, { SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD5, 9 },
        { SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD6, 10 }, { SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD7, 11 },
        { SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD8, 12 }, { SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD9, 13 },
        { SCE_GXM_VERTEX_PROGRAM_OUTPUT_PSIZE, 14 }
    };
    const SceGxmVertexProgramOutputs vo_mask = gxp::get_vertex_outputs(vertex_program);
    uint32_t written_mask = 0;
    for (const auto &e : vo_locations)
        if (vo_mask & e.vo)
            written_mask |= 1u << e.location;
    return written_mask;
}

uint32_t fragment_varying_input_mask(const SceGxmProgram &fragment_program) {
    const auto *varyings = fragment_program.vertex_varyings();
    if (!varyings)
        return 0;
    const auto *desc = varyings->frag_attribute_descriptor();
    uint32_t read_mask = 0;
    for (size_t i = 0; i < varyings->varyings_count; ++i, ++desc) {
        if ((desc->attribute_info & 0x4000F000u) != 0xF000u) {
            const uint32_t input_id = desc->attribute_info & 0x4000F000u;
            if (input_id != 0xD000u) {
                uint32_t loc = 32u;
                if (input_id & 0x40000000u)
                    loc = 0u;
                else if (input_id == 0xA000u)
                    loc = 1u;
                else if (input_id == 0xB000u)
                    loc = 2u;
                else if (input_id == 0xC000u)
                    loc = 3u;
                else if (input_id <= 0x9000u)
                    loc = 4u + (input_id >> 12);
                if (loc < 32u)
                    read_mask |= 1u << loc;
            }
        }
        const uint32_t tex_coord = desc->attribute_info & 0x40Fu;
        if (tex_coord != 0xFu && tex_coord != 0x400u && tex_coord < 10u)
            read_mask |= 1u << (4u + tex_coord);
    }
    return read_mask;
}

namespace {
// Identity of a program object as a pipeline sees it: what retrieve_pipeline mixes into the key, plus the program hash.
uint64_t prewarm_vertex_id(const SceGxmVertexProgram &program) {
    uint8_t bytes[sizeof(Sha256Hash) + sizeof(uint64_t)];
    std::memcpy(bytes, program.renderer_data->hash.data(), sizeof(Sha256Hash));
    std::memcpy(bytes + sizeof(Sha256Hash), &program.key_hash, sizeof(uint64_t));
    return XXH3_64bits(bytes, sizeof(bytes));
}

uint64_t prewarm_fragment_id(const SceGxmFragmentProgram &program) {
    const auto &data = *reinterpret_cast<const VKFragmentProgram *>(program.renderer_data.get());
    uint8_t bytes[sizeof(Sha256Hash) + sizeof(uint64_t) + 1];
    std::memcpy(bytes, data.hash.data(), sizeof(Sha256Hash));
    std::memcpy(bytes + sizeof(Sha256Hash), &data.blending_hash, sizeof(uint64_t));
    bytes[sizeof(bytes) - 1] = program.is_maskupdate ? 1 : 0;
    return XXH3_64bits(bytes, sizeof(bytes));
}

// An entry's state: every input of compile_pipeline that is not one of the two program objects, in a fixed little-endian
// layout (record prefix bytes, then 53 u32 fields). Unused texture slots are zeroed: the shaders do not read them.
constexpr uint32_t prewarm_state_u32_count = 53;
// bump when the code below reads the same state differently (the layout itself is in ECV_PIPELINE_RECIPE_HASH)
constexpr uint64_t prewarm_recipe_version = 11;
constexpr uint32_t prewarm_state_size = static_cast<uint32_t>(record_pipeline_len) + 4 * prewarm_state_u32_count;

struct PrewarmRecipe {
    GxmRecordState record{};
    SceGxmPrimitiveType type{};
    dsmodel::PassVariant variant = dsmodel::PassVariant::Front;
    vk::SampleCountFlagBits samples = vk::SampleCountFlagBits::e1;
    PipelineDsInfo ds;
    bool has_pass = false;
    RenderPassArgs pass;
    shader::Hints hints{};
    bool fragment_maskupdate = false;
    uint32_t vertex_output_mask = 0xFFFFFFFFu;
};

void put_u32(std::vector<uint8_t> &out, uint32_t v) {
    for (int i = 0; i < 4; i++)
        out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

bool parse_prewarm_recipe(const std::vector<uint8_t> &state, PrewarmRecipe &r) {
    if (state.size() != prewarm_state_size)
        return false;
    std::memcpy(static_cast<void *>(&r.record), state.data(), record_pipeline_len);
    const uint8_t *p = state.data() + record_pipeline_len;
    const auto u32 = [&] {
        const uint32_t v = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
        p += 4;
        return v;
    };
    r.record.color_surface.colorFormat = static_cast<SceGxmColorFormat>(u32());
    // compile_pipeline only asks whether the colour surface is backed by memory
    r.record.color_surface.data = Ptr<void>(u32() ? 1u : 0u);
    r.type = static_cast<SceGxmPrimitiveType>(u32());
    r.variant = static_cast<dsmodel::PassVariant>(u32());
    r.samples = static_cast<vk::SampleCountFlagBits>(u32());
    r.ds.format = static_cast<vk::Format>(u32());
    const uint32_t depth_and_raw = u32();
    r.ds.depth_test = (depth_and_raw & 1) != 0;
    r.ds.raw_dropped = (depth_and_raw & 2) != 0; // (0 in the lists made before it could be)
    r.ds.stencil_test = u32() != 0;
    r.has_pass = u32() != 0;
    r.pass.format = u32();
    r.pass.ds_format = u32();
    r.pass.depth_load = static_cast<uint8_t>(u32());
    r.pass.stencil_load = static_cast<uint8_t>(u32());
    r.pass.force_store = static_cast<uint8_t>(u32());
    r.pass.is_color_transient = static_cast<uint8_t>(u32());
    r.pass.no_color = static_cast<uint8_t>(u32());
    r.pass.has_raw_attachment = static_cast<uint8_t>(u32());
    r.hints.color_format = static_cast<SceGxmColorFormat>(u32());
    for (auto &t : r.hints.vertex_textures)
        t = static_cast<SceGxmTextureFormat>(u32());
    for (auto &t : r.hints.fragment_textures)
        t = static_cast<SceGxmTextureFormat>(u32());
    r.fragment_maskupdate = u32() != 0;
    r.vertex_output_mask = u32();
    const uint32_t lift = u32();
    r.hints.fetch_as_one = lift == static_cast<uint32_t>(shader::FetchLift::Scale);
    r.hints.fetch_as_zero = lift == static_cast<uint32_t>(shader::FetchLift::Add);
    r.hints.fetch_watched = lift == static_cast<uint32_t>(shader::FetchLift::Watched);
    r.hints.fetch_slope = lift == static_cast<uint32_t>(shader::FetchLift::Mix);
    r.hints.fetch_as_blend = r.hints.fetch_watched || r.hints.fetch_slope || lift == static_cast<uint32_t>(shader::FetchLift::Blend);
    return p == state.data() + state.size();
}

const std::vector<SceGxmVertexAttribute> no_attributes;

template <typename Program>
bool prewarm_unregister(std::unordered_map<uint64_t, std::vector<Program *>> &map, uint64_t id, Program *program) {
    const auto it = map.find(id);
    if (it == map.end())
        return false;
    auto &list = it->second;
    const auto found = std::find(list.begin(), list.end(), program);
    if (found == list.end())
        return false;
    list.erase(found);
    if (list.empty())
        map.erase(it);
    return true;
}
} // namespace

bool PipelineCache::make_prewarm_entry(PrewarmEntry &entry, uint64_t key, uint64_t check, SceGxmPrimitiveType type, vk::RenderPass render_pass, const SceGxmVertexProgram &vertex_program_gxm, const SceGxmFragmentProgram &fragment_program_gxm, const GxmRecordState &record, const shader::Hints &hints, const PipelineDsInfo &ds, dsmodel::PassVariant variant, vk::SampleCountFlagBits samples) {
    RenderPassArgs pass{};
    if (render_pass) {
        std::lock_guard<std::mutex> guard(render_pass_mutex);
        const auto found = render_pass_args.find(static_cast<VkRenderPass>(render_pass));
        // a pass made elsewhere (MSAA scenes) cannot be asked for again
        if (found == render_pass_args.end())
            return false;
        pass = found->second;
    }
    const VertexProgram &vertex_program = *vertex_program_gxm.renderer_data;
    const FragmentProgram &fragment_program = *fragment_program_gxm.renderer_data;

    const uint32_t eds_mask = state.eds_dynamic_mask;
    const SceGxmPrimitiveType pipe_type = (eds_mask & EDS_PRIMITIVE_TOPO) ? eds_pipeline_primitive_type(type) : type;
    const dsmodel::PassVariant pipe_variant = ((eds_mask & (EDS_DEPTH_STATE | EDS_STENCIL_STATE)) == (EDS_DEPTH_STATE | EDS_STENCIL_STATE)) ? dsmodel::PassVariant::Front : variant;
    const bool pipe_depth_test = (eds_mask & EDS_DEPTH_STATE) ? false : ds.depth_test;
    const bool pipe_stencil_test = (eds_mask & EDS_STENCIL_STATE) ? false : ds.stencil_test;
    const bool stencil_active = pipe_stencil_test && !(state.features.use_mask_bit && fragment_program_gxm.is_maskupdate);

    entry.key = key;
    entry.check = check;
    entry.vertex_id = prewarm_vertex_id(vertex_program_gxm);
    entry.fragment_id = prewarm_fragment_id(fragment_program_gxm);
    std::vector<uint8_t> &out = entry.state;
    out.clear();
    out.reserve(prewarm_state_size);
    out.resize(record_pipeline_len);
    alignas(GxmRecordState) uint8_t prefix[record_pipeline_len];
    canonicalize_pipeline_record(prefix, record, eds_mask, variant, stencil_active);
    std::memcpy(out.data(), prefix, record_pipeline_len);
    put_u32(out, canonical_color_hint_key(record.color_surface.colorFormat));
    put_u32(out, record.color_surface.data ? 1 : 0);
    put_u32(out, static_cast<uint32_t>(pipe_type));
    put_u32(out, static_cast<uint32_t>(pipe_variant));
    put_u32(out, static_cast<uint32_t>(samples));
    put_u32(out, static_cast<uint32_t>(ds.format));
    put_u32(out, (pipe_depth_test ? 1 : 0) | (ds.raw_dropped ? 2 : 0));
    put_u32(out, pipe_stencil_test ? 1 : 0);
    put_u32(out, render_pass ? 1 : 0);
    put_u32(out, pass.format);
    put_u32(out, pass.ds_format);
    put_u32(out, pass.depth_load);
    put_u32(out, pass.stencil_load);
    put_u32(out, pass.force_store);
    put_u32(out, pass.is_color_transient);
    put_u32(out, pass.no_color);
    put_u32(out, pass.has_raw_attachment);
    put_u32(out, canonical_color_hint_key(hints.color_format));
    for (uint32_t i = 0; i < SCE_GXM_MAX_TEXTURE_UNITS; i++)
        put_u32(out, vertex_program.textures_used[i] ? static_cast<uint32_t>(hints.vertex_textures[i]) : 0);
    for (uint32_t i = 0; i < SCE_GXM_MAX_TEXTURE_UNITS; i++)
        put_u32(out, fragment_program.textures_used[i] ? static_cast<uint32_t>(shader::canonical_texture_format(hints.fragment_textures[i], (fragment_program.format_type_units >> i) & 1, (fragment_program.format_count_units >> i) & 1, (fragment_program.format_range_units >> i) & 1)) : 0);
    put_u32(out, fragment_program_gxm.is_maskupdate ? 1 : 0);
    put_u32(out, vertex_program.varying_location_mask);
    put_u32(out, static_cast<uint32_t>(hints.fetch_as_one ? shader::FetchLift::Scale : hints.fetch_as_zero ? shader::FetchLift::Add : hints.fetch_watched ? shader::FetchLift::Watched : hints.fetch_slope ? shader::FetchLift::Mix : hints.fetch_as_blend ? shader::FetchLift::Blend : shader::FetchLift::None));
    assert(out.size() == prewarm_state_size);
    if (render_pass && !pass.no_color && !pass.is_color_transient && samples == vk::SampleCountFlagBits::e1
        && note_pair_target(fragment_program_gxm, record, ds, pass) && !state.use_graphics_pipeline_library) {
        for (const PrewarmPairs::Pair &pair : prewarm_pairs.built())
            prewarm_workers.enqueue({ .kind = PrewarmJob::Kind::Pair, .program_id = pair.fragment_id, .from_list = false, .vertex_id = pair.vertex_id, .further_surface = true });
    }
    return true;
}

namespace {
// The register format the program's output has: named by the game, or declared in the program
SceGxmOutputRegisterFormat pair_output_format(const FragmentProgram &program, const SceGxmProgram *gxp) {
    if (program.output_format != SCE_GXM_OUTPUT_REGISTER_FORMAT_DECLARED || !gxp || !gxp->vertex_varyings())
        return program.output_format;
    const uint8_t count = gxp->get_fragment_output_component_count();
    switch (gxp->get_fragment_output_type()) {
    case SCE_GXM_PARAMETER_TYPE_F16:
        return count > 2 ? SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4 : SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF2;
    case SCE_GXM_PARAMETER_TYPE_F32:
        return count > 1 ? SCE_GXM_OUTPUT_REGISTER_FORMAT_FLOAT2 : SCE_GXM_OUTPUT_REGISTER_FORMAT_FLOAT;
    default:
        return SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4;
    }
}
} // namespace

bool PipelineCache::note_pair_target(const SceGxmFragmentProgram &program, const GxmRecordState &record, const PipelineDsInfo &ds, const RenderPassArgs &pass) {
    if (!state.mem || program.is_maskupdate)
        return false;
    const auto format = static_cast<size_t>(pair_output_format(*program.renderer_data, renderer::get_program(program, *state.mem)));
    std::lock_guard<std::mutex> guard(pair_targets_mutex);
    if (format >= pair_targets.size())
        return false;
    std::vector<PairTarget> &targets = pair_targets[format];
    for (PairTarget &target : targets) {
        // what the shaders depend on; the driver reuses its code across all other pass state
        if (canonical_color_hint_key(target.color_format) == canonical_color_hint_key(record.color_surface.colorFormat) && target.gamma == record.is_gamma_corrected
            && target.mask_test == record.mask_test && target.pass.format == pass.format && target.pass.has_raw_attachment == pass.has_raw_attachment
            && target.ds.raw_dropped == ds.raw_dropped) {
            return ++target.uses == further_target_evidence;
        }
    }
    if (targets.size() < 16)
        targets.push_back({ record.color_surface.colorFormat, record.is_gamma_corrected, record.mask_test, ds, pass, 1 });
    return false;
}

uint64_t PipelineCache::pair_target_key(const PrewarmPairs::Pair &pair, const PairTarget &target) {
    const uint64_t flags = (target.pass.has_raw_attachment ? 1u : 0u) | (target.gamma ? 2u : 0u) | (target.mask_test ? 4u : 0u) | (target.ds.raw_dropped ? 8u : 0u);
    const std::array<uint64_t, 5> parts{ pair.fragment_id, pair.vertex_id, canonical_color_hint_key(target.color_format), target.pass.format, flags };
    return XXH3_64bits(parts.data(), sizeof(parts));
}

PipelineCache::PairTarget PipelineCache::assumed_pair_target(const SceGxmFragmentProgram &program) {
    const SceGxmOutputRegisterFormat format = pair_output_format(*program.renderer_data, renderer::get_program(program, *state.mem));
    PairTarget target;
    switch (format) {
    case SCE_GXM_OUTPUT_REGISTER_FORMAT_CHAR4:
        target.color_format = SCE_GXM_COLOR_FORMAT_S8S8S8S8_ABGR;
        break;
    case SCE_GXM_OUTPUT_REGISTER_FORMAT_USHORT2:
        target.color_format = static_cast<SceGxmColorFormat>(SCE_GXM_COLOR_BASE_FORMAT_U16U16);
        break;
    case SCE_GXM_OUTPUT_REGISTER_FORMAT_SHORT2:
        target.color_format = static_cast<SceGxmColorFormat>(SCE_GXM_COLOR_BASE_FORMAT_S16S16);
        break;
    case SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4:
        target.color_format = static_cast<SceGxmColorFormat>(SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16);
        break;
    case SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF2:
        target.color_format = static_cast<SceGxmColorFormat>(SCE_GXM_COLOR_BASE_FORMAT_F16F16);
        break;
    case SCE_GXM_OUTPUT_REGISTER_FORMAT_FLOAT2:
        target.color_format = static_cast<SceGxmColorFormat>(SCE_GXM_COLOR_BASE_FORMAT_F32F32);
        break;
    case SCE_GXM_OUTPUT_REGISTER_FORMAT_FLOAT:
        target.color_format = static_cast<SceGxmColorFormat>(SCE_GXM_COLOR_BASE_FORMAT_F32);
        break;
    default:
        break;
    }
    const SceGxmColorBaseFormat base = gxm::get_base_format(target.color_format);
    {
        // What the session has drawn such programs to. Menus come first and may use another surface than the scenes the game loads next,
        // so the surface the named register format is made for only gives way to clear evidence.
        std::lock_guard<std::mutex> guard(pair_targets_mutex);
        if (static_cast<size_t>(format) < pair_targets.size()) {
            const std::vector<PairTarget> &targets = pair_targets[format];
            const auto own_surface = [&](const PairTarget &seen) { return gxm::get_base_format(seen.color_format) == base; };
            const auto most_used = std::ranges::max_element(targets, {}, &PairTarget::uses);
            const auto own = std::ranges::max_element(targets, {}, [&](const PairTarget &seen) { return own_surface(seen) ? seen.uses + 1 : 0; });
            const bool named = program.renderer_data->output_format != SCE_GXM_OUTPUT_REGISTER_FORMAT_DECLARED;
            if (most_used != targets.end() && (!named || own_surface(*most_used) || most_used->uses >= pair_target_evidence + (own_surface(*own) ? own->uses : 0)))
                return *most_used;
            if (own != targets.end() && own_surface(*own))
                return *own;
        }
    }
    const auto entry = state.colour_entry(base);
    target.ds.format = state.deep_stencil_use;
    // the scenes with most of the programs blend something: their F16 surface has no second copy
    target.ds.raw_dropped = state.features.preserve_f16_nan_as_u16 && base == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16;
    target.pass = RenderPassArgs{
        .format = static_cast<uint32_t>(entry ? entry->format : color::translate_surface_format(base)),
        .ds_format = static_cast<uint32_t>(state.deep_stencil_use),
        .depth_load = true,
        .stencil_load = true,
        .force_store = true,
    };
    return target;
}

std::optional<PipelineCache::PairTarget> PipelineCache::next_pair_target(const SceGxmFragmentProgram &program, const PrewarmPairs::Pair &pair, bool take) {
    const auto format = static_cast<size_t>(pair_output_format(*program.renderer_data, renderer::get_program(program, *state.mem)));
    std::lock_guard<std::mutex> guard(pair_targets_mutex);
    if (format >= pair_targets.size())
        return std::nullopt;
    const PairTarget *best = nullptr;
    for (const PairTarget &target : pair_targets[format])
        if (target.uses >= further_target_evidence && (!best || target.uses > best->uses) && !pair_targets_built.contains(pair_target_key(pair, target)))
            best = &target;
    if (!best)
        return std::nullopt;
    if (take)
        pair_targets_built.insert(pair_target_key(pair, *best));
    return *best;
}

void PipelineCache::settle_pair(const SceGxmVertexProgram &vertex_program, const SceGxmFragmentProgram &fragment_program) {
    if (state.use_graphics_pipeline_library)
        return;
    const PrewarmPairs::Pair pair{ prewarm_fragment_id(fragment_program), prewarm_vertex_id(vertex_program) };
    note_drawn_pair(pair.fragment_id, pair.vertex_id);
    prewarm_pairs.settle(pair, prewarm_lend_priority);
}

void PipelineCache::note_drawn_pair(uint64_t fragment_id, uint64_t vertex_id) {
    if (!state.use_graphics_pipeline_library && pair_guess.on_drawn({ fragment_id, vertex_id }))
        prewarm_workers.offer_spare();
}

// Spare work of the prewarm threads: a pair nobody named. Only while the game loads: a game that plays keeps its cores.
PrewarmWorkers::Spare PipelineCache::next_guess() {
    int mode = 1;
#if ECV_LAB_PROF && defined(__ANDROID__)
    // lab: `setprop debug.ecv.guess 0` no guesses, 2 one thread also while the game plays
    char text[PROP_VALUE_MAX]{};
    if (__system_property_get("debug.ecv.guess", text) > 0)
        mode = text[0] - '0';
    if (mode == 0)
        return {};
#endif
    static std::atomic<int64_t> next_in_play_ms{ 0 };
    const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (!loading_signal.loads(now_ms)) {
        int64_t free_at = next_in_play_ms.load(std::memory_order_relaxed);
        if (mode != 2 || now_ms < free_at || !next_in_play_ms.compare_exchange_strong(free_at, now_ms + 100, std::memory_order_relaxed))
            return { .job = std::nullopt, .later = pair_guess.left(prewarm_pairs.get_counters().guessed_right) };
    }
    while (const auto guess = pair_guess.next(prewarm_pairs.get_counters().guessed_right)) {
        if (prewarm.lists_pair(guess->vertex_id, guess->fragment_id) || !prewarm_pairs.adopt({ guess->fragment_id, guess->vertex_id }))
            continue;
        return { .job = PrewarmJob{ .kind = PrewarmJob::Kind::Pair, .program_id = guess->fragment_id, .from_list = false, .vertex_id = guess->vertex_id, .guessed = true } };
    }
    return {};
}

void PipelineCache::prewarm_note_use(PrewarmEntry &&entry, bool is_new) {
    note_drawn_pair(entry.fragment_id, entry.vertex_id);
    std::lock_guard<std::mutex> guard(prewarm_list_mutex);
    if (is_new)
        prewarm_new++;
    if (prewarm_used_keys.size() < prewarm_list_max_entries && prewarm_used_keys.insert(entry.key).second)
        prewarm_fresh.push_back(std::move(entry));
}

PrewarmListIdentity PipelineCache::prewarm_identity() {
    PrewarmListIdentity id;
    id.recipe_hash = ECV_PIPELINE_RECIPE_HASH;
    id.shader_key = state.get_features_mask();
    // what decides how an entry's state turns into a pipeline, chosen at start-up (self-tests, probed capabilities)
    const uint64_t path[] = {
        prewarm_recipe_version, state.use_dynamic_rendering, support_coherent_framebuffer_fetch, state.eds_dynamic_mask, state.use_vertex_input_dynamic_state, state.use_graphics_pipeline_library, state.use_copy_snapshot,
        static_cast<uint64_t>(state.gpu_strategy.depth_range), static_cast<uint64_t>(state.deep_stencil_use),
        state.gpu_caps.fill_mode_non_solid, static_cast<uint64_t>(state.physical_device_features.wideLines),
        state.features.support_shader_interlock, state.features.preserve_f16_nan_as_u16, state.features.direct_fragcolor,
        state.features.enable_memory_mapping, record_pipeline_len, sizeof(GxmRecordState)
    };
    id.path_key = XXH3_64bits(path, sizeof(path));
    id.state_size = prewarm_state_size;
    return id;
}

// the same for every driver and render path: programs of the game and how it made them
static constexpr const char *program_store_name = "programs.dat";

// one list per render path, like the pipeline caches: the path follows from the driver
static fs::path prewarm_list_path(const VKState &state, const PrewarmListIdentity &id) {
    const uint64_t parts[] = { id.path_key, id.shader_key };
    return state.shaders_path / renderer::prewarm_list_name(XXH3_64bits(parts, sizeof(parts)));
}

void PipelineCache::prewarm_load_list(bool read_file) {
    if (!read_file) {
        COMPILE_STATS_RESET(); // a new game (get_shaders_cache_hashs)
    }
    // the previous game's jobs and programs are gone; a new game's jobs are accepted again
    prewarm_workers.stop();
    drop_stored_programs();
    prewarm_workers.rearm();
    {
        std::lock_guard<std::mutex> guard(prewarm_programs_mutex);
        prewarm_vertex_programs.clear();
        prewarm_fragment_programs.clear();
        prewarm_cold_vs_enqueued.clear();
        prewarm_cold_fs_enqueued.clear();
    }
    prewarm_pairs.clear();
    pair_guess.clear();
    std::vector<PrewarmEntry> entries;
    if (read_file && !state.shaders_path.empty()) {
        const PrewarmListIdentity identity = prewarm_identity();
        const fs::path path = prewarm_list_path(state, identity);
        const std::filesystem::path dir(state.shaders_path.native());
        renderer::adopt_versioned_prewarm_list(dir, path.filename().string());
        renderer::prune_cache_variants(dir, "pipeline-list-", "pipeline-list-", path.filename().string());
        std::vector<uint8_t> bytes;
        if (renderer::read_shader_cache_file(path, bytes)) {
            const PrewarmListReject reject = decode_prewarm_list(bytes.data(), bytes.size(), identity, entries);
            if (reject != PrewarmListReject::None) {
                LOG_WARN("prewarm: list discarded ({})", to_string(reject));
                boost::system::error_code ignored;
                fs::remove(path, ignored);
                entries.clear();
            } else {
                LOG_WARN("prewarm: list loaded ({} pipelines)", entries.size());
            }
        }
    }
    for (const PrewarmEntry &entry : entries)
        pair_guess.on_drawn({ entry.fragment_id, entry.vertex_id }); // nothing to guess for them
    prewarm_destroy(prewarm.load(entries));
    {
        std::lock_guard<std::mutex> guard(pair_targets_mutex);
        for (auto &targets : pair_targets)
            targets.clear();
        pair_targets_built.clear();
    }
    std::lock_guard<std::mutex> guard(prewarm_list_mutex);
    prewarm_fresh.clear();
    prewarm_used_keys.clear();
    prewarm_loaded = std::make_shared<const std::vector<PrewarmEntry>>(std::move(entries));
    // a save of the previous game still queued keeps its own vector
    prewarm_saved = std::make_shared<std::vector<PrewarmEntry>>();
    auto shelf = std::make_shared<ProgramShelf>();
    if (read_file && !state.shaders_path.empty()) {
        // whatever happens to the preparation: what the file holds must be in the next one too
        const fs::path path = state.shaders_path / program_store_name;
        std::vector<uint8_t> bytes;
        std::vector<std::shared_ptr<const StoredProgram>> stored;
        if (renderer::read_shader_cache_file(path, bytes)) {
            if (decode_program_store(bytes, stored)) {
                shelf->load(stored);
            } else {
                LOG_WARN("prewarm: the stored programs are damaged, they are collected again");
                boost::system::error_code ignored;
                fs::remove(path, ignored);
            }
        }
    }
    program_shelf.replace(std::move(shelf));
    prewarm_new = 0;
    prewarm_unrecorded = 0;
    prewarm_last_line.clear();
}

void PipelineCache::prewarm_save_list() {
    if (state.shaders_path.empty())
        return;
    // the render thread only takes the first uses since the last save (a swap) and two references; merging, encoding and
    // hashing the list (up to 4096 entries) happen on the writer thread
    std::vector<PrewarmEntry> fresh;
    std::shared_ptr<std::vector<PrewarmEntry>> saved;
    std::shared_ptr<const std::vector<PrewarmEntry>> loaded;
    {
        std::lock_guard<std::mutex> guard(prewarm_list_mutex);
        if (prewarm_fresh.empty() || !prewarm_saved || !prewarm_loaded)
            return; // nothing new since the last save
        fresh.swap(prewarm_fresh);
        saved = prewarm_saved;
        loaded = prewarm_loaded;
    }
    const PrewarmListIdentity identity = prewarm_identity();
    renderer::write_shader_cache_file(prewarm_list_path(state, identity),
        [id = identity, fresh = std::move(fresh), saved = std::move(saved), loaded = std::move(loaded)]() mutable {
            saved->insert(saved->end(), std::make_move_iterator(fresh.begin()), std::make_move_iterator(fresh.end()));
            return encode_prewarm_list(id, merge_prewarm_list(*saved, *loaded));
        });
    // after the list, on the same thread: the programs its pipelines need
    renderer::write_shader_cache_file(state.shaders_path / program_store_name, [shelf = program_shelf.get(), all_saved = prewarm_saved, all_loaded = prewarm_loaded] {
        std::vector<uint64_t> ids;
        for (const PrewarmEntry &entry : merge_prewarm_list(*all_saved, *all_loaded)) {
            ids.push_back(entry.vertex_id);
            ids.push_back(entry.fragment_id);
        }
        return shelf->file_for(ids);
    });
}

namespace {
template <typename T>
void put_items(std::vector<uint8_t> &out, const std::vector<T> &items) {
    static_assert(std::is_trivially_copyable_v<T>);
    const uint32_t count = static_cast<uint32_t>(items.size());
    const auto *counted = reinterpret_cast<const uint8_t *>(&count);
    out.insert(out.end(), counted, counted + sizeof(count));
    const auto *bytes = reinterpret_cast<const uint8_t *>(items.data());
    out.insert(out.end(), bytes, bytes + items.size() * sizeof(T));
}

template <typename T>
bool take_items(const std::vector<uint8_t> &in, size_t &at, std::vector<T> &items, size_t most) {
    uint32_t count = 0;
    if (in.size() - at < sizeof(count))
        return false;
    std::memcpy(&count, in.data() + at, sizeof(count));
    at += sizeof(count);
    if (count > most || in.size() - at < count * sizeof(T))
        return false;
    items.resize(count);
    if (count)
        std::memcpy(items.data(), in.data() + at, count * sizeof(T));
    at += count * sizeof(T);
    return true;
}
} // namespace

void PipelineCache::shelve(const SceGxmVertexProgram &program, uint64_t id) {
    const std::shared_ptr<ProgramShelf> shelf = program_shelf.get();
    if (!program.renderer_data->program_source || shelf->contains(id))
        return;
    StoredProgram stored{ .kind = StoredProgram::Kind::Vertex, .id = id, .state_hash = program.key_hash, .code = program.renderer_data->program_source };
    put_items(stored.state, program.attributes);
    put_items(stored.state, program.streams);
    shelf->add(std::make_shared<const StoredProgram>(std::move(stored)));
}

void PipelineCache::shelve(const SceGxmFragmentProgram &program, uint64_t id) {
    const std::shared_ptr<ProgramShelf> shelf = program_shelf.get();
    if (!program.renderer_data->program_source || shelf->contains(id))
        return;
    const auto &data = *reinterpret_cast<const VKFragmentProgram *>(program.renderer_data.get());
    static_assert(std::is_trivially_copyable_v<VkPipelineColorBlendAttachmentState>);
    const VkPipelineColorBlendAttachmentState blending = data.blending;
    StoredProgram stored{
        .kind = program.is_maskupdate ? StoredProgram::Kind::MaskUpdate : StoredProgram::Kind::Fragment,
        .output_format = static_cast<uint32_t>(data.output_format),
        .id = id,
        .state_hash = data.blending_hash,
        .vertex_code = data.vertex_gxp_hash,
        .code = data.program_source,
    };
    stored.state.resize(sizeof(blending));
    std::memcpy(stored.state.data(), &blending, sizeof(blending));
    shelf->add(std::make_shared<const StoredProgram>(std::move(stored)));
}

void PipelineCache::drop_stored_programs() {
    stored_vertex_programs.clear();
    stored_fragment_programs.clear();
}

size_t PipelineCache::prewarm_stored_programs() {
    if (state.shaders_path.empty() || !state.mem)
        return 0;
    std::unordered_set<uint64_t> wanted;
    {
        std::lock_guard<std::mutex> guard(prewarm_list_mutex);
        for (const PrewarmEntry &entry : *prewarm_loaded) {
            wanted.insert(entry.vertex_id);
            wanted.insert(entry.fragment_id);
        }
    }
    static constexpr size_t max_vertex_attributes = 16;
    const std::vector<std::shared_ptr<const StoredProgram>> stored = program_shelf.get()->from_file();
    if (stored.empty())
        return 0;
    GXPPtrMap unused; // the map of the renderer holds only programs of the game
    for (const auto &program : stored) {
        const auto *gxp = reinterpret_cast<const SceGxmProgram *>(program->code->data());
        const bool vertex = program->kind == StoredProgram::Kind::Vertex;
        if (!wanted.contains(program->id) || program->code->size() < sizeof(SceGxmProgram) || gxp->size != program->code->size() || gxp->is_vertex() != vertex)
            continue;
        if (vertex) {
            auto made = std::make_unique<SceGxmVertexProgram>();
            size_t at = 0;
            if (!take_items(program->state, at, made->attributes, max_vertex_attributes) || !take_items(program->state, at, made->streams, SCE_GXM_MAX_VERTEX_STREAMS)
                || std::ranges::any_of(made->attributes, [](const SceGxmVertexAttribute &attribute) { return attribute.streamIndex >= SCE_GXM_MAX_VERTEX_STREAMS; })
                || !renderer::create(made->renderer_data, state, *gxp, unused, made->attributes))
                continue;
            made->key_hash = program->state_hash;
            made->renderer_data->program_source = program->code;
            if (prewarm_vertex_id(*made) != program->id)
                continue; // identities are made in another way now
            stored_vertex_programs.push_back(std::move(made));
            prewarm_program_created(*stored_vertex_programs.back());
        } else {
            auto made = std::make_unique<SceGxmFragmentProgram>();
            VkPipelineColorBlendAttachmentState blending;
            if (program->state.size() != sizeof(blending) || !renderer::create(made->renderer_data, state, *gxp, nullptr, unused))
                continue;
            std::memcpy(&blending, program->state.data(), sizeof(blending));
            auto &data = *reinterpret_cast<VKFragmentProgram *>(made->renderer_data.get());
            data.blending = blending;
            data.blending_hash = program->state_hash;
            data.output_format = static_cast<SceGxmOutputRegisterFormat>(program->output_format);
            data.vertex_gxp_hash = program->vertex_code;
            data.program_source = program->code;
            made->is_maskupdate = program->kind == StoredProgram::Kind::MaskUpdate;
            if (prewarm_fragment_id(*made) != program->id)
                continue;
            stored_fragment_programs.push_back(std::move(made));
            prewarm_program_created(*stored_fragment_programs.back());
        }
    }
    // what the game drew before teaches the guesses for the programs it has not drawn yet
    {
        std::lock_guard<std::mutex> guard(prewarm_list_mutex);
        for (const PrewarmEntry &entry : *prewarm_loaded)
            pair_guess.on_drawn({ entry.fragment_id, entry.vertex_id });
    }
    const size_t pipelines_ahead = prewarm.outstanding();
    LOG_WARN("prewarm: {} vertex and {} fragment programs of {} kept, {} pipelines are made before the game starts", stored_vertex_programs.size(), stored_fragment_programs.size(), stored.size(), pipelines_ahead);
    return pipelines_ahead;
}

void PipelineCache::prewarm_log() {
    const PrewarmScheduler::Counters c = prewarm.get_counters();
    const PrewarmPairs::Counters pairs = prewarm_pairs.get_counters();
    std::string line;
    {
        std::lock_guard<std::mutex> guard(prewarm_list_mutex);
        if (c.listed == 0 && prewarm_new == 0 && pairs.queued == 0 && pairs.guessed == 0)
            return;
        line = fmt::format("prewarm: {} pipelines from list, {} ready before first use, {} compiled on demand ({} waited for a running prewarm, {} with another state, {} failed in the background); {} new, {} not recordable; pairs: {} named by the game, {} built, {} ready at the first draw ({} waited), {} not; {} guessed, {} of them drawn",
            c.listed, c.ready, c.on_demand, c.waited, c.mismatched, c.failed, prewarm_new, prewarm_unrecorded,
            pairs.queued, pairs.built, pairs.ready, pairs.waited, pairs.missed, pairs.guessed, pairs.guessed_right);
        if (line == prewarm_last_line)
            return;
        prewarm_last_line = line;
    }
    LOG_WARN("{}", line); // WARN: the lab log level hides INFO
#if ECV_ORACLE && defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "ECVLAB", "%s", line.c_str());
#endif
}

void PipelineCache::prewarm_destroy(const std::vector<uint64_t> &handles) {
    for (const uint64_t handle : handles)
        destroy_pipeline(std::bit_cast<vk::Pipeline>(handle));
}

void PipelineCache::prewarm_stop() {
    // terminal: a program registered after this (guest threads still running at game end) must not start workers on a device
    // that is being destroyed
    prewarm_workers.shutdown();
    {
        std::lock_guard<std::mutex> guard(prewarm_programs_mutex);
        prewarm_vertex_programs.clear();
        prewarm_fragment_programs.clear();
        prewarm_cold_vs_enqueued.clear();
        prewarm_cold_fs_enqueued.clear();
    }
    prewarm_pairs.clear();
    pair_guess.clear();
    prewarm.forget_registrations();
    prewarm_destroy(prewarm.take_unclaimed());
    drop_stored_programs();
}

void PipelineCache::prewarm_forget_programs() {
    // first unregister every object, so no job can pin one any more (a job started after this, by a registration racing
    // the teardown, only finds objects registered after it); then running jobs finish (they pin their objects); queued
    // ones are dropped and queued again by the next registrations
    {
        std::lock_guard<std::mutex> guard(prewarm_programs_mutex);
        prewarm_vertex_programs.clear();
        prewarm_fragment_programs.clear();
        prewarm_cold_vs_enqueued.clear();
        prewarm_cold_fs_enqueued.clear();
    }
    prewarm_pairs.clear();
    pair_guess.clear();
    prewarm.forget_registrations();
    prewarm_workers.stop();
    drop_stored_programs();
}

void PipelineCache::prewarm_enqueue(const std::vector<PrewarmJob> &jobs) {
    for (const PrewarmJob &job : jobs)
        prewarm_workers.enqueue(job);
}

void PipelineCache::prewarm_enqueue_pairs(const std::vector<PrewarmPairs::Pair> &pairs) {
    for (const PrewarmPairs::Pair &pair : pairs)
        prewarm_workers.enqueue({ .kind = PrewarmJob::Kind::Pair, .program_id = pair.fragment_id, .from_list = false, .vertex_id = pair.vertex_id });
}

void PipelineCache::prewarm_program_created(SceGxmVertexProgram &program) {
    if (!program.renderer_data || !state.mem)
        return;
    VertexProgram &data = *program.renderer_data;
    // the vertex_output_mask of every fragment shader paired with it: known now, so a background translation and the draw agree
    if (data.varying_location_mask == 0xFFFFFFFFu) {
        if (const SceGxmProgram *gxp = renderer::get_program(program, *state.mem))
            data.varying_location_mask = vertex_varying_location_mask(*gxp);
    }
    const uint64_t id = prewarm_vertex_id(program);
    shelve(program, id);
    bool cold_enqueue = false;
    {
        std::lock_guard<std::mutex> guard(prewarm_programs_mutex);
        prewarm_vertex_programs[id].push_back(&program);
        cold_enqueue = prewarm_cold_vs_enqueued.insert(id).second;
    }
    std::vector<PrewarmJob> jobs = prewarm.on_registered(PrewarmSide::Vertex, id);
    if (jobs.empty() && cold_enqueue)
        jobs.push_back({ PrewarmJob::Kind::Shader, PrewarmSide::Vertex, 0, id, false });
    prewarm_enqueue(jobs);
    LAB_PAIR("V v=%016llx/%llx at=%08x io=%04x", static_cast<unsigned long long>(program_hash_id(data.hash)), static_cast<unsigned long long>(program.key_hash), program.program.address(), data.varying_location_mask);
    // with pipeline libraries each side is compiled on its own already
    if (!state.use_graphics_pipeline_library)
    {
        prewarm_enqueue_pairs(prewarm_pairs.on_vertex(id, program_hash_id(data.hash)));
        loading_signal.made_program(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
        pair_guess.on_vertex(id, program_hash_id(data.hash), data.varying_location_mask, program.program.address());
        prewarm_workers.offer_spare();
    }
}

void PipelineCache::prewarm_program_created(SceGxmFragmentProgram &program) {
    if (!program.renderer_data || !state.mem)
        return;
    FragmentProgram &data = *program.renderer_data;
    if (data.varying_input_mask == 0xFFFFFFFFu) {
        if (const SceGxmProgram *gxp = renderer::get_program(program, *state.mem))
            data.varying_input_mask = fragment_varying_input_mask(*gxp);
    }
    const uint64_t id = prewarm_fragment_id(program);
    shelve(program, id);
    bool cold_enqueue = false;
    {
        std::lock_guard<std::mutex> guard(prewarm_programs_mutex);
        prewarm_fragment_programs[id].push_back(&program);
        cold_enqueue = !program.is_maskupdate && prewarm_cold_fs_enqueued.insert(id).second;
    }
    std::vector<PrewarmJob> jobs = prewarm.on_registered(PrewarmSide::Fragment, id);
    if (jobs.empty() && cold_enqueue)
        jobs.push_back({ PrewarmJob::Kind::Shader, PrewarmSide::Fragment, 0, id, false });
    prewarm_enqueue(jobs);
    LAB_PAIR("F f=%016llx/%llx for=%016llx out=%d at=%08x io=%04x", static_cast<unsigned long long>(program_hash_id(data.hash)), static_cast<unsigned long long>(reinterpret_cast<const VKFragmentProgram &>(data).blending_hash),
        static_cast<unsigned long long>(data.vertex_gxp_hash), static_cast<int>(data.output_format), program.program.address(), data.varying_input_mask);
    if (!state.use_graphics_pipeline_library)
    {
        prewarm_enqueue_pairs(prewarm_pairs.on_fragment(id, data.vertex_gxp_hash));
        if (!program.is_maskupdate) {
            loading_signal.made_program(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
            pair_guess.on_fragment(id, program_hash_id(data.hash), data.varying_input_mask, program.program.address(), data.vertex_gxp_hash);
            prewarm_workers.offer_spare();
        }
    }
}

void PipelineCache::prewarm_program_released(SceGxmVertexProgram &program) {
    if (!program.renderer_data)
        return;
    const uint64_t id = prewarm_vertex_id(program);
    bool removed;
    {
        std::lock_guard<std::mutex> guard(prewarm_programs_mutex);
        removed = prewarm_unregister(prewarm_vertex_programs, id, &program);
    }
    if (removed) {
        prewarm.on_unregistered(PrewarmSide::Vertex, id);
        pair_guess.on_vertex_released(id);
    }
}

void PipelineCache::prewarm_program_released(SceGxmFragmentProgram &program) {
    if (!program.renderer_data)
        return;
    const uint64_t id = prewarm_fragment_id(program);
    bool removed;
    {
        std::lock_guard<std::mutex> guard(prewarm_programs_mutex);
        removed = prewarm_unregister(prewarm_fragment_programs, id, &program);
    }
    if (removed) {
        prewarm.on_unregistered(PrewarmSide::Fragment, id);
        pair_guess.on_fragment_released(id);
    }
}

void PipelineCache::prewarm_run(const PrewarmJob &job) {
    MemState &mem = *state.mem;
    const uint64_t thread_id = prewarm_thread_id();
    // back to background priority if a waiting draw lent this thread its own for the previous job
    const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const bool loading = loading_signal.draws_nothing(now_ms); // stricter than for guesses: a game that draws keeps its cores
    background_thread.nice = loading ? prewarm_loading_nice : prewarm_worker_nice;
    priority_lender().restore(thread_id, background_thread.nice);
    const bool is_pipeline = job.kind == PrewarmJob::Kind::Pipeline;
    const bool is_pair = job.kind == PrewarmJob::Kind::Pair;
    const PrewarmPairs::Pair pair{ job.program_id, job.vertex_id };
    background_thread.keep_loan = is_pipeline || is_pair;
    if (is_pair && !job.further_surface && (prewarm.lists_pair(job.vertex_id, job.program_id) || !prewarm_pairs.begin(pair, thread_id)))
        return;
    // the pairs of this program translate it with what is known about the other side
    if (job.kind == PrewarmJob::Kind::Shader && !job.from_list && prewarm_pairs.covers(job.program_id))
        return;
    PrewarmEntry entry;
    if (is_pipeline ? !prewarm.begin(job.key, entry, thread_id) : (job.from_list && !prewarm.peek(job.key, entry)))
        return;
    PrewarmRecipe recipe;
    if (job.from_list && !parse_prewarm_recipe(entry.state, recipe)) {
        if (is_pipeline)
            prewarm.finish(job.key, 0);
        return;
    }

    // pin the program objects: their release unregisters them (under this mutex) and then waits for compile_threads_on
    SceGxmVertexProgram *vertex_program = nullptr;
    SceGxmFragmentProgram *fragment_program = nullptr;
    {
        std::lock_guard<std::mutex> guard(prewarm_programs_mutex);
        const auto first = [](auto &map, uint64_t id) {
            const auto it = map.find(id);
            return it == map.end() || it->second.empty() ? nullptr : it->second.front();
        };
        if (is_pipeline) {
            vertex_program = first(prewarm_vertex_programs, entry.vertex_id);
            fragment_program = first(prewarm_fragment_programs, entry.fragment_id);
            if (!vertex_program || !fragment_program) {
                // released between queueing and now: waits for the next registration
                prewarm.defer(job.key);
                return;
            }
        } else if (is_pair) {
            vertex_program = first(prewarm_vertex_programs, job.vertex_id);
            fragment_program = first(prewarm_fragment_programs, job.program_id);
            if (!vertex_program || !fragment_program) {
                if (!job.further_surface)
                    prewarm_pairs.finish(pair, false);
                return;
            }
        } else if (job.side == PrewarmSide::Vertex) {
            vertex_program = first(prewarm_vertex_programs, job.program_id);
        } else {
            fragment_program = first(prewarm_fragment_programs, job.program_id);
        }
        if (!vertex_program && !fragment_program)
            return;
        if (vertex_program)
            vertex_program->compile_threads_on.fetch_add(1, std::memory_order_relaxed);
        if (fragment_program)
            fragment_program->compile_threads_on.fetch_add(1, std::memory_order_relaxed);
    }

    bool finished = false;
    try {
        if (is_pipeline) {
            const vk::RenderPass render_pass = recipe.has_pass
                ? retrieve_render_pass(static_cast<vk::Format>(recipe.pass.format), recipe.pass.depth_load, recipe.pass.stencil_load, recipe.pass.force_store,
                      recipe.pass.is_color_transient, recipe.pass.no_color, recipe.pass.has_raw_attachment, static_cast<vk::Format>(recipe.pass.ds_format))
                : vk::RenderPass{};
            shader::Hints hints = recipe.hints;
            set_vertex_hints(hints, *vertex_program, state.features.enable_memory_mapping);
            const auto vertex_source = capture_program_source(*vertex_program, mem);
            const auto fragment_source = capture_program_source(*fragment_program, mem);
            COMPILE_TIMER(timer);
            COMPILE_TIMER_BEGIN(timer, CompileEvent::PrewarmCompile);
            const vk::Pipeline pipeline = (vertex_source.get() && fragment_source.get())
                ? compile_pipeline(recipe.type, render_pass, *vertex_program, *fragment_program, vertex_source, fragment_source, recipe.record, hints, mem, recipe.ds, recipe.variant, recipe.samples)
                : vk::Pipeline{};
            COMPILE_TIMER_END(timer);
            finished = true;
            if (!prewarm.finish(job.key, std::bit_cast<uint64_t>(pipeline)) && pipeline)
                destroy_pipeline(pipeline); // a draw took the key with another state meanwhile
            if (pipeline) {
                // made with the loaded blob like any other: the trial of a blob of another build counts it (watch_foreign_blob)
                renderer::shader_cache_stats().pipelines_cached++;
                const auto time_s = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                next_pipeline_cache_save = time_s + pipeline_cache_save_delay;
            }
        } else if (is_pair) {
            std::optional<PairTarget> wanted;
            if (job.further_surface) {
                wanted = next_pair_target(*fragment_program, pair, true);
            } else {
                wanted = assumed_pair_target(*fragment_program);
                std::lock_guard<std::mutex> guard(pair_targets_mutex);
                pair_targets_built.insert(pair_target_key(pair, *wanted));
            }
            const PairTarget target = wanted ? *wanted : assumed_pair_target(*fragment_program); // nothing is compiled without a wanted one
            const auto vertex_source = wanted ? capture_program_source(*vertex_program, mem) : ProgramSource{};
            const auto fragment_source = wanted ? capture_program_source(*fragment_program, mem) : ProgramSource{};
            LAB_PAIR("B f=%016llx v=%016llx", static_cast<unsigned long long>(program_hash_id(fragment_program->renderer_data->hash)), static_cast<unsigned long long>(program_hash_id(vertex_program->renderer_data->hash)));
            const vk::RenderPass render_pass = state.use_dynamic_rendering ? vk::RenderPass{}
                                                                          : retrieve_render_pass(static_cast<vk::Format>(target.pass.format), target.pass.depth_load, target.pass.stencil_load, target.pass.force_store,
                                                                                false, false, target.pass.has_raw_attachment, static_cast<vk::Format>(target.pass.ds_format));
            GxmRecordState record{};
            record.color_surface.colorFormat = target.color_format;
            record.color_surface.data = Ptr<void>(1u); // only asked whether there is one
            record.color_base_format = gxm::get_base_format(target.color_format);
            record.is_gamma_corrected = target.gamma;
            record.mask_test = target.mask_test;
            shader::Hints hints{};
            hints.color_format = target.color_format;
            set_vertex_hints(hints, *vertex_program, state.features.enable_memory_mapping);
            if (vertex_source.get() && fragment_source.get()) {
                shader::declared_texture_formats(*vertex_source.get(), hints.vertex_textures);
                shader::declared_texture_formats(*fragment_source.get(), hints.fragment_textures);
            }
            COMPILE_TIMER(timer);
            COMPILE_TIMER_BEGIN(timer, CompileEvent::PrewarmCompile);
            const vk::Pipeline pipeline = (vertex_source.get() && fragment_source.get())
                ? compile_pipeline(SCE_GXM_PRIMITIVE_TRIANGLES, render_pass, *vertex_program, *fragment_program, vertex_source, fragment_source, record, hints, mem, target.ds, dsmodel::PassVariant::Front, vk::SampleCountFlagBits::e1)
                : vk::Pipeline{};
            COMPILE_TIMER_END(timer);
            // only the driver's code in the pipeline cache is wanted: the draw brings its own fixed state
            destroy_pipeline(pipeline);
            finished = true;
            if (!job.further_surface)
                prewarm_pairs.finish(pair, static_cast<bool>(pipeline));
            if (pipeline && !job.guessed && next_pair_target(*fragment_program, pair, false)) {
                PrewarmJob again = job;
                again.further_surface = true;
                prewarm_workers.enqueue(again);
            }
            if (pipeline) {
                const auto time_s = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                next_pipeline_cache_save = time_s + pipeline_cache_save_delay;
            }
        } else if (vertex_program) {
            shader::Hints hints{};
            if (job.from_list) {
                hints = recipe.hints;
            } else {
                for (auto &t : hints.vertex_textures)
                    t = SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR;
            }
            set_vertex_hints(hints, *vertex_program, state.features.enable_memory_mapping);
            const auto source = capture_program_source(*vertex_program, mem);
            if (!job.from_list && source.get())
                shader::declared_texture_formats(*source.get(), hints.vertex_textures);
            if (source.get()) {
                Sha256Hash vert_variant_hash{};
                const vk::PipelineShaderStageCreateInfo stage = retrieve_shader(
                    source.get(), vertex_program->renderer_data->hash, true, job.from_list && recipe.fragment_maskupdate, mem, hints, {}, &vert_variant_hash);
                if (!job.from_list && state.use_graphics_pipeline_library && stage.module) {
                    const RenderPassArgs std_rp{
                        .format = static_cast<uint32_t>(vk::Format::eR8G8B8A8Unorm),
                        .ds_format = static_cast<uint32_t>(state.deep_stencil_use),
                    };
                    gpl_get_vs_lib(stage, vert_variant_hash, vertex_program->renderer_data->texture_count, vk::PolygonMode::eFill, false, std_rp);
                    RenderPassArgs extra_rp{};
                    {
                        std::lock_guard<std::mutex> guard(render_pass_mutex);
                        extra_rp = last_scene_rp_args;
                    }
                    if (extra_rp.format != 0 && (extra_rp.format != std_rp.format || extra_rp.ds_format != std_rp.ds_format || extra_rp.has_raw_attachment != std_rp.has_raw_attachment))
                        gpl_get_vs_lib(stage, vert_variant_hash, vertex_program->renderer_data->texture_count, vk::PolygonMode::eFill, false, extra_rp);
                }
            }
        } else {
            const auto source = capture_program_source(*fragment_program, mem);
            if (source.get()) {
                uint32_t fs_in_mask = fragment_program->renderer_data->varying_input_mask;
                if (fs_in_mask == 0xFFFFFFFFu)
                    fs_in_mask = fragment_varying_input_mask(*source.get());
                bool with_raw_attachment = false;
                if (job.from_list) {
                    shader::Hints base = recipe.hints;
                    base.attributes = &no_attributes; // fragment shaders do not read them
                    base.vertex_streams = nullptr;
                    const shader::Hints hints = derive_fragment_hints(state, base, recipe.record, *source.get(), recipe.vertex_output_mask, fs_in_mask, recipe.samples, recipe.ds.raw_dropped, with_raw_attachment);
                    retrieve_shader(source.get(), fragment_program->renderer_data->hash, false, fragment_program->is_maskupdate, mem, hints, { .is_srgb = recipe.record.is_gamma_corrected });
                } else {
                    const PairTarget target = state.use_graphics_pipeline_library ? PairTarget{} : assumed_pair_target(*fragment_program);
                    shader::Hints base{};
                    base.color_format = target.color_format;
                    shader::declared_texture_formats(*source.get(), base.fragment_textures);
                    base.attributes = &no_attributes;
                    base.vertex_streams = nullptr;
                    GxmRecordState def_rec{};
                    def_rec.color_base_format = gxm::get_base_format(target.color_format);
                    def_rec.color_surface.data = Ptr<void>(1u);
                    const shader::Hints hints = derive_fragment_hints(state, base, def_rec, *source.get(), 0xFFFFFFFFu, fs_in_mask, vk::SampleCountFlagBits::e1, target.ds.raw_dropped, with_raw_attachment);
                    Sha256Hash frag_variant_hash{};
                    const vk::PipelineShaderStageCreateInfo stage = retrieve_shader(
                        source.get(), fragment_program->renderer_data->hash, false, fragment_program->is_maskupdate, mem, hints, {}, &frag_variant_hash);
                    if (state.use_graphics_pipeline_library && stage.module) {
                        const RenderPassArgs std_rp{
                            .format = static_cast<uint32_t>(vk::Format::eR8G8B8A8Unorm),
                            .ds_format = static_cast<uint32_t>(state.deep_stencil_use),
                        };
                        const vk::StencilOpState noop_stencil{
                            .failOp = vk::StencilOp::eKeep,
                            .passOp = vk::StencilOp::eKeep,
                            .depthFailOp = vk::StencilOp::eKeep,
                            .compareOp = vk::CompareOp::eAlways
                        };
                        const vk::PipelineDepthStencilStateCreateInfo std_ds{
                            .depthTestEnable = VK_TRUE,
                            .depthWriteEnable = VK_TRUE,
                            .depthCompareOp = vk::CompareOp::eLessOrEqual,
                            .depthBoundsTestEnable = VK_FALSE,
                            .stencilTestEnable = VK_FALSE,
                            .front = noop_stencil,
                            .back = noop_stencil
                        };
                        gpl_get_fs_lib(&stage, frag_variant_hash, {}, fragment_program->renderer_data->texture_count, vk::SampleCountFlagBits::e1, hints.ms_color_input, std_rp, std_ds);
                        RenderPassArgs extra_rp{};
                        {
                            std::lock_guard<std::mutex> guard(render_pass_mutex);
                            extra_rp = last_scene_rp_args;
                        }
                        if (extra_rp.format != 0 && (extra_rp.format != std_rp.format || extra_rp.ds_format != std_rp.ds_format || extra_rp.has_raw_attachment != std_rp.has_raw_attachment))
                            gpl_get_fs_lib(&stage, frag_variant_hash, {}, fragment_program->renderer_data->texture_count, vk::SampleCountFlagBits::e1, hints.ms_color_input, extra_rp, std_ds);
                    }
                }
            }
        }
    } catch (const std::exception &e) {
        LOG_ERROR("prewarm: background job failed: {}", e.what());
        if (is_pipeline && !finished)
            prewarm.finish(job.key, 0);
        if (is_pair && !job.further_surface && !finished)
            prewarm_pairs.finish(pair, false);
    }

    if (vertex_program)
        vertex_program->compile_threads_on.fetch_sub(1, std::memory_order_release);
    if (fragment_program)
        fragment_program->compile_threads_on.fetch_sub(1, std::memory_order_release);
}

void PipelineCache::precompile_scene_pipelines(VKContext &context, void *first_cmd_v, void *last_cmd_v, MemState &mem) {
    loading_signal.drew(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    if (!context.is_recording || !first_cmd_v || !last_cmd_v)
        return;

    auto *first_cmd = static_cast<Command *>(first_cmd_v);
    auto *last_cmd = static_cast<Command *>(last_cmd_v);

    GxmRecordState shadow_rec = context.record;
    shader::Hints shadow_hints = context.shader_hints;
    dsmodel::DepthBiasFaces shadow_bias = context.depth_bias;
    bool shadow_mask_active = context.mask_active;
    bool shadow_vis_buf = (context.current_visibility_buffer != nullptr);
    visibility::Face shadow_query_front = shadow_vis_buf
        ? visibility::Face{ context.current_query_idx, context.is_query_op_increment }
        : visibility::Face{};
    visibility::Face shadow_query_back = shadow_vis_buf
        ? visibility::Face{ context.back_query_idx, context.back_query_op_increment }
        : visibility::Face{};

    const PipelineDsInfo ds_info{ context.ds_host_format, context.ds_depth_test, context.ds_stencil_test, context.raw_dropped };
    const vk::SampleCountFlagBits samples = context.ms_scene.active ? context.ms_scene.samples : vk::SampleCountFlagBits::e1;
    const uint32_t eds_mask = state.eds_dynamic_mask;
    const bool eds_topo = (eds_mask & EDS_PRIMITIVE_TOPO) != 0;
    const bool eds_depth = (eds_mask & EDS_DEPTH_STATE) != 0;
    const bool eds_stencil = (eds_mask & EDS_STENCIL_STATE) != 0;
    const bool eds_ds_both = eds_depth && eds_stencil;
    const bool pipe_depth_test = eds_depth ? false : ds_info.depth_test;
    const bool pipe_stencil_test = eds_stencil ? false : ds_info.stencil_test;

    struct SceneCompileJob {
        uint64_t key = 0;
        uint64_t check = 0;
        bool already_in_cache = false;
        SceGxmPrimitiveType pipe_type = SCE_GXM_PRIMITIVE_TRIANGLES;
        SceGxmPrimitiveType draw_type = SCE_GXM_PRIMITIVE_TRIANGLES;
        dsmodel::PassVariant variant = dsmodel::PassVariant::Front;
        vk::RenderPass render_pass{};
        SceGxmVertexProgram *vertex_program_gxm = nullptr;
        SceGxmFragmentProgram *fragment_program_gxm = nullptr;
        ProgramSource vertex_source;
        ProgramSource fragment_source;
        GxmRecordState record;
        shader::Hints hints;
        vk::Pipeline result{};
        PrewarmEntry prewarm_entry;
        bool has_prewarm_entry = false;
        bool prewarm_is_new = false;
    };

    std::vector<SceneCompileJob> candidates;
    std::unordered_set<uint64_t> seen_keys;
    bool state_changed = true; // since the last draw, anything the pipelines depend on
    SceGxmPrimitiveType last_draw_type = SCE_GXM_PRIMITIVE_TRIANGLES;

    bool stop_scan = false;
    for (Command *cmd = first_cmd; cmd != nullptr && !stop_scan; cmd = (cmd == last_cmd) ? nullptr : cmd->next) {
        prefetch_commands_behind(cmd);
        switch (cmd->opcode) {
        case CommandOpcode::SetContext:
        case CommandOpcode::MidSceneFlush:
        case CommandOpcode::SyncSurfaceData:
        case CommandOpcode::DestroyContext:
        case CommandOpcode::DestroyRenderTarget:
        case CommandOpcode::MemoryUnmap:
        case CommandOpcode::MemoryUnmapFlush:
        case CommandOpcode::NewFrame:
            stop_scan = true;
            break;

        case CommandOpcode::SetState: {
            CommandHelper helper(cmd);
            const GXMState state_id = helper.pop<GXMState>();
            // draws mostly differ only in these, and no pipeline depends on them
            if (state_id != GXMState::UniformBuffer && state_id != GXMState::VertexStream && state_id != GXMState::Texture
                && state_id != GXMState::Viewport && state_id != GXMState::RegionClip)
                state_changed = true;
            switch (state_id) {
            case GXMState::Program: {
                const Ptr<void> program = helper.pop<Ptr<void>>();
                const bool is_fragment = helper.pop<bool>();
                if (is_fragment) {
                    const Ptr<SceGxmFragmentProgram> next_program = program.cast<SceGxmFragmentProgram>();
                    const SceGxmFragmentProgram *gxm_program = next_program.get(mem);
                    if (!is_live_program(gxm_program, mem)) {
                        shadow_rec.fragment_program = Ptr<SceGxmFragmentProgram>(0);
                        break;
                    }
                    const auto *fp_data = reinterpret_cast<const VKFragmentProgram *>(gxm_program->renderer_data.get());
                    shadow_rec.fragment_program = next_program;
                    shadow_rec.fragment_program_hash = fp_data->hash;
                    shadow_rec.is_maskupdate = gxm_program->is_maskupdate;
                } else {
                    const Ptr<SceGxmVertexProgram> next_program = program.cast<SceGxmVertexProgram>();
                    const SceGxmVertexProgram *gxm_program = next_program.get(mem);
                    if (!is_live_program(gxm_program, mem)) {
                        shadow_rec.vertex_program = Ptr<SceGxmVertexProgram>(0);
                        break;
                    }
                    shadow_rec.vertex_program = next_program;
                    shadow_rec.vertex_program_hash = gxm_program->renderer_data->hash;
                }
                break;
            }
            case GXMState::Texture: {
                const uint32_t texture_index = helper.pop<uint32_t>();
                const SceGxmTexture texture = helper.pop<SceGxmTexture>();
                if (texture_index >= SCE_GXM_MAX_TEXTURE_UNITS) {
                    const uint32_t vert_idx = texture_index - SCE_GXM_MAX_TEXTURE_UNITS;
                    if (vert_idx < std::size(shadow_hints.vertex_textures))
                        shadow_hints.vertex_textures[vert_idx] = gxm::get_format(texture);
                } else if (texture_index < std::size(shadow_hints.fragment_textures)) {
                    shadow_hints.fragment_textures[texture_index] = gxm::get_format(texture);
                }
                break;
            }
            case GXMState::CullMode:
                shadow_rec.cull_mode = helper.pop<SceGxmCullMode>();
                break;
            case GXMState::TwoSided:
                shadow_rec.two_sided = helper.pop<SceGxmTwoSidedMode>();
                break;
            case GXMState::PolygonMode: {
                const bool is_front = helper.pop<bool>();
                const SceGxmPolygonMode mode = helper.pop<SceGxmPolygonMode>();
                if (is_front)
                    shadow_rec.front_polygon_mode = mode;
                else
                    shadow_rec.back_polygon_mode = mode;
                break;
            }
            case GXMState::DepthFunc: {
                const bool is_front = helper.pop<bool>();
                const SceGxmDepthFunc func = helper.pop<SceGxmDepthFunc>();
                if (is_front)
                    shadow_rec.front_depth_func = func;
                else
                    shadow_rec.back_depth_func = func;
                break;
            }
            case GXMState::DepthWriteEnable: {
                const bool is_front = helper.pop<bool>();
                const SceGxmDepthWriteMode mode = helper.pop<SceGxmDepthWriteMode>();
                if (is_front)
                    shadow_rec.front_depth_write_mode = mode;
                else
                    shadow_rec.back_depth_write_mode = mode;
                break;
            }
            case GXMState::DepthBias: {
                const bool is_front = helper.pop<bool>();
                const int factor = helper.pop<int>();
                const int units = helper.pop<int>();
                shadow_bias.set(is_front, factor, units);
                if (is_front) {
                    shadow_rec.depth_bias_slope = factor;
                    shadow_rec.depth_bias_unit = units;
                }
                break;
            }
            case GXMState::StencilFunc: {
                const bool is_front = helper.pop<bool>();
                const SceGxmStencilFunc func = helper.pop<SceGxmStencilFunc>();
                const SceGxmStencilOp sfail = helper.pop<SceGxmStencilOp>();
                const SceGxmStencilOp dfail = helper.pop<SceGxmStencilOp>();
                const SceGxmStencilOp dpass = helper.pop<SceGxmStencilOp>();
                if (!shadow_rec.is_maskupdate) {
                    GxmStencilStateOp &dst = is_front ? shadow_rec.front_stencil_state_op : shadow_rec.back_stencil_state_op;
                    dst = GxmStencilStateOp{ func, sfail, dfail, dpass };
                }
                break;
            }
            case GXMState::FragmentProgramEnable: {
                const bool is_front = helper.pop<bool>();
                const SceGxmFragmentProgramMode mode = helper.pop<SceGxmFragmentProgramMode>();
                if (is_front)
                    shadow_rec.front_side_fragment_program_mode = mode;
                else
                    shadow_rec.back_side_fragment_program_mode = mode;
                break;
            }
            case GXMState::VisibilityBuffer: {
                const Ptr<uint32_t> addr = helper.pop<Ptr<uint32_t>>();
                shadow_vis_buf = (addr.address() != 0);
                break;
            }
            case GXMState::VisibilityIndex: {
                const uint32_t index = helper.pop<uint32_t>();
                const bool enable = helper.pop<bool>();
                const bool is_increment = helper.pop<bool>();
                shadow_query_front = { enable ? static_cast<int>(index) : -1, is_increment };
                break;
            }
            case GXMState::VisibilityIndexBack: {
                const uint32_t index = helper.pop<uint32_t>();
                const bool enable = helper.pop<bool>();
                const bool is_increment = helper.pop<bool>();
                shadow_query_back = { enable ? static_cast<int>(index) : -1, is_increment };
                break;
            }
            default:
                break;
            }
            break;
        }

        case CommandOpcode::Draw: {
            CommandHelper helper(cmd);
            const SceGxmPrimitiveType draw_type = helper.pop<SceGxmPrimitiveType>();
            if (!shadow_rec.vertex_program || !shadow_rec.fragment_program)
                break;
            SceGxmVertexProgram *vertex_program_gxm = shadow_rec.vertex_program.get(mem);
            SceGxmFragmentProgram *fragment_program_gxm = shadow_rec.fragment_program.get(mem);
            if (!vertex_program_gxm || !vertex_program_gxm->renderer_data || !fragment_program_gxm || !fragment_program_gxm->renderer_data)
                break;
            if (!state.features.use_mask_bit && fragment_program_gxm->is_maskupdate)
                break;

            // the same state as the draw before it: the same pipelines, already looked at
            if (!state_changed && draw_type == last_draw_type)
                break;
            state_changed = false;
            last_draw_type = draw_type;

            const SceGxmProgram *gxm_fragment_shader = get_program(*fragment_program_gxm, mem);
            if (!get_program(*vertex_program_gxm, mem) || !gxm_fragment_shader)
                break;

            // Skip only draws that can genuinely trigger fetch_lift (decide_fetch_lift_impl in scene.cpp);
            // non-lifted frag_color_used draws (e.g. F16 HDR passes, blended draws, non-mapping paths)
            // still use normal pipelines and benefit from parallel scene precompilation.
            const auto &fragment_program = *reinterpret_cast<const VKFragmentProgram *>(fragment_program_gxm->renderer_data.get());
            const bool may_fetch_lift =
                !state.features.support_shader_interlock
                && state.features.direct_fragcolor
                && state.features.enable_memory_mapping
                && gxm_fragment_shader->is_frag_color_used()
                && !context.shell_fetch_snapshot
                && !context.ms_scene.active
                && !context.ms_scene.raw_ms
                && !context.current_color_raw_image
                && !fragment_program_gxm->is_maskupdate
                && dsmodel::fragment_stage(shadow_rec.two_sided == SCE_GXM_TWO_SIDED_ENABLED, shadow_rec.front_side_fragment_program_mode, shadow_rec.back_side_fragment_program_mode) == dsmodel::FragmentStage::On
                && !(gxm_fragment_shader->program_flags & SCE_GXM_PROGRAM_FLAG_OUTPUT_UNDEFINED)
                && !gxm_fragment_shader->has_no_effect()
                && !fragment_program.blending.blendEnable
                && fragment_program.blending.colorWriteMask
                && shadow_rec.color_surface.colorFormat != SCE_GXM_COLOR_FORMAT_U8_A
                && !(state.features.preserve_f16_nan_as_u16 && shadow_rec.color_base_format == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16);
            if (may_fetch_lift)
                break;

            const bool draws_mask_update = state.features.use_mask_bit && context.mask_image && fragment_program_gxm->is_maskupdate;
            shadow_rec.mask_test = shadow_mask_active && !draws_mask_update;
            shadow_rec.sampler_casts = false; // the textures are not looked up yet: the usual case
            if (draws_mask_update && !shadow_mask_active) {
                shadow_mask_active = true;
                state_changed = true; // the next draw is tested against the mask
            }

            const bool use_shader_interlock = state.features.support_shader_interlock && gxm_fragment_shader->is_frag_color_used();
            const vk::RenderPass render_pass = use_shader_interlock ? context.current_shader_interlock_pass : context.current_render_pass;
            if (!render_pass)
                break;

            const visibility::Face q_front = shadow_vis_buf ? shadow_query_front : visibility::Face{};
            const visibility::Face q_back = shadow_vis_buf ? shadow_query_back : visibility::Face{};
            const dsmodel::FaceState front_face{ shadow_rec.front_depth_func, shadow_rec.front_depth_write_mode, shadow_rec.front_polygon_mode,
                shadow_rec.front_side_fragment_program_mode, dsmodel::DepthBias{ shadow_rec.depth_bias_slope, shadow_rec.depth_bias_unit }, q_front };
            const dsmodel::FaceState back_face{ shadow_rec.back_depth_func, shadow_rec.back_depth_write_mode, shadow_rec.back_polygon_mode,
                shadow_rec.back_side_fragment_program_mode, shadow_bias.back, q_back };
            const dsmodel::FacePlan plan = dsmodel::plan_faces(shadow_rec.two_sided == SCE_GXM_TWO_SIDED_ENABLED, shadow_rec.cull_mode, front_face, back_face);
            const dsmodel::PassList passes = dsmodel::passes_for(plan);

            const SceGxmPrimitiveType pipe_type = eds_topo ? eds_pipeline_primitive_type(draw_type) : draw_type;
            const bool stencil_active = pipe_stencil_test && !(state.features.use_mask_bit && fragment_program_gxm->is_maskupdate);
            const uint64_t pipe_vertex_key = state.use_vertex_input_dynamic_state ? vertex_vids_key(*vertex_program_gxm) : vertex_program_gxm->key_hash;

            for (uint32_t i = 0; i < passes.count; i++) {
                const dsmodel::PassVariant variant = passes.variant[i];
                const dsmodel::PassVariant pipe_variant = eds_ds_both ? dsmodel::PassVariant::Front : variant;

                alignas(GxmRecordState) uint8_t prefix[record_pipeline_len];
                canonicalize_pipeline_record(prefix, shadow_rec, eds_mask, variant, stencil_active);

                const auto [key, check] = compute_pipeline_key(
                    prefix, shadow_rec.color_surface.colorFormat, fragment_program.blending_hash, pipe_vertex_key,
                    pipe_type, shader::FetchLift::None, ds_info, pipe_depth_test, pipe_stencil_test, pipe_variant, samples,
                    fragment_format_key(fragment_program.format_type_units, fragment_program.format_count_units, fragment_program.format_range_units, shadow_hints.fragment_textures), pipeline_checks);

                const auto it = pipelines.find(key);
                if (it != pipelines.end() && it->second != nullptr)
                    continue;
                if (!seen_keys.insert(key).second)
                    continue;

                SceneCompileJob job;
                job.key = key;
                job.check = check;
                job.already_in_cache = (it != pipelines.end() && it->second == nullptr);
                job.pipe_type = pipe_type;
                job.draw_type = draw_type;
                job.variant = variant;
                job.render_pass = render_pass;
                job.vertex_program_gxm = vertex_program_gxm;
                job.fragment_program_gxm = fragment_program_gxm;
                job.vertex_source = capture_program_source(*vertex_program_gxm, mem);
                job.fragment_source = capture_program_source(*fragment_program_gxm, mem);
                job.record = shadow_rec;
                job.hints = shadow_hints;
                job.hints.color_format = shadow_rec.color_surface.colorFormat;
                set_vertex_hints(job.hints, *vertex_program_gxm, state.features.enable_memory_mapping);
                job.hints.fetch_as_one = false;
                job.hints.fetch_as_zero = false;
                job.hints.fetch_as_blend = false;
                job.hints.fetch_watched = false;
                job.hints.fetch_slope = false;
                candidates.push_back(std::move(job));
            }
            break;
        }

        default:
            break;
        }
    }

    if (candidates.size() < 2)
        return;

    std::vector<SceneCompileJob> jobs;
    jobs.reserve(candidates.size());

    for (SceneCompileJob &cand : candidates) {
        if (state.use_vertex_input_dynamic_state && state.use_graphics_pipeline_library)
            (void)get_vertex_input_dynamic(*cand.vertex_program_gxm, mem);
        if (cand.fragment_program_gxm->renderer_data->varying_input_mask == 0xFFFFFFFFu)
            cand.fragment_program_gxm->renderer_data->varying_input_mask = fragment_varying_input_mask(*cand.fragment_source.get());

        if (state.persist_shader_cache) {
            if (make_prewarm_entry(cand.prewarm_entry, cand.key, cand.check, cand.draw_type, cand.render_pass,
                    *cand.vertex_program_gxm, *cand.fragment_program_gxm, cand.record, cand.hints, ds_info, cand.variant, samples)) {
                cand.has_prewarm_entry = true;
                const auto claim = prewarm.claim(cand.key, cand.check, cand.prewarm_entry.state, false, prewarm_lend_priority);
                if (claim.kind == PrewarmScheduler::Claim::Ready) {
                    pipelines[cand.key] = std::bit_cast<vk::Pipeline>(claim.handle);
                    prewarm_note_use(std::move(cand.prewarm_entry), false);
                    continue;
                }
                if (claim.kind == PrewarmScheduler::Claim::Running)
                    continue;
                if (claim.kind == PrewarmScheduler::Claim::Mismatch && claim.handle)
                    destroy_pipeline(std::bit_cast<vk::Pipeline>(claim.handle));
                cand.prewarm_is_new = (claim.kind == PrewarmScheduler::Claim::NotListed);
            } else {
                std::lock_guard<std::mutex> guard(prewarm_list_mutex);
                prewarm_unrecorded++;
            }
        }
        jobs.push_back(std::move(cand));
    }

    const PrewarmWorkers::Hold hold(prewarm_workers);
    if (jobs.size() < 2) {
        for (SceneCompileJob &job : jobs) {
            COMPILE_SCOPE(SyncCompile);
            settle_pair(*job.vertex_program_gxm, *job.fragment_program_gxm);
            const vk::Pipeline compiled = compile_pipeline(
                job.pipe_type, job.render_pass, *job.vertex_program_gxm, *job.fragment_program_gxm,
                job.vertex_source, job.fragment_source, job.record, job.hints, mem, ds_info, job.variant,
                samples, false, state.use_graphics_pipeline_library ? job.key : 0);
            if (compiled) {
                pipelines[job.key] = compiled;
                if (!job.already_in_cache)
                    state.shaders_count_compiled++;
                (job.already_in_cache ? renderer::shader_cache_stats().pipelines_cached : renderer::shader_cache_stats().pipelines_compiled)++;
                if (job.has_prewarm_entry)
                    prewarm_note_use(std::move(job.prewarm_entry), job.prewarm_is_new);
                const auto time_s = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                next_pipeline_cache_save = time_s + pipeline_cache_save_delay;
            }
        }
        return;
    }

    COMPILE_SCOPE(ScenePrecompile);
    const uint32_t hw = std::thread::hardware_concurrency();
    // a small core would only make the scene wait for the last pipeline
    const uint32_t fast = static_cast<uint32_t>(std::popcount(compile_cores()));
    const size_t total_threads = static_cast<size_t>(std::clamp(fast ? fast : hw > 2u ? hw - 2u : 2u, 2u, 6u));
    if (scene_compile_pool.workers.empty()) {
        const size_t bg_workers = total_threads - 1;
        scene_compile_pool.workers.reserve(bg_workers);
        for (size_t i = 0; i < bg_workers; i++) {
            scene_compile_pool.workers.emplace_back([this] {
                set_thread_cores(prewarm_thread_id(), true);
                uint64_t seen_epoch = 0;
                for (;;) {
                    void (*fn)(PipelineCache *, void *, size_t) = nullptr;
                    void *ctx_ptr = nullptr;
                    size_t count = 0;
                    {
                        std::unique_lock<std::mutex> lock(scene_compile_pool.mutex);
                        scene_compile_pool.cv_work.wait(lock, [&] {
                            return scene_compile_pool.stop || scene_compile_pool.epoch != seen_epoch;
                        });
                        if (scene_compile_pool.stop)
                            return;
                        seen_epoch = scene_compile_pool.epoch;
                        fn = scene_compile_pool.run_job;
                        ctx_ptr = scene_compile_pool.job_ctx;
                        count = scene_compile_pool.job_count;
                    }
                    while (true) {
                        const size_t idx = scene_compile_pool.next_index.fetch_add(1, std::memory_order_relaxed);
                        if (idx >= count)
                            break;
                        fn(this, ctx_ptr, idx);
                    }
                    {
                        std::lock_guard<std::mutex> lock(scene_compile_pool.mutex);
                        if (--scene_compile_pool.active_workers == 0)
                            scene_compile_pool.cv_done.notify_one();
                    }
                }
            });
        }
    }

    struct DispatchCtx {
        std::vector<SceneCompileJob> *jobs;
        MemState *mem;
        PipelineDsInfo ds_info;
        vk::SampleCountFlagBits samples;
        bool use_gpl;
    } dispatch{ &jobs, &mem, ds_info, samples, state.use_graphics_pipeline_library };

    const auto run_one = +[](PipelineCache *self, void *ctx_v, size_t idx) {
        auto *d = static_cast<DispatchCtx *>(ctx_v);
        SceneCompileJob &job = (*d->jobs)[idx];
        COMPILE_SCOPE(SceneCompile);
        self->settle_pair(*job.vertex_program_gxm, *job.fragment_program_gxm);
        job.result = self->compile_pipeline(
            job.pipe_type, job.render_pass, *job.vertex_program_gxm, *job.fragment_program_gxm,
            job.vertex_source, job.fragment_source, job.record, job.hints, *d->mem, d->ds_info, job.variant,
            d->samples, false, d->use_gpl ? job.key : 0);
    };

    {
        std::lock_guard<std::mutex> lock(scene_compile_pool.mutex);
        scene_compile_pool.next_index.store(0, std::memory_order_release);
        scene_compile_pool.job_count = jobs.size();
        scene_compile_pool.run_job = run_one;
        scene_compile_pool.job_ctx = &dispatch;
        scene_compile_pool.active_workers = scene_compile_pool.workers.size();
        scene_compile_pool.epoch++;
    }
    scene_compile_pool.cv_work.notify_all();

    while (true) {
        const size_t idx = scene_compile_pool.next_index.fetch_add(1, std::memory_order_relaxed);
        if (idx >= jobs.size())
            break;
        run_one(this, &dispatch, idx);
    }

    {
        std::unique_lock<std::mutex> lock(scene_compile_pool.mutex);
        scene_compile_pool.cv_done.wait(lock, [&] {
            return scene_compile_pool.active_workers == 0;
        });
    }

    bool any_compiled = false;
    for (SceneCompileJob &job : jobs) {
        if (job.result) {
            pipelines[job.key] = job.result;
            any_compiled = true;
            if (!job.already_in_cache)
                state.shaders_count_compiled++;
            (job.already_in_cache ? renderer::shader_cache_stats().pipelines_cached : renderer::shader_cache_stats().pipelines_compiled)++;
            if (job.has_prewarm_entry)
                prewarm_note_use(std::move(job.prewarm_entry), job.prewarm_is_new);
        }
    }
    if (any_compiled) {
        const auto time_s = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        next_pipeline_cache_save = time_s + pipeline_cache_save_delay;
    }
}

bool scene_blends_ahead(VKContext &context, Command *first_cmd, Command *last_cmd, MemState &mem) {
    raw_copy::SceneAhead scene;
    const SceGxmFragmentProgram *program = context.record.fragment_program.get(mem);
    bool blends = false, reads_colour = false, looked_at = false;
    for (Command *cmd = first_cmd; cmd; cmd = cmd == last_cmd ? nullptr : cmd->next) {
        prefetch_commands_behind(cmd);
        switch (cmd->opcode) {
        case CommandOpcode::SetContext:
        case CommandOpcode::DestroyContext:
        case CommandOpcode::DestroyRenderTarget:
        case CommandOpcode::NewFrame:
            return scene.blends();
        case CommandOpcode::SetState: {
            CommandHelper helper(cmd);
            if (helper.pop<GXMState>() != GXMState::Program)
                break;
            const Ptr<void> next = helper.pop<Ptr<void>>();
            if (helper.pop<bool>()) {
                program = next.cast<SceGxmFragmentProgram>().get(mem);
                if (!is_live_program(program, mem))
                    program = nullptr;
                looked_at = false;
            }
            break;
        }
        case CommandOpcode::Draw:
            if (!program || !program->renderer_data || program->is_maskupdate)
                break;
            if (!looked_at) {
                const auto &host = *reinterpret_cast<const VKFragmentProgram *>(program->renderer_data.get());
                const SceGxmProgram *gxp = get_program(*program, mem);
                reads_colour = gxp && gxp->is_frag_color_used();
                // (what a program adds by itself is blended as well: decide_fetch_lift)
                blends = host.blending.blendEnable || (reads_colour && context.state.pipeline_cache.adds_to_colour(*program, *gxp));
                looked_at = true;
            }
            if (!scene.draw(blends, reads_colour))
                return scene.blends();
            break;
        default:
            break;
        }
    }
    return scene.blends();
}

void precompile_scene_pipelines(VKContext &context, Command *first_cmd, Command *last_cmd, MemState &mem) {
    context.state.pipeline_cache.precompile_scene_pipelines(context, first_cmd, last_cmd, mem);
}
} // namespace renderer::vulkan
