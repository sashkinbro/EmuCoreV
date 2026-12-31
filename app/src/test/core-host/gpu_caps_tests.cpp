// Capability layer / strategy table (renderer/vulkan/gpu_caps.h): every path is picked from caps, never from a vendor, one path per tier,
// and the tier below exists only as the fallback for a driver without the feature.
#include <renderer/depth_window.h>
#include <renderer/vulkan/stencil_dynamic.h>
#include <renderer/vulkan/gpu_caps.h>

#include <gtest/gtest.h>

#include <limits>

using namespace renderer::vulkan;

namespace {
GpuCaps tiler_caps() {
    GpuCaps c;
    c.identity = { 0x5143, 8, 0x80300 }; // a Qualcomm proprietary driver (vendor + VkDriverId, no model)
    c.sync2 = true;
    c.timeline_semaphore = true;
    c.roaa_color = true;
    c.lazily_allocated_memory = true;
    c.dynamic_rendering = true;
    c.dynamic_rendering_local_read = true;
    c.depth_stencil_resolve = true;
    c.ds_resolve_depth_modes = 1 | 8;
    c.framebuffer_color_sample_counts = c.framebuffer_depth_sample_counts = 1 | 2 | 4;
    c.max_per_stage_input_attachments = 8;
    return c;
}
GpuCaps render_pass_caps() {
    GpuCaps c = tiler_caps();
    c.dynamic_rendering = c.dynamic_rendering_local_read = false;
    return c;
}
} // namespace

TEST(GpuCaps, DriverProbeCacheKeyKeepsMultilinePropertiesOnOneLine) {
    EXPECT_EQ(driver_probe_cache_key("Adreno\nBuild\r\nVersion"), R"(Adreno\nBuild\r\nVersion)");
    EXPECT_NE(driver_probe_cache_key("Adreno\nBuild"), driver_probe_cache_key(R"(Adreno\nBuild)"));
    EXPECT_EQ(driver_probe_cache_key("Mali/G57"), "Mali/G57");
}

TEST(GpuCaps, FramebufferFetchPassSplitTargetsStockAdreno8xx) {
    constexpr GpuIdentity stock{ vendor_id_qualcomm, 8, 0 };
    constexpr GpuIdentity turnip{ vendor_id_qualcomm, 18, 0 };
    constexpr GpuIdentity mali{ 0x13b5, 9, 0 };
    for (const auto name : { "Adreno (TM) 840", "Adreno 830", "Adreno (TM) 825", "Adreno 810", "Adreno 850" })
        EXPECT_TRUE(needs_adreno_fbfetch_pass_split(stock, name)) << name;
    for (const auto name : { "Adreno (TM) 750", "Adreno 650", "Adreno (TM) 530", "Adreno 8400", "Adreno (TM)" })
        EXPECT_FALSE(needs_adreno_fbfetch_pass_split(stock, name)) << name;
    EXPECT_FALSE(needs_adreno_fbfetch_pass_split(turnip, "Adreno (TM) 840"));
    EXPECT_FALSE(needs_adreno_fbfetch_pass_split(mali, "Mali-G57"));
}

TEST(GpuCaps, SubmitTrackingUsesFencesOnStockBifrostAndMaliG57) {
    constexpr GpuIdentity arm{ 0x13b5, 9, 0 };
    constexpr GpuIdentity panvk{ 0x13b5, 20, 0 };
    for (const auto name : { "Mali-G31", "Mali-G51", "Mali-G52", "Mali-G57", "Mali-G57 MC4", "Mali-G71", "Mali-G72", "Mali-G76" })
        EXPECT_TRUE(needs_mali_fence_tracking(arm, name)) << name;
    for (const auto name : { "Mali-G78", "Mali-G310", "Mali-G510", "Mali-G710" })
        EXPECT_FALSE(needs_mali_fence_tracking(arm, name)) << name;
    EXPECT_FALSE(needs_mali_fence_tracking(panvk, "Mali-G57"));

    GpuCaps caps = tiler_caps();
    ASSERT_EQ(choose_strategy(caps).submit, SubmitTracking::TimelineSemaphore);
    caps.require_fence_tracking = needs_mali_fence_tracking(arm, "Mali-G57");
    EXPECT_EQ(choose_strategy(caps).submit, SubmitTracking::Fences);
}

