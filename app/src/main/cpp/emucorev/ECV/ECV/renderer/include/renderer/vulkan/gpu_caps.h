// GPU capability layer + strategy table (docs/gpu-sync-tracker.md, section "Strategy table").
//
// GpuCaps is filled ONCE at device creation from what the driver exposes (features, extensions, properties, memory
// types). choose_strategy() is a pure function of GpuCaps (+ optional forced paths for A/B): the renderer never
// branches on vendor id or device name. Every path has a correct fallback further down its ladder.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace renderer::vulkan {

// Driver properties are allowed to contain line breaks; the probe caches store one key per line.
inline std::string driver_probe_cache_key(std::string_view identity) {
    std::string key;
    key.reserve(identity.size());
    for (const char c : identity) {
        if (c == '\\')
            key += "\\\\";
        else if (c == '\r')
            key += "\\r";
        else if (c == '\n')
            key += "\\n";
        else
            key += c;
    }
    return key;
}

// ---- driver identity and named rules --------------------------------------------------------------------------------------------
// Driver facts are keyed by vendorID + VkDriverId (+ driver version ranges), never by a model name. A driver we have no rule family for
// falls back to the generic policy: only paths that are correct on every conforming driver are chosen automatically.
struct GpuIdentity {
    uint32_t vendor_id = 0;
    uint32_t driver_id = 0; // VkDriverId (0 = not reported)
    uint32_t driver_version = 0;
};

enum class DriverFamily : uint8_t {
    Unknown,
    QualcommProprietary, // VK_DRIVER_ID_QUALCOMM_PROPRIETARY (8)
    MesaTurnip, // VK_DRIVER_ID_MESA_TURNIP (18)
    ArmProprietary, // VK_DRIVER_ID_ARM_PROPRIETARY (9)
    MesaOther, // radv, llvmpipe, panvk, v3dv, ...
    NvidiaProprietary, // (4)
    AmdProprietary, // (1, 2)
    IntelDriver, // (5, 6)
    ImaginationProprietary, // (7, 25)
    SamsungProprietary, // (21)
    SoftwareOrOther, // swiftshader, moltenvk
};

inline DriverFamily classify_driver(const GpuIdentity &id) {
    switch (id.driver_id) {
    case 8: return DriverFamily::QualcommProprietary;
    case 18: return DriverFamily::MesaTurnip;
    case 9: return DriverFamily::ArmProprietary;
    case 3: case 13: case 19: case 20: case 22: case 23: case 24: case 26: return DriverFamily::MesaOther;
    case 4: return DriverFamily::NvidiaProprietary;
    case 1: case 2: return DriverFamily::AmdProprietary;
    case 5: case 6: return DriverFamily::IntelDriver;
    case 7: case 25: return DriverFamily::ImaginationProprietary;
    case 21: return DriverFamily::SamsungProprietary;
    case 10: case 14: return DriverFamily::SoftwareOrOther;
    default: break;
    }
    return DriverFamily::Unknown; // driver id not reported (no VK_KHR_driver_properties): generic policy
}

inline const char *to_string(DriverFamily f) {
    switch (f) {
    case DriverFamily::QualcommProprietary: return "qcom-blob";
    case DriverFamily::MesaTurnip: return "turnip";
    case DriverFamily::ArmProprietary: return "arm-blob";
    case DriverFamily::MesaOther: return "mesa";
    case DriverFamily::NvidiaProprietary: return "nvidia";
    case DriverFamily::AmdProprietary: return "amd";
    case DriverFamily::IntelDriver: return "intel";
    case DriverFamily::ImaginationProprietary: return "imagination";
    case DriverFamily::SamsungProprietary: return "samsung";
    case DriverFamily::SoftwareOrOther: return "other";
    default: return "unknown";
    }
}

// What a rule changes. Effects are deliberately conservative: a rule may only take an automatic choice AWAY or demand a verification, it
// never enables something a driver did not offer.
enum class RuleEffect : uint8_t {
    FbfetchNeedsMeasurement, // the incoherent-framebuffer-fetch class (B025): the per-draw barrier rung is not trusted without a device A/B
    RoaaDestinationReadUnverified, // ROAA destination read has a known failure on a driver of the family: keep it, demand the startup self-test
    PipelineCacheStrict, // a foreign pipeline blob crashes the driver (B148): the cache identity check is mandatory (it always is; recorded for the log)
};

struct DriverRule {
    const char *name; // stable, shown in the log and the golden snapshot
    DriverFamily family;
    uint32_t min_driver_version; // inclusive, 0 = no lower bound
    uint32_t max_driver_version; // inclusive, 0 = no upper bound
    RuleEffect effect;
    bool provisional; // true = derived from one observation, not yet proven across drivers (the comment says where)
};

