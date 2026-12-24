// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// shader/draw_constants.h: which part of the uniform buffers a draw brings to its program, where it lies in the info block, and the loads
// that take it from there.

#include <gtest/gtest.h>

#include <gxm/types.h>
#include <shader/draw_constants.h>
#include <shader/uniform_block.h>

#include <SPIRV/spirv.hpp>

#include <array>
#include <cstddef>
#include <cstring>
#include <map>
#include <memory>
#include <new>

#include "draw_constants_modules.inc"

namespace {

// a program with uniform buffer 2 (host slot 3) of 64 words; its address is in sa7
struct Program {
    alignas(8) std::array<uint8_t, 1024> storage{};
    SceGxmProgram *program;

    explicit Program(std::initializer_list<uint64_t> code, const uint32_t words = 64) {
        program = ::new (storage.data()) SceGxmProgram{};
        program->container_count = 1;
        program->container_offset = static_cast<uint32_t>(256 - offsetof(SceGxmProgram, container_offset));
        program->uniform_buffer_count = 1;
        program->uniform_buffer_offset = static_cast<uint32_t>(320 - offsetof(SceGxmProgram, uniform_buffer_offset));
        program->primary_program_offset = static_cast<uint32_t>(512 - offsetof(SceGxmProgram, primary_program_offset));
        program->secondary_program_offset = static_cast<uint32_t>(640 - offsetof(SceGxmProgram, secondary_program_offset));
        program->secondary_program_offset_end = static_cast<uint32_t>(640 - offsetof(SceGxmProgram, secondary_program_offset_end));
        program->primary_program_instr_count = static_cast<uint32_t>(code.size());
        std::memcpy(storage.data() + 512, code.begin(), code.size() * sizeof(uint64_t));

        SceGxmProgramParameterContainer container{};
        container.container_index = 19;
        std::memcpy(storage.data() + 256, &container, sizeof(container));
        SceGxmUniformBufferInfo buffer{};
        buffer.reside_buffer = 2;
        buffer.ldst_base_offset = 7;
        std::memcpy(storage.data() + 320, &buffer, sizeof(buffer));

        SceGxmProgramParameter parameter{};
        parameter.category = SCE_GXM_PARAMETER_CATEGORY_UNIFORM_BUFFER;
        parameter.resource_index = 2;
        parameter.array_size = words * 4; // bytes
        parameter.component_count = 1;
        // a uniform in the buffer: without one the symbols count as stripped and the size as unknown
        SceGxmProgramParameter uniform{};
        uniform.category = SCE_GXM_PARAMETER_CATEGORY_UNIFORM;
        uniform.container_index = 2;
        uniform.array_size = 1;
        uniform.component_count = 4;
        program->parameter_count = 2;
        program->parameters_offset = static_cast<uint32_t>(768 - offsetof(SceGxmProgram, parameters_offset));
        std::memcpy(storage.data() + 768, &parameter, sizeof(parameter));
        std::memcpy(storage.data() + 768 + sizeof(parameter), &uniform, sizeof(uniform));
    }
};

// LDR of `count` words at sa7 + 4 * index (+ a register)
uint64_t load(const uint32_t index, const uint32_t count, const bool computed = false) {
    uint64_t inst = uint64_t{ 0b11101 } << 59;
    inst |= uint64_t{ 7 } << 14 | uint64_t{ 1 } << 50 | uint64_t{ 1 } << 34; // src0 = sa7
    inst |= uint64_t{ 1 } << 53; // plain offsets
    inst |= static_cast<uint64_t>(count - 1) << 44;
    if (computed)
        inst |= uint64_t{ 1 } << 7; // src1 = r1
    else
        inst |= static_cast<uint64_t>(index) << 7 | uint64_t{ 2 } << 30 | uint64_t{ 1 } << 49; // src1 = the index
    inst |= uint64_t{ 2 } << 28 | uint64_t{ 1 } << 48; // src2 = 0
    return inst;
}

std::map<uint32_t, int> count_ops(const std::vector<uint32_t> &code) {
    std::map<uint32_t, int> ops;
    for (size_t pc = 5; pc < code.size() && (code[pc] >> 16) != 0; pc += code[pc] >> 16)
        ops[code[pc] & 0xFFFFu]++;
    return ops;
}

} // namespace

TEST(DrawConstants, FixedLoadsAreLaidOut) {
    const Program p({ load(9, 4), load(14, 2) }); // bytes 36..52 and 56..64
    const shader::DrawConstants layout = shader::draw_constants(*p.program);
    EXPECT_EQ(layout.parts[3].from, 32u);
    EXPECT_EQ(layout.parts[3].size, 32u);
    EXPECT_EQ(layout.parts[3].offset, 0u);
    EXPECT_EQ(layout.size, 32u);
    EXPECT_EQ(layout.whole, 1u << 3);
    EXPECT_EQ(layout.computed, 0u);
}