TEST(GpuCaps, ArmUnknownDriverIdFallsBackToArmProprietary) {
    constexpr GpuIdentity arm_unknown{ vendor_id_arm, 0, 0 };
    constexpr GpuIdentity panvk{ vendor_id_arm, 20, 0 };
    EXPECT_TRUE(driver_facts(arm_unknown).fixed_texture_decode_budget);
    EXPECT_TRUE(driver_facts(arm_unknown).stencil_ops_lost);
    EXPECT_TRUE(needs_mali_fence_tracking(arm_unknown, "Mali-G57 MC2"));
    EXPECT_FALSE(driver_facts(panvk).fixed_texture_decode_budget);
    EXPECT_FALSE(driver_facts(panvk).stencil_ops_lost);
    EXPECT_FALSE(needs_mali_fence_tracking(panvk, "Mali-G57 MC2"));
}

// Dungeon Hunter Alliance: figures write fe, a draw over the whole screen keeps it, the outline passes where a0 > stencil. FIFA 15: only the
// reference changes between two draws. Neither may depend on what was recorded in between.
TEST(GpuCaps, AStencilInUseIsRecordedAtEveryDrawWhereTheDriverLosesIt) {
    using renderer::GxmStencilStateOp;
    const GxmStencilStateOp idle{};
    GxmStencilStateOp outline{};
    outline.func = SCE_GXM_STENCIL_FUNC_GREATER;
    EXPECT_TRUE(stencil_record_again(true, true, outline, outline));
    EXPECT_TRUE(stencil_record_again(true, true, idle, outline));
    EXPECT_TRUE(stencil_record_again(true, true, outline, idle));
    for (SceGxmStencilOp GxmStencilStateOp::*const op : { &GxmStencilStateOp::stencil_fail, &GxmStencilStateOp::depth_fail, &GxmStencilStateOp::depth_pass }) {
        GxmStencilStateOp writes{};
        writes.*op = SCE_GXM_STENCIL_OP_REPLACE;
        EXPECT_FALSE(stencil_does_nothing(writes));
        EXPECT_TRUE(stencil_record_again(true, true, writes, writes));
    }
    // no cost: other drivers, no stencil, and a stencil that lets everything through
    EXPECT_FALSE(stencil_record_again(false, true, outline, outline));
    EXPECT_FALSE(stencil_record_again(true, false, outline, outline));
    EXPECT_FALSE(stencil_record_again(true, true, idle, idle));
}

TEST(GpuCaps, ConfiguredMemoryMappingUsesPageTableOnlyWhenSafe) {
    constexpr int all_modes = 0b11111;
    const auto requested = configured_mapping_method("page-table");
    EXPECT_EQ(requested, mapping_method_page_table);
    EXPECT_EQ(configured_mapping_method("invalid"), mapping_method_page_table);
    EXPECT_EQ(configured_mapping_method("auto"), mapping_method_auto);
    EXPECT_EQ(choose_mapping_method(usable_mapping_methods(all_modes, false, true), requested), mapping_method_page_table);
    EXPECT_EQ(choose_mapping_method(usable_mapping_methods(all_modes, true, true), requested), mapping_method_double_buffer);
    EXPECT_EQ(choose_mapping_method(usable_mapping_methods(all_modes, false, false), requested), mapping_method_double_buffer);
    EXPECT_EQ(choose_mapping_method(usable_mapping_methods(1, false, true), requested), mapping_method_disabled);
}

TEST(GpuStrategy, EveryTierIsChosenByDefaultWhenTheDriverHasIt) {
    const Strategy s = choose_strategy(tiler_caps());
    EXPECT_EQ(s.barriers, BarrierStyle::Sync2);
    EXPECT_EQ(s.submit, SubmitTracking::TimelineSemaphore);
    EXPECT_EQ(s.transient, TransientMemory::Lazy);
    EXPECT_EQ(s.render_path, RenderPath::DynamicRendering);
    EXPECT_EQ(s.fbfetch, FbFetchPath::DynamicRenderingLocalRead);
    EXPECT_FALSE(s.use_shader_interlock);
    EXPECT_EQ(s.msaa_resolve, MsaaResolvePath::ResolveAttachment);
}

