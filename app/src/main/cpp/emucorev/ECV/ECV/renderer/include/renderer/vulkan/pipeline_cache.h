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

#include <blockingconcurrentqueue.h>
#include <renderer/compile_gate.h>
#include <renderer/pair_guess.h>
#include <renderer/pipeline_prewarm.h>
#include <renderer/program_store.h>
#include <renderer/shader_variant.h>
#include <renderer/vulkan/buffer_store_model.h>
#include <renderer/vulkan/depth_stencil_model.h>
#include <renderer/vulkan/pipeline_fast_key.h>
#include <shader/fetch_lift.h>
#include <util/containers.h>
#include <util/fs.h>
#include <vkutil/vkutil.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct SceGxmProgram;
struct SceGxmFragmentProgram;
struct SceGxmVertexProgram;
enum SceGxmPrimitiveType : uint32_t;
struct MemState;

using Sha256Hash = std::array<uint8_t, 32>;

namespace shader {
struct Hints;
}

namespace renderer {

struct FragmentProgram;
struct GxmRecordState;
struct ProgramSource;

namespace vulkan {
struct PipelineCacheIdentity;
struct VKState;
struct VKContext;
struct CompileRequest;
struct VertexInputDynamicCache;

// For a thread with little work that somebody waits for (fast_cores.h)
void keep_this_thread_on_fast_cores();

// What the pipeline needs to know about the depth/stencil attachment of the scene (the render pass handle alone does not tell)
struct PipelineDsInfo {
    vk::Format format = vk::Format::eUndefined;
    bool depth_test = true;
    bool stencil_test = true;
    bool raw_dropped = false; // an F16F16F16F16 surface without its second copy as whole numbers (raw_copy_policy.h)
};

using PipelineCompileQueue = moodycamel::BlockingConcurrentQueue<CompileRequest *>;

// The arguments a render pass was made with (retrieve_render_pass), so a pipeline prewarm can ask for the same pass again
struct RenderPassArgs {
    uint32_t format = 0;
    uint32_t ds_format = 0; // resolved (never eUndefined)
    uint8_t depth_load = 0, stencil_load = 0, force_store = 0, is_color_transient = 0, no_color = 0, has_raw_attachment = 0;
    uint8_t pad[2] = {};
};

// The state a fragment module is specialized with (its specialization constants)
struct FragmentVariantState {
    bool is_srgb = false; // shader interlock: the shader does the gamma correction
    bool mask_test = false;
    bool sampler_casts = false;
    bool rounding_target = false; // the attachment rounds the colour (ROUNDING_TARGET_SPECIALIZATION_ID)

    uint32_t bits() const {
        return (is_srgb ? 1u : 0u) | (mask_test ? 2u : 0u) | (sampler_casts ? 4u : 0u) | (rounding_target ? 8u : 0u);
    }
};

// GXP vertex outputs -> varying locations written (bit = location), the vertex_output_mask of the paired fragment shader
uint32_t vertex_varying_location_mask(const SceGxmProgram &vertex_program);
// GXP fragment inputs -> varying locations read (bits 0..13); used to normalize vertex_output_mask
uint32_t fragment_varying_input_mask(const SceGxmProgram &fragment_program);

// the attachment of the record rounds a colour to bytes by itself (shader::ROUNDING_TARGET_SPECIALIZATION_ID)
bool attachment_rounds(VKState &state, const GxmRecordState &record);

class PipelineCache {
    friend struct VKState;

public:
    // fetch_lift.h: the analysis of a fetching fragment program variant (render thread only), translated on first use. A null slot never
    // lifts; the caller empties the slot when the analysis refuses the program for good.
    // The program reads the colour it overwrites only to add something to it (shader/fetch_add.h), and nothing but that is asked of its draw.
    // Looked at once per program.
    ::shader::FloatFetch float_fetch(const SceGxmFragmentProgram &program, const SceGxmProgram &gxp);
    bool adds_to_colour(const SceGxmFragmentProgram &program, const SceGxmProgram &gxp) { return float_fetch(program, gxp) == ::shader::FloatFetch::Adds; }
    std::shared_ptr<::shader::FetchLiftModule> &fetch_lift_slot(const SceGxmProgram &program, const FragmentProgram &fragment_program, const shader::Hints &hints, bool rounding_target);
    // cull mode of a draw of this variant (a split draw culls the other facing on top of the guest mode)
    static vk::CullModeFlags draw_cull_mode(SceGxmCullMode guest, dsmodel::PassVariant variant);
    // canonical primitive type for pipeline keys when VK_EXT_extended_dynamic_state makes topology dynamic within a topology class
    static constexpr SceGxmPrimitiveType eds_pipeline_primitive_type(SceGxmPrimitiveType type) {
        return renderer::vulkan::eds_pipeline_primitive_type(type);
    }
    uint64_t vertex_vids_key(const SceGxmVertexProgram &vertex_program);
    const VertexInputDynamicCache &get_vertex_input_dynamic(const SceGxmVertexProgram &vertex_program, MemState &mem);
    // Measurement switch (lab A/B, debug builds): in-place compiles for a fixed time, the behaviour before the load warm-up.
    void force_sync_compilation_for(std::chrono::milliseconds duration) {
        const auto until = std::chrono::steady_clock::now() + duration;
        sync_compile_until_ns.store(std::chrono::duration_cast<std::chrono::nanoseconds>(until.time_since_epoch()).count(), std::memory_order_release);
    }

