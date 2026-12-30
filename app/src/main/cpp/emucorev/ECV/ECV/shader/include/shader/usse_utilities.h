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

#pragma once

#include <unordered_map>

#include <SPIRV/SpvBuilder.h>
#include <shader/usse_translator_types.h>
#include <shader/usse_types.h>

struct FeatureState;

namespace shader::usse::utils {

struct SpirvUtilFunctions {
    spv::Id std_builtins{};
    std::map<DataType, spv::Function *> unpack_funcs;
    std::map<DataType, spv::Function *> pack_funcs;
    spv::Function *fetch_memory{ nullptr };
    spv::Function *unpack_fx10{ nullptr };
    spv::Function *pack_fx10{ nullptr };

    // buffer_address_vec[i][1] contains the buffer pointer with an array of vec_i and stride 16 bytes
    // 0 in the last index is for the read buffer, 1 is for the write buffer
    // this is technically not a function but is the best place to put it
    // buffer_address_vec[0] is for a packed float[] array
    spv::Id buffer_address_vec[5][2] = {};

    // writable uint[] view of a mapped buffer (physical storage buffer pointer), used for the atomic read-modify-write of 8/16-bit stores
    spv::Id buffer_address_uint_rw{};

    // read-only uint[] view of a mapped buffer (physical storage buffer pointer), used by the vertex pulling
    spv::Id buffer_address_uint_ro{};

    // storeMemory(addr, value, bits): write of 8/16/32 bits into the storage-buffer copy of the guest uniform buffers (memory mapping disabled)
    spv::Function *store_memory{ nullptr };
    // number of store_memory() call sites emitted. Non-zero means the shader writes the container, which is then declared writable
    // (and the renderer must write it back, see UsseTranslationStats::buffer_store_count)
    uint32_t buffer_store_count{ 0 };

    // Values that were widened from halves (features.half_arithmetic). load() leaves the halves of an F16 operand here, F16 instructions
    // compute with them and store() writes them back without a conversion. The key is the 32-bit value every other instruction sees.
    struct HalfValue {
        spv::Id id{};
        float bound = 0.0f; // no lane is larger than this; above half_max the value has to be saturated when it is stored
    };
    std::unordered_map<spv::Id, HalfValue> halves;