// The named rules. Every entry cites the bug it comes from; none keys on a model.
inline constexpr std::array<DriverRule, 3> driver_rules = { {
    // B025: Adreno 840 facade noise / cape flicker with the barrier fbfetch path on the stock driver, gone with a pass restart per fetch draw
    { "qcom-blob-fbfetch-barrier-b025", DriverFamily::QualcommProprietary, 0, 0, RuleEffect::FbfetchNeedsMeasurement, true },
    // docs/emucorex-renderer-lessons.md: ROAA destination read broken on an Arm Mali driver; the measurement, not the name, decides
    { "arm-blob-roaa-dest-read-unverified", DriverFamily::ArmProprietary, 0, 0, RuleEffect::RoaaDestinationReadUnverified, true },
    // B148: the Adreno blob crashed in vkCreateGraphicsPipelines with a pipeline cache written by another build
    { "qcom-blob-stale-pipeline-cache-b148", DriverFamily::QualcommProprietary, 0, 0, RuleEffect::PipelineCacheStrict, false },
} };

inline bool rule_matches(const DriverRule &r, const GpuIdentity &id) {
    return r.family == classify_driver(id) && (r.min_driver_version == 0 || id.driver_version >= r.min_driver_version)
        && (r.max_driver_version == 0 || id.driver_version <= r.max_driver_version);
}

// ---- driver facts --------------------------------------------------------------------------------------------
// The only place that looks at PCI vendor ids: code outside this header asks driver_facts() instead of comparing
// vendorID, VkDriverId or the device name.
inline constexpr uint32_t vendor_id_qualcomm = 0x5143;
inline constexpr uint32_t vendor_id_nvidia = 0x10DE;
inline constexpr uint32_t vendor_id_arm = 0x13B5;

inline bool is_arm_proprietary(const GpuIdentity &id) {
    const DriverFamily family = classify_driver(id);
    return family == DriverFamily::ArmProprietary || (id.vendor_id == vendor_id_arm && family == DriverFamily::Unknown);
}

struct DriverFacts {
    // adrenotools can replace the system driver: any Qualcomm GPU, stock blob or Turnip
    bool custom_driver_capable = false;
    bool stock_adreno = false;
    // stock Adreno blob: under heavy load it drops a render pass that also draws ImGui, so the GUI gets its own pass
    bool present_gui_in_own_pass = false;
    // Turnip: swapchain images are created without storage usage
    bool swapchain_storage_unsupported = false;
    // Arm's stock Mali driver can lose the device during a burst of adaptive texture-decode submissions.
    bool fixed_texture_decode_budget = false;
    // Arm's stock Mali driver forgets the dynamic stencil test and operations when any other state is recorded after them
    // (stencil_dynamic.h): they have to be recorded before every draw, also when they stay the same.
    bool stencil_ops_lost = false;
    // Adreno (every driver): the vertex fetch reads a component at any address, as the GPU of the console does. Mali reads wrong bytes
    // where a component that is not aligned crosses a cache line.
    bool fetches_unaligned_vertices = false;
    // Adreno (the stock driver and Turnip): a copy between images of different formats goes through a picture made for it (bit_copies.h)
    bool converting_copies_allocate = false;
    // desktop NVIDIA: mprotect works on buffers imported with VK_EXT_external_memory_host
    bool mprotect_on_imported_host_memory = false;
};

inline DriverFacts driver_facts(const GpuIdentity &id) {
    DriverFacts f;
    const DriverFamily family = classify_driver(id);
    const bool qualcomm = id.vendor_id == vendor_id_qualcomm;
    f.custom_driver_capable = qualcomm;
    bool stock_adreno = family == DriverFamily::QualcommProprietary;
    bool turnip = family == DriverFamily::MesaTurnip;
    if (qualcomm && family == DriverFamily::Unknown) {
        // no VK_KHR_driver_properties (and some Turnip builds lack "Turnip" in the device name): the stock blob
        // reports a major driver version of 100 or more, Turnip a smaller one
        stock_adreno = (id.driver_version >> 22) >= 100;
        turnip = !stock_adreno;
    }
    f.stock_adreno = stock_adreno;
    f.present_gui_in_own_pass = stock_adreno;
    f.swapchain_storage_unsupported = turnip;
    f.fixed_texture_decode_budget = is_arm_proprietary(id);
    f.stencil_ops_lost = is_arm_proprietary(id);
    f.fetches_unaligned_vertices = qualcomm;
    f.converting_copies_allocate = qualcomm;
    f.mprotect_on_imported_host_memory = id.vendor_id == vendor_id_nvidia || family == DriverFamily::NvidiaProprietary;
    return f;
}

inline bool is_qualcomm_proprietary(const GpuIdentity &id) {
    return driver_facts(id).stock_adreno;
}

