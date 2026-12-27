// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// Loops whose condition is known when they are translated: "while (register of the PlayStation 2 & busy)" of a port that has 0 for the register. Jak 3
// hung in one: the translator kept the branch, and the look for a halt in front of it overwrote the condition.

#include <dynarmic/backend/arm64/guest_flag_use.h>
#include <dynarmic/frontend/A32/a32_ir_emitter.h>
#include <dynarmic/frontend/A32/a32_types.h>
#include <dynarmic/frontend/A32/translate/a32_translate.h>
#include <dynarmic/frontend/A32/translate/translate_callbacks.h>
#include <dynarmic/ir/basic_block.h>
#include <dynarmic/ir/opt/passes.h>

#include <boost/variant/get.hpp>
#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <vector>

using namespace Dynarmic;

namespace {

constexpr uint32_t kBase = 0x1000;

struct Code final : A32::TranslateCallbacks {
    std::vector<uint16_t> code;
    std::optional<std::uint32_t> MemoryReadCode(A32::VAddr address) override {
        const auto half = [&](const size_t i) -> uint32_t { return i < code.size() ? code[i] : 0x4770; }; // BX LR
        const size_t i = (address - kBase) / 2;
        return half(i) | half(i + 1) << 16;
    }
    bool PreCodeReadHook(bool, A32::VAddr, A32::IREmitter &) override { return true; }
    void PreCodeTranslationHook(bool, A32::VAddr, A32::IREmitter &) override {}
    std::uint64_t GetTicksForCode(bool, A32::VAddr, std::uint32_t) override { return 1; }
};

// The passes of A32AddressSpace that matter here, in their order
IR::Block translate(const std::vector<uint16_t> &thumb) {
    Code code;
    code.code = thumb;
    A32::TranslationOptions options{};
    options.arch_version = A32::ArchVersion::v7;
    IR::Block block = A32::Translate(A32::LocationDescriptor{ kBase, A32::PSR{ 0x20 | 0x10 }, A32::FPSCR{} }, &code, options);
    Optimization::A32GetSetElimination(block, { .convert_nzc_to_nz = true });
    Optimization::DeadCodeElimination(block);
    Backend::Arm64::RemoveUnusedFlagWrites(block, 0);
    Optimization::DeadCodeElimination(block);
    Optimization::ConstantPropagation(block);
    Optimization::KnownBranch(block);
    Optimization::DeadCodeElimination(block);
    return block;
}

std::optional<uint32_t> only_way(const IR::Block &block) {
    const IR::Term::Terminal terminal = block.GetTerminal();
    const auto *link = boost::get<IR::Term::LinkBlock>(&terminal);
    return link ? std::optional<uint32_t>(A32::LocationDescriptor{ link->next }.PC()) : std::nullopt;
}

bool looks_at_a_bit(const IR::Block &block) {
    const IR::Term::Terminal terminal = block.GetTerminal();
    return boost::get<IR::Term::CheckBit>(&terminal) != nullptr;
}

} // namespace

TEST(KnownBranch, AWaitThatIsOverIsLeft) {
    // Jak 3, 0x813276C8: ldr r0,[r7,#0x30]; movs r1,#0; and r1,r1,#0x100; cmp r1,#0; bne back
    const IR::Block block = translate({ 0x6B38, 0x2100, 0xF401, 0x7180, 0x2900, 0xD1F9 });
    ASSERT_TRUE(only_way(block)) << "the condition is known";
    EXPECT_EQ(*only_way(block), kBase + 12);
}

TEST(KnownBranch, AnEndlessWaitStaysOne) {
    // movs r1,#0; orr r1,r1,#0x100; cmp r1,#0; bne back
    const IR::Block block = translate({ 0x2100, 0xF441, 0x7180, 0x2900, 0xD1FA });
    ASSERT_TRUE(only_way(block));
    EXPECT_EQ(*only_way(block), kBase);
}

TEST(KnownBranch, TheOppositeCondition) {
    // movs r1,#0; and r1,r1,#0x100; cmp r1,#0; beq back
    const IR::Block block = translate({ 0x2100, 0xF401, 0x7180, 0x2900, 0xD0FA });
    ASSERT_TRUE(only_way(block));
    EXPECT_EQ(*only_way(block), kBase);
}

TEST(KnownBranch, AConditionOfTheGameIsAsked) {
    // ldr r1,[r7,#0x30]; and r1,r1,#0x100; cmp r1,#0; bne back
    const IR::Block block = translate({ 0x6B39, 0xF401, 0x7180, 0x2900, 0xD1FA });
    EXPECT_FALSE(only_way(block));
    EXPECT_TRUE(looks_at_a_bit(block));
}
