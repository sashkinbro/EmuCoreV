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

#include <shader/spirv_recompiler.h>
#include <shader/usse_constant_table.h>
#include <shader/usse_program_analyzer.h>
#include <shader/usse_utilities.h>

#include <util/float_to_half.h>
#include <util/log.h>

#include <SPIRV/GLSL.std.450.h>
#include <features/state.h>

#include <algorithm>
#include <bit>
#include <bitset>
#include <cmath>
#include <limits>
#include <optional>

namespace shader::usse::utils {

static spv::Id get_correspond_constant_with_channel(spv::Builder &b, shader::usse::SwizzleChannel swizz) {
    switch (swizz) {
    case shader::usse::SwizzleChannel::C_0: {
        return b.makeFloatConstant(0.0f);
    }

    case shader::usse::SwizzleChannel::C_1: {
        return b.makeFloatConstant(1.0f);
    }

    case shader::usse::SwizzleChannel::C_2: {
        return b.makeFloatConstant(2.0f);
    }

    case shader::usse::SwizzleChannel::C_H: {
        return b.makeFloatConstant(0.5f);
    }

    default:
        break;
    }

    return spv::NoResult;
}

spv::Id finalize(spv::Builder &b, spv::Id first, spv::Id second, const Swizzle4 swizz, spv::Id offset, const Imm4 dest_mask, const bool odd_offset, const bool any_offset) {
    if (first == spv::NoResult || second == spv::NoResult) {
        return spv::NoResult;
    }

    std::vector<spv::Id> ops;

    spv::Id target_type = utils::unwrap_type(b, b.getTypeId(first));

    const auto first_comp_count = b.getNumComponents(first);

    const bool offset_is_const = b.isConstant(offset);
    const int offset_value = offset_is_const ? b.getConstantScalar(offset) : 0;
    if (offset_is_const && (offset_value % 4 == 0) && is_default(swizz, 4) && dest_mask == 0b1111 && b.getNumComponents(first) == 4) {
        return first;
    }

    const spv::Id i32 = b.makeIntType(32);
    // An index register that counts pairs of floats leaves an offset known to be even or odd (odd_offset), and all that is left
    // to find out is which half of the first vector it starts in. One that counts single floats can point anywhere (any_offset)
    spv::Id upper_half = spv::NoResult;
    if (!offset_is_const && !any_offset)
        upper_half = b.createBinOp(spv::OpINotEqual, b.makeBoolType(), b.createBinOp(spv::OpBitwiseAnd, i32, offset, b.makeIntConstant(2)), b.makeIntConstant(0));

    // Try to plant a composite construct
    for (auto i = 0; i < 4; i++) {
        if (dest_mask & (1 << i)) {
            if ((int)swizz[i] >= (int)SwizzleChannel::C_0) {
                ops.push_back(get_correspond_constant_with_channel(b, swizz[i]));
            } else if (offset_is_const) {
                int access_offset = offset_value % 4 + (int)swizz[i] - (int)SwizzleChannel::C_X;
                spv::Id access_base = first;

                if (access_offset >= first_comp_count) {
                    access_offset -= first_comp_count;
                    access_base = second;
                }

                if (!b.isScalar(access_base)) {
                    ops.push_back(b.createOp(spv::OpVectorExtractDynamic, target_type, { access_base, b.makeIntConstant(access_offset) }));
                } else {
                    ops.push_back(access_base);
                }
            } else {
                if (first_comp_count != 4) {
                    LOG_ERROR("Unhandled non-const offset without a vec4 entry");
                    return spv::NoResult;
                }
                if (any_offset) {
                    const int channel = (int)swizz[i] - (int)SwizzleChannel::C_X;
                    const spv::Id at = b.createBinOp(spv::OpBitwiseAnd, i32, channel ? b.createBinOp(spv::OpIAdd, i32, offset, b.makeIntConstant(channel)) : offset, b.makeIntConstant(3));
                    const spv::Id in_first = b.createOp(spv::OpVectorExtractDynamic, target_type, { first, at });
                    if (channel == 0) {
                        ops.push_back(in_first);
                        continue;
                    }
                    const spv::Id in_second = b.createOp(spv::OpVectorExtractDynamic, target_type, { second, at });
                    ops.push_back(b.createOp(spv::OpSelect, target_type, { b.createBinOp(spv::OpSGreaterThanEqual, b.makeBoolType(), at, b.makeIntConstant(channel)), in_first, in_second }));
                    continue;
                }
                const int place = (int)swizz[i] - (int)SwizzleChannel::C_X + (odd_offset ? 1 : 0);
                const auto float_at = [&](const int at) {
                    return b.createOp(spv::OpVectorExtractDynamic, target_type, { at < 4 ? first : second, b.makeIntConstant(at & 3) });
                };
                const spv::Id if_upper = float_at(place + 2);
                const spv::Id if_lower = float_at(place);
                ops.push_back(b.createOp(spv::OpSelect, target_type, { upper_half, if_upper, if_lower }));
            }
        }
    }

    if (ops.size() == 1) {
        return ops[0];
    }

    return b.createCompositeConstruct(b.makeVectorType(target_type, static_cast<int>(ops.size())), ops);
}

size_t dest_mask_to_comp_count(shader::usse::Imm4 dest_mask) {
    std::bitset<4> bs(dest_mask);
    const auto bit_count = bs.count();
    assert(bit_count <= 4 && bit_count > 0);
    return bit_count;
}

spv::Id create_access_chain(spv::Builder &b, const spv::StorageClass storage_class, const spv::Id base, const std::vector<spv::Id> &offsets) {
    spv::Builder::AccessChain access_chain{};
    access_chain.base = base;
    access_chain.indexChain = offsets;
    b.setAccessChain(access_chain);
    return b.createAccessChain(storage_class, base, offsets);
}

// The GLOBAL bank is created on first use so shaders that never touch it do not carry the variable.
static void ensure_global_bank(spv::Builder &b, const shader::usse::SpirvShaderParameters &params) {
    if (params.globals)
        return;

    const spv::Id f32_v4_type = b.makeVectorType(b.makeFloatType(32), 4);
    const spv::Id arr_type = b.makeArrayType(f32_v4_type, b.makeIntConstant(GLOBAL_REG_COUNT / 4), 0);
    params.globals = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, arr_type, "g", b.makeNullConstant(arr_type));
}

static const SpirvVarRegBank *get_reg_bank(const shader::usse::SpirvShaderParameters &params, shader::usse::RegisterBank reg_bank) {
    switch (reg_bank) {
    case RegisterBank::GLOBAL:
        return params.globals ? &params.globals : nullptr;
    case RegisterBank::PRIMATTR:
        return &params.ins;
    case RegisterBank::SECATTR:
        return &params.uniforms;
    case RegisterBank::OUTPUT:
        return &params.outs;
    case RegisterBank::TEMP:
        return &params.temps;
    case RegisterBank::FPINTERNAL:
        return &params.internals;
    case RegisterBank::PREDICATE:
        return &params.predicates;
    case RegisterBank::INDEX:
        return &params.indexes;
    default:
        // LOG_WARN("Reg bank {} unsupported", static_cast<uint8_t>(reg_bank));
        return nullptr;
    }
}

static spv::Function *make_fx10_unpack_func(spv::Builder &b, const SpirvUtilFunctions &utils, const FeatureState &features) {
    std::vector<std::vector<spv::Decoration>> decorations;

    spv::Block *fx10_unpack_func_block;
    spv::Block *last_build_point = b.getBuildPoint();

    spv::Id type_i32 = b.makeIntType(32);
    spv::Id ivec3 = b.makeVectorType(type_i32, 3);
    spv::Id uvec3 = b.makeVectorType(b.makeUintType(32), 3);
    spv::Id type_f32 = b.makeFloatType(32);
    spv::Id type_f32_v3 = b.makeVectorType(type_f32, 3);

    spv::Function *fx10_unpack_func = b.makeFunctionEntry(
        spv::NoPrecision, type_f32_v3, "unpack3xFX10", spv::LinkageTypeMax, { type_f32 },
        decorations, &fx10_unpack_func_block);
    b.setupFunctionDebugInfo(fx10_unpack_func, "unpack3xFX10", { type_f32 }, { "to_unpack" });
    fx10_unpack_func->setReturnPrecision(spv::DecorationRelaxedPrecision);

    spv::Id extracted = fx10_unpack_func->getParamId(0);

    // Cast to int first
    extracted = b.createUnaryOp(spv::OpBitcast, type_i32, extracted);
    spv::Id vec = b.createCompositeConstruct(ivec3, { extracted, extracted, extracted });

    // vec = vec >> uvec3(0,10,20);
    // note: note entirely sure, I really hope the layout is the same as in a 32-bit little-endian integer
    const spv::Id shift_amount = b.makeCompositeConstant(uvec3, { b.makeUintConstant(0), b.makeUintConstant(10), b.makeUintConstant(20) });
    vec = b.createBinOp(spv::OpShiftRightLogical, ivec3, vec, shift_amount);

    // sign-extend the 10-bit integer:
    // vec <<= 22 (logical)
    // vec >>= 22 (arithmetic)
    spv::Id extend_amount = b.makeUintConstant(22);
    extend_amount = b.makeCompositeConstant(uvec3, { extend_amount, extend_amount, extend_amount });
    vec = b.createBinOp(spv::OpShiftLeftLogical, ivec3, vec, extend_amount);
    vec = b.createBinOp(spv::OpShiftRightArithmetic, ivec3, vec, extend_amount);

    // normalize it
    vec = convert_to_float(b, utils, vec, DataType::C10, true);

    b.makeReturn(false, vec);
    b.setBuildPoint(last_build_point);

    return fx10_unpack_func;
}

static spv::Id create_constant_vector_or_scalar(spv::Builder &b, spv::Id constant, int comp_count) {
    if (comp_count == 1) {
        return constant;
    }
    std::vector<spv::Id> oprs(comp_count, constant);
    return b.createCompositeConstruct(b.makeVectorType(b.getTypeId(constant), comp_count), oprs);
}

static spv::Function *make_fx10_pack_func(spv::Builder &b, const SpirvUtilFunctions &utils, const FeatureState &features) {
    std::vector<std::vector<spv::Decoration>> decorations;

    spv::Block *fx10_pack_func_block;
    spv::Block *last_build_point = b.getBuildPoint();

    // Basic types
    spv::Id type_u32 = b.makeUintType(32);
    spv::Id type_f32 = b.makeFloatType(32);

    // FX10 packs 3 signed 10-bit components into a single 32-bit value.
    spv::Id vec3_u32 = b.makeVectorType(type_u32, 3);
    spv::Id vec3_f32 = b.makeVectorType(type_f32, 3);

    // Create function entry: float pack3xFX10(vec3 to_pack)
    spv::Function *fx10_pack_func = b.makeFunctionEntry(
        spv::NoPrecision, type_f32, "pack3xFX10", spv::LinkageTypeMax, { vec3_f32 },
        decorations, &fx10_pack_func_block);
    b.setupFunctionDebugInfo(fx10_pack_func, "pack3xFX10", { vec3_f32 }, { "to_pack" });

    // Get function parameter id (input vector)
    spv::Id extracted = fx10_pack_func->getParamId(0);

    // Clamp input float vector to range [-2.0, 2.0]
    // This ensures values fit in signed 10-bit FX10 format range
    spv::Id min_val = create_constant_vector_or_scalar(b, b.makeFloatConstant(-2.f), 3);
    spv::Id max_val = create_constant_vector_or_scalar(b, b.makeFloatConstant(2.f), 3);
    spv::Id clamped = b.createBuiltinCall(vec3_f32, utils.std_builtins, GLSLstd450FClamp, { extracted, min_val, max_val });

    // Convert clamped float vector to signed 10-bit integer vector (normalized)
    spv::Id int_vec = convert_to_int(b, utils, clamped, DataType::C10, true);

    // Bitcast int vector to unsigned vector for safe bitwise operations
    spv::Id int_vec_u = b.createUnaryOp(spv::OpBitcast, vec3_u32, int_vec);

    // Create 10-bit mask (0x3FF) for each vector component
    spv::Id mask_10bits = b.makeCompositeConstant(vec3_u32,
        { b.makeUintConstant(0x3FF), b.makeUintConstant(0x3FF), b.makeUintConstant(0x3FF) });

    // Mask out only the lowest 10 bits for each component
    int_vec_u = b.createBinOp(spv::OpBitwiseAnd, vec3_u32, int_vec_u, mask_10bits);

    // Shift each component by (0, 10, 20) bits to pack into a single 32-bit uint
    spv::Id shifts = b.makeCompositeConstant(vec3_u32,
        { b.makeUintConstant(0), b.makeUintConstant(10), b.makeUintConstant(20) });
    int_vec_u = b.createBinOp(spv::OpShiftLeftLogical, vec3_u32, int_vec_u, shifts);

    // Combine all 3 components into a single uint using bitwise OR
    spv::Id packed = b.createCompositeExtract(int_vec_u, type_u32, 0);
    for (int i = 1; i < 3; ++i) {
        spv::Id comp = b.createCompositeExtract(int_vec_u, type_u32, i);
        packed = b.createBinOp(spv::OpBitwiseOr, type_u32, packed, comp);
    }

    // Bitcast the packed uint into a float (bitwise equivalent)
    packed = b.createUnaryOp(spv::OpBitcast, type_f32, packed);

    // Return the packed float
    b.makeReturn(false, packed);

    // Restore previous build point
    b.setBuildPoint(last_build_point);

    return fx10_pack_func;
}