inline bool needs_adreno_fbfetch_pass_split(const GpuIdentity &id, std::string_view name) {
    if (!driver_facts(id).stock_adreno || !name.starts_with("Adreno"))
        return false;
    name.remove_prefix(std::string_view("Adreno").size());
    name.remove_prefix(std::min(name.find_first_not_of(" \t"), name.size()));
    if (name.starts_with("(TM)")) {
        name.remove_prefix(std::string_view("(TM)").size());
        name.remove_prefix(std::min(name.find_first_not_of(" \t"), name.size()));
    }
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    return name.size() >= 3 && name[0] == '8' && digit(name[1]) && digit(name[2])
        && (name.size() == 3 || !digit(name[3]));
}

inline bool needs_mali_fence_tracking(const GpuIdentity &id, std::string_view name) {
    if (!is_arm_proprietary(id))
        return false;
    // Killzone can lose the device on the G57 timeline path. Use fences there and on older Bifrost GPUs.
    constexpr std::array<std::string_view, 7> models = {
        "Mali-G31", "Mali-G51", "Mali-G52", "Mali-G57", "Mali-G71", "Mali-G72", "Mali-G76"
    };
    return std::ranges::find(models, name.substr(0, name.find(' '))) != models.end();
}

// Memory mapping method values (renderer MappingMethod) and their stable names (capture manifest, ECVLAB `paths` line).
inline constexpr int mapping_method_auto = -1;
inline constexpr int mapping_method_disabled = 0;
inline constexpr int mapping_method_double_buffer = 1;
inline constexpr int mapping_method_external_host = 2;
inline constexpr int mapping_method_page_table = 3;
inline constexpr int mapping_method_native_buffer = 4;
inline const char *mapping_method_name(int method) {
    switch (method) {
    case mapping_method_auto: return "auto";
    case mapping_method_disabled: return "disabled";
    case mapping_method_double_buffer: return "double-buffer";
    case mapping_method_external_host: return "external-host";
    case mapping_method_page_table: return "page-table";
    case mapping_method_native_buffer: return "native-buffer";
    default: return "?";
    }
}

// Zero-copy mapping start-up self-test (native_buffer.cpp): an AHardwareBuffer is imported exactly like a guest range, then
//   coherency: CPU writes through the locked pointer -> a compute shader reads them through the buffer device address, and the
//              shader's writes -> CPU reads through the same pointer (several rounds, caches primed so a non-coherent pair is seen),
//   traps:     mprotect read and write traps fire on the mapping (texture/surface write traps depend on them),
//   atomics:   ARM64 exclusives work on it (guest atomics run straight on guest RAM),
//   CPU speed: read/write bandwidth of the mapping against ordinary process memory, measured back to back on one core. Guest code
//              reads its RAM all the time: an uncached (write-combined) mapping would cost far more than the copies it saves.
// The verdict is correctness first, then speed. Anything but Pass keeps the double buffer.
enum class ZeroCopyVerdict : uint8_t { NotRun, Pass, FailImport, FailCoherency, FailTrap, FailAtomics, FailSlowCpu };
inline const char *to_string(ZeroCopyVerdict v) {
    switch (v) {
    case ZeroCopyVerdict::Pass: return "pass";
    case ZeroCopyVerdict::FailImport: return "fail-import";
    case ZeroCopyVerdict::FailCoherency: return "fail-coherency";
    case ZeroCopyVerdict::FailTrap: return "fail-trap";
    case ZeroCopyVerdict::FailAtomics: return "fail-atomics";
    case ZeroCopyVerdict::FailSlowCpu: return "fail-slow-cpu";
    default: return "notrun";
    }
}
inline ZeroCopyVerdict zero_copy_verdict_from_string(std::string_view s) {
    for (int i = 0; i <= static_cast<int>(ZeroCopyVerdict::FailSlowCpu); i++)
        if (s == to_string(static_cast<ZeroCopyVerdict>(i)))
            return static_cast<ZeroCopyVerdict>(i);
    return ZeroCopyVerdict::NotRun;
}
struct ZeroCopyMeasurement {
    bool ran = false; // the test got as far as trying to import a buffer
    bool imported = false;
    uint32_t rounds = 0; // finished GPU rounds
    uint32_t cpu_to_gpu_mismatches = 0; // words the shader read that differ from what the CPU wrote
    uint32_t gpu_to_cpu_mismatches = 0; // words the CPU read that differ from what the shader wrote
    bool read_trap = false; // a read of a PROT_NONE page of the mapping faulted at that address
    bool write_trap = false; // a write to a read-only page faulted at that address and did not land
    bool atomics = false;
    double read_ratio = 0.0; // CPU bandwidth of the mapping / bandwidth of ordinary process memory (1 = same speed)
    double write_ratio = 0.0;
};
// The zero-copy method is the default where its self-test passes. The GPU reads guest memory when the scene executes, as the Vita's GPU
// does (the double buffer's per-draw mirror copies freeze it at record time). Host replay A/B over the capture library (2026-11-30):
// every capture renders the same through both methods; the earlier Killzone / God of War divergence was the host harness counting
// lavapipe's GPU worker threads (writing surfaces into trap-protected guest pages) as guest writes, which a device GPU never does.
// The lab force flag `double-buffer` selects the fallback tier, `zero-copy` is kept for symmetry.
inline constexpr bool zero_copy_mapping_default = true;

