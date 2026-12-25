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

#include <shader/usse_translator.h>

#include <SPIRV/GLSL.std.450.h>
#include <SPIRV/SpvBuilder.h>

#include <shader/usse_decoder_helpers.h>
#include <shader/usse_disasm.h>
#include <shader/usse_types.h>
#include <shader/thread_buffer_bounds.h>
#include <util/log.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <numeric>

using namespace shader;
using namespace usse;

bool USSETranslatorVisitor::vmov(
    ExtPredicate pred,
    bool skipinv,
    Imm1 test_bit_2,
    Imm1 src0_comp_sel,
    bool syncstart,
    Imm1 dest_bank_ext,
    Imm1 end_or_src0_bank_ext,
    Imm1 src1_bank_ext,
    Imm1 src2_bank_ext,
    MoveType move_type,
    RepeatCount repeat_count,
    bool nosched,
    DataType move_data_type,
    Imm1 test_bit_1,
    Imm4 src0_swiz,
    Imm1 src0_bank_sel,
    Imm2 dest_bank_sel,
    Imm2 src1_bank_sel,
    Imm2 src2_bank_sel,
    Imm4 dest_mask,
    Imm6 dest_n,
    Imm6 src0_n,
    Imm6 src1_n,
    Imm6 src2_n) {
    Instruction inst;

    static const Opcode tb_decode_vmov[] = {
        Opcode::VMOV,
        Opcode::VMOVC,
        Opcode::VMOVCU8,
        Opcode::INVALID,
    };

    inst.opcode = tb_decode_vmov[(Imm3)move_type];
    // TODO: dest mask
    // TODO: flags

    const bool is_double_regs = move_data_type == DataType::C10 || move_data_type == DataType::F16 || move_data_type == DataType::F32;
    const bool is_conditional = (move_type != MoveType::UNCONDITIONAL);
    const bool is_u8_conditional = inst.opcode == Opcode::VMOVCU8;

    // Decode operands
    uint8_t reg_bits = is_double_regs ? 7 : 6;

    inst.opr.dest = decode_dest(inst.opr.dest, dest_n, dest_bank_sel, dest_bank_ext, is_double_regs, reg_bits, m_second_program);
    inst.opr.src1 = decode_src12(inst.opr.src1, src1_n, src1_bank_sel, src1_bank_ext, is_double_regs, reg_bits, m_second_program);

    if (move_data_type == DataType::F16 || move_data_type == DataType::F32)
        dest_mask = decode_write_mask(inst.opr.dest.bank, dest_mask, move_data_type == DataType::F16);
    else if (!is_double_regs)
        // only floating point moves are vectorized
        dest_mask = 0b1;

    // Velocity uses a vec4 table, non-extended, so i assumes type=vec4, extended=false
    inst.opr.src1.swizzle = is_double_regs ? decode_vec34_swizzle(src0_swiz, false, 2) : (Swizzle4 SWIZZLE_CHANNEL_4_DEFAULT);

    inst.opr.src1.type = move_data_type;
    inst.opr.dest.type = move_data_type;

    // An unconditional f16 move between register-file registers copies the 16-bit lanes untouched; programs use it
    // to move packed non-f16 data (e.g. U8x4 native colour into o0). Going through unpackHalf/packHalf at relaxed
    // precision rewrites lanes that decode as NaN/Inf or denormals, so move the raw bits instead. Internal registers
    // hold f16 values widened to f32 and constants/immediates are decoded values, so those keep the float path.
    const auto is_raw_f16_bank = [](const Operand &op) {
        return op.bank != RegisterBank::FPINTERNAL && op.bank != RegisterBank::FPCONSTANT && op.bank != RegisterBank::IMMEDIATE
            && op.bank != RegisterBank::SPECIAL && op.bank != RegisterBank::GLOBAL && op.bank != RegisterBank::PREDICATE
            && op.bank != RegisterBank::INDEX;
    };
    // constant swizzle channels (0, 1, 0.5) are float values, not lanes
    const auto swizzle_reads_lanes_only = [&]() {
        for (int i = 0; i < 4; i++) {
            if (!(dest_mask & (1 << i)))
                continue;
            const auto ch = inst.opr.src1.swizzle[i];
            if (ch != SwizzleChannel::C_X && ch != SwizzleChannel::C_Y && ch != SwizzleChannel::C_Z && ch != SwizzleChannel::C_W)
                return false;
        }
        return true;
    };
    if (!is_conditional && move_data_type == DataType::F16 && inst.opr.src1.flags == 0
        && is_raw_f16_bank(inst.opr.src1) && is_raw_f16_bank(inst.opr.dest) && swizzle_reads_lanes_only()) {
        inst.opr.src1.type = DataType::UINT16;
        inst.opr.dest.type = DataType::UINT16;
    }

    // TODO: adjust dest mask if needed
    CompareMethod compare_method = CompareMethod::NE_ZERO;
    spv::Op compare_op = spv::OpAny;

    const DataType test_type = is_u8_conditional ? DataType::UINT8 : move_data_type;
    const bool is_test_signed = is_signed_integer_data_type(test_type);
    const bool is_test_unsigned = is_unsigned_integer_data_type(test_type);
    const bool is_test_integer = is_test_signed || is_test_unsigned;

    if (is_conditional) {
        compare_method = static_cast<CompareMethod>((test_bit_2 << 1) | test_bit_1);
        inst.opr.src0 = decode_src0(inst.opr.src0, src0_n, src0_bank_sel, end_or_src0_bank_ext, is_double_regs, reg_bits, m_second_program);
        inst.opr.src0.type = test_type;
        inst.opr.src2 = decode_src12(inst.opr.src2, src2_n, src2_bank_sel, src2_bank_ext, is_double_regs, reg_bits, m_second_program);
        inst.opr.src2.type = move_data_type;

        if (src0_comp_sel) {
            inst.opr.src0.swizzle = inst.opr.src1.swizzle;
        }

        inst.opr.src2.swizzle = inst.opr.src1.swizzle;

        switch (compare_method) {
        case CompareMethod::LT_ZERO:
            if (is_test_unsigned)
                compare_op = spv::Op::OpULessThan;
            else if (is_test_signed)
                compare_op = spv::Op::OpSLessThan;
            else
                compare_op = spv::Op::OpFOrdLessThan;
            break;
        case CompareMethod::LTE_ZERO:
            if (is_test_unsigned)
                compare_op = spv::Op::OpULessThanEqual;
            else if (is_test_signed)
                compare_op = spv::Op::OpSLessThanEqual;
            else
                compare_op = spv::Op::OpFOrdLessThanEqual;
            break;
        case CompareMethod::NE_ZERO:
            if (is_test_integer)
                compare_op = spv::Op::OpINotEqual;
            else
                compare_op = spv::Op::OpFOrdNotEqual;
            break;
        case CompareMethod::EQ_ZERO:
            if (is_test_integer)
                compare_op = spv::Op::OpIEqual;
            else
                compare_op = spv::Op::OpFOrdEqual;
            break;
        }
    }

    // Operands of the SPECIAL bank never get here: the operand decoders resolve them to the FPCONSTANT bank (constants) or the GLOBAL
    // bank (global registers, modelled by load()/store() in usse_utilities.cpp), so there is nothing left to reject.

    // Recompile

    m_b.setDebugSourceLocation(m_recompiler.cur_pc, nullptr);

    if ((move_data_type == DataType::F16) || (move_data_type == DataType::F32)) {
        set_repeat_multiplier(2, 2, 2, 2);
    } else {
        set_repeat_multiplier(1, 1, 1, 1);
    }

    BEGIN_REPEAT(repeat_count)
    GET_REPEAT(inst, RepeatMode::SLMSI);

    if (disasm::enabled()) {
        std::string conditional_str;
        if (is_conditional) {
            std::string expr;
            switch (compare_method) {
            case CompareMethod::LT_ZERO:
                expr = "<";
                break;
            case CompareMethod::LTE_ZERO:
                expr = "<=";
                break;
            case CompareMethod::EQ_ZERO:
                expr = "==";
                break;
            case CompareMethod::NE_ZERO:
                expr = "!=";
                break;
            }
            conditional_str = fmt::format(" ({} {} vec(0)) ?", disasm::operand_to_str(inst.opr.src0, dest_mask), expr);
        }

        const std::string disasm_str = fmt::format("{:016x}: {}{}.{} {}{} {} {}", m_instr, disasm::e_predicate_str(pred), disasm::opcode_str(inst.opcode), disasm::data_type_str(move_data_type),
            disasm::operand_to_str(inst.opr.dest, dest_mask, dest_repeat_offset), conditional_str, disasm::operand_to_str(inst.opr.src1, dest_mask, src1_repeat_offset),
            is_conditional ? fmt::format(": {}", disasm::operand_to_str(inst.opr.src2, dest_mask, src2_repeat_offset)) : "");

        LOG_DISASM("{}", disasm_str);
    }

    spv::Id source_to_compare_with_0 = spv::NoResult;
    spv::Id source_1 = load(inst.opr.src1, dest_mask, src1_repeat_offset);
    spv::Id source_2 = spv::NoResult;
    spv::Id result = spv::NoResult;

    if (source_1 == spv::NoResult) {
        LOG_ERROR("Source not Loaded");
        return false;
    }

    if (is_conditional) {
        source_to_compare_with_0 = load(inst.opr.src0, dest_mask, src0_repeat_offset);
        source_2 = load(inst.opr.src2, dest_mask, src2_repeat_offset);
        spv::Id result_type = m_b.getTypeId(source_2);
        spv::Id v0_comp_type = is_test_unsigned ? m_b.makeUintType(32) : (is_test_signed ? m_b.makeIntType(32) : m_b.makeFloatType(32));
        spv::Id v0_type = utils::make_vector_or_scalar_type(m_b, v0_comp_type, m_b.getNumComponents(source_2));
        spv::Id v0 = utils::make_uniform_vector_from_type(m_b, v0_type, 0);

        bool source_2_first = false;

        if (compare_op != spv::OpAny) {
            // Merely do what the instruction does
            // First compare source0 with vector 0
            spv::Id cond_result = m_b.createOp(compare_op, utils::make_vector_or_scalar_type(m_b, m_b.makeBoolType(), m_b.getNumComponents(source_to_compare_with_0)),
                { source_to_compare_with_0, v0 });

            // SPIR-V before 1.4 requires OpSelect's condition to have the same
            // component count as its vector result.
            const int result_components = m_b.getNumComponents(source_2);
            if (m_b.getNumComponents(cond_result) == 1 && result_components > 1) {
                const spv::Id bool_vector_type = m_b.makeVectorType(m_b.makeBoolType(), result_components);
                const std::vector<spv::Id> conditions(result_components, cond_result);
                cond_result = m_b.createCompositeConstruct(bool_vector_type, conditions);
            }

            // For each component, if the compare result is true, move the equivalent component from source1 to dest,
            // else the same thing with source2
            // This behavior matches with OpSelect, so use it. Since IMix doesn't exist (really)
            result = m_b.createOp(spv::OpSelect, result_type, { cond_result, source_1, source_2 });
        } else {
            // We optimize the float case. We can make the GPU use native float instructions without touching bool or integers
            // Taking advantage of the mix function: if we use absolute 0 and 1 as the lerp, we got the equivalent of:
            // mix(a, b, c) with c.comp is either 0 or 1 <=> if c.comp == 0 return a else return b.
            switch (compare_method) {
            case CompareMethod::LT_ZERO: {
                // For each component: if source0.comp < 0 return 0 else return 1
                // That means if we use mix, it should be mix(src1, src2, step_result)
                result = m_b.createBuiltinCall(result_type, std_builtins, GLSLstd450Step, { v0, source_to_compare_with_0 });
                source_2_first = false;
                break;
            }

            case CompareMethod::LTE_ZERO: {
                // For each component: if 0 < source0.comp return 0 else return 1
                // Or, if we turn it around: if source0.comp <= 0 return 1 else return 0
                // That means if we use mix, it should be mix(src2, src1, step_result)
                result = m_b.createBuiltinCall(result_type, std_builtins, GLSLstd450Step, { source_to_compare_with_0, v0 });
                source_2_first = true;
                break;
            }

            case CompareMethod::NE_ZERO:
            case CompareMethod::EQ_ZERO: {
                // Taking advantage of the sign and absolute instruction
                // The sign instruction returns 0 if the component equals to 0, else 1 if positive, -1 if negative
                // That means if we absolute the sign result, we got 0 if component equals to 0, else we got 1.
                // src2 will be first for Not equal case.
                result = m_b.createBuiltinCall(result_type, std_builtins, GLSLstd450FSign, { source_to_compare_with_0 });
                result = m_b.createBuiltinCall(result_type, std_builtins, GLSLstd450FAbs, { result });

                if (compare_method == CompareMethod::NE_ZERO) {
                    source_2_first = true;
                }

                break;
            }

            default: {
                LOG_ERROR("Unknown compare method: {}", static_cast<int>(compare_method));
                return false;
            }
            }

            // Mixing!! I'm like a little witch!!
            result = m_b.createBuiltinCall(result_type, std_builtins, GLSLstd450FMix, { source_2_first ? source_2 : source_1, source_2_first ? source_1 : source_2, result });
        }
    } else {
        result = source_1;
    }

    store(inst.opr.dest, result, dest_mask, dest_repeat_offset);

    END_REPEAT()

    reset_repeat_multiplier();
    return true;
}

