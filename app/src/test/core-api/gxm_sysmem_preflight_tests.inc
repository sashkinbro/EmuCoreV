#include <emucorev/savestate/gxm_state_io.h>
#include <emucorev/savestate/gpu_state_io.h>
#include <emucorev/savestate/sysmem_state_io.h>
#include <emucorev/savestate/memory_image.h>
#include <emucorev/savestate/state_io.h>

namespace {
class GxmSysmemPreflight : public testing::Test {
protected:
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x20000);
    fs::path root;
    std::string error;
    emucorev::savestate::GxmSnapshot gxm;
    template <typename T> void put(Address address, const T &value) {
        std::memcpy(ram.data() + address - 0x1000, &value, sizeof(value));
    }
    void SetUp() override {
        root = fs::temp_directory_path() / fs::unique_path("gxm-preflight-%%%%-%%%%");
        ASSERT_TRUE(fs::create_directory(root));
        gxm::ContextSnapshot context;
        context.address = 0x1000;
        context.state.type = SCE_GXM_CONTEXT_TYPE_IMMEDIATE;
        context.state.vertex_program = Ptr<const SceGxmVertexProgram>(0x4000);
        context.render_target_address = 0x5000;
        context.state.vdm_buffer = Ptr<void>(0xa000);
        context.state.vdm_buffer_size = 4096;
        context.alloc_space = Ptr<void>(0xa000);
        context.alloc_space_end = Ptr<void>(0xb000);
        context.command_allocator_size = 4096 / sizeof(renderer::Command);
        gxm.contexts.push_back(context);
        gxm.last_immediate_context = context.address;
        gxm::RenderTargetSnapshot target;
        target.address = 0x5000;
        target.width = target.height = target.params.width = target.params.height = 32;
        target.scenes_per_frame = target.params.scenesPerFrame = 1;
        gxm.render_targets.push_back(target);
        gxm::VertexProgramSnapshot vertex;
        vertex.address = 0x4000;
        vertex.program = Ptr<const SceGxmProgram>(0x8000);
        gxm.vertex_programs.push_back(vertex);
        SceGxmProgram program{};
        program.magic = 0x00505847;
        program.size = sizeof(program) + sizeof(SceGxmProgramVertexVaryings);
        program.varyings_offset = sizeof(program) - offsetof(SceGxmProgram, varyings_offset);
        put(0x8000, program);
    }
    void TearDown() override { fs::remove_all(root); }
    std::unique_ptr<emucorev::savestate::MemoryImage> image() {
        using namespace emucorev::savestate;
        BufferWriter bytes;
        bytes.u32(kMemoryImageFormatVersion); bytes.u32(ram.size()); bytes.u32(1);
        bytes.u32(0x1000); bytes.u32(ram.size() / kMemoryImagePageSize);
        bytes.u64(0x1000); bytes.u32(ram.size()); bytes.u32(uint32_t(MemoryChunkEncoding::Raw));
        bytes.u32(ram.size()); bytes.u32(crc32_buffer(ram.data(), ram.size())); bytes.append(ram.data(), ram.size());
        Writer writer;
        const auto file = root / "memory.ecvs";
        if (!writer.open(file, error) || !writer.write_section(SectionId::Memory, bytes.data().data(), bytes.size(), false, error)
            || !writer.finalize(error)) return {};
        Reader reader;
        if (!reader.open(file, error) || !reader.validate_sections(error)) return {};
        return MemoryImage::preflight(reader, root, error);
    }
};
}

TEST_F(GxmSysmemPreflight, ValidatesStagedProgramsAndRoundedCommandArena) {
    auto memory = image(); ASSERT_TRUE(memory) << error;
    EXPECT_TRUE(emucorev::savestate::validate_gxm_state(gxm, *memory, error)) << error;
    gxm.contexts[0].render_target_address = 0x6000;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    gxm.contexts[0].render_target_address = 0x5000;
    gxm.vertex_programs[0].address = gxm.contexts[0].address + 8;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
}

TEST_F(GxmSysmemPreflight, RejectsStagedGxpOffsetOverflowBeforeCompilation) {
    SceGxmProgram program{};
    std::memcpy(&program, ram.data() + 0x7000, sizeof(program));
    program.parameters_offset = 0xfffffff0;
    program.parameter_count = 1;
    put(0x8000, program);
    auto memory = image(); ASSERT_TRUE(memory);
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
}