// Uncached or write-combined memory reads several times slower than cached memory; a cached mapping measures close to 1.
// PROVISIONAL threshold (no device measurement yet): half the speed of ordinary process memory.
inline constexpr double zero_copy_min_cpu_ratio = 0.5;
inline ZeroCopyVerdict judge_zero_copy(const ZeroCopyMeasurement &m) {
    if (!m.ran)
        return ZeroCopyVerdict::NotRun;
    if (!m.imported)
        return ZeroCopyVerdict::FailImport;
    if (m.rounds == 0)
        return ZeroCopyVerdict::NotRun;
    if (m.cpu_to_gpu_mismatches != 0 || m.gpu_to_cpu_mismatches != 0)
        return ZeroCopyVerdict::FailCoherency;
    if (!m.read_trap || !m.write_trap)
        return ZeroCopyVerdict::FailTrap;
    if (!m.atomics)
        return ZeroCopyVerdict::FailAtomics;
    if (!(m.read_ratio >= zero_copy_min_cpu_ratio) || !(m.write_ratio >= zero_copy_min_cpu_ratio))
        return ZeroCopyVerdict::FailSlowCpu;
    return ZeroCopyVerdict::Pass;
}

// Save states and the mapping method. Guest RAM is the truth of every mapped method at save time (the request queue is drained:
// the double buffer's GPU -> guest forwards have run), so a state recorded with one of the mapped methods below restores under any
// other one of them: the double buffer's mirror pages are only used when the live renderer is a double buffer too, and a double
// buffer that gets a state without mirror pages fills its mirrors from guest RAM. Disabled (no mapping) and the host-pointer
// import keep the method they were recorded with.
inline bool mapping_method_portable(int method) {
    return method == mapping_method_double_buffer || method == mapping_method_page_table || method == mapping_method_native_buffer;
}
inline bool mapping_snapshot_compatible(int saved, int live) {
    return saved == live || (mapping_method_portable(saved) && mapping_method_portable(live));
}
// the mapping override a launch from a save state asks the renderer for (-1 = the renderer picks by caps and self-test)
inline int mapping_override_for_saved(int saved) {
    return mapping_method_portable(saved) ? -1 : saved;
}