static int get_packed_component_count(const DataType type) {
    if (type == DataType::C10)
        return 3;
    else
        return static_cast<int>(4 / get_data_type_size(type));
}

static spv::Function *make_unpack_func(spv::Builder &b, const FeatureState &features, DataType source_type) {
    std::vector<std::vector<spv::Decoration>> decorations;

    spv::Block *unpack_func_block;
    spv::Block *last_build_point = b.getBuildPoint();

    spv::Id type_f32 = b.makeFloatType(32);
    spv::Id type_i32 = b.makeIntType(32);
    spv::Id type_ui32 = b.makeUintType(32);

    std::string func_name;
    spv::Id output_type;
    int comp_count;
    bool is_signed;

    switch (source_type) {
    case DataType::UINT16: {
        func_name = "unpack2xU16";
        output_type = b.makeVectorType(type_ui32, 2);
        comp_count = 2;
        is_signed = false;
        break;
    }
    case DataType::INT16: {
        func_name = "unpack2xS16";
        output_type = b.makeVectorType(type_i32, 2);
        comp_count = 2;
        is_signed = true;
        break;
    }
    case DataType::UINT8: {
        func_name = "unpack4xU8";
        output_type = b.makeVectorType(type_ui32, 4);
        comp_count = 4;
        is_signed = false;
        break;
    }
    case DataType::INT8: {
        func_name = "unpack4xS8";
        output_type = b.makeVectorType(type_i32, 4);
        comp_count = 4;
        is_signed = true;
        break;
    }
    default:
        assert(false);
        return nullptr;
    }

    spv::Function *unpack_func = b.makeFunctionEntry(
        spv::NoPrecision, output_type, func_name.c_str(), spv::LinkageTypeMax, { type_f32 },
        decorations, &unpack_func_block);
    b.setupFunctionDebugInfo(unpack_func, func_name.c_str(), { type_f32 }, { "to_unpack" });
    unpack_func->setReturnPrecision(spv::DecorationRelaxedPrecision);
    spv::Id extracted = unpack_func->getParamId(0);

    const spv::Id result_type = is_signed ? type_i32 : type_ui32;
    extracted = b.createUnaryOp(spv::OpBitcast, result_type, extracted);

    const auto comp_bits = 32 / comp_count;
    spv::Id comp_bits_val = b.makeUintConstant(comp_bits);

    std::vector<spv::Id> comps;
    for (int i = 0; i < comp_count; ++i) {
        const spv::Op op = is_signed ? spv::OpBitFieldSExtract : spv::OpBitFieldUExtract;
        spv::Id comp = b.createTriOp(op, result_type, extracted, b.makeUintConstant(comp_bits * i), comp_bits_val);

        comps.push_back(comp);
    }

    auto output = b.createCompositeConstruct(output_type, comps);

    b.makeReturn(false, output);
    b.setBuildPoint(last_build_point);

    return unpack_func;
}

static spv::Function *make_pack_func(spv::Builder &b, const FeatureState &features, DataType source_type) {
    std::vector<std::vector<spv::Decoration>> decorations;

    spv::Block *pack_func_block;
    spv::Block *last_build_point = b.getBuildPoint();

    spv::Id type_ui32 = b.makeUintType(32);
    spv::Id type_i32 = b.makeIntType(32);
    spv::Id type_f32 = b.makeFloatType(32);

    std::string func_name;
    spv::Id input_type;
    int comp_count;
    bool is_signed;

    switch (source_type) {
    case DataType::UINT16: {
        func_name = "pack2xU16";
        input_type = b.makeVectorType(type_ui32, 2);
        comp_count = 2;
        is_signed = false;
        break;
    }
    case DataType::INT16: {
        func_name = "pack2xS16";
        input_type = b.makeVectorType(type_i32, 2);
        comp_count = 2;
        is_signed = true;
        break;
    }
    case DataType::UINT8: {
        func_name = "pack4xU8";
        input_type = b.makeVectorType(type_ui32, 4);
        comp_count = 4;
        is_signed = false;
        break;
    }
    case DataType::INT8: {
        func_name = "pack4xS8";
        input_type = b.makeVectorType(type_i32, 4);
        comp_count = 4;
        is_signed = true;
        break;
    }
    default:
        assert(false);
        return nullptr;
    }

    spv::Function *pack_func = b.makeFunctionEntry(
        spv::NoPrecision, type_f32, func_name.c_str(), spv::LinkageTypeMax, { input_type },
        decorations, &pack_func_block);
    b.setupFunctionDebugInfo(pack_func, func_name.c_str(), { input_type }, { "to_pack" });

    pack_func->addParamPrecision(0, spv::DecorationRelaxedPrecision);
    spv::Id extracted = pack_func->getParamId(0);
    const int comp_bits = 32 / comp_count;

    const spv::Id comp_type = b.getContainedTypeId(input_type);

    spv::Id output = b.makeUintConstant(0);
    for (int i = 0; i < comp_count; ++i) {
        spv::Id comp = b.createBinOp(spv::OpVectorExtractDynamic, comp_type, extracted, b.makeIntConstant(i));

        if (is_signed)
            comp = b.createUnaryOp(spv::OpBitcast, type_ui32, comp);

        output = b.createOp(spv::OpBitFieldInsert, type_ui32, { output, comp, b.makeIntConstant(comp_bits * i), b.makeIntConstant(comp_bits) });
    }

    output = b.createUnaryOp(spv::OpBitcast, type_f32, output);

    b.makeReturn(false, output);
    b.setBuildPoint(last_build_point);

    return pack_func;
}

static spv::Function *make_f16_unpack_func(spv::Builder &b, const SpirvUtilFunctions &utils, const FeatureState &features) {
    std::vector<std::vector<spv::Decoration>> decorations;

    spv::Block *f16_unpack_func_block;
    spv::Block *last_build_point = b.getBuildPoint();

    spv::Id type_ui32 = b.makeUintType(32);
    spv::Id type_f32 = b.makeFloatType(32);
    spv::Id type_f32_v2 = b.makeVectorType(type_f32, 2);

    spv::Function *f16_unpack_func = b.makeFunctionEntry(
        spv::NoPrecision, type_f32_v2, "unpack2xF16", spv::LinkageTypeMax, { type_f32 },
        decorations, &f16_unpack_func_block);
    b.setupFunctionDebugInfo(f16_unpack_func, "unpack2xF16", { type_f32 }, { "to_unpack" });
    f16_unpack_func->setReturnPrecision(spv::DecorationRelaxedPrecision);

    spv::Id extracted = f16_unpack_func->getParamId(0);

    extracted = b.createUnaryOp(spv::OpBitcast, type_ui32, extracted);
    extracted = b.createBuiltinCall(type_f32_v2, utils.std_builtins, GLSLstd450UnpackHalf2x16, { extracted });

    b.makeReturn(false, extracted);
    b.setBuildPoint(last_build_point);

    return f16_unpack_func;
}

static spv::Function *make_f16_pack_func(spv::Builder &b, const SpirvUtilFunctions &utils, const FeatureState &features) {
    std::vector<std::vector<spv::Decoration>> decorations;

    spv::Block *f16_pack_func_block;
    spv::Block *last_build_point = b.getBuildPoint();

    spv::Id type_ui32 = b.makeUintType(32);
    spv::Id type_f32 = b.makeFloatType(32);
    spv::Id type_f32_v2 = b.makeVectorType(type_f32, 2);

    spv::Function *f16_pack_func = b.makeFunctionEntry(
        spv::NoPrecision, type_f32, "pack2xF16", spv::LinkageTypeMax, { type_f32_v2 },
        decorations, &f16_pack_func_block);
    b.setupFunctionDebugInfo(f16_pack_func, "pack2xF16", { type_f32_v2 }, { "to_pack" });

    f16_pack_func->addParamPrecision(0, spv::DecorationRelaxedPrecision);
    spv::Id extracted = f16_pack_func->getParamId(0);

    // saturate rather than overflow to Inf
    const spv::Id half_max = b.makeFloatConstant(65504.0f);
    const spv::Id half_min = b.makeFloatConstant(-65504.0f);
    const spv::Id saturated = b.createBuiltinCall(type_f32_v2, utils.std_builtins, GLSLstd450FClamp,
        { extracted, b.makeCompositeConstant(type_f32_v2, { half_min, half_min }), b.makeCompositeConstant(type_f32_v2, { half_max, half_max }) });
    const spv::Id is_nan = b.createUnaryOp(spv::OpIsNan, b.makeVectorType(b.makeBoolType(), 2), extracted);
    extracted = b.createTriOp(spv::OpSelect, type_f32_v2, is_nan, extracted, saturated);

    // use packHalf2x16
    extracted = b.createBuiltinCall(type_ui32, utils.std_builtins, GLSLstd450PackHalf2x16, { extracted });
    extracted = b.createUnaryOp(spv::OpBitcast, type_f32, extracted);

    b.makeReturn(false, extracted);
    b.setBuildPoint(last_build_point);

    return f16_pack_func;
}

// fetchMemory(int addr): the 32-bit word at a byte address of the combined container; an address no buffer covers reads as zero.
// The address can be unaligned: the word is put together from the two it touches (little endian, the inverse of storeMemory).
static spv::Function *make_fetch_memory_func(spv::Builder &b, const SpirvShaderParameters &params) {
    const spv::Id type_f32 = b.makeFloatType(32);
    const spv::Id type_u32 = b.makeUintType(32);
    const spv::Id type_i32 = b.makeIntType(32);
    const spv::Id type_bool = b.makeBoolType();
    const auto i32 = [&](const int value) { return b.makeIntConstant(value); };

    spv::Block *func_block;
    spv::Block *last_build_point = b.getBuildPoint();

    spv::Function *fetch_func = b.makeFunctionEntry(spv::NoPrecision, type_f32, "fetchMemory", spv::LinkageTypeMax, { type_i32 },
        {}, &func_block);
    b.setupFunctionDebugInfo(fetch_func, "fetchMemory", { type_i32 }, { "addr" });

    const spv::Id addr = fetch_func->getParamId(0);
    const spv::Id result = b.createVariable(spv::NoPrecision, spv::StorageClassFunction, type_f32, "word");
    b.createStore(b.makeFloatConstant(0.0f), result);

    std::stack<std::unique_ptr<spv::Builder::If>> fetch_stacks;

    for (const auto &[index, buffer_info] : params.buffers) {
        if (!fetch_stacks.empty())
            fetch_stacks.top()->makeBeginElse();

        // one unsigned comparison covers both ends
        const spv::Id local = b.createBinOp(spv::OpISub, type_i32, addr, i32(buffer_info.base));
        const spv::Id in_range = b.createBinOp(spv::OpULessThan, type_bool, b.createUnaryOp(spv::OpBitcast, type_u32, local),
            b.makeUintConstant(static_cast<unsigned int>(buffer_info.size)));
        fetch_stacks.push(std::make_unique<spv::Builder::If>(in_range, spv::SelectionControlMaskNone, b));

        const auto read_word = [&](const spv::Id word) {
            const spv::Id vec_index = b.createBinOp(spv::OpShiftRightArithmetic, type_i32, word, i32(2));
            const spv::Id comp_index = b.createBinOp(spv::OpBitwiseAnd, type_i32, word, i32(3));
            const spv::Id pointer = utils::create_access_chain(b, spv::StorageClassStorageBuffer, params.buffer_container,
                { i32(buffer_info.index_in_container), vec_index, comp_index });
            return b.createUnaryOp(spv::OpBitcast, type_u32, b.createLoad(pointer, spv::NoPrecision));
        };

        // An aligned address reads the same word twice, never the one behind it (which can lie outside of the buffer).
        const spv::Id low = read_word(b.createBinOp(spv::OpShiftRightArithmetic, type_i32, local, i32(2)));
        const spv::Id high = read_word(b.createBinOp(spv::OpShiftRightArithmetic, type_i32, b.createBinOp(spv::OpIAdd, type_i32, local, i32(3)), i32(2)));
        const spv::Id shift = b.createBinOp(spv::OpShiftLeftLogical, type_i32, b.createBinOp(spv::OpBitwiseAnd, type_i32, local, i32(3)), i32(3));

        // high << (32 - shift) in two steps: a shift by 32 is undefined, and an aligned address must take nothing from it
        const spv::Id low_part = b.createBinOp(spv::OpShiftRightLogical, type_u32, low, shift);
        const spv::Id high_part = b.createBinOp(spv::OpShiftLeftLogical, type_u32, b.createBinOp(spv::OpShiftLeftLogical, type_u32, high, i32(1)),
            b.createBinOp(spv::OpBitwiseXor, type_i32, shift, i32(31)));
        b.createStore(b.createUnaryOp(spv::OpBitcast, type_f32, b.createBinOp(spv::OpBitwiseOr, type_u32, low_part, high_part)), result);
    }

    while (!fetch_stacks.empty()) {
        fetch_stacks.top()->makeEndIf();
        fetch_stacks.pop();
    }

    b.makeReturn(false, b.createLoad(result, spv::NoPrecision));
    b.setBuildPoint(last_build_point);

    return fetch_func;
}