TEST(GpuStrategy, ADriverWithoutAFeatureGetsTheTierBelow) {
    GpuCaps c = tiler_caps();
    c.sync2 = false;
    c.timeline_semaphore = false;
    c.lazily_allocated_memory = false;
    const Strategy s = choose_strategy(c);
    EXPECT_EQ(s.barriers, BarrierStyle::Legacy);
    EXPECT_EQ(s.submit, SubmitTracking::Fences);
    EXPECT_EQ(s.transient, TransientMemory::Normal);
    // dynamic rendering alone is not enough: the fetch shaders need local read
    c = tiler_caps();
    c.dynamic_rendering_local_read = false;
    EXPECT_EQ(choose_strategy(c).render_path, RenderPath::RenderPass);
    c = tiler_caps();
    c.dynamic_rendering = false;
    EXPECT_EQ(choose_strategy(c).render_path, RenderPath::RenderPass);
}

TEST(GpuStrategy, VkRenderPassLadderWalksRoaaInputAttachmentCopy) {
    GpuCaps c = render_pass_caps();
    EXPECT_EQ(choose_strategy(c).fbfetch, FbFetchPath::RasterOrderAttachmentAccess);
    c.roaa_color = false;
    EXPECT_EQ(choose_strategy(c).fbfetch, FbFetchPath::InputAttachmentBarrier);
    c.input_attachment_self_dependency = false;
    EXPECT_EQ(choose_strategy(c).fbfetch, FbFetchPath::CopySnapshot);
    c.max_per_stage_input_attachments = 0; // nothing to read through: the last rung is still reported, the renderer cannot do better
    EXPECT_EQ(choose_strategy(c).fbfetch, FbFetchPath::CopySnapshot);
}

TEST(GpuStrategy, ForcingATierBelowWorksOnADeviceThatHasTheBetterOne) {
    ForcedPaths f;
    f.legacy_barriers = f.fences = f.normal_memory = f.render_pass = true;
    const Strategy s = choose_strategy(tiler_caps(), f);
    EXPECT_EQ(s.barriers, BarrierStyle::Legacy);
    EXPECT_EQ(s.submit, SubmitTracking::Fences);
    EXPECT_EQ(s.transient, TransientMemory::Normal);
    EXPECT_EQ(s.render_path, RenderPath::RenderPass);
    EXPECT_EQ(s.fbfetch, FbFetchPath::RasterOrderAttachmentAccess);
    EXPECT_FALSE(s.force_rejected);
}

TEST(GpuStrategy, ForcedFbfetchRungsBelongToTheRenderPassPath) {
    ForcedPaths f;
    f.input_attachment = true;
    Strategy s = choose_strategy(tiler_caps(), f); // dynamic path: its single rung wins, the request is reported
    EXPECT_EQ(s.render_path, RenderPath::DynamicRendering);
    EXPECT_EQ(s.fbfetch, FbFetchPath::DynamicRenderingLocalRead);
    EXPECT_TRUE(s.force_rejected);
    f.render_pass = true;
    s = choose_strategy(tiler_caps(), f);
    EXPECT_EQ(s.fbfetch, FbFetchPath::InputAttachmentBarrier);
    EXPECT_FALSE(s.force_rejected);
    ForcedPaths copy;
    copy.render_pass = copy.copy_snapshot = true;
    EXPECT_EQ(choose_strategy(tiler_caps(), copy).fbfetch, FbFetchPath::CopySnapshot);
    ForcedPaths roaa;
    roaa.render_pass = roaa.roaa = true;
    GpuCaps none = render_pass_caps();
    none.roaa_color = false;
    const Strategy rejected = choose_strategy(none, roaa); // the driver has no ROAA: the ladder runs and the request is reported
    EXPECT_TRUE(rejected.force_rejected);
    EXPECT_EQ(rejected.fbfetch, FbFetchPath::InputAttachmentBarrier);
}

