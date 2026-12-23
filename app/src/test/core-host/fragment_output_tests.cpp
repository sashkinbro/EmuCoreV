// Host tests for the register layout of the fragment colour (shader/fragment_output.h).
#include <gtest/gtest.h>

#include <shader/declared_samplers.h>
#include <shader/fragment_output.h>

#include <cstddef>
#include <cstring>
#include <vector>

using shader::FragmentColorLayout;
using shader::fragment_color_layout;

TEST(FragmentOutput, NonNativeKeepsDeclaredType) {
    EXPECT_EQ(fragment_color_layout(false, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR), FragmentColorLayout::Declared);
    EXPECT_EQ(fragment_color_layout(false, SCE_GXM_COLOR_FORMAT_S8S8S8S8_ABGR), FragmentColorLayout::Declared);
}

TEST(FragmentOutput, SurfaceLayoutOnByteSurfacesIsPackedBytes) {
    // Tearaway: half4 declared, the program packs U8x4 into o0 itself
    EXPECT_EQ(fragment_color_layout(true, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR), FragmentColorLayout::PackedU8);
    EXPECT_EQ(fragment_color_layout(true, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ARGB), FragmentColorLayout::PackedU8);
    EXPECT_EQ(fragment_color_layout(true, SCE_GXM_COLOR_FORMAT_U8U8U8_BGR), FragmentColorLayout::PackedU8);
    EXPECT_EQ(fragment_color_layout(true, SCE_GXM_COLOR_FORMAT_S8S8S8S8_ABGR), FragmentColorLayout::PackedS8);
}

TEST(FragmentOutput, SurfaceLayoutOnOtherSurfacesKeepsDeclaredType) {
    EXPECT_EQ(fragment_color_layout(true, SCE_GXM_COLOR_FORMAT_F16F16F16F16_RGBA), FragmentColorLayout::Declared);
    EXPECT_EQ(fragment_color_layout(true, SCE_GXM_COLOR_FORMAT_F32F32_GR), FragmentColorLayout::Declared);
    EXPECT_EQ(fragment_color_layout(true, SCE_GXM_COLOR_FORMAT_F32_R), FragmentColorLayout::Declared);
    // single-channel A8 keeps its alpha-surface remap path
    EXPECT_EQ(fragment_color_layout(true, SCE_GXM_COLOR_FORMAT_U8_A), FragmentColorLayout::Declared);
}

TEST(FragmentOutput, ProgramFlagsSelectOutputLayout) {
    std::vector<uint8_t> storage(sizeof(SceGxmProgram), 0);
    auto *program = reinterpret_cast<SceGxmProgram *>(storage.data());

    program->program_flags = SCE_GXM_PROGRAM_FLAG_FRAGMENT;
    EXPECT_FALSE(shader::fragment_output_in_surface_layout(*program));

    // Tearaway's self-packing programs
    program->program_flags = 0x183841;
    EXPECT_TRUE(shader::fragment_output_in_surface_layout(*program));
    EXPECT_TRUE(shader::fragment_input_in_surface_layout(*program));
    // vignette pass: reads the packed pixel, leaves halves
    program->program_flags = 0x182ec1;
    EXPECT_TRUE(shader::fragment_input_in_surface_layout(*program));
    EXPECT_FALSE(shader::fragment_output_in_surface_layout(*program));
    // half programs (0x182ac5: VF16ADD r0 -o0 pa0 ... o0) work on halves both ways
    program->program_flags = 0x182ac5;
    EXPECT_FALSE(shader::fragment_input_in_surface_layout(*program));
    EXPECT_FALSE(shader::fragment_output_in_surface_layout(*program));
}