spv::Id fetch_memory(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, spv::Id addr) {
    if (!utils.fetch_memory) {
        utils.fetch_memory = make_fetch_memory_func(b, params);
    }

    return b.createFunctionCall(utils.fetch_memory, { addr });
}

// storeMemory(int addr, uint value, int bits). Inverse of fetchMemory: the address is a byte address in the combined container, the
// element can be unaligned, so the affected words are read-modified-written. 8/16-bit stores are the same operation with a narrower mask.
// The container elements are floats, the words are moved through bitcasts (bit exact).
// NOT atomic: two invocations writing different bytes of the same word race (the mapped route uses atomics for that, see below). A float
// write-back through the renderer is last-writer-wins anyway.
static spv::Function *make_store_memory_func(spv::Builder &b, const SpirvShaderParameters &params) {
    const spv::Id type_f32 = b.makeFloatType(32);
    const spv::Id type_u32 = b.makeUintType(32);
    const spv::Id type_i32 = b.makeIntType(32);
    const spv::Id type_bool = b.makeBoolType();

    spv::Block *func_block;
    spv::Block *last_build_point = b.getBuildPoint();

    spv::Function *store_func = b.makeFunctionEntry(spv::NoPrecision, b.makeVoidType(), "storeMemory", spv::LinkageTypeMax, { type_i32, type_u32, type_i32 },
        {}, &func_block);
    b.setupFunctionDebugInfo(store_func, "storeMemory", { type_i32, type_u32, type_i32 }, { "addr", "value", "bits" });

    const spv::Id addr = store_func->getParamId(0);
    const spv::Id value = store_func->getParamId(1);
    const spv::Id bits = store_func->getParamId(2);

    const spv::Id all_ones = b.makeUintConstant(0xFFFFFFFFu);
    const spv::Id c32 = b.makeIntConstant(32);

    // mask of the written bits (a shift by 32 is undefined, so 32 bits are selected explicitly)
    const spv::Id is_full = b.createBinOp(spv::OpIEqual, type_bool, bits, c32);
    const spv::Id narrow_mask = b.createBinOp(spv::OpISub, type_u32, b.createBinOp(spv::OpShiftLeftLogical, type_u32, b.makeUintConstant(1), bits), b.makeUintConstant(1));
    const spv::Id vmask = b.createTriOp(spv::OpSelect, type_u32, is_full, all_ones, narrow_mask);
    const spv::Id v = b.createBinOp(spv::OpBitwiseAnd, type_u32, value, vmask);

    std::stack<std::unique_ptr<spv::Builder::If>> store_stacks;

    for (auto &[index, buffer_info] : params.buffers) {
        if (!store_stacks.empty()) {
            store_stacks.top()->makeBeginElse();
        }

        const spv::Id range_begin = b.makeIntConstant(buffer_info.base);
        const spv::Id range_end = b.makeIntConstant(buffer_info.base + buffer_info.size);
        const spv::Id in_range = b.createBinOp(spv::OpLogicalAnd, type_bool, b.createBinOp(spv::OpSGreaterThanEqual, type_bool, addr, range_begin),
            b.createBinOp(spv::OpSLessThan, type_bool, addr, range_end));
        store_stacks.push(std::make_unique<spv::Builder::If>(in_range, spv::SelectionControlMaskNone, b));

        const spv::Id local = b.createBinOp(spv::OpISub, type_i32, addr, range_begin);
        const spv::Id word = b.createBinOp(spv::OpShiftRightArithmetic, type_i32, local, b.makeIntConstant(2));
        const spv::Id shift = b.createUnaryOp(spv::OpBitcast, type_u32, b.createBinOp(spv::OpShiftLeftLogical, type_i32, b.createBinOp(spv::OpBitwiseAnd, type_i32, local, b.makeIntConstant(3)), b.makeIntConstant(3)));

        const auto word_ptr = [&](spv::Id word_index) {
            const spv::Id vec_index = b.createBinOp(spv::OpShiftRightArithmetic, type_i32, word_index, b.makeIntConstant(2));
            const spv::Id comp_index = b.createBinOp(spv::OpBitwiseAnd, type_i32, word_index, b.makeIntConstant(3));
            return utils::create_access_chain(b, spv::StorageClassStorageBuffer, params.buffer_container, { b.makeIntConstant(buffer_info.index_in_container), vec_index, comp_index });
        };
        const auto read_word = [&](spv::Id ptr) { return b.createUnaryOp(spv::OpBitcast, type_u32, b.createLoad(ptr, spv::NoPrecision)); };
        const auto write_word = [&](spv::Id ptr, spv::Id merged) { b.createStore(b.createUnaryOp(spv::OpBitcast, type_f32, merged), ptr); };

        // low word: bits [shift, shift + bits) of the element, clipped at 32
        {
            const spv::Id ptr = word_ptr(word);
            const spv::Id lo_mask = b.createBinOp(spv::OpShiftLeftLogical, type_u32, vmask, shift);
            const spv::Id lo_val = b.createBinOp(spv::OpShiftLeftLogical, type_u32, v, shift);
            const spv::Id kept = b.createBinOp(spv::OpBitwiseAnd, type_u32, read_word(ptr), b.createUnaryOp(spv::OpNot, type_u32, lo_mask));
            write_word(ptr, b.createBinOp(spv::OpBitwiseOr, type_u32, kept, lo_val));
        }

        // high word: only when the element crosses the word boundary (unaligned 32-bit store, 16-bit store at an odd 3 mod 4 address)
        {
            const spv::Id end_bit = b.createBinOp(spv::OpIAdd, type_u32, shift, b.createUnaryOp(spv::OpBitcast, type_u32, bits));
            const spv::Id crosses = b.createBinOp(spv::OpUGreaterThan, type_bool, end_bit, b.makeUintConstant(32));
            const spv::Id next_in_buffer = b.createBinOp(spv::OpSLessThan, type_bool, b.createBinOp(spv::OpIMul, type_i32, b.createBinOp(spv::OpIAdd, type_i32, word, b.makeIntConstant(1)), b.makeIntConstant(4)),
                b.makeIntConstant(buffer_info.size));
            spv::Builder::If cross_if(b.createBinOp(spv::OpLogicalAnd, type_bool, crosses, next_in_buffer), spv::SelectionControlMaskNone, b);
            const spv::Id ptr = word_ptr(b.createBinOp(spv::OpIAdd, type_i32, word, b.makeIntConstant(1)));
            // crosses implies shift > 0, so 32 - shift is in [8, 24]
            const spv::Id back = b.createBinOp(spv::OpISub, type_u32, b.makeUintConstant(32), shift);
            const spv::Id hi_mask = b.createBinOp(spv::OpShiftRightLogical, type_u32, vmask, back);
            const spv::Id hi_val = b.createBinOp(spv::OpShiftRightLogical, type_u32, v, back);
            const spv::Id kept = b.createBinOp(spv::OpBitwiseAnd, type_u32, read_word(ptr), b.createUnaryOp(spv::OpNot, type_u32, hi_mask));
            write_word(ptr, b.createBinOp(spv::OpBitwiseOr, type_u32, kept, hi_val));
            cross_if.makeEndIf();
        }
    }

    while (!store_stacks.empty()) {
        std::unique_ptr<spv::Builder::If> store_if = std::move(store_stacks.top());
        store_if->makeEndIf();

        store_stacks.pop();
    }

    b.makeReturn(false);
    b.setBuildPoint(last_build_point);

    return store_func;
}

void store_memory(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, spv::Id addr, spv::Id value, int bits) {
    if (!params.buffer_stores_supported) {
        LOG_WARN_ONCE("Shader stores to memory but the device has no stores and atomics in this stage: the store is dropped");
        return;
    }
    if (params.buffers.empty() || params.buffer_container == 0) {
        LOG_ERROR("Shader stores to memory but has no storage-buffer copy of the guest buffers");
        return;
    }

    if (!utils.store_memory) {
        utils.store_memory = make_store_memory_func(b, params);
    }

    utils.buffer_store_count++;
    b.createFunctionCall(utils.store_memory, { addr, value, b.makeIntConstant(bits) });
}

static spv::Id make_or_get_buffer_ptr(spv::Builder &b, shader::usse::utils::SpirvUtilFunctions &utils, int nb_components, int stride = 16, bool is_write = false) {
    const int buffer_utils_idx = (stride == 4) ? 0 : nb_components;

    if (utils.buffer_address_vec[buffer_utils_idx][is_write])
        return utils.buffer_address_vec[buffer_utils_idx][is_write];

    const spv::Id f32 = b.makeFloatType(32);
    const spv::Id vec = shader::usse::utils::make_vector_or_scalar_type(b, f32, nb_components);
    const spv::Id runtime_array = b.makeRuntimeArray(vec);
    // always a stride of 16, even if the array size is less
    b.addDecoration(runtime_array, spv::DecorationArrayStride, stride);
    const spv::Id buffer_data = b.makeStructType({ runtime_array }, fmt::format("buffer_ptr{}_s{}", nb_components, stride).c_str());
    b.addDecoration(buffer_data, spv::DecorationBlock);
    b.addMemberName(buffer_data, 0, "data");
    // non-writable for the time being
    if (is_write)
        b.addMemberDecoration(buffer_data, 0, spv::DecorationNonReadable);
    else
        b.addMemberDecoration(buffer_data, 0, spv::DecorationNonWritable);
    b.addMemberDecoration(buffer_data, 0, spv::DecorationOffset, 0);

    utils.buffer_address_vec[buffer_utils_idx][is_write] = b.makePointer(spv::StorageClassPhysicalStorageBuffer, buffer_data);
    return utils.buffer_address_vec[buffer_utils_idx][is_write];
}