TEST(GpuStrategy, DesktopInterlockOnlyWhenNoBetterRungExists) {
    GpuCaps c = render_pass_caps();
    c.roaa_color = false;
    c.shader_interlock = true;
    Strategy s = choose_strategy(c);
    EXPECT_TRUE(s.use_shader_interlock);
    EXPECT_EQ(s.fbfetch, FbFetchPath::InputAttachmentBarrier);
    c.roaa_color = true;
    s = choose_strategy(c);
    EXPECT_FALSE(s.use_shader_interlock); // ROAA wins over interlock
    c = tiler_caps();
    c.shader_interlock = true;
    EXPECT_FALSE(choose_strategy(c).use_shader_interlock); // the dynamic path has no interlock variant
}

TEST(GpuStrategy, MsaaResolvePlanFollowsTheResolveCaps) {
    GpuCaps c;
    EXPECT_EQ(choose_strategy(c).msaa_resolve, MsaaResolvePath::None);
    c = tiler_caps();
    c.depth_stencil_resolve = false;
    EXPECT_EQ(choose_strategy(c).msaa_resolve, MsaaResolvePath::ResolveAttachmentColorOnly);
    c = tiler_caps();
    c.ds_resolve_depth_modes = 8; // MAX only, no SAMPLE_ZERO: the exact rule needs the fallback
    EXPECT_EQ(choose_strategy(c).msaa_resolve, MsaaResolvePath::ResolveAttachmentColorOnly);
}

TEST(GpuStrategy, ForceFlagNamesAreExactlyTheTierForces) {
    for (const std::string_view name : force_path_names) {
        ForcedPaths f;
        EXPECT_TRUE(apply_force_name(f, name)) << name;
    }
    ForcedPaths f;
    for (const char *gone : { "sync2-barriers", "timeline", "lazy-memory", "local-read", "dynamic-rendering", "content-load-ops", "color-only-resolve", "adreno-workaround" })
        EXPECT_FALSE(apply_force_name(f, gone)) << gone; // paths that no longer exist have no flag
}

TEST(GpuStrategy, ExtendedDynamicStateFollowsTheDeviceAndCanBeForcedOff) {
    GpuCaps c = tiler_caps();
    c.extended_dynamic_state = true;
    EXPECT_TRUE(choose_strategy(c).extended_dynamic_state);
    ForcedPaths f;
    ASSERT_TRUE(apply_force_name(f, "base-dynamic-state"));
    EXPECT_FALSE(choose_strategy(c, f).extended_dynamic_state);
    c.extended_dynamic_state = false;
    EXPECT_FALSE(choose_strategy(c).extended_dynamic_state);
}

TEST(GpuStrategy, DescribeLineHasStableKeys) {
    const std::string d = describe(tiler_caps(), choose_strategy(tiler_caps()));
    for (const char *key : { "render_path=", "dyn_state=", "barriers=", "submit=", "transient=", "fbfetch=", "interlock=", "msaa_resolve=", "ds_resolve=", "depth_range=", "forced_rejected=" })
        EXPECT_NE(d.find(key), std::string::npos) << key;
}

// The Vita depth range rule (renderer/depth_window.h): clip distances need both features, everybody else lets the rasteriser clip
TEST(GpuStrategy, DepthRangeTierFollowsDepthClampAndClipDistances) {
    GpuCaps c = tiler_caps();
    c.depth_clamp = c.shader_clip_distance = true;
    EXPECT_EQ(choose_strategy(c).depth_range, DepthRangePath::ClampClipDistance);
    EXPECT_NE(describe(c, choose_strategy(c)).find("depth_range=clamp+clip-distance"), std::string::npos);
    ForcedPaths f;
    f.vertex_clamp_depth = true;
    EXPECT_EQ(choose_strategy(c, f).depth_range, DepthRangePath::VertexClamp);
    c.shader_clip_distance = false;
    EXPECT_EQ(choose_strategy(c).depth_range, DepthRangePath::VertexClamp);
    c.depth_clamp = false;
    c.shader_clip_distance = true;
    EXPECT_EQ(choose_strategy(c).depth_range, DepthRangePath::VertexClamp);
}