    // While a loaded state prepares its first frames every new pipeline compiles in place (no skipped draws), until switched off.
    // Measured on the Anbernic: compiling on the worker threads instead did not shorten the load (the driver is the limit) and made
    // device loss during the first big scene more likely.
    void force_sync_compilation(bool on) {
        sync_compile_until_ns.store(on ? std::numeric_limits<int64_t>::max() : 0, std::memory_order_release);
    }

private:
    VKState &state;

    // are we performing pipeline compilation on a parallel thread?
    bool use_async_compilation = false;
    // Until this steady_clock time (ns since epoch) new pipelines compile synchronously even with
    // async compilation on: after a save-state restore every pipeline is new, and skipping their
    // draws while they compile made objects/textures pop in for seconds.
    std::atomic<int64_t> sync_compile_until_ns{ 0 };
    // how many threads are used in case async compilation is enabled
    int nb_worker_threads = 0;

    // does the GPU support vertex attributes with 3 components (like R16G16B16_UNORM), some (like AMD GPUs) don't
    // this is needed when creating the input state
    std::set<vk::Format> unsupported_rgb_vertex_attribute_formats{};
    // does the GPU support SCALED vertex attribute formats (like R8G8_USCALED), some Android GPUs don't
    // we need this information both while creating the pipeline and generating the shader
    bool support_scaled_vertex_attribute;
    // does the GPU support rasterized color attachment (i.e coherent texture fetch)
    // this is needed to properly emulate frag color access in a way similar to opengl framebuffer fetch
    bool support_coherent_framebuffer_fetch;

    // how much time should we wait after the last shader compilation
    // to update the disk-saved shader cache (in seconds)
    static constexpr int pipeline_cache_save_delay = 15;

    vk::PipelineCache pipeline_cache;
    std::shared_mutex pipeline_cache_mutex;
    // a save is queued or being written by the cache writer thread
    std::atomic<bool> cache_save_running{ false };
    // writer thread: serialises the driver cache and replaces the file
    void write_pipeline_cache(const PipelineCacheIdentity &identity, const std::vector<uint64_t> &keys, const fs::path &path);

    struct SceneCompilePool {
        std::vector<std::thread> workers;
        std::mutex mutex;
        std::condition_variable cv_work;
        std::condition_variable cv_done;
        std::atomic<size_t> next_index{ 0 };
        size_t job_count = 0;
        size_t active_workers = 0;
        uint64_t epoch = 0;
        bool stop = false;
        void (*run_job)(PipelineCache *self, void *ctx, size_t job_idx) = nullptr;
        void *job_ctx = nullptr;
    } scene_compile_pool;

    // first index: 0 if color is backed by memory, 1 otherwise
    // second index: 1 if the depth aspect is loaded at scene start, 0 if cleared
    // third index: 1 if the stencil aspect is loaded at scene start, 0 if cleared
    // fourth index: 1 if depth-stencil is force stored, 0 otherwise
    // keyed by (colour format << 32 | depth/stencil format): a pass is only compatible with its own attachment formats
    std::map<uint64_t, vk::RenderPass> render_passes[2][2][2][2];
    // variants carrying the raw u16 attachment
    std::map<uint64_t, vk::RenderPass> render_passes_with_raw[2][2][2];
    // render passes used along shader interlock
    std::map<uint64_t, vk::RenderPass> shader_interlock_pass;