void buffer_address_access(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, const FeatureState &features, Operand dest, int dest_offset, spv::Id addr, uint32_t component_size, uint32_t nb_components, int buffer_idx, bool is_buffer_store) {
    if (is_buffer_store && !params.buffer_stores_supported) {
        LOG_WARN_ONCE("Shader stores to memory but the device has no stores and atomics in this stage: the store is dropped");
        return;
    }
    const spv::Id i32 = b.makeIntType(32);
    const spv::Id u32 = b.makeUintType(32);
    const spv::Id zero = b.makeIntConstant(0);

    spv::Id buffer_address;
    spv::Id buffer_idx_val;
    if (buffer_idx == -1) {
        const spv::Id biased = b.createBinOp(spv::OpIAdd, i32, addr, b.makeIntConstant(1 << 27));
        buffer_idx_val = b.createBinOp(spv::OpShiftRightLogical, i32, biased, b.makeIntConstant(28));

        if (params.buffer_count > 0) {
            const spv::Id max_idx = b.makeIntConstant(params.buffer_count - 1);
            spv::Id too_big = b.createBinOp(spv::OpSGreaterThan, b.makeBoolType(), buffer_idx_val, max_idx);
            buffer_idx_val = b.createTriOp(spv::OpSelect, i32, too_big, max_idx, buffer_idx_val);
            spv::Id negative = b.createBinOp(spv::OpSLessThan, b.makeBoolType(), buffer_idx_val, zero);
            buffer_idx_val = b.createTriOp(spv::OpSelect, i32, negative, zero, buffer_idx_val);
        }

        // signed offset = addr - (index << 28)  (may be negative)
        const spv::Id idx_hi = b.createBinOp(spv::OpShiftLeftLogical, i32, buffer_idx_val, b.makeIntConstant(28));
        addr = b.createBinOp(spv::OpISub, i32, addr, idx_hi);

        // crash safety: treat out-of-range decoded buffer offsets as 0 instead of allowing large invalid GPU addresses that would fault
        constexpr int safe_offset_max = 0x1000000; // 16 MiB, far larger than any real uniform buffer
        spv::Id off_hi = b.createBinOp(spv::OpSGreaterThan, b.makeBoolType(), addr, b.makeIntConstant(safe_offset_max));
        spv::Id off_lo = b.createBinOp(spv::OpSLessThan, b.makeBoolType(), addr, b.makeIntConstant(-safe_offset_max));
        spv::Id off_bad = b.createBinOp(spv::OpLogicalOr, b.makeBoolType(), off_hi, off_lo);
        addr = b.createTriOp(spv::OpSelect, i32, off_bad, zero, addr);
    } else {
        buffer_idx_val = b.makeIntConstant(buffer_idx);
    }

    buffer_address = utils::create_access_chain(b, spv::StorageClassUniform, params.render_info_id, { b.makeIntConstant(params.buffer_addresses_id), buffer_idx_val });
    buffer_address = b.createLoad(buffer_address, spv::NoPrecision);
    // add the offset from the base address
    buffer_address = add_uvec2_int(b, buffer_address, addr);

    if (component_size == sizeof(uint32_t)) {
        spv::Id aligned_low_bits = b.createCompositeExtract(buffer_address, u32, 0);
        aligned_low_bits = b.createBinOp(spv::OpBitwiseAnd, u32, aligned_low_bits, b.makeUintConstant(~0b11u));
        buffer_address = b.createCompositeInsert(aligned_low_bits, buffer_address, b.getTypeId(buffer_address), 0);

        int buffer_idx_vec4 = 0;
        if (nb_components >= 4) {
            // first copy them 4 by 4 (using the fact that we can do 4-byte aligned reads)
            const spv::Id buffer_container = make_or_get_buffer_ptr(b, utils, 4, 16, is_buffer_store);
            const spv::Id buffer_address_vec4 = b.createUnaryOp(spv::OpBitcast, buffer_container, buffer_address);
            while (nb_components >= 4) {
                spv::Id accessed = utils::create_access_chain(b, spv::StorageClassPhysicalStorageBuffer, buffer_address_vec4, { zero, b.makeIntConstant(buffer_idx_vec4) });

                if (is_buffer_store) {
                    spv::Id data = load(b, params, utils, features, dest, 0b1111, dest_offset);
                    b.createStore(data, accessed, spv::MemoryAccessAlignedMask, spv::ScopeMax, 4);
                } else {
                    accessed = b.createLoad(accessed, spv::NoPrecision, spv::MemoryAccessAlignedMask, spv::ScopeMax, 4);
                    store(b, params, utils, features, dest, accessed, 0b1111, dest_offset);
                }

                dest.num += 4;
                nb_components -= 4;
                buffer_idx_vec4++;
            }
        }

        assert(nb_components < 4);
        if (nb_components > 0) {
            // do one last load for the at most 3 last components
            const spv::Id buffer_container = make_or_get_buffer_ptr(b, utils, nb_components, 16, is_buffer_store);
            const spv::Id buffer_address_vec = b.createUnaryOp(spv::OpBitcast, buffer_container, buffer_address);

            spv::Id accessed = utils::create_access_chain(b, spv::StorageClassPhysicalStorageBuffer, buffer_address_vec, { zero, b.makeIntConstant(buffer_idx_vec4) });

            if (is_buffer_store) {
                spv::Id data = load(b, params, utils, features, dest, (1 << nb_components) - 1, dest_offset);
                b.createStore(data, accessed, spv::MemoryAccessAlignedMask, spv::ScopeMax, 4);
            } else {
                accessed = b.createLoad(accessed, spv::NoPrecision, spv::MemoryAccessAlignedMask, spv::ScopeMax, 4);
                store(b, params, utils, features, dest, accessed, (1 << nb_components) - 1, dest_offset);
            }
        }
    } else {
        if (is_buffer_store) {
            // 8/16-bit store. The register data is read like the loads below write it: the elements of the repeat sequence are packed
            // densely into the register words (4/component_size per word, lowest lane first). UNVERIFIED on hardware: a store could as well
            // read each element from the low lane of its own register.
            // The memory word is shared with up to three neighbours, other invocations may write them concurrently: use atomic AND/OR
            // on the containing word instead of a plain read-modify-write.
            if (!utils.buffer_address_uint_rw) {
                const spv::Id runtime_array = b.makeRuntimeArray(u32);
                b.addDecoration(runtime_array, spv::DecorationArrayStride, 4);
                const spv::Id buffer_data = b.makeStructType({ runtime_array }, "buffer_ptr_u32_rw");
                b.addDecoration(buffer_data, spv::DecorationBlock);
                b.addMemberName(buffer_data, 0, "data");
                b.addMemberDecoration(buffer_data, 0, spv::DecorationOffset, 0);
                utils.buffer_address_uint_rw = b.makePointer(spv::StorageClassPhysicalStorageBuffer, buffer_data);
            }
            const spv::Id uint_container = utils.buffer_address_uint_rw;
            const uint32_t pack = sizeof(uint32_t) / component_size;
            const spv::Id element_mask = b.makeUintConstant((1u << (component_size * 8)) - 1u);
            const spv::Id scope_device = b.makeUintConstant(spv::ScopeDevice);
            const spv::Id semantics_relaxed = b.makeUintConstant(spv::MemorySemanticsMaskNone);

            for (uint32_t component_idx = 0; component_idx < nb_components; component_idx++) {
                const uint32_t element = static_cast<uint32_t>(dest_offset) + component_idx;
                Operand raw_word = dest;
                raw_word.type = DataType::UINT32;
                spv::Id word = load(b, params, utils, features, raw_word, 0b1, static_cast<int>(element / pack));
                spv::Id value = b.createBinOp(spv::OpShiftRightLogical, u32, word, b.makeUintConstant((element % pack) * component_size * 8));
                value = b.createBinOp(spv::OpBitwiseAnd, u32, value, element_mask);

                spv::Id component_addr = add_uvec2_uint(b, buffer_address, b.makeUintConstant(component_idx * component_size));
                spv::Id addr_low_bits = b.createCompositeExtract(component_addr, u32, 0);
                spv::Id shift = b.createBinOp(spv::OpShiftLeftLogical, u32, b.createBinOp(spv::OpBitwiseAnd, u32, addr_low_bits, b.makeUintConstant(0b11u)), b.makeUintConstant(3));
                addr_low_bits = b.createBinOp(spv::OpBitwiseAnd, u32, addr_low_bits, b.makeUintConstant(~0b11u));
                component_addr = b.createCompositeInsert(addr_low_bits, component_addr, b.getTypeId(component_addr), 0);

                component_addr = b.createUnaryOp(spv::OpBitcast, uint_container, component_addr);
                const spv::Id word_ptr = utils::create_access_chain(b, spv::StorageClassPhysicalStorageBuffer, component_addr, { zero, zero });

                const spv::Id keep_mask = b.createUnaryOp(spv::OpNot, u32, b.createBinOp(spv::OpShiftLeftLogical, u32, element_mask, shift));
                const spv::Id insert = b.createBinOp(spv::OpShiftLeftLogical, u32, value, shift);
                b.createOp(spv::OpAtomicAnd, u32, { word_ptr, scope_device, semantics_relaxed, keep_mask });
                b.createOp(spv::OpAtomicOr, u32, { word_ptr, scope_device, semantics_relaxed, insert });
            }
            return;
        }

        // less optimized
        // TODO: if the gpu supports it, load it as a u16vec4 / u8vec4
        const spv::Id buffer_container = make_or_get_buffer_ptr(b, utils, 1, 4);
        // pack the component by groups of 4 (except possible the last ones) when storing them
        std::vector<spv::Id> loaded_components;

        for (uint32_t component_idx = 0; component_idx < nb_components; component_idx++) {
            spv::Id component_addr = add_uvec2_uint(b, buffer_address, b.makeUintConstant(component_idx * component_size));
            // we must make it 4-byte aligned
            spv::Id addr_low_bits = b.createCompositeExtract(component_addr, u32, 0);
            spv::Id alignment = b.createUnaryOp(spv::OpBitcast, i32, b.createBinOp(spv::OpBitwiseAnd, u32, addr_low_bits, b.makeUintConstant(0b11u)));
            addr_low_bits = b.createBinOp(spv::OpBitwiseAnd, u32, addr_low_bits, b.makeUintConstant(~0b11u));
            component_addr = b.createCompositeInsert(addr_low_bits, component_addr, b.getTypeId(component_addr), 0);

            // now we can finally load it
            component_addr = b.createUnaryOp(spv::OpBitcast, buffer_container, component_addr);
            spv::Id loaded = utils::create_access_chain(b, spv::StorageClassPhysicalStorageBuffer, component_addr, { zero, zero });
            loaded = b.createLoad(loaded, spv::NoPrecision, spv::MemoryAccessAlignedMask, spv::ScopeMax, 4);

            // now keep only the interesting 8/16 bits
            loaded = b.createUnaryOp(spv::OpBitcast, i32, loaded);
            spv::Id shift = b.createBinOp(spv::OpShiftLeftLogical, i32, alignment, b.makeIntConstant(3)); // 1 byte = 8 bits
            loaded = b.createOp(spv::OpBitFieldSExtract, i32, { loaded, shift, b.makeIntConstant(component_size * 8) });

            loaded_components.push_back(loaded);

            if (loaded_components.size() == 4 || component_idx == nb_components - 1) {
                spv::Id component_vec;
                if (loaded_components.size() == 1) {
                    component_vec = loaded_components[0];
                } else {
                    component_vec = b.createCompositeConstruct(b.makeVectorType(i32, loaded_components.size()), loaded_components);
                }
                store(b, params, utils, features, dest, component_vec, (1 << loaded_components.size()) - 1, dest_offset);

                dest.num += component_size;
                loaded_components.clear();
            }
        }
    }
}

spv::Id unpack_one(spv::Builder &b, SpirvUtilFunctions &utils, const FeatureState &features, spv::Id scalar, const DataType type) {
    switch (type) {
    case DataType::INT8:
    case DataType::UINT8:
    case DataType::UINT16:
    case DataType::INT16: {
        auto iter = utils.unpack_funcs.find(type);
        if (iter == utils.unpack_funcs.end()) {
            iter = utils.unpack_funcs.emplace(type, make_unpack_func(b, features, type)).first;
        }
        return b.createFunctionCall(iter->second, { scalar });
    }
    case DataType::F16: {
        auto iter = utils.unpack_funcs.find(type);
        if (iter == utils.unpack_funcs.end()) {
            iter = utils.unpack_funcs.emplace(type, make_f16_unpack_func(b, utils, features)).first;
        }
        return b.createFunctionCall(iter->second, { scalar });
    }
    case DataType::C10: {
        if (!utils.unpack_fx10) {
            utils.unpack_fx10 = make_fx10_unpack_func(b, utils, features);
        }

        return b.createFunctionCall(utils.unpack_fx10, { scalar });
    }
    // 32-bit lanes occupy a whole register word: nothing to unpack, only a reinterpretation of the word
    case DataType::F32:
        return scalar;
    case DataType::INT32:
        return b.createUnaryOp(spv::OpBitcast, b.makeIntType(32), scalar);
    case DataType::UINT32:
        return b.createUnaryOp(spv::OpBitcast, b.makeUintType(32), scalar);
    default: {
        LOG_ERROR("Unsupported unpack type: 0x{:0X}", fmt::underlying(type));
        break;
    }
    }

    return spv::NoResult;
}