// What the console did with quads of one depth (z over w), read back from its depth memory 2026-12-23: -1 = not drawn. (It also cuts
// 1.0000001, which (z + w) / 2 rounds to the far plane.)
namespace {
struct ConsoleDepth {
    float z;
    float usual; // viewport 0.5, 0.5
    float from_zero; // viewport 0, 1
};
constexpr ConsoleDepth console_depths[] = {
    { 0.5f, 0.75f, 0.5f }, { 0.0f, 0.5f, 0.0f }, { 1.0f, 1.0f, 1.0f }, { 1.00001f, -1.0f, -1.0f }, { 1.5f, -1.0f, -1.0f },
    { -0.0001f, 0.49995f, 0.0f }, { -0.5f, 0.25f, 0.0f }, { -0.99f, 0.005f, 0.0f }, { -1.0f, 0.0f, 0.0f }, { -1.01f, -1.0f, -1.0f },
    { -3.0f, -1.0f, -1.0f },
};

// the vertex shader (make_vert_finalize_function) and a rasteriser without depth clamp, for a quad with w = 1
float host_depth(float z, const renderer::DepthWindow &window) {
    float out = z * window.shader_scale + window.shader_offset;
    if (std::abs(z) <= 1.0f)
        out = std::min(std::max(out, 0.0f), 1.0f);
    if (out < 0.0f || out > 1.0f)
        return -1.0f;
    return window.min_depth + (window.max_depth - window.min_depth) * out;
}
} // namespace

TEST(DepthWindow, DrawsWhatTheConsoleDraws) {
    for (const ConsoleDepth &c : console_depths) {
        EXPECT_NEAR(host_depth(c.z, renderer::depth_window(0.5f, 0.5f)), c.usual, 1e-6f) << c.z;
        EXPECT_NEAR(host_depth(c.z, renderer::depth_window(0.0f, 1.0f)), c.from_zero, 1e-6f) << c.z;
    }
}

// The depth clamp turns the clipping of the rasteriser off. It is asked for only where that clipping would be another one than the console's.
TEST(DepthWindow, TheDepthClampIsOnlyForWhatTheRasteriserClipsWrong) {
    using renderer::depth_clamp_needed;
    for (const auto &[offset, scale] : { std::pair{ 0.5f, 0.5f }, { 0.05f, 0.05f }, { 0.502f, 0.498f }, { 0.5f, -0.5f }, { 999.0f, 0.0f } })
        EXPECT_FALSE(depth_clamp_needed(false, offset, scale)) << offset << " " << scale;
    EXPECT_TRUE(depth_clamp_needed(false, 0.0f, 1.0f));
    EXPECT_TRUE(depth_clamp_needed(false, 0.5f, 1.0f));
    // the viewport is off: its depth is brought into the range by the shader
    EXPECT_FALSE(depth_clamp_needed(true, 0.0f, 1.0f));
}

// The pause menu of The Amazing Spider-Man: a quad on the eye plane, nearer than the near plane in all its corners. Without the depth clamp the
// rasteriser itself throws it away, whatever the sign of w; a GPU that got it with the clamp on painted half of the screen black.
TEST(DepthWindow, AQuadNearerThanTheNearPlaneIsThrownAwayByTheRasteriser) {
    constexpr float corners_y[] = { 8.69668293f, 8.70668316f, 8.69668293f, 8.70668316f };
    const auto window = renderer::depth_window(0.5f, 0.5f);
    ASSERT_FALSE(renderer::depth_clamp_needed(false, 0.5f, 0.5f));
    bool in_front = false, behind = false;
    for (const float y : corners_y) {
        const float z = -1.00130653f * y + 8.69303703f, w = -1.00000012f * y + 8.70168209f;
        in_front |= w > 0.0f;
        behind |= w < 0.0f;
        EXPECT_LT(z, -w);
        EXPECT_LT(z * window.shader_scale + w * window.shader_offset, 0.0f); // one plane of the rasteriser has all corners outside
    }
    EXPECT_TRUE(in_front && behind);
}

