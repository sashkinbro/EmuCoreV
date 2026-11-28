// Host tests for the register layout of the fragment colour (shader/fragment_output.h).
#include <gtest/gtest.h>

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
