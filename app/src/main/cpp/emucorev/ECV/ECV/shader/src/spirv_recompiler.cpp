// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
// Copyright (c) 2002-2011 The ANGLE Project Authors.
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

#include <shader/spirv_recompiler.h>
#include <shader/uniform_block.h>
#include <shader/thread_buffer_bounds.h>
#include <shader/usse_disasm.h>
#include <shader/usse_program_analyzer.h>
#include <shader/usse_utilities.h>
#include <shader/vertex_pull.h>

#include <gxm/functions.h>
#include <gxm/types.h>
#include <shader/fragment_output.h>
#include <shader/gxp_parser.h>
#include <shader/usse_translator_entry.h>
#include <shader/usse_translator_types.h>
#include <util/fs.h>
#include <util/log.h>
#include <util/overloaded.h>

#include <SPIRV/SpvBuilder.h>
#include <SPIRV/disassemble.h>
#include <spirv_glsl.hpp>

#include <algorithm>
#include <fstream>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

#ifndef NDEBUG
static constexpr bool LOG_SHADER_CODE = false;
static constexpr bool DUMP_SPIRV_BINARIES = false;
#endif

using namespace shader::usse;

namespace shader {

// **************
// * Constants *
// **************

static constexpr int REG_PA_COUNT = 32 * 4;
static constexpr int REG_SA_COUNT = 32 * 4;
static constexpr int REG_I_COUNT = 3 * 4;
static constexpr int REG_TEMP_COUNT = 20 * 4;
static constexpr int REG_INDEX_COUNT = 2 * 4;
static constexpr int REG_PRED_COUNT = 4 * 4;
static constexpr int REG_O_COUNT = 20 * 4;

// **************
// * Prototypes *
// **************

static spv::Id get_type_fallback(spv::Builder &b);

// ******************
// * Helper structs *
// ******************

// Keeps track of current struct declaration
// TODO: Handle struct arrays and multiple struct instances.
//       The current (and the former) approach is quite naive, in that it assumes:
//           1) there is only one struct instance per declared struct
//           2) there are no struct array instances
struct StructDeclContext {
    std::string name;
    usse::RegisterBank reg_type = usse::RegisterBank::INVALID;
    std::vector<spv::Id> field_ids;
    std::vector<std::string> field_names; // count must be equal to `field_ids`
    bool is_interface_block{ false };

    bool empty() const { return name.empty(); }
    void clear() { *this = {}; }
};

// TODO do we need this? This is made to avoid spir-v validation error regarding interface variables
struct VarToReg {
    spv::Id var;
    bool pa; // otherwise sa
    uint32_t offset;
    uint32_t size;
    DataType dtype;
    bool convert_to_float; // is the the an integer that has to be seen as a float?
    int32_t location = -1; // interface location (diagnostics)

    // a vertex attribute the shader reads from guest memory itself (see shader/vertex_pull.h): var is then a private variable that the
    // shader fills at its start instead of a vertex input
    struct Pull {
        bool active = false;
        uint32_t stream = 0;
        uint32_t offset = 0;
        uint32_t stride = 0;
        bool instanced = false;
        SceGxmAttributeFormat format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
        bool regformat = false; // the shader declares the type of the attribute: the elements are raw unsigned integers
        uint32_t element_count = 0;
        uint32_t element_size = 0;
    } pull;
};

struct TranslationState {
    std::string hash;
    spv::Id last_frag_data_id = spv::NoResult;
    spv::Id color_attachment_id = spv::NoResult;
    spv::Id color_attachment_raw_id = spv::NoResult;
    spv::Id mask_id = spv::NoResult;
    spv::Id frag_coord_id = spv::NoResult;
    spv::Id front_facing_id = spv::NoResult;
    spv::Id point_coord_private_id = spv::NoResult;
    spv::Id point_coord_input_id = spv::NoResult; // gl_PointCoord, copied (with the polygon mode flips) to the private variable the textures read
    spv::Id render_info_id = spv::NoResult;
    std::vector<VarToReg> var_to_regs;
    std::vector<spv::Id> interfaces;
    // vertex index / instance index inputs of the shader (also used by the pulled attributes), created when the first one needs them
    spv::Id vertex_index_id = spv::NoResult;
    spv::Id instance_index_id = spv::NoResult;
    bool is_maskupdate = false;
    bool is_fragment = false;
    bool is_target_glsl = false;
    bool is_vulkan = false;
    spv::ImageFormat image_storage_format = spv::ImageFormat::ImageFormatUnknown;
    const Hints *hints = nullptr;
    usse::UsseTranslationStats usse_stats;
};

static DataType apply_fragment_color_layout(DataType declared, FragmentColorLayout layout) {
    switch (layout) {
    case FragmentColorLayout::PackedU8:
        return DataType::UINT8;
    case FragmentColorLayout::PackedS8:
        return DataType::INT8;
    default:
        return declared;
    }
}

static bool is_u8_alpha_color_surface(const TranslationState &state) {
    return state.hints->color_format == SCE_GXM_COLOR_FORMAT_U8_A;
}

// GXM dithers the colour written to a surface with less than 8 bits per channel when the surface's dither bit is set.
// The exact hardware pattern is not recovered: PROVISIONAL ordered 4x4 Bayer dither of one quantisation step of the
// channel, applied before the (host) quantisation. Formats of 8 bits and more emit no code at all.
static spv::Id apply_surface_dither(spv::Builder &b, const TranslationState &state, const spv::Id color) {
    float amp[4];
    switch (gxm::get_base_format(state.hints->color_format)) {
    case SCE_GXM_COLOR_BASE_FORMAT_U5U6U5:
        amp[0] = 1.0f / 31.0f, amp[1] = 1.0f / 63.0f, amp[2] = 1.0f / 31.0f, amp[3] = 0.0f;
        break;
    case SCE_GXM_COLOR_BASE_FORMAT_U1U5U5U5:
        amp[0] = amp[1] = amp[2] = 1.0f / 31.0f, amp[3] = 0.0f;
        break;
    case SCE_GXM_COLOR_BASE_FORMAT_U4U4U4U4:
        amp[0] = amp[1] = amp[2] = amp[3] = 1.0f / 15.0f;
        break;
    default:
        return color;
    }
    const spv::Id f32 = b.makeFloatType(32);
    const spv::Id u32 = b.makeUintType(32);
    const spv::Id v4 = b.makeVectorType(f32, 4);
    const spv::Id coord = b.createLoad(state.frag_coord_id, spv::NoPrecision);
    const auto pixel = [&](const unsigned comp) {
        const spv::Id c = b.createCompositeExtract(coord, f32, comp);
        const spv::Id u = b.createUnaryOp(spv::OpConvertFToU, u32, c);
        return b.createBinOp(spv::OpBitwiseAnd, u32, u, b.makeUintConstant(3));
    };
    const auto bit = [&](const spv::Id value, const unsigned shift_right, const unsigned shift_left) {
        spv::Id v = shift_right ? b.createBinOp(spv::OpShiftRightLogical, u32, value, b.makeUintConstant(shift_right)) : value;
        v = b.createBinOp(spv::OpBitwiseAnd, u32, v, b.makeUintConstant(1));
        return shift_left ? b.createBinOp(spv::OpShiftLeftLogical, u32, v, b.makeUintConstant(shift_left)) : v;
    };
    const spv::Id x = pixel(0);
    const spv::Id y = pixel(1);
    const spv::Id a = b.createBinOp(spv::OpBitwiseXor, u32, x, y);
    // bit reversed interleave of (x ^ y, y): the classic 4x4 Bayer matrix 0 8 2 10 / 12 4 14 6 / 3 11 1 9 / 15 7 13 5
    spv::Id index = bit(a, 0, 3);
    index = b.createBinOp(spv::OpBitwiseOr, u32, index, bit(y, 0, 2));
    index = b.createBinOp(spv::OpBitwiseOr, u32, index, bit(a, 1, 1));
    index = b.createBinOp(spv::OpBitwiseOr, u32, index, bit(y, 1, 0));
    spv::Id noise = b.createUnaryOp(spv::OpConvertUToF, f32, index);
    noise = b.createBinOp(spv::OpFAdd, f32, noise, b.makeFloatConstant(0.5f));
    noise = b.createBinOp(spv::OpFMul, f32, noise, b.makeFloatConstant(1.0f / 16.0f));
    noise = b.createBinOp(spv::OpFSub, f32, noise, b.makeFloatConstant(0.5f));
    const spv::Id enabled_ptr = utils::create_access_chain(b, spv::StorageClassUniform, state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_dither_enabled) });
    noise = b.createBinOp(spv::OpFMul, f32, noise, b.createLoad(enabled_ptr, spv::NoPrecision));
    const spv::Id noise4 = b.createCompositeConstruct(v4, { noise, noise, noise, noise });
    const spv::Id amp4 = b.makeCompositeConstant(v4, { b.makeFloatConstant(amp[0]), b.makeFloatConstant(amp[1]), b.makeFloatConstant(amp[2]), b.makeFloatConstant(amp[3]) });
    return b.createBinOp(spv::OpFAdd, v4, color, b.createBinOp(spv::OpFMul, v4, noise4, amp4));
}

static spv::Id alpha_surface_to_shader_color(spv::Builder &b, const spv::Id color) {
    // Host R8 reads (R, 0, 0, 1); GXM A8 exposes (0, 0, 0, R).
    return b.createOp(spv::OpVectorShuffle, b.getTypeId(color), { { true, color }, { true, color }, { false, 1 }, { false, 2 }, { false, 1 }, { false, 0 } });
}

static spv::Id shader_color_to_alpha_surface(spv::Builder &b, const spv::Id color) {
    // Store guest alpha in host red, retaining alpha for blend factors.
    return b.createOp(spv::OpVectorShuffle, b.getTypeId(color), { { true, color }, { true, color }, { false, 3 }, { false, 1 }, { false, 2 }, { false, 3 } });
}

struct VertexProgramOutputProperties {
    std::string name;
    std::uint32_t component_count{};
    std::uint32_t location{};
};
using VertexProgramOutputPropertiesMap = std::map<SceGxmVertexProgramOutputs, VertexProgramOutputProperties>;

// ******************************
// * Functions (implementation) *
// ******************************

static spv::Id create_array_if_needed(spv::Builder &b, const spv::Id param_id, const Input &input, const uint32_t explicit_array_size = 0) {
    // disabled
    return param_id;

    const auto array_size = explicit_array_size == 0 ? input.array_size : explicit_array_size;
    if (array_size > 1) {
        const auto array_size_id = b.makeUintConstant(array_size);
        return b.makeArrayType(param_id, array_size_id, 0);
    }
    return param_id;
}

static spv::Id get_type_basic(spv::Builder &b, const Input &input) {
    switch (input.type) {
        // clang-format off
    case DataType::C10:
    case DataType::F16:
    case DataType::F32:
         return b.makeFloatType(32);

    case DataType::UINT8:
    case DataType::UINT16:
    case DataType::UINT32:
        return b.makeUintType(32);

    case DataType::INT8:
    case DataType::INT16:
    case DataType::INT32:
        return b.makeIntType(32);

    // clang-format on
    default: {
        LOG_ERROR("Unsupported parameter type 0x{:0X} used in shader.", fmt::underlying(input.type));
        return get_type_fallback(b);
    }
    }
}

static spv::Id get_type_fallback(spv::Builder &b) {
    return b.makeFloatType(32);
}

static spv::Id get_type_scalar(spv::Builder &b, const Input &input) {
    spv::Id param_id = get_type_basic(b, input);
    param_id = create_array_if_needed(b, param_id, input);
    return param_id;
}

static spv::Id get_type_vector(spv::Builder &b, const Input &input) {
    if (input.component_count == 1) {
        return get_type_scalar(b, input);
    }
    spv::Id param_id = get_type_basic(b, input);
    param_id = b.makeVectorType(param_id, input.component_count);

    return param_id;
}

static spv::Id get_type_array(spv::Builder &b, const Input &input) {
    spv::Id param_id = get_type_basic(b, input);
    if (input.component_count > 1) {
        param_id = b.makeVectorType(param_id, input.component_count);
    }

    // TODO: Stride
    param_id = b.makeArrayType(param_id, b.makeUintConstant(input.array_size), 1);

    return param_id;
}

static spv::Id get_param_type(spv::Builder &b, const Input &input) {
    switch (input.generic_type) {
    case GenericType::SCALER:
        return get_type_scalar(b, input);
    case GenericType::VECTOR:
        return get_type_vector(b, input);
    case GenericType::ARRAY:
        return get_type_array(b, input);
    default:
        return get_type_fallback(b);
    }
}

static spv::StorageClass reg_type_to_spv_storage_class(usse::RegisterBank reg_type) {
    switch (reg_type) {
    case usse::RegisterBank::TEMP:
        return spv::StorageClassPrivate;
    case usse::RegisterBank::PRIMATTR:
        return spv::StorageClassInput;
    case usse::RegisterBank::OUTPUT:
        return spv::StorageClassOutput;
    case usse::RegisterBank::SECATTR:
        return spv::StorageClassUniformConstant;
    case usse::RegisterBank::FPINTERNAL:
        return spv::StorageClassPrivate;

    case usse::RegisterBank::SPECIAL: break;
    case usse::RegisterBank::GLOBAL: break;
    case usse::RegisterBank::FPCONSTANT: break;
    case usse::RegisterBank::IMMEDIATE: break;
    case usse::RegisterBank::INDEX: break;
    case usse::RegisterBank::INDEXED1: break;
    case usse::RegisterBank::INDEXED2: break;

    case usse::RegisterBank::MAXIMUM:
    case usse::RegisterBank::INVALID:
    default:
        return spv::StorageClassMax;
    }

    LOG_WARN("Unsupported reg_type {}", static_cast<uint32_t>(reg_type));
    return spv::StorageClassMax;
}

static spv::Id create_param_sampler(spv::Builder &b, const std::string &name, const spv::Dim dim_type) {
    spv::Id sampled_type = b.makeFloatType(32);
    spv::Id image_type = b.makeImageType(sampled_type, dim_type, false, false, false, 1, spv::ImageFormatUnknown);
    spv::Id sampled_image_type = b.makeSampledImageType(image_type);
    return b.createVariable(spv::NoPrecision, spv::StorageClassUniformConstant, sampled_image_type, name.c_str());
}

// The vertex attribute that the shader input with this register index reads from guest memory itself (vertex pulling, see
// shader/vertex_pull.h), nullptr when the attribute comes from the vertex input
static const SceGxmVertexAttribute *find_pulled_attribute(const TranslationState &translation_state, const FeatureState &features, uint32_t reg_index, const SceGxmVertexStream *&stream) {
    const Hints *hints = translation_state.hints;
    if (translation_state.is_fragment || translation_state.is_maskupdate || !translation_state.is_vulkan || !features.enable_memory_mapping
        || !hints->attributes || !hints->vertex_streams)
        return nullptr;

    for (const SceGxmVertexAttribute &attribute : *hints->attributes) {
        if (attribute.regIndex != reg_index || attribute.streamIndex >= hints->vertex_streams->size())
            continue;
        stream = &(*hints->vertex_streams)[attribute.streamIndex];
        return vertex_attribute_is_pulled(attribute, *stream) ? &attribute : nullptr;
    }
    return nullptr;
}

// number of stream_info[] slots of the vertex render info block (highest stream with a pulled attribute + 1)
static uint32_t pulled_stream_slot_count(const TranslationState &translation_state, const FeatureState &features) {
    const Hints *hints = translation_state.hints;
    if (translation_state.is_fragment || translation_state.is_maskupdate || !translation_state.is_vulkan || !features.enable_memory_mapping
        || !hints->attributes || !hints->vertex_streams)
        return 0;

    uint32_t slots = 0;
    for (const SceGxmVertexAttribute &attribute : *hints->attributes) {
        if (attribute.streamIndex < hints->vertex_streams->size() && vertex_attribute_is_pulled(attribute, (*hints->vertex_streams)[attribute.streamIndex]))
            slots = std::max<uint32_t>(slots, attribute.streamIndex + 1u);
    }
    return slots;
}

// IEEE binary16 bits (uint, low 16 bits) to float, exact for every value (denormals, infinities and NaNs keep their kind)
static spv::Id half_bits_to_float(spv::Builder &b, spv::Id half_bits) {
    const spv::Id u32 = b.makeUintType(32);
    const spv::Id f32 = b.makeFloatType(32);
    const spv::Id boolean = b.makeBoolType();

    const spv::Id sign = b.createBinOp(spv::OpShiftLeftLogical, u32, b.createBinOp(spv::OpBitwiseAnd, u32, half_bits, b.makeUintConstant(0x8000)), b.makeUintConstant(16));
    const spv::Id exponent = b.createBinOp(spv::OpBitwiseAnd, u32, b.createBinOp(spv::OpShiftRightLogical, u32, half_bits, b.makeUintConstant(10)), b.makeUintConstant(0x1F));
    const spv::Id mantissa = b.createBinOp(spv::OpBitwiseAnd, u32, half_bits, b.makeUintConstant(0x3FF));

    const spv::Id normal = b.createBinOp(spv::OpBitwiseOr, u32,
        b.createBinOp(spv::OpShiftLeftLogical, u32, b.createBinOp(spv::OpIAdd, u32, exponent, b.makeUintConstant(112)), b.makeUintConstant(23)),
        b.createBinOp(spv::OpShiftLeftLogical, u32, mantissa, b.makeUintConstant(13)));
    // a denormal is mantissa * 2^-24 (exact in float)
    const spv::Id denormal = b.createUnaryOp(spv::OpBitcast, u32,
        b.createBinOp(spv::OpFMul, f32, b.createUnaryOp(spv::OpConvertUToF, f32, mantissa), b.makeFloatConstant(5.9604644775390625e-8f)));
    const spv::Id special = b.createBinOp(spv::OpBitwiseOr, u32, b.makeUintConstant(0x7F800000u), b.createBinOp(spv::OpShiftLeftLogical, u32, mantissa, b.makeUintConstant(13)));

    spv::Id magnitude = b.createTriOp(spv::OpSelect, u32, b.createBinOp(spv::OpIEqual, boolean, exponent, b.makeUintConstant(31)), special, normal);
    magnitude = b.createTriOp(spv::OpSelect, u32, b.createBinOp(spv::OpIEqual, boolean, exponent, b.makeUintConstant(0)), denormal, magnitude);
    return b.createUnaryOp(spv::OpBitcast, f32, b.createBinOp(spv::OpBitwiseOr, u32, magnitude, sign));
}