TEST_F(GxmSysmemPreflight, AcceptsFourByteAlignedCallbackProgramWrappers) {
    gxm.vertex_programs[0].address = 0x4004;
    gxm.contexts[0].state.vertex_program = Ptr<const SceGxmVertexProgram>(0x4004);
    gxm::FragmentProgramSnapshot fragment;
    fragment.address = 0x6004;
    fragment.program = Ptr<const SceGxmProgram>(0x9000);
    gxm.fragment_programs.push_back(fragment);
    gxm::ShaderPatcherSnapshot patcher;
    patcher.address = 0x7004;
    gxm.shader_patchers.push_back(patcher);
    gxm.contexts[0].state.fragment_program = Ptr<const SceGxmFragmentProgram>(fragment.address);
    SceGxmProgram program{};
    program.magic = 0x00505847;
    program.program_flags = SCE_GXM_PROGRAM_FLAG_FRAGMENT;
    program.size = sizeof(program) + sizeof(SceGxmProgramVertexVaryings);
    program.varyings_offset = sizeof(program) - offsetof(SceGxmProgram, varyings_offset);
    put(0x9000, program);
    auto memory = image(); ASSERT_TRUE(memory) << error;
    EXPECT_TRUE(emucorev::savestate::validate_gxm_state(gxm, *memory, error)) << error;
    gxm.shader_patchers[0].address += 2;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    gxm.shader_patchers[0].address -= 2;
    gxm.fragment_programs[0].address += 2;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
}