TEST(DepthWindow, TheRasteriserClipsWhereverTheRangeFits) {
    using renderer::depth_window;
    const auto usual = depth_window(0.5f, 0.5f);
    EXPECT_TRUE(usual.native_clip);
    EXPECT_EQ(usual.min_depth, 0.0f);
    EXPECT_EQ(usual.max_depth, 1.0f);
    const auto weapon = depth_window(0.05f, 0.05f); // Killzone
    EXPECT_TRUE(weapon.native_clip);
    EXPECT_NEAR(weapon.max_depth, 0.1f, 1e-7f);
    const auto rounded = depth_window(0.502f, 0.498f); // Tearaway: 0.502 + 0.498 may exceed 1
    EXPECT_TRUE(rounded.native_clip);
    EXPECT_LE(rounded.max_depth, 1.0f);
    const auto reversed = depth_window(0.5f, -0.5f);
    EXPECT_TRUE(reversed.native_clip);
    EXPECT_EQ(reversed.min_depth, 1.0f);
    EXPECT_EQ(reversed.max_depth, 0.0f);
    const auto behind_all = depth_window(999.0f, 0.0f); // Tearaway
    EXPECT_TRUE(behind_all.native_clip);
    EXPECT_EQ(behind_all.min_depth, 1.0f);
    EXPECT_EQ(behind_all.max_depth, 1.0f);
    const auto from_zero = depth_window(0.0f, 1.0f);
    EXPECT_FALSE(from_zero.native_clip);
    EXPECT_EQ(from_zero.shader_offset, 0.0f);
    EXPECT_EQ(from_zero.shader_scale, 1.0f);
}

TEST(GpuDriverFacts, QualcommFactsComeFromTheDriverIdAndTheVersionOnlyWithoutIt) {
    const DriverFacts blob = driver_facts({ vendor_id_qualcomm, 8, 0 });
    EXPECT_TRUE(blob.custom_driver_capable);
    EXPECT_TRUE(blob.present_gui_in_own_pass);
    EXPECT_FALSE(blob.swapchain_storage_unsupported);
    const DriverFacts turnip = driver_facts({ vendor_id_qualcomm, 18, 512u << 22 }); // the driver id wins over the version
    EXPECT_TRUE(turnip.custom_driver_capable);
    EXPECT_FALSE(turnip.present_gui_in_own_pass);
    EXPECT_TRUE(turnip.swapchain_storage_unsupported);
    // no VK_KHR_driver_properties: the stock blob reports major version >= 100
    EXPECT_TRUE(driver_facts({ vendor_id_qualcomm, 0, 512u << 22 }).present_gui_in_own_pass);
    EXPECT_TRUE(driver_facts({ vendor_id_qualcomm, 0, 24u << 22 }).swapchain_storage_unsupported);
    EXPECT_TRUE(blob.fetches_unaligned_vertices); // the vertex fetch of the GPU, whatever the driver
    EXPECT_TRUE(turnip.fetches_unaligned_vertices);
    EXPECT_TRUE(blob.converting_copies_allocate);
    EXPECT_TRUE(turnip.converting_copies_allocate);
}

TEST(GpuDriverFacts, OtherVendorsGetNoQualcommWorkaround) {
    const DriverFacts mali = driver_facts({ 0x13B5, 9, 0 });
    EXPECT_FALSE(mali.custom_driver_capable);
    EXPECT_FALSE(mali.present_gui_in_own_pass);
    EXPECT_FALSE(mali.swapchain_storage_unsupported);
    EXPECT_FALSE(mali.fetches_unaligned_vertices);
    EXPECT_FALSE(mali.converting_copies_allocate);
    const DriverFacts nvidia = driver_facts({ vendor_id_nvidia, 4, 0 });
    EXPECT_TRUE(nvidia.mprotect_on_imported_host_memory);
    EXPECT_FALSE(nvidia.custom_driver_capable);
}