// One pulled element (raw bits, zero extended) as the scalar the vertex input would have delivered for the GXM attribute format
static spv::Id pulled_element_to_scalar(spv::Builder &b, utils::SpirvUtilFunctions &utils, spv::Id raw, SceGxmAttributeFormat format, spv::Id scalar_type) {
    const spv::Id i32 = b.makeIntType(32);
    const spv::Id u32 = b.makeUintType(32);
    const spv::Id f32 = b.makeFloatType(32);

    int signed_bits = 0;
    switch (format) {
    case SCE_GXM_ATTRIBUTE_FORMAT_S8:
    case SCE_GXM_ATTRIBUTE_FORMAT_S8N:
        signed_bits = 8;
        break;
    case SCE_GXM_ATTRIBUTE_FORMAT_S16:
    case SCE_GXM_ATTRIBUTE_FORMAT_S16N:
        signed_bits = 16;
        break;
    default:
        break;
    }
    const auto sign_extended = [&]() {
        return b.createOp(spv::OpBitFieldSExtract, i32, { b.createUnaryOp(spv::OpBitcast, i32, raw), b.makeIntConstant(0), b.makeIntConstant(signed_bits) });
    };

    if (b.isFloatType(scalar_type)) {
        switch (format) {
        case SCE_GXM_ATTRIBUTE_FORMAT_U8:
        case SCE_GXM_ATTRIBUTE_FORMAT_U16:
            return b.createUnaryOp(spv::OpConvertUToF, f32, raw);
        case SCE_GXM_ATTRIBUTE_FORMAT_S8:
        case SCE_GXM_ATTRIBUTE_FORMAT_S16:
            return b.createUnaryOp(spv::OpConvertSToF, f32, sign_extended());
        case SCE_GXM_ATTRIBUTE_FORMAT_U8N:
            return b.createBinOp(spv::OpFDiv, f32, b.createUnaryOp(spv::OpConvertUToF, f32, raw), b.makeFloatConstant(255.0f));
        case SCE_GXM_ATTRIBUTE_FORMAT_U16N:
            return b.createBinOp(spv::OpFDiv, f32, b.createUnaryOp(spv::OpConvertUToF, f32, raw), b.makeFloatConstant(65535.0f));
        case SCE_GXM_ATTRIBUTE_FORMAT_S8N:
        case SCE_GXM_ATTRIBUTE_FORMAT_S16N: {
            // the most negative value maps to -1 like the one above it (Vulkan snorm)
            const float scale = signed_bits == 8 ? 127.0f : 32767.0f;
            const spv::Id value = b.createBinOp(spv::OpFDiv, f32, b.createUnaryOp(spv::OpConvertSToF, f32, sign_extended()), b.makeFloatConstant(scale));
            return b.createBuiltinCall(f32, utils.std_builtins, GLSLstd450FMax, { value, b.makeFloatConstant(-1.0f) });
        }
        case SCE_GXM_ATTRIBUTE_FORMAT_F16:
            return half_bits_to_float(b, raw);
        case SCE_GXM_ATTRIBUTE_FORMAT_F32:
        case SCE_GXM_ATTRIBUTE_FORMAT_UNTYPED:
        default:
            return b.createUnaryOp(spv::OpBitcast, f32, raw);
        }
    }

    // integer input: the value as is, extended by its sign where the format has one
    const bool signed_input = b.isIntType(scalar_type) && !b.isUintType(scalar_type);
    if (signed_bits != 0)
        return signed_input ? sign_extended() : b.createUnaryOp(spv::OpBitcast, u32, sign_extended());
    return signed_input ? b.createUnaryOp(spv::OpBitcast, i32, raw) : raw;
}

// Fills the private variable of a pulled attribute (declared with the type the vertex input would have had) from guest memory
static void emit_pulled_attribute(spv::Builder &b, SpirvShaderParameters &parameters, utils::SpirvUtilFunctions &utils, TranslationState &translation_state, const VarToReg &var_to_reg) {
    const VarToReg::Pull &pull = var_to_reg.pull;
    const spv::Id u32 = b.makeUintType(32);

    spv::Id &index_input = pull.instanced ? translation_state.instance_index_id : translation_state.vertex_index_id;
    if (index_input == spv::NoResult) {
        index_input = b.createVariable(spv::NoPrecision, spv::StorageClassInput, u32, pull.instanced ? "pull_instance_index" : "pull_vertex_index");
        // InstanceIndex starts at the first instance of the draw, like the instance rate vertex input does
        b.addDecoration(index_input, spv::DecorationBuiltIn, pull.instanced ? spv::BuiltInInstanceIndex : spv::BuiltInVertexIndex);
        translation_state.interfaces.push_back(index_input);
    }
    spv::Id index = b.createLoad(index_input, spv::NoPrecision);
    if (!b.isUintType(b.getTypeId(index)))
        index = b.createUnaryOp(spv::OpBitcast, u32, index);

    utils::VertexPullRequest request;
    request.stream_slot = pull.stream;
    request.offset = pull.offset;
    request.stride = pull.stride;
    request.element_index = index;
    request.element_count = pull.element_count;
    request.element_size = pull.element_size;
    const std::vector<spv::Id> raw_elements = utils::pull_vertex_elements(b, parameters, utils, request);

    // the type of the variable: a scalar, a vector, or an array of vectors (a matrix of a register format attribute)
    const spv::Id var_type = b.getContainedTypeId(b.getTypeId(var_to_reg.var));
    spv::Id scalar_type = var_type;
    while (b.isArrayType(scalar_type) || b.isVectorType(scalar_type))
        scalar_type = b.getContainedTypeId(scalar_type);

    std::vector<spv::Id> values;
    values.reserve(raw_elements.size());
    for (const spv::Id raw : raw_elements)
        values.push_back(pull.regformat ? raw : pulled_element_to_scalar(b, utils, raw, pull.format, scalar_type));
    if (pull.regformat && b.isIntType(scalar_type) && !b.isUintType(scalar_type)) {
        for (spv::Id &value : values)
            value = b.createUnaryOp(spv::OpBitcast, b.makeIntType(32), value);
    }

    // the components the attribute does not have are 0, and 1 for the fourth of a vector (the vertex input default)
    const auto missing = [&](bool alpha) {
        if (b.isFloatType(scalar_type))
            return b.makeFloatConstant(alpha ? 1.0f : 0.0f);
        if (b.isUintType(scalar_type))
            return b.makeUintConstant(alpha ? 1 : 0);
        return b.makeIntConstant(alpha ? 1 : 0);
    };
    size_t next = 0;
    const std::function<spv::Id(spv::Id, bool)> build = [&](spv::Id type, bool in_array) -> spv::Id {
        if (b.isArrayType(type)) {
            std::vector<spv::Id> parts;
            const spv::Id element_type = b.getContainedTypeId(type);
            for (int i = 0; i < b.getNumTypeConstituents(type); i++)
                parts.push_back(build(element_type, true));
            return b.createCompositeConstruct(type, parts);
        }
        const int count = b.isVectorType(type) ? b.getNumTypeComponents(type) : 1;
        std::vector<spv::Id> components;
        for (int i = 0; i < count; i++) {
            const size_t at = next++;
            components.push_back(at < values.size() ? values[at] : missing(i == 3 && !in_array));
        }
        return count == 1 ? components[0] : b.createCompositeConstruct(type, components);
    };
    b.createStore(build(var_type, false), var_to_reg.var);
}

static spv::Id create_input_variable(spv::Builder &b, SpirvShaderParameters &parameters, utils::SpirvUtilFunctions &utils, const FeatureState &features, const TranslationState &translation_state, const char *name, const RegisterBank bank, const std::uint32_t offset, spv::Id type, const std::uint32_t size, spv::Id force_id = spv::NoResult, DataType dtype = DataType::F32, bool convert_to_float = false) {
    uint32_t total_var_comp = size;
    spv::Id var = !force_id ? (b.createVariable(spv::NoPrecision, reg_type_to_spv_storage_class(bank), type, name)) : force_id;
    Operand dest;
    dest.bank = bank;
    dest.num = offset;
    dest.type = dtype;

    Imm4 dest_mask = 0b1111;

    auto get_dest_mask = [&]() {
        switch (total_var_comp) {
        case 1:
            dest_mask = 0b1;
            break;

        case 2:
            dest_mask = 0b11;
            break;

        case 3:
            dest_mask = 0b111;
            break;

        default:
            break;
        }
    };

    bool is_4th_component_1 = false;

    if (total_var_comp != 1 && b.isArrayType(b.getContainedTypeId(b.getTypeId(var)))) {
        spv::Id arr_type = b.getContainedTypeId(b.getTypeId(var));
        spv::Id comp_type = b.getContainedTypeId(arr_type);
        total_var_comp = b.getNumTypeComponents(comp_type);

        // Reget the mask
        get_dest_mask();

        for (auto i = 0; i < b.getNumTypeComponents(arr_type); i++) {
            spv::Id elm = b.createOp(spv::OpAccessChain, b.makePointer(spv::StorageClassInput, comp_type),
                { var, b.makeIntConstant(i) });
            utils::store(b, parameters, utils, features, dest, b.createLoad(elm, spv::NoPrecision), dest_mask, 0 + i * 4);
        }
    } else {
        get_dest_mask();

        if (!b.isConstant(var)) {
            if (b.isPointer(var))
                var = b.createLoad(var, spv::NoPrecision);
            var = utils::finalize(b, var, var, SWIZZLE_CHANNEL_4_DEFAULT, b.makeIntConstant(0), dest_mask);

            if (!features.support_rgb_attributes && !translation_state.is_fragment && dest_mask == 0b1111) {
                // if the vertex input was rgb, the alpha component must be set to 1,
                // however it will be set to whatever is in memory after the blue component
                for (const auto &attribute : *translation_state.hints->attributes) {
                    if (attribute.regIndex == offset) {
                        is_4th_component_1 = (attribute.componentCount == 3);
                        break;
                    }
                }
            }
        }

        if (is_integer_data_type(dest.type)) {
            if (b.isFloatType(utils::unwrap_type(b, b.getTypeId(var)))) {
                var = utils::convert_to_int(b, utils, var, dest.type, true);
            } else if (convert_to_float) {
                var = utils::convert_to_float(b, utils, var, dest.type, false);
                dest.type = (dest.type == DataType::INT32 || dest.type == DataType::UINT32) ? DataType::F32 : DataType::F16;
            }
        }

        if (is_4th_component_1) {
            // set the 4th component to 1, because it's what the shader is expecting it to be
            const spv::Id comp_type = utils::unwrap_type(b, b.getTypeId(var));
            const spv::Id one = utils::make_uniform_vector_from_type(b, comp_type, 1);
            var = b.createVectorInsertDynamic(var, b.getTypeId(var), one, b.makeUintConstant(3));
        }

        utils::store(b, parameters, utils, features, dest, var, dest_mask, 0);
    }

    return var;
}

static spv::Id create_builtin_sampler(spv::Builder &b, const FeatureState &features, TranslationState &translation_state, const std::string &name) {
    spv::Id sampled_type = b.makeFloatType(32);

    // 2 = storage image
    int sampled = 2;

    spv::ImageFormat format = translation_state.image_storage_format;
    if (name == "f_mask")
        // f_mask is always rgba8
        format = spv::ImageFormat::ImageFormatRgba8;

    // Only a fixed set of storage image formats is available without StorageImageExtendedFormats,
    // and translate_color_format can return three that are not in it. glslang does not add the
    // capability for us, so declaring the format without it produces a module that strict drivers refuse
    switch (format) {
    case spv::ImageFormat::ImageFormatRg32f:
    case spv::ImageFormat::ImageFormatRgb10A2:
    case spv::ImageFormat::ImageFormatR11fG11fB10f:
        b.addCapability(spv::CapabilityStorageImageExtendedFormats);
        break;
    default:
        break;
    }

    spv::Id image_type = b.makeImageType(sampled_type, spv::Dim2D, false, false, false, sampled, format);
    spv::Id sampler = b.createVariable(spv::NoPrecision, spv::StorageClassUniformConstant, image_type, name.c_str());

    return sampler;
}

static spv::Id create_builtin_sampler_for_raw(spv::Builder &b, const FeatureState &features, TranslationState &translation_state, const std::string &name) {
    spv::Id ui32 = b.makeUintType(32);
    int sampled = 2;
    spv::ImageFormat img_format = spv::ImageFormatRgba16ui;

    spv::Id image_type = b.makeImageType(ui32, spv::Dim2D, false, false, false, sampled, img_format);
    spv::Id sampler = b.createVariable(spv::NoPrecision, spv::StorageClassUniformConstant, image_type, name.c_str());

    return sampler;
}

// exact piecewise sRGB encode of a vec3: storage-image writes bypass the automatic
// conversion, and the display/sampler side decodes with the exact curve — a pow(1/2.2)
// approximation visibly lifts the darks (at 0.01 linear the error is about +35%)
static spv::Id srgb_encode_rgb(spv::Builder &b, utils::SpirvUtilFunctions &utils, spv::Id rgb) {
    const spv::Id f32 = b.makeFloatType(32);
    const spv::Id v3 = b.makeVectorType(f32, 3);
    const spv::Id bv3 = b.makeVectorType(b.makeBoolType(), 3);

    const spv::Id lo = b.createBinOp(spv::OpVectorTimesScalar, v3, rgb, b.makeFloatConstant(12.92f));
    spv::Id hi = b.createBuiltinCall(v3, utils.std_builtins, GLSLstd450Pow, { rgb, utils::make_uniform_vector_from_type(b, v3, 1.0f / 2.4f) });
    hi = b.createBinOp(spv::OpVectorTimesScalar, v3, hi, b.makeFloatConstant(1.055f));
    hi = b.createBinOp(spv::OpFSub, v3, hi, utils::make_uniform_vector_from_type(b, v3, 0.055f));
    const spv::Id cond = b.createBinOp(spv::OpFOrdLessThanEqual, bv3, rgb, utils::make_uniform_vector_from_type(b, v3, 0.0031308f));
    return b.createTriOp(spv::OpSelect, v3, cond, lo, hi);
}

// exact piecewise sRGB decode of a vec3 (inverse of the above, for storage-image reads)
static spv::Id srgb_decode_rgb(spv::Builder &b, utils::SpirvUtilFunctions &utils, spv::Id rgb) {
    const spv::Id f32 = b.makeFloatType(32);
    const spv::Id v3 = b.makeVectorType(f32, 3);
    const spv::Id bv3 = b.makeVectorType(b.makeBoolType(), 3);

    const spv::Id lo = b.createBinOp(spv::OpVectorTimesScalar, v3, rgb, b.makeFloatConstant(1.0f / 12.92f));
    spv::Id hi = b.createBinOp(spv::OpFAdd, v3, rgb, utils::make_uniform_vector_from_type(b, v3, 0.055f));
    hi = b.createBinOp(spv::OpVectorTimesScalar, v3, hi, b.makeFloatConstant(1.0f / 1.055f));
    hi = b.createBuiltinCall(v3, utils.std_builtins, GLSLstd450Pow, { hi, utils::make_uniform_vector_from_type(b, v3, 2.4f) });
    const spv::Id cond = b.createBinOp(spv::OpFOrdLessThanEqual, bv3, rgb, utils::make_uniform_vector_from_type(b, v3, 0.04045f));
    return b.createTriOp(spv::OpSelect, v3, cond, lo, hi);
}

static spv::Id create_fragment_iterator(spv::Builder &b, TranslationState &translation_state,
    spv::Decoration precision, spv::Id type, const char *name, uint32_t location) {
    const uint32_t output_mask = translation_state.hints->vertex_output_mask;
    if (translation_state.is_vulkan && location < 32 && !(output_mask & (1u << location))) {
        // The existing runtime iterator guard supplies (0,0,0,1) when GXM has
        // no corresponding output. A Vulkan input declaration is still invalid
        // in that case: strict drivers reject the entire graphics pipeline.
        // Private initialized storage also works for non-dependent queries.
        const spv::Id zero = b.makeFloatConstant(0.0f);
        const spv::Id fallback = b.makeCompositeConstant(type, { zero, zero, zero, b.makeFloatConstant(1.0f) });
        return b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, type, name, fallback);
    }
    const spv::Id variable = b.createVariable(precision, spv::StorageClassInput, type, name);
    b.addDecoration(variable, spv::DecorationLocation, location);
    translation_state.interfaces.push_back(variable);
    return variable;
}