TEST_F(GxmSysmemPreflight, AcceptsUntypedMatrixAttributeMatchingSavedShaderArray) {
    SceGxmProgram program{};
    program.magic = 0x00505847;
    program.size = sizeof(program) + sizeof(SceGxmProgramVertexVaryings) + sizeof(SceGxmProgramParameter) + 7;
    program.varyings_offset = sizeof(program) - offsetof(SceGxmProgram, varyings_offset);
    program.parameter_count = 1;
    program.parameters_offset = sizeof(program) + sizeof(SceGxmProgramVertexVaryings) - offsetof(SceGxmProgram, parameters_offset);
    put(0x8000, program);
    SceGxmProgramVertexVaryings varyings{};
    varyings.untyped_pa_regs = uint64_t{1} << 4;
    put(0x8000 + sizeof(program), varyings);
    SceGxmProgramParameter parameter{};
    parameter.name_offset = sizeof(parameter);
    parameter.category = SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE;
    parameter.type = SCE_GXM_PARAMETER_TYPE_F32;
    parameter.component_count = 4;
    parameter.array_size = 3;
    parameter.resource_index = 4;
    const Address parameter_address = 0x8000 + sizeof(program) + sizeof(varyings);
    put(parameter_address, parameter);
    std::memcpy(ram.data() + parameter_address + sizeof(parameter) - 0x1000, "matrix", 7);
    auto &vertex = gxm.vertex_programs[0];
    vertex.attributes.push_back(SceGxmVertexAttribute{0, 0, SCE_GXM_ATTRIBUTE_FORMAT_UNTYPED, 12, 4});
    vertex.streams.push_back(SceGxmVertexStream{48, 0});
    auto memory = image(); ASSERT_TRUE(memory) << error;
    EXPECT_TRUE(emucorev::savestate::validate_gxm_state(gxm, *memory, error)) << error;

    // Ordinary converted attributes cannot use the regformatted matrix rule.
    vertex.attributes[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    vertex.attributes[0].format = SCE_GXM_ATTRIBUTE_FORMAT_UNTYPED;
    vertex.attributes[0].componentCount = 11;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    vertex.attributes[0].componentCount = 12;
    vertex.attributes[0].regIndex = 5;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    vertex.attributes[0].regIndex = 4;
    varyings.untyped_pa_regs = 0;
    put(0x8000 + sizeof(program), varyings);
    memory = image(); ASSERT_TRUE(memory) << error;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
}

TEST_F(GxmSysmemPreflight, DepthStrideUsesGuestRowsInsteadOfLargerRenderTargetAllocation) {
    ram.resize(4u << 20);
    auto &target = gxm.render_targets[0];
    target.width = target.params.width = 960; target.height = target.params.height = 800;
    auto &record = gxm.contexts[0].renderer_record;
    record.color_surface.width = 704; record.color_surface.height = 576;
    record.color_surface.strideInPixels = 704;
    record.color_surface.data = Ptr<void>(0x20000);
    record.color_surface.colorFormat = SCE_GXM_COLOR_FORMAT_A8B8G8R8;
    record.color_surface.surfaceType = SCE_GXM_COLOR_SURFACE_LINEAR;
    auto &depth = record.depth_stencil_surface;
    depth.depth_data = Ptr<void>(0x1c0000);
    depth.set_format(SCE_GXM_DEPTH_STENCIL_FORMAT_DF32);
    depth.set_type(SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR);
    depth.set_stride(704);
    auto memory = image(); ASSERT_TRUE(memory) << error;
    EXPECT_TRUE(emucorev::savestate::validate_gxm_state(gxm, *memory, error)) << error;
    depth.depth_data = Ptr<void>(0x300000);
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    depth.depth_data = Ptr<void>(0x1c0000);
    const auto invalid_format = static_cast<SceGxmDepthStencilFormat>(0x00088000);
    depth.set_format(invalid_format);
    ASSERT_FALSE(depth.disabled());
    ASSERT_EQ(depth.get_format(), invalid_format);
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
}

TEST_F(GxmSysmemPreflight, DepthCacheUsesPhysicalStrideAndFormatByteFootprint) {
    using namespace emucorev::savestate;
    ram.resize(4u << 20);
    auto memory = image(); ASSERT_TRUE(memory) << error;
    GpuSnapshot gpu;
    gpu.resolution = 1;
    constexpr auto slots = renderer::vulkan::surface_cache_snapshot_slots;
    gpu.surfaces.colors.resize(slots); gpu.surfaces.depth_stencil.resize(slots);
    for (uint8_t i = 0; i < slots; ++i) { gpu.surfaces.color_mru_order.push_back(i); gpu.surfaces.depth_stencil_mru_order.push_back(i); }
    auto &depth = gpu.surfaces.depth_stencil[0];
    depth.active = true; depth.memory_width = 960; depth.memory_height = 800; depth.stride_samples = 704;
    depth.surface.set_stride(704); depth.surface.set_type(SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR);
    depth.texture.present = true;
    depth.texture.usage = vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eDepthStencilAttachment;
    depth.texture.image.width = 960; depth.texture.image.height = 800;
    depth.texture.image.format = vk::Format::eD32Sfloat;
    depth.texture.image.layout = vkutil::ImageLayout::DepthStencilAttachment;
    depth.texture.image.bytes.resize(960 * 800 * 4);
    for (const auto [format, bytes] : { std::pair{SCE_GXM_DEPTH_STENCIL_FORMAT_DF32, 4u},
            std::pair{SCE_GXM_DEPTH_STENCIL_FORMAT_D16, 2u}, std::pair{SCE_GXM_DEPTH_STENCIL_FORMAT_S8, 1u} }) {
        depth.surface.set_format(format);
        depth.total_bytes = 704 * 800 * bytes;
        // Exact valid ending tests D16/S8 independently of the former four-byte assumption.
        depth.surface.depth_data = Ptr<void>(0x401000 - depth.total_bytes);
        EXPECT_TRUE(validate_gpu_state(gpu, *memory, error)) << error;
        depth.stride_samples += 32;
        EXPECT_FALSE(validate_gpu_state(gpu, *memory, error));
        depth.stride_samples -= 32;
        --depth.total_bytes;
        EXPECT_FALSE(validate_gpu_state(gpu, *memory, error));
        ++depth.total_bytes;
        depth.surface.depth_data = Ptr<void>(depth.surface.depth_data.address() + 32);
        // Cached depth is restored from its GPU image even if its old extent
        // extends beyond a smaller guest allocation. Its lookup key must exist.
        EXPECT_TRUE(validate_gpu_state(gpu, *memory, error)) << error;
        depth.surface.depth_data = Ptr<void>(0x500000);
        EXPECT_FALSE(validate_gpu_state(gpu, *memory, error));
    }
}

TEST_F(GxmSysmemPreflight, VmTableMayAliasSameOwnerButCannotClaimDifferentAllocation) {
    using namespace emucorev::savestate;
    auto memory = image(); ASSERT_TRUE(memory);
    SysmemSnapshot state;
    state.next_uid = 2;
    KernelMemBlock block{};
    block.size = sizeof(SceKernelMemBlockInfo);
    block.mappedBase = Ptr<void>(0x1000); block.mappedSize = 0x2000;
    state.blocks.emplace(1, block); state.vm_blocks.emplace(1, block);
    EXPECT_TRUE(validate_sysmem_state(state, *memory, error)) << error;
    state.vm_blocks[1].mappedBase = Ptr<void>(0x4000);
    EXPECT_FALSE(validate_sysmem_state(state, *memory, error));
    state.vm_blocks.clear();
    state.blocks.emplace(2, block); state.next_uid = 3;
    EXPECT_FALSE(validate_sysmem_state(state, *memory, error));
}

TEST(SysmemPreflightParser, RejectsDuplicateOwnersTrailingBytesAndOversizedCountsAtomically) {
    using namespace emucorev::savestate;
    BufferWriter writer;
    writer.i32(3); writer.u32(0); writer.u32(0); writer.u32(0);
    KernelMemBlock block{};
    writer.u32(2); writer.i32(1); writer.value(block); writer.i32(1); writer.value(block); writer.u32(0);
    SysmemSnapshot output; output.next_uid = 42;
    std::string error;
    EXPECT_FALSE(parse_sysmem_state(writer.data(), output, error));
    EXPECT_EQ(output.next_uid, 42);
    writer.clear(); writer.i32(1); writer.u32(0); writer.u32(0); writer.u32(0); writer.u32(0); writer.u32(0);
    EXPECT_TRUE(parse_sysmem_state(writer.data(), output, error)) << error;
    writer.u8(0);
    EXPECT_FALSE(parse_sysmem_state(writer.data(), output, error));
    writer.clear(); writer.i32(1); writer.u32(0); writer.u32(0); writer.u32(0); writer.u32(0xffffffff);
    EXPECT_FALSE(parse_sysmem_state(writer.data(), output, error));
}

TEST(GxmPreflightParser, RejectsTruncatedTablesAndTrailingBytesWithoutPublishingDto) {
    using namespace emucorev::savestate;
    BufferWriter writer;
    writer.value(SceGxmInitializeParams{}); writer.u32(0); writer.u32(0); writer.u32(0); writer.u32(0); writer.u32(0);
    writer.i32(37); writer.u32(4); writer.u32(0x1234);
    for (int i = 0; i < 12; ++i) writer.u32(0);
    GxmSnapshot output;
    std::string error;
    ASSERT_TRUE(parse_gxm_state(writer.data(), output, error)) << error;
    EXPECT_EQ(output.display_queue_thread, 37);
    EXPECT_EQ(output.display_worker_phase, 4u);
    EXPECT_EQ(output.display_previous_entry, 0x1234u);
    auto invalid_phase = writer.data();
    const uint32_t unsupported_phase = 6;
    std::memcpy(invalid_phase.data() + sizeof(SceGxmInitializeParams) + 6 * sizeof(uint32_t), &unsupported_phase, sizeof(unsupported_phase));
    output.global_timestamp = 42;
    EXPECT_FALSE(parse_gxm_state(invalid_phase, output, error));
    EXPECT_EQ(output.global_timestamp, 42u);
    writer.u8(9);
    EXPECT_FALSE(parse_gxm_state(writer.data(), output, error));
    writer.clear(); writer.value(SceGxmInitializeParams{}); writer.u32(0); writer.u32(0); writer.u32(0); writer.u32(0); writer.u32(0);
    writer.i32(0); writer.u32(0); writer.u32(0); writer.u32(0xffffffff);
    output.global_timestamp = 42;
    EXPECT_FALSE(parse_gxm_state(writer.data(), output, error));
    EXPECT_EQ(output.global_timestamp, 42u);
}

TEST(GxmPreflightParser, CanonicalizesUnusedLegacyMaskButRejectsMeaningfulInvalidBools) {
    using namespace emucorev::savestate;
    BufferWriter writer;
    writer.value(SceGxmInitializeParams{});
    for (int i = 0; i < 8; ++i) writer.u32(0);
    writer.u32(1); // context count
    writer.u32(0x1000); writer.boolean(true); writer.u32(0);
    writer.value(renderer::GxmRecordState{});
    const size_t state_offset = writer.size();
    writer.value(GxmContextState{});
    writer.boolean(false); writer.u64(0);
    for (int i = 0; i < 6; ++i) writer.u32(0);
    writer.boolean(false); writer.boolean(false); // reservations
    for (const uint8_t profile : { 0, 2, 0, 2 }) writer.u8(profile); // YUV profiles
    writer.u32(0); // deferred lists
    for (int i = 0; i < 11; ++i) writer.u32(0); // remaining tables
    auto bytes = writer.data();
    bytes[state_offset + offsetof(GxmContextState, writing_mask)] = 0xf0;
    GxmSnapshot output;
    std::string error;
    ASSERT_TRUE(parse_gxm_state(bytes, output, error)) << error;
    ASSERT_EQ(output.contexts.size(), 1u);
    EXPECT_FALSE(output.contexts[0].state.writing_mask);
    for (const size_t offset : {offsetof(GxmContextState, visibility_enable), offsetof(GxmContextState, visibility_is_increment), offsetof(GxmContextState, active)}) {
        auto malformed = bytes;
        malformed[state_offset + offset] = 0xf0;
        output.global_timestamp = 42;
        EXPECT_FALSE(parse_gxm_state(malformed, output, error));
        EXPECT_EQ(output.global_timestamp, 42u);
    }
}

TEST_F(GxmSysmemPreflight, PendingVisibilityAndSurfaceExtentsAreCheckedBeforeRestore) {
    auto memory = image(); ASSERT_TRUE(memory) << error;
    renderer::Command live{}; live.opcode = renderer::CommandOpcode::SetState;
    renderer::CommandHelper helper(&live);
    auto tag = renderer::GXMState::VisibilityBuffer;
    auto address = Ptr<uint32_t>(0x20ff0); uint32_t stride = 32;
    ASSERT_TRUE(renderer::do_command_push_data(helper, tag, address, stride));
    renderer::CommandSnapshot command;
    ASSERT_TRUE(renderer::capture_command_snapshot(live, {}, command, error)) << error;
    gxm.commands = {command}; gxm.contexts[0].pending_first = gxm.contexts[0].pending_last = 1;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    stride = 16; std::memcpy(gxm.commands[0].data.data() + 6, &stride, sizeof(stride));
    EXPECT_TRUE(emucorev::savestate::validate_gxm_state(gxm, *memory, error)) << error;
    stride = 0xfffffffcu; std::memcpy(gxm.commands[0].data.data() + 6, &stride, sizeof(stride));
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));

    command = {}; command.opcode = renderer::CommandOpcode::SetContext;
    command.render_target_address = 0x5000; command.has_color_surface = true;
    command.color_surface.data = Ptr<void>(0x20ff0);
    command.color_surface.width = 4; command.color_surface.height = 2; command.color_surface.strideInPixels = 4;
    command.color_surface.colorFormat = SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR;
    gxm.commands = {command};
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    gxm.commands[0].color_surface.height = 1;
    EXPECT_TRUE(emucorev::savestate::validate_gxm_state(gxm, *memory, error)) << error;
    gxm.commands[0].has_color_surface = false; gxm.commands[0].color_surface = {};
    gxm.commands[0].has_depth_surface = true;
    auto &depth = gxm.commands[0].depth_surface;
    depth.set_type(SCE_GXM_DEPTH_STENCIL_SURFACE_LINEAR);
    depth.set_format(SCE_GXM_DEPTH_STENCIL_FORMAT_DF32); depth.set_stride(32);
    depth.depth_data = Ptr<void>(0x20ffc);
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
}

TEST_F(GxmSysmemPreflight, MacroblockTargetCountsCannotDivideByZeroOrProduceEmptyGeometry) {
    auto memory = image(); ASSERT_TRUE(memory) << error;
    auto &target = gxm.render_targets[0];
    target.params.flags = SCE_GXM_RENDER_TARGET_MACROTILE_SYNC;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    target.params.flags |= 1u << 8; // Rows are still zero.
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    target.params.flags |= 1u << 12;
    EXPECT_TRUE(emucorev::savestate::validate_gxm_state(gxm, *memory, error)) << error;
    target.params.flags = SCE_GXM_RENDER_TARGET_MACROTILE_SYNC | (5u << 8) | (1u << 12);
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
    target.params.flags = SCE_GXM_RENDER_TARGET_MACROTILE_SYNC | (4u << 8) | (1u << 12);
    target.width = target.params.width = 3;
    EXPECT_FALSE(emucorev::savestate::validate_gxm_state(gxm, *memory, error));
}
