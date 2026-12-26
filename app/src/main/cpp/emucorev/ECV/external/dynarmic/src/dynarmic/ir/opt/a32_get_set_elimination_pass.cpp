/* This file is part of the dynarmic project.
 * Copyright (c) 2016 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include <algorithm>
#include <array>
#include <functional>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

#include <mcl/assert.hpp>
#include <mcl/stdint.hpp>

#include "dynarmic/frontend/A32/a32_ir_emitter.h"
#include "dynarmic/frontend/A32/a32_types.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/host_vector.h"
#include "dynarmic/ir/opcodes.h"
#include "dynarmic/ir/opt/passes.h"
#include "dynarmic/ir/value.h"

namespace Dynarmic::Optimization {

namespace {

void FlagsPass(IR::Block& block) {
    using Iterator = std::reverse_iterator<IR::Block::iterator>;

    struct FlagInfo {
        bool set_not_required = false;
        bool has_value_request = false;
        Iterator value_request = {};
    };
    struct ValuelessFlagInfo {
        bool set_not_required = false;
    };
    ValuelessFlagInfo nzcvq;
    ValuelessFlagInfo nzcv;
    ValuelessFlagInfo nz;
    FlagInfo c_flag;
    FlagInfo ge;

    auto do_set = [&](FlagInfo& info, IR::Value value, Iterator inst) {
        if (info.has_value_request) {
            info.value_request->ReplaceUsesWith(value);
        }
        info.has_value_request = false;

        if (info.set_not_required) {
            inst->Invalidate();
        }
        info.set_not_required = true;
    };

    auto do_set_valueless = [&](ValuelessFlagInfo& info, Iterator inst) {
        if (info.set_not_required) {
            inst->Invalidate();
        }
        info.set_not_required = true;
    };

    auto do_get = [](FlagInfo& info, Iterator inst) {
        if (info.has_value_request) {
            info.value_request->ReplaceUsesWith(IR::Value{&*inst});
        }
        info.has_value_request = true;
        info.value_request = inst;
    };

    A32::IREmitter ir{block, A32::LocationDescriptor{block.Location()}, {}};

    for (auto inst = block.rbegin(); inst != block.rend(); ++inst) {
        switch (inst->GetOpcode()) {
        case IR::Opcode::A32GetCFlag: {
            do_get(c_flag, inst);
            break;
        }
        case IR::Opcode::A32SetCpsrNZCV: {
            if (c_flag.has_value_request) {
                ir.SetInsertionPointBefore(inst.base());  // base is one ahead
                IR::U1 c = ir.GetCFlagFromNZCV(IR::NZCV{inst->GetArg(0)});
                c_flag.value_request->ReplaceUsesWith(c);
                c_flag.has_value_request = false;
                break;  // This case will be executed again because of the above
            }

            do_set_valueless(nzcv, inst);

            nz = {.set_not_required = true};
            c_flag = {.set_not_required = true};
            break;
        }
        case IR::Opcode::A32SetCpsrNZCVRaw: {
            if (c_flag.has_value_request) {
                nzcv.set_not_required = false;
            }

            do_set_valueless(nzcv, inst);

            nzcvq = {};
            nz = {.set_not_required = true};
            c_flag = {.set_not_required = true};
            break;
        }
        case IR::Opcode::A32SetCpsrNZCVQ: {
            if (c_flag.has_value_request) {
                nzcvq.set_not_required = false;
            }

            do_set_valueless(nzcvq, inst);

            nzcv = {.set_not_required = true};
            nz = {.set_not_required = true};
            c_flag = {.set_not_required = true};
            break;
        }
        case IR::Opcode::A32SetCpsrNZ: {
            do_set_valueless(nz, inst);

            nzcvq = {};
            nzcv = {};
            break;
        }
        case IR::Opcode::A32SetCpsrNZC: {
            if (c_flag.has_value_request) {
                c_flag.value_request->ReplaceUsesWith(inst->GetArg(1));
                c_flag.has_value_request = false;
            }

            if (!inst->GetArg(1).IsImmediate() && inst->GetArg(1).GetInstRecursive()->GetOpcode() == IR::Opcode::A32GetCFlag) {
                const auto nz_value = inst->GetArg(0);

                inst->Invalidate();

                ir.SetInsertionPointBefore(inst.base());
                ir.SetCpsrNZ(IR::NZCV{nz_value});

                nzcvq = {};
                nzcv = {};
                nz = {.set_not_required = true};
                break;
            }

            if (nz.set_not_required && c_flag.set_not_required) {
                inst->Invalidate();
            } else if (nz.set_not_required) {
                inst->SetArg(0, IR::Value::EmptyNZCVImmediateMarker());
            }
            nz.set_not_required = true;
            c_flag.set_not_required = true;

            nzcv = {};
            nzcvq = {};
            break;
        }
        case IR::Opcode::A32SetGEFlags: {
            do_set(ge, inst->GetArg(0), inst);
            break;
        }
        case IR::Opcode::A32GetGEFlags: {
            do_get(ge, inst);
            break;
        }
        case IR::Opcode::A32SetGEFlagsCompressed: {
            ge = {.set_not_required = true};
            break;
        }
        case IR::Opcode::A32OrQFlag: {
            break;
        }
        default: {
            if (inst->ReadsFromCPSR() || inst->WritesToCPSR()) {
                nzcvq = {};
                nzcv = {};
                nz = {};
                c_flag = {};
                ge = {};
            }
            break;
        }
        }
    }
}

// Whether the upper half of a vector is known to be zero
bool UpperIsZero(const IR::Value& value, int depth = 4) {
    if (value.IsImmediate() || depth == 0) {
        return false;
    }
    const IR::Inst* const inst = value.GetInstRecursive();
    const auto is_zero = [&](size_t arg) { return UpperIsZero(inst->GetArg(arg), depth - 1); };
    switch (inst->GetOpcode()) {
    case IR::Opcode::VectorZeroUpper:
    case IR::Opcode::ZeroVector:
    case IR::Opcode::ZeroExtendLongToQuad:
        return true;
    case IR::Opcode::HostVector1:
    case IR::Opcode::HostVector2:
    case IR::Opcode::HostVector3:
        return (inst->GetArg(inst->NumArgs() - 1).GetU64() & IR::HostVector::clears_upper) != 0;
    case IR::Opcode::A32GetVector:
        return A32::IsDoubleExtReg(inst->GetArg(0).GetA32ExtRegRef());
    case IR::Opcode::VectorAnd:
        return is_zero(0) || is_zero(1);
    case IR::Opcode::VectorAndNot:
        return is_zero(0);
    case IR::Opcode::VectorOr:
    case IR::Opcode::VectorEor:
    case IR::Opcode::VectorAdd8:
    case IR::Opcode::VectorAdd16:
    case IR::Opcode::VectorAdd32:
    case IR::Opcode::VectorAdd64:
    case IR::Opcode::VectorSub8:
    case IR::Opcode::VectorSub16:
    case IR::Opcode::VectorSub32:
    case IR::Opcode::VectorSub64:
    case IR::Opcode::VectorMultiply8:
    case IR::Opcode::VectorMultiply16:
    case IR::Opcode::VectorMultiply32:
        return is_zero(0) && is_zero(1);
    case IR::Opcode::FPVectorAdd32:
    case IR::Opcode::FPVectorSub32:
    case IR::Opcode::FPVectorMul32:
        // the standard mode rounds to nearest: 0 - 0 is +0
        return !inst->GetArg(2).GetU1() && is_zero(0) && is_zero(1);
    default:
        return false;
    }
}

void RegisterPass(IR::Block& block) {
    using Iterator = IR::Block::iterator;

    struct RegInfo {
        IR::Value register_value;
        std::optional<Iterator> last_set_instruction;
    };
    std::array<RegInfo, 15> reg_info;

    const auto do_get = [](RegInfo& info, Iterator get_inst) {
        if (info.register_value.IsEmpty()) {
            info.register_value = IR::Value(&*get_inst);
            return;
        }
        get_inst->ReplaceUsesWith(info.register_value);
    };

    const auto do_set = [](RegInfo& info, IR::Value value, Iterator set_inst) {
        if (info.last_set_instruction) {
            (*info.last_set_instruction)->Invalidate();
        }
        info = {
            .register_value = value,
            .last_set_instruction = set_inst,
        };
    };

    enum class ExtValueType {
        Empty,
        Single,
        Double,
        VectorDouble,
        VectorQuad,
    };
    struct ExtRegInfo {
        ExtValueType value_type = {};
        IR::Value register_value;
        std::optional<size_t> store;  // the last instruction that wrote it, if it is in this block
    };
    std::array<ExtRegInfo, 64> ext_reg_info;

    // A write is of no use once all of its words have been written again and none has been read in between
    struct ExtStore {
        Iterator inst;
        size_t words;
        bool read = false;
    };
    std::vector<ExtStore> ext_stores;

    using ExtRegInfos = std::initializer_list<std::reference_wrapper<ExtRegInfo>>;

    const auto do_ext_get = [&ext_stores](ExtValueType type, ExtRegInfos infos, Iterator get_inst, IR::Value known = {}) {
        if (std::all_of(infos.begin(), infos.end(), [type](const auto& info) { return info.get().value_type == type; })) {
            get_inst->ReplaceUsesWith(std::data(infos)[0].get().register_value);
            return;
        }
        if (!known.IsEmpty()) {
            get_inst->ReplaceUsesWith(known);
        }
        for (auto& info : infos) {
            if (known.IsEmpty() && info.get().store) {
                ext_stores[*info.get().store].read = true;
            }
            info.get().value_type = type;
            info.get().register_value = known.IsEmpty() ? IR::Value(&*get_inst) : known;
        }
    };

    const auto do_ext_set = [&ext_stores](ExtValueType type, ExtRegInfos infos, IR::Value value, Iterator set_inst) {
        for (auto& info : infos) {
            if (info.get().store) {
                ExtStore& store = ext_stores[*info.get().store];
                if (--store.words == 0 && !store.read) {
                    store.inst->Invalidate();
                }
            }
            info.get() = {
                .value_type = type,
                .register_value = value,
                .store = ext_stores.size(),
            };
        }
        ext_stores.push_back({set_inst, infos.size()});
    };

    // The vector that has the doubleword register (0..31) in its lower (0) or upper (1) half
    const auto vector_with = [&ext_reg_info](size_t reg_index) -> std::optional<std::pair<IR::U128, size_t>> {
        const ExtRegInfo& low = ext_reg_info[reg_index * 2];
        if (low.value_type != ext_reg_info[reg_index * 2 + 1].value_type) {
            return std::nullopt;
        }
        switch (low.value_type) {
        case ExtValueType::VectorDouble:
            return std::pair{IR::U128{low.register_value}, size_t{0}};
        case ExtValueType::VectorQuad:
            return std::pair{IR::U128{low.register_value}, reg_index % 2};
        default:
            return std::nullopt;
        }
    };

    // Location and version don't matter here.
    A32::IREmitter ir{block, A32::LocationDescriptor{block.Location()}, {}};

    for (auto inst = block.begin(); inst != block.end(); ++inst) {
        switch (inst->GetOpcode()) {
        case IR::Opcode::A32GetRegister: {
            const A32::Reg reg = inst->GetArg(0).GetA32RegRef();
            ASSERT(reg != A32::Reg::PC);
            const size_t reg_index = static_cast<size_t>(reg);
            do_get(reg_info[reg_index], inst);
            break;
        }
        case IR::Opcode::A32SetRegister: {
            const A32::Reg reg = inst->GetArg(0).GetA32RegRef();
            if (reg == A32::Reg::PC) {
                break;
            }
            const auto reg_index = static_cast<size_t>(reg);
            do_set(reg_info[reg_index], inst->GetArg(1), inst);
            break;
        }
        case IR::Opcode::A32GetExtendedRegister32: {
            const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
            const size_t reg_index = A32::RegNumber(reg);
            do_ext_get(ExtValueType::Single, {ext_reg_info[reg_index]}, inst);
            break;
        }
        case IR::Opcode::A32SetExtendedRegister32: {
            const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
            const size_t reg_index = A32::RegNumber(reg);
            do_ext_set(ExtValueType::Single, {ext_reg_info[reg_index]}, inst->GetArg(1), inst);
            break;
        }
        case IR::Opcode::A32GetExtendedRegister64: {
            const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
            const size_t reg_index = A32::RegNumber(reg);
            do_ext_get(ExtValueType::Double,
                       {
                           ext_reg_info[reg_index * 2 + 0],
                           ext_reg_info[reg_index * 2 + 1],
                       },
                       inst);
            break;
        }
        case IR::Opcode::A32SetExtendedRegister64: {
            const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
            const size_t reg_index = A32::RegNumber(reg);
            do_ext_set(ExtValueType::Double,
                       {
                           ext_reg_info[reg_index * 2 + 0],
                           ext_reg_info[reg_index * 2 + 1],
                       },
                       inst->GetArg(1),
                       inst);
            break;
        }
        case IR::Opcode::A32GetVector: {
            const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
            const size_t reg_index = A32::RegNumber(reg);
            if (A32::IsDoubleExtReg(reg)) {
                IR::Value known;
                if (const auto in = vector_with(reg_index); in && ext_reg_info[reg_index * 2].value_type == ExtValueType::VectorQuad) {
                    ir.SetInsertionPointBefore(inst);
                    known = ir.VectorZeroUpper(in->second == 0 ? in->first : ir.VectorInterleaveUpper(64, in->first, in->first));
                }
                do_ext_get(ExtValueType::VectorDouble,
                           {
                               ext_reg_info[reg_index * 2 + 0],
                               ext_reg_info[reg_index * 2 + 1],
                           },
                           inst,
                           known);
            } else {
                DEBUG_ASSERT(A32::IsQuadExtReg(reg));
                IR::Value known;
                const auto low = vector_with(reg_index * 2);
                const auto high = vector_with(reg_index * 2 + 1);
                const bool whole = ext_reg_info[reg_index * 4].value_type == ExtValueType::VectorQuad && ext_reg_info[reg_index * 4 + 2].value_type == ExtValueType::VectorQuad;
                if (low && high && !whole) {
                    ir.SetInsertionPointBefore(inst);
                    if (low->second == 1) {
                        known = high->second == 1 ? ir.VectorInterleaveUpper(64, low->first, high->first) : ir.VectorExtract(low->first, high->first, 64);
                    } else {
                        known = ir.VectorInterleaveLower(64, low->first, high->second == 0 ? high->first : ir.VectorInterleaveUpper(64, high->first, high->first));
                    }
                }
                do_ext_get(ExtValueType::VectorQuad,
                           {
                               ext_reg_info[reg_index * 4 + 0],
                               ext_reg_info[reg_index * 4 + 1],
                               ext_reg_info[reg_index * 4 + 2],
                               ext_reg_info[reg_index * 4 + 3],
                           },
                           inst,
                           known);
            }
            break;
        }
        case IR::Opcode::A32SetVector: {
            const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
            const size_t reg_index = A32::RegNumber(reg);
            if (A32::IsDoubleExtReg(reg)) {
                IR::U128 stored_value{inst->GetArg(1)};
                if (!UpperIsZero(stored_value)) {
                    ir.SetInsertionPointAfter(inst);
                    stored_value = ir.VectorZeroUpper(stored_value);
                }
                do_ext_set(ExtValueType::VectorDouble,
                           {
                               ext_reg_info[reg_index * 2 + 0],
                               ext_reg_info[reg_index * 2 + 1],
                           },
                           stored_value,
                           inst);
            } else {
                DEBUG_ASSERT(A32::IsQuadExtReg(reg));
                do_ext_set(ExtValueType::VectorQuad,
                           {
                               ext_reg_info[reg_index * 4 + 0],
                               ext_reg_info[reg_index * 4 + 1],
                               ext_reg_info[reg_index * 4 + 2],
                               ext_reg_info[reg_index * 4 + 3],
                           },
                           inst->GetArg(1),
                           inst);
            }
            break;
        }
        default: {
            if (inst->ReadsFromCoreRegister() || inst->WritesToCoreRegister()) {
                reg_info = {};
                ext_reg_info = {};
            }
            break;
        }
        }
    }
}

}  // namespace

void A32GetSetElimination(IR::Block& block, A32GetSetEliminationOptions) {
    FlagsPass(block);
    RegisterPass(block);
}

}  // namespace Dynarmic::Optimization