bool USSETranslatorVisitor::vpck(
    ExtPredicate pred,
    bool skipinv,
    bool nosched,
    Imm1 unknown,
    bool syncstart,
    Imm1 dest_bank_ext,
    Imm1 end,
    Imm1 src1_bank_ext,
    Imm1 src2_bank_ext,
    RepeatCount repeat_count,
    Imm3 src_fmt,
    Imm3 dest_fmt,
    Imm4 dest_mask,
    Imm2 dest_bank_sel,
    Imm2 src1_bank_sel,
    Imm2 src2_bank_sel,
    Imm7 dest_n,
    Imm2 comp_sel_3,
    Imm1 scale,
    Imm2 comp_sel_1,
    Imm2 comp_sel_2,
    Imm6 src1_n,
    Imm1 comp0_sel_bit1,
    Imm6 src2_n,
    Imm1 comp_sel_0_bit0) {
    Instruction inst;

    // TODO: There are some combinations that are invalid.
    const DataType dest_data_type_table[] = {
        DataType::UINT8,
        DataType::INT8,
        DataType::O8,
        DataType::UINT16,
        DataType::INT16,
        DataType::F16,
        DataType::F32,
        DataType::C10
    };

    const DataType src_data_type_table[] = {
        DataType::UINT8,
        DataType::INT8,
        DataType::O8,
        DataType::UINT16,
        DataType::INT16,
        DataType::F16,
        DataType::F32,
        DataType::C10
    };

    const Opcode op_table[][static_cast<int>(DataType::TOTAL_TYPE)] = {
        { Opcode::VPCKU8U8,
            Opcode::VPCKU8S8,
            Opcode::VPCKU8O8,
            Opcode::VPCKU8U16,
            Opcode::VPCKU8S16,
            Opcode::VPCKU8F16,
            Opcode::VPCKU8F32,
            Opcode::INVALID },
        { Opcode::VPCKS8U8,
            Opcode::VPCKS8S8,
            Opcode::VPCKS8O8,
            Opcode::VPCKS8U16,
            Opcode::VPCKS8S16,
            Opcode::VPCKS8F16,
            Opcode::VPCKS8F32,
            Opcode::INVALID },
        { Opcode::VPCKO8U8,
            Opcode::VPCKO8S8,
            Opcode::VPCKO8O8,
            Opcode::VPCKO8U16,
            Opcode::VPCKO8S16,
            Opcode::VPCKO8F16,
            Opcode::VPCKO8F32,
            Opcode::INVALID },
        { Opcode::VPCKU16U8,
            Opcode::VPCKU16S8,
            Opcode::VPCKU16O8,
            Opcode::VPCKU16U16,
            Opcode::VPCKU16S16,
            Opcode::VPCKU16F16,
            Opcode::VPCKU16F32,
            Opcode::INVALID },
        { Opcode::VPCKS16U8,
            Opcode::VPCKS16S8,
            Opcode::VPCKS16O8,
            Opcode::VPCKS16U16,
            Opcode::VPCKS16S16,
            Opcode::VPCKS16F16,
            Opcode::VPCKS16F32,
            Opcode::INVALID },
        { Opcode::VPCKF16U8,
            Opcode::VPCKF16S8,
            Opcode::VPCKF16O8,
            Opcode::VPCKF16U16,
            Opcode::VPCKF16S16,
            Opcode::VPCKF16F16,
            Opcode::VPCKF16F32,
            Opcode::VPCKF16C10 },
        { Opcode::VPCKF32U8,
            Opcode::VPCKF32S8,
            Opcode::VPCKF32O8,
            Opcode::VPCKF32U16,
            Opcode::VPCKF32S16,
            Opcode::VPCKF32F16,
            Opcode::VPCKF32F32,
            Opcode::VPCKF32C10 },
        { Opcode::INVALID,
            Opcode::INVALID,
            Opcode::INVALID,
            Opcode::INVALID,
            Opcode::INVALID,
            Opcode::VPCKC10F16,
            Opcode::VPCKC10F32,
            Opcode::VPCKC10C10 }
    };

    inst.opcode = op_table[dest_fmt][src_fmt];

    const std::string disasm_str = disasm::enabled() ? fmt::format("{:016x}: {}{}", m_instr, disasm::e_predicate_str(pred), disasm::opcode_str(inst.opcode)) : std::string{};

    inst.opr.dest.type = dest_data_type_table[dest_fmt];
    inst.opr.src1.type = src_data_type_table[src_fmt];

    inst.opr.dest = decode_dest(inst.opr.dest, dest_n, dest_bank_sel, dest_bank_ext, false, 7, m_second_program);

    bool should_src1_dreg = true;

    if (!is_float_data_type(inst.opr.src1.type)) {
        // For non-float source,
        src1_n = comp0_sel_bit1 | (src1_n << 1);
        should_src1_dreg = false;
    }

    inst.opr.src1 = decode_src12(inst.opr.src1, src1_n, src1_bank_sel, src1_bank_ext, should_src1_dreg, 7, m_second_program);
    inst.opr.src2 = decode_src12(inst.opr.src2, src2_n, src2_bank_sel, src2_bank_ext, true, 7, m_second_program);

    // Operands of the SPECIAL bank never get here: the operand decoders resolve them to the FPCONSTANT bank (constants) or the GLOBAL
    // bank (global registers, modelled by load()/store() in usse_utilities.cpp), so there is nothing left to reject.

    Imm2 comp_sel_0 = comp_sel_0_bit0;

    if (inst.opr.src1.type == DataType::F32)
        comp_sel_0 |= (comp0_sel_bit1 & 1) << 1;
    else
        comp_sel_0 |= (src2_n & 1) << 1;

    inst.opr.src1.swizzle = SWIZZLE_CHANNEL_4_CAST(comp_sel_0, comp_sel_1, comp_sel_2, comp_sel_3);

    // For some occasions the swizzle needs to cycle from the first components to the first bit that was on in the dest mask.
    bool no_swizzle_cycle_to_mask = (is_float_data_type(inst.opr.src1.type) && is_float_data_type(inst.opr.dest.type))
        || (scale && ((inst.opr.src1.type == DataType::UINT8) || (inst.opr.dest.type == DataType::UINT8)));

    bool should_use_src2 = false;
    constexpr Imm4 CONTIGUOUS_MASKS[] = { 0b1, 0b11, 0b111, 0b1111 };

    if (inst.opr.src1.type == DataType::F32 && inst.opr.src2.bank != RegisterBank::IMMEDIATE) {
        const bool is_two_source_same = inst.opr.src1.num == inst.opr.src2.num && inst.opr.src1.bank == inst.opr.src2.bank;
        const bool is_contiguous = std::any_of(std::begin(CONTIGUOUS_MASKS), std::end(CONTIGUOUS_MASKS), [&dest_mask](const auto mask) { return dest_mask == mask; });
        if (!is_default(inst.opr.src1.swizzle, dest_mask_to_comp_count(dest_mask)) || !is_two_source_same || !is_contiguous) {
            should_use_src2 = true;
        }
    }

    if (!no_swizzle_cycle_to_mask) {
        shader::usse::Swizzle4 swizz_temp = inst.opr.src1.swizzle;
        const bool check_only_two_swizz = (inst.opr.src1.type == DataType::UINT8) || (inst.opr.dest.type == DataType::UINT8);

        int swizz_src_taken = 0;

        // Cycle through swizzle with only one source
        for (int i = 0; i < 4; i++) {
            if (dest_mask & (1 << i)) {
                if (check_only_two_swizz && (dest_mask == 0b1111)) {
                    inst.opr.src1.swizzle[i] = swizz_temp[i % 2];
                } else {
                    inst.opr.src1.swizzle[i] = swizz_temp[swizz_src_taken++];
                }
            }
        }
    }

    // Recompile
    m_b.setDebugSourceLocation(m_recompiler.cur_pc, nullptr);

    // Doing this extra dest type check for future change in case I'm wrong (pent0)
    if (is_integer_data_type(inst.opr.dest.type)) {
        if (is_float_data_type(inst.opr.src1.type)) {
            set_repeat_multiplier(1, 2, 2, 1);
        } else {
            set_repeat_multiplier(1, 1, 1, 1);
        }
    } else {
        if (is_float_data_type(inst.opr.src1.type)) {
            set_repeat_multiplier(1, 2, 2, 1);
        } else {
            set_repeat_multiplier(1, 1, 1, 1);
        }
    }

    BEGIN_REPEAT(repeat_count)
    GET_REPEAT(inst, RepeatMode::SLMSI);

    if (should_use_src2) {
        // TODO correctly log
        LOG_DISASM("{} {} ({} {}) [{}]", disasm_str, disasm::operand_to_str(inst.opr.dest, dest_mask, dest_repeat_offset),
            disasm::operand_to_str(inst.opr.src1, dest_mask, src1_repeat_offset),
            disasm::operand_to_str(inst.opr.src2, 0b1111, src2_repeat_offset), scale ? "scale" : "noscale");
    } else {
        LOG_DISASM("{} {} {} [{}]", disasm_str, disasm::operand_to_str(inst.opr.dest, dest_mask, dest_repeat_offset),
            disasm::operand_to_str(inst.opr.src1, dest_mask, src1_repeat_offset), scale ? "scale" : "noscale");
    }

    spv::Id source = load(inst.opr.src1, dest_mask, src1_repeat_offset);

    if (source == spv::NoResult) {
        LOG_ERROR("Source not loaded");
        return false;
    }

    if (should_use_src2) {
        Operand src1 = inst.opr.src1;
        Operand src2 = inst.opr.src2;
        src1.swizzle = SWIZZLE_CHANNEL_4_DEFAULT;
        src2.swizzle = SWIZZLE_CHANNEL_4_DEFAULT;
        spv::Id source1 = load(src1, 0b11, src1_repeat_offset);
        spv::Id source2 = load(src2, 0b11, src2_repeat_offset);
        source = utils::finalize(m_b, source1, source2, inst.opr.src1.swizzle, m_b.makeIntConstant(0), dest_mask);
    }

    // source is int destination is float
    if (is_float_data_type(inst.opr.dest.type) && !is_float_data_type(inst.opr.src1.type)) {
        source = utils::convert_to_float(m_b, m_util_funcs, source, inst.opr.src1.type, scale);
    }

    // source is float destination is int
    if (!is_float_data_type(inst.opr.dest.type) && is_float_data_type(inst.opr.src1.type)) {
        source = utils::convert_to_int(m_b, m_util_funcs, source, inst.opr.dest.type, scale);
    }

    const int type_size = get_data_type_size(inst.opr.dest.type);
    const uint32_t base_reg = (inst.opr.dest.num + dest_repeat_offset) & 0xFFFFFF;
    const auto byte_key = [&](uint32_t word) {
        return (static_cast<uint32_t>(inst.opr.dest.bank) << 24) | (word & 0xFFFFFF);
    };
    const auto bytes_written = [&](uint32_t word) -> std::uint8_t {
        const auto ite = m_vpck_written_bytes.find(byte_key(word));
        return (ite == m_vpck_written_bytes.end()) ? 0 : ite->second;
    };

    Imm4 store_mask = dest_mask;
    if (is_integer_data_type(inst.opr.dest.type) && type_size < 4) {
        const int pack = (type_size == 1) ? 4 : 2;
        Imm4 expanded = 0;
        for (int s = 0; s < 4; s += pack) {
            Imm4 slot_bits = ((1 << pack) - 1) << s;
            if (dest_mask & slot_bits)
                expanded |= slot_bits;
        }

        Imm4 zero_lanes = 0;
        for (int i = 0; i < 4; i++) {
            if (!(expanded & (1 << i)) || (dest_mask & (1 << i)))
                continue;
            const uint32_t byte_off = i * type_size;
            const std::uint8_t lane_bytes = static_cast<std::uint8_t>(((1u << type_size) - 1) << (byte_off % 4));
            if ((bytes_written(base_reg + byte_off / 4) & lane_bytes) == 0)
                zero_lanes |= static_cast<Imm4>(1 << i);
        }
        const Imm4 target_mask = dest_mask | zero_lanes;

        if (zero_lanes != 0) {
            spv::Id comp_type = m_b.isScalar(source) ? m_b.getTypeId(source) : m_b.getContainedTypeId(m_b.getTypeId(source));
            spv::Id zero_val = m_b.isUintType(comp_type) ? m_b.makeUintConstant(0) : m_b.makeIntConstant(0);

            std::vector<spv::Id> comps;
            int src_idx = 0;
            for (int i = 0; i < 4; i++) {
                if (!(target_mask & (1 << i)))
                    continue;
                if (dest_mask & (1 << i)) {
                    if (m_b.getNumComponents(source) == 1)
                        comps.push_back(source);
                    else
                        comps.push_back(m_b.createCompositeExtract(source, comp_type, src_idx));
                    src_idx++;
                } else {
                    comps.push_back(zero_val);
                }
            }

            if (comps.size() == 1) {
                source = comps[0];
            } else {
                source = m_b.createCompositeConstruct(utils::make_vector_or_scalar_type(m_b, comp_type, static_cast<int>(comps.size())), comps);
            }
            store_mask = target_mask;
        }
    }

    for (int i = 0; i < 4; i++) {
        if (!(store_mask & (1 << i)))
            continue;
        const uint32_t byte_off = i * type_size;
        const std::uint8_t lane_bytes = static_cast<std::uint8_t>(((type_size >= 4) ? 0xFu : ((1u << type_size) - 1)) << (byte_off % 4));
        m_vpck_written_bytes[byte_key(base_reg + byte_off / 4)] |= lane_bytes;
    }

    m_store_from_vpck = true;
    store(inst.opr.dest, source, store_mask, dest_repeat_offset);
    m_store_from_vpck = false;

    END_REPEAT()

    reset_repeat_multiplier();

    return true;
}