static void create_fragment_inputs(spv::Builder &b, SpirvShaderParameters &parameters, utils::SpirvUtilFunctions &utils, const FeatureState &features, TranslationState &translation_state, NonDependentTextureQueryCallInfos &tex_query_infos, SamplerMap &samplers,
    const SceGxmProgram &program) {
    static const std::unordered_map<std::uint32_t, std::pair<std::string, std::uint32_t>> name_map = {
        { 0xD000, { "v_Position", 0 } },
        { 0xC000, { "v_Fog", 3 } },
        { 0xA000, { "v_Color0", 1 } },
        { 0xB000, { "v_Color1", 2 } },
        { 0x0, { "v_TexCoord0", 4 } },
        { 0x1000, { "v_TexCoord1", 5 } },
        { 0x2000, { "v_TexCoord2", 6 } },
        { 0x3000, { "v_TexCoord3", 7 } },
        { 0x4000, { "v_TexCoord4", 8 } },
        { 0x5000, { "v_TexCoord5", 9 } },
        { 0x6000, { "v_TexCoord6", 10 } },
        { 0x7000, { "v_TexCoord7", 11 } },
        { 0x8000, { "v_TexCoord8", 12 } },
        { 0x9000, { "v_TexCoord9", 13 } },
    };

    // Both vertex output and this struct should stay in a larger varying struct
    auto vertex_varyings_ptr = program.vertex_varyings();

    auto descriptor = vertex_varyings_ptr->frag_attribute_descriptor();

    std::uint32_t pa_offset = 0;
    std::uint32_t anon_tex_count = 0;

    const SceGxmProgramParameter *const gxp_parameters = program.program_parameters();

    // Store the coords
    std::array<shader::usse::Coord, 11> coords;

    spv::Id f32 = b.makeFloatType(32);
    spv::Id v4 = b.makeVectorType(f32, 4);

    spv::Id current_coord = b.createVariable(spv::NoPrecision, spv::StorageClassInput, v4, "gl_FragCoord");
    b.addDecoration(current_coord, spv::DecorationBuiltIn, spv::BuiltInFragCoord);

    translation_state.interfaces.push_back(current_coord);
    translation_state.frag_coord_id = current_coord;

    spv::Id front_facing_var = b.createVariable(spv::NoPrecision, spv::StorageClassInput, b.makeBoolType(), "gl_FrontFacing");
    b.addDecoration(front_facing_var, spv::DecorationBuiltIn, spv::BuiltInFrontFacing);
    translation_state.interfaces.push_back(front_facing_var);
    translation_state.front_facing_id = front_facing_var;

    // It may actually be total fragments input
    for (size_t i = 0; i < vertex_varyings_ptr->varyings_count; i++, descriptor++) {
        // 4 bit flag indicates a PA!
        if ((descriptor->attribute_info & 0x4000F000) != 0xF000) {
            std::uint32_t input_id = (descriptor->attribute_info & 0x4000F000);

            std::string pa_name;
            std::uint32_t pa_loc = 0;

            if (input_id & 0x40000000) {
                pa_name = "v_SpriteCoord";
            } else {
                pa_name = name_map.at(input_id).first;
                pa_loc = name_map.at(input_id).second;
            }

            std::string_view pa_type = "uchar";
            DataType pa_dtype = DataType::UINT8;

            uint32_t input_type = (descriptor->attribute_info & 0x30100000);

            if (input_type == 0x20000000) {
                pa_type = "half";
                pa_dtype = DataType::F16;
            } else if (input_type == 0x10000000) {
                pa_type = "fixed";
                // TODO: Supply data type
            } else if (input_type == 0x100000) {
                if (input_id == 0xA000 || input_id == 0xB000) {
                    pa_type = "float";
                    pa_dtype = DataType::F32;
                }
            } else if (input_id != 0xA000 && input_id != 0xB000) {
                pa_type = "float";
                pa_dtype = DataType::F32;
            }

            // Create PA Iterator SPIR-V variable
            const auto num_comp = ((descriptor->attribute_info >> 22) & 3) + 1;

            // Force this to 4. TODO: Don't
            // Reason is for compatibility between vertex and fragment. This is like an anti-crash when linking.
            // Fragment will only copy what it needed.
            const auto pa_iter_type = b.makeVectorType(b.makeFloatType(32), 4);
            const auto pa_iter_size = num_comp;
            spv::Id pa_iter_var = spv::NoResult;

            // TODO how about centroid?
            if (input_id == 0xD000) {
                pa_iter_var = b.createLoad(translation_state.frag_coord_id, spv::NoPrecision);

                // divide by the resolution multiplier
                spv::Id res_multiplier = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_res_multiplier) });
                res_multiplier = b.createLoad(res_multiplier, spv::NoPrecision);
                // don't change the z and w coords
                spv::Id one = b.makeFloatConstant(1.0f);
                res_multiplier = b.createCompositeConstruct(v4, { res_multiplier, res_multiplier, one, one });

                pa_iter_var = b.createBinOp(spv::OpFDiv, v4, pa_iter_var, res_multiplier);
            } else {
                // Texture coordinate iterators: provisional rule (needs on-device A/B, see docs/image-quality-review.md).
                // A mediump UV varying is quantised to 10 mantissa bits on GPUs that honour RelaxedPrecision, which
                // makes large textures swim/shimmer in motion; keep them full precision regardless of the declared type.
                const bool is_texcoord_iterator = input_id <= 0x9000;
                spv::Decoration precision = (get_data_type_size(pa_dtype) < 4 && !is_texcoord_iterator) ? spv::DecorationRelaxedPrecision : spv::NoPrecision;
                pa_iter_var = create_fragment_iterator(b, translation_state, precision, pa_iter_type, pa_name.c_str(), pa_loc);
            }

            translation_state.var_to_regs.push_back(
                { pa_iter_var,
                    true,
                    pa_offset,
                    pa_iter_size,
                    pa_dtype,
                    false,
                    // 0xD000 (frag coord) is a computed value, not an iterator fed by the vertex
                    (input_id == 0xD000) ? -1 : static_cast<int32_t>(pa_loc) });
            LOG_DEBUG("Iterator: pa{} = ({}{}) {}", pa_offset, pa_type, num_comp, pa_name);

            bool do_coord = false;

            if (input_id <= 0x9000) {
                input_id /= 0x1000;
                do_coord = true;
            } else if (input_id == 0xD000) {
                // Not sure, comment out for now
                // input_id = 10;
                // do_coord = true;
            }

            if (do_coord) {
                coords[input_id].first = pa_iter_var;
                coords[input_id].second = static_cast<int>(DataType::F32);
            }

            pa_offset += ((descriptor->size >> 4) & 3) + 1;
        }

        uint32_t tex_coord_index = (descriptor->attribute_info & 0x40F);

        // Process texture query variable (iterator), stored on a PA (primary attribute) register
        if (tex_coord_index != 0xF) {
            if (tex_coord_index == 0x400) {
                // Texcoord variable
                tex_coord_index = 10;
            }

            std::string tex_name = "";
            std::string_view sampling_type = "2D";
            spv::Dim dim_type = spv::Dim2D;
            const uint32_t sampler_resource_index = descriptor->resource_index;

            bool anonymous = false;

            for (std::uint32_t p = 0; p < program.parameter_count; p++) {
                const SceGxmProgramParameter &parameter = gxp_parameters[p];

                if (parameter.resource_index == sampler_resource_index && parameter.category == SCE_GXM_PARAMETER_CATEGORY_SAMPLER) {
                    tex_name = gxp::parameter_name(parameter);

                    if (parameter.is_sampler_cube()) {
                        dim_type = spv::DimCube;
                        sampling_type = "CUBE";
                    }

                    break;
                }
            }

            if (tex_name.empty()) {
                // log only once
                LOG_INFO_ONCE("Sample symbol stripped, using anonymous name");

                anonymous = true;
                tex_name = fmt::format("anonymousTexture{}", anon_tex_count++);
            }

            const auto component_type = (descriptor->component_info >> 4) & 3;
            const auto swizzle_texcoord = (descriptor->attribute_info & 0x300);

            std::string_view component_type_str = "????";
            DataType store_type = DataType::F16;
            switch (component_type) {
            // 0 should be integral
            case 0: {
                component_type_str = "intX";
                store_type = DataType::UNK;
                break;
            }
            case 1: {
                // Maybe char?
                LOG_WARN("Unsupported texture component: {}", component_type);
                break;
            }
            case 2: {
                component_type_str = "half";
                store_type = DataType::F16;
                break;
            }
            case 3: {
                component_type_str = "float";
                store_type = DataType::F32;
                break;
            }
            default: {
                LOG_WARN("Unsupported texture component: {}", component_type);
                break;
            }
            }

            std::string_view swizzle_str = ".xy";
            std::string_view projecting;

            if (swizzle_texcoord != 0x100) {
                projecting = "proj";
            }

            int prod_pos = -1;

            if (swizzle_texcoord == 0x300) {
                swizzle_str = ".xyz";
                prod_pos = 2;
            } else if (swizzle_texcoord == 0x200) {
                swizzle_str = ".xyw";

                // Not really sure
                prod_pos = 3;
            }

            // Cube has no projection. 3 components are just for normal sampling
            if (dim_type == spv::DimCube) {
                prod_pos = -1;
            }

            std::string_view centroid_str;

            if ((descriptor->attribute_info & 0x10) == 0x10) {
                centroid_str = "_CENTROID";
            }

            uint32_t num_component = 4;

            if ((descriptor->component_info & 0x40) != 0x40) {
                num_component = 4;
            } /* else number of components = texture pixel component count. Too bad its not yet supported */

            std::string texcoord_name = (tex_coord_index == 10) ? "POINTCOORD" : ("TEXCOORD" + std::to_string(tex_coord_index));
            LOG_TRACE("pa{} = tex{}{}<{}{}>({}, {}{}{})", pa_offset, sampling_type, projecting,
                component_type_str, num_component, tex_name, texcoord_name, centroid_str, swizzle_str);

            std::string tex_query_var_name = "tex_query";
            tex_query_var_name += std::to_string(tex_coord_index);

            NonDependentTextureQueryCallInfo tex_query_info;
            tex_query_info.store_type = static_cast<int>(store_type);
            tex_query_info.dim = (dim_type == spv::Dim2D) ? 2 : 3;

            const SceGxmTextureFormat texture_format = translation_state.is_fragment ? translation_state.hints->fragment_textures[sampler_resource_index] : translation_state.hints->vertex_textures[sampler_resource_index];
            tex_query_info.component_type = get_texture_component_type(texture_format);
            tex_query_info.component_count = get_texture_component_count(texture_format);

            // Size of this extra pa occupied
            // Force this to be PRIVATE
            const auto size = ((descriptor->size >> 6) & 3) + 1;

            constexpr bool derive_query_component_count_from_program = true;
            const DataType hint_type = tex_query_info.component_type;
            const uint8_t hint_count = tex_query_info.component_count;
            const bool program_pins_component_count = ((descriptor->component_info & 0x40) != 0x40);

            const DataType effective_store_type = (store_type == DataType::UNK) ? hint_type : store_type;
            uint32_t components_per_register = 0;
            switch (effective_store_type) {
            case DataType::F32:
            case DataType::UINT32:
            case DataType::INT32:
                components_per_register = 1;
                break;
            case DataType::F16:
            case DataType::UINT16:
            case DataType::INT16:
                components_per_register = 2;
                break;
            case DataType::UINT8:
            case DataType::INT8:
            case DataType::C10:
                components_per_register = 4;
                break;
            default:
                break;
            }

            if (derive_query_component_count_from_program && components_per_register != 0) {
                const uint32_t from_regs = static_cast<uint32_t>(size) * components_per_register;
                uint8_t derived_count = 0;
                if (program_pins_component_count && num_component > 0) {
                    derived_count = static_cast<uint8_t>(std::min(from_regs, num_component));
                } else if (hint_count > from_regs) {
                    derived_count = static_cast<uint8_t>(from_regs);
                }
                if (derived_count != 0)
                    tex_query_info.store_component_count = derived_count;
            }

            tex_query_info.dest_offset = pa_offset;

            tex_query_info.coord_index = tex_coord_index;
            tex_query_info.prod_pos = prod_pos;
            tex_query_info.sampler_index = sampler_resource_index;

            if (anonymous && !samplers.contains(sampler_resource_index)) {
                // Probably not gonna be used in future, just for non-dependent queries
                tex_query_info.sampler = create_param_sampler(b, (program.is_vertex() ? "vertTex_" : "fragTex_") + tex_name, dim_type);

                b.addDecoration(tex_query_info.sampler, spv::DecorationBinding, sampler_resource_index);
                if (translation_state.is_vulkan)
                    b.addDecoration(tex_query_info.sampler, spv::DecorationDescriptorSet, program.is_vertex() ? 2 : 3);
                samplers[sampler_resource_index] = { tex_query_info.sampler, sampler_resource_index, tex_query_info.component_type, tex_query_info.component_count, (dim_type == spv::DimCube) };
            } else {
                tex_query_info.sampler = samplers[sampler_resource_index].id;
            }

            if (store_type == DataType::F16)
                b.setPrecision(tex_query_info.sampler, spv::DecorationRelaxedPrecision);
            tex_query_infos.push_back(tex_query_info);

            pa_offset += size;
        }
    }

    static constexpr std::uint32_t TEXCOORD_BASE_LOCATION = 4;

    for (auto &query_info : tex_query_infos) {
        if (coords[query_info.coord_index].first == spv::NoResult) {
            // Create an 'in' variable
            // TODO: this really right?
            std::string coord_name = "v_TexCoord";

            if (query_info.coord_index == 10) {
                coord_name = "gl_PointCoord";
            } else {
                coord_name += std::to_string(query_info.coord_index);
            }

            if (query_info.coord_index == 10) {
                const spv::Id point_coord_in = b.createVariable(spv::NoPrecision, spv::StorageClassInput,
                    b.makeVectorType(b.makeFloatType(32), 2), coord_name.c_str());
                b.addDecoration(point_coord_in, spv::DecorationBuiltIn, spv::BuiltInPointCoord);
                translation_state.interfaces.push_back(point_coord_in);
                translation_state.point_coord_input_id = point_coord_in;
                // the textures read the flipped copy, written by frag_init
                coords[query_info.coord_index].first = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate,
                    b.makeVectorType(b.makeFloatType(32), 2), "v_PointCoord");
                translation_state.point_coord_private_id = coords[query_info.coord_index].first;
            } else {
                coords[query_info.coord_index].first = create_fragment_iterator(b, translation_state, spv::NoPrecision,
                    b.makeVectorType(b.makeFloatType(32), 4), coord_name.c_str(), TEXCOORD_BASE_LOCATION + query_info.coord_index);
            }

            coords[query_info.coord_index].second = static_cast<int>(DataType::F32);
        }

        query_info.coord = coords[query_info.coord_index];
    }

    if (features.use_mask_bit) {
        const spv::Id mask = create_builtin_sampler(b, features, translation_state, "f_mask");
        translation_state.mask_id = mask;

        if (translation_state.is_vulkan) {
            b.addDecoration(mask, spv::DecorationBinding, 1);
            b.addDecoration(mask, spv::DecorationDescriptorSet, 1);
        } else {
            b.addDecoration(mask, spv::DecorationBinding, MASK_TEXTURE_SLOT_IMAGE);
        }
    }

    if (program.is_frag_color_used()) {
        // There might be a chance that this shader also reads from OUTPUT bank. We will load last state frag data
        spv::Id source = spv::NoResult;

        Operand target_to_store;

        target_to_store.bank = RegisterBank::OUTPUT;
        target_to_store.num = 0;
        target_to_store.type = std::get<0>(shader::get_parameter_type_store_and_name(program.get_fragment_output_type()));

        // see frag_finalize for the following cases
        if (target_to_store.type == DataType::INT32 || target_to_store.type == DataType::UINT32)
            target_to_store.type = DataType::F32;

        if (gxm::get_base_format(translation_state.hints->color_format) == SCE_GXM_COLOR_BASE_FORMAT_F32F32 && vertex_varyings_ptr->output_comp_count > 2) {
            if (target_to_store.type == DataType::F16)
                target_to_store.type = DataType::F32;
        }

        // a native-colour program that handles the packed pixel itself finds it in o0 in its register layout, see
        // fragment_color_layout and fragment_input_is_surface_word (B046/B168); a half program gets the unpacked halves
        target_to_store.type = apply_fragment_color_layout(target_to_store.type, fragment_color_layout(fragment_input_is_surface_word(program), translation_state.hints->color_format));

        spv::Decoration precision = (get_data_type_size(target_to_store.type) < 4) ? spv::DecorationRelaxedPrecision : spv::NoPrecision;
        if (target_to_store.type == DataType::INT16 || target_to_store.type == DataType::UINT16)
            // a F16 cannot hold a INT16 or UINT16
            precision = spv::NoPrecision;

        auto store_source_result = [&](const bool direct_store = false) {
            if (source != spv::NoResult) {
                if (is_u8_alpha_color_surface(translation_state))
                    source = alpha_surface_to_shader_color(b, source);

                if (!direct_store && !is_float_data_type(target_to_store.type)) {
                    source = utils::convert_to_int(b, utils, source, target_to_store.type, true);
                }

                utils::store(b, parameters, utils, features, target_to_store, source, 0b1111, 0);
            }
        };

        if (features.direct_fragcolor && (translation_state.is_vulkan || translation_state.is_target_glsl)) {
            // The GPU supports gl_LastFragData.
            // On Vulkan this is a subpass input, it is similar to gl_LastFragData (and should have the same speed on integrated GPUs)
            // This is not supported on OpenGL with SpirV
            // B140: a multisampled colour attachment is read per sample (SampleId turns the shader into a per-sample one)
            const bool ms_input = translation_state.is_vulkan && translation_state.hints->ms_color_input;
            spv::Id sample_id = spv::NoResult;
            if (ms_input) {
                b.addCapability(spv::CapabilitySampleRateShading);
                sample_id = b.createVariable(spv::NoPrecision, spv::StorageClassInput, b.makeIntType(32), "gl_SampleID");
                b.addDecoration(sample_id, spv::DecorationBuiltIn, spv::BuiltInSampleId);
                // VUID-StandaloneSpirv-Flat-04744: an integer fragment Input (built-ins included) must be Flat
                b.addDecoration(sample_id, spv::DecorationFlat);
                translation_state.interfaces.push_back(sample_id);
                sample_id = b.createLoad(sample_id, spv::NoPrecision);
            }
            const spv::Id image_type = b.makeImageType(f32, spv::DimSubpassData, false, false, ms_input, 2, spv::ImageFormatUnknown);
            const spv::Id last_frag_data = b.createVariable(precision, spv::StorageClassUniformConstant, image_type, "last_frag_data");
            b.addDecoration(last_frag_data, spv::DecorationInputAttachmentIndex, 0);
            if (translation_state.is_vulkan) {
                b.addDecoration(last_frag_data, spv::DecorationBinding, 0);
                b.addDecoration(last_frag_data, spv::DecorationDescriptorSet, 1);
            }

            // we must read from the image at coordinates (0,0) (offset from the current pixel) to get the last pixel value
            spv::Id coord_0 = b.makeIntConstant(0);
            const spv::Id ivec2 = b.makeVectorType(b.makeIntType(32), 2);
            coord_0 = b.makeCompositeConstant(ivec2, { coord_0, coord_0 });
            const auto read_subpass = [&](spv::Id result_type, spv::Id image_var) {
                if (!ms_input)
                    return b.createOp(spv::OpImageRead, result_type, { b.createLoad(image_var, spv::NoPrecision), coord_0 });
                const std::vector<spv::IdImmediate> operands = { { true, b.createLoad(image_var, spv::NoPrecision) }, { true, coord_0 },
                    { false, spv::ImageOperandsSampleMask }, { true, sample_id } };
                return b.createOp(spv::OpImageRead, result_type, operands);
            };
            if (translation_state.is_vulkan && translation_state.hints->raw_color_attachment_input) {
                const spv::Id raw_component_type = b.makeUintType(32);
                const spv::Id raw_image_type = b.makeImageType(raw_component_type, spv::DimSubpassData, false, false, ms_input, 2, spv::ImageFormatUnknown);
                const spv::Id last_frag_data_raw = b.createVariable(spv::NoPrecision, spv::StorageClassUniformConstant, raw_image_type, "last_frag_data_rawUI");
                b.addDecoration(last_frag_data_raw, spv::DecorationInputAttachmentIndex, 1);
                b.addDecoration(last_frag_data_raw, spv::DecorationBinding, 2);
                b.addDecoration(last_frag_data_raw, spv::DecorationDescriptorSet, 1);

                const spv::Id use_raw_ptr = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_use_raw_image) });
                const spv::Id read_float_input = b.createBinOp(spv::OpFOrdLessThan, b.makeBoolType(), b.createLoad(use_raw_ptr, spv::NoPrecision), b.makeFloatConstant(0.5f));
                spv::Builder::If raw_cond_builder(read_float_input, spv::SelectionControlMaskNone, b);

                source = read_subpass(v4, last_frag_data);
                b.setPrecision(source, precision);
                store_source_result();

                raw_cond_builder.makeBeginElse();
                source = read_subpass(b.makeVectorType(raw_component_type, 4), last_frag_data_raw);
                target_to_store.type = DataType::UINT16;
                store_source_result(true);
                raw_cond_builder.makeEndIf();

                source = spv::NoResult;
            } else {
                source = read_subpass(v4, last_frag_data);
                b.setPrecision(source, precision);
            }

            translation_state.last_frag_data_id = last_frag_data;
        } else if (features.support_shader_interlock || features.support_texture_barrier) {
            // Create a global sampler, which is our color attachment
            spv::Id color_attachment = create_builtin_sampler(b, features, translation_state, "f_colorAttachment");
            b.addDecoration(color_attachment, spv::DecorationCoherent);
            b.setPrecision(color_attachment, precision);
            spv::Id color_attachment_raw = spv::NoResult;

            if (translation_state.is_vulkan) {
                b.addDecoration(color_attachment, spv::DecorationBinding, 0);
                b.addDecoration(color_attachment, spv::DecorationDescriptorSet, 1);
            } else {
                b.addDecoration(color_attachment, spv::DecorationBinding, COLOR_ATTACHMENT_TEXTURE_SLOT_IMAGE);
            }
            translation_state.color_attachment_id = color_attachment;

            spv::Id i32 = b.makeIntegerType(32, true);
            current_coord = b.createUnaryOp(spv::OpConvertFToS, b.makeVectorType(i32, 4), b.createLoad(current_coord, spv::NoPrecision));
            current_coord = b.createOp(spv::OpVectorShuffle, b.makeVectorType(i32, 2), { { true, current_coord }, { true, current_coord }, { false, 0 }, { false, 1 } });

            if (features.preserve_f16_nan_as_u16) {
                spv::Id uiv4 = b.makeVectorType(b.makeUintType(32), 4);

                color_attachment_raw = create_builtin_sampler_for_raw(b, features, translation_state, "f_colorAttachment_rawUI");
                b.addDecoration(color_attachment_raw, spv::DecorationCoherent);
                if (translation_state.is_vulkan) {
                    b.addDecoration(color_attachment_raw, spv::DecorationBinding, 2);
                    b.addDecoration(color_attachment_raw, spv::DecorationDescriptorSet, 1);
                } else {
                    b.addDecoration(color_attachment_raw, spv::DecorationBinding, COLOR_ATTACHMENT_RAW_TEXTURE_SLOT_IMAGE);
                }
                translation_state.color_attachment_raw_id = color_attachment_raw;

                spv::Id load_normal_ptr = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_use_raw_image) });
                spv::Id load_normal_cond = b.createBinOp(spv::OpFOrdLessThan, b.makeBoolType(), b.createLoad(load_normal_ptr, spv::NoPrecision), b.makeFloatConstant(0.5f));
                spv::Builder::If cond_builder(load_normal_cond, spv::SelectionControlMaskNone, b);

                source = b.createOp(spv::OpImageRead, v4, { b.createLoad(color_attachment, spv::NoPrecision), current_coord });

                if (translation_state.is_vulkan) {
                    // storage-image reads bypass the automatic sRGB decoding: linearize
                    // manually when the surface is gamma-corrected, like the write side does
                    // (otherwise every programmable-blending cycle gamma-pumps towards white)
                    const spv::Id old_source = source;
                    spv::Builder::If srgb_cond_builder(parameters.is_srgb_constant, spv::SelectionControlMaskNone, b);

                    const spv::Id f32 = b.makeFloatType(32);
                    const spv::Id v3 = b.makeVectorType(f32, 3);
                    spv::Id rgb = b.createOp(spv::OpVectorShuffle, v3, { { true, source }, { true, source }, { false, 0 }, { false, 1 }, { false, 2 } });
                    rgb = srgb_decode_rgb(b, utils, rgb);
                    source = b.createOp(spv::OpVectorShuffle, v4, { { true, rgb }, { true, source }, { false, 0 }, { false, 1 }, { false, 2 }, { false, 6 } });
                    store_source_result();

                    srgb_cond_builder.makeBeginElse();
                    source = old_source;
                    store_source_result();
                    srgb_cond_builder.makeEndIf();
                } else {
                    store_source_result();
                }

                cond_builder.makeBeginElse();
                color_attachment = color_attachment_raw;
                source = b.createOp(spv::OpImageRead, uiv4, { b.createLoad(color_attachment, spv::NoPrecision), current_coord });
                target_to_store.type = DataType::UINT16;
                store_source_result(true);
                cond_builder.makeEndIf();

                // Generated here already, so empty it out to prevent further gen
                source = spv::NoResult;
            } else {
                source = b.createOp(spv::OpImageRead, v4, { b.createLoad(color_attachment, spv::NoPrecision), current_coord });
                b.setPrecision(source, precision);

                if (translation_state.is_vulkan) {
                    const spv::Id old_source = source;
                    // if (is_srgb)
                    spv::Builder::If cond_builder(parameters.is_srgb_constant, spv::SelectionControlMaskNone, b);

                    // perform the exact sRGB decoding (storage-image reads bypass the automatic one)
                    const spv::Id v3 = b.makeVectorType(f32, 3);
                    spv::Id rgb = b.createOp(spv::OpVectorShuffle, v3, { { true, source }, { true, source }, { false, 0 }, { false, 1 }, { false, 2 } });
                    rgb = srgb_decode_rgb(b, utils, rgb);
                    b.setPrecision(rgb, precision);
                    source = b.createOp(spv::OpVectorShuffle, v4, { { true, rgb }, { true, source }, { false, 0 }, { false, 1 }, { false, 2 }, { false, 6 } });

                    store_source_result();

                    // else (no shader gamma correction, nothing to do)
                    cond_builder.makeBeginElse();
                    source = old_source;
                    store_source_result();
                    cond_builder.makeEndIf();
                    source = 0;
                }
            }
        } else {
            // Try to initialize outs[0] to some nice value. In case the GPU has garbage data for our shader
            spv::Id v4 = b.makeVectorType(b.makeFloatType(32), 4);
            spv::Id rezero = b.makeFloatConstant(0.0f);
            source = b.makeCompositeConstant(v4, { rezero, rezero, rezero, rezero });
        }

        store_source_result();
    }

    parameters.frag_input_pa_regs = pa_offset;
}