    // Private uint[] copy of the program's literal buffer, created on the first dynamic-index (or store) access
    spv::Id literal_buffer_array{};
    // set once a store to the literal buffer has been emitted: later literal reads must see the written data (read the mirror, not the constants)
    bool literal_buffer_written{ false };
};

// odd_offset: whether an offset that is not a constant is odd (it has to be known); any_offset: it is not known
spv::Id finalize(spv::Builder &b, spv::Id first, spv::Id second, const Swizzle4 swizz, spv::Id offset, const Imm4 dest_mask, bool odd_offset = false, bool any_offset = false);
spv::Id load(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, const FeatureState &features, Operand op, const Imm4 dest_mask, int shift_offset);
void store(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, const FeatureState &features, Operand dest, spv::Id source, std::uint8_t dest_mask, int off);

spv::Id unpack(spv::Builder &b, SpirvUtilFunctions &utils, const FeatureState &features, spv::Id target, const DataType type, Swizzle4 swizz, const Imm4 dest_mask,
    const int offset);

spv::Id unpack_one(spv::Builder &b, SpirvUtilFunctions &utils, const FeatureState &features, spv::Id scalar, const DataType type);
spv::Id pack_one(spv::Builder &b, SpirvUtilFunctions &utils, const FeatureState &features, spv::Id vec, const DataType source_type);

constexpr float half_max = 65504.0f;

// The halves behind a value that load() or widen_half() made, nullptr when it has none
const SpirvUtilFunctions::HalfValue *find_half(const SpirvUtilFunctions &utils, spv::Id value);
// Makes the 32-bit value of a half (or a vector of halves) and remembers where it came from
spv::Id widen_half(spv::Builder &b, SpirvUtilFunctions &utils, spv::Id half, float bound);

spv::Id fetch_memory(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, spv::Id addr);
// Writes `value` (uint32, only the low `bits` bits are used) at byte address `addr` of the storage-buffer copy of the guest buffers.
// Only valid when memory mapping is disabled (params.buffers / params.buffer_container are then populated).
void store_memory(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, spv::Id addr, spv::Id value, int bits);
void buffer_address_access(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, const FeatureState &features, Operand dest, int dest_offset, spv::Id addr, uint32_t component_size, uint32_t nb_components, int buffer_idx = -1, bool is_buffer_store = false);

spv::Id make_vector_or_scalar_type(spv::Builder &b, spv::Id component, int size);

spv::Id unwrap_type(spv::Builder &b, spv::Id type);

spv::Id convert_to_float(spv::Builder &b, const SpirvUtilFunctions &utils, spv::Id opr, DataType type, bool normal);
spv::Id convert_to_int(spv::Builder &b, const SpirvUtilFunctions &utils, spv::Id opr, DataType type, bool normal);

// Where and what the vertex shader reads for one pulled attribute
struct VertexPullRequest {
    uint32_t stream_slot = 0; // index into the stream_info[] array of the vertex render info block
    uint32_t offset = 0; // byte offset of the attribute in the vertex
    uint32_t stride = 0;
    spv::Id element_index = spv::NoResult; // uint: the vertex index (per vertex stream) or the instance index (per instance stream)
    uint32_t element_count = 0; // number of elements read
    uint32_t element_size = 0; // bytes of one element: 1, 2 or 4
};

// Reads element_count elements of element_size bytes from the guest memory of the stream (little endian, any alignment, built from the
// aligned 32-bit words that cover them). Returns one uint per element holding its bits, zero extended. Every word is read only inside
// the readable range of the stream (stream_info limit); an element that is not fully inside it, or an index whose address overflows,
// reads as 0.
std::vector<spv::Id> pull_vertex_elements(spv::Builder &b, const SpirvShaderParameters &params, SpirvUtilFunctions &utils, const VertexPullRequest &request);

// The begin of a vertex program that runs as a compute shader (Hints::vertices_computed), in its entry point: ends the invocations behind
// the last vertex and sets the two private variables (uint) to the index of the vertex and to its instance
void begin_computed_vertex(spv::Builder &b, SpirvUtilFunctions &utils, std::vector<spv::Id> &interfaces, spv::Id &vertex_index, spv::Id &instance_index);

spv::Id add_uvec2_uint(spv::Builder &b, spv::Id vec, spv::Id to_add);
spv::Id add_uvec2_int(spv::Builder &b, spv::Id vec, spv::Id to_add_signed);
size_t dest_mask_to_comp_count(shader::usse::Imm4 dest_mask);

spv::Id create_access_chain(spv::Builder &b, const spv::StorageClass storage_class, const spv::Id base, const std::vector<spv::Id> &offsets);

template <typename T>
spv::Id make_uniform_vector_from_type(spv::Builder &b, spv::Id type, T val) {
    const int num_comp = b.getNumTypeComponents(type);
    spv::Id v_elem_type = (num_comp > 1) ? b.getContainedTypeId(type) : type;

    spv::Id cnst = spv::NoResult;

    if (b.isUintType(v_elem_type)) {
        cnst = b.makeUintConstant(val);
    } else if (b.isIntType(v_elem_type)) {
        cnst = b.makeIntConstant(val);
    } else {
        cnst = b.makeFloatConstant(val);
    }

    if (num_comp == 1) {
        return cnst;
    }

    std::vector<spv::Id> c_vecs(num_comp, cnst);
    spv::Id v0 = b.makeCompositeConstant(type, c_vecs);

    return v0;
}

template <typename F>
void make_for_loop(spv::Builder &b, spv::Id iterator, spv::Id initial_value_ite, spv::Id iterator_limit, F body) {
    auto blocks = b.makeNewLoop();
    b.createStore(initial_value_ite, iterator);
    b.createBranch(true, &blocks.head);

    b.setBuildPoint(&blocks.head);

    spv::Id compare_result = b.createBinOp(spv::OpSLessThan, b.makeBoolType(), b.createLoad(iterator, spv::NoPrecision), iterator_limit);

    b.createLoopMerge(&blocks.merge, &blocks.continue_target, spv::LoopControlMaskNone, {});
    b.createConditionalBranch(compare_result, &blocks.body, &blocks.merge);

    b.setBuildPoint(&blocks.body);
    body();

    // Increase i
    spv::Id add_to_me = b.createBinOp(spv::OpIAdd, b.makeIntegerType(32, true), b.createLoad(iterator, spv::NoPrecision), b.makeIntConstant(1));
    b.createStore(add_to_me, iterator);

    b.createBranch(true, &blocks.continue_target);

    b.setBuildPoint(&blocks.continue_target);
    b.createBranch(true, &blocks.head);

    b.setBuildPoint(&blocks.merge);
    b.closeLoop();
}
} // namespace shader::usse::utils