namespace {
// A zeroed fragment program header with its output type in a varyings block and its primary program behind the header.
struct TestProgram {
    std::vector<uint8_t> storage;
    SceGxmProgram *program() { return reinterpret_cast<SceGxmProgram *>(storage.data()); }
    TestProgram(uint32_t flags, SceGxmParameterType output_type, uint8_t components, std::vector<uint64_t> code)
        : storage(sizeof(SceGxmProgram) + sizeof(SceGxmProgramVertexVaryings) + code.size() * sizeof(uint64_t), 0) {
        program()->program_flags = flags;
        program()->varyings_offset = static_cast<uint32_t>(sizeof(SceGxmProgram) - offsetof(SceGxmProgram, varyings_offset));
        auto *varyings = reinterpret_cast<SceGxmProgramVertexVaryings *>(storage.data() + sizeof(SceGxmProgram));
        varyings->output_param_type = output_type;
        varyings->output_comp_count = components;
        const size_t code_at = sizeof(SceGxmProgram) + sizeof(SceGxmProgramVertexVaryings);
        program()->primary_program_instr_count = static_cast<uint32_t>(code.size());
        program()->primary_program_offset = static_cast<uint32_t>(code_at - offsetof(SceGxmProgram, primary_program_offset));
        std::memcpy(storage.data() + code_at, code.data(), code.size() * sizeof(uint64_t));
    }
};

// instruction words as the translator disassembles them (Tearaway PCSA00144 programs)
constexpr uint64_t PHAS = 0xfa44070000000000ull;
constexpr uint64_t OR_R0_O0 = 0x5081000860000000ull; // OR r0.x o0.x 0x0
constexpr uint64_t VMOV_R0ZW_O0ZW = 0x3880042044000000ull; // VMOV.f16 r0.--zw o0.--zw
constexpr uint64_t VMOV_O0_R0 = 0x3880042105000000ull; // VMOV.f16 o0.xyzw r0.xyzw
constexpr uint64_t VPCKF16U8_O0XY_R0XY = 0x40c1014d20010000ull; // VPCKF16U8 o0.xy r0.xy [noscale]
constexpr uint64_t VPCKF16U8_O0_R0 = 0x4081017d201d8000ull; // VPCKF16U8 o0.xyzw r0.xyzw [scale]
constexpr uint64_t VMOV_F32_O0_PA0 = 0x3880054183000000ull; // VMOV.f32 o0.xy pa0.xy
} // namespace

// B157 (Tearaway goblins drawn as black/red geometry): stencil-only passes end with the compiler's colour-preserving idiom.
// o0 is preloaded with the packed U8x4 pixel; reading the result back as the declared halves turned it into noise.
TEST(FragmentOutput, ColourPreservingPassKeepsThePackedWord) {
    // a900f9b5 (0x1826c1, half4, HALF_OUTPUT flag)
    TestProgram pass_through(0x1826c1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, OR_R0_O0, VMOV_R0ZW_O0ZW, VMOV_O0_R0 });
    EXPECT_TRUE(shader::fragment_input_in_surface_layout(*pass_through.program()));
    EXPECT_TRUE(shader::fragment_program_returns_input_word(*pass_through.program()));
    // 555c74c0 (0x1832c1): unpacks the pixel for its own use, then restores the saved word
    TestProgram unpacking(0x1832c1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, OR_R0_O0, VPCKF16U8_O0XY_R0XY, VMOV_R0ZW_O0ZW, VMOV_O0_R0 });
    EXPECT_TRUE(shader::fragment_program_returns_input_word(*unpacking.program()));
}