spv::Id pack_one(spv::Builder &b, SpirvUtilFunctions &utils, const FeatureState &features, spv::Id vec, const DataType source_type) {
    switch (source_type) {
    case DataType::INT8:
    case DataType::UINT8:
    case DataType::UINT16:
    case DataType::INT16: {
        auto iter = utils.pack_funcs.find(source_type);
        if (iter == utils.pack_funcs.end()) {
            iter = utils.pack_funcs.emplace(source_type, make_pack_func(b, features, source_type)).first;
        }
        return b.createFunctionCall(iter->second, { vec });
    }
    case DataType::C10: {
        if (!utils.pack_fx10) {
            utils.pack_fx10 = make_fx10_pack_func(b, utils, features);
        }
        return b.createFunctionCall(utils.pack_fx10, { vec });
    }
    case DataType::F16: {
        auto iter = utils.pack_funcs.find(source_type);
        if (iter == utils.pack_funcs.end()) {
            iter = utils.pack_funcs.emplace(source_type, make_f16_pack_func(b, utils, features)).first;
        }
        return b.createFunctionCall(iter->second, { vec });
    }

    // 32-bit lanes occupy a whole register word: nothing to pack, only a reinterpretation as the float the register banks hold
    case DataType::F32:
        return vec;
    case DataType::INT32:
    case DataType::UINT32:
        return b.createUnaryOp(spv::OpBitcast, b.makeFloatType(32), vec);

    default: {
        LOG_ERROR("Unsupported pack type: 0x{:0X}", fmt::underlying(source_type));
        break;
    }
    }

    return spv::NoResult;
}

static spv::Id apply_modifiers(spv::Builder &b, const SpirvUtilFunctions &utils, const shader::usse::RegisterFlags flags, spv::Id val) {
    spv::Id contained_type = b.getTypeId(val);

    if (!b.isScalarType(contained_type)) {
        contained_type = b.getContainedTypeId(contained_type);
    }

    const bool is_int = b.isIntType(contained_type);
    const bool is_uint = b.isUintType(contained_type);

    spv::Id dest_type = b.getTypeId(val);

    spv::Id result = val;

    if (flags & shader::usse::RegisterFlags::Absolute) {
        // Absolute the result
        if (is_uint) {
            // It's already > 0, what do you expect more
            return result;
        }

        result = b.createBuiltinCall(dest_type, utils.std_builtins, GLSLstd450FAbs, { result });
    }

    // Apply modifier flags
    if (flags & shader::usse::RegisterFlags::Negative) {
        // the unit turns the sign bit over, so that 0 becomes -0
        if (is_int || is_uint)
            result = b.createBinOp(spv::OpISub, dest_type, make_uniform_vector_from_type(b, dest_type, 0), result);
        else
            result = b.createUnaryOp(spv::OpFNegate, dest_type, result);
    }

    return result;
}

const SpirvUtilFunctions::HalfValue *find_half(const SpirvUtilFunctions &utils, const spv::Id value) {
    const auto it = utils.halves.find(value);
    return it == utils.halves.end() ? nullptr : &it->second;
}

spv::Id widen_half(spv::Builder &b, SpirvUtilFunctions &utils, const spv::Id half, const float bound) {
    b.addCapability(spv::CapabilityFloat16);
    const spv::Id wide = b.createUnaryOp(spv::OpFConvert, make_vector_or_scalar_type(b, b.makeFloatType(32), b.getNumComponents(half)), half);
    utils.halves[wide] = { half, bound };
    return wide;
}

static spv::Id make_half_constant(spv::Builder &b, const float value, const int comp_count) {
    const spv::Id scalar = b.makeFloat16Constant(value);
    if (comp_count == 1)
        return scalar;
    return b.makeCompositeConstant(b.makeVectorType(b.makeFloatType(16), comp_count), std::vector<spv::Id>(comp_count, scalar));
}

// |x| and -x, the same as apply_modifiers
static spv::Id apply_half_modifiers(spv::Builder &b, const SpirvUtilFunctions &utils, const RegisterFlags flags, spv::Id half) {
    const spv::Id type = b.getTypeId(half);
    if (flags & RegisterFlags::Absolute)
        half = b.createBuiltinCall(type, utils.std_builtins, GLSLstd450FAbs, { half });
    if (flags & RegisterFlags::Negative)
        half = b.createUnaryOp(spv::OpFNegate, type, half);
    return half;
}

static std::optional<float> constant_channel_value(const SwizzleChannel channel) {
    switch (channel) {
    case SwizzleChannel::C_0: return 0.0f;
    case SwizzleChannel::C_1: return 1.0f;
    case SwizzleChannel::C_2: return 2.0f;
    case SwizzleChannel::C_H: return 0.5f;
    default: return std::nullopt;
    }
}

// Can a half hold the value unchanged (zero or a normal half)?
static bool is_exact_half(const float value) {
    const float magnitude = std::fabs(value);
    return magnitude == 0.0f || (magnitude >= 0x1p-14f && magnitude <= half_max && (std::bit_cast<uint32_t>(value) & 0x1FFFu) == 0);
}

// An F16 operand made of constants only
static spv::Id load_half_constants(spv::Builder &b, SpirvUtilFunctions &utils, const RegisterFlags flags, const std::vector<float> &values) {
    std::vector<spv::Id> lanes;
    float bound = 0.0f;
    for (const float value : values) {
        lanes.push_back(b.makeFloat16Constant(value));
        bound = std::max(bound, std::fabs(value));
    }
    const spv::Id half = lanes.size() == 1 ? lanes[0]
                                           : b.makeCompositeConstant(b.makeVectorType(b.makeFloatType(16), static_cast<int>(lanes.size())), lanes);
    return widen_half(b, utils, apply_half_modifiers(b, utils, flags, half), bound);
}

// An F16 operand of a register bank. words: the one or two register words that hold the lanes, x of the swizzle is the first lane of the first
// word (with a single word the lanes above it repeat, as in unpack())
static spv::Id load_half_lanes(spv::Builder &b, SpirvUtilFunctions &utils, const spv::Id words, const Swizzle4 &swizzle, const Imm4 dest_mask, const RegisterFlags flags) {
    const spv::Id type_f16 = b.makeFloatType(16);
    const int lane_count = b.getNumComponents(words) * 2;
    const spv::Id lanes = b.createUnaryOp(spv::OpBitcast, b.makeVectorType(type_f16, lane_count), words);

    std::vector<spv::Id> picked;
    for (int i = 0; i < 4; i++) {
        if (!(dest_mask & (1 << i)))
            continue;
        if (const auto value = constant_channel_value(swizzle[i]))
            picked.push_back(b.makeFloat16Constant(*value));
        else
            picked.push_back(b.createCompositeExtract(lanes, type_f16, (static_cast<int>(swizzle[i]) - static_cast<int>(SwizzleChannel::C_X)) % lane_count));
    }
    const spv::Id half = picked.size() == 1 ? picked[0] : b.createCompositeConstruct(b.makeVectorType(type_f16, static_cast<int>(picked.size())), picked);
    return widen_half(b, utils, apply_half_modifiers(b, utils, flags, half), half_max);
}

// A finite result that is too large for a half becomes the largest half, NaN stays NaN
static spv::Id saturate_half(spv::Builder &b, spv::Id half) {
    const int comp_count = b.getNumComponents(half);
    const spv::Id type = b.getTypeId(half);
    const spv::Id bool_type = make_vector_or_scalar_type(b, b.makeBoolType(), comp_count);
    const spv::Id largest = make_half_constant(b, half_max, comp_count);
    const spv::Id smallest = make_half_constant(b, -half_max, comp_count);
    half = b.createTriOp(spv::OpSelect, type, b.createBinOp(spv::OpFOrdGreaterThan, bool_type, half, largest), largest, half);
    return b.createTriOp(spv::OpSelect, type, b.createBinOp(spv::OpFOrdLessThan, bool_type, half, smallest), smallest, half);
}