TEST(DrawConstants, AComputedLoadKeepsTheBufferInMemory) {
    const Program p({ load(0, 4), load(0, 4, true) });
    const shader::DrawConstants layout = shader::draw_constants(*p.program);
    EXPECT_EQ(layout.parts[3].size, 16u); // the fixed part comes with the draw all the same
    EXPECT_EQ(layout.whole, 0u);
    EXPECT_EQ(layout.computed, 1u << 3);
}

TEST(DrawConstants, BehindTheDeclaredEndIsMemory) {
    const Program p({ load(0, 4), load(8, 4) }, 8);
    const shader::DrawConstants layout = shader::draw_constants(*p.program);
    EXPECT_EQ(layout.parts[3].size, 32u);
    EXPECT_EQ(layout.whole, 0u);
}

TEST(DrawConstants, AProgramThatWritesMemoryGetsNone) {
    uint64_t store = load(0, 4);
    store ^= uint64_t{ 0b11101 ^ 0b11110 } << 59;
    const Program p({ load(0, 4), store });
    const shader::DrawConstants layout = shader::draw_constants(*p.program);
    EXPECT_EQ(layout.size, 0u);
    EXPECT_EQ(layout.whole, 0u);
    EXPECT_TRUE(layout.stores);

    const Program flagged({ load(0, 4) });
    flagged.program->program_flags = SCE_GXM_PROGRAM_FLAG_BUFFER_STORE;
    EXPECT_EQ(shader::draw_constants(*flagged.program).size, 0u);
}

TEST(DrawConstants, TheBlockHoldsThemBetweenTheAddressesAndTheStreams) {
    using Block = shader::RenderVertUniformBlockExtended;
    const auto block = std::make_unique<Block>();
    block->set_buffer_count(3);
    block->set_constants_size(32);
    block->set_stream_info(0, 0x1122334455667788ull, 99);
    const std::array<uint32_t, 4> values = { 1, 2, 3, 4 };
    block->set_constants(16, values.data(), sizeof(values));
    EXPECT_TRUE(block->changed);

    const uint32_t constants = Block::get_constants_offset(3), streams = Block::get_stream_info_offset(3, 32);
    EXPECT_EQ(constants % 16, 0u);
    EXPECT_GE(constants, Block::get_buffer_addresses_offset(3) + 3 * sizeof(uint64_t));
    EXPECT_EQ(streams, constants + 32);
    EXPECT_EQ(block->get_size(), streams + sizeof(shader::VertexStreamInfo));
    EXPECT_LE(block->get_size(), Block::get_max_size());
    std::vector<uint8_t> bytes(block->get_size());
    block->copy_to(bytes.data());
    EXPECT_EQ(std::memcmp(bytes.data() + constants + 16, values.data(), sizeof(values)), 0);
    uint32_t limit = 0;
    std::memcpy(&limit, bytes.data() + streams + 8, sizeof(limit));
    EXPECT_EQ(limit, 99u);

    // the same data does not renew the block, other data and none do
    EXPECT_FALSE(block->changed);
    block->set_constants(16, values.data(), sizeof(values));
    block->clear_constants(0, 16);
    EXPECT_FALSE(block->changed);
    block->clear_constants(16, 16);
    EXPECT_TRUE(block->changed);
}

TEST(DrawConstants, AFixedLoadReadsTheBlockAComputedOneMemory) {
    // a load at buffer 1 + 20 and one at buffer 0 + an input; the constants are behind the addresses
    std::vector<uint32_t> code(std::begin(kFixedAndComputed), std::end(kFixedAndComputed));
    shader::DrawConstants layout;
    layout.parts[1] = { .from = 16, .size = 20, .offset = 0 }; // the load needs the bytes 20 to 36
    layout.size = 32;
    layout.whole = 1u << 1;
    uint32_t still_read = 0;
    ASSERT_TRUE(shader::make_draw_constants(code, layout, { 1, 16, 32 }, &still_read));
    EXPECT_EQ(still_read, 1u << 0);
    auto ops = count_ops(code);
    EXPECT_EQ(ops[spv::OpBitcast], 1); // one pointer to memory is left
    EXPECT_EQ(ops[spv::OpVectorShuffle], 1); // words 1 to 4 of the constants lie in two vectors

    // a part that does not hold the whole load leaves it alone
    code.assign(std::begin(kFixedAndComputed), std::end(kFixedAndComputed));
    layout.parts[1].size = 16;
    ASSERT_TRUE(shader::make_draw_constants(code, layout, { 1, 16, 32 }, &still_read));
    EXPECT_EQ(still_read, (1u << 0) | (1u << 1));
    EXPECT_EQ(count_ops(code)[spv::OpBitcast], 2);
}
