// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// Advanced SIMD of the guest, one instruction for one of ARM64 (dynarmic, ir/host_vector.h): the translator must choose the very instruction that the
// assembler knows under that name, for the registers in question, and say which halves it reads and which flags it can set.

#include <dynarmic/frontend/A32/a32_ir_emitter.h>
#include <dynarmic/frontend/A32/a32_types.h>
#include <dynarmic/frontend/A32/translate/a32_translate.h>
#include <dynarmic/frontend/A32/translate/translate_callbacks.h>
#include <dynarmic/ir/basic_block.h>
#include <dynarmic/ir/host_vector.h>
#include <dynarmic/ir/opcodes.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>

struct HostVectorCase {
    const char *guest;
    const char *host;
    uint32_t code; // as it lies in memory
    uint32_t instruction;
    uint32_t lower; // bit i: of operand i only the lower half is read
    uint32_t flags; // 1: may saturate, 2: floating point in the standard mode, 4: the upper half of the result is zero
};

#include "host_vector_cases.inc"

using namespace Dynarmic;

namespace {

struct Code final : A32::TranslateCallbacks {
    uint32_t word = 0;
    std::optional<std::uint32_t> MemoryReadCode(A32::VAddr address) override { return address == 0x1000 ? word : 0x47704770u; } // BX LR
    bool PreCodeReadHook(bool, A32::VAddr, A32::IREmitter &) override { return true; }
    void PreCodeTranslationHook(bool, A32::VAddr, A32::IREmitter &) override {}
    std::uint64_t GetTicksForCode(bool, A32::VAddr, std::uint32_t) override { return 1; }
};

IR::Block translate(uint32_t word, bool host_vector) {
    Code code;
    code.word = word;
    A32::TranslationOptions options{};
    options.arch_version = A32::ArchVersion::v7;
    options.host_vector = host_vector;
    return A32::Translate(A32::LocationDescriptor{ 0x1000, A32::PSR{ 0x20 | 0x10 }, A32::FPSCR{} }.SetSingleStepping(true), &code, options);
}

// The host register that holds the guest register whose value this is, 99: something else
uint32_t home(const IR::Value &value) {
    const IR::Inst *inst = value.GetInstRecursive();
    if (inst->GetOpcode() == IR::Opcode::VectorBroadcastElement16)
        inst = inst->GetArg(0).GetInstRecursive();
    if (inst->GetOpcode() != IR::Opcode::A32GetVector)
        return 99;
    const A32::ExtReg reg = inst->GetArg(0).GetA32ExtRegRef();
    return static_cast<uint32_t>(16 + (A32::IsQuadExtReg(reg) ? A32::RegNumber(reg) : A32::RegNumber(reg) / 2));
}

struct Found {
    uint32_t count = 0, instruction = 0, lower = 0, flags = 0;
};

Found find(IR::Block &block) {
    Found found;
    uint32_t destination = 99;
    for (const IR::Inst &inst : block) {
        if (inst.GetOpcode() == IR::Opcode::A32SetVector) {
            const A32::ExtReg reg = inst.GetArg(0).GetA32ExtRegRef();
            destination = static_cast<uint32_t>(16 + (A32::IsQuadExtReg(reg) ? A32::RegNumber(reg) : A32::RegNumber(reg) / 2));
        }
    }
    for (const IR::Inst &inst : block) {
        const IR::Opcode opcode = inst.GetOpcode();
        if (opcode != IR::Opcode::HostVector1 && opcode != IR::Opcode::HostVector2 && opcode != IR::Opcode::HostVector3)
            continue;
        found.count++;
        const size_t operands = inst.NumArgs() - 1;
        const uint64_t word = inst.GetArg(operands).GetU64();
        found.instruction = static_cast<uint32_t>(word) | destination;
        size_t first = 0;
        if (operands == 3 || (operands == 2 && IR::HostVector::IsAccumulatingShift(word))) {
            EXPECT_EQ(home(inst.GetArg(0)), destination) << "the result grows in its own register";
            first = 1;
        }
        found.instruction |= home(inst.GetArg(first)) << 5;
        if (first + 1 < operands)
            found.instruction |= home(inst.GetArg(first + 1)) << 16;
        for (size_t i = 0; i < operands; i++)
            found.lower |= (word & IR::HostVector::ReadsLower(i)) != 0 ? 1u << i : 0;
        found.flags = (inst.WritesToFPSRCumulativeSaturationBit() ? 1 : 0) | (inst.ReadsFromAndWritesToFPSRCumulativeExceptionBits() ? 2 : 0);
        EXPECT_EQ(inst.MayHaveSideEffects(), found.flags != 0) << "flags nobody may lose";
        found.flags |= (word & IR::HostVector::clears_upper) != 0 ? 4 : 0;
    }
    return found;
}

} // namespace

TEST(HostVector, EveryInstructionIsTheOneOfTheAssembler) {
    ASSERT_GT(std::size(kCases), 1000u);
    for (const HostVectorCase &c : kCases) {
        SCOPED_TRACE(std::string(c.guest) + "  ->  " + c.host);
        IR::Block block = translate(c.code, true);
        const Found found = find(block);
        ASSERT_EQ(found.count, 1u);
        EXPECT_EQ(found.instruction, c.instruction) << std::hex << found.instruction << " and not " << c.instruction;
        EXPECT_EQ(found.lower, c.lower);
        EXPECT_EQ(found.flags, c.flags);
    }
}

TEST(HostVector, OtherHostsNeverSeeThem) {
    for (const HostVectorCase &c : kCases) {
        IR::Block block = translate(c.code, false);
        ASSERT_EQ(find(block).count, 0u) << c.guest;
    }
}