struct GpuCaps {
    GpuIdentity identity;
    // --- synchronisation ---
    bool sync2 = false; // VK_KHR_synchronization2 enabled + feature
    bool timeline_semaphore = false; // feature (core 1.2 / VK_KHR_timeline_semaphore) enabled
    bool require_fence_tracking = false;
    // --- programmable blending / framebuffer fetch ---
    bool roaa_color = false; // VK_EXT/ARM_rasterization_order_attachment_access: rasterizationOrderColorAttachmentAccess
    bool shader_interlock = false; // VK_EXT_fragment_shader_interlock (fragmentShaderSampleInterlock) + fragmentStoresAndAtomics
    bool dynamic_rendering = false; // VK_KHR_dynamic_rendering enabled
    bool dynamic_rendering_local_read = false; // VK_KHR_dynamic_rendering_local_read enabled + feature
    bool shader_tile_image = false; // VK_EXT_shader_tile_image colour read access
    bool input_attachment_self_dependency = true; // core: input attachments + by-region self-dependency (every Vulkan 1.0 driver)
    uint32_t max_per_stage_input_attachments = 0;
    // --- MSAA / resolve ---
    bool extended_dynamic_state = false; // VK_EXT_extended_dynamic_state (cull mode is set per draw instead of being baked into the pipeline)
    bool render_pass2 = false; // VK_KHR_create_renderpass2 listed (the MSAA diff needs vkCreateRenderPass2 for in-pass resolve + seed subpass)
    bool depth_stencil_resolve = false; // VK_KHR_depth_stencil_resolve enabled
    uint32_t ds_resolve_depth_modes = 0; // bit per vk::ResolveModeFlagBits (1 SAMPLE_ZERO, 2 AVERAGE, 4 MIN, 8 MAX)
    uint32_t ds_resolve_stencil_modes = 0;
    bool ds_resolve_independent = false;
    bool ds_resolve_independent_none = false;
    bool sample_rate_shading = false; // feature sampleRateShading (per-sample framebuffer fetch of a multisampled colour attachment)
    uint32_t framebuffer_color_sample_counts = 1; // bitmask of VkSampleCountFlagBits
    uint32_t framebuffer_depth_sample_counts = 1;
    uint32_t framebuffer_stencil_sample_counts = 1;
    // --- memory ---
    bool lazily_allocated_memory = false; // a DEVICE_LOCAL | LAZILY_ALLOCATED memory type exists (tiler signal)
    bool host_visible_coherent = false;
    bool host_visible_coherent_cached = false;
    uint64_t device_local_heap_bytes = 0; // size of the largest DEVICE_LOCAL heap (the texture cache budget derives from it, texture_memory.h)
    bool memory_budget = false; // VK_EXT_memory_budget listed: live per-heap budget/usage through VMA
    // --- rasteriser features the P8/P15 paths choose from (a missing feature selects the documented fallback) ---
    bool wide_lines = false; // lines wider than one pixel; without it a wide line is a brush of shifted lines (raster_model.h)
    bool large_points = false; // point sizes above one pixel; without it the point size register is clamped to 1
    bool fill_mode_non_solid = false; // line/point polygon modes and TRIANGLE_EDGES; without it triangles are drawn filled
    bool vertex_stores_and_atomics = false; // vertexPipelineStoresAndAtomics: vertex programs may store to guest buffers (USSE buffer stores)
    bool fragment_stores_and_atomics = false; // fragmentStoresAndAtomics: fragment programs may store to guest buffers
    bool occlusion_query_precise = false; // visibility entries count samples instead of a flag
    bool depth_clamp = false; // feature depthClamp
    bool shader_clip_distance = false; // feature shaderClipDistance
    float max_point_size = 1.0f;
    // --- colour surface formats (P7): host format chosen per GXM colour base format from the probed attachment/blend support ---
    // (colour_format_model.h owns the table of candidates; `repack` is its Repack enum value)
    struct ColourFormatCap {
        uint32_t host_format = 0; // VkFormat, 0 = not probed (legacy mapping)
        uint8_t repack = 0;
        bool blend_ok = true; // the host format blends; the pipeline draws without blending when it does not
        bool lossy = false; // reduced precision fallback (F32 to F16)
        bool forced = false; // nothing in the chain was usable, the primary candidate is used anyway
    };
    static constexpr size_t colour_format_count = 23;
    std::array<ColourFormatCap, colour_format_count> colour_format{};
    // --- limits ---
    uint32_t max_bound_descriptor_sets = 4;
    uint32_t max_per_stage_sampled_images = 16;
    uint32_t max_descriptor_set_sampled_images = 96;

    bool supports_samples(uint32_t count) const { return (framebuffer_color_sample_counts & count) && (framebuffer_depth_sample_counts & count); }
};

// ---- strategy table --------------------------------------------------------------------------------------------
// One path per capability tier: the best tier the driver exposes is chosen, the tier below it exists only as the fallback for drivers that lack the feature.
//   barriers   sync2                       | legacy stage/access masks (no VK_KHR_synchronization2)
//   submit     timeline semaphore          | fences (no timelineSemaphore)
//   transient  lazily allocated memory     | normal memory (no LAZILY_ALLOCATED type)
//   render     dynamic rendering + local read | VkRenderPass / VkFramebuffer objects
//   fbfetch    local read (dynamic path) | ROAA | input attachment + barrier | copy snapshot, then (runtime verdict, renderer.cpp) split between draws
//   depth      depth clamp + clip distances | per-vertex depth clamp (see DepthRangePath)

enum class BarrierStyle : uint8_t { Legacy, Sync2 };
enum class SubmitTracking : uint8_t { Fences, TimelineSemaphore };
enum class TransientMemory : uint8_t { Normal, Lazy };
// The dynamic path needs VK_KHR_dynamic_rendering_local_read as well, because every framebuffer-fetch shader reads its colour attachment as an
// input attachment, which dynamic rendering only offers through local read.
enum class RenderPath : uint8_t { RenderPass, DynamicRendering };

enum class FbFetchPath : uint8_t {
    RasterOrderAttachmentAccess, // ROAA: coherent input attachment read inside the render pass
    DynamicRenderingLocalRead, // VK_KHR_dynamic_rendering_local_read: attachment read through a local-read layout (dynamic path only)
    InputAttachmentBarrier, // input attachment + by-region self-dependency + a per-draw pipeline barrier
    CopySnapshot, // end the pass, copy the colour attachment into a snapshot image, restart the pass, the shader reads the snapshot
};
inline constexpr size_t fbfetch_path_count = 4;

enum class MsaaResolvePath : uint8_t {
    None, // sample count 1 only: the driver cannot do multisampled framebuffers we need
    ResolveAttachment, // colour: pResolveAttachments, depth: VK_KHR_depth_stencil_resolve SAMPLE_ZERO
    ResolveAttachmentColorOnly, // colour resolve attachment; depth resolved by a shader/copy pass
};