    // only used when accessing the shaders map
    std::mutex shaders_mutex;
    // because of multithreading, we want the pointers to remain stable
    // each entry is compiled by one thread, the others wait on its gate (never touch it without the gate)
    unordered_map_stable<Sha256Hash, CompileGate<vk::ShaderModule>> shaders;
    unordered_map_stable<uint64_t, vk::Pipeline> pipelines;
    std::unordered_map<FragmentVariantKey, std::shared_ptr<::shader::FetchLiftModule>, FragmentVariantKey::Hash> fetch_lift_modules;
    // P14: a second, independently seeded 64-bit hash of the same state per pipeline key. Together they make the identity 128 bits wide;
    // a key whose check differs is a collision between two different states and is re-keyed instead of reusing the wrong pipeline.
    std::unordered_map<uint64_t, uint64_t> pipeline_checks;
    // the last ready pipeline retrieve_pipeline returned and the inputs it was chosen for per pass variant (render thread only; dropped in cleanup)
    PipelineFastKey<vk::Pipeline> last_pipeline_key[4]; // by dsmodel::PassVariant

    // no memory mapping: modules whose guest buffer container is written by the shader (buffer_store_model.h), and for each pipeline which of its
    // stages (buffer_store::Stage bits) hold such a module; both under shaders_mutex
    std::unordered_set<VkShaderModule> container_writable_modules;
    buffer_store::PipelineStores pipeline_store_stages;
    void note_module_stores(vk::ShaderModule module, const uint32_t *words, size_t count);
    // every pipeline this cache made is destroyed here (its store stages go with it)
    void destroy_pipeline(vk::Pipeline pipeline);

    // reads a precompiled module from the shader cache directory, does not touch the shaders map
    vk::ShaderModule load_cached_shader_module(const Sha256Hash &hash);
    vk::PipelineShaderStageCreateInfo try_retrieve_shader(const SceGxmProgram *program, const Sha256Hash &hash, bool is_vertex, bool maskupdate, const shader::Hints &hints, const FragmentVariantState &variant = {}, Sha256Hash *out_variant_hash = nullptr);
    vk::PipelineShaderStageCreateInfo retrieve_shader(const SceGxmProgram *program, const Sha256Hash &hash, bool is_vertex, bool maskupdate, MemState &mem, const shader::Hints &hints, const FragmentVariantState &variant = {}, Sha256Hash *out_variant_hash = nullptr);
    vk::PipelineVertexInputStateCreateInfo get_vertex_input_state(const SceGxmVertexProgram &vertex_program, MemState &mem);

    // render passes are made on the render thread and by the prewarm workers
    std::mutex render_pass_mutex;
    std::unordered_map<VkRenderPass, RenderPassArgs> render_pass_args;
    RenderPassArgs last_scene_rp_args{};

    // Per-title pipeline prewarm (pipeline_prewarm.h): the pipelines used in earlier sessions are re-created in the background as
    // soon as both their programs are registered, and a program's shaders are translated at registration
    PrewarmScheduler prewarm;
    // registered program objects by prewarm identity (guarded; a job pins the objects through compile_threads_on)
    std::mutex prewarm_programs_mutex;
    std::unordered_map<uint64_t, std::vector<SceGxmVertexProgram *>> prewarm_vertex_programs;
    std::unordered_map<uint64_t, std::vector<SceGxmFragmentProgram *>> prewarm_fragment_programs;
    // the list written at the next save: this session's first uses, then the loaded list
    std::mutex prewarm_list_mutex;
    std::vector<PrewarmEntry> prewarm_fresh; // first uses not handed to a save yet (a save takes them in O(1))
    std::unordered_set<uint64_t> prewarm_used_keys; // every first use of the session
    std::shared_ptr<const std::vector<PrewarmEntry>> prewarm_loaded;
    // this session's first uses handed to saves so far: only the writer thread touches the vector (its jobs run one at a time)
    std::shared_ptr<std::vector<PrewarmEntry>> prewarm_saved;
    size_t prewarm_new = 0; // first uses not in the list
    size_t prewarm_unrecorded = 0; // first uses whose render pass cannot be re-made (MSAA passes)
    std::string prewarm_last_line;
    void prewarm_run(const PrewarmJob &job);
    void prewarm_enqueue(const std::vector<PrewarmJob> &jobs);
    void prewarm_destroy(const std::vector<uint64_t> &handles);
    PrewarmListIdentity prewarm_identity();
    // the list entry of a draw's pipeline (false: its render pass cannot be made again)
    bool make_prewarm_entry(PrewarmEntry &entry, uint64_t key, uint64_t check, SceGxmPrimitiveType type, vk::RenderPass render_pass, const SceGxmVertexProgram &vertex_program_gxm, const SceGxmFragmentProgram &fragment_program_gxm, const GxmRecordState &record, const shader::Hints &hints, const PipelineDsInfo &ds, dsmodel::PassVariant variant, vk::SampleCountFlagBits samples);
    void prewarm_note_use(PrewarmEntry &&entry, bool is_new);

