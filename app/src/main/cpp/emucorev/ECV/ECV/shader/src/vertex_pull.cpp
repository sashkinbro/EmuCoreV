// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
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

#include <shader/usse_utilities.h>
#include <shader/vertex_pull.h>

#include <array>
#include <cstddef>

namespace shader::usse::utils {

static spv::Id get_read_only_uint_buffer(spv::Builder &b, SpirvUtilFunctions &utils) {
    if (utils.buffer_address_uint_ro)
        return utils.buffer_address_uint_ro;

    const spv::Id u32 = b.makeUintType(32);
    const spv::Id runtime_array = b.makeRuntimeArray(u32);
    b.addDecoration(runtime_array, spv::DecorationArrayStride, 4);
    const spv::Id buffer_data = b.makeStructType({ runtime_array }, "buffer_ptr_u32_ro");
    b.addDecoration(buffer_data, spv::DecorationBlock);
    b.addMemberName(buffer_data, 0, "data");
    b.addMemberDecoration(buffer_data, 0, spv::DecorationNonWritable);
    b.addMemberDecoration(buffer_data, 0, spv::DecorationOffset, 0);
    utils.buffer_address_uint_ro = b.makePointer(spv::StorageClassPhysicalStorageBuffer, buffer_data);
    return utils.buffer_address_uint_ro;
}

std::vector<spv::Id> pull_vertex_elements(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, const VertexPullRequest &request) {
    const spv::Id u32 = b.makeUintType(32);
    const spv::Id uvec2 = b.makeVectorType(u32, 2);
    const spv::Id boolean = b.makeBoolType();
    const spv::Id zero_u = b.makeUintConstant(0);
    const spv::Id zero_i = b.makeIntConstant(0);

    const uint32_t element_size = request.element_size;
    const uint32_t byte_count = request.element_count * element_size;

    // address, readable size of the stream
    const spv::Id info_ptr = create_access_chain(b, spv::StorageClassUniform, params.render_info_id,
        { b.makeIntConstant(params.stream_info_id), b.makeIntConstant(static_cast<int>(request.stream_slot)) });
    const spv::Id info = b.createLoad(info_ptr, spv::NoPrecision);
    const spv::Id base = b.createCompositeConstruct(uvec2, { b.createCompositeExtract(info, u32, 0), b.createCompositeExtract(info, u32, 1) });
    const spv::Id limit = b.createCompositeExtract(info, u32, 2);

    // byte offset of the attribute in the stream: index * stride + offset, only when it does not overflow (the constant bound is exact)
    const uint32_t max_index = request.stride != 0 ? (0xFFFFFFFFu - request.offset) / request.stride : 0xFFFFFFFFu;
    const spv::Id index_ok = b.createBinOp(spv::OpULessThanEqual, boolean, request.element_index, b.makeUintConstant(max_index));
    spv::Id offset = b.createBinOp(spv::OpIMul, u32, request.element_index, b.makeUintConstant(request.stride));
    offset = b.createBinOp(spv::OpIAdd, u32, offset, b.makeUintConstant(request.offset));

    // the whole attribute has to be inside the readable range: offset + byte_count <= limit, written so that it cannot overflow
    const spv::Id limit_ok = b.createBinOp(spv::OpUGreaterThanEqual, boolean, limit, b.makeUintConstant(byte_count));
    const spv::Id room = b.createBinOp(spv::OpISub, u32, limit, b.makeUintConstant(byte_count));
    const spv::Id fits = b.createBinOp(spv::OpULessThanEqual, boolean, offset, room);
    const spv::Id inside = b.createBinOp(spv::OpLogicalAnd, boolean, index_ok, b.createBinOp(spv::OpLogicalAnd, boolean, limit_ok, fits));

    // aligned 32-bit words that cover the bytes: the first byte is at `shift` (0 to 3) bytes in the first word
    spv::Id address = add_uvec2_uint(b, base, offset);
    const spv::Id address_low = b.createCompositeExtract(address, u32, 0);
    const spv::Id shift = b.createBinOp(spv::OpBitwiseAnd, u32, address_low, b.makeUintConstant(3));
    address = b.createCompositeInsert(b.createBinOp(spv::OpBitwiseAnd, u32, address_low, b.makeUintConstant(~0b11u)), address, uvec2, 0);

    const uint32_t word_count = ((byte_count + 2) >> 2) + 1;
    const spv::Id buffer_type = get_read_only_uint_buffer(b, utils);
    std::vector<spv::Id> words(word_count, zero_u);
    for (uint32_t i = 0; i < word_count; i++) {
        // a word is read only when it holds some of the bytes. The first word starts `shift` bytes before the attribute, which may be before the
        // start of the stream: those bytes are in the same guest page (a mapping and a ring allocation start on an aligned address), and the
        // attribute's own first bytes are in this word, so it must be read (a guard on offset >= shift gave 0 for the first bytes of every
        // attribute at an address that is not a multiple of 4 whose offset in the stream is smaller than that: Killzone Mercenary's visibility
        // test proxies at a 2 mod 4 stream base always tested object 0)
        const spv::Id needed = b.createBinOp(spv::OpUGreaterThan, boolean, b.createBinOp(spv::OpIAdd, u32, shift, b.makeUintConstant(byte_count)), b.makeUintConstant(4 * i));
        const spv::Id condition = b.createBinOp(spv::OpLogicalAnd, boolean, inside, needed);

        const spv::Id word_var = b.createVariable(spv::NoPrecision, spv::StorageClassFunction, u32, "pulled_word", zero_u);
        spv::Builder::If read_if(condition, spv::SelectionControlMaskNone, b);
        const spv::Id word_address = add_uvec2_uint(b, address, b.makeUintConstant(4 * i));
        const spv::Id buffer = b.createUnaryOp(spv::OpBitcast, buffer_type, word_address);
        const spv::Id word_ptr = create_access_chain(b, spv::StorageClassPhysicalStorageBuffer, buffer, { zero_i, zero_i });
        b.createStore(b.createLoad(word_ptr, spv::NoPrecision, spv::MemoryAccessAlignedMask, spv::ScopeMax, 4), word_var);
        read_if.makeEndIf();
        words[i] = b.createLoad(word_var, spv::NoPrecision);
    }

    const auto word = [&](uint32_t i) {
        return i < word_count ? words[i] : zero_u;
    };

    // every element starts `shift + position` bytes into the words, which may move it into the next word
    const uint32_t element_mask = element_size >= 4 ? 0xFFFFFFFFu : ((1u << (element_size * 8)) - 1u);
    std::vector<spv::Id> elements;
    elements.reserve(request.element_count);
    for (uint32_t e = 0; e < request.element_count; e++) {
        const uint32_t position = e * element_size;
        const uint32_t first_word = position >> 2;
        const spv::Id sum = b.createBinOp(spv::OpIAdd, u32, shift, b.makeUintConstant(position & 3));
        const spv::Id wrapped = b.createBinOp(spv::OpUGreaterThanEqual, boolean, sum, b.makeUintConstant(4));
        const spv::Id low_word = b.createTriOp(spv::OpSelect, u32, wrapped, word(first_word + 1), word(first_word));
        const spv::Id bit_shift = b.createBinOp(spv::OpShiftLeftLogical, u32, b.createBinOp(spv::OpBitwiseAnd, u32, sum, b.makeUintConstant(3)), b.makeUintConstant(3));

        spv::Id value = b.createBinOp(spv::OpShiftRightLogical, u32, low_word, bit_shift);
        if (element_size > 1) {
            // the part of the element that lies in the next word (a shift by 32 is not defined: the bit_shift 0 case adds nothing)
            const spv::Id high_word = b.createTriOp(spv::OpSelect, u32, wrapped, word(first_word + 2), word(first_word + 1));
            const spv::Id up_shift = b.createBinOp(spv::OpBitwiseAnd, u32, b.createBinOp(spv::OpISub, u32, b.makeUintConstant(32), bit_shift), b.makeUintConstant(31));
            spv::Id high = b.createBinOp(spv::OpShiftLeftLogical, u32, high_word, up_shift);
            high = b.createTriOp(spv::OpSelect, u32, b.createBinOp(spv::OpIEqual, boolean, bit_shift, zero_u), zero_u, high);
            value = b.createBinOp(spv::OpBitwiseOr, u32, value, high);
        }
        if (element_size < 4)
            value = b.createBinOp(spv::OpBitwiseAnd, u32, value, b.makeUintConstant(element_mask));
        elements.push_back(value);
    }
    return elements;
}

void begin_computed_vertex(spv::Builder &b, SpirvUtilFunctions &utils, std::vector<spv::Id> &interfaces, spv::Id &vertex_index, spv::Id &instance_index) {
    const spv::Id u32 = b.makeUintType(32);
    const spv::Id uvec2 = b.makeVectorType(u32, 2);
    const spv::Id uvec3 = b.makeVectorType(u32, 3);
    const spv::Id boolean = b.makeBoolType();

    // ComputedVerticesConstants
    const spv::Id block = b.makeStructType({ uvec2, u32, u32, u32, u32 }, "ComputedVertices");
    b.addDecoration(block, spv::DecorationBlock);
    constexpr std::array<uint32_t, 5> offsets{ offsetof(ComputedVerticesConstants, indices), offsetof(ComputedVerticesConstants, index_count),
        offsetof(ComputedVerticesConstants, wide), offsetof(ComputedVerticesConstants, first), offsetof(ComputedVerticesConstants, end) };
    for (uint32_t i = 0; i < offsets.size(); i++)
        b.addMemberDecoration(block, i, spv::DecorationOffset, static_cast<int>(offsets[i]));
    const spv::Id constants = b.createVariable(spv::NoPrecision, spv::StorageClassPushConstant, block, "computed_vertices");
    const auto constant = [&](const int i) {
        return b.createLoad(create_access_chain(b, spv::StorageClassPushConstant, constants, { b.makeIntConstant(i) }), spv::NoPrecision);
    };

    const spv::Id invocation = b.createVariable(spv::NoPrecision, spv::StorageClassInput, uvec3, "gl_GlobalInvocationID");
    b.addDecoration(invocation, spv::DecorationBuiltIn, spv::BuiltInGlobalInvocationId);
    interfaces.push_back(invocation);
    vertex_index = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, u32, "computed_vertex_index");
    instance_index = b.createVariable(spv::NoPrecision, spv::StorageClassPrivate, u32, "computed_instance_index");