// How the Vita's depth range rule is reproduced (renderer/depth_window.h; measured on a console 2026-12-23): it draws -w <= z <= w
// whatever the viewport says, then raises window depths below 0 to 0 at the vertices. With the usual viewport the host rasteriser
// clips exactly that. The paths differ only for a viewport whose range starts below 0 (z offset 0, scale 1).
enum class DepthRangePath : uint8_t {
    VertexClamp, // the rasteriser clips. In such a viewport a triangle that reaches behind z = -w is cut at depth 0 instead of at -w:
                 // only what lies between the two, nearer than the near plane, is missing
    ClampClipDistance, // depthClampEnable + gl_ClipDistance: w > 0, z >= -w, z <= w in every viewport
};

// Debug/lab: force a LOWER tier (or a specific fbfetch rung) to exercise the fallbacks on a device that has the better one.
struct ForcedPaths {
    bool legacy_barriers = false; // act as a driver without sync2
    bool fences = false; // act as a driver without timeline semaphores
    bool normal_memory = false; // act as a driver without lazily allocated memory
    bool render_pass = false; // act as a driver without dynamic rendering
    bool base_dynamic_state = false; // act as a driver without extended dynamic state
    bool roaa = false, input_attachment = false, copy_snapshot = false; // pick this fbfetch rung (only rungs of the chosen render path)
    bool vertex_clamp_depth = false; // act as a driver without depth clamp / clip distances
    bool copies_by_buffer = false; // act as a driver whose copies between formats allocate (bit_copies.h)
    bool no_blit = false; // act as a driver without BLIT_SRC/BLIT_DST format features (surface cache blits are drawn or copied)
    bool double_buffer = false; // act as a driver whose zero-copy mapping self-test failed (guest RAM mirrored in a double buffer)
    bool zero_copy = false; // use the zero-copy native buffer where its self-test passed (A/B with zero_copy_mapping_default off)
    bool no_mapping = false; // act as a driver without memory mapping (guest buffers copied per draw)
    bool no_secondary = false; // act as a driver that does not execute secondary command buffers (VKState::secondary_passes)
    bool sync_compile = false; // lab tier bisect: async pipeline compilation off (no draw is skipped while its pipeline compiles; renderer.cpp)
    bool memory_constants = false; // the constants of a draw are read from guest memory by the shader, not from the info block (draw_constants.h)
    bool no_vertex_stores = false; // act as a driver without vertexPipelineStoresAndAtomics (every Mali)
    bool acc_interlock = false, acc_sync = false; // A/B of the high accuracy mechanisms: act as high accuracy off for that one (acc-all: both)
};

// Memory mapping method from the methods the driver supports (bit per method), the zero-copy self-test verdict and the forced tiers:
//   native buffer (guest RAM IS the AHardwareBuffer the GPU reads: zero copy) when offered and its self-test passed,
//   else double buffer (guest RAM mirrored into a host-coherent buffer: works on every driver that can map at all),
//   else disabled (guest buffers copied per draw).
// A requested method (save state / host replay) is honoured when offered; the native buffer only with a passed self-test, and no
// zero-copy method while the double-buffer tier is forced.
inline int configured_mapping_method(std::string_view name) {
    for (int method = mapping_method_auto; method <= mapping_method_native_buffer; ++method) {
        if (name == mapping_method_name(method))
            return method;
    }
    return mapping_method_page_table;
}

// The proprietary Adreno driver can crash on mapped host-visible device-local allocations.
inline int usable_mapping_methods(int supported_mask, bool stock_adreno, bool guest_waits_for_gpu) {
    if (stock_adreno || !guest_waits_for_gpu)
        supported_mask &= ~((1 << mapping_method_page_table) | (1 << mapping_method_native_buffer));
    return supported_mask;
}

inline int choose_mapping_method(int supported_mask, int requested = -1, bool zero_copy_verified = false, const ForcedPaths &f = {}) {
    const auto offered = [&](int m) { return m >= 0 && m < 31 && (supported_mask & (1 << m)) != 0; };
    if (f.no_mapping)
        return mapping_method_disabled;
    const bool native_ok = zero_copy_verified && !f.double_buffer && offered(mapping_method_native_buffer);
    const bool zero_copy_request = requested == mapping_method_native_buffer || requested == mapping_method_page_table;
    if (offered(requested) && (requested != mapping_method_native_buffer || native_ok) && !(f.double_buffer && zero_copy_request))
        return requested;
    if (native_ok)
        return mapping_method_native_buffer;
    if (offered(mapping_method_double_buffer))
        return mapping_method_double_buffer;
    return mapping_method_disabled;
}

