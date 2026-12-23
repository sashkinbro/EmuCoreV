// Register layout of the fragment colour (o0 for native-colour programs, pa0 otherwise).
#pragma once

#include <gxm/types.h>

#include <cstdint>
#include <string_view>

namespace shader {

// How the recompiler reads the final fragment colour from its register, or preloads o0 with the current
// surface colour (programmable blending).
//
// A non-native-colour program leaves its result in pa0 in the declared output type; the GXM shader patcher
// appends the conversion to the surface format, which the host emulates by reading the declared type and
// letting the attachment convert.
//
// A native-colour program (SCE_GXM_PROGRAM_FLAG_NATIVECOLOR_USED) works on o0 directly. o0 is preloaded with
// the surface pixel in its raw register layout (a U8U8U8U8 pixel is one word of four bytes, read back with
// e.g. `OR r0.x o0.x` + VPCKF16U8), and the program normally leaves its result in that same layout (it packs
// itself, e.g. VPCKU8F16 + a raw f16 move into o0). Its declared output type (often half4) does not describe
// o0 then. Programs flagged SCE_GXM_PROGRAM_FLAG_NATIVECOLOR_HALF work on unpacked halves in o0 both ways, and
// SCE_GXM_PROGRAM_FLAG_NATIVECOLOR_HALF_OUTPUT ones leave unpacked halves there at the end (the pixel back end
// packs them); that is the declared type. Only byte-per-channel surfaces are remapped: F16/F32 surfaces match
// the declared type and packed formats are not modelled here.
enum class FragmentColorLayout {
    Declared, // the program's declared output type
    PackedU8, // four unsigned bytes in one word
    PackedS8, // four signed bytes in one word
};

inline FragmentColorLayout fragment_color_layout(bool surface_layout, SceGxmColorFormat color_format) {
    if (!surface_layout)
        return FragmentColorLayout::Declared;

    switch (static_cast<SceGxmColorBaseFormat>(color_format & SCE_GXM_COLOR_BASE_FORMAT_MASK)) {
    case SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8:
    case SCE_GXM_COLOR_BASE_FORMAT_U8U8U8:
        return FragmentColorLayout::PackedU8;
    case SCE_GXM_COLOR_BASE_FORMAT_S8S8S8S8:
        return FragmentColorLayout::PackedS8;
    default:
        return FragmentColorLayout::Declared;
    }
}

// Whether the header flags allow o0 to hold the surface pixel in its register layout when the program starts (programmable
// blending). The program code decides in the end, see fragment_input_is_surface_word.
inline bool fragment_input_in_surface_layout(const SceGxmProgram &program) {
    return program.is_native_color() && !(program.program_flags & SCE_GXM_PROGRAM_FLAG_NATIVECOLOR_HALF);
}

// Whether o0 holds the surface pixel in its register layout when the program ends.
inline bool fragment_output_in_surface_layout(const SceGxmProgram &program) {
    return fragment_input_in_surface_layout(program) && !(program.program_flags & SCE_GXM_PROGRAM_FLAG_NATIVECOLOR_HALF_OUTPUT);
}

namespace detail {
// Fixed bits and fields of a USSE instruction word by its decoder bit string (usse_translator_entry.cpp): pattern[0] is bit 63,
// '0'/'1' are fixed bits, a field is every bit carrying its letter, most significant first.
constexpr bool usse_matches(uint64_t word, std::string_view pattern) {
    for (size_t i = 0; i < pattern.size(); i++)
        if ((pattern[i] == '0' || pattern[i] == '1') && ((word >> (63 - i)) & 1) != static_cast<uint64_t>(pattern[i] - '0'))
            return false;
    return true;
}
constexpr uint32_t usse_field(uint64_t word, std::string_view pattern, char letter) {
    uint32_t value = 0;
    for (size_t i = 0; i < pattern.size(); i++)
        if (pattern[i] == letter)
            value = (value << 1) | static_cast<uint32_t>((word >> (63 - i)) & 1);
    return value;
}
constexpr std::string_view USSE_VMOV = "00111pppstrydecbmmaanoooiwwwwkllffgghhhhjjjjjjqqqqqquuuuuuvvvvvv";
constexpr std::string_view USSE_VBW = "01ooopppsnrydecxaaaaittttthhbwkkffggjjjjjjjlllllllmmmmmmmqqqqqqq";
constexpr std::string_view USSE_NOP = "11111----000-----------101--------------------------------------";
constexpr std::string_view USSE_SMP = "11100pppsn-ymrceffaaddlltbbggkhhiijjoooooooqqqqqqquuuuuuuvvvvvvv";
constexpr std::string_view USSE_VPCK = "01000pppsnuydercaaaaffftttmmmmbbkkllgggggggoohiijjqqqqqqvwwwwwwx";
// VBW shares its leading bits with VPCK (op 0), VTST (op 1) and VTSTMSK (op 7), which the decoder matches first
constexpr bool usse_is_vbw(uint64_t word) {
    if (!usse_matches(word, USSE_VBW))
        return false;
    const uint32_t op = usse_field(word, USSE_VBW, 'o');
    return op != 0 && op != 1 && op != 7;
}
} // namespace detail

// Whether the program itself packs bytes (VPCK to U8/S8/O8) anywhere in its primary or secondary phase. Only such a
// native-colour program can leave a packed U8x4 pixel in o0; one that never packs (a plain texture copy "VMOV.f16 o0 pa0",
// NFS / Uncharted) leaves unpacked halves there even when its header flags do not say so, and reading them as bytes gives
// colour noise. The destination format `ttt` of the VPCK decoder entry is 0 = U8, 1 = S8, 2 = O8.
inline bool fragment_program_packs_bytes(const SceGxmProgram &program) {
    const auto packs_bytes = [](const uint64_t *begin, const uint64_t *end) {
        for (const uint64_t *word = begin; word < end; ++word)
            if (detail::usse_matches(*word, detail::USSE_VPCK) && detail::usse_field(*word, detail::USSE_VPCK, 't') <= 2)
                return true;
        return false;
    };
    const uint64_t *primary = program.primary_program_start();
    return packs_bytes(primary, primary + program.primary_program_instr_count)
        || packs_bytes(program.secondary_program_start(), program.secondary_program_end());
}

// Whether the program reads o0 as a raw word: a bitwise op (VBW: OR/AND/XOR/shift) with o0 as its first source, the
// compiler's idiom for fetching the packed surface pixel (`OR r0.x o0.x 0x0`, then VPCKF16U8 or a raw move back).
inline bool fragment_program_reads_output_word(const SceGxmProgram &program) {
    using detail::USSE_VBW;
    using detail::usse_field;
    const uint64_t *code = program.primary_program_start();
    for (uint32_t i = 0; i < program.primary_program_instr_count; i++) {
        const uint64_t w = code[i];
        // first source: bank 1 without extension = OUTPUT, register 0
        if (detail::usse_is_vbw(w) && usse_field(w, USSE_VBW, 'c') == 0 && usse_field(w, USSE_VBW, 'f') == 1 && usse_field(w, USSE_VBW, 'm') == 0)
            return true;
    }
    return false;
}

// B046/B168: whether o0 holds the packed surface pixel when the program starts. The header flags are not enough: a
// native-colour program that works on halves gets the pixel unpacked into halves (and packed again behind it), only a program
// that handles the packed word itself sees the word. Such a program reads o0 as a raw word or packs bytes itself (shader
// corpus, 3,181 native-colour programs reading o0: every raw reader matches one of the two, of the 468 reading o0 with F16
// arithmetic only one does, and it packs). A half program (LBP legal text, Ninja Gaiden fade pass:
// `VF16ADD o0.xyz o0.xyz sa2.zzz ... VMOV.f32 o0.xy pa0.xy`) handed the packed word drew magenta / red-only colours.
inline bool fragment_input_is_surface_word(const SceGxmProgram &program) {
    return fragment_input_in_surface_layout(program) && (fragment_program_packs_bytes(program) || fragment_program_reads_output_word(program));
}

// B157: whether a half4 native-colour program hands the incoming o0 word back unchanged. Tearaway's stencil/depth-only passes
// (e.g. a900f9b5, 0x1826c1) end with the compiler's colour-preserving idiom
//     OR r0.x o0.x 0x0 ... VMOV.f16 r0.--zw o0.--zw ; VMOV.f16 o0.xyzw r0.xyzw
// o0.x is the packed surface pixel on entry (some of them unpack it: VPCKF16U8 o0.xy r0.xy), and the final raw move puts that
// same word back, so o0 ends in the surface layout although the program never packs and may carry the HALF_OUTPUT flag. Reading
// it back as the declared halves drew those passes as black/red noise. Matched: the last primary instruction is an unpredicated
// raw f16 VMOV into o0 whose source register received `OR <reg>.x o0.x 0x0`. Shader corpus (32,703 programs): no match; the
// B157 capture: exactly the 10 pass-through programs.
inline bool fragment_program_returns_input_word(const SceGxmProgram &program) {
    using detail::usse_field;
    using detail::usse_matches;
    if (!program.is_native_color() || !program.vertex_varyings() || program.get_fragment_output_type() != SCE_GXM_PARAMETER_TYPE_F16
        || program.get_fragment_output_component_count() != 4)
        return false;
    const uint64_t *code = program.primary_program_start();
    int last = static_cast<int>(program.primary_program_instr_count) - 1;
    while (last >= 0 && usse_matches(code[last], detail::USSE_NOP))
        --last;
    if (last < 0)
        return false;
    const uint64_t mov = code[last];
    constexpr uint32_t data_type_f16 = 4; // DataType::F16
    if (!usse_matches(mov, detail::USSE_VMOV) || usse_field(mov, detail::USSE_VMOV, 'p') != 0 || usse_field(mov, detail::USSE_VMOV, 'm') != 0
        || usse_field(mov, detail::USSE_VMOV, 'o') != data_type_f16)
        return false;
    // dest o0 (bank select 1 without extension = OUTPUT), word 0 written (f16 mask bit 0 = lanes xy)
    if (usse_field(mov, detail::USSE_VMOV, 'd') != 0 || usse_field(mov, detail::USSE_VMOV, 'l') != 1 || usse_field(mov, detail::USSE_VMOV, 'j') != 0
        || (usse_field(mov, detail::USSE_VMOV, 'h') & 1) == 0 || usse_field(mov, detail::USSE_VMOV, 'c') != 0)
        return false;
    // source: a temporary (0) or primary attribute (2) register
    const uint32_t bank = usse_field(mov, detail::USSE_VMOV, 'f');
    const uint32_t reg = usse_field(mov, detail::USSE_VMOV, 'u');
    if (bank != 0 && bank != 2)
        return false;
    for (int i = 0; i < last; i++) {
        const uint64_t w = code[i];
        if (!usse_matches(w, detail::USSE_VBW))
            continue;
        // OR (op1 2, op2 1), unpredicated, dest <bank><reg>, src1 o0, src2 the immediate 0
        const bool is_or = usse_field(w, detail::USSE_VBW, 'o') == 2 && usse_field(w, detail::USSE_VBW, 'b') == 1 && usse_field(w, detail::USSE_VBW, 'p') == 0;
        const bool to_reg = usse_field(w, detail::USSE_VBW, 'd') == 0 && usse_field(w, detail::USSE_VBW, 'k') == bank && usse_field(w, detail::USSE_VBW, 'j') == reg;
        const bool from_o0 = usse_field(w, detail::USSE_VBW, 'c') == 0 && usse_field(w, detail::USSE_VBW, 'f') == 1 && usse_field(w, detail::USSE_VBW, 'm') == 0;
        const bool zero_imm = usse_field(w, detail::USSE_VBW, 'x') == 1 && usse_field(w, detail::USSE_VBW, 'g') == 2 && usse_field(w, detail::USSE_VBW, 'q') == 0
            && usse_field(w, detail::USSE_VBW, 'l') == 0 && usse_field(w, detail::USSE_VBW, 't') == 0 && usse_field(w, detail::USSE_VBW, 'i') == 0
            && usse_field(w, detail::USSE_VBW, 'h') == 0;
        if (is_or && to_reg && from_o0 && zero_imm)
            return true;
    }
    return false;
}

} // namespace shader