    // Pairs no earlier session used (PrewarmPairs). What they are drawn to is only known at the draw: assumed to be what this session
    // drew most often with the same output register format.
    struct PairTarget {
        SceGxmColorFormat color_format = SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR;
        bool gamma = false;
        bool mask_test = false;
        PipelineDsInfo ds;
        RenderPassArgs pass;
        uint32_t uses = 0;
    };
    PrewarmPairs prewarm_pairs;
    PairGuess pair_guess; // the partners of the programs whose pair the game does not name
    PrewarmWorkers::Spare next_guess();
    LoadingSignal loading_signal;
    CurrentShelf program_shelf;
    // the programs of the file, registered in the place of the game's until the game ends or a save state is loaded
    std::vector<std::unique_ptr<SceGxmVertexProgram>> stored_vertex_programs;
    std::vector<std::unique_ptr<SceGxmFragmentProgram>> stored_fragment_programs;
    void drop_stored_programs(); // no worker runs
    void shelve(const SceGxmVertexProgram &program, uint64_t id);
    void shelve(const SceGxmFragmentProgram &program, uint64_t id);
    void note_drawn_pair(uint64_t fragment_id, uint64_t vertex_id);
    std::mutex pair_targets_mutex;
    std::array<std::vector<PairTarget>, 9> pair_targets; // by SceGxmOutputRegisterFormat
    std::unordered_set<uint64_t> pair_targets_built; // pair_target_key()
    static uint64_t pair_target_key(const PrewarmPairs::Pair &pair, const PairTarget &target);
    // true: enough is drawn to this surface now that the pairs built before are worth building for it as well
    bool note_pair_target(const SceGxmFragmentProgram &program, const GxmRecordState &record, const PipelineDsInfo &ds, const RenderPassArgs &pass);
    PairTarget assumed_pair_target(const SceGxmFragmentProgram &program);
    // the surface such programs are drawn to most of those this pair was not built for yet; take: it is built now
    std::optional<PairTarget> next_pair_target(const SceGxmFragmentProgram &program, const PrewarmPairs::Pair &pair, bool take);
    void prewarm_enqueue_pairs(const std::vector<PrewarmPairs::Pair> &pairs);
    // before a pipeline of these programs is made: takes the pair over from the background, or waits for it when it is being built
    void settle_pair(const SceGxmVertexProgram &vertex_program, const SceGxmFragmentProgram &fragment_program);

    // Cold-cache per-session deduplication of background shader prewarm jobs
    std::unordered_set<uint64_t> prewarm_cold_vs_enqueued;
    std::unordered_set<uint64_t> prewarm_cold_fs_enqueued;

    std::unordered_map<uint64_t, vk::Pipeline> computed_vertices;
    vk::PipelineLayout computed_vertices_layouts[17]{};