// For uniform buffer resigned in registers
static void copy_uniform_block_to_register(spv::Builder &builder, spv::Id sa_bank, spv::Id block, spv::Id ite, const int start, const int count) {
    int start_in_vec4_granularity = start / 4;
    const int vec4_count = count / 4;

    utils::make_for_loop(builder, ite, builder.makeIntConstant(0), builder.makeIntConstant(vec4_count), [&]() {
        spv::Id to_copy = utils::create_access_chain(builder, spv::StorageClassStorageBuffer, block, { builder.createLoad(ite, spv::NoPrecision) });
        to_copy = builder.createLoad(to_copy, spv::NoPrecision);
        const spv::Id ite_loaded = builder.createLoad(ite, spv::NoPrecision);
        const spv::Id ite_type = builder.getTypeId(ite_loaded);
        spv::Id dest = utils::create_access_chain(builder, spv::StorageClassPrivate, sa_bank, { builder.createBinOp(spv::OpIAdd, ite_type, ite_loaded, builder.makeIntConstant(start_in_vec4_granularity)) });
        spv::Id dest_friend = spv::NoResult;

        if (start % 4 == 0) {
            builder.createStore(to_copy, dest);
        } else {
            dest_friend = utils::create_access_chain(builder, spv::StorageClassPrivate, sa_bank, { builder.createBinOp(spv::OpIAdd, ite_type, ite_loaded, builder.makeIntConstant(start_in_vec4_granularity + 1)) });

            std::vector<spv::IdImmediate> ops_copy_1 = { { true, builder.createLoad(dest, spv::NoPrecision) }, { true, to_copy } };
            std::vector<spv::IdImmediate> ops_copy_2 = { { true, builder.createLoad(dest_friend, spv::NoPrecision) }, { true, to_copy } };

            for (int i = 0; i < start % 4; i++) {
                ops_copy_1.push_back({ false, (unsigned)i });
                ops_copy_2.push_back({ false, (unsigned)(4 + (4 - start % 4) + i) });
            }

            for (int i = 0; i < (4 - start % 4); i++) {
                ops_copy_1.push_back({ false, (unsigned)(4 + i) });
                ops_copy_2.push_back({ false, (unsigned)((start % 4) + i) });
            }

            to_copy = builder.createOp(spv::OpVectorShuffle, builder.getTypeId(to_copy), ops_copy_1);
            spv::Id to_copy_2 = builder.createOp(spv::OpVectorShuffle, builder.getTypeId(to_copy), ops_copy_2);

            builder.createStore(to_copy, dest);
            builder.createStore(to_copy_2, dest_friend);
        }
    });

    for (int i = 0; i < count % 4; i++) {
        const spv::Id source = utils::create_access_chain(builder, spv::StorageClassStorageBuffer, block, { builder.makeIntConstant(vec4_count), builder.makeIntConstant(i) });
        const int reg = start + vec4_count * 4 + i;
        const spv::Id dest = utils::create_access_chain(builder, spv::StorageClassPrivate, sa_bank, { builder.makeIntConstant(reg / 4), builder.makeIntConstant(reg % 4) });
        builder.createStore(builder.createLoad(source, spv::NoPrecision), dest);
    }
}

