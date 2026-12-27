// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

// The order of the stores of a program as the other cores see it. The loading of Jak 1 never ended in most of the starts: the thread that reads the
// file writes "this is the last part" and the address of the part and then, without a barrier, "a part is there" into a variable; a core of today
// shows the last store first, and the thread that waited took the part for an empty one.

#include <dynarmic/backend/arm64/guest_flag_use.h>
#include <dynarmic/frontend/A32/a32_ir_emitter.h>
#include <dynarmic/frontend/A32/a32_types.h>
#include <dynarmic/frontend/A32/translate/a32_translate.h>
#include <dynarmic/frontend/A32/translate/translate_callbacks.h>
#include <dynarmic/ir/basic_block.h>
#include <dynarmic/ir/opt/passes.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <string>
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
    Optimization::DeadCodeElimination(block);
    Optimization::A32OrderGlobalStores(block);
    return block;
}

// S = a store, B = a barrier, in the order of the block
std::string order_of(const std::vector<uint16_t> &thumb) {
    std::string result;
    for (const IR::Inst &inst : translate(thumb)) {
        if (inst.GetOpcode() == IR::Opcode::A32StoreBarrier) {
            result += 'B';
        } else if (inst.IsMemoryWrite()) {
            result += 'S';
        }
    }
    return result;
}

} // namespace

TEST(GlobalStores, TheMessageOfJakIsThereBeforeItsFlag) {
    // 0x8100264E: "a part is there" = an entry of a table at 0x816B1044
    EXPECT_EQ(order_of({ 0xF641, 0x0058, 0xF2C8, 0x1076, 0x6800, 0xF241, 0x0144, 0xF090, 0x0001, 0x0080, 0xF2C8, 0x116B, 0xF07F, 0x0200, 0x5042, 0xE79A }), "BS");
}

TEST(GlobalStores, AFlagBehindItsMessage) {
    // strh r1,[r4,#2]; str r0,[r4,#4]; movw/movt r3,#0x816B1044; str r1,[r3]; bx lr
    EXPECT_EQ(order_of({ 0x8061, 0x6060, 0xF241, 0x0344, 0xF2C8, 0x136B, 0x6019, 0x4770 }), "SSBS");
}

TEST(GlobalStores, StoresThroughPointersCostNothing) {
    // str r1,[r4]; str r1,[r4,r2]; str r1,[r4,#-4]; push {r4,r5}; bx lr
    EXPECT_EQ(order_of({ 0x6021, 0x50A1, 0xF844, 0x1C04, 0xB430, 0x4770 }), "SSSSS");
}

TEST(GlobalStores, AStepBackIsNoAddress) {
    // movw/movt r3,#0xFFFFFFF0; str r1,[r4,r3]; bx lr
    EXPECT_EQ(order_of({ 0xF64F, 0x73F0, 0xF6CF, 0x73FF, 0x50E1, 0x4770 }), "S");
}

TEST(GlobalStores, OneInstructionHasOneBarrier) {
    // movw/movt r3,#0x816B1044; stmia r3!,{r0,r1,r2}; bx lr
    EXPECT_EQ(order_of({ 0xF241, 0x0344, 0xF2C8, 0x136B, 0xC307, 0x4770 }), "BSSS");
}

TEST(GlobalStores, LongSumsAreLeftQuickly) {
    // adds r0,r0,r1; adds r1,r1,r0 ... a tree of sums that doubles with every step; str r2,[r0]; bx lr
    std::vector<uint16_t> thumb;
    for (int i = 0; i < 30; i++) {
        thumb.push_back(0x1840);
        thumb.push_back(0x1809);
    }
    thumb.push_back(0x6002);
    thumb.push_back(0x4770);
    EXPECT_EQ(order_of(thumb), "S");
}