spv::Id load(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, const FeatureState &features, Operand op, const Imm4 dest_mask, int shift_offset) {
    spv::Id type_f32 = b.makeFloatType(32);

    if (op.bank == RegisterBank::GLOBAL) {
        // g16 in the GLOBAL bank is the hardware face flag (non-zero = front-facing)
        if (op.num == GLOBAL_REG_FRONT_FACING && params.front_facing_id != 0) {
            const bool integral = !is_float_data_type(op.type);
            const spv::Id scalar_type = integral ? b.makeUintType(32) : type_f32;
            const spv::Id one = integral ? b.makeUintConstant(1) : b.makeFloatConstant(1.0f);
            const spv::Id zero = integral ? b.makeUintConstant(0) : b.makeFloatConstant(0.0f);

            const spv::Id is_front = b.createLoad(params.front_facing_id, spv::NoPrecision);
            spv::Id flag = b.createTriOp(spv::OpSelect, scalar_type, is_front, one, zero);

            const auto comp_count = dest_mask_to_comp_count(dest_mask);
            if (comp_count > 1) {
                std::vector<spv::Id> comps(comp_count, flag);
                flag = b.createCompositeConstruct(b.makeVectorType(scalar_type, static_cast<int>(comp_count)), comps);
            }

            return apply_modifiers(b, utils, op.flags, flag);
        }

        // The hardware meaning of the other global registers is not documented anywhere we have (g16, the face flag, is the only one
        // the corpus reads). They are modelled as zero-initialised per-invocation registers: a read returns what the shader wrote with
        // an earlier store to the same global (which is what a plain register file does), and zero before that.
        // UNVERIFIED: a read-only hardware global (position, sample id, ...) would return its hardware value here instead.
        LOG_WARN_ONCE("USSE global register g{} has no modelled hardware meaning, treated as a per-invocation scratch register (zero until written)", op.num);
        ensure_global_bank(b, params);
    }

    if (op.bank == RegisterBank::FPCONSTANT) {
        const bool integral_unsigned = is_unsigned_integer_data_type(op.type);
        const bool integral_signed = is_signed_integer_data_type(op.type);
        std::vector<spv::Id> consts;

        auto handle_unexpect_swizzle = [&](const SwizzleChannel ch) {
#define GEN_CONSTANT(cnst)                                           \
    if (integral_unsigned)                                           \
        return b.makeUintConstant(static_cast<std::uint32_t>(cnst)); \
    else if (integral_signed)                                        \
        return b.makeIntConstant(static_cast<std::uint32_t>(cnst));  \
    else                                                             \
        return b.makeFloatConstant(static_cast<float>(cnst))
            switch (ch) {
            case SwizzleChannel::C_0:
                GEN_CONSTANT(0);
                break;
            case SwizzleChannel::C_1:
                GEN_CONSTANT(1);
                break;
            case SwizzleChannel::C_2:
                GEN_CONSTANT(2);
                break;
            case SwizzleChannel::C_H:
                GEN_CONSTANT(0.5f);
                break;
            default: break;
            }

            return spv::NoResult;

#undef GEN_CONSTANT
        };

        // https://wiki.henkaku.xyz/vita/SGX543#Constants
        // Load constants. Ignore mask
        if ((op.type == DataType::F32) || (op.type == DataType::UINT32) || (op.type == DataType::INT32)) {
            auto get_f32_from_bank = [&](const int num) -> spv::Id {
                int swizz_val = static_cast<int>(op.swizzle[num]) - static_cast<int>(SwizzleChannel::C_X);
                if (swizz_val >= 4)
                    return handle_unexpect_swizzle(op.swizzle[num]);

                uint32_t value = 0;
                // bank 1 is only used for channel 1
                if (swizz_val == 1) {
                    value = usse::f32_constant_table_bank_1_raw[op.num];
                } else {
                    value = usse::f32_constant_table_bank_0_raw[op.num];
                }

                if (integral_unsigned)
                    return b.makeUintConstant(value);
                else if (integral_signed)
                    return b.makeIntConstant(value);
                else
                    return b.makeFloatConstant(std::bit_cast<float>(value));
            };

            for (int i = 0; i < 4; i++) {
                if (dest_mask & (1 << i)) {
                    consts.push_back(get_f32_from_bank(i));
                }
            }
        } else if ((op.type == DataType::F16) || (op.type == DataType::UINT16) || (op.type == DataType::INT16)) {
            auto get_f16_from_bank = [&](const int num) -> spv::Id {
                const int swizz_val = static_cast<int>(op.swizzle[num]) - static_cast<int>(SwizzleChannel::C_X);
                if (swizz_val >= 4)
                    return handle_unexpect_swizzle(op.swizzle[num]);

                float value = 0.f;
                switch (swizz_val) {
                case 1:
                    value = usse::f16_constant_table_bank1[op.num];
                    break;

                case 2:
                    value = usse::f16_constant_table_bank2[op.num];
                    break;

                case 3:
                    value = usse::f16_constant_table_bank3[op.num];
                    break;

                default:
                    value = usse::f16_constant_table_bank0[op.num];
                    break;
                }

                if (integral_unsigned || integral_signed) {
                    uint16_t value_int = util::encode_flt16(value);
                    if (integral_unsigned)
                        return b.makeUintConstant(value_int);
                    else
                        return b.makeIntConstant(static_cast<int16_t>(value_int));
                } else {
                    return b.makeFloatConstant(value);
                }
            };

            if (features.half_arithmetic && op.type == DataType::F16) {
                const float *const banks[4] = { usse::f16_constant_table_bank0, usse::f16_constant_table_bank1, usse::f16_constant_table_bank2, usse::f16_constant_table_bank3 };
                std::vector<float> values;
                for (int i = 0; i < 4; i++) {
                    if (!(dest_mask & (1 << i)))
                        continue;
                    const int channel = static_cast<int>(op.swizzle[i]) - static_cast<int>(SwizzleChannel::C_X);
                    const float value = channel < 4 ? banks[channel][op.num] : constant_channel_value(op.swizzle[i]).value_or(std::numeric_limits<float>::quiet_NaN());
                    if (is_exact_half(value))
                        values.push_back(value);
                }
                if (values.size() == dest_mask_to_comp_count(dest_mask))
                    return load_half_constants(b, utils, op.flags, values);
            }

            for (int i = 0; i < 4; i++) {
                if (dest_mask & (1 << i)) {
                    consts.push_back(get_f16_from_bank(i));
                }
            }
        } else {
            // The narrow types see the lanes of the same 32-bit word: a byte each, or ten bits each (fx10, signed, 256 steps to one)
            const uint32_t word = usse::f32_constant_table_bank_0_raw[op.num];
            const bool ten_bits = op.type == DataType::C10;
            for (int i = 0; i < 4; i++) {
                if (!(dest_mask & (1 << i)))
                    continue;
                const int channel = static_cast<int>(op.swizzle[i]) - static_cast<int>(SwizzleChannel::C_X);
                if (channel >= 4) {
                    const spv::Id named = handle_unexpect_swizzle(op.swizzle[i]);
                    consts.push_back(named == spv::NoResult ? b.makeFloatConstant(0.0f) : named);
                } else if (ten_bits) {
                    const int32_t lane = channel == 3 ? 0 : static_cast<int32_t>(word << (22 - channel * 10)) >> 22;
                    consts.push_back(b.makeFloatConstant(static_cast<float>(lane) / 255.0f));
                } else {
                    const uint8_t lane = static_cast<uint8_t>(word >> (channel * 8));
                    if (integral_signed)
                        consts.push_back(b.makeIntConstant(static_cast<int8_t>(lane)));
                    else if (integral_unsigned)
                        consts.push_back(b.makeUintConstant(lane));
                    else
                        consts.push_back(b.makeFloatConstant(static_cast<float>(lane) / 255.0f));
                }
            }
        }

        if (consts.empty())
            return spv::NoResult;
        if (consts.size() == 1) {
            return apply_modifiers(b, utils, op.flags, consts[0]);
        } else {
            spv::Id result = b.makeCompositeConstant(b.makeVectorType(b.getTypeId(consts[0]), static_cast<int>(consts.size())), consts);
            return apply_modifiers(b, utils, op.flags, result);
        }
    }

    if (op.bank == RegisterBank::FPINTERNAL) {
        // Automatically F32
        switch (op.type) {
        case DataType::F16: {
            op.type = DataType::F32;
            break;
        }

        case DataType::INT16:
        case DataType::INT8: {
            op.type = DataType::INT32;
            break;
        }

        case DataType::UINT16:
        case DataType::UINT8: {
            op.type = DataType::UINT32;
            break;
        }

        default:
            break;
        }

        op.num <<= 2;
        shift_offset <<= 2;
    }

    const auto dest_comp_count = dest_mask_to_comp_count(dest_mask);
    const std::size_t size_comp = get_data_type_size(op.type);

    if (op.bank == RegisterBank::PREDICATE || op.bank == RegisterBank::INDEX) {
        spv::Id bank_base = *get_reg_bank(params, op.bank);
        if (op.bank == RegisterBank::INDEX) {
            op.num -= 1;
        }
        spv::Id result = b.createLoad(b.createOp(spv::OpAccessChain, b.makePointer(spv::StorageClassPrivate, b.getContainedTypeId(b.getContainedTypeId(b.getTypeId(bank_base)))), { bank_base, b.makeIntConstant(op.num) }), spv::NoPrecision);

        if (!is_float_data_type(op.type) && size_comp < sizeof(int32_t)) {
            spv::Id mask;
            spv::Id type;
            switch (op.type) {
            case DataType::UINT8:
                mask = b.makeUintConstant(0xFF);
                type = b.makeUintType(32);
                break;
            case DataType::INT8:
                mask = b.makeIntConstant(0xFF);
                type = b.makeIntType(32);
                break;
            case DataType::UINT16:
                mask = b.makeUintConstant(0xFFFF);
                type = b.makeUintType(32);
                break;
            default: // DataType::UINT16
                mask = b.makeIntConstant(0xFFFF);
                type = b.makeIntType(32);
                break;
            }
            result = b.createBinOp(spv::OpBitwiseAnd, type, result, mask);
        }

        return result;
    }

    if (op.bank == RegisterBank::IMMEDIATE || !get_reg_bank(params, op.bank)) {
        if (op.bank != RegisterBank::INDEXED1 && op.bank != RegisterBank::INDEXED2) {
            if (dest_comp_count == 1) {
                // the channel that is written, not the first one: Handball 16 makes the 1 of its w in .y and got 0, so nothing of its menu was drawn
                const SwizzleChannel channel = op.swizzle[std::countr_zero(static_cast<unsigned>(dest_mask))];
                if (channel >= SwizzleChannel::C_0)
                    return apply_modifiers(b, utils, op.flags, get_correspond_constant_with_channel(b, channel));
            }

            spv::Id constant = spv::NoResult;

            const int imm = (op.bank == RegisterBank::IMMEDIATE) ? op.num : 0;

            if (is_unsigned_integer_data_type(op.type)) {
                constant = b.makeUintConstant(imm);
            } else if (is_signed_integer_data_type(op.type)) {
                constant = b.makeIntConstant(imm);
            } else {
                constant = b.makeFloatConstant(static_cast<float>(imm));
            }

            if (dest_comp_count == 1) {
                return apply_modifiers(b, utils, op.flags, constant);
            }

            std::vector<spv::Id> ops(dest_comp_count, constant);
            spv::Id pass = b.makeCompositeConstant(b.makeVectorType(b.getTypeId(constant), static_cast<int>(dest_comp_count)), ops);

            // Every component of an immediate is the same constant, so the repeat offset must not shift the swizzle lookup: it would
            // index past the dest_comp_count-wide constant on later repeats and read an undefined (zero) component.
            pass = finalize(b, pass, pass, op.swizzle, b.makeIntConstant(0), dest_mask);
            return apply_modifiers(b, utils, op.flags, pass);
        }
    }

    spv::Id idx_in_arr_1 = spv::NoResult;
    spv::Id idx_in_arr_2 = spv::NoResult;

    spv::Id finalize_offset = b.makeIntConstant(op.num + shift_offset);
    bool odd_offset = false;
    bool any_offset = false;
    if (op.bank == RegisterBank::INDEXED1 || op.bank == RegisterBank::INDEXED2) {
        // Decode the info. Usually the number of bits in a INDEXED number is 7.
        // TODO: Fix the assumption
        const Imm2 bank_enc = (op.num >> 5) & 0b11;
        const Imm5 add_off = (op.num & 0b11111) + shift_offset;

        const std::int8_t idx_off = (int)op.bank - (int)RegisterBank::INDEXED1;

        switch (bank_enc) {
        case 0: {
            op.bank = RegisterBank::TEMP;
            break;
        }

        case 1: {
            op.bank = RegisterBank::OUTPUT;
            break;
        }

        case 2: {
            op.bank = RegisterBank::PRIMATTR;
            break;
        }

        case 3: {
            op.bank = RegisterBank::SECATTR;
            break;
        }
        }

        spv::Id type_i32 = b.makeIntType(32);

        // Calculate the "at" offset.
        spv::Id idx_reg_val = b.createLoad(b.createOp(spv::OpAccessChain, b.makePointer(spv::StorageClassPrivate, type_i32), { params.indexes, b.makeIntConstant(idx_off) }), spv::NoPrecision);

        spv::Id real_idx = b.createBinOp(spv::OpIAdd, type_i32, op.index_step == 1 ? idx_reg_val : b.createBinOp(spv::OpIMul, type_i32, idx_reg_val, b.makeIntConstant(op.index_step)), b.makeIntConstant(add_off));
        finalize_offset = real_idx;

        odd_offset = (add_off & 1) != 0;
        any_offset = op.index_step == 1;
        idx_in_arr_1 = b.createBinOp(spv::OpShiftRightArithmetic, type_i32, real_idx, b.makeIntConstant(2));
        idx_in_arr_2 = b.createBinOp(spv::OpShiftRightArithmetic, type_i32, b.createBinOp(spv::OpIAdd, type_i32, real_idx, b.makeIntConstant(3)),
            b.makeIntConstant(2));
    }

    const int num_comp_in_single_float = get_packed_component_count(op.type);

    // In here we calculate the highest/lowest offset of component that got written.
    // Starting from the nearest X component.
    int lowest_dest_write_offset = 999; ///< Lowest offset of the component to write.
    int highest_dest_write_offset = -1; ///< Highest offset of the component to write.

    for (int i = 0; i < 4; i++) {
        if (static_cast<int>(op.swizzle[i]) >= static_cast<int>(SwizzleChannel::C_0)) {
            continue;
        }

        const int swizzle_bit = static_cast<int>(op.swizzle[i]) - static_cast<int>(SwizzleChannel::C_X);

        if (dest_mask & (1 << i)) {
            lowest_dest_write_offset = std::min(lowest_dest_write_offset, swizzle_bit);
            highest_dest_write_offset = std::max(highest_dest_write_offset, swizzle_bit);
        }
    }

    if (lowest_dest_write_offset == 999 || highest_dest_write_offset == -1) {
        // This is the default value of the lowest swizzle channel.
        // Which means that no mask is on, all of the loadable ones, are constant swizzle channel.
        // Iterates through all of them and build a composite constant
        if (features.half_arithmetic && op.type == DataType::F16) {
            std::vector<float> values;
            for (int i = 0; i < 4; i++) {
                if (dest_mask & (1 << i))
                    values.push_back(constant_channel_value(op.swizzle[i]).value_or(0.0f));
            }
            return load_half_constants(b, utils, op.flags, values);
        }

        std::vector<spv::Id> comps;

        for (int i = 0; i < 4; i++) {
            if (dest_mask & (1 << i)) {
                comps.push_back(get_correspond_constant_with_channel(b, op.swizzle[i]));
            }
        }
        // Create a constant composite
        if (comps.size() == 1) {
            return apply_modifiers(b, utils, op.flags, comps[0]);
        }

        else {
            return apply_modifiers(b, utils, op.flags, b.makeCompositeConstant(b.makeVectorType(type_f32, static_cast<int>(comps.size())), comps));
        }
    }

    // For non-F32 and non-I32 type, we need to make a destination mask to extract necessary F32 components out
    // For example: sa6.xz with DataType = f16
    // Would result at least sa6 and sa7 to be extracted out, since sa6 contains f16 x and y, sa7 contains f16 z and w
    Imm4 extract_mask = dest_mask;
    Swizzle4 extract_swizz = op.swizzle;

    if (size_comp != 4) {
        extract_mask = 0;

        for (int i = lowest_dest_write_offset / num_comp_in_single_float; i <= highest_dest_write_offset / num_comp_in_single_float; i++) {
            // Build up an extract mask
            extract_mask |= (1 << i);
        }

        // Set default swizzle
        // We only need to extract, the unpack will do the swizzling job later.
        extract_swizz = SWIZZLE_CHANNEL_4_DEFAULT;
    }

    spv::Id first_pass = spv::NoResult;
    spv::Id connected_friend = spv::NoResult;
    spv::Id bank_base = *get_reg_bank(params, op.bank);
    spv::Id comp_type = b.getContainedTypeId(b.getContainedTypeId(b.getTypeId(bank_base)));
    comp_type = b.makePointer(spv::StorageClassPrivate, comp_type);

    // May access two float in the arrays to get U8 or F16 components
    // Need to divide it with number of source components that each float can hold
    if (idx_in_arr_1 == spv::NoResult) {
        idx_in_arr_1 = b.makeIntConstant((op.num + shift_offset) >> 2);
    }

    if (idx_in_arr_2 == spv::NoResult) {
        idx_in_arr_2 = b.makeIntConstant((op.num + shift_offset + 3) >> 2);
    }

    std::vector<spv::Id> first_pass_operands;
    std::vector<spv::Id> second_pass_operands;

    first_pass_operands.push_back(bank_base);
    second_pass_operands.push_back(bank_base);

    first_pass_operands.push_back(idx_in_arr_1);
    second_pass_operands.push_back(idx_in_arr_2);

    // Do an access chain
    first_pass = b.createOp(spv::OpAccessChain, comp_type, first_pass_operands);
    connected_friend = b.createOp(spv::OpAccessChain, comp_type, second_pass_operands);

    first_pass = finalize(b, b.createLoad(first_pass, spv::NoPrecision), b.createLoad(connected_friend, spv::NoPrecision), extract_swizz,
        finalize_offset, extract_mask, odd_offset, any_offset);

    if (first_pass == spv::NoResult) {
        return first_pass;
    }

    if (features.half_arithmetic && op.type == DataType::F16)
        return load_half_lanes(b, utils, first_pass, op.swizzle, dest_mask, op.flags);

    if (size_comp != 4) {
        // Second pass: Do unpack
        first_pass = unpack(b, utils, features, first_pass, op.type, op.swizzle, dest_mask, 0);
    } else if (op.type == DataType::INT32) {
        first_pass = b.createUnaryOp(spv::OpBitcast, make_vector_or_scalar_type(b, b.makeIntType(32), static_cast<int>(dest_comp_count)), first_pass);
    } else if (op.type == DataType::UINT32) {
        first_pass = b.createUnaryOp(spv::OpBitcast, make_vector_or_scalar_type(b, b.makeUintType(32), static_cast<int>(dest_comp_count)), first_pass);
    }

    if (first_pass == spv::NoResult) {
        return first_pass;
    }

    return apply_modifiers(b, utils, op.flags, first_pass);
}