TEST(GpuMemoryMapping, DoubleBufferWhenMappableDisabledOtherwiseAndASaveStateMayAskForItsMethod) {
    EXPECT_EQ(choose_mapping_method(0b00001), mapping_method_disabled);
    EXPECT_EQ(choose_mapping_method(0b11011), mapping_method_double_buffer);
    EXPECT_EQ(choose_mapping_method(0b11011, 3), 3); // page table offered: the save state gets it
    EXPECT_EQ(choose_mapping_method(0b00011, 3), mapping_method_double_buffer); // not offered: the caps choice
    EXPECT_EQ(choose_mapping_method(0b11011, 0), mapping_method_disabled);
}

TEST(GpuMemoryMapping, NativeBufferIsTheDefaultOnlyAfterItsSelfTestPassed) {
    const int android = 0b11011; // disabled, double buffer, page table, native buffer offered
    EXPECT_EQ(choose_mapping_method(android, -1, true), mapping_method_native_buffer);
    EXPECT_EQ(choose_mapping_method(android, -1, false), mapping_method_double_buffer); // not verified: the real fallback tier
    EXPECT_EQ(choose_mapping_method(0b00011, -1, true), mapping_method_double_buffer); // verified but not offered (no AHB import)
    EXPECT_EQ(choose_mapping_method(0b00001, -1, true), mapping_method_disabled); // nothing mappable: last tier
    // a requested native buffer needs the passed self-test too; a requested double buffer is honoured
    EXPECT_EQ(choose_mapping_method(android, mapping_method_native_buffer, false), mapping_method_double_buffer);
    EXPECT_EQ(choose_mapping_method(android, mapping_method_native_buffer, true), mapping_method_native_buffer);
    EXPECT_EQ(choose_mapping_method(android, mapping_method_double_buffer, true), mapping_method_double_buffer);
}

TEST(GpuMemoryMapping, ForcedTiersSelectTheFallbacks) {
    const int android = 0b11011;
    ForcedPaths db;
    ASSERT_TRUE(apply_force_name(db, "double-buffer"));
    EXPECT_EQ(choose_mapping_method(android, -1, true, db), mapping_method_double_buffer);
    EXPECT_EQ(choose_mapping_method(android, mapping_method_native_buffer, true, db), mapping_method_double_buffer);
    EXPECT_EQ(choose_mapping_method(android, mapping_method_page_table, true, db), mapping_method_double_buffer);
    ForcedPaths none;
    ASSERT_TRUE(apply_force_name(none, "no-mapping"));
    EXPECT_EQ(choose_mapping_method(android, -1, true, none), mapping_method_disabled);
    EXPECT_EQ(choose_mapping_method(android, mapping_method_double_buffer, true, none), mapping_method_disabled);
    ForcedPaths zc;
    ASSERT_TRUE(apply_force_name(zc, "zero-copy")); // lab: the native buffer where its self-test passed, before it is the default
    EXPECT_TRUE(zc.zero_copy);
}