    // VK_EXT_graphics_pipeline_library caches + independent descriptor set layouts + async LTO worker
    vk::PipelineLayout gpl_vert_layouts[17]{};
    vk::PipelineLayout gpl_frag_layouts[17]{};
    std::mutex gpl_libs_mutex;
    unordered_map_stable<uint64_t, CompileGate<vk::Pipeline>> gpl_vi_libs;
    unordered_map_stable<uint64_t, CompileGate<vk::Pipeline>> gpl_vs_libs;
    unordered_map_stable<uint64_t, CompileGate<vk::Pipeline>> gpl_fs_libs;
    unordered_map_stable<uint64_t, CompileGate<vk::Pipeline>> gpl_fo_libs;
    struct GplLtoJob {
        uint64_t key = 0;
        std::array<vk::Pipeline, 4> libs{};
        vk::PipelineLayout layout = nullptr;
        uint8_t store_stages = 0;
    };
    struct GplLtoResult {
        uint64_t key = 0;
        vk::Pipeline pipeline = nullptr;
        uint8_t store_stages = 0;
    };
    std::mutex gpl_lto_mutex;
    std::condition_variable gpl_lto_cv;
    std::deque<GplLtoJob> gpl_lto_queue;
    std::unordered_set<uint64_t> gpl_lto_enqueued;
    bool gpl_lto_stop = false;
    std::thread gpl_lto_thread;
    std::atomic<bool> gpl_lto_has_completed{ false };
    std::mutex gpl_lto_completed_mutex;
    std::vector<GplLtoResult> gpl_lto_completed;
    std::vector<vk::Pipeline> gpl_retired_pipelines;
    void gpl_lto_worker();
    void gpl_drain_completed();
    vk::Pipeline gpl_get_vi_lib(vk::PrimitiveTopology topology, const vk::PipelineVertexInputStateCreateInfo *static_vertex_input);
    vk::Pipeline gpl_get_vs_lib(const vk::PipelineShaderStageCreateInfo &vertex_shader, const Sha256Hash &vert_variant_hash, uint32_t vert_tex_count, vk::PolygonMode polygon_mode, bool depth_clamp, const RenderPassArgs &rp_args);
    vk::Pipeline gpl_get_fs_lib(const vk::PipelineShaderStageCreateInfo *fragment_shader, const Sha256Hash &frag_variant_hash, const FragmentVariantState &variant, uint32_t frag_tex_count, vk::SampleCountFlagBits samples, bool ms_color_input, const RenderPassArgs &rp_args, const vk::PipelineDepthStencilStateCreateInfo &ds_info);
    vk::Pipeline gpl_get_fo_lib(const vk::PipelineColorBlendStateCreateInfo &color_blending, vk::SampleCountFlagBits samples, const RenderPassArgs &rp_args);

    // queue containing request sent by the main thread to the compile threads
    PipelineCompileQueue pipeline_compile_queue;
    moodycamel::ProducerToken pipeline_compile_queue_token;
    std::vector<std::thread> worker_threads;

    // each pipeline compiler thread uses this function as its entrypoint
    void compiler_thread(MemState &mem);

    vk::Pipeline compile_pipeline(SceGxmPrimitiveType type, vk::RenderPass render_pass, const SceGxmVertexProgram &vertex_program_gxm, const SceGxmFragmentProgram &fragment_program_gxm, const ProgramSource &vertex_source, const ProgramSource &fragment_source, const GxmRecordState &record, const shader::Hints &hints, MemState &mem, const PipelineDsInfo &ds, dsmodel::PassVariant variant, vk::SampleCountFlagBits samples = vk::SampleCountFlagBits::e1, bool fail_on_compile_required = false, uint64_t lto_pipeline_key = 0);

public:
    // The vertex program as a compute shader (features.compute_vertex_stores): made on the first draw with it. Render thread only.
    struct ComputedVertices {
        vk::Pipeline pipeline;
        vk::PipelineLayout layout;
    };
    ComputedVertices retrieve_computed_vertices(const SceGxmVertexProgram &vertex_program, const shader::Hints &draw_hints, MemState &mem);
    bool uses_coherent_framebuffer_fetch() const { return support_coherent_framebuffer_fetch; }
    // start-up only, before any scene: the ROAA self-test failed; the render passes made so far (the test's) are dropped and every
    // render pass / pipeline from now on is built without the ROAA flags
    void drop_coherent_framebuffer_fetch();
    // if not 0, next time the pipeline cache should be saved (in seconds since epoch); set by the compile and prewarm workers
    std::atomic<uint64_t> next_pipeline_cache_save = std::numeric_limits<uint64_t>::max();
    // periodic save: a session that ends with a kill (lab runs, crashes) still leaves the cache of the last 30 s behind
    size_t last_saved_pipeline_count = 0;
    uint64_t last_save_time_s = 0;
    // The driver's cache for the emulator's own pipelines (blits, texture decoding, video conversion): saved with the game's, or
    // the first use of each in every session compiles on the render thread. Holds off a merge while the pipeline is made.
    struct DriverCache {
        std::shared_lock<std::shared_mutex> lock;
        vk::PipelineCache handle;
    };
    DriverCache driver_cache() {
        std::shared_lock<std::shared_mutex> lock(pipeline_cache_mutex);
        return { std::move(lock), pipeline_cache };
    }
    // when the last frame was presented (steady clock, ms); nothing is drawn for a while: a loading screen
    // a blob another build wrote is in use and has not proved itself yet (render thread; 0: no such blob)
    uint64_t foreign_blob_since_s = 0;
    // once a frame: the marker goes away after enough pipelines were made with that blob
    void watch_foreign_blob(uint64_t now_s, bool closing = false);