static SpirvShaderParameters create_parameters(spv::Builder &b, const SceGxmProgram &program, utils::SpirvUtilFunctions &utils,
    const FeatureState &features, TranslationState &translation_state, SceGxmProgramType program_type, NonDependentTextureQueryCallInfos &texture_queries) {
    SpirvShaderParameters spv_params = {};
    spv_params.buffer_stores_supported = program_type == SceGxmProgramType::Vertex ? features.support_vertex_stores : features.support_fragment_stores;
    const SceGxmProgramParameter *const gxp_parameters = program.program_parameters();

    // Make array type. TODO: Make length configurable
    spv::Id f32_type = b.makeFloatType(32);
    spv::Id i32_type = b.makeIntType(32);
    spv::Id b_type = b.makeBoolType();

    spv::Id f32_v4_type = b.makeVectorType(f32_type, 4);
    spv::Id pa_arr_type = b.makeArrayType(f32_v4_type, b.makeIntConstant(REG_PA_COUNT / 4), 0);
    spv::Id sa_arr_type = b.makeArrayType(f32_v4_type, b.makeIntConstant(REG_SA_COUNT / 4), 0);
    spv::Id i_arr_type = b.makeArrayType(f32_v4_type, b.makeIntConstant(REG_I_COUNT / 4), 0);
    const int temp_reg_words = std::min(512, std::max<int>(REG_TEMP_COUNT, (static_cast<int>(program.temp_reg_count1) + 3) & ~3));
    spv::Id temp_arr_type = b.makeArrayType(f32_v4_type, b.makeIntConstant(temp_reg_words / 4), 0);
    spv::Id index_arr_type = b.makeArrayType(i32_type, b.makeIntConstant(REG_INDEX_COUNT / 4), 0);
    spv::Id pred_arr_type = b.makeArrayType(b_type, b.makeIntConstant(REG_PRED_COUNT / 4), 0);
    spv::Id o_arr_type = b.makeArrayType(f32_v4_type, b.makeIntConstant(REG_O_COUNT / 4), 0);

    // Create register banks
    spv_params.ins = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, pa_arr_type, "pa", b.makeNullConstant(pa_arr_type));
    spv_params.uniforms = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, sa_arr_type, "sa", b.makeNullConstant(sa_arr_type));
    spv_params.internals = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, i_arr_type, "internals", b.makeNullConstant(i_arr_type));
    spv_params.temps = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, temp_arr_type, "r", b.makeNullConstant(temp_arr_type));
    spv_params.predicates = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, pred_arr_type, "p", b.makeNullConstant(pred_arr_type));
    spv_params.indexes = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, index_arr_type, "idx", b.makeNullConstant(index_arr_type));
    spv_params.outs = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, o_arr_type, "outs", b.makeNullConstant(o_arr_type));

    SamplerMap samplers;

    spv::Id ite_copy = b.createVariable(spv::NoPrecision, spv::StorageClassFunction, i32_type, "i");

    using literal_pair = std::pair<std::uint32_t, spv::Id>;

    std::vector<literal_pair> literal_pairs;

    const auto program_input = shader::get_program_input(program);

    std::map<int, int> buffer_bases;
    std::map<int, std::uint32_t> buffer_sizes;

    auto convert_buffer_idx_to_host = [](int idx) {
        if (idx < SCE_GXM_MAX_UNIFORM_BUFFERS)
            return idx + SCE_GXM_UNIFORM_BUFFER_OFFSET;
        return SCE_GXM_DEFAULT_UNIFORM_BUFFER_CONTAINER_INDEX;
    };

    for (const auto &buffer : program_input.uniform_buffers) {
        if (buffer.index >= SCE_GXM_REAL_MAX_UNIFORM_BUFFER)
            continue;

        const auto buffer_size = (buffer.size + 3) / 4;
        buffer_sizes.emplace(convert_buffer_idx_to_host(buffer.index), buffer_size);
    }

    const uint16_t buffer_count = buffer_sizes.empty() ? 0 : (buffer_sizes.rbegin()->first + 1);

    int last_base = 0;
    int total_members = 0;

    if (!features.enable_memory_mapping && !buffer_sizes.empty()) {
        std::vector<spv::Id> buffer_container_member_types;
        const bool is_vert = (program_type == SceGxmProgramType::Vertex);

        for (auto &[buffer_index, buffer_size] : buffer_sizes) {
            SpirvUniformBufferInfo buffer_info;
            buffer_info.base = last_base;
            buffer_info.size = buffer_size * 16;
            buffer_info.index_in_container = total_members++;

            buffer_bases.emplace(buffer_index, last_base);
            spv_params.buffers.emplace(buffer_index, buffer_info);

            last_base += buffer_size * 16;

            spv::Id buffer_type_arr = b.makeArrayType(f32_v4_type, b.makeIntConstant(buffer_size), 16);
            b.addDecoration(buffer_type_arr, spv::DecorationArrayStride, 16);

            buffer_container_member_types.push_back(buffer_type_arr);
        }

        spv::Id buffer_container_type = b.makeStructType(buffer_container_member_types,
            is_vert ? "vertexDataType" : "fragmentDataType");

        b.addDecoration(buffer_container_type, spv::DecorationBlock);
        if (translation_state.is_target_glsl) {
            b.addDecoration(buffer_container_type, spv::DecorationGLSLShared);
        }

        spv_params.buffer_container = b.createVariable(spv::NoPrecision, spv::StorageClassStorageBuffer, buffer_container_type,
            is_vert ? "vertexData" : "fragmentData");

        b.addDecoration(spv_params.buffer_container, spv::DecorationRestrict);
        // NonWritable is added after the program is translated, and only when it contains no store into the container (set where the shader body is generated)
        const int ssbo_binding = (is_vert ? 0 : 1) + (translation_state.is_vulkan ? 2 : 0);
        b.addDecoration(spv_params.buffer_container, spv::DecorationBinding, ssbo_binding);
        if (translation_state.is_vulkan)
            b.addDecoration(spv_params.buffer_container, spv::DecorationDescriptorSet, 0);

        for (auto &[index, buffer] : spv_params.buffers) {
            const std::string member_name = fmt::format("buffer{}", index);
            b.addMemberDecoration(buffer_container_type, buffer.index_in_container, spv::DecorationOffset, buffer.base);
            b.addMemberName(buffer_container_type, buffer.index_in_container, member_name.c_str());
        }
    }

    const spv::Id f32 = b.makeFloatType(32);
    const spv::Id v4 = b.makeVectorType(f32, 4);
    const spv::Id u32 = b.makeUintType(32);
    const spv::Id uvec2 = b.makeVectorType(u32, 2);
    spv::Id buffer_addresses_type = 0;
    if (buffer_count > 0) {
        buffer_addresses_type = b.makeArrayType(uvec2, b.makeUintConstant(buffer_count), 0);
        // we are using the standard layout, so only an 8-bytes stride
        b.addDecoration(buffer_addresses_type, spv::DecorationArrayStride, 8);
    }
    spv::Id render_buf_type;
    int curr_field_id = 0;

    const uint16_t uniform_buffer_count = features.enable_memory_mapping ? buffer_count : 0;

    spv_params.buffer_count = uniform_buffer_count;

    if (program_type == SceGxmProgramType::Vertex) {
        // Create the default reg uniform buffer
        std::vector<spv::Id> uniform_composition = { v4, f32, f32, f32, f32, f32, f32, f32 };
        if (uniform_buffer_count > 0)
            uniform_composition.push_back(buffer_addresses_type);

        // vertex pulling: where the pulled streams are (the uniform buffer has one uvec4 for each stream slot)
        const uint32_t pulled_slots = pulled_stream_slot_count(translation_state, features);
        if (pulled_slots > 0) {
            const spv::Id stream_info_type = b.makeArrayType(b.makeVectorType(u32, 4), b.makeUintConstant(pulled_slots), 0);
            b.addDecoration(stream_info_type, spv::DecorationArrayStride, sizeof(VertexStreamInfo));
            uniform_composition.push_back(stream_info_type);
        }

        render_buf_type = b.makeStructType(uniform_composition, "GxmRenderVertBufferBlock");
        b.addDecoration(render_buf_type, spv::DecorationBlock);
        if (translation_state.is_target_glsl)
            b.addDecoration(render_buf_type, spv::DecorationGLSLShared);

#define ADD_VERT_UNIFORM_MEMBER(name)                                                                                                             \
    curr_field_id++;                                                                                                                              \
    b.addMemberDecoration(render_buf_type, VERT_UNIFORM_##name, spv::DecorationOffset, static_cast<int>(offsetof(RenderVertUniformBlock, name))); \
    b.addMemberName(render_buf_type, VERT_UNIFORM_##name, #name)

        ADD_VERT_UNIFORM_MEMBER(viewport_flip);
        ADD_VERT_UNIFORM_MEMBER(viewport_flag);
        ADD_VERT_UNIFORM_MEMBER(screen_width);
        ADD_VERT_UNIFORM_MEMBER(screen_height);
        ADD_VERT_UNIFORM_MEMBER(z_offset);
        ADD_VERT_UNIFORM_MEMBER(z_scale);
        ADD_VERT_UNIFORM_MEMBER(point_size);
        ADD_VERT_UNIFORM_MEMBER(w_clamp);

#undef ADD_VERT_UNIFORM_MEMBER
#define ADD_EXT_UNIFORM_MEMBER(name)                                                                                                                                                \
    spv_params.name##_id = curr_field_id;                                                                                                                                           \
    b.addMemberDecoration(render_buf_type, curr_field_id, spv::DecorationOffset, RenderVertUniformBlockExtended::get_##name##_offset(uniform_buffer_count)); \
    b.addMemberName(render_buf_type, curr_field_id++, #name)

        if (uniform_buffer_count > 0) {
            ADD_EXT_UNIFORM_MEMBER(buffer_addresses);
        }

#undef ADD_EXT_UNIFORM_MEMBER

        if (pulled_slots > 0) {
            spv_params.stream_info_id = curr_field_id;
            b.addMemberDecoration(render_buf_type, curr_field_id, spv::DecorationOffset, RenderVertUniformBlockExtended::get_stream_info_offset(uniform_buffer_count));
            b.addMemberName(render_buf_type, curr_field_id++, "stream_info");
        }

        translation_state.render_info_id = b.createVariable(spv::NoPrecision, spv::StorageClassUniform, render_buf_type, "renderVertInfo");

        b.addDecoration(translation_state.render_info_id, spv::DecorationBinding, translation_state.is_vulkan ? 0 : 2);
        if (translation_state.is_vulkan)
            b.addDecoration(translation_state.render_info_id, spv::DecorationDescriptorSet, 0);
    }

    if (program_type == SceGxmProgramType::Fragment) {
        std::vector<spv::Id> uniform_composition = { f32, f32, f32, f32, f32, f32, f32, f32, f32, f32, f32, f32, f32, f32 };
        if (uniform_buffer_count > 0)
            uniform_composition.push_back(buffer_addresses_type);

        render_buf_type = b.makeStructType(uniform_composition, "GxmRenderFragBufferBlock");

        b.addDecoration(render_buf_type, spv::DecorationBlock);
        if (translation_state.is_target_glsl)
            b.addDecoration(render_buf_type, spv::DecorationGLSLShared);

#define ADD_FRAG_UNIFORM_MEMBER(name)                                                                                                             \
    curr_field_id++;                                                                                                                              \
    b.addMemberDecoration(render_buf_type, FRAG_UNIFORM_##name, spv::DecorationOffset, static_cast<int>(offsetof(RenderFragUniformBlock, name))); \
    b.addMemberName(render_buf_type, FRAG_UNIFORM_##name, #name)

        ADD_FRAG_UNIFORM_MEMBER(back_disabled);
        ADD_FRAG_UNIFORM_MEMBER(front_disabled);
        ADD_FRAG_UNIFORM_MEMBER(writing_mask);
        ADD_FRAG_UNIFORM_MEMBER(use_raw_image);
        ADD_FRAG_UNIFORM_MEMBER(res_multiplier);
        ADD_FRAG_UNIFORM_MEMBER(cast_sampler_mask);
        ADD_FRAG_UNIFORM_MEMBER(cast_phase_mask);
        ADD_FRAG_UNIFORM_MEMBER(inv_frag_width);
        ADD_FRAG_UNIFORM_MEMBER(inv_frag_height);
        ADD_FRAG_UNIFORM_MEMBER(raw_cast_mask);
        ADD_FRAG_UNIFORM_MEMBER(iterator_written_mask);
        ADD_FRAG_UNIFORM_MEMBER(dither_enabled);
        ADD_FRAG_UNIFORM_MEMBER(point_flip_u);
        ADD_FRAG_UNIFORM_MEMBER(point_flip_v);

#undef ADD_FRAG_UNIFORM_MEMBER
        // the resolution multiplier does not require a high precision
        b.addMemberDecoration(render_buf_type, FRAG_UNIFORM_res_multiplier, spv::DecorationRelaxedPrecision);

#define ADD_EXT_UNIFORM_MEMBER(name)                                                                                                                                                \
    spv_params.name##_id = curr_field_id;                                                                                                                                           \
    b.addMemberDecoration(render_buf_type, curr_field_id, spv::DecorationOffset, RenderFragUniformBlockExtended::get_##name##_offset(uniform_buffer_count)); \
    b.addMemberName(render_buf_type, curr_field_id++, #name)

        if (uniform_buffer_count > 0) {
            ADD_EXT_UNIFORM_MEMBER(buffer_addresses);
        }

#undef ADD_EXT_UNIFORM_MEMBER

        translation_state.render_info_id = b.createVariable(spv::NoPrecision, spv::StorageClassUniform, render_buf_type, "renderFragInfo");

        b.addDecoration(translation_state.render_info_id, spv::DecorationBinding, translation_state.is_vulkan ? 1 : 3);
        if (translation_state.is_vulkan)
            b.addDecoration(translation_state.render_info_id, spv::DecorationDescriptorSet, 0);

        if (program.is_frag_color_used() && features.should_use_shader_interlock() && translation_state.is_vulkan) {
            // specialization constant for shader interlock:
            // layout (constant_id = GAMMA_CORRECTION_SPECIALIZATION_ID) const bool is_srgb = false;
            spv_params.is_srgb_constant = b.makeBoolConstant(false, true);
            b.addDecoration(spv_params.is_srgb_constant, spv::DecorationSpecId, (int)GAMMA_CORRECTION_SPECIALIZATION_ID);
            b.addName(spv_params.is_srgb_constant, "is_srgb");
        }
    }

    spv_params.render_info_id = translation_state.render_info_id;

    for (const auto &buffer : program_input.uniform_buffers) {
        if (buffer.index >= SCE_GXM_REAL_MAX_UNIFORM_BUFFER || buffer.reg_start_offset >= REG_SA_COUNT)
            continue;

        int host_idx = convert_buffer_idx_to_host(buffer.index);
        if (buffer.reg_block_size > 0) {
            const uint32_t copy_size = std::min(buffer.reg_block_size, REG_SA_COUNT - buffer.reg_start_offset);
            if (features.enable_memory_mapping) {
                Operand dest{
                    .num = static_cast<uint16_t>(buffer.reg_start_offset),
                    .bank = RegisterBank::SECATTR,
                    .type = DataType::F32,
                };
                usse::utils::buffer_address_access(b, spv_params, utils, features, dest, 0, b.makeIntConstant(0), sizeof(uint32_t), copy_size, host_idx);
            } else {
                const auto spv_buffer = utils::create_access_chain(b, spv::StorageClassStorageBuffer, spv_params.buffer_container,
                    { b.makeIntConstant(spv_params.buffers.at(host_idx).index_in_container) });
                copy_uniform_block_to_register(b, spv_params.uniforms, spv_buffer, ite_copy, buffer.reg_start_offset, copy_size);
            }
        }
    }

    const auto add_var_to_reg = [&](const Input &input, const std::string &name, std::uint16_t semantic, bool pa, bool regformat, std::int32_t location, std::uint32_t index) {
        spv::Id param_type = get_param_type(b, input);
        const int type_size = get_data_type_size(input.type);
        DataType input_type = input.type;

        if (!features.support_scaled_attribute_formats
            && (input_type == DataType::F32 || input_type == DataType::F16)) {
            // find the matching attribute
            SceGxmAttributeFormat format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
            for (const auto &attribute : *translation_state.hints->attributes) {
                if (attribute.regIndex == index) {
                    format = static_cast<SceGxmAttributeFormat>(attribute.format);
                }
            }

            // is it a scaled attribute (get the sign at the same time)
            bool is_signed = false;
            bool is_scaled;
            switch (format) {
            case SCE_GXM_ATTRIBUTE_FORMAT_S8:
            case SCE_GXM_ATTRIBUTE_FORMAT_S16:
                is_signed = true;
                [[fallthrough]];
            case SCE_GXM_ATTRIBUTE_FORMAT_U8:
            case SCE_GXM_ATTRIBUTE_FORMAT_U16:
                is_scaled = true;
                break;

            default:
                is_scaled = false;
            }

            if (is_scaled) {
                // the input is an integer and not a float
                // modify the types accordingly
                if (input_type == DataType::F16)
                    input_type = is_signed ? DataType::INT16 : DataType::UINT16;
                else
                    input_type = is_signed ? DataType::INT32 : DataType::UINT32;
                param_type = is_signed ? b.makeIntType(32) : b.makeUintType(32);
                if (input.generic_type == GenericType::VECTOR)
                    param_type = utils::make_vector_or_scalar_type(b, param_type, input.component_count);
            }
        }

        // a misaligned vertex attribute is read from guest memory by the shader itself (vertex pulling): its variable is private
        const SceGxmVertexStream *pulled_stream = nullptr;
        const SceGxmVertexAttribute *pulled_attribute = (semantic == SCE_GXM_PARAMETER_SEMANTIC_INDEX || semantic == SCE_GXM_PARAMETER_SEMANTIC_INSTANCE)
            ? nullptr
            : find_pulled_attribute(translation_state, features, index, pulled_stream);
        const spv::StorageClass var_storage = pulled_attribute ? spv::StorageClassPrivate : spv::StorageClassInput;

        spv::Id var;
        VarToReg var_to_reg = {};
        var_to_reg.pa = pa;
        var_to_reg.offset = input.offset;
        var_to_reg.convert_to_float = (input_type != input.type);
        if (regformat) {
            DataType unsigned_matching_type;
            if (type_size == 1)
                unsigned_matching_type = DataType::UINT8;
            else if (type_size == 2)
                unsigned_matching_type = DataType::UINT16;
            else
                unsigned_matching_type = DataType::UINT32;

            int num_comp = input.array_size * input.component_count;
            if (input.type == DataType::C10)
                // this is 10-bit and not 8-bit
                num_comp = (num_comp * 10 + 7) / 8;

            spv::Id type;
            if (num_comp > 4) {
                // a matrix is being sent, pack everything into an array of vec4
                const int num_vec4 = (num_comp + 3) / 4;
                type = b.makeArrayType(b.makeVectorType(u32, 4), b.makeUintConstant(num_vec4), 0);
            } else {
                type = utils::make_vector_or_scalar_type(b, u32, num_comp);
            }
            var = b.createVariable(spv::NoPrecision, var_storage, type, name.c_str());

            var_to_reg.size = num_comp;
            var_to_reg.dtype = unsigned_matching_type;
        } else {
            var = b.createVariable(spv::NoPrecision, var_storage, param_type, name.c_str());

            var_to_reg.size = input.array_size * input.component_count;
            var_to_reg.dtype = input_type;
        }

        if (pulled_attribute) {
            VarToReg::Pull &pull = var_to_reg.pull;
            pull.active = true;
            pull.stream = pulled_attribute->streamIndex;
            pull.offset = pulled_attribute->offset;
            pull.stride = pulled_stream->stride;
            pull.instanced = vertex_stream_is_instanced(*pulled_stream);
            pull.format = static_cast<SceGxmAttributeFormat>(pulled_attribute->format);
            pull.regformat = regformat;
            if (regformat) {
                // the elements are the unsigned integers of the type the shader declares (a 10 bit type is read as bytes)
                pull.element_count = var_to_reg.size;
                pull.element_size = type_size;
            } else {
                pull.element_count = pulled_attribute->componentCount;
                pull.element_size = gxm::attribute_format_size(pull.format);
            }
        }

        var_to_reg.var = var;
        var_to_reg.location = location;
        translation_state.var_to_regs.push_back(var_to_reg);

        switch (semantic) {
        case SCE_GXM_PARAMETER_SEMANTIC_INDEX:
            if (translation_state.is_vulkan)
                b.addDecoration(var, spv::DecorationBuiltIn, spv::BuiltInVertexIndex);
            else
                b.addDecoration(var, spv::DecorationBuiltIn, spv::BuiltInVertexId);
            // only one variable of an interface may have a built-in: the pulled attributes read this one
            if (translation_state.vertex_index_id == spv::NoResult && b.isScalarType(b.getContainedTypeId(b.getTypeId(var))))
                translation_state.vertex_index_id = var;
            break;

        case SCE_GXM_PARAMETER_SEMANTIC_INSTANCE:
            if (translation_state.is_vulkan)
                // InstanceIndex = InstanceId - BaseInstance, but BaseInstance is always 0 for gxm
                b.addDecoration(var, spv::DecorationBuiltIn, spv::BuiltInInstanceIndex);
            else
                b.addDecoration(var, spv::DecorationBuiltIn, spv::BuiltInInstanceId);
            if (translation_state.instance_index_id == spv::NoResult && b.isScalarType(b.getContainedTypeId(b.getTypeId(var))))
                translation_state.instance_index_id = var;
            break;

        default:
            if (location != -1 && !pulled_attribute) {
                b.addDecoration(var, spv::DecorationLocation, location);
            }
        }

        // a private variable is no part of the entry point interface
        if (!pulled_attribute)
            translation_state.interfaces.push_back(var);
    };

    for (const auto &sampler : program_input.samplers) {
        const auto sampler_spv_var = create_param_sampler(b, (program.is_vertex() ? "vertTex_" : "fragTex_") + sampler.name, (sampler.is_cube ? spv::DimCube : spv::Dim2D));
        const SceGxmTextureFormat texture_format = translation_state.is_fragment ? translation_state.hints->fragment_textures[sampler.index] : translation_state.hints->vertex_textures[sampler.index];
        samplers[sampler.index] = {
            sampler_spv_var,
            sampler.index,
            get_texture_component_type(texture_format),
            get_texture_component_count(texture_format),
            sampler.is_cube
        };

        if (translation_state.is_vulkan) {
            b.addDecoration(sampler_spv_var, spv::DecorationBinding, sampler.index);
            b.addDecoration(sampler_spv_var, spv::DecorationDescriptorSet, program.is_vertex() ? 2 : 3);
        } else {
            // Prefer smaller slot index for fragments since they are gonna be used frequently.
            b.addDecoration(sampler_spv_var, spv::DecorationBinding, sampler.index + (program.is_vertex() ? SCE_GXM_MAX_TEXTURE_UNITS : 0));
        }
    }

    // Parameter descriptions are only needed for explicitly enabled diagnostics.
#ifndef NDEBUG
    if (spdlog::default_logger_raw()->should_log(spdlog::level::debug)) {
        for (size_t i = 0; i < program.parameter_count; ++i) {
            const SceGxmProgramParameter &parameter = gxp_parameters[i];
            if (parameter.category == SCE_GXM_PARAMETER_CATEGORY_UNIFORM || parameter.category == SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE) {
                bool is_uniform = parameter.category == SCE_GXM_PARAMETER_CATEGORY_UNIFORM;
                std::string var_name = gxp::parameter_name(parameter);

                auto container = gxp::get_container_by_index(program, parameter.container_index);
                std::uint32_t offset = parameter.resource_index;

                if (container && is_uniform) {
                    offset = container->base_sa_offset + parameter.resource_index;
                }

                const auto [store_type, param_type_name] = shader::get_parameter_type_store_and_name(parameter.type);
                std::string param_log = fmt::format("[{} + {}] {}a{} = ({}{}) {}",
                    gxp::get_container_name(parameter.container_index), parameter.resource_index,
                    is_uniform ? "s" : "p", offset, param_type_name, parameter.component_count, var_name);

                if (parameter.array_size > 1) {
                    param_log += fmt::format("[{}]", parameter.array_size);
                }

                LOG_DEBUG(param_log);
            }
        }
    }
#endif

    // create thread buffer if it is being used
    if (program.thread_buffer_count > 0) {
        // there are 4 cores, each having 4 pipelines, assume the thread buffer is evenly divided
        // between all of them and each pipeline only does things in its segment
        const uint32_t size_in_f32 = shader::usse::thread_buffer_f32_count(program.thread_buffer_count);
        spv_params.thread_buffer_f32_count = size_in_f32;
        spv::Id thread_buffer = b.makeArrayType(f32, b.makeUintConstant(size_in_f32), sizeof(float));

        spv_params.thread_buffer = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, thread_buffer, "thread_buffer");
    }

    int32_t in_fcount_allocated = 0;
    const bool has_texture_buffer = program.texture_buffer_count > 0;

    for (const auto &input : program_input.inputs) {
        std::visit(overloaded{
                       [&](const LiteralInputSource &s) {
                           literal_pairs.emplace_back(input.offset, b.makeFloatConstant(s.data));
                           // Pair sort automatically sort offset for us
                           std::sort(literal_pairs.begin(), literal_pairs.end());
                       },
                       [&](const UniformBufferInputSource &s) {
                           if (s.index == SCE_GXM_TEXTURE_BUFFER) {
                               spv_params.texture_buffer_sa_offset = input.offset;
                               spv_params.texture_buffer_base = s.base;
                           } else if (s.index == SCE_GXM_LITERAL_BUFFER) {
                               spv_params.literal_buffer_sa_offset = input.offset;
                               spv_params.literal_buffer_base = s.base;
                           } else if (s.index == SCE_GXM_THREAD_BUFFER) {
                               spv_params.thread_buffer_sa_offset = input.offset;
                               spv_params.thread_buffer_base = s.base;
                           } else {
                               Operand reg;
                               reg.bank = RegisterBank::SECATTR;
                               reg.num = input.offset;
                               reg.type = DataType::INT32;
                               uint32_t base;

                               int index = convert_buffer_idx_to_host(s.index);

                               if (features.enable_memory_mapping) {
                                   // encode the index in the upper 4 bits
                                   base = (index << 28) + s.base;
                               } else {
                                   base = buffer_bases[index] + s.base;
                               }
                               utils::store(b, spv_params, utils, features, reg, b.makeIntConstant(base), 0b1, 0);
                           }
                       },
                       [&](const DependentSamplerInputSource &s) {
                           const auto &spv_sampler = samplers.at(s.index);
                           spv_params.samplers.emplace(input.offset, spv_sampler);

                           if (has_texture_buffer && s.layout_position == 0) {
                               // store the index in the first texture register to track it
                               Operand reg;
                               reg.bank = RegisterBank::SECATTR;
                               reg.num = input.offset;
                               reg.type = DataType::INT32;
                               utils::store(b, spv_params, utils, features, reg, b.makeIntConstant(s.index), 0b1, 0);
                           }
                       },
                       [&](const AttributeInputSource &s) {
                           add_var_to_reg(input, s.name, s.semantic, true, s.regformat, in_fcount_allocated / 4, s.index);
                           in_fcount_allocated += ((input.array_size * input.component_count + 3) / 4 * 4);
                       } },
            input.source);
    }

    if (has_texture_buffer) {
        // we need to get an access to all the samplers
        // easiest way it to store them in the sampler map, sa register go up to 128, so store them after this limit
        for (auto &sampler : samplers)
            spv_params.samplers.emplace(REG_SA_COUNT + sampler.first, sampler.second);
    }

    if (!translation_state.is_fragment && (in_fcount_allocated == 0) && (program.primary_reg_count != 0)) {
        // Using hint to create attribute. Looks like attribute with F32 types are stripped, otherwise
        // whole shader symbols are kept...
        if (translation_state.hints->attributes) {
            LOG_INFO("Shader stripped all symbols, trying to use hint attributes");

            const auto &attributes = translation_state.hints->attributes;
            for (std::size_t i = 0; i < attributes->size(); i++) {
                Input inp;
                inp.offset = attributes->at(i).regIndex;
                inp.bank = RegisterBank::PRIMATTR;
                inp.generic_type = GenericType::VECTOR;
                inp.type = DataType::F32;
                inp.component_count = 4;
                inp.array_size = (attributes->at(i).componentCount + 3) >> 2;

                add_var_to_reg(inp, fmt::format("attribute{}", i), 0, true, false, static_cast<std::int32_t>(i), inp.offset);
            }
        }
    }

    // We should avoid ugly and long GLSL code generated. Also, inefficient SPIR-V code.
    // Packing literals into vector may help solving this.
    if (!literal_pairs.empty()) {
        std::uint32_t composite_base = literal_pairs[0].first;

        std::vector<spv::Id> constituents;
        constituents.push_back(literal_pairs[0].second);

        auto create_new_literal_pack = [&]() {
            // Create new literal composite
            spv::Id composite_var;
            if (constituents.size() > 1) {
                composite_var = b.makeCompositeConstant(b.makeVectorType(f32_type, static_cast<int>(constituents.size())),
                    constituents);
            } else {
                composite_var = constituents[0];
            }
            create_input_variable(b, spv_params, utils, features, translation_state, nullptr, RegisterBank::SECATTR, composite_base, spv::NoResult,
                static_cast<int>(constituents.size()), composite_var);
        };

        for (std::uint32_t i = 1; i < program.literals_count; i++) {
            // Detect sequence literals.
            if (literal_pairs[i].first == composite_base + constituents.size() && constituents.size() < 4) {
                constituents.push_back(literal_pairs[i].second);
            } else {
                // The sequence ended. Create new literal pack.
                create_new_literal_pack();

                // Reset and set new base
                composite_base = literal_pairs[i].first;
                constituents.clear();
                constituents.push_back(literal_pairs[i].second);
            }
        }

        // Is there any constituents left ? We should create a literal pack if there is.
        if (!constituents.empty()) {
            create_new_literal_pack();
        }
    }

    if (translation_state.is_fragment) {
        create_fragment_inputs(b, spv_params, utils, features, translation_state, texture_queries, samplers, program);
        spv_params.frag_coord_id = translation_state.frag_coord_id;
        spv_params.front_facing_id = translation_state.front_facing_id;
    }

    return spv_params;
}

static void generate_shader_body(spv::Builder &b, const SpirvShaderParameters &parameters, const SceGxmProgram &program,
    const FeatureState &features, utils::SpirvUtilFunctions &utils, spv::Function *begin_hook_func, spv::Function *end_hook_func,
    const NonDependentTextureQueryCallInfos &texture_queries, const spv::Id render_info_id, spv::Function *spv_func_main, std::vector<spv::Id> &interfaces, usse::UsseTranslationStats &usse_stats) {
    // Do texture queries
    usse::convert_gxp_usse_to_spirv(b, program, features, parameters, utils, begin_hook_func, end_hook_func, texture_queries, render_info_id, spv_func_main, interfaces, &usse_stats);
}

static spv::Function *make_frag_finalize_function(spv::Builder &b, const SpirvShaderParameters &parameters,
    const SceGxmProgram &program, utils::SpirvUtilFunctions &utils, const FeatureState &features, TranslationState &translate_state) {
    std::vector<std::vector<spv::Decoration>> decorations;

    spv::Block *frag_fin_block;
    spv::Block *last_build_point = b.getBuildPoint();

    spv::Function *frag_fin_func = b.makeFunctionEntry(
        spv::NoPrecision, b.makeVoidType(), "frag_output_finalize", {}, {},
        decorations, &frag_fin_block);

    const SceGxmParameterType param_type = program.get_fragment_output_type();
    auto vertex_varyings_ptr = program.vertex_varyings();

    Operand color_val_operand;
    color_val_operand.bank = program.is_native_color() ? RegisterBank::OUTPUT : RegisterBank::PRIMATTR;
    color_val_operand.num = 0;
    color_val_operand.swizzle = SWIZZLE_CHANNEL_4_DEFAULT;
    color_val_operand.type = std::get<0>(shader::get_parameter_type_store_and_name(param_type));
    // if the shader tries to write a INT32 or UINT32, it means the raw content
    if (color_val_operand.type == DataType::INT32 || color_val_operand.type == DataType::UINT32)
        color_val_operand.type = DataType::F32;

    // if the output component count is greater than the surface component count,
    // it means we must pack multiple components (with lower precision) into one of the surface component
    // this is used in assassin creed 3
    if (gxm::get_base_format(translate_state.hints->color_format) == SCE_GXM_COLOR_BASE_FORMAT_F32F32 && vertex_varyings_ptr->output_comp_count > 2) {
        if (color_val_operand.type == DataType::F16)
            color_val_operand.type = DataType::F32;
    }

    // native-colour programs usually leave o0 in the surface's register layout, see fragment_color_layout
    // (or hand the packed input word back unchanged, B157, see fragment_program_returns_input_word)
    const bool output_in_surface_layout = (fragment_output_in_surface_layout(program) && fragment_program_packs_bytes(program))
        || (fragment_input_in_surface_layout(program) && fragment_program_returns_input_word(program));
    color_val_operand.type = apply_fragment_color_layout(color_val_operand.type, fragment_color_layout(output_in_surface_layout, translate_state.hints->color_format));

    spv::Decoration precision = (get_data_type_size(color_val_operand.type) < 4) ? spv::DecorationRelaxedPrecision : spv::NoPrecision;
    if (color_val_operand.type == DataType::INT16 || color_val_operand.type == DataType::UINT16)
        // a F16 cannot hold a INT16 or UINT16
        precision = spv::NoPrecision;

    int reg_off = 0;
    if (!program.is_native_color() && (vertex_varyings_ptr->output_param_type == 1 || vertex_varyings_ptr->output_param_type == 3)) {
        reg_off = vertex_varyings_ptr->fragment_output_start;
        if (reg_off != 0) {
            LOG_INFO("Non zero pa offset: {} at {}", reg_off, translate_state.hash.c_str());
        }
    }

    spv::Id color = spv::NoResult;

    color = utils::load(b, parameters, utils, features, color_val_operand, 0xF, reg_off);

    if (!is_float_data_type(color_val_operand.type))
        color = utils::convert_to_float(b, utils, color, color_val_operand.type, true);

    if (is_u8_alpha_color_surface(translate_state))
        color = shader_color_to_alpha_surface(b, color);

    color = apply_surface_dither(b, translate_state, color);

    if (program.is_frag_color_used() && features.should_use_shader_interlock()) {
        spv::Id signed_i32 = b.makeIntType(32);
        spv::Id coord_id = b.createLoad(translate_state.frag_coord_id, spv::NoPrecision);
        spv::Id translated_id = b.createUnaryOp(spv::OpConvertFToS, b.makeVectorType(signed_i32, 4), coord_id);
        translated_id = b.createOp(spv::OpVectorShuffle, b.makeVectorType(signed_i32, 2), { { true, translated_id }, { true, translated_id }, { false, 0 }, { false, 1 } });

        if (translate_state.is_vulkan) {
            spv::Id old_color = color;
            // if (is_srgb)
            spv::Builder::If cond_builder(parameters.is_srgb_constant, spv::SelectionControlMaskNone, b);

            // perform the exact sRGB encoding (the storage-image write bypasses the automatic one)
            const spv::Id f32 = b.makeFloatType(32);
            const spv::Id v4 = b.makeVectorType(f32, 4);
            const spv::Id v3 = b.makeVectorType(f32, 3);
            spv::Id rgb = b.createOp(spv::OpVectorShuffle, v3, { { true, color }, { true, color }, { false, 0 }, { false, 1 }, { false, 2 } });
            rgb = srgb_encode_rgb(b, utils, rgb);
            color = b.createOp(spv::OpVectorShuffle, v4, { { true, rgb }, { true, color }, { false, 0 }, { false, 1 }, { false, 2 }, { false, 6 } });

            b.createNoResultOp(spv::OpImageWrite, { b.createLoad(translate_state.color_attachment_id, spv::NoPrecision), translated_id, color });

            // else (no shader gamma correction, nothing to do)
            cond_builder.makeBeginElse();
            b.createNoResultOp(spv::OpImageWrite, { b.createLoad(translate_state.color_attachment_id, spv::NoPrecision), translated_id, old_color });
            cond_builder.makeEndIf();
        } else {
            b.createNoResultOp(spv::OpImageWrite, { b.createLoad(translate_state.color_attachment_id, spv::NoPrecision), translated_id, color });
        }

        if (features.preserve_f16_nan_as_u16) {
            spv::Id use_raw_ptr = utils::create_access_chain(b, spv::StorageClassUniform, translate_state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_use_raw_image) });
            spv::Id use_raw_cond = b.createBinOp(spv::OpFOrdGreaterThan, b.makeBoolType(), b.createLoad(use_raw_ptr, spv::NoPrecision), b.makeFloatConstant(0.5f));
            spv::Builder::If raw_cond_builder(use_raw_cond, spv::SelectionControlMaskNone, b);

            color_val_operand.type = DataType::UINT16;
            color = utils::load(b, parameters, utils, features, color_val_operand, 0xF, reg_off);

            if (is_u8_alpha_color_surface(translate_state))
                color = shader_color_to_alpha_surface(b, color);

            b.createNoResultOp(spv::OpImageWrite, { b.createLoad(translate_state.color_attachment_raw_id, spv::NoPrecision), translated_id, color });

            raw_cond_builder.makeEndIf();
        }
    } else {
        spv::Id out = b.createVariable(precision, spv::StorageClassOutput, b.makeVectorType(b.makeFloatType(32), 4), "out_color");
        translate_state.interfaces.push_back(out);
        b.addDecoration(out, spv::DecorationLocation, 0);
        b.createStore(color, out);

        // the raw alias (colour attachment 1) exists only for an F16F16F16F16 surface (retrieve_render_pass / the MSAA pass /
        // dynamic rendering): any other target has no attachment at Location 1 (Undefined-Value-ShaderOutputNotConsumed)
        const bool f16_target = (translate_state.hints->color_format & SCE_GXM_COLOR_BASE_FORMAT_MASK) == SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16;
        if (features.preserve_f16_nan_as_u16 && f16_target) {
            const spv::Id u4 = b.makeVectorType(b.makeUintType(32), 4);
            const spv::Id out_u16_raw = b.createVariable(spv::NoPrecision, spv::StorageClassOutput, u4, "out_color_ui");
            translate_state.interfaces.push_back(out_u16_raw);
            b.addDecoration(out_u16_raw, spv::DecorationLocation, 1);

            color_val_operand.type = DataType::UINT16;
            color = utils::load(b, parameters, utils, features, color_val_operand, 0xF, reg_off);

            if (is_u8_alpha_color_surface(translate_state))
                color = shader_color_to_alpha_surface(b, color);

            b.createStore(color, out_u16_raw);
        }
    }

    if (features.use_mask_bit) {
        // Discard masked fragments: the per-sample mask of the scene (written by mask update programs) rejects every fragment
        // whose mask is clear. Vulkan: only pipelines of a scene whose mask is in use test it (specialization constant
        // MASK_TEST_SPECIALIZATION_ID), every other pipeline compiles the test away.
        std::optional<spv::Builder::If> mask_test_builder;
        if (translate_state.is_vulkan) {
            const spv::Id mask_test = b.makeBoolConstant(false, true);
            b.addDecoration(mask_test, spv::DecorationSpecId, static_cast<int>(MASK_TEST_SPECIALIZATION_ID));
            mask_test_builder.emplace(mask_test, spv::SelectionControlMaskNone, b);
        }
        spv::Id current_coord = translate_state.frag_coord_id;
        spv::Id i32 = b.makeIntegerType(32, true);
        spv::Id v2i32 = b.makeVectorType(i32, 2);
        current_coord = b.createUnaryOp(spv::OpConvertFToS, b.makeVectorType(i32, 4), b.createLoad(current_coord, spv::NoPrecision));
        current_coord = b.createOp(spv::OpVectorShuffle, v2i32, { { true, current_coord }, { true, current_coord }, { false, 0 }, { false, 1 } });

        spv::Id sampled_type = b.makeFloatType(32);
        spv::Id v4 = b.makeVectorType(sampled_type, 4);
        spv::Id texel = b.createOp(spv::OpImageRead, v4, { b.createLoad(translate_state.mask_id, spv::NoPrecision), current_coord });
        spv::Id rezero = b.makeFloatConstant(0.5f);
        spv::Id zero = b.makeCompositeConstant(v4, { rezero, rezero, rezero, rezero });
        spv::Id pred = b.createOp(spv::OpFOrdLessThan, b.makeVectorType(b.makeBoolType(), 4), { texel, zero });
        spv::Id pred2 = b.createUnaryOp(spv::OpAll, b.makeBoolType(), pred);
        spv::Builder::If cond_builder(pred2, spv::SelectionControlMaskNone, b);
        b.makeStatementTerminator(spv::OpKill, "discard");
        cond_builder.makeEndIf();
        if (mask_test_builder)
            mask_test_builder->makeEndIf();
    }

    b.makeReturn(false);
    b.setBuildPoint(last_build_point);

    return frag_fin_func;
}

static spv::Function *make_vert_finalize_function(spv::Builder &b, const SpirvShaderParameters &parameters,
    const SceGxmProgram &program, utils::SpirvUtilFunctions &utils, const FeatureState &features, TranslationState &translation_state) {
    std::vector<std::vector<spv::Decoration>> decorations;

    spv::Block *vert_fin_block;
    spv::Block *last_build_point = b.getBuildPoint();

    spv::Function *vert_fin_func = b.makeFunctionEntry(
        spv::NoPrecision, b.makeVoidType(), "vert_output_finalize", {}, {},
        decorations, &vert_fin_block);

    gxp::GxmVertexOutputTexCoordInfos coord_infos = {};
    SceGxmVertexProgramOutputs vertex_outputs = gxp::get_vertex_outputs(program, &coord_infos);

    static const auto calculate_copy_comp_count = [](uint8_t info) -> uint8_t {
        // TexCoord info uses preset values described below for determining lengths.
        uint8_t length = 0;
        if (info & 0b001u)
            length += 2; // uses xy
        if (info & 0b010u)
            length += 1; // uses z
        if (info & 0b100u)
            length += 1; // uses w

        return length;
    };

    VertexProgramOutputPropertiesMap vertex_properties_map;
    // list is used here to gurantee the vertex outputs are written in right order
    std::list<SceGxmVertexProgramOutputs> vertex_outputs_list;
    const auto add_vertex_output_info = [&](SceGxmVertexProgramOutputs vo, const char *name, std::uint32_t component_count, std::uint32_t location) {
        vertex_properties_map.emplace(vo, VertexProgramOutputProperties{ name, component_count, location });
        vertex_outputs_list.push_back(vo);
    };
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_POSITION, "v_Position", 4, 0);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR0, "v_Color0", 4, 1);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR1, "v_Color1", 4, 2);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_FOG, "v_Fog", 2, 3);

    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD0, "v_TexCoord0", calculate_copy_comp_count(coord_infos[0]), 4);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD1, "v_TexCoord1", calculate_copy_comp_count(coord_infos[1]), 5);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD2, "v_TexCoord2", calculate_copy_comp_count(coord_infos[2]), 6);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD3, "v_TexCoord3", calculate_copy_comp_count(coord_infos[3]), 7);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD4, "v_TexCoord4", calculate_copy_comp_count(coord_infos[4]), 8);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD5, "v_TexCoord5", calculate_copy_comp_count(coord_infos[5]), 9);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD6, "v_TexCoord6", calculate_copy_comp_count(coord_infos[6]), 10);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD7, "v_TexCoord7", calculate_copy_comp_count(coord_infos[7]), 11);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD8, "v_TexCoord8", calculate_copy_comp_count(coord_infos[8]), 12);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_TEXCOORD9, "v_TexCoord9", calculate_copy_comp_count(coord_infos[9]), 13);

    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_PSIZE, "v_Psize", 1, 14);
    // Each clip plane is one scalar distance, written straight into gl_ClipDistance rather than to a varying
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP0, "v_Clip0", 1, 15);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP1, "v_Clip1", 1, 16);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP2, "v_Clip2", 1, 17);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP3, "v_Clip3", 1, 18);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP4, "v_Clip4", 1, 19);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP5, "v_Clip5", 1, 20);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP6, "v_Clip6", 1, 21);
    add_vertex_output_info(SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP7, "v_Clip7", 1, 22);

    Operand o_op;
    o_op.bank = RegisterBank::OUTPUT;
    o_op.num = 0;
    o_op.swizzle = SWIZZLE_CHANNEL_4_DEFAULT;

    // gl_ClipDistance carries the three depth range guards first (renderer gpu_caps.h DepthRangePath::ClampClipDistance),
    // then whatever clip planes the program declares
    // the guards are derived from the position output, so without one there is nothing to guard
    const bool emit_eye_clip = translation_state.is_vulkan && features.support_clip_distance && (vertex_outputs & SCE_GXM_VERTEX_PROGRAM_OUTPUT_POSITION);
    const uint32_t eye_clip_count = emit_eye_clip ? 3 : 0;
    uint32_t gxm_clip_count = 0;
    if (translation_state.is_vulkan && features.support_gxm_clip_planes) {
        for (uint32_t i = 0; i < 8; i++) {
            if (vertex_outputs & (SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP0 << i))
                gxm_clip_count++;
        }
        // Vulkan only guarantees eight clip distances and the depth range guards already claim three
        if (eye_clip_count + gxm_clip_count > 8) {
            LOG_WARN("Vertex program declares {} clip planes, only {} can be translated", gxm_clip_count, 8 - eye_clip_count);
            gxm_clip_count = 8 - eye_clip_count;
        }
    }

    const uint32_t clip_distance_count = eye_clip_count + gxm_clip_count;
    spv::Id clip_var = spv::NoResult;
    if (clip_distance_count > 0) {
        b.addCapability(spv::CapabilityClipDistance);
        const spv::Id clip_type = b.makeArrayType(b.makeFloatType(32), b.makeUintConstant(clip_distance_count), 0);
        clip_var = b.createVariable(spv::NoPrecision, spv::StorageClassOutput, clip_type, "gl_ClipDistance");
        b.addDecoration(clip_var, spv::DecorationBuiltIn, spv::BuiltInClipDistance);
        translation_state.interfaces.push_back(clip_var);
    }
    uint32_t gxm_clip_written = 0;

    for (const auto vo : vertex_outputs_list) {
        if (vertex_outputs & vo) {
            const auto vo_typed = static_cast<SceGxmVertexProgramOutputs>(vo);
            const VertexProgramOutputProperties &properties = vertex_properties_map.at(vo_typed);

            if (vo >= SCE_GXM_VERTEX_PROGRAM_OUTPUT_CLIP0) {
                // A clip plane is a distance for the rasteriser, not a varying, so it gets no output variable
                if (gxm_clip_written < gxm_clip_count) {
                    const spv::Id distance = utils::load(b, parameters, utils, features, o_op, 0b1, 0);
                    const spv::Id slot = utils::create_access_chain(b, spv::StorageClassOutput, clip_var, { b.makeIntConstant(eye_clip_count + gxm_clip_written) });
                    b.createStore(distance, slot);
                    gxm_clip_written++;
                }
                o_op.num += properties.component_count;
                continue;
            }

            // TODO: use real component_count, for now only force PSIZE to have a component count of 1 and other to 4
            const int32_t used_component_count = (vo == SCE_GXM_VERTEX_PROGRAM_OUTPUT_PSIZE) ? 1 : 4;
            const spv::Id out_type = utils::make_vector_or_scalar_type(b, b.makeFloatType(32), used_component_count);
            const spv::Id out_var = b.createVariable(spv::NoPrecision, spv::StorageClassOutput, out_type, properties.name.c_str());

            if (vo != SCE_GXM_VERTEX_PROGRAM_OUTPUT_POSITION && vo != SCE_GXM_VERTEX_PROGRAM_OUTPUT_PSIZE)
                // A BuiltIn variable cannot have any Location or Component decorations
                b.addDecoration(out_var, spv::DecorationLocation, properties.location);

            translation_state.interfaces.push_back(out_var);

            // Do store
            const Imm4 load_mask = (vo == SCE_GXM_VERTEX_PROGRAM_OUTPUT_PSIZE) ? 0b1 : 0b1111;
            spv::Id o_val = utils::load(b, parameters, utils, features, o_op, load_mask, 0);

            if (vo == SCE_GXM_VERTEX_PROGRAM_OUTPUT_POSITION) {
                b.addDecoration(out_var, spv::DecorationBuiltIn, spv::BuiltInPosition);

                // Transform screen space coordinate to ndc when viewport is disabled.
                const spv::Id f32 = b.makeFloatType(32);
                const spv::Id v4 = b.makeVectorType(f32, 4);
                const spv::Id half = b.makeFloatConstant(0.5f);
                const spv::Id one = b.makeFloatConstant(1.0f);
                const spv::Id neg_one = b.makeFloatConstant(-1.0f);
                const spv::Id two = b.makeFloatConstant(2.0f);
                const spv::Id neg_two = b.makeFloatConstant(-2.0f);
                const spv::Id zero = b.makeFloatConstant(0.0f);

                spv::Id screen_scale;
                spv::Id screen_offset;
                // the y axis is inverted in opengl compared to vulkan/gxp
                // do not touch the z and w components
                if (translation_state.is_vulkan) {
                    screen_scale = b.makeCompositeConstant(v4, { two, two, one, one });
                    screen_offset = b.makeCompositeConstant(v4, { neg_one, neg_one, zero, zero });
                } else {
                    screen_scale = b.makeCompositeConstant(v4, { two, neg_two, two, two });
                    screen_offset = b.makeCompositeConstant(v4, { neg_one, one, zero, zero });
                }

                const spv::Id viewport_flag = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(VERT_UNIFORM_viewport_flag) });
                const spv::Id pred = b.createOp(spv::OpFOrdLessThan, b.makeBoolType(), { b.createLoad(viewport_flag, spv::NoPrecision), half });
                spv::Builder::If cond_builder(pred, spv::SelectionControlMaskNone, b);

                spv::Id screen_width = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(VERT_UNIFORM_screen_width) });
                screen_width = b.createLoad(screen_width, spv::NoPrecision);
                spv::Id screen_height = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(VERT_UNIFORM_screen_height) });
                screen_height = b.createLoad(screen_height, spv::NoPrecision);

                // o_val2 = (x,y,z,w) * (2/width, -2/height, 1, 1) + (-1,1,0,0)
                const spv::Id screen_coords = b.createCompositeConstruct(v4, { screen_width, screen_height, one, one });
                const spv::Id scale = b.createBinOp(spv::OpFDiv, v4, screen_scale, screen_coords);
                spv::Id o_val2 = b.createBinOp(spv::OpFMul, v4, o_val, scale);
                o_val2 = b.createBinOp(spv::OpFAdd, v4, o_val2, screen_offset);

                // on vulkan this is done using the viewport directly
                if (!translation_state.is_vulkan && translation_state.render_info_id != spv::NoResult) {
                    spv::Id flip_vec_id = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(VERT_UNIFORM_viewport_flip) });
                    flip_vec_id = b.createLoad(flip_vec_id, spv::NoPrecision);
                    o_val2 = b.createBinOp(spv::OpFMul, v4, o_val2, flip_vec_id);
                }

                b.createStore(o_val2, out_var);

                spv::Id z_ref = utils::create_access_chain(b, spv::StorageClassOutput, out_var, { b.makeIntConstant(2) });
                spv::Id w_ref = utils::create_access_chain(b, spv::StorageClassOutput, out_var, { b.makeIntConstant(3) });

                if (!translation_state.is_vulkan)
                    b.createStore(b.createLoad(w_ref, spv::NoPrecision), z_ref);

                cond_builder.makeBeginElse();

                // Apply the viewport flip if opengl
                if (!translation_state.is_vulkan && translation_state.render_info_id != spv::NoResult) {
                    spv::Id flip_vec_id = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(VERT_UNIFORM_viewport_flip) });
                    flip_vec_id = b.createLoad(flip_vec_id, spv::NoPrecision);
                    o_val = b.createBinOp(spv::OpFMul, out_type, o_val, flip_vec_id);
                }
                b.createStore(o_val, out_var);

                // scale the depth and w coordinate
                if (translation_state.render_info_id != spv::NoResult) {
                    spv::Id z_ref = utils::create_access_chain(b, spv::StorageClassOutput, out_var, { b.makeIntConstant(2) });
                    spv::Id w_ref = utils::create_access_chain(b, spv::StorageClassOutput, out_var, { b.makeIntConstant(3) });
                    spv::Id z = b.createLoad(z_ref, spv::NoPrecision);
                    const spv::Id w = b.createLoad(w_ref, spv::NoPrecision);

                    spv::Id z_offset = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(VERT_UNIFORM_z_offset) });
                    spv::Id z_scale = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(VERT_UNIFORM_z_scale) });
                    z_offset = b.createLoad(z_offset, spv::NoPrecision);
                    z_scale = b.createLoad(z_scale, spv::NoPrecision);

                    // clip z = (z_offset + z_scale * (z / w)) * w, written without the division: z_scale * z + z_offset * w.
                    // The divided form gives inf * 0 = NaN for a vertex on the eye plane (w = 0, e.g. a sky dome vertex
                    // at some camera angles); the NaN reached the clip distances below and the rasteriser, where the
                    // result is undefined: one GPU dropped the triangle, Adreno drew a black wedge to infinity (NFS MW sky).
                    z = b.createBinOp(spv::OpFAdd, f32, b.createBinOp(spv::OpFMul, f32, z, z_scale), b.createBinOp(spv::OpFMul, f32, z_offset, w));

                    // The Vita never clips at the near plane in depth (renderer gpu_caps.h DepthRangePath). With depth clamp
                    // (clip distances or the fragment discard) the pipeline clamps per fragment; otherwise (no depth clamp, or
                    // OpenGL) depth is clamped here per vertex so the rasteriser's near plane never cuts: screen z >= 0, i.e.
                    // clip z on the side of 0 that w is on (w = 0 keeps z, the rasteriser clips that vertex anyway).
                    if (!emit_eye_clip && !(translation_state.is_vulkan && features.fragment_depth_clip)) {
                        const spv::Id w_positive = b.createBinOp(spv::OpFOrdGreaterThan, b.makeBoolType(), w, b.makeFloatConstant(0.0f));
                        const spv::Id w_negative = b.createBinOp(spv::OpFOrdLessThan, b.makeBoolType(), w, b.makeFloatConstant(0.0f));
                        const spv::Id z_up = b.createBuiltinCall(f32, utils.std_builtins, GLSLstd450FMax, { z, b.makeFloatConstant(0.0f) });
                        const spv::Id z_down = b.createBuiltinCall(f32, utils.std_builtins, GLSLstd450FMin, { z, b.makeFloatConstant(0.0f) });
                        z = b.createTriOp(spv::OpSelect, f32, w_positive, z_up, b.createTriOp(spv::OpSelect, f32, w_negative, z_down, z));
                    }

                    if (!translation_state.is_vulkan) {
                        // convert [0,1] depth range (gxp, vulkan) to [-1,1] depth range (opengl): 2 * z - w in clip space
                        z = b.createBinOp(spv::OpFSub, f32, b.createBinOp(spv::OpFMul, f32, z, b.makeFloatConstant(2.0f)), w);
                    }

                    b.createStore(z, z_ref);
                }

                cond_builder.makeEndIf();

                // depth clamp disables z-clipping, so clip what the Vita clips ourselves:
                // [0] w <= 0 is behind the eye, and with the W clamp of the context (on by default, 1e-5) w below the clamp
                // value; [1] z/w < -1 kills the near-infinity wedge that
                // survives an exact w=0 clip (clamped-z geometry like KZ sits at z/w ~ -0.001);
                // [2] z/w > 1 is beyond the far plane (Stealth Inc hides its room covers there)
                if (emit_eye_clip) {
                    const spv::Id clip_z_ref = utils::create_access_chain(b, spv::StorageClassOutput, out_var, { b.makeIntConstant(2) });
                    const spv::Id clip_w_ref = utils::create_access_chain(b, spv::StorageClassOutput, out_var, { b.makeIntConstant(3) });
                    const spv::Id clip_z = b.createLoad(clip_z_ref, spv::NoPrecision);
                    const spv::Id clip_w = b.createLoad(clip_w_ref, spv::NoPrecision);
                    const spv::Id clip_dist0_ref = utils::create_access_chain(b, spv::StorageClassOutput, clip_var, { b.makeIntConstant(0) });
                    const spv::Id clip_dist1_ref = utils::create_access_chain(b, spv::StorageClassOutput, clip_var, { b.makeIntConstant(1) });
                    const spv::Id bool_type = b.makeBoolType();
                    const spv::Id on_eye_plane = b.createBinOp(spv::OpLogicalAnd, bool_type, b.createBinOp(spv::OpFOrdEqual, bool_type, clip_w, zero), b.createUnaryOp(spv::OpLogicalNot, bool_type, pred));
                    const spv::Id w_clamp_ptr = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(VERT_UNIFORM_w_clamp) });
                    const spv::Id clip_w_clamped = b.createBinOp(spv::OpFSub, f32, clip_w, b.createLoad(w_clamp_ptr, spv::NoPrecision));
                    b.createStore(b.createTriOp(spv::OpSelect, f32, on_eye_plane, b.makeFloatConstant(-std::numeric_limits<float>::min()), clip_w_clamped), clip_dist0_ref);
                    b.createStore(b.createBinOp(spv::OpFAdd, f32, clip_z, clip_w), clip_dist1_ref);
                    const spv::Id clip_dist2_ref = utils::create_access_chain(b, spv::StorageClassOutput, clip_var, { b.makeIntConstant(2) });
                    b.createStore(b.createBinOp(spv::OpFSub, f32, clip_w, clip_z), clip_dist2_ref);
                }
            } else if (vo == SCE_GXM_VERTEX_PROGRAM_OUTPUT_PSIZE) {
                b.addDecoration(out_var, spv::DecorationBuiltIn, spv::BuiltInPointSize);
                b.createStore(o_val, out_var);
            } else if (vo == SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR0 || vo == SCE_GXM_VERTEX_PROGRAM_OUTPUT_COLOR1) {
                // the hardware clamps vertex colors before interpolation
                const spv::Id zero = utils::make_uniform_vector_from_type(b, out_type, 0.0f);
                const spv::Id one = utils::make_uniform_vector_from_type(b, out_type, 1.0f);
                o_val = b.createBuiltinCall(out_type, utils.std_builtins, GLSLstd450FClamp, { o_val, zero, one });
                b.createStore(o_val, out_var);
            } else {
                b.createStore(o_val, out_var);
            }

            o_op.num += properties.component_count;
        }
    }

    // A program without PSIZE gets the size of the point width register (a Vulkan point of unwritten size is undefined)
    if (translation_state.is_vulkan && !(vertex_outputs & SCE_GXM_VERTEX_PROGRAM_OUTPUT_PSIZE)) {
        const spv::Id point_size_var = b.createVariable(spv::NoPrecision, spv::StorageClassOutput, b.makeFloatType(32), "gl_PointSize");
        b.addDecoration(point_size_var, spv::DecorationBuiltIn, spv::BuiltInPointSize);
        translation_state.interfaces.push_back(point_size_var);
        const spv::Id size_ptr = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(VERT_UNIFORM_point_size) });
        b.createStore(b.createLoad(size_ptr, spv::NoPrecision), point_size_var);
    }

    b.makeReturn(false);
    b.setBuildPoint(last_build_point);

    return vert_fin_func;
}

