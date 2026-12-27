/*
 * EmuCoreV project
 * Copyright (C) 2026 EmuCoreV team
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "dynarmic/backend/arm64/guest_pointers.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "dynarmic/frontend/A32/a32_types.h"
#include "dynarmic/ir/acc_type.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/microinstruction.h"
#include "dynarmic/ir/opcodes.h"

namespace Dynarmic::Backend::Arm64 {

bool GuestPointers::IsPointer(const IR::Inst* inst) const {
    return std::find(pointers.begin(), pointers.end(), inst) != pointers.end();
}

IR::Inst* GuestPointers::SecondOfPair(const IR::Inst* first) const {
    const auto iter = std::find_if(pairs.begin(), pairs.end(), [&](const auto& pair) { return pair.first == first; });
    return iter == pairs.end() ? nullptr : iter->second;
}

const s32* GuestPointers::OffsetOf(const IR::Inst* access) const {
    const auto iter = std::find_if(accesses.begin(), accesses.end(), [&](const auto& entry) { return entry.first == access; });
    return iter == accesses.end() ? nullptr : &iter->second;
}

void SplitDoublewords(IR::Block& block) {
    const auto word_behind = [&](IR::Block::iterator iter, const IR::Value& address) {
        return address.IsImmediate() ? IR::Value{address.GetU32() + 4} : IR::Value{&*block.PrependNewInst(iter, IR::Opcode::Add32, {address, IR::Value{u32(4)}, IR::Value{false}})};
    };
    const auto ordered = [](const IR::Value& acc_type) {
        return acc_type.GetAccType() == IR::AccType::ORDERED || acc_type.GetAccType() == IR::AccType::ORDEREDRW || acc_type.GetAccType() == IR::AccType::LIMITEDORDERED;
    };

    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst& inst = *iter;
        if (inst.GetOpcode() == IR::Opcode::A32WriteMemory64) {
            const IR::Value location = inst.GetArg(0), address = inst.GetArg(1), value = inst.GetArg(2), acc_type = inst.GetArg(3);
            if (ordered(acc_type) || value.IsImmediate() || value.GetInst()->GetOpcode() != IR::Opcode::Pack2x32To1x64) {
                continue;
            }
            const IR::Value low = value.GetInst()->GetArg(0), high = value.GetInst()->GetArg(1);
            block.PrependNewInst(iter, IR::Opcode::A32WriteMemory32, {location, address, low, acc_type});
            block.PrependNewInst(iter, IR::Opcode::A32WriteMemory32, {location, word_behind(iter, address), high, acc_type});
            inst.Invalidate();
            if (IR::Inst* const pack = value.GetInst(); !pack->HasUses()) {
                pack->Invalidate();
            }
        } else if (inst.GetOpcode() == IR::Opcode::A32ReadMemory64) {
            const IR::Value location = inst.GetArg(0), address = inst.GetArg(1), acc_type = inst.GetArg(2);
            std::vector<IR::Inst*> halves;
            size_t uses = 0;
            for (auto user = std::next(iter); user != block.end(); ++user) {
                for (size_t i = 0; i < user->NumArgs(); i++) {
                    const IR::Value arg = user->GetArg(i);
                    if (arg.IsImmediate() || arg.GetInst() != &inst) {
                        continue;
                    }
                    uses++;
                    if (user->GetOpcode() == IR::Opcode::LeastSignificantWord || (user->GetOpcode() == IR::Opcode::MostSignificantWord && !user->HasAssociatedPseudoOperation())) {
                        halves.push_back(&*user);
                    }
                }
            }
            if (ordered(acc_type) || uses == 0 || uses != halves.size() || uses != inst.UseCount()) {
                continue;
            }
            const IR::Value low{&*block.PrependNewInst(iter, IR::Opcode::A32ReadMemory32, {location, address, acc_type})};
            const IR::Value high{&*block.PrependNewInst(iter, IR::Opcode::A32ReadMemory32, {location, word_behind(iter, address), acc_type})};
            for (IR::Inst* const half : halves) {
                const bool is_low = half->GetOpcode() == IR::Opcode::LeastSignificantWord;
                half->ReplaceUsesWith(is_low ? low : high);
            }
            inst.Invalidate();
        }
    }
}

namespace detail {

namespace {

bool FitsInAccess(s64 offset, int size) {
    return (offset >= -256 && offset <= 255) || (offset >= 0 && offset % size == 0 && offset / size <= 4095);
}

// value = operand + offset
struct Sum {
    IR::Inst* operand;
    s32 offset;
};

std::optional<Sum> AsSum(const IR::Inst* inst) {
    const bool add = inst->GetOpcode() == IR::Opcode::Add32;
    if (!add && inst->GetOpcode() != IR::Opcode::Sub32) {
        return std::nullopt;
    }
    const IR::Value operand = inst->GetArg(0), offset = inst->GetArg(1), carry = inst->GetArg(2);
    if (operand.IsImmediate() || !offset.IsImmediate() || !carry.IsImmediate() || carry.GetU1() == add) {
        return std::nullopt;
    }
    return Sum{operand.GetInst(), static_cast<s32>(add ? offset.GetU32() : 0 - offset.GetU32())};
}

struct Candidate {
    std::vector<std::pair<size_t, s32>> accesses;  // index and offset
};

// Neither reads nor writes memory and cannot leave the block
bool IsHarmless(const IR::Inst& inst, bool may_set_registers) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::Void:
    case IR::Opcode::Identity:
    case IR::Opcode::A32GetRegister:
    case IR::Opcode::A32GetExtendedRegister32:
    case IR::Opcode::A32GetExtendedRegister64:
    case IR::Opcode::A32GetVector:
    case IR::Opcode::Add32:
    case IR::Opcode::Sub32:
    case IR::Opcode::LeastSignificantWord:
    case IR::Opcode::MostSignificantWord:
    case IR::Opcode::Pack2x32To1x64:
        return true;
    case IR::Opcode::A32SetRegister:
    case IR::Opcode::A32SetExtendedRegister32:
    case IR::Opcode::A32SetExtendedRegister64:
    case IR::Opcode::A32SetVector:
    case IR::Opcode::A32SetLane32:
    case IR::Opcode::A32SetLane64:
        return may_set_registers;
    default:
        return false;
    }
}

// Brings accesses to neighbouring words together: PUSH, POP, LDM, STM, structures
void FindPairs(IR::Block& block, GuestPointers& pointers) {
    for (auto iter = block.begin(); iter != block.end(); ++iter) {
        IR::Inst& first = *iter;
        const s32* const first_offset = pointers.OffsetOf(&first);
        const int size = first_offset ? PointerAccessSize(first) : 0;
        if (size < 4) {
            continue;
        }
        const bool load = first.IsSharedMemoryRead();

        auto next = std::next(iter);
        while (next != block.end() && IsHarmless(*next, load)) {
            ++next;
        }
        if (next == block.end() || next->GetOpcode() != first.GetOpcode() || next->GetArg(1).IsImmediate() || next->GetArg(1).GetInst() != first.GetArg(1).GetInst()) {
            continue;
        }
        const s32* const second_offset = pointers.OffsetOf(&*next);
        if (!second_offset) {
            continue;
        }
        const s32 low = std::min(*first_offset, *second_offset);
        if (std::max(*first_offset, *second_offset) - low != size || low % size != 0 || low / size < -64 || low / size > 63) {
            continue;
        }

        IR::Inst* const second = &*next;
        if (std::next(iter) != next) {
            // Loads move up, stores move down: what they need is there and nothing in between can tell the difference
            IR::Inst* const moved = load ? second : &first;
            block.Instructions().remove(moved);
            if (load) {
                block.Instructions().insert_after(IR::Block::iterator{first}, moved);
            } else {
                block.Instructions().insert_before(IR::Block::iterator{*second}, moved);
            }
        }
        pointers.pairs.emplace_back(&first, second);
        iter = IR::Block::iterator{*second};
    }
}

}  // namespace

std::vector<IR::Inst*> InstructionsOf(IR::Block& block) {
    std::vector<IR::Inst*> result;
    result.reserve(128);
    for (IR::Inst& inst : block) {
        result.push_back(&inst);
    }
    return result;
}

int PointerAccessSize(const IR::Inst& inst) {
    int size = 0;
    size_t acc_type_arg = 2;
    switch (inst.GetOpcode()) {
    case IR::Opcode::A32WriteMemory8:
        acc_type_arg = 3;
        [[fallthrough]];
    case IR::Opcode::A32ReadMemory8:
        size = 1;
        break;
    case IR::Opcode::A32WriteMemory16:
        acc_type_arg = 3;
        [[fallthrough]];
    case IR::Opcode::A32ReadMemory16:
        size = 2;
        break;
    case IR::Opcode::A32WriteMemory32:
        acc_type_arg = 3;
        [[fallthrough]];
    case IR::Opcode::A32ReadMemory32:
        size = 4;
        break;
    case IR::Opcode::A32WriteMemory64:
        acc_type_arg = 3;
        [[fallthrough]];
    case IR::Opcode::A32ReadMemory64:
        size = 8;
        break;
    case IR::Opcode::A32WriteMemory128:
        acc_type_arg = 3;
        [[fallthrough]];
    case IR::Opcode::A32ReadMemory128:
        size = 16;
        break;
    default:
        return 0;
    }
    const IR::AccType acc_type = inst.GetArg(acc_type_arg).GetAccType();
    return acc_type == IR::AccType::ORDERED || acc_type == IR::AccType::ORDEREDRW || acc_type == IR::AccType::LIMITEDORDERED ? 0 : size;
}

// How many of the accesses (indices in the order of the block) will find a neighbour
static size_t CountPairs(const std::vector<PointerAccess>& accesses, const std::vector<bool>& done, const std::vector<std::pair<size_t, s32>>& candidates) {
    size_t result = 0;
    for (size_t i = 0; i + 1 < candidates.size(); i++) {
        const auto [first, first_offset] = candidates[i];
        const auto [second, second_offset] = candidates[i + 1];
        const int size = accesses[first].size;
        const s32 low = std::min(first_offset, second_offset);
        if (!done[first] && !done[second] && second == first + 1 && size >= 4 && accesses[first].inst->GetOpcode() == accesses[second].inst->GetOpcode()
            && std::max(first_offset, second_offset) - low == size && low % size == 0 && low / size >= -64 && low / size <= 63) {
            result++;
            i++;
        }
    }
    return result;
}

GuestPointers UseGuestPointers(IR::Block& block, bool sp_is_pointer, std::vector<PointerAccess> accesses) {
    GuestPointers result;
    const std::vector<IR::Inst*> order = InstructionsOf(block);
    std::vector<bool> done(accesses.size());

    if (sp_is_pointer) {
        IR::Inst* sp = nullptr;                           // the value of SP while the instruction runs
        std::vector<std::pair<IR::Inst*, s64>> sp_from;  // SP is the first plus the second
        const auto set_sp = [&](IR::Inst* value) {
            sp = value;
            sp_from.clear();
            s64 offset = 0;
            while (value) {
                sp_from.emplace_back(value, offset);
                const auto sum = AsSum(value);
                if (!sum) {
                    break;
                }
                value = sum->operand;
                offset += sum->offset;
            }
        };
        size_t next = 0;
        for (IR::Inst* const inst : order) {
            switch (inst->GetOpcode()) {
            case IR::Opcode::A32GetRegister:
                if (inst->GetArg(0).GetA32RegRef() == A32::Reg::SP) {
                    set_sp(inst);
                }
                break;
            case IR::Opcode::A32SetRegister:
                if (inst->GetArg(0).GetA32RegRef() == A32::Reg::SP) {
                    set_sp(inst->GetArg(1).IsImmediate() ? nullptr : inst->GetArg(1).GetInst());
                }
                break;
            case IR::Opcode::A32CallSupervisor:
            case IR::Opcode::A32ExceptionRaised:
            case IR::Opcode::A32InstructionSynchronizationBarrier:
            case IR::Opcode::CallHostFunction:
                set_sp(nullptr);
                break;
            default:
                break;
            }
            if (next == accesses.size() || accesses[next].inst != inst) {
                continue;
            }
            const size_t i = next++;
            if (!sp || inst->GetArg(1).IsImmediate()) {
                continue;
            }
            IR::Inst* base = inst->GetArg(1).GetInst();
            s64 offset = 0;
            auto common = sp_from.end();
            while (true) {
                common = std::find_if(sp_from.begin(), sp_from.end(), [&](const auto& from) { return from.first == base; });
                const auto sum = AsSum(base);
                if (common != sp_from.end() || !sum) {
                    break;
                }
                base = sum->operand;
                offset += sum->offset;
            }
            if (common == sp_from.end()) {
                continue;
            }
            offset -= common->second;
            if (FitsInAccess(offset, accesses[i].size)) {
                inst->SetArg(1, IR::Value{sp});
                result.accesses.emplace_back(inst, static_cast<s32>(offset));
                done[i] = true;
            }
        }
    }

    // For every value that addresses are sums of: who could use a pointer for it
    std::vector<std::pair<IR::Inst*, Candidate>> candidates;
    for (size_t i = 0; i < accesses.size(); i++) {
        const IR::Value address = accesses[i].inst->GetArg(1);
        if (address.IsImmediate() || done[i]) {
            continue;
        }
        IR::Inst* base = address.GetInst();
        s64 offset = 0;
        while (true) {
            if (FitsInAccess(offset, accesses[i].size)) {
                auto iter = std::find_if(candidates.begin(), candidates.end(), [&](const auto& c) { return c.first == base; });
                if (iter == candidates.end()) {
                    iter = candidates.insert(candidates.end(), {base, {}});
                }
                iter->second.accesses.emplace_back(i, static_cast<s32>(offset));
            }
            const auto sum = AsSum(base);
            if (!sum) {
                break;
            }
            base = sum->operand;
            offset += sum->offset;
        }
    }

    // Only the additions between an address and the base are looked at, the last one first: large functions have hundreds of bases,
    // and going through the whole block for each of them took most of the time of the translation
    std::vector<unsigned> uses_gone(candidates.empty() ? 0 : order.size());
    std::vector<unsigned> open;  // a heap of positions with uses_gone > 0
    const auto use_gone = [&](const IR::Inst* inst) {
        if (uses_gone[inst->Position()]++ == 0) {
            open.push_back(inst->Position());
            std::push_heap(open.begin(), open.end());
        }
    };
    for (size_t i = 0; i < uses_gone.size(); i++) {
        order[i]->SetPosition(static_cast<unsigned>(i));
    }

    while (true) {
        // The base that saves the most: additions that nobody needs any more, and two accesses in one instruction
        const std::pair<IR::Inst*, Candidate>* best = nullptr;
        size_t best_saved = 1;  // what the pointer costs
        size_t best_first = 0;  // position of the first of the additions and accesses
        for (const auto& candidate : candidates) {
            size_t first = order.size();
            for (const auto& [i, offset] : candidate.second.accesses) {
                if (!done[i]) {
                    use_gone(accesses[i].inst->GetArg(1).GetInst());
                    first = std::min<size_t>(first, accesses[i].inst->Position());
                }
            }
            if (open.empty()) {
                continue;
            }
            size_t unused = 0;
            while (!open.empty()) {
                std::pop_heap(open.begin(), open.end());
                const unsigned position = open.back();
                open.pop_back();
                const IR::Inst* const inst = order[position];
                const unsigned gone = std::exchange(uses_gone[position], 0);
                if (position <= candidate.first->Position() || gone != inst->UseCount()) {
                    continue;
                }
                if (const auto sum = AsSum(inst)) {
                    unused++;
                    first = std::min<size_t>(first, position);
                    use_gone(sum->operand);
                }
            }
            if (const size_t saved = unused + CountPairs(accesses, done, candidate.second.accesses); saved > best_saved) {
                best = &candidate;
                best_saved = saved;
                best_first = first;
            }
        }
        if (!best) {
            break;
        }

        // Compute it where the first of the additions was
        IR::Inst* const pointer = &*block.PrependNewInst(IR::Block::iterator{*order[best_first]}, IR::Opcode::Identity, {IR::Value{best->first}});
        result.pointers.push_back(pointer);
        for (const auto& [i, offset] : best->second.accesses) {
            if (!done[i]) {
                accesses[i].inst->SetArg(1, IR::Value{pointer});
                result.accesses.emplace_back(accesses[i].inst, offset);
                done[i] = true;
            }
        }
    }
    for (auto iter = order.rbegin(); iter != order.rend(); ++iter) {
        if (!(*iter)->HasUses() && AsSum(*iter)) {
            (*iter)->Invalidate();
        }
    }
    if (sp_is_pointer) {
        // Compute the next value of SP where it gets it: the accesses before are done with the old one then
        for (IR::Inst* const inst : order) {
            if (inst->GetOpcode() != IR::Opcode::A32SetRegister || inst->GetArg(0).GetA32RegRef() != A32::Reg::SP || inst->GetArg(1).IsImmediate()) {
                continue;
            }
            IR::Inst* const value = inst->GetArg(1).GetInst();
            if (!AsSum(value) || value->HasAssociatedPseudoOperation()) {
                continue;
            }
            const IR::Block::iterator from{*value}, to{*inst};
            const bool used_before = std::any_of(std::next(from), to, [&](const IR::Inst& between) {
                for (size_t i = 0; i < between.NumArgs(); i++) {
                    if (const IR::Value arg = between.GetArg(i); !arg.IsImmediate() && arg.GetInst() == value) {
                        return true;
                    }
                }
                return false;
            });
            if (!used_before && std::next(from) != to) {
                block.Instructions().remove(value);
                block.Instructions().insert_before(to, value);
            }
        }
    }
    FindPairs(block, result);
    return result;
}

}  // namespace detail

}  // namespace Dynarmic::Backend::Arm64