struct Strategy {
    BarrierStyle barriers = BarrierStyle::Legacy;
    SubmitTracking submit = SubmitTracking::Fences;
    TransientMemory transient = TransientMemory::Normal;
    RenderPath render_path = RenderPath::RenderPass;
    bool extended_dynamic_state = false; // cull mode dynamic: one pipeline per state instead of one per (state x cull mode)
    FbFetchPath fbfetch = FbFetchPath::InputAttachmentBarrier;
    MsaaResolvePath msaa_resolve = MsaaResolvePath::None;
    bool use_shader_interlock = false; // desktop interlock path (only when no fbfetch rung above InputAttachment is available)
    DepthRangePath depth_range = DepthRangePath::VertexClamp;
    // which request could not be honoured (forced rung not available): shown in the log
    bool force_rejected = false;
    DriverFamily family = DriverFamily::Unknown;
    // rule effects that apply to this identity (bit per RuleEffect). None changes a selection: they are verdict flags for the B025 work
    uint32_t rule_effects = 0;
};

inline bool fbfetch_path_available(const GpuCaps &c, FbFetchPath p, bool dynamic_rendering_selected) {
    switch (p) {
    case FbFetchPath::RasterOrderAttachmentAccess: return c.roaa_color && !dynamic_rendering_selected;
    case FbFetchPath::DynamicRenderingLocalRead: return dynamic_rendering_selected && c.dynamic_rendering_local_read;
    case FbFetchPath::InputAttachmentBarrier: return !dynamic_rendering_selected && c.input_attachment_self_dependency && c.max_per_stage_input_attachments >= 1;
    case FbFetchPath::CopySnapshot: return !dynamic_rendering_selected && c.max_per_stage_input_attachments >= 1;
    }
    return false;
}

inline Strategy choose_strategy(const GpuCaps &c, const ForcedPaths &f = {}) {
    Strategy s;
    s.family = classify_driver(c.identity);
    for (const DriverRule &r : driver_rules)
        if (rule_matches(r, c.identity))
            s.rule_effects |= 1u << static_cast<unsigned>(r.effect);
    s.barriers = (c.sync2 && !f.legacy_barriers) ? BarrierStyle::Sync2 : BarrierStyle::Legacy;
    s.submit = (c.timeline_semaphore && !c.require_fence_tracking && !f.fences) ? SubmitTracking::TimelineSemaphore : SubmitTracking::Fences;
    s.transient = (c.lazily_allocated_memory && !f.normal_memory) ? TransientMemory::Lazy : TransientMemory::Normal;
    const bool dr = c.dynamic_rendering && c.dynamic_rendering_local_read && !f.render_pass;
    s.render_path = dr ? RenderPath::DynamicRendering : RenderPath::RenderPass;
    s.extended_dynamic_state = c.extended_dynamic_state && !f.base_dynamic_state;

    // fbfetch: the dynamic path has exactly one rung; the VkRenderPass path walks ROAA, input attachment, copy snapshot
    FbFetchPath forced = FbFetchPath::CopySnapshot;
    bool have_forced = false;
    if (f.roaa) { forced = FbFetchPath::RasterOrderAttachmentAccess; have_forced = true; }
    else if (f.input_attachment) { forced = FbFetchPath::InputAttachmentBarrier; have_forced = true; }
    else if (f.copy_snapshot) { forced = FbFetchPath::CopySnapshot; have_forced = true; }
    if (dr) {
        if (have_forced)
            s.force_rejected = true; // those rungs belong to the VkRenderPass path
        s.fbfetch = FbFetchPath::DynamicRenderingLocalRead;
    } else if (have_forced && fbfetch_path_available(c, forced, false)) {
        s.fbfetch = forced;
    } else {
        if (have_forced)
            s.force_rejected = true;
        s.fbfetch = FbFetchPath::CopySnapshot;
        for (size_t i = 0; i < fbfetch_path_count; i++) {
            const FbFetchPath p = static_cast<FbFetchPath>(i);
            if (fbfetch_path_available(c, p, false)) {
                s.fbfetch = p;
                break;
            }
        }
    }
    // interlock stands in only when nothing better than the barrier rung exists (ROAA wins over interlock)
    s.use_shader_interlock = c.shader_interlock && !dr && s.fbfetch != FbFetchPath::RasterOrderAttachmentAccess && !f.roaa && !f.input_attachment && !f.copy_snapshot;

    s.depth_range = (c.depth_clamp && c.shader_clip_distance && !f.vertex_clamp_depth) ? DepthRangePath::ClampClipDistance : DepthRangePath::VertexClamp;

    // MSAA resolve
    const bool ms = c.supports_samples(4) || c.supports_samples(2);
    if (!ms)
        s.msaa_resolve = MsaaResolvePath::None;
    else if (c.depth_stencil_resolve && (c.ds_resolve_depth_modes & 1))
        s.msaa_resolve = MsaaResolvePath::ResolveAttachment;
    else
        s.msaa_resolve = MsaaResolvePath::ResolveAttachmentColorOnly;
    return s;
}