bool USSETranslatorVisitor::vldst(
    Imm2 op1,
    ExtPredicate pred,
    Imm1 skipinv,
    Imm1 nosched,
    Imm1 moe_expand,
    Imm1 sync_start,
    Imm1 cache_ext,
    Imm1 src0_bank_ext,
    Imm1 src1_bank_ext,
    Imm1 src2_bank_ext,
    Imm4 mask_count,
    Imm2 addr_mode,
    Imm2 mode,
    Imm1 dest_bank_primattr,
    Imm1 range_enable,
    Imm2 data_type,
    Imm1 increment_or_decrement,
    Imm1 src0_bank,
    Imm1 cache_by_pass12,
    Imm1 drc_sel,
    Imm2 src1_bank,
    Imm2 src2_bank,
    Imm7 dest_n,
    Imm7 src0_n,
    Imm7 src1_n,
    Imm7 src2_n) {
    // TODO:
    // - Post or pre or any increment mode.

    Instruction inst;
    switch (op1) {
    case 1:
        inst.opcode = Opcode::LDR;
        break;
    case 2:
        inst.opcode = Opcode::STR;
        break;
    default:
        LOG_ERROR("Unknown load/store operation {}", op1);
        return true;
    }
    const bool is_store = inst.opcode == Opcode::STR;
    DataType type_to_ldst = DataType::UNK;

    switch (data_type) {
    case 0:
        type_to_ldst = DataType::F32;
        break;

    case 1:
        type_to_ldst = DataType::INT16;
        break;

    case 2:
        type_to_ldst = DataType::INT8;
        break;

    default:
        break;
    }

    const int total_number_to_fetch = mask_count + 1;
    const int total_bytes_fo_fetch = get_data_type_size(type_to_ldst) * total_number_to_fetch;

    inst.opr.src0 = decode_src0(inst.opr.src0, src0_n, src0_bank, src0_bank_ext, false, 7, m_second_program);
    inst.opr.src1 = decode_src12(inst.opr.src1, src1_n, src1_bank, src1_bank_ext, false, 7, m_second_program);
    inst.opr.src2 = decode_src12(inst.opr.src2, src2_n, src2_bank, src2_bank_ext, false, 7, m_second_program);

    inst.opr.src0.type = DataType::INT32;
    inst.opr.src1.type = DataType::INT32;
    inst.opr.src2.type = DataType::INT32;

    Operand to_store;
    if (is_store) {
        inst.opr.src2.type = type_to_ldst;
        to_store = inst.opr.src2;
    } else {
        if (is_translating_secondary_program()) {
            to_store.bank = RegisterBank::SECATTR;
        } else {
            if (dest_bank_primattr) {
                to_store.bank = RegisterBank::PRIMATTR;
            } else {
                to_store.bank = RegisterBank::TEMP;
            }
        }

        to_store.num = dest_n;
        if (m_features.enable_memory_mapping)
            to_store.type = type_to_ldst;
        else
            to_store.type = DataType::F32;
    }

    if (inst.opr.src1.bank == RegisterBank::IMMEDIATE) {
        inst.opr.src1.num *= get_data_type_size(type_to_ldst);
    }

    // right now proper repeat is implemented only for the store operation
    const int repeat_count = is_store ? mask_count : 0;
    set_repeat_multiplier(1, 1, 1, 1);
    BEGIN_REPEAT(repeat_count)
    GET_REPEAT(inst, RepeatMode::SLMSI)

    const int current_bytes_to_fetch = is_store ? 4 : total_bytes_fo_fetch;
    const int current_number_to_fetch = is_store ? 1 : total_number_to_fetch;

    const int to_store_offset = is_store ? src2_repeat_offset : 0;
    const int src0_offset = is_store ? src0_repeat_offset : 0;
    const int src1_offset = is_store ? dest_repeat_offset : 0;
    const int src2_offset = 0; // not used when storing

    const std::string disasm_str = disasm::enabled() ? fmt::format("{:016x}: {}{}", m_instr, disasm::e_predicate_str(pred), disasm::opcode_str(inst.opcode)) : std::string{};
    LOG_DISASM("{} {} ({} + {} + {}) [{} bytes]", disasm_str, disasm::operand_to_str(to_store, 0b1, to_store_offset),
        disasm::operand_to_str(inst.opr.src0, 0b1, src0_offset),
        disasm::operand_to_str(inst.opr.src1, 0b1, src1_offset), is_store ? "0" : disasm::operand_to_str(inst.opr.src2, 0b1, src2_offset), current_bytes_to_fetch);

    // The texture and literal buffers are not memory the GPU can read: the texture buffer holds the (translation-time) texture unit of each slot,
    // the literal buffer is constant data of the program. Reads are resolved here instead of going through the memory paths below.
    const bool is_texture_buffer = inst.opr.src0.bank == RegisterBank::SECATTR && inst.opr.src0.num == m_spirv_params.texture_buffer_sa_offset;
    const bool is_literal_buffer = inst.opr.src0.bank == RegisterBank::SECATTR && inst.opr.src0.num == m_spirv_params.literal_buffer_sa_offset;
    if (is_texture_buffer || is_literal_buffer) {
        const int element_size = get_data_type_size(type_to_ldst);
        if (type_to_ldst == DataType::UNK || element_size <= 0) {
            LOG_ERROR("Literal/texture buffer access with an unknown data type");
            return false;
        }

        const int element_count = current_number_to_fetch;
        const spv::Id type_u32 = m_b.makeUintType(32);
        const spv::Id type_i32 = m_b.makeIntType(32);

        // Byte offset of the access inside the buffer. Loads add src1 and src2, stores only src1 (src2 is the data register). Immediate
        // operands make it a translation-time constant; register operands (indexed by a runtime value) make it a runtime value. A register
        // src1 is based on 0x10000 like the memory path below (UNVERIFIED for these two buffers: no corpus shader indexes them by register).
        const bool src1_const = inst.opr.src1.bank == RegisterBank::IMMEDIATE;
        const bool src2_const = is_store || inst.opr.src2.bank == RegisterBank::IMMEDIATE;
        const bool offset_const = src1_const && src2_const;
        int const_offset = is_texture_buffer ? m_spirv_params.texture_buffer_base : m_spirv_params.literal_buffer_base;
        if (src1_const)
            const_offset += static_cast<int>(inst.opr.src1.num);
        if (!is_store && inst.opr.src2.bank == RegisterBank::IMMEDIATE)
            const_offset += static_cast<int>(inst.opr.src2.num);

        spv::Id runtime_offset = spv::NoResult;
        if (!offset_const) {
            runtime_offset = m_b.makeIntConstant(const_offset);
            if (!src1_const) {
                const spv::Id v = load(inst.opr.src1, 0b1, src1_offset);
                if (v == spv::NoResult)
                    return false;
                runtime_offset = m_b.createBinOp(spv::OpIAdd, type_i32, runtime_offset, m_b.createBinOp(spv::OpISub, type_i32, v, m_b.makeIntConstant(0x10000)));
            }
            if (!src2_const) {
                const spv::Id v = load(inst.opr.src2, 0b1, src2_offset);
                if (v == spv::NoResult)
                    return false;
                runtime_offset = m_b.createBinOp(spv::OpIAdd, type_i32, runtime_offset, v);
            }
        }

        if (is_texture_buffer) {
            if (is_store || type_to_ldst != DataType::F32) {
                LOG_ERROR("Unsupported texture buffer {}", is_store ? "store" : "access with a non-32-bit data type");
                return false;
            }

            // The slot a texture occupies in the texture buffer is chosen by the shader compiler and is not the texture unit
            const SceGxmDependentSampler *tb_layout = m_program.texture_buffer_dependent_sampler();
            const auto unit_of_slot = [&](int slot) {
                int texture_unit = slot;
                for (uint32_t i = 0; i < m_program.texture_buffer_dependent_sampler_count; i++) {
                    if (tb_layout[i].resource_index_layout_offset % 4 != 0)
                        continue;
                    if (tb_layout[i].sa_offset / 4 == slot) {
                        texture_unit = tb_layout[i].resource_index_layout_offset / 4;
                        break;
                    }
                }
                return texture_unit;
            };

            // we store the texture index in the first texture register (word 0 of a 4-word slot), we don't do anything with the other 3
            for (int i = 0; i < element_count; i++) {
                Operand index_dest = to_store;
                index_dest.type = DataType::INT32;
                index_dest.num = to_store.num + i;

                if (offset_const) {
                    const int word = const_offset / static_cast<int>(sizeof(uint32_t)) + i;
                    if (word % 4 != 0)
                        continue;
                    const int slot = word / 4;
                    const int texture_unit = unit_of_slot(slot);
                    if (texture_unit != slot)
                        LOG_INFO("Texture buffer slot {} holds texture unit {}", slot, texture_unit);
                    store(index_dest, m_b.makeIntConstant(texture_unit), 0b1);
                } else {
                    // runtime slot: select the unit through the compile-time slot table. The first word of a slot gets the unit, other words keep their value.
                    const spv::Id word = m_b.createBinOp(spv::OpIAdd, type_i32, m_b.createBinOp(spv::OpShiftRightArithmetic, type_i32, runtime_offset, m_b.makeIntConstant(2)), m_b.makeIntConstant(i));
                    const spv::Id slot = m_b.createBinOp(spv::OpShiftRightArithmetic, type_i32, word, m_b.makeIntConstant(2));
                    spv::Id unit = slot;
                    for (uint32_t k = 0; k < m_program.texture_buffer_dependent_sampler_count; k++) {
                        if (tb_layout[k].resource_index_layout_offset % 4 != 0)
                            continue;
                        const spv::Id is_slot = m_b.createBinOp(spv::OpIEqual, m_b.makeBoolType(), slot, m_b.makeIntConstant(tb_layout[k].sa_offset / 4));
                        unit = m_b.createTriOp(spv::OpSelect, type_i32, is_slot, m_b.makeIntConstant(tb_layout[k].resource_index_layout_offset / 4), unit);
                    }
                    const spv::Id aligned = m_b.createBinOp(spv::OpIEqual, m_b.makeBoolType(), m_b.createBinOp(spv::OpBitwiseAnd, type_i32, word, m_b.makeIntConstant(3)), m_b.makeIntConstant(0));
                    const spv::Id old_value = load(index_dest, 0b1);
                    store(index_dest, m_b.createTriOp(spv::OpSelect, type_i32, aligned, unit, old_value), 0b1);
                }
            }
            continue;
        }

        // ---- literal buffer ----
        // PROVISIONAL: literal_buffer_count is taken as a count of 32-bit words (in the corpus the literal data of a program is
        // 4 * literal_buffer_count bytes long, starting right behind the literal table). Accesses outside of it read the last word (dynamic
        // index) or zero (constant offset); both are logged, never silent.
        const uint8_t *literal_data = m_program.literal_buffer_data();
        const uint32_t literal_words = m_program.literal_buffer_count;
        const uint32_t literal_bytes = literal_words * 4;

        // Private mirror of the literal data, used for runtime offsets and as soon as the shader stores to the literal buffer
        // (a store only changes the invocation's copy: the program's literal data is not writable memory).
        const auto literal_array = [&]() {
            if (!m_util_funcs.literal_buffer_array) {
                const uint32_t words = std::max<uint32_t>(1, literal_words);
                std::vector<spv::Id> initial(words);
                for (uint32_t w = 0; w < words; w++) {
                    uint32_t value = 0;
                    if (w < literal_words)
                        std::memcpy(&value, literal_data + w * 4, sizeof(value));
                    initial[w] = m_b.makeUintConstant(value);
                }
                const spv::Id array_type = m_b.makeArrayType(type_u32, m_b.makeUintConstant(words), 0);
                m_util_funcs.literal_buffer_array = m_b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, array_type, "literal_buffer",
                    m_b.makeCompositeConstant(array_type, initial));
            }
            return m_util_funcs.literal_buffer_array;
        };
        const auto literal_word_ptr = [&](spv::Id word_index_u32) {
            const spv::Id last = m_b.makeUintConstant(std::max<uint32_t>(1, literal_words) - 1);
            const spv::Id clamped = m_b.createBuiltinCall(type_u32, std_builtins, GLSLstd450UMin, { word_index_u32, last });
            return utils::create_access_chain(m_b, spv::StorageClassPrivate, literal_array(), { clamped });
        };
        const auto to_u32 = [&](spv::Id value) { return m_b.getTypeId(value) == type_u32 ? value : m_b.createUnaryOp(spv::OpBitcast, type_u32, value); };

        // raw (zero extended) value of element i, read at translation time
        const auto literal_element_const = [&](int i) {
            uint32_t value = 0;
            const int64_t address = static_cast<int64_t>(const_offset) + static_cast<int64_t>(i) * element_size;
            for (int byte = 0; byte < element_size; byte++) {
                const int64_t a = address + byte;
                if (a < 0 || a >= static_cast<int64_t>(literal_bytes)) {
                    LOG_WARN_ONCE("Literal buffer read at byte {} is outside the {} literal bytes of the program, reads zero", a, literal_bytes);
                    continue;
                }
                value |= static_cast<uint32_t>(literal_data[a]) << (8 * byte);
            }
            return m_b.makeUintConstant(value);
        };
        // raw (zero extended) value of element i, read from the private mirror
        const auto literal_element_dynamic = [&](int i) {
            const spv::Id address = m_b.createBinOp(spv::OpIAdd, type_u32, to_u32(offset_const ? m_b.makeIntConstant(const_offset) : runtime_offset), m_b.makeUintConstant(i * element_size));
            const spv::Id word_index = m_b.createBinOp(spv::OpShiftRightLogical, type_u32, address, m_b.makeUintConstant(2));
            const spv::Id shift = m_b.createBinOp(spv::OpShiftLeftLogical, type_u32, m_b.createBinOp(spv::OpBitwiseAnd, type_u32, address, m_b.makeUintConstant(3)), m_b.makeUintConstant(3));
            const spv::Id lo = m_b.createLoad(literal_word_ptr(word_index), spv::NoPrecision);
            const spv::Id hi = m_b.createLoad(literal_word_ptr(m_b.createBinOp(spv::OpIAdd, type_u32, word_index, m_b.makeUintConstant(1))), spv::NoPrecision);
            // an unaligned element spans two words; a shift by 32 is undefined, so the inverse shift is taken modulo 32 and ignored for aligned ones
            const spv::Id inverse = m_b.createBinOp(spv::OpBitwiseAnd, type_u32, m_b.createBinOp(spv::OpISub, type_u32, m_b.makeUintConstant(32), shift), m_b.makeUintConstant(31));
            const spv::Id merged = m_b.createBinOp(spv::OpBitwiseOr, type_u32, m_b.createBinOp(spv::OpShiftRightLogical, type_u32, lo, shift),
                m_b.createBinOp(spv::OpShiftLeftLogical, type_u32, hi, inverse));
            spv::Id value = m_b.createTriOp(spv::OpSelect, type_u32, m_b.createBinOp(spv::OpIEqual, m_b.makeBoolType(), shift, m_b.makeUintConstant(0)), lo, merged);
            if (element_size < 4)
                value = m_b.createBinOp(spv::OpBitwiseAnd, type_u32, value, m_b.makeUintConstant((1u << (element_size * 8)) - 1u));
            return value;
        };

        if (is_store) {
            // Raw value of the element from the data register, packed densely (4 / element_size elements per register word, lowest lane
            // first) like the loads below unpack them. UNVERIFIED on hardware, same assumption as the memory store path.
            const int pack = 4 / element_size;
            Operand raw_word = to_store;
            raw_word.type = DataType::UINT32;
            spv::Id value = load(raw_word, 0b1, to_store_offset / pack);
            if (value == spv::NoResult)
                return false;
            if (element_size < 4) {
                value = m_b.createBinOp(spv::OpShiftRightLogical, type_u32, value, m_b.makeUintConstant((to_store_offset % pack) * element_size * 8));
                value = m_b.createBinOp(spv::OpBitwiseAnd, type_u32, value, m_b.makeUintConstant((1u << (element_size * 8)) - 1u));
            }

            const spv::Id address = to_u32(offset_const ? m_b.makeIntConstant(const_offset) : runtime_offset);
            const spv::Id word_index = m_b.createBinOp(spv::OpShiftRightLogical, type_u32, address, m_b.makeUintConstant(2));
            const spv::Id shift = m_b.createBinOp(spv::OpShiftLeftLogical, type_u32, m_b.createBinOp(spv::OpBitwiseAnd, type_u32, address, m_b.makeUintConstant(3)), m_b.makeUintConstant(3));
            const spv::Id mask = element_size == 4 ? m_b.makeUintConstant(0xFFFFFFFFu) : m_b.makeUintConstant((1u << (element_size * 8)) - 1u);
            // an element spanning two words (unaligned 32-bit store) is not modelled: only the part inside the first word is written
            const spv::Id ptr = literal_word_ptr(word_index);
            const spv::Id kept = m_b.createBinOp(spv::OpBitwiseAnd, type_u32, m_b.createLoad(ptr, spv::NoPrecision),
                m_b.createUnaryOp(spv::OpNot, type_u32, m_b.createBinOp(spv::OpShiftLeftLogical, type_u32, mask, shift)));
            m_b.createStore(m_b.createBinOp(spv::OpBitwiseOr, type_u32, kept, m_b.createBinOp(spv::OpShiftLeftLogical, type_u32, value, shift)), ptr);
            m_util_funcs.literal_buffer_written = true;
            continue;
        }

        // loads
        std::vector<spv::Id> raw(element_count);
        for (int i = 0; i < element_count; i++)
            raw[i] = (offset_const && !m_util_funcs.literal_buffer_written) ? literal_element_const(i) : literal_element_dynamic(i);

        if (element_size == 4) {
            for (int i = 0; i < element_count; i++) {
                Operand word_dest = to_store;
                word_dest.num = to_store.num + i;
                const spv::Id f32_value = m_b.isConstant(raw[i]) ? m_b.makeFloatConstant(std::bit_cast<float>(static_cast<uint32_t>(m_b.getConstantScalar(raw[i]))))
                                                                  : m_b.createUnaryOp(spv::OpBitcast, type_f32, raw[i]);
                store(word_dest, f32_value, 0b1);
            }
        } else if (m_features.enable_memory_mapping) {
            // typed destination: sign extended elements stored four at a time, exactly what the memory load path does
            for (int first = 0; first < element_count; first += 4) {
                const int group = std::min(4, element_count - first);
                std::vector<spv::Id> lanes(group);
                for (int i = 0; i < group; i++) {
                    const spv::Id as_int = m_b.createUnaryOp(spv::OpBitcast, type_i32, raw[first + i]);
                    lanes[i] = m_b.createOp(spv::OpBitFieldSExtract, type_i32, { as_int, m_b.makeIntConstant(0), m_b.makeIntConstant(element_size * 8) });
                }
                const spv::Id group_value = group == 1 ? lanes[0] : m_b.createCompositeConstruct(m_b.makeVectorType(type_i32, group), lanes);
                store(to_store, group_value, static_cast<Imm4>((1 << group) - 1));
                to_store.num += element_size;
            }
        } else {
            // untyped destination: the raw words, zero padded at the end (a partial last word keeps its unused lanes at zero)
            const int pack = 4 / element_size;
            for (int first = 0; first < element_count; first += pack) {
                spv::Id word_value = spv::NoResult;
                for (int i = first; i < std::min(first + pack, element_count); i++) {
                    spv::Id lane = raw[i];
                    if (i > first)
                        lane = m_b.createBinOp(spv::OpShiftLeftLogical, type_u32, lane, m_b.makeUintConstant((i - first) * element_size * 8));
                    word_value = word_value == spv::NoResult ? lane : m_b.createBinOp(spv::OpBitwiseOr, type_u32, word_value, lane);
                }
                Operand word_dest = to_store;
                word_dest.type = DataType::UINT32;
                word_dest.num = to_store.num + first / pack;
                store(word_dest, word_value, 0b1);
            }
        }
        continue;
    }

    // a load at a fixed place of a uniform buffer says so by itself: nobody has to follow the address through the registers
    if (!is_store && m_features.enable_memory_mapping && inst.opr.src0.bank == RegisterBank::SECATTR && inst.opr.src1.bank == RegisterBank::IMMEDIATE
        && inst.opr.src2.bank == RegisterBank::IMMEDIATE) {
        if (const auto found = m_spirv_params.buffer_registers.find(inst.opr.src0.num); found != m_spirv_params.buffer_registers.end()) {
            const int offset = found->second.second + inst.opr.src1.num + inst.opr.src2.num + (moe_expand ? 0 : 4);
            utils::buffer_address_access(m_b, m_spirv_params, m_util_funcs, m_features, to_store, to_store_offset, m_b.makeIntConstant(offset), get_data_type_size(type_to_ldst), current_number_to_fetch, found->second.first, false);
            continue;
        }
    }

    spv::Id source_0 = load(inst.opr.src0, 0b1, src0_offset);
    spv::Id source_1 = load(inst.opr.src1, 0b1, src1_offset);

    // are we using the sa register containing the thread buffer address ?
    const bool is_thread_buffer_access = inst.opr.src0.bank == RegisterBank::SECATTR && inst.opr.src0.num == m_spirv_params.thread_buffer_sa_offset;

    // Seems that if it's indexed by register, offset is in bytes and based on 0x10000?
    // Maybe that's just how the memory map operates. I'm not sure. However the literals on all shader so far is that
    // Another thing is that, when moe expand is not enable, there seems to be 4 bytes added before fetching... No absolute prove.
    // Maybe moe expand means it's not fetching after all? Dunno
    // Thread-buffer register offsets encode a per-thread stride in the upper
    // half and a byte offset in the lower half. The shader's thread-local array
    // is already sliced per pipeline, so use only that byte offset here.
    constexpr uint32_t REG_INDEX_BASE = 0x10000;
    spv::Id reg_index_base_cst = m_b.makeIntConstant(REG_INDEX_BASE);
    spv::Id i32_type = m_b.makeIntType(32);

    if (inst.opr.src1.bank != shader::usse::RegisterBank::IMMEDIATE) {
        if (is_thread_buffer_access)
            source_1 = m_b.createBinOp(spv::OpBitwiseAnd, m_b.getTypeId(source_1), source_1, m_b.makeIntConstant(0xFFFF));
        else
            source_1 = m_b.createBinOp(spv::OpISub, m_b.getTypeId(source_1), source_1, reg_index_base_cst);
    }

    if (!moe_expand) {
        source_1 = m_b.createBinOp(spv::OpIAdd, i32_type, source_1, m_b.makeIntConstant(4));
    }

    if (!is_store) {
        spv::Id source_2 = load(inst.opr.src2, 0b1, src2_offset);
        source_1 = m_b.createBinOp(spv::OpIAdd, i32_type, source_1, source_2);
    }

    if (is_thread_buffer_access) {
        // We are reading the thread buffer

        // Only 32-bit elements are modelled: the thread buffer is a float array and its sub-word layout is not known. Report the
        // instruction as not translated (counted in the translation stats) instead of dropping it.
        if (to_store.type != DataType::F32) {
            LOG_ERROR("Unimplemented non-f32 thread buffer access");
            return false;
        }

        if (m_spirv_params.thread_buffer_base != 0)
            source_1 = m_b.createBinOp(spv::OpIAdd, i32_type, source_1, m_b.makeIntConstant(m_spirv_params.thread_buffer_base));

        // index of the first float, then one float per fetched word (loads with a mask count fetch consecutive words, stores repeat per word)
        const spv::Id first_index = m_b.createBinOp(spv::OpShiftRightLogical, i32_type, source_1, m_b.makeUintConstant(2));
        const int thread_words = is_store ? 1 : (current_bytes_to_fetch + 3) / 4;
        for (int word = 0; word < thread_words; word++) {
            // clamped to the declared bounds
            spv::Id index = word == 0 ? first_index : m_b.createBinOp(spv::OpIAdd, i32_type, first_index, m_b.makeIntConstant(word));
            if (m_spirv_params.thread_buffer_f32_count > 0) {
                const spv::Id last = m_b.makeIntConstant(static_cast<int>(shader::usse::thread_buffer_last_index(m_spirv_params.thread_buffer_f32_count)));
                const spv::Id inside = m_b.createBinOp(spv::OpULessThanEqual, m_b.makeBoolType(), index, last);
                index = m_b.createTriOp(spv::OpSelect, i32_type, inside, index, last);
            }
            spv::Id float_ptr = utils::create_access_chain(m_b, spv::StorageClassPrivate, m_spirv_params.thread_buffer, { index });
            Operand word_reg = to_store;
            word_reg.num = to_store.num + word;
            if (is_store) {
                spv::Id value = load(word_reg, 0b1, to_store_offset);
                m_b.createStore(value, float_ptr);
            } else {
                spv::Id value = m_b.createLoad(float_ptr, spv::NoPrecision);
                store(word_reg, value, 0b1);
            }
        }
        continue;
    }

    spv::Id base = m_b.createBinOp(spv::OpIAdd, i32_type, source_0, source_1);

    if (m_features.enable_memory_mapping) {
        utils::buffer_address_access(m_b, m_spirv_params, m_util_funcs, m_features, to_store, to_store_offset, base, get_data_type_size(type_to_ldst), current_number_to_fetch, -1, is_store);
    } else {
        if (is_store) {
            // Without memory mapping the guest buffers exist as the storage-buffer copy (params.buffer_container) the loads below read through
            // fetchMemory. A store writes the same copy; the container is then declared writable and the renderer copies the written
            // ranges back (UsseTranslationStats::buffer_store_count tells it to).
            // The element is read from the data register densely packed (4 / size elements per word, lowest lane first), like the mapped route.
            const int element_size = get_data_type_size(type_to_ldst);
            if (type_to_ldst == DataType::UNK || element_size <= 0) {
                LOG_ERROR("Memory store with an unknown data type");
                return false;
            }
            const int pack = 4 / element_size;
            Operand raw_word = to_store;
            raw_word.type = DataType::UINT32;
            spv::Id value = load(raw_word, 0b1, to_store_offset / pack);
            if (value == spv::NoResult)
                return false;
            if (element_size < 4) {
                const spv::Id type_u32 = m_b.makeUintType(32);
                value = m_b.createBinOp(spv::OpShiftRightLogical, type_u32, value, m_b.makeUintConstant((to_store_offset % pack) * element_size * 8));
                value = m_b.createBinOp(spv::OpBitwiseAnd, type_u32, value, m_b.makeUintConstant((1u << (element_size * 8)) - 1u));
            }
            utils::store_memory(m_b, m_spirv_params, m_util_funcs, base, value, element_size * 8);
            continue;
        }

        for (int i = 0; i < (total_bytes_fo_fetch + 3) / 4; ++i) {
            spv::Id offset = m_b.createBinOp(spv::OpIAdd, m_b.makeIntType(32), base, m_b.makeIntConstant(4 * i));
            spv::Id src = utils::fetch_memory(m_b, m_spirv_params, m_util_funcs, offset);
            if (const int bytes_left = total_bytes_fo_fetch - 4 * i; bytes_left < 4) {
                // the last word holds only the bytes asked for, what follows them in memory is not theirs
                const spv::Id type_u32 = m_b.makeUintType(32);
                src = m_b.createUnaryOp(spv::OpBitcast, type_u32, src);
                src = m_b.createBinOp(spv::OpBitwiseAnd, type_u32, src, m_b.makeUintConstant((1u << (bytes_left * 8)) - 1u));
                src = m_b.createUnaryOp(spv::OpBitcast, m_b.makeFloatType(32), src);
            }
            store(to_store, src, 0b1);
            to_store.num += 1;
        }
    }

    END_REPEAT()
    reset_repeat_multiplier();

    return true;
}