TEST(FragmentOutput, ProgramsLeavingHalvesAreNotColourPreserving) {
    // full-screen pass e7493c79 (0x182ec1): reads the packed word, leaves halves (VPCKF16U8 o0 r0)
    TestProgram unpack_out(0x182ec1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, OR_R0_O0, VPCKF16U8_O0_R0 });
    EXPECT_FALSE(shader::fragment_program_returns_input_word(*unpack_out.program()));
    // plain copy pass (NFS / Uncharted): VMOV.f16 o0 from a register that never received o0
    TestProgram copy(0x1832c1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, VMOV_O0_R0 });
    EXPECT_FALSE(shader::fragment_program_returns_input_word(*copy.program()));
    // raw f32 move class (OR pa0.x o0.x ... VMOV.f32 o0.xy pa0.xy) is not matched, nor are non-half4 or non-native programs
    TestProgram f32_move(0x38c1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, 0x5081000a60000000ull, VMOV_F32_O0_PA0 });
    EXPECT_FALSE(shader::fragment_program_returns_input_word(*f32_move.program()));
    TestProgram u8(0x1832c1, SCE_GXM_PARAMETER_TYPE_U8, 4, { PHAS, OR_R0_O0, VMOV_R0ZW_O0ZW, VMOV_O0_R0 });
    EXPECT_FALSE(shader::fragment_program_returns_input_word(*u8.program()));
    TestProgram not_native(SCE_GXM_PROGRAM_FLAG_FRAGMENT, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, OR_R0_O0, VMOV_R0ZW_O0ZW, VMOV_O0_R0 });
    EXPECT_FALSE(shader::fragment_program_returns_input_word(*not_native.program()));
}

// B046 / B168: half programs that blend on o0 (LBP legal text 1ad53b49, flags 0x838c1; Ninja Gaiden Sigma Plus fade pass
// 40d78143, flags 0x30c1) read o0 with F16 arithmetic and never pack: o0 holds the unpacked halves, not the packed pixel.
TEST(FragmentOutput, HalfProgramsGetHalvesInO0) {
    constexpr uint64_t VF16ADD_O0_O0_SA2 = 0x10a4238570041001ull; // VF16ADD o0.xyz o0.xyz sa2.zzz
    constexpr uint64_t VF16MAD2_PA0_O0 = 0x048092a6600c0001ull; // VF16MAD2 pa0.xyzw pa0.wwww -o0.xyzw pa2.xyzw
    constexpr uint64_t VF16ADD_PA2_PA0_O0 = 0x10c0478690441000ull; // VF16ADD pa2.xyzw pa0.xyz0 o0.xyzw
    TestProgram fade(0x30c1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, VF16ADD_O0_O0_SA2, VMOV_F32_O0_PA0 });
    EXPECT_TRUE(shader::fragment_input_in_surface_layout(*fade.program()));
    EXPECT_FALSE(shader::fragment_program_packs_bytes(*fade.program()));
    EXPECT_FALSE(shader::fragment_program_reads_output_word(*fade.program()));
    EXPECT_FALSE(shader::fragment_input_is_surface_word(*fade.program()));
    TestProgram text(0x838c1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, VF16ADD_PA2_PA0_O0, VF16MAD2_PA0_O0, VMOV_F32_O0_PA0 });
    EXPECT_FALSE(shader::fragment_input_is_surface_word(*text.program()));
    // and the output side stays the declared halves for both
    EXPECT_FALSE(shader::fragment_program_returns_input_word(*text.program()));
}