    const spv::Id number = b.createBinOp(spv::OpIAdd, u32, b.createCompositeExtract(b.createLoad(invocation, spv::NoPrecision), u32, 0), constant(3));
    spv::Builder::If behind(b.createBinOp(spv::OpUGreaterThanEqual, boolean, number, constant(4)), spv::SelectionControlMaskNone, b);
    b.makeReturn(false);
    behind.makeEndIf();

    const spv::Id count = constant(1);
    b.createStore(b.createBinOp(spv::OpUDiv, u32, number, count), instance_index);
    const spv::Id place = b.createBinOp(spv::OpUMod, u32, number, count);

    // the 32-bit word the index is in, and the half of it
    const spv::Id wide = b.createBinOp(spv::OpINotEqual, boolean, constant(2), b.makeUintConstant(0));
    const spv::Id size_shift = b.createTriOp(spv::OpSelect, u32, wide, b.makeUintConstant(2), b.makeUintConstant(1));
    const spv::Id address = add_uvec2_uint(b, constant(0), b.createBinOp(spv::OpShiftLeftLogical, u32, place, size_shift));
    const spv::Id address_low = b.createCompositeExtract(address, u32, 0);
    const spv::Id word_address = b.createCompositeInsert(b.createBinOp(spv::OpBitwiseAnd, u32, address_low, b.makeUintConstant(~0b11u)), address, uvec2, 0);
    const auto read = [&](const spv::Id at) {
        const spv::Id buffer = b.createUnaryOp(spv::OpBitcast, get_read_only_uint_buffer(b, utils), at);
        const spv::Id word = create_access_chain(b, spv::StorageClassPhysicalStorageBuffer, buffer, { b.makeIntConstant(0), b.makeIntConstant(0) });
        return b.createLoad(word, spv::NoPrecision, spv::MemoryAccessAlignedMask, spv::ScopeMax, 4);
    };
    const spv::Id word = read(word_address);
    const spv::Id upper = b.createBinOp(spv::OpINotEqual, boolean, b.createBinOp(spv::OpBitwiseAnd, u32, address_low, b.makeUintConstant(2)), b.makeUintConstant(0));
    const spv::Id half = b.createTriOp(spv::OpSelect, u32, upper, b.createBinOp(spv::OpShiftRightLogical, u32, word, b.makeUintConstant(16)),
        b.createBinOp(spv::OpBitwiseAnd, u32, word, b.makeUintConstant(0xFFFF)));
    // 32-bit indices may lie at a multiple of 2 as well: the other half is in the next word
    b.createStore(half, vertex_index);
    spv::Builder::If long_index(wide, spv::SelectionControlMaskNone, b);
    b.createStore(word, vertex_index);
    spv::Builder::If split(upper, spv::SelectionControlMaskNone, b);
    const spv::Id next = read(add_uvec2_uint(b, word_address, b.makeUintConstant(4)));
    b.createStore(b.createBinOp(spv::OpBitwiseOr, u32, half, b.createBinOp(spv::OpShiftLeftLogical, u32, next, b.makeUintConstant(16))), vertex_index);
    split.makeEndIf();
    long_index.makeEndIf();
}

} // namespace shader::usse::utils