spv::Id unpack(spv::Builder &b, SpirvUtilFunctions &utils, const FeatureState &features, spv::Id target, const DataType type, Swizzle4 swizz, const Imm4 dest_mask,
    const int offset) {
    if (type == DataType::F32 || target == spv::NoResult) {
        return target;
    }

    spv::Id type_f32 = b.makeFloatType(32);
    std::vector<spv::Id> unpack_results;

    const spv::Id target_type = b.getTypeId(target);
    const std::uint32_t target_comp_count = b.getNumTypeComponents(target_type);

    unpack_results.resize(target_comp_count);

    for (std::size_t i = 0; i < unpack_results.size(); i++) {
        spv::Id extracted = target;

        if (!b.isScalar(target) && !b.isConstant(target)) {
            std::vector<spv::Id> extract_ops;
            extract_ops.push_back(target);
            extract_ops.push_back(b.makeIntConstant(static_cast<int>(i)));

            if (target_comp_count > 1) {
                extracted = b.createOp(spv::OpVectorExtractDynamic, type_f32, extract_ops);
            }
        }

        unpack_results[i] = unpack_one(b, utils, features, extracted, type);
    }

    return finalize(b, unpack_results[0], unpack_results.size() > 1 ? unpack_results[1] : unpack_results[0],
        swizz, b.makeIntConstant(offset), dest_mask);
}

void store(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, const FeatureState &features, Operand dest,
    spv::Id source, std::uint8_t dest_mask, int off) {
    if (source == spv::NoResult) {
        LOG_WARN("Source invalid");
        return;
    }

    // Check for INDEX bank. INDEX bank are optimized to store an integer
    if (dest.bank == RegisterBank::INDEX || dest.bank == RegisterBank::PREDICATE) {
        spv::Id bank_base = *get_reg_bank(params, dest.bank);

        if (dest.bank == RegisterBank::INDEX) {
            dest.num -= 1;

            if (!b.isIntType(source)) {
                std::vector<spv::Id> ops{ source };
                source = b.createOp(spv::OpBitcast, b.makeIntType(32), ops);
            }

            // Index registers are 16 bits wide, including writes from 32-bit sources.
            // TODO: an 8-bit write should preserve the upper byte of idx.
            const bool byte_write = !is_float_data_type(dest.type) && get_data_type_size(dest.type) == 1;
            source = b.createBinOp(spv::OpBitwiseAnd, b.makeIntType(32), source,
                b.makeIntConstant(byte_write ? 0xFF : 0xFFFF));
        }

        spv::Id var = b.createOp(spv::OpAccessChain, b.makePointer(spv::StorageClassPrivate, b.getContainedTypeId(b.getContainedTypeId(b.getTypeId(bank_base)))), { bank_base, b.makeIntConstant(dest.num) });

        b.createStore(source, var);
        return;
    }

    if (dest.bank == RegisterBank::GLOBAL) {
        // g16 is the hardware face flag, read-only: a write cannot change it
        if (dest.num == GLOBAL_REG_FRONT_FACING)
            return;
        ensure_global_bank(b, params);
    }

    if (!get_reg_bank(params, dest.bank)) {
        // the remaining banks (constants, immediates) are not writable registers: the write has no destination
        LOG_WARN_ONCE("USSE write to the non-writable register bank {} is ignored", static_cast<int>(dest.bank));
        return;
    }

    // If dest has default swizzle, is full-length (all dest component) and starts at a
    // register boundary, translate it to just a createStore
    auto total_comp_source = static_cast<std::uint8_t>(b.getNumComponents(source));

    spv::Id source_elm_type_id = b.getTypeId(source);
    if (b.isVectorType(source_elm_type_id)) {
        source_elm_type_id = b.getContainedTypeId(source_elm_type_id);
    }

    if (is_float_data_type(dest.type) && (b.isIntType(source_elm_type_id) || b.isUintType(source_elm_type_id))) {
        LOG_CRITICAL("Trying to store float to int storage");
        return;
    }

    if (!is_float_data_type(dest.type) && !b.isIntType(source_elm_type_id) && !b.isUintType(source_elm_type_id)) {
        LOG_CRITICAL("Trying to store int to float storage");
        return;
    }

    spv::Id type_f32 = b.makeFloatType(32);

    // FPINTERNAL bank can't pack, always store 32-bit. So bitcast
    if (((dest.bank == RegisterBank::FPINTERNAL) && is_integer_data_type(dest.type))
        || ((dest.bank != RegisterBank::FPINTERNAL) && ((dest.type == DataType::UINT32) || (dest.type == DataType::INT32)))) {
        std::vector<spv::Id> ops{ source };
        spv::Id bitcast_type = utils::make_vector_or_scalar_type(b, type_f32, total_comp_source);

        source = b.createOp(spv::OpBitcast, bitcast_type, ops);
        dest.type = DataType::F32;
    }

    if (dest.bank == RegisterBank::FPINTERNAL) {
        dest.type = DataType::F32;
        dest.num <<= 2;
        off <<= 2;
    }

    const std::size_t size_comp = get_data_type_size(dest.type);

    spv::Id bank_base = *get_reg_bank(params, dest.bank);

    // Element inside an array inside a pointer.
    spv::Id bank_base_elem_type = b.getContainedTypeId(b.getContainedTypeId(b.getTypeId(bank_base)));
    spv::Id comp_type = b.makePointer(spv::StorageClassPrivate, bank_base_elem_type);
    int insert_offset = dest.num + off;
    spv::Id elem = spv::NoResult;

    // Check the nearest avail swizzle
    int nearest_swizz_on = 0;

    for (int i = 0; i < 4; i++) {
        if (dest_mask & (1 << i)) {
            nearest_swizz_on = i;
            break;
        }
    }

    // Floor down to nearest component that a float can hold. We originally want to optimize it to store from the first offset in float unit that writes the data.
    // But for unit size smaller than float, we have to start from the beginning in float unit.
    const int num_comp_in_float = get_packed_component_count(dest.type);
    nearest_swizz_on = nearest_swizz_on / num_comp_in_float * num_comp_in_float;

    // Number of destination words the write covers, counted from the destination's first word up to the highest masked component.
    // The source holds only the masked components, so with a sparse mask this is larger than the source component count and decides
    // whether the write reaches into the next vec4 of the bank.
    int dest_span = 0;
    for (int i = 0; i < 4; i++) {
        if (dest_mask & (1 << i))
            dest_span = i + 1;
    }

    if (dest.type != DataType::F32) {
        std::vector<spv::Id> composites;
        spv::Id vec_comp_type = utils::unwrap_type(b, b.getTypeId(source));
        int source_value_taken_count = 0;
        const int bits_per_component = dest.type == DataType::C10 ? 10 : static_cast<int>(size_comp * 8);

        const auto load_original_word = [&](int component) {
            const int word_offset = insert_offset + component / num_comp_in_float;
            const spv::Id word_vec = b.createOp(spv::OpAccessChain, comp_type, { bank_base, b.makeIntConstant(word_offset >> 2) });
            return b.createOp(spv::OpVectorExtractDynamic, type_f32, { b.createLoad(word_vec, spv::NoPrecision), b.makeIntConstant(word_offset % 4) });
        };

        // The lanes of the word that the instruction does not write keep their bits
        const auto merge_written_bits = [&](const spv::Id word, const uint32_t written_bits, const int component) {
            if (written_bits == 0xFFFFFFFFu)
                return word;
            const auto u32 = b.makeUintType(32);
            const auto original = b.createUnaryOp(spv::OpBitcast, u32, load_original_word(component));
            const auto packed = b.createUnaryOp(spv::OpBitcast, u32, word);
            const auto keep = b.createBinOp(spv::OpBitwiseAnd, u32, original, b.makeUintConstant(~written_bits));
            const auto replace = b.createBinOp(spv::OpBitwiseAnd, u32, packed, b.makeUintConstant(written_bits));
            return b.createUnaryOp(spv::OpBitcast, type_f32, b.createBinOp(spv::OpBitwiseOr, u32, keep, replace));
        };

        spv::Id halves_of_source = spv::NoResult;
        if (features.half_arithmetic && dest.type == DataType::F16) {
            b.addCapability(spv::CapabilityFloat16);
            const auto *known = find_half(utils, source);
            halves_of_source = known ? known->id : b.createUnaryOp(spv::OpFConvert, make_vector_or_scalar_type(b, b.makeFloatType(16), total_comp_source), source);
            if (!known || known->bound > half_max)
                halves_of_source = saturate_half(b, halves_of_source);
        }

        // We need to pack source
        for (auto i = 0; i < 4 - nearest_swizz_on; i += num_comp_in_float) {
            uint32_t written_bits = 0;
            for (int j = 0; j < num_comp_in_float; j++) {
                if (dest_mask & (1 << (nearest_swizz_on + i + j)))
                    written_bits |= ((1u << bits_per_component) - 1u) << (j * bits_per_component);
            }
            if (written_bits == 0) {
                composites.push_back(load_original_word(nearest_swizz_on + i));
                continue;
            }
            // Keep the existing zero-padding behavior for a touched FX10 word.
            if (dest.type == DataType::C10)
                written_bits |= 0xC0000000u;

            if (halves_of_source) {
                std::vector<spv::Id> lanes;
                for (int j = 0; j < num_comp_in_float; j++) {
                    if (!(dest_mask & (1 << (nearest_swizz_on + i + j))))
                        lanes.push_back(b.makeFloat16Constant(0.0f));
                    else if (total_comp_source == 1)
                        lanes.push_back(halves_of_source);
                    else
                        lanes.push_back(b.createCompositeExtract(halves_of_source, b.makeFloatType(16), std::min(source_value_taken_count++, static_cast<int>(total_comp_source) - 1)));
                }
                const spv::Id pair = b.createCompositeConstruct(b.makeVectorType(b.makeFloatType(16), 2), lanes);
                // through uint: the Adreno 750 driver refuses a program that reinterprets two halves as one float directly
                const spv::Id word = b.createUnaryOp(spv::OpBitcast, type_f32, b.createUnaryOp(spv::OpBitcast, b.makeUintType(32), pair));
                composites.push_back(merge_written_bits(word, written_bits, nearest_swizz_on + i));
                continue;
            }

            // Shuffle to get the type out
            std::vector<spv::Id> ops;
            for (auto j = 0; j < num_comp_in_float; j++) {
                if (dest_mask & (1 << (nearest_swizz_on + i + j))) {
                    if (b.isScalar(source) || total_comp_source == 1) {
                        ops.push_back(source);
                    } else {
                        ops.push_back(b.createOp(spv::OpVectorExtractDynamic, vec_comp_type, { source, b.makeIntConstant(std::min(source_value_taken_count++, (int)total_comp_source - 1)) }));
                    }
                } else {
                    // Never decode an unwritten lane as a number: its bits may
                    // contain packed data, Inf or a NaN payload in another format.
                    ops.push_back(b.isFloatType(vec_comp_type) ? b.makeFloatConstant(0.f)
                        : b.isUintType(vec_comp_type) ? b.makeUintConstant(0) : b.makeIntConstant(0));
                }
            }

            spv::Id result_type = utils::make_vector_or_scalar_type(b, vec_comp_type, (int)ops.size());
            spv::Id result = ops.size() == 1 ? ops[0] : b.createCompositeConstruct(result_type, ops);
            result = pack_one(b, utils, features, result, dest.type);

            composites.push_back(merge_written_bits(result, written_bits, nearest_swizz_on + i));
        }

        if (composites.size() == 1) {
            // A single package
            source = composites[0];
            total_comp_source = 1;
        } else {
            spv::Id final_composite_type = b.makeVectorType(type_f32, static_cast<int>(composites.size()));

            // Composite a new vector
            source = b.createCompositeConstruct(final_composite_type, composites);
            total_comp_source = static_cast<std::uint8_t>(composites.size());
        }

        // Replace it with a full mask, since we have already pre-process this into storable F32
        dest_mask = 0b1111;
        dest_span = total_comp_source;
    }

    // Now we do store!
    if (total_comp_source == 1) {
        insert_offset += nearest_swizz_on / get_packed_component_count(dest.type);
        elem = b.createOp(spv::OpAccessChain, comp_type, { bank_base, b.makeIntConstant(insert_offset >> 2) });
        spv::Id inserted = b.createOp(spv::OpVectorInsertDynamic, bank_base_elem_type, { b.createLoad(elem, spv::NoPrecision), source, b.makeIntConstant(insert_offset % 4) });

        b.createStore(inserted, elem);
        return;
    }

    if (total_comp_source == 4 && dest_mask == 0b1111 && insert_offset % 4 == 0) {
        // Store directly
        elem = b.createOp(spv::OpAccessChain, comp_type, { bank_base, b.makeIntConstant(insert_offset >> 2) });
        b.createStore(source, elem);
        return;
    }

    std::vector<spv::IdImmediate> ops;

    // The provided source are stored in continuous order, however the dest mask may not be the same
    const int total_elem_to_copy_first_vec = 4 - (insert_offset % 4);
    std::uint32_t dest_comp_stored_so_far = 0;

    elem = b.createOp(spv::OpAccessChain, comp_type, { bank_base, b.makeIntConstant((insert_offset) >> 2) });

    ops.emplace_back(true, b.createLoad(elem, spv::NoPrecision));
    ops.emplace_back(true, source);

    for (auto i = 0; i < insert_offset % 4; i++) {
        ops.emplace_back(false, i);
    }

    for (auto i = insert_offset % 4; i < 4; i++) {
        if ((dest_comp_stored_so_far < total_comp_source) && (dest_mask & (1 << (i - (insert_offset % 4))))) {
            ops.emplace_back(false, 4 + (dest_comp_stored_so_far++));
        } else {
            ops.emplace_back(false, i);
        }
    }

    spv::Id shuffled = b.createOp(spv::OpVectorShuffle, b.makeVectorType(type_f32, 4), ops);
    b.createStore(shuffled, elem);

    // Check if there's leftover to be stored to next vec4 element.
    if ((insert_offset % 4) + dest_span > 4) {
        ops.clear();
        const int total_elem_left = ((insert_offset % 4) + dest_span) - 4;

        elem = b.createOp(spv::OpAccessChain, comp_type, { bank_base, b.makeIntConstant((insert_offset + 3) >> 2) });

        // Do an access chain
        ops.emplace_back(true, b.createLoad(elem, spv::NoPrecision));
        ops.emplace_back(true, source);

        // Start taking value that specified in the mask
        for (auto i = 0; i < total_elem_left; i++) {
            if ((dest_comp_stored_so_far < total_comp_source) && (dest_mask & (1 << (total_elem_to_copy_first_vec + i)))) {
                ops.emplace_back(false, 4 + (dest_comp_stored_so_far++));
            } else {
                ops.emplace_back(false, i);
            }
        }

        for (auto i = total_elem_left; i < 4; i++) {
            ops.emplace_back(false, i);
        }

        spv::Id shuffled = b.createOp(spv::OpVectorShuffle, bank_base_elem_type, ops);
        b.createStore(shuffled, elem);
    }
}