TEST(FragmentOutput, ProgramsHandlingThePackedWordGetTheWord) {
    constexpr uint64_t VPCKU8F16_O0_PA0 = 0x40810a3da01d8000ull; // VPCKU8F16 o0.xyzw pa0.xyzw [scale]
    constexpr uint64_t OR_PA0_O0 = 0x5081000a60000000ull; // OR pa0.x o0.x 0x0
    constexpr uint64_t OR_O0_PA0 = 0x50a10009a0000000ull; // OR o0.x pa0.x 0x0 (o0 is the destination, not a source)
    constexpr uint64_t TEST_AND = 0x488b0185a00c0000ull; // AND.equalzero.u32 p1 0 0 (VTST, shares VBW's leading bits)
    // Tearaway vignette (0x182ec1): reads the raw word, unpacks it, never packs
    TestProgram vignette(0x182ec1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, OR_R0_O0, VPCKF16U8_O0_R0 });
    EXPECT_TRUE(shader::fragment_program_reads_output_word(*vignette.program()));
    EXPECT_FALSE(shader::fragment_program_packs_bytes(*vignette.program()));
    EXPECT_TRUE(shader::fragment_input_is_surface_word(*vignette.program()));
    // self-packing program (0x3880 class): raw read + VPCKU8F16 into o0
    TestProgram packer(0x38c1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, OR_PA0_O0, VPCKU8F16_O0_PA0 });
    EXPECT_TRUE(shader::fragment_program_packs_bytes(*packer.program()));
    EXPECT_TRUE(shader::fragment_input_is_surface_word(*packer.program()));
    // packing alone is enough
    TestProgram pack_only(0x38c1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, VPCKU8F16_O0_PA0 });
    EXPECT_TRUE(shader::fragment_input_is_surface_word(*pack_only.program()));
    // B157 colour-preserving pass keeps the word
    TestProgram pass_through(0x1826c1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, OR_R0_O0, VMOV_R0ZW_O0ZW, VMOV_O0_R0 });
    EXPECT_TRUE(shader::fragment_input_is_surface_word(*pass_through.program()));
    // writing o0 with a bitwise op or a VTST is not a raw read of it
    TestProgram writes(0x38c1, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, TEST_AND, OR_O0_PA0 });
    EXPECT_FALSE(shader::fragment_program_reads_output_word(*writes.program()));
    // the half flag keeps halves whatever the code does
    TestProgram half(0x182ac5, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, OR_R0_O0, VPCKU8F16_O0_PA0 });
    EXPECT_FALSE(shader::fragment_input_is_surface_word(*half.program()));
    // not native colour
    TestProgram plain(SCE_GXM_PROGRAM_FLAG_FRAGMENT, SCE_GXM_PARAMETER_TYPE_F16, 4, { PHAS, OR_R0_O0, VPCKU8F16_O0_PA0 });
    EXPECT_FALSE(shader::fragment_input_is_surface_word(*plain.program()));
}

TEST(FragmentHints, SamplersDeclareHowManyComponentsTheyRead) {
    std::vector<uint8_t> storage(sizeof(SceGxmProgram) + 4 * sizeof(SceGxmProgramParameter), 0);
    auto *program = reinterpret_cast<SceGxmProgram *>(storage.data());
    program->parameter_count = 4;
    program->parameters_offset = static_cast<uint32_t>(sizeof(SceGxmProgram) - offsetof(SceGxmProgram, parameters_offset));
    auto *parameters = reinterpret_cast<SceGxmProgramParameter *>(storage.data() + sizeof(SceGxmProgram));
    const auto declare = [&](int i, SceGxmParameterCategory category, uint8_t components, int32_t unit, uint32_t array_size) {
        parameters[i].category = category;
        parameters[i].component_count = components;
        parameters[i].resource_index = unit;
        parameters[i].array_size = array_size;
    };
    declare(0, SCE_GXM_PARAMETER_CATEGORY_SAMPLER, 4, 0, 1);
    declare(1, SCE_GXM_PARAMETER_CATEGORY_SAMPLER, 1, 1, 1); // a light map
    declare(2, SCE_GXM_PARAMETER_CATEGORY_UNIFORM, 1, 5, 1);
    declare(3, SCE_GXM_PARAMETER_CATEGORY_SAMPLER, 2, 14, 9); // reaches past the last unit

    SceGxmTextureFormat formats[SCE_GXM_MAX_TEXTURE_UNITS]{};
    shader::declared_texture_formats(*program, formats);
    for (uint32_t unit = 0; unit < SCE_GXM_MAX_TEXTURE_UNITS; unit++)
        EXPECT_EQ(formats[unit], unit == 1 ? SCE_GXM_TEXTURE_FORMAT_U8_R : unit >= 14 ? SCE_GXM_TEXTURE_FORMAT_U8U8_GR
                                                                                      : SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR)
            << unit;
}