static spv::Function *make_frag_initialize_function(spv::Builder &b, TranslationState &translate_state) {
    std::vector<std::vector<spv::Decoration>> decorations;

    spv::Block *frag_init_block;
    spv::Block *last_build_point = b.getBuildPoint();

    spv::Function *frag_init_func = b.makeFunctionEntry(
        spv::NoPrecision, b.makeVoidType(), "frag_init", {}, {},
        decorations, &frag_init_block);

    // Note! We use CCW as Front face, however we invert the coordinates so the front face is actually CW, identical to GXM (GXM also has front-face as CW)
    spv::Id booltype = b.makeBoolType();
    spv::Id zero = b.makeFloatConstant(0.0f);

    spv::Id front_facing = translate_state.front_facing_id;
    if (front_facing == spv::NoResult) {
        front_facing = b.createVariable(spv::NoPrecision, spv::StorageClassInput, booltype, "gl_FrontFacing");
        b.addDecoration(front_facing, spv::DecorationBuiltIn, spv::BuiltInFrontFacing);
        translate_state.interfaces.push_back(front_facing);
        translate_state.front_facing_id = front_facing;
    }
    spv::Id front_disabled = utils::create_access_chain(b, spv::StorageClassUniform, translate_state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_front_disabled) });
    spv::Id back_disabled = utils::create_access_chain(b, spv::StorageClassUniform, translate_state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_back_disabled) });
    front_facing = b.createLoad(front_facing, spv::NoPrecision);

    spv::Id pred = b.createOp(spv::OpLogicalAnd, booltype, { b.createBinOp(spv::OpFOrdNotEqual, booltype, b.createLoad(front_disabled, spv::NoPrecision), zero), front_facing });

    spv::Builder::If front_disabled_cond_builder(pred, spv::SelectionControlMaskNone, b);
    b.makeStatementTerminator(spv::OpKill, "kill");
    front_disabled_cond_builder.makeEndIf();

    pred = b.createOp(spv::OpLogicalAnd, booltype, { b.createBinOp(spv::OpFOrdNotEqual, booltype, b.createLoad(back_disabled, spv::NoPrecision), zero), b.createUnaryOp(spv::OpLogicalNot, booltype, front_facing) });

    spv::Builder::If back_disabled_cond_builder(pred, spv::SelectionControlMaskNone, b);
    b.makeStatementTerminator(spv::OpKill, "kill");
    back_disabled_cond_builder.makeEndIf();

    if (translate_state.point_coord_input_id != spv::NoResult && translate_state.point_coord_private_id != spv::NoResult) {
        // x' = x + flip * (1 - 2x) per axis: PROVISIONAL point sprite coordinate modes of the polygon mode (raster_model.h)
        const spv::Id f32 = b.makeFloatType(32);
        const spv::Id v2 = b.makeVectorType(f32, 2);
        const spv::Id point_coord = b.createLoad(translate_state.point_coord_input_id, spv::NoPrecision);
        const spv::Id flip_u = b.createLoad(utils::create_access_chain(b, spv::StorageClassUniform, translate_state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_point_flip_u) }), spv::NoPrecision);
        const spv::Id flip_v = b.createLoad(utils::create_access_chain(b, spv::StorageClassUniform, translate_state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_point_flip_v) }), spv::NoPrecision);
        const auto flipped = [&](const unsigned comp, const spv::Id flip) {
            const spv::Id x = b.createCompositeExtract(point_coord, f32, comp);
            const spv::Id one_minus_2x = b.createBinOp(spv::OpFSub, f32, b.makeFloatConstant(1.0f), b.createBinOp(spv::OpFMul, f32, x, b.makeFloatConstant(2.0f)));
            return b.createBinOp(spv::OpFAdd, f32, x, b.createBinOp(spv::OpFMul, f32, flip, one_minus_2x));
        };
        b.createStore(b.createCompositeConstruct(v2, { flipped(0, flip_u), flipped(1, flip_v) }), translate_state.point_coord_private_id);
    }

    b.makeReturn(false);
    b.setBuildPoint(last_build_point);

    return frag_init_func;
}