    // modified by the surface cache, estimates if it is safe to use async pipeline compilation
    // (i.e that it does not causes permanent graphical issues)
    bool can_use_deferred_compilation;

    vk::DescriptorSetLayout uniforms_layout;
    // used for the mask, color attachment
    vk::DescriptorSetLayout attachments_layout;
    std::array<vk::DescriptorSetLayout, 17> vertex_textures_layout;
    std::array<vk::DescriptorSetLayout, 17> fragment_textures_layout;

    // there are at most 16 different textures in the fragment shader, and 16 in the vertex shader
    // first index is vertex, second is fragment
    vk::PipelineLayout pipeline_layouts[17][17] = {};

    PipelineCache(VKState &state);
    ~PipelineCache();
    void init(bool support_rasterized_order_access);
    void cleanup();

    void read_pipeline_cache();
    // Snapshots what to save and hands it to the cache writer thread (flush_shader_cache_writes waits for it).
    void save_pipeline_cache();
    // the previous save is not on disk yet: the periodic save waits for it instead of queueing another one
    bool save_in_progress() const { return cache_save_running.load(std::memory_order_acquire); }

    vk::RenderPass retrieve_render_pass(vk::Format format, bool depth_load, bool stencil_load, bool force_store, bool is_color_transient, bool no_color = false, bool has_raw_attachment = false, vk::Format ds_format = vk::Format::eUndefined);
    // stage bits (buffer_store::Stage) of the pipeline whose shader stores into the guest buffers (always 0 with memory mapping)
    uint8_t pipeline_buffer_stores(vk::Pipeline pipeline);
    vk::Pipeline retrieve_pipeline(VKContext &context, SceGxmPrimitiveType &type, bool consider_for_async, MemState &mem, dsmodel::PassVariant variant = dsmodel::PassVariant::Front);

    // Pre-compile missing pipelines for draws in [first_cmd, last_cmd] across parallel worker threads
    // using private per-worker VkPipelineCaches merged into pipeline_cache afterward.
    void precompile_scene_pipelines(VKContext &context, void *first_cmd, void *last_cmd, MemState &mem);

    vk::ShaderModule precompile_shader(const Sha256Hash &hash);

    void set_async_compilation(bool enable);

    // pipeline prewarm (any thread: the GXM program calls run on guest threads)
    void prewarm_program_created(SceGxmVertexProgram &program);
    void prewarm_program_created(SceGxmFragmentProgram &program);
    // before the program's compile_threads_on is waited for and the object freed
    void prewarm_program_released(SceGxmVertexProgram &program);
    void prewarm_program_released(SceGxmFragmentProgram &program);
    // every program object is about to be torn down or overwritten (save-state load, game end): waits for running jobs
    void prewarm_forget_programs();
    // game launch: read_file after the shader cache manifest was accepted (read_pipeline_cache), else only a reset
    void prewarm_load_list(bool read_file = true);
    void prewarm_save_list();
    // Before the game starts: the programs of the pipelines in the list are read from the file and registered as if the game had made
    // them, so the workers build the pipelines at once. Returns how many there are.
    size_t prewarm_stored_programs();
    size_t prewarm_outstanding() { return prewarm.outstanding(); }
    // "prewarm: N pipelines from list, M ready before first use, K compiled on demand ..." (only when it changed)
    void prewarm_log();
    // end of the game: stop the workers for good (until the next prewarm_load_list), destroy what was created and never used
    void prewarm_stop();

private:
    // declared last: destroyed first, its threads run prewarm_run, which uses every member above
    PrewarmWorkers prewarm_workers;
};
} // namespace vulkan
} // namespace renderer