TEST(GpuMemoryMapping, ZeroCopyVerdictIsCorrectnessFirstThenCpuSpeed) {
    ZeroCopyMeasurement m;
    EXPECT_EQ(judge_zero_copy(m), ZeroCopyVerdict::NotRun);
    m.ran = true;
    EXPECT_EQ(judge_zero_copy(m), ZeroCopyVerdict::FailImport);
    m.imported = true;
    EXPECT_EQ(judge_zero_copy(m), ZeroCopyVerdict::NotRun); // no GPU round finished: nothing proven
    m.rounds = 6;
    m.read_trap = m.write_trap = m.atomics = true;
    m.read_ratio = 0.95;
    m.write_ratio = 1.1;
    EXPECT_EQ(judge_zero_copy(m), ZeroCopyVerdict::Pass);

    ZeroCopyMeasurement stale = m;
    stale.gpu_to_cpu_mismatches = 1; // one stale word is a non-coherent mapping
    EXPECT_EQ(judge_zero_copy(stale), ZeroCopyVerdict::FailCoherency);
    stale = m;
    stale.cpu_to_gpu_mismatches = 3;
    stale.read_ratio = 0.01; // coherency is judged before speed
    EXPECT_EQ(judge_zero_copy(stale), ZeroCopyVerdict::FailCoherency);

    ZeroCopyMeasurement trap = m;
    trap.write_trap = false;
    EXPECT_EQ(judge_zero_copy(trap), ZeroCopyVerdict::FailTrap);
    trap = m;
    trap.atomics = false;
    EXPECT_EQ(judge_zero_copy(trap), ZeroCopyVerdict::FailAtomics);

    ZeroCopyMeasurement slow = m;
    slow.read_ratio = 0.12; // uncached / write-combined: guest code would read its RAM at a fraction of the speed
    EXPECT_EQ(judge_zero_copy(slow), ZeroCopyVerdict::FailSlowCpu);
    slow = m;
    slow.write_ratio = 0.3;
    EXPECT_EQ(judge_zero_copy(slow), ZeroCopyVerdict::FailSlowCpu);
    slow = m;
    slow.read_ratio = std::numeric_limits<double>::quiet_NaN(); // a broken timer is no proof of speed
    EXPECT_EQ(judge_zero_copy(slow), ZeroCopyVerdict::FailSlowCpu);

    for (int v = 0; v <= static_cast<int>(ZeroCopyVerdict::FailSlowCpu); v++)
        EXPECT_EQ(zero_copy_verdict_from_string(to_string(static_cast<ZeroCopyVerdict>(v))), static_cast<ZeroCopyVerdict>(v));
    EXPECT_EQ(zero_copy_verdict_from_string("garbage"), ZeroCopyVerdict::NotRun);
}

TEST(GpuMemoryMapping, SaveStatesMoveBetweenTheMappedMethods) {
    // a double-buffer save loads under the native buffer and back; disabled and external host stay what they were
    EXPECT_TRUE(mapping_snapshot_compatible(mapping_method_double_buffer, mapping_method_native_buffer));
    EXPECT_TRUE(mapping_snapshot_compatible(mapping_method_native_buffer, mapping_method_double_buffer));
    EXPECT_TRUE(mapping_snapshot_compatible(mapping_method_page_table, mapping_method_native_buffer));
    EXPECT_TRUE(mapping_snapshot_compatible(mapping_method_disabled, mapping_method_disabled));
    EXPECT_FALSE(mapping_snapshot_compatible(mapping_method_disabled, mapping_method_native_buffer));
    EXPECT_FALSE(mapping_snapshot_compatible(mapping_method_double_buffer, mapping_method_disabled));
    EXPECT_FALSE(mapping_snapshot_compatible(mapping_method_external_host, mapping_method_double_buffer));
    // a launch from such a save lets the renderer choose; the others still request their method
    EXPECT_EQ(mapping_override_for_saved(mapping_method_double_buffer), -1);
    EXPECT_EQ(mapping_override_for_saved(mapping_method_native_buffer), -1);
    EXPECT_EQ(mapping_override_for_saved(mapping_method_page_table), -1);
    EXPECT_EQ(mapping_override_for_saved(mapping_method_disabled), mapping_method_disabled);
    EXPECT_EQ(mapping_override_for_saved(mapping_method_external_host), mapping_method_external_host);
    EXPECT_STREQ(mapping_method_name(mapping_method_native_buffer), "native-buffer");
    EXPECT_STREQ(mapping_method_name(mapping_method_double_buffer), "double-buffer");
}

TEST(GpuDriverFacts, QualcommProprietaryHelperMatchesStockBlobOnly) {
    EXPECT_TRUE(is_qualcomm_proprietary({ vendor_id_qualcomm, 8, 0 }));
    EXPECT_TRUE(is_qualcomm_proprietary({ vendor_id_qualcomm, 0, 512u << 22 }));
    EXPECT_FALSE(is_qualcomm_proprietary({ vendor_id_qualcomm, 18, 512u << 22 }));
    EXPECT_FALSE(is_qualcomm_proprietary({ vendor_id_arm, 9, 0 }));
}