spv::Id make_vector_or_scalar_type(spv::Builder &b, spv::Id component, int size) {
    if (size == 1) {
        return component;
    }
    return b.makeVectorType(component, size);
}

spv::Id unwrap_type(spv::Builder &b, spv::Id type) {
    if (b.isVectorType(type)) {
        return b.getContainedTypeId(type);
    }
    return type;
}

static float get_int_normalize_range_constants(DataType type) {
    switch (type) {
    case DataType::UINT8:
        return 255.0f;
    case DataType::INT8:
        return 127.0f;
    case DataType::C10:
        // signed 10-bit, with a range of [-2, 2]
        return 255.0f;
    case DataType::UINT16:
        return 65535.0f;
    case DataType::INT16:
        return 32767.0f;
    case DataType::UINT32:
        return 4294967295.0f;
    case DataType::INT32:
        return 2147483647.0f;
    default:
        assert(false);
        return 0.0f;
    }
}

spv::Id convert_to_float(spv::Builder &b, const SpirvUtilFunctions &utils, spv::Id opr, DataType type, bool normal) {
    const auto spv_type = unwrap_type(b, b.getTypeId(opr));
    const auto comp_count = b.isVector(opr) ? b.getNumComponents(opr) : 1;
    const auto target_type = b.isVector(opr) ? b.makeVectorType(b.makeFloatType(32), comp_count) : b.makeFloatType(32);
    assert(b.isIntType(spv_type) || b.isUintType(spv_type));

    const auto is_sint = b.isIntType(spv_type);

    if (is_sint) {
        opr = b.createUnaryOp(spv::OpConvertSToF, target_type, opr);
    } else {
        opr = b.createUnaryOp(spv::OpConvertUToF, target_type, opr);
    }

    if (normal) {
        const float normalizer = b.makeFloatConstant(get_int_normalize_range_constants(type));
        const spv::Id normalizer_vec = create_constant_vector_or_scalar(b, normalizer, comp_count);

        opr = b.createBinOp(spv::OpFDiv, target_type, opr, normalizer_vec);
        if (is_sint) {
            // opr = max(-1.0f, opr) (or -2.0f for fx10)
            float lower_bound = type == DataType::C10 ? -2.f : -1.f;
            const spv::Id minus1 = create_constant_vector_or_scalar(b, b.makeFloatConstant(lower_bound), comp_count);
            opr = b.createBuiltinCall(target_type, utils.std_builtins, GLSLstd450FMax, { opr, minus1 });
        }
    }
    return opr;
}

spv::Id convert_to_int(spv::Builder &b, const SpirvUtilFunctions &utils, spv::Id opr, DataType type, bool normal) {
    const auto opr_type = b.getTypeId(opr);
    assert(b.isFloatType(unwrap_type(b, b.getTypeId(opr))));

    const auto comp_count = b.isVector(opr) ? b.getNumComponents(opr) : 1;
    const auto is_uint = is_unsigned_integer_data_type(type);
    const auto target_comp_type = is_uint ? b.makeUintType(32) : b.makeIntType(32);
    const auto target_type = b.isVector(opr) ? b.makeVectorType(target_comp_type, comp_count) : target_comp_type;

    if (normal) {
        const float constant_range = get_int_normalize_range_constants(type);
        const spv::Id normalizer = b.makeFloatConstant(constant_range);
        const auto normalizer_vec = create_constant_vector_or_scalar(b, normalizer, comp_count);
        const bool is_fx10 = type == DataType::C10; // fx10 range is [-2,2]
        const auto range_begin_vec = create_constant_vector_or_scalar(b, b.makeFloatConstant(is_uint ? 0.f : (is_fx10 ? -2.f : -1.f)), comp_count);
        const auto range_end_vec = create_constant_vector_or_scalar(b, b.makeFloatConstant(is_fx10 ? 2.f : 1.f), comp_count);

        // opr = round(clamp(opr * norm), -1, 1)
        opr = b.createBuiltinCall(opr_type, utils.std_builtins, GLSLstd450FClamp, { opr, range_begin_vec, range_end_vec });
        opr = b.createBinOp(spv::OpFMul, opr_type, opr, normalizer_vec);
        opr = b.createBuiltinCall(opr_type, utils.std_builtins, GLSLstd450Round, { opr });
    } else if (type == DataType::UINT8 || type == DataType::INT8 || type == DataType::UINT16 || type == DataType::INT16) {
        // Unscaled packing into a narrow type still saturates to its range. Converting to 32 bits first and keeping the low lane wraps
        // bright colors (300 becomes 44) and leaves negative conversions to unsigned undefined.
        // The number may be a place in memory: a NaN has to become one of the range as well.
        const float highest = get_int_normalize_range_constants(type);
        const auto range_begin_vec = create_constant_vector_or_scalar(b, b.makeFloatConstant(is_uint ? 0.f : -highest - 1.f), comp_count);
        const auto range_end_vec = create_constant_vector_or_scalar(b, b.makeFloatConstant(highest), comp_count);
        opr = b.createBuiltinCall(opr_type, utils.std_builtins, GLSLstd450NClamp, { opr, range_begin_vec, range_end_vec });
    }

    if (!is_uint) {
        opr = b.createUnaryOp(spv::OpConvertFToS, target_type, opr);
    } else {
        opr = b.createUnaryOp(spv::OpConvertFToU, target_type, opr);
    }

    return opr;
}

spv::Id add_uvec2_uint(spv::Builder &b, spv::Id vec, spv::Id to_add) {
    if (b.isConstant(to_add) && b.getConstantScalar(to_add) == 0)
        return vec;

    const spv::Id u32 = b.makeUintType(32);
    const spv::Id uvec2 = b.makeVectorType(u32, 2);
    const spv::Id add_result_type = b.makeStructResultType(u32, u32);

    if (!b.isUintType(b.getTypeId(to_add)))
        // convert i32 to u32
        to_add = b.createUnaryOp(spv::OpBitcast, u32, to_add);

    // add to_add to the lower part of vec then add the carry to the upper part of vec
    // something like this
    // uint carry;
    // vec.x = uaddCarry(vec.x, to_add, carry);
    // vec.y += carry;
    spv::Id lower = b.createCompositeExtract(vec, u32, 0);
    spv::Id lower_add = b.createBinOp(spv::OpIAddCarry, add_result_type, lower, to_add);
    spv::Id carry = b.createCompositeExtract(lower_add, u32, 1);
    spv::Id upper = b.createCompositeExtract(vec, u32, 1);
    upper = b.createBinOp(spv::OpIAdd, u32, upper, carry);
    lower = b.createCompositeExtract(lower_add, u32, 0);
    return b.createCompositeConstruct(uvec2, { lower, upper });
}

spv::Id add_uvec2_int(spv::Builder &b, spv::Id vec, spv::Id to_add_signed) {
    const spv::Id u32 = b.makeUintType(32);
    const spv::Id i32 = b.makeIntType(32);
    const spv::Id uvec2 = b.makeVectorType(u32, 2);
    const spv::Id add_result_type = b.makeStructResultType(u32, u32);

    spv::Id to_add_i = b.isUintType(b.getTypeId(to_add_signed)) ? b.createUnaryOp(spv::OpBitcast, i32, to_add_signed) : to_add_signed;
    spv::Id sign = b.createBinOp(spv::OpShiftRightArithmetic, i32, to_add_i, b.makeIntConstant(31));
    sign = b.createUnaryOp(spv::OpBitcast, u32, sign);
    spv::Id to_add = b.createUnaryOp(spv::OpBitcast, u32, to_add_i);

    spv::Id lower = b.createCompositeExtract(vec, u32, 0);
    spv::Id lower_add = b.createBinOp(spv::OpIAddCarry, add_result_type, lower, to_add);
    spv::Id carry = b.createCompositeExtract(lower_add, u32, 1);
    spv::Id upper = b.createCompositeExtract(vec, u32, 1);
    upper = b.createBinOp(spv::OpIAdd, u32, upper, carry);
    upper = b.createBinOp(spv::OpIAdd, u32, upper, sign); // sign extension of the offset
    lower = b.createCompositeExtract(lower_add, u32, 0);
    return b.createCompositeConstruct(uvec2, { lower, upper });
}

} // namespace shader::usse::utils