// Depth range tier FragmentDiscard (renderer gpu_caps.h DepthRangePath): the pipeline clamps depth, which turns off z-clipping, and
// there are no clip distances, so drop what the Vita clips here. gl_FragCoord.z is the interpolated depth before the depth-test clamp
// and the viewport depth range is always [0, 1]: z > 1 is beyond the far plane, z < -1 is the near-infinity wedge (see the eye clip
// guards in make_vert_finalize_function).
static spv::Function *make_frag_depth_clip_function(spv::Builder &b, TranslationState &translate_state) {
    std::vector<std::vector<spv::Decoration>> decorations;
    spv::Block *block;
    spv::Block *last_build_point = b.getBuildPoint();
    spv::Function *func = b.makeFunctionEntry(spv::NoPrecision, b.makeVoidType(), "frag_depth_clip", {}, {}, decorations, &block);

    const spv::Id f32 = b.makeFloatType(32);
    const spv::Id bool_type = b.makeBoolType();
    const spv::Id z = b.createCompositeExtract(b.createLoad(translate_state.frag_coord_id, spv::NoPrecision), f32, 2);
    const spv::Id clipped = b.createBinOp(spv::OpLogicalOr, bool_type,
        b.createBinOp(spv::OpFOrdGreaterThan, bool_type, z, b.makeFloatConstant(1.0f)),
        b.createBinOp(spv::OpFOrdLessThan, bool_type, z, b.makeFloatConstant(-1.0f)));
    spv::Builder::If clip_cond(clipped, spv::SelectionControlMaskNone, b);
    b.makeStatementTerminator(spv::OpKill, "depth_clip");
    clip_cond.makeEndIf();

    b.makeReturn(false);
    b.setBuildPoint(last_build_point);
    return func;
}