inline const char *to_string(BarrierStyle v) { return v == BarrierStyle::Sync2 ? "sync2" : "legacy"; }
inline const char *to_string(RenderPath v) { return v == RenderPath::DynamicRendering ? "dynamic" : "render-pass"; }
inline const char *to_string(SubmitTracking v) { return v == SubmitTracking::TimelineSemaphore ? "timeline" : "fences"; }
inline const char *to_string(TransientMemory v) { return v == TransientMemory::Lazy ? "lazy" : "normal"; }
inline const char *to_string(FbFetchPath v) {
    switch (v) {
    case FbFetchPath::RasterOrderAttachmentAccess: return "roaa";
    case FbFetchPath::DynamicRenderingLocalRead: return "local-read";
    case FbFetchPath::InputAttachmentBarrier: return "input-attachment";
    case FbFetchPath::CopySnapshot: return "copy";
    }
    return "?";
}
inline const char *to_string(DepthRangePath v) {
    switch (v) {
    case DepthRangePath::VertexClamp: return "vertex-clamp";
    case DepthRangePath::ClampClipDistance: return "clamp+clip-distance";
    }
    return "?";
}
inline const char *to_string(MsaaResolvePath v) {
    switch (v) {
    case MsaaResolvePath::None: return "none";
    case MsaaResolvePath::ResolveAttachment: return "resolve-attachment";
    case MsaaResolvePath::ResolveAttachmentColorOnly: return "color-resolve+ds-fallback";
    }
    return "?";
}

// One line, stable keys: logged once per session and copied into the lab result (ECVLAB `paths` line, result.json "gpu_paths")
inline std::string describe(const GpuCaps &c, const Strategy &s) {
    std::string r = "family=";
    r += to_string(s.family);
    r += " rules=";
    bool any_rule = false;
    for (const DriverRule &rule : driver_rules) {
        if (rule_matches(rule, c.identity)) {
            r += any_rule ? "," : "";
            r += rule.name;
            any_rule = true;
        }
    }
    if (!any_rule)
        r += "none";
    r += " barriers=";
    r += to_string(s.barriers);
    r += " submit=";
    r += to_string(s.submit);
    r += " render_path=";
    r += to_string(s.render_path);
    r += " dyn_state=";
    r += s.extended_dynamic_state ? "extended" : "base";
    r += " transient=";
    r += to_string(s.transient);
    r += " fbfetch=";
    r += to_string(s.fbfetch);
    r += " interlock=";
    r += s.use_shader_interlock ? "1" : "0";
    r += " msaa_resolve=";
    r += to_string(s.msaa_resolve);
    r += " ds_resolve=";
    r += c.depth_stencil_resolve ? "1" : "0";
    r += " depth_range=";
    r += to_string(s.depth_range);
    r += " forced_rejected=";
    r += s.force_rejected ? "1" : "0";
    return r;
}

// Names of the flag files <files>/ecv-force-path-<name> and of the ECV_FORCE_PATHS environment list (debug builds only).
inline bool apply_force_name(ForcedPaths &f, std::string_view name) {
    if (name == "legacy-barriers") f.legacy_barriers = true;
    else if (name == "fences") f.fences = true;
    else if (name == "normal-memory") f.normal_memory = true;
    else if (name == "render-pass") f.render_pass = true;
    else if (name == "base-dynamic-state") f.base_dynamic_state = true;
    else if (name == "roaa") f.roaa = true;
    else if (name == "input-attachment") f.input_attachment = true;
    else if (name == "copy-snapshot") f.copy_snapshot = true;
    else if (name == "vertex-clamp-depth") f.vertex_clamp_depth = true;
    else if (name == "no-blit") f.no_blit = true;
    else if (name == "copies-by-buffer") f.copies_by_buffer = true;
    else if (name == "double-buffer") f.double_buffer = true;
    else if (name == "no-mapping") f.no_mapping = true;
    else if (name == "zero-copy") f.zero_copy = true;
    else if (name == "sync-compile") f.sync_compile = true;
    else if (name == "no-secondary") f.no_secondary = true;
    else if (name == "memory-constants") f.memory_constants = true;
    else if (name == "no-vertex-stores") f.no_vertex_stores = true;
    else if (name == "acc-interlock") f.acc_interlock = true;
    else if (name == "acc-sync") f.acc_sync = true;
    else if (name == "acc-all") f.acc_interlock = f.acc_sync = true;
    else return false;
    return true;
}
inline constexpr std::array<std::string_view, 20> force_path_names = { "legacy-barriers", "fences", "normal-memory", "render-pass", "base-dynamic-state", "roaa", "input-attachment", "copy-snapshot", "vertex-clamp-depth", "no-blit", "copies-by-buffer", "double-buffer", "no-mapping", "zero-copy", "sync-compile", "no-secondary", "no-vertex-stores", "acc-interlock", "acc-sync", "acc-all" };

} // namespace renderer::vulkan
