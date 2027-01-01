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

#include <gxm/types.h>
#include <shader/hints.h>
#include <shader/usse_translator_entry.h>
#include <shader/usse_translator_types.h>
#include <shader/usse_types.h>

#include <features/state.h>

#include <string>
#include <vector>

namespace shader {

static constexpr int COLOR_ATTACHMENT_TEXTURE_SLOT_IMAGE = 0;
static constexpr int MASK_TEXTURE_SLOT_IMAGE = 1;
static constexpr int COLOR_ATTACHMENT_RAW_TEXTURE_SLOT_IMAGE = 3;
static constexpr uint32_t CURRENT_VERSION = 51; // 51: the textures of a point read their coordinates again (the store had been lost); 50: of a NaN and a number a minimum and a maximum take the number, as on the console; 49: an index register counts single registers in the commands that number single registers (bitwise and integer ones), a command that writes one channel takes the 0 or 1 that stands for that channel; 48: limiting the colour to [0, 1] is left to an RGBA8 attachment like its last rounding, also in the variants for the blend unit; 47: the old colour of an RGBA8 attachment is taken as it was read, a rounded number does not go through an integer, no second limit to [0, 1], texels only for halves are read as halves, a value that can not be a NaN is limited by one clamp, SignedZeroInfNanPreserve only where a NaN is looked for; 46: how large a dot product, a logarithm and a power of 2 can be is known (fewer saturations of halves), the empty lane of a square goes away; 45: the coordinates inside a point as the console has them, texels of plain textures are known to be within [0, 1], the last rounding of the colour is left to an RGBA8 attachment by a specialization constant; 44: bits are followed to where they were made, arithmetic with known numbers and checks of narrow numbers go away; 43: register arrays read at computed places are taken apart; 42: two halves are read as a float through a uint (Adreno), bit fields at a fixed place are folded; 41: every module goes through spirv_simplify.h (registers become values, saturation only where a half can overflow), the corrections of casted textures are their own variant; 40: F16 instructions run on halves where the device has them (feature half_arithmetic), the Vita depth rule measured on a console (renderer/depth_window.h, no fragment discard), sampler casts are a specialization constant, tests of the sign bit and byte masks (VTST, VTSTMSK), fixed (C10) fragment inputs; 39: clip-space depth written without dividing by w (no NaN on the eye plane); 38: vertex pulling (vertex attributes whose stride or offset is not a multiple of their component size are read from guest memory by the vertex shader, vertex render info stream_info[]); 37: Vulkan mask bit (mask update programs write a storage image, the mask test is a specialization constant), W clamp clip plane (vertex uniform w_clamp); 36: native-colour o0 input is the packed surface word only for programs that read it raw or pack bytes, half programs get halves (B046/B168); 35: native-colour programs handing the packed o0 word back unchanged keep the surface layout (B157); 34: Vita depth range rule (far-plane clip distance / fragment discard, per-vertex clamp without depth clamp); 33: GXM dither on <8 bit colour surfaces (dither_enabled uniform); 28: shader module keys cover every Hints field the recompiler reads; 29: native-colour o0 register layout, raw f16 register moves; 30: native-colour half flags; 31: native-colour o0 is packed bytes only when the program packs; 32: unaligned store spill follows the mask span (B008), immediate sources ignore the repeat offset (B014)
// fragment shader using the rendering surface as a storage image (because of shader interlock) have a line
// layout (constant_id = GAMMA_CORRECTION_SPECIALIZATIO_ID) const bool is_srgb = false;
// Setting this constant to true performs gamma correction in the shader
static constexpr uint32_t GAMMA_CORRECTION_SPECIALIZATION_ID = 0;
// fragment shaders of a renderer using the mask bit test the scene's mask only when this specialization constant is true
static constexpr uint32_t MASK_TEST_SPECIALIZATION_ID = 1;
// true when a sampled surface is read through another format: at another resolution than the Vita's, or as the raw bits of halves
static constexpr uint32_t SAMPLER_CASTS_SPECIALIZATION_ID = 2;
// true: the pipeline writes the colour unblended to an attachment of 8-bit unorm channels, which rounds it as the program would
static constexpr uint32_t ROUNDING_TARGET_SPECIALIZATION_ID = 3;
// the locations of v_Color0 and v_Color1, which the vertex shader clamps to [0, 1] like the hardware
static constexpr uint32_t VARYING_COLOR_LOCATIONS = 1u << 1 | 1u << 2;

struct GeneratedShader {
    usse::SpirvCode spirv;
    // USSE instructions the translator dropped (counted in every build type, 0 = fully translated)
    usse::UsseTranslationStats usse_stats;
};

// Dump generated SPIR-V disassembly up to this point
void spirv_disasm_print(const usse::SpirvCode &spirv_binary, std::string *spirv_dump = nullptr);

// Cache-only callbacks can disable disassembly.
// simplify = false: the module as the translator writes it, with the registers as variables (the shader checks add their own code to it)
GeneratedShader convert_gxp(const SceGxmProgram &program, const std::string &shader_hash, const FeatureState &features, const Hints &hints, bool maskupdate = false,
    bool force_shader_debug = false, const std::function<bool(const std::string &ext, const std::string &dump)> &dumper = nullptr,
    bool dump_disassembly = true, bool simplify = true);

} // namespace shader