static void generate_update_mask_body(spv::Builder &b, TranslationState &translate_state) {
    const spv::Id writing_mask_var = utils::create_access_chain(b, spv::StorageClassUniform, translate_state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_writing_mask) });
    const spv::Id writing_mask = b.createLoad(writing_mask_var, spv::NoPrecision);

    const spv::Id v4 = b.makeVectorType(b.makeFloatType(32), 4);
    const spv::Id mask_v = b.createCompositeConstruct(v4, { writing_mask, writing_mask, writing_mask, writing_mask });

    if (translate_state.is_vulkan && translate_state.mask_id != spv::NoResult) {
        // Vulkan: the mask is a storage image of the scene (one texel per sample of the framebuffer), the colour target is not written
        const spv::Id i32 = b.makeIntegerType(32, true);
        spv::Id coord = b.createUnaryOp(spv::OpConvertFToS, b.makeVectorType(i32, 4), b.createLoad(translate_state.frag_coord_id, spv::NoPrecision));
        coord = b.createOp(spv::OpVectorShuffle, b.makeVectorType(i32, 2), { { true, coord }, { true, coord }, { false, 0 }, { false, 1 } });
        b.createNoResultOp(spv::OpImageWrite, { b.createLoad(translate_state.mask_id, spv::NoPrecision), coord, mask_v });
        return;
    }

    const spv::Id out = b.createVariable(spv::NoPrecision, spv::StorageClassOutput, v4, "out_color");
    translate_state.interfaces.push_back(out);
    b.addDecoration(out, spv::DecorationLocation, 0);

    b.createStore(mask_v, out);
}

static SpirvCode convert_gxp_to_spirv_impl(const SceGxmProgram &program, const std::string &shader_hash, const FeatureState &features, TranslationState &translation_state, bool force_shader_debug, const std::function<bool(const std::string &ext, const std::string &dump)> &dumper, bool dump_disassembly) {
    SpirvCode spirv;

    SceGxmProgramType program_type = program.get_type();

    // SPV 1.3 is only supported by Vulkan 1.1
    const unsigned int spv_version = translation_state.is_vulkan ? spv::Spv_1_0 : spv::Spv_1_3;

    spv::SpvBuildLogger spv_logger;
    spv::Builder b(spv_version, 0x1337 << 12, &spv_logger);
    b.setEmitSpirvDebugInfo();
    b.setDebugMainSourceFile(shader_hash);
    b.addSourceExtension("gxp");
    if (features.enable_memory_mapping)
        b.setMemoryModel(spv::AddressingModelPhysicalStorageBuffer64, spv::MemoryModelGLSL450);
    else
        b.setMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);

    // Capabilities
    b.addCapability(spv::CapabilityShader);
    if (translation_state.is_fragment)
        b.addCapability(spv::CapabilityImageQuery);
    if (features.support_unknown_format)
        b.addCapability(spv::CapabilityStorageImageReadWithoutFormat);
    if (features.enable_memory_mapping) {
        b.addExtension("SPV_KHR_physical_storage_buffer");
        b.addCapability(spv::CapabilityPhysicalStorageBufferAddresses);
    }

    NonDependentTextureQueryCallInfos texture_queries;
    utils::SpirvUtilFunctions utils;
    utils.std_builtins = b.import("GLSL.std.450");

    std::string entry_point_name;
    spv::ExecutionModel execution_model;

    translation_state.hash = shader_hash;

    switch (program_type) {
    default:
        LOG_ERROR("Unknown GXM program type");
        [[fallthrough]];
    // fallthrough
    case Vertex:
        entry_point_name = "main_vs";
        execution_model = spv::ExecutionModelVertex;
        break;
    case Fragment:
        entry_point_name = "main_fs";
        execution_model = spv::ExecutionModelFragment;
        break;
    }

#ifndef NDEBUG
    // Cache output callbacks do not necessarily request diagnostic text. Restore
    // the thread-local sink on every exit so it never points at a dead stream.
    struct DisassemblyScope {
        std::optional<std::stringstream> dump;
        std::stringstream *previous = disasm::disasm_storage;
        explicit DisassemblyScope(bool capture) {
            if (capture)
                dump.emplace();
            disasm::disasm_storage = dump ? &*dump : nullptr;
        }
        ~DisassemblyScope() { disasm::disasm_storage = previous; }
    } disassembly_scope(dumper && dump_disassembly);
#endif

    // Entry point
    spv::Function *spv_func_main = b.makeEntryPoint(entry_point_name.c_str());
    spv::Function *end_hook_func = nullptr;
    spv::Function *begin_hook_func = nullptr;

    std::vector<spv::Id> empty_args;

    if (translation_state.is_vulkan && !features.enable_memory_mapping)
        // core in spv 1.3
        b.addExtension("SPV_KHR_storage_buffer_storage_class");

    // Lock/unlock and read texel for shader interlock. Texture barrier will have glTextureBarrier() called so we don't
    // have to worry too much. Texture barrier will not be accurate and may be broken though.
    if (program_type == SceGxmProgramType::Fragment) {
        // in Vulkan, the coordinate (-1,-1) is in the top-left quadrant whereas it is in the bottom left quadrant in opengl
        if (translation_state.is_vulkan)
            b.addExecutionMode(spv_func_main, spv::ExecutionModeOriginUpperLeft);
        else
            b.addExecutionMode(spv_func_main, spv::ExecutionModeOriginLowerLeft);

        if (program.is_frag_color_used() && features.should_use_shader_interlock()) {
            b.addExecutionMode(spv_func_main, spv::ExecutionModeSampleInterlockOrderedEXT);
            b.addExecutionMode(spv_func_main, spv::ExecutionModeEarlyFragmentTests);
            b.addExtension("SPV_EXT_fragment_shader_interlock");
            b.addCapability(spv::CapabilityFragmentShaderSampleInterlockEXT);

            b.createNoResultOp(spv::OpBeginInvocationInterlockEXT);
        }
    }

    // Generate parameters
    SpirvShaderParameters parameters = create_parameters(b, program, utils, features, translation_state, program_type, texture_queries);

    if (!translation_state.is_maskupdate) {
        if (program.is_fragment()) {
            if (!translation_state.is_vulkan)
                begin_hook_func = make_frag_initialize_function(b, translation_state);
            else if (features.fragment_depth_clip && translation_state.frag_coord_id != spv::NoResult)
                begin_hook_func = make_frag_depth_clip_function(b, translation_state);

            end_hook_func = make_frag_finalize_function(b, parameters, program, utils, features, translation_state);
        } else {
            end_hook_func = make_vert_finalize_function(b, parameters, program, utils, features, translation_state);
        }

        // DOA5 black clothes root cause
        spv::Id iterator_mask_u = spv::NoResult;
        if (program.is_fragment() && translation_state.render_info_id != spv::NoResult) {
            const spv::Id mask_ptr = utils::create_access_chain(b, spv::StorageClassUniform, translation_state.render_info_id, { b.makeIntConstant(FRAG_UNIFORM_iterator_written_mask) });
            iterator_mask_u = b.createUnaryOp(spv::OpConvertFToU, b.makeUintType(32), b.createLoad(mask_ptr, spv::NoPrecision));
        }
        for (auto &var_to_reg : translation_state.var_to_regs) {
            if (var_to_reg.pull.active)
                emit_pulled_attribute(b, parameters, utils, translation_state, var_to_reg);
            spv::Id source = var_to_reg.var;
            if (program.is_fragment() && iterator_mask_u != spv::NoResult && var_to_reg.location >= 0 && var_to_reg.location < 24) {
                const spv::Id u32 = b.makeUintType(32);
                const spv::Id f32 = b.makeFloatType(32);
                const spv::Id v4 = b.makeVectorType(f32, 4);
                const spv::Id bool_t = b.makeBoolType();
                const spv::Id loaded = b.createLoad(var_to_reg.var, spv::NoPrecision);
                const spv::Id bit = b.createBinOp(spv::OpBitwiseAnd, u32, iterator_mask_u, b.makeUintConstant(1u << var_to_reg.location));
                const spv::Id written = b.createBinOp(spv::OpINotEqual, bool_t, bit, b.makeUintConstant(0));
                const spv::Id written_v4 = b.createCompositeConstruct(b.makeVectorType(bool_t, 4), { written, written, written, written });
                const spv::Id zero_c = b.makeFloatConstant(0.0f);
                const spv::Id fallback = b.makeCompositeConstant(v4, { zero_c, zero_c, zero_c, b.makeFloatConstant(1.0f) });
                source = b.createTriOp(spv::OpSelect, v4, written_v4, loaded, fallback);
            }
            create_input_variable(b, parameters, utils, features, translation_state, "", var_to_reg.pa ? RegisterBank::PRIMATTR : RegisterBank::SECATTR, var_to_reg.offset, spv::NoResult, var_to_reg.size, source, var_to_reg.dtype, var_to_reg.convert_to_float);
        }

        // Initialize vertex output to 0
        if (program.is_vertex()) {
            spv::Id v4 = b.makeVectorType(b.makeFloatType(32), 4);
            spv::Id rezero = b.makeFloatConstant(0.0f);
            spv::Id rezero_v = b.makeCompositeConstant(v4, { rezero, rezero, rezero, rezero });
            // This fixed-size bank does not need a GPU loop. Stock Adreno
            // crashes compiling some shaders (NFS's first 3D scene) when its
            // private output array is initialized through a dynamic index.
            for (int i = 0; i < REG_O_COUNT / 4; ++i) {
                spv::Id dest = utils::create_access_chain(b, spv::StorageClassPrivate, parameters.outs, { b.makeIntConstant(i) });
                b.createStore(rezero_v, dest);
            }
        }

        generate_shader_body(b, parameters, program, features, utils, begin_hook_func, end_hook_func, texture_queries, translation_state.render_info_id, spv_func_main, translation_state.interfaces, translation_state.usse_stats);
        translation_state.usse_stats.buffer_store_count = utils.buffer_store_count;
        // A shader that writes the container must not declare it NonWritable (see UsseTranslationStats::buffer_store_count). The read-only
        // declaration stays for every other shader so the driver can keep treating it as a constant buffer.
        if (parameters.buffer_container && utils.buffer_store_count == 0)
            b.addDecoration(parameters.buffer_container, spv::DecorationNonWritable);
    } else {
        generate_update_mask_body(b, translation_state);
    }
    b.leaveFunction();

    // Add entry point to Builder
    auto entrypoint = b.addEntryPoint(execution_model, spv_func_main, entry_point_name.c_str());
    for (auto &i : translation_state.interfaces) {
        entrypoint->addIdOperand(i);
    }

#ifndef NDEBUG
    auto spirv_log = spv_logger.getAllMessages();
    if (!spirv_log.empty())
        LOG_ERROR("SPIR-V Error:\n{}", spirv_log);
#endif

#ifndef NDEBUG
    if (disassembly_scope.dump) {
        dumper("dsm", disassembly_scope.dump->str());
    }
#endif

    b.dump(spirv);

#ifndef NDEBUG
    if (LOG_SHADER_CODE || force_shader_debug) {
        std::string spirv_dump;
        spirv_disasm_print(spirv, &spirv_dump);
        if (dumper) {
            dumper("spv", spirv_dump);
        }
    }

    if (DUMP_SPIRV_BINARIES) {
        // TODO: use base path host var
        std::ofstream spirv_dump(shader_hash + ".spv", std::ios::binary);
        spirv_dump.write((char *)&spirv, spirv.size() * sizeof(uint32_t));
        spirv_dump.close();
    }
#endif

    return spirv;
}

static std::string convert_spirv_to_glsl(const std::string &shader_name, SpirvCode &spirv_binary, const FeatureState &features, TranslationState &translation_state) {
    spirv_cross::CompilerGLSL glsl(std::move(spirv_binary));

    spirv_cross::CompilerGLSL::Options options;

#ifdef __ANDROID__
    options.fragment.default_float_precision = options.Highp;
    options.version = 320;
    options.es = true;
#else
    options.version = 430;
    options.es = false;
    options.enable_420pack_extension = true;
#endif

    // TODO: this might be needed in the future
    // options.vertex.flip_vert_y = true;

    glsl.set_common_options(options);
    glsl.add_header_line("// Shader Name: " + shader_name);

    if (features.direct_fragcolor && translation_state.last_frag_data_id != spv::NoResult) {
        // The first 0 is the input attachment index, which we specified as 0 for last_frag_data
        // the second 0 is the color location, we want what is gl_LastFragData[0]
        glsl.remap_ext_framebuffer_fetch(0, 0, true);
    }

    if (translation_state.frag_coord_id != spv::NoResult) {
        glsl.set_remapped_variable_state(translation_state.frag_coord_id, true);
    }
    if (features.support_shader_interlock) {
        glsl.require_extension("GL_ARB_fragment_shader_interlock");
    }
    // Compile to GLSL, ready to give to GL driver.
    std::string source = glsl.compile();
    return source;
}

// ***********************
// * Functions (utility) *
// ***********************

void spirv_disasm_print(const usse::SpirvCode &spirv_binary, std::string *spirv_dump) {
    std::stringstream spirv_disasm;
    spv::Disassemble(spirv_disasm, spirv_binary);

    if (spirv_dump) {
        *spirv_dump = spirv_disasm.str();
    }

    LOG_DEBUG("SPIR-V Disassembly:\n{}", spirv_dump ? *spirv_dump : spirv_disasm.str());
}

static spv::ImageFormat translate_color_format(const SceGxmColorBaseFormat format) {
    switch (format) {
    case SCE_GXM_COLOR_BASE_FORMAT_U8U8U8U8:
        return spv::ImageFormat::ImageFormatRgba8;

    case SCE_GXM_COLOR_BASE_FORMAT_S8S8S8S8:
        return spv::ImageFormat::ImageFormatRgba8Snorm;

    case SCE_GXM_COLOR_BASE_FORMAT_F16F16F16F16:
        return spv::ImageFormat::ImageFormatRgba16f;

    case SCE_GXM_COLOR_BASE_FORMAT_U2U10U10U10:
        return spv::ImageFormat::ImageFormatRgb10A2;

    case SCE_GXM_COLOR_BASE_FORMAT_F11F11F10:
        return spv::ImageFormat::ImageFormatR11fG11fB10f;

    case SCE_GXM_COLOR_BASE_FORMAT_F32F32:
        return spv::ImageFormat::ImageFormatRg32f;

    default:
        return spv::ImageFormat::ImageFormatRgba8;
    }
}

// ***************************
// * Functions (exposed API) *
// ***************************

// Release builds compile the per-instruction decoder logs out: say once per shader that code was dropped.
static void warn_untranslated_usse_once(const std::string &shader_hash, const usse::UsseTranslationStats &stats) {
    static std::mutex warned_mutex;
    static std::set<std::string> warned;
    {
        const std::lock_guard<std::mutex> lock(warned_mutex);
        if (!warned.insert(shader_hash).second)
            return;
    }

    std::string words;
    for (uint32_t i = 0; i < stats.recorded_word_count; ++i)
        words += fmt::format(" {:016x}", stats.recorded_words[i]);
    LOG_WARN("Shader {} lost USSE instructions: {} unmatched, {} unsupported; first words:{}", shader_hash, stats.unmatched_count, stats.unsupported_count, words);
}

GeneratedShader convert_gxp(const SceGxmProgram &program, const std::string &shader_hash, const FeatureState &features, const Target target, const Hints &hints, bool maskupdate,
    bool force_shader_debug, const std::function<bool(const std::string &ext, const std::string &dump)> &dumper, bool dump_disassembly) {
    TranslationState translation_state;
    translation_state.is_fragment = program.is_fragment();
    translation_state.is_maskupdate = maskupdate;
    translation_state.is_target_glsl = (target == Target::GLSLOpenGL);
    translation_state.is_vulkan = (target == Target::SpirVVulkan);
    translation_state.hints = &hints;

    if (!features.support_unknown_format) {
        // take the color format of the current surface, hoping the shader is not used on two surfaces with different formats (this should be the case)
        translation_state.image_storage_format = translate_color_format(gxm::get_base_format(hints.color_format));
    }

    GeneratedShader shader{};
    shader.spirv = convert_gxp_to_spirv_impl(program, shader_hash, features, translation_state, force_shader_debug, dumper, dump_disassembly);
    shader.usse_stats = translation_state.usse_stats;
    if (shader.usse_stats.total() != 0)
        warn_untranslated_usse_once(shader_hash, shader.usse_stats);

    if (translation_state.is_target_glsl) {
        // also generate the glsl file
        // this destroys shader.spirv
        shader.glsl = convert_spirv_to_glsl(shader_hash, shader.spirv, features, translation_state);

#ifndef NDEBUG
        if (LOG_SHADER_CODE || force_shader_debug) {
            LOG_INFO("Generated GLSL:\n{}", shader.glsl);
        }
#endif

        if (dumper) {
            if (program.is_fragment()) {
                dumper("frag", shader.glsl);
            } else {
                dumper("vert", shader.glsl);
            }
        }
    }

    return shader;
}

void convert_gxp_to_glsl_from_filepath(const std::string &shader_filepath_utf8) {
    std::vector<char> gxp_program(0);
    fs::path shader_filepath_str = fs_utils::utf8_to_path(shader_filepath_utf8);
    if (!fs_utils::read_data(shader_filepath_str, gxp_program))
        return;

    // match what a real Vulkan device gives us, otherwise the offline dump never exercises the clip paths
    FeatureState features{
        .support_shader_interlock = true,
        .direct_fragcolor = false
    };
    features.support_clip_distance = true;
    features.support_gxm_clip_planes = true;

    // use some default hints because we don't have them available
    Hints hints{
        .attributes = nullptr,
        .color_format = SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR,
    };
    std::fill_n(hints.vertex_textures, SCE_GXM_MAX_TEXTURE_UNITS, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);
    std::fill_n(hints.fragment_textures, SCE_GXM_MAX_TEXTURE_UNITS, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR);

    convert_gxp(*reinterpret_cast<SceGxmProgram *>(gxp_program.data()), shader_filepath_str.filename().string(), features, shader::Target::GLSLOpenGL, hints, false, true);

    FeatureState vk_features = features;
    vk_features.enable_memory_mapping = true;
    const GeneratedShader vk_shader = convert_gxp(*reinterpret_cast<SceGxmProgram *>(gxp_program.data()), shader_filepath_str.filename().string(), vk_features, shader::Target::SpirVVulkan, hints, false, false);
    if (!vk_shader.spirv.empty()) {
        fs::path spv_path = shader_filepath_str;
        spv_path.replace_extension(".vk.spv");
        fs::ofstream spv_file(spv_path, std::ios::binary);
        if (spv_file) {
            spv_file.write(reinterpret_cast<const char *>(vk_shader.spirv.data()), static_cast<std::streamsize>(vk_shader.spirv.size() * sizeof(uint32_t)));
            spv_file.close();
            LOG_INFO("Wrote Vulkan SPIR-V to {} ({} words) - check it with: spirv-val --target-env vulkan1.1 <file>", spv_path.string(), vk_shader.spirv.size());
        } else {
            LOG_ERROR("Could not write {}", spv_path.string());
        }
    }
}

} // namespace shader