bool USSETranslatorVisitor::limm(
    bool skipinv,
    bool nosched,
    bool dest_bank_ext,
    bool end,
    Imm6 imm_value_bits26to31,
    ExtPredicate pred,
    Imm5 imm_value_bits21to25,
    Imm2 dest_bank,
    Imm7 dest_num,
    Imm21 imm_value_first_21bits) {
    Instruction inst;
    inst.opcode = Opcode::MOV;

    std::uint32_t imm_value = imm_value_first_21bits | (imm_value_bits21to25 << 21) | (imm_value_bits26to31 << 26);
    spv::Id const_imm_id = m_b.makeUintConstant(imm_value);

    inst.dest_mask = 0b1;
    inst.opr.dest = decode_dest(inst.opr.dest, dest_num, dest_bank, dest_bank_ext, false, 7, m_second_program);
    inst.opr.dest.type = DataType::UINT32;

    const std::string disasm_str = disasm::enabled() ? fmt::format("{:016x}: {}{}", m_instr, disasm::e_predicate_str(pred), disasm::opcode_str(inst.opcode)) : std::string{};
    LOG_DISASM("{} {} #0x{:X}", disasm_str, disasm::operand_to_str(inst.opr.dest, 0b1, 0), imm_value);

    store(inst.opr.dest, const_imm_id, 0b1);
    return true;
}
