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

// See draw_constants.h.

#define SPV_ENABLE_UTILITY_CODE
#include <SPIRV/spirv.hpp>

#include <shader/draw_constants.h>
#include <shader/gxp_parser.h>
#include <shader/usse_decoder_helpers.h>
#include <shader/usse_program_analyzer.h>

#include <gxm/functions.h>

#include <algorithm>
#include <bit>
#include <initializer_list>
#include <map>
#include <set>
#include <unordered_map>

namespace shader {

namespace {

constexpr uint32_t SA_REGISTERS = 128;

uint32_t host_buffer(const uint32_t guest) {
    return guest < SCE_GXM_MAX_UNIFORM_BUFFERS ? guest + SCE_GXM_UNIFORM_BUFFER_OFFSET : SCE_GXM_DEFAULT_UNIFORM_BUFFER_CONTAINER_INDEX;
}

uint8_t field(const uint64_t instruction, const int lowest, const int count) {
    return static_cast<uint8_t>((instruction >> lowest) & ((1ull << count) - 1));
}

} // namespace

DrawConstants draw_constants(const SceGxmProgram &program) {
    DrawConstants result;
    // what it writes it may read again
    if (program.program_flags & SCE_GXM_PROGRAM_FLAG_BUFFER_STORE)
        return result;

    struct Reads {
        int64_t first = INT64_MAX, last = 0; // bytes
        uint64_t declared = 0;
        bool all = true; // every read can be served from the constants
    };
    std::array<Reads, SCE_GXM_REAL_MAX_UNIFORM_BUFFER> reads;
    const auto add = [](Reads &r, const int64_t from, const int64_t to) {
        r.first = std::min(r.first, from);
        r.last = std::max(r.last, to);
    };

    // the blocks copied into registers before the program starts (convert_gxp)
    const usse::ProgramInput input = get_program_input(program);
    uint32_t used = 0;
    for (const auto &buffer : input.uniform_buffers) {
        if (buffer.index >= SCE_GXM_REAL_MAX_UNIFORM_BUFFER)
            continue;
        const uint32_t k = host_buffer(buffer.index);
        used |= 1u << k;
        reads[k].declared = static_cast<uint64_t>(buffer.size) * 4;
        if (buffer.reg_block_size > 0 && buffer.reg_start_offset < SA_REGISTERS)
            add(reads[k], 0, static_cast<int64_t>(std::min(buffer.reg_block_size, SA_REGISTERS - buffer.reg_start_offset)) * 4);
    }

    // the loads at a fixed place: the base is the register that holds a buffer's address, both offsets are immediates
    struct Base {
        uint32_t buffer = 0;
        int32_t bias = 0;
    };
    std::map<uint32_t, Base> bases;
    std::set<uint32_t> own_buffers; // addresses of the thread, texture and literal buffers: not the guest's memory
    bool stores = false;
    const SceGxmProgramParameterContainer *container = gxp::get_container_by_index(program, 19);
    const SceGxmUniformBufferInfo *infos = program.uniform_buffer();
    for (uint32_t i = 0; i < program.uniform_buffer_count; i++) {
        const uint32_t place = (container ? container->base_sa_offset : 0u) + infos[i].ldst_base_offset;
        if (infos[i].reside_buffer < SCE_GXM_REAL_MAX_UNIFORM_BUFFER)
            bases[place] = { host_buffer(infos[i].reside_buffer), infos[i].ldst_base_value };
        else
            own_buffers.insert(place);
    }
    const auto scan = [&](const uint64_t *code, const uint64_t count, const bool secondary) {
        for (uint64_t i = 0; code && i < count; i++) {
            const uint64_t inst = code[i];
            const uint32_t opcode = static_cast<uint32_t>(inst >> 59);
            if (opcode != 0b11101 && opcode != 0b11110) // LDR, STR
                continue;
            usse::Operand base, offset, more;
            usse::decode_src0(base, field(inst, 14, 7), field(inst, 34, 1), field(inst, 50, 1), false, 7, secondary);
            if (opcode == 0b11110) {
                stores = stores || base.bank != usse::RegisterBank::SECATTR || !own_buffers.contains(base.num);
                continue;
            }
            usse::decode_src12(offset, field(inst, 7, 7), field(inst, 30, 2), field(inst, 49, 1), false, 7, secondary);
            usse::decode_src12(more, field(inst, 0, 7), field(inst, 28, 2), field(inst, 48, 1), false, 7, secondary);
            const auto found = base.bank == usse::RegisterBank::SECATTR ? bases.find(base.num) : bases.end();
            if (found == bases.end() || offset.bank != usse::RegisterBank::IMMEDIATE || more.bank != usse::RegisterBank::IMMEDIATE)
                continue; // get_dynamic_uniform_buffers() knows about it
            const uint8_t type = field(inst, 36, 2);
            const int64_t element = type == 0 ? 4 : type == 1 ? 2 : 1;
            const int64_t count_read = field(inst, 44, 4) + 1;
            const bool plain_offset = field(inst, 53, 1) != 0;
            const int64_t start = static_cast<int64_t>(found->second.bias) + offset.num * element + (plain_offset ? 0 : 4) + more.num;
            Reads &r = reads[found->second.buffer];
            if (start < 0 || (start & 3) || (element < 4 && count_read > 1))
                r.all = false; // which word a byte lies in is worked out by the program
            if (start >= 0)
                add(r, start & ~int64_t{ 3 }, (start + count_read * element + 3) & ~int64_t{ 3 });
        }
    };
    const uint64_t *secondary = program.secondary_program_start();
    const uint64_t secondary_available = program.is_secondary_program_available() ? program.secondary_program_end() - secondary : 0;
    scan(secondary, std::min<uint64_t>(program.secondary_program_instr_count, secondary_available), true);
    scan(program.primary_program_start(), program.primary_program_instr_count, false);

    result.stores = stores;
    if (stores)
        return result;

    const uint32_t computed = usse::get_dynamic_uniform_buffers(program);
    result.computed = computed;
    for (uint32_t k = 0; k < SCE_GXM_REAL_MAX_UNIFORM_BUFFER; k++) {
        const Reads &r = reads[k];
        if (!((used >> k) & 1))
            continue;
        if (r.last == 0) {
            if (r.all && !((computed >> k) & 1))
                result.whole |= 1u << k;
            continue;
        }
        DrawConstants::Part &part = result.parts[k];
        part.from = static_cast<uint32_t>(std::min<int64_t>(r.first & ~int64_t{ 15 }, 0x7FFFFFF0));
        // what lies behind the declared end is not the program's data: it stays a read of memory
        const uint64_t end = std::min<uint64_t>(static_cast<uint64_t>(r.last), r.declared);
        const uint64_t wanted = end > part.from ? end - part.from : 0;
        part.size = static_cast<uint32_t>(std::min<uint64_t>(wanted, MAX_DRAW_CONSTANTS - result.size));
        part.offset = result.size;
        if (part.size == 0)
            part = {};
        result.size += (part.size + 15) & ~15u;
        if (r.all && !((computed >> k) & 1) && part.from + part.size >= static_cast<uint64_t>(r.last))
            result.whole |= 1u << k;
    }
    return result;
}

namespace {

// An address from another member of the block: a vertex stream the program reads by itself (vertex_pull.h)
constexpr uint32_t VERTEX_STREAM = 1u << 30;
static_assert(SCE_GXM_REAL_MAX_UNIFORM_BUFFER < 30);

struct Place {
    uint32_t buffers = 0; // bits, 0: not an address of the block
    bool fixed = false;
    int64_t offset = 0;
};

struct Rewriter {
    const std::vector<uint32_t> &in;
    const DrawConstants &constants;
    const DrawConstantsBlock &block;
    std::vector<uint32_t> declarations, body;
    std::vector<uint32_t> def; // where the result is made, 0: nowhere
    std::vector<uint32_t> stride; // of an array type
    uint32_t bound;
    uint32_t body_begin = 0;

    uint32_t info = 0; // the variable
    int64_t addresses_member = -1, constants_member = -1;
    uint32_t float_type = 0, vec4_type = 0, int_type = 0;
    uint32_t still_read = 0;
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> pointer_types; // (storage class, type)
    std::map<uint32_t, uint32_t> int_constants, float_vectors;

    // vectors of the block that are loaded already: in the first block of the function, and in this one
    std::unordered_map<uint32_t, uint32_t> loaded_first, loaded_here;

    Rewriter(const std::vector<uint32_t> &words, const DrawConstants &layout, const DrawConstantsBlock &place)
        : in(words)
        , constants(layout)
        , block(place)
        , bound(words.size() > 5 ? words[3] : 0) {}

    spv::Op op_at(const size_t pc) const { return static_cast<spv::Op>(in[pc] & 0xFFFFu); }
    uint32_t size_at(const size_t pc) const { return in[pc] >> 16; }
    spv::Op op_of(const uint32_t id) const { return id < def.size() && def[id] ? op_at(def[id]) : spv::OpNop; }
    const uint32_t *words_of(const uint32_t id) const { return &in[def[id]]; }

    static void put(std::vector<uint32_t> &to, const spv::Op op, std::initializer_list<uint32_t> words) {
        to.push_back(static_cast<uint32_t>(op) | static_cast<uint32_t>(words.size() + 1) << 16);
        to.insert(to.end(), words);
    }

    bool constant(const uint32_t id, uint32_t &value) const {
        if (op_of(id) == spv::OpConstantNull) {
            value = 0;
            return true;
        }
        if (op_of(id) == spv::OpBitcast)
            return constant(words_of(id)[3], value);
        if (op_of(id) != spv::OpConstant || size_at(def[id]) != 4)
            return false;
        value = words_of(id)[3];
        return true;
    }

    uint32_t int_constant(const uint32_t value) {
        uint32_t &id = int_constants[value];
        if (!id) {
            id = bound++;
            put(declarations, spv::OpConstant, { int_type, id, value });
        }
        return id;
    }

    uint32_t pointer_to(const uint32_t type) {
        uint32_t &id = pointer_types[{ spv::StorageClassUniform, type }];
        if (!id) {
            id = bound++;
            put(declarations, spv::OpTypePointer, { id, spv::StorageClassUniform, type });
        }
        return id;
    }

    uint32_t float_vector(const uint32_t lanes) {
        if (lanes == 1)
            return float_type;
        uint32_t &id = float_vectors[lanes];
        if (!id) {
            id = bound++;
            put(declarations, spv::OpTypeVector, { id, float_type, lanes });
        }
        return id;
    }

    // Load of buffer_addresses[k], or of its low word
    Place address_of(const uint32_t load, const bool low_word) const {
        const uint32_t chain = words_of(load)[3];
        if (op_of(chain) != spv::OpAccessChain)
            return {};
        const uint32_t *w = words_of(chain);
        const uint32_t n = size_at(def[chain]);
        uint32_t member = 0, k = 0, lane = 0;
        if (n < 6 || w[3] != info || !constant(w[4], member))
            return {};
        if (member != addresses_member)
            return { VERTEX_STREAM, false, 0 };
        if (n != (low_word ? 7u : 6u))
            return {};
        if (low_word && (!constant(w[6], lane) || lane != 0))
            return {};
        if (!constant(w[5], k) || k >= SCE_GXM_REAL_MAX_UNIFORM_BUFFER)
            return { COMPUTED_BUFFER, false, 0 };
        return { 1u << k, true, 0 };
    }

    Place low_word(const uint32_t id, const uint32_t depth = 0) const {
        if (depth > 64 || op_of(id) == spv::OpNop)
            return {};
        const uint32_t *w = words_of(id);
        uint32_t value = 0;
        switch (op_of(id)) {
        case spv::OpBitwiseAnd:
            if (constant(w[4], value) && value == ~3u)
                return low_word(w[3], depth + 1);
            if (constant(w[3], value) && value == ~3u)
                return low_word(w[4], depth + 1);
            return {};
        case spv::OpBitcast:
        case spv::OpCopyObject:
            return low_word(w[3], depth + 1);
        case spv::OpLoad:
            return address_of(id, true);
        case spv::OpCompositeExtract:
            return size_at(def[id]) == 5 && w[4] == 0 ? pair(w[3], depth + 1) : Place{};
        case spv::OpIAdd:
            return sum(w[3], w[4], depth + 1);
        default:
            return {};
        }
    }

    Place sum(const uint32_t a, const uint32_t b, const uint32_t depth) const {
        uint32_t value = 0;
        Place place = low_word(a, depth);
        const bool swapped = place.buffers == 0;
        if (swapped)
            place = low_word(b, depth);
        if (place.buffers == 0)
            return place;
        if (constant(swapped ? a : b, value))
            place.offset += static_cast<int32_t>(value);
        else
            place.fixed = false;
        return place;
    }

    // The low word of a value of two
    Place pair(const uint32_t id, const uint32_t depth = 0) const {
        if (depth > 64 || op_of(id) == spv::OpNop)
            return {};
        const uint32_t *w = words_of(id);
        switch (op_of(id)) {
        case spv::OpCompositeConstruct:
            return size_at(def[id]) == 5 ? low_word(w[3], depth + 1) : Place{};
        case spv::OpCompositeInsert:
            if (size_at(def[id]) != 6)
                return {};
            return w[5] == 0 ? low_word(w[3], depth + 1) : pair(w[4], depth + 1);
        case spv::OpIAddCarry:
            return sum(w[3], w[4], depth + 1);
        case spv::OpLoad:
            return address_of(id, false);
        case spv::OpCopyObject:
            return pair(w[3], depth + 1);
        default:
            return {};
        }
    }

    uint32_t vector_at(const uint32_t index) {
        if (const auto found = loaded_first.find(index); found != loaded_first.end())
            return found->second;
        uint32_t &id = loaded_here[index];
        if (!id) {
            const uint32_t chain = bound++;
            id = bound++;
            put(body, spv::OpAccessChain, { pointer_to(vec4_type), chain, info, int_constant(static_cast<uint32_t>(constants_member)), int_constant(index) });
            put(body, spv::OpLoad, { vec4_type, id, chain });
        }
        return id;
    }

    bool scan();
    bool load(size_t pc);
    void run();
    std::vector<uint32_t> finish();
};

bool Rewriter::scan() {
    if (in.size() < 5 || in[0] != spv::MagicNumber || bound == 0 || bound > (1u << 22))
        return false;
    def.assign(bound, 0);
    stride.assign(bound, 0);
    std::unordered_map<uint32_t, uint32_t> bindings, sets;
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> member_offsets;
    for (size_t pc = 5; pc < in.size(); pc += size_at(pc)) {
        const uint32_t n = size_at(pc);
        if (n == 0 || pc + n > in.size())
            return false;
        const spv::Op op = op_at(pc);
        const uint32_t *w = &in[pc];
        bool has_result = false, has_type = false;
        spv::HasResultAndType(op, &has_result, &has_type);
        if (has_result) {
            const uint32_t at = has_type ? 2 : 1;
            if (n <= at || w[at] >= bound)
                return false;
            def[w[at]] = static_cast<uint32_t>(pc);
        }
        switch (op) {
        case spv::OpDecorate:
            if (n == 4 && w[1] < bound) {
                if (w[2] == spv::DecorationBinding)
                    bindings[w[1]] = w[3];
                else if (w[2] == spv::DecorationDescriptorSet)
                    sets[w[1]] = w[3];
                else if (w[2] == spv::DecorationArrayStride)
                    stride[w[1]] = w[3];
            }
            break;
        case spv::OpMemberDecorate:
            if (n == 5 && w[3] == spv::DecorationOffset)
                member_offsets[{ w[1], w[4] }] = w[2];
            break;
        case spv::OpTypeFloat:
            if (w[2] == 32)
                float_type = w[1];
            break;
        case spv::OpTypeInt:
            if (w[2] == 32)
                int_type = w[1];
            break;
        case spv::OpTypeVector:
            if (w[2] == float_type)
                float_vectors[w[3]] = w[1];
            break;
        case spv::OpTypePointer:
            pointer_types[{ w[2], w[3] }] = w[1];
            break;
        case spv::OpConstant:
            if (n == 4 && w[1] == int_type)
                int_constants[w[3]] = w[2];
            break;
        case spv::OpVariable:
            if (w[3] == spv::StorageClassUniform && !body_begin && bindings.contains(w[2]) && bindings[w[2]] == block.binding && sets[w[2]] == 0)
                info = w[2];
            break;
        case spv::OpFunction:
            if (!body_begin)
                body_begin = static_cast<uint32_t>(pc);
            break;
        default:
            break;
        }
    }
    // constants of another integer type than the one kept
    std::erase_if(int_constants, [&](const auto &entry) { return words_of(entry.second)[1] != int_type; });
    if (!body_begin || !info || !float_type || !int_type || !float_vectors.contains(4))
        return false;
    vec4_type = float_vectors[4];
    const uint32_t pointer = words_of(info)[1];
    if (op_of(pointer) != spv::OpTypePointer || op_of(words_of(pointer)[3]) != spv::OpTypeStruct)
        return false;
    const uint32_t type = words_of(pointer)[3];
    const auto addresses = member_offsets.find({ type, block.addresses_offset });
    const auto vectors = member_offsets.find({ type, block.constants_offset });
    if (addresses == member_offsets.end() || vectors == member_offsets.end() || addresses->second == vectors->second)
        return false;
    const uint32_t member_type = words_of(type)[2 + vectors->second];
    if (op_of(member_type) != spv::OpTypeArray || words_of(member_type)[2] != vec4_type)
        return false;
    addresses_member = addresses->second;
    constants_member = vectors->second;
    return true;
}

// Whether the load was replaced
bool Rewriter::load(const size_t pc) {
    const uint32_t *w = &in[pc];
    const uint32_t chain = w[3];
    if (op_of(chain) != spv::OpAccessChain && op_of(chain) != spv::OpInBoundsAccessChain) {
        // a pointer of another kind to memory does not exist in our modules
        const uint32_t type = op_of(chain) == spv::OpNop ? 0 : words_of(chain)[1];
        if (op_of(type) == spv::OpTypePointer && words_of(type)[2] == spv::StorageClassPhysicalStorageBuffer)
            still_read |= COMPUTED_BUFFER;
        return false;
    }
    const uint32_t *c = words_of(chain);
    const uint32_t cn = size_at(def[chain]);
    if (words_of(c[1])[2] != spv::StorageClassPhysicalStorageBuffer)
        return false;
    // (array of vectors or words at an address)[0][index][lane]
    Place place;
    if (op_of(c[3]) == spv::OpBitcast)
        place = pair(words_of(c[3])[3]);
    if (place.buffers == VERTEX_STREAM)
        return false;
    const uint32_t memory = place.buffers ? place.buffers : COMPUTED_BUFFER;
    uint32_t zero = 0, index = 0, lane = 0;
    const uint32_t structure = op_of(c[3]) == spv::OpNop ? 0 : words_of(words_of(c[3])[1])[3];
    const uint32_t array = op_of(structure) == spv::OpTypeStruct ? words_of(structure)[2] : 0;
    if (!place.fixed || !array || stride[array] == 0 || cn < 6 || cn > 7 || !constant(c[4], zero) || zero != 0 || !constant(c[5], index)
        || (cn == 7 && !constant(c[6], lane))) {
        still_read |= memory;
        return false;
    }
    const uint32_t type = w[1];
    const bool is_vector = op_of(type) == spv::OpTypeVector;
    const uint32_t lanes = is_vector ? words_of(type)[3] : 1;
    const uint32_t lane_type = is_vector ? words_of(type)[2] : type;
    const bool is_float = lane_type == float_type;
    const int64_t from = place.offset + static_cast<int64_t>(index) * stride[array] + lane * 4;
    const DrawConstants::Part &part = constants.parts[std::countr_zero(place.buffers)];
    if ((!is_float && (op_of(lane_type) != spv::OpTypeInt || words_of(lane_type)[2] != 32)) || lanes > 4 || (from & 3)
        || from < part.from || from + lanes * 4 > static_cast<int64_t>(part.from) + part.size) {
        still_read |= memory;
        return false;
    }

    const uint32_t word = (part.offset + static_cast<uint32_t>(from) - part.from) / 4;
    const uint32_t first = vector_at(word / 4);
    const uint32_t second = word % 4 + lanes > 4 ? vector_at(word / 4 + 1) : first;
    const uint32_t made = is_float ? w[2] : bound++;
    if (lanes == 1)
        put(body, spv::OpCompositeExtract, { float_type, made, first, word % 4 });
    else if (lanes == 4 && word % 4 == 0)
        put(body, spv::OpCopyObject, { vec4_type, made, first });
    else {
        const uint32_t result = float_vector(lanes);
        body.push_back(static_cast<uint32_t>(spv::OpVectorShuffle) | (5 + lanes) << 16);
        body.insert(body.end(), { result, made, first, second });
        for (uint32_t i = 0; i < lanes; i++)
            body.push_back(word % 4 + i);
    }
    if (!is_float)
        put(body, spv::OpBitcast, { type, w[2], made });
    return true;
}

void Rewriter::run() {
    uint32_t labels = 0;
    for (size_t pc = body_begin; pc < in.size(); pc += size_at(pc)) {
        const spv::Op op = op_at(pc);
        if (op == spv::OpFunction) {
            labels = 0;
            loaded_first.clear();
            loaded_here.clear();
        } else if (op == spv::OpLabel) {
            // the first block comes before every other one
            if (++labels == 2)
                loaded_first = loaded_here;
            loaded_here.clear();
        } else if (op == spv::OpLoad && load(pc)) {
            continue;
        }
        body.insert(body.end(), in.begin() + pc, in.begin() + pc + size_at(pc));
    }
}

// Drops what computed the addresses, and puts the module together
std::vector<uint32_t> Rewriter::finish() {
    std::vector<uint32_t> uses(bound, 0);
    std::vector<uint32_t> starts;
    const auto count = [&](const uint32_t *w, const uint32_t n, const uint32_t by) {
        for (uint32_t i = 1; i < n; i++)
            if (w[i] < bound)
                uses[w[i]] += by;
    };
    for (size_t pc = 0; pc < body.size(); pc += body[pc] >> 16) {
        starts.push_back(static_cast<uint32_t>(pc));
        count(&body[pc], body[pc] >> 16, 1);
    }
    std::vector<uint8_t> gone(bound, 0), skip(starts.size(), 0);
    for (size_t i = starts.size(); i-- > 0;) {
        const uint32_t *w = &body[starts[i]];
        const uint32_t n = w[0] >> 16;
        switch (static_cast<spv::Op>(w[0] & 0xFFFFu)) {
        case spv::OpAccessChain:
        case spv::OpCompositeExtract:
        case spv::OpCompositeConstruct:
        case spv::OpCompositeInsert:
        case spv::OpBitcast:
        case spv::OpBitwiseAnd:
        case spv::OpIAdd:
        case spv::OpIAddCarry:
        case spv::OpCopyObject:
            break;
        case spv::OpLoad:
            // of the block
            if (n == 4)
                break;
            continue;
        default:
            continue;
        }
        if (uses[w[2]] != 1) // its own result
            continue;
        skip[i] = 1;
        gone[w[2]] = 1;
        count(w, n, ~0u);
    }

    std::vector<uint32_t> out;
    out.reserve(in.size() + declarations.size() + 64);
    out.insert(out.end(), in.begin(), in.begin() + 5);
    for (size_t pc = 5; pc < body_begin; pc += size_at(pc)) {
        const spv::Op op = op_at(pc);
        if ((op == spv::OpName || op == spv::OpDecorate) && in[pc + 1] < bound && gone[in[pc + 1]])
            continue;
        out.insert(out.end(), in.begin() + pc, in.begin() + pc + size_at(pc));
    }
    out.insert(out.end(), declarations.begin(), declarations.end());
    for (size_t i = 0; i < starts.size(); i++)
        if (!skip[i])
            out.insert(out.end(), body.begin() + starts[i], body.begin() + starts[i] + (body[starts[i]] >> 16));
    out[3] = bound;
    return out;
}

} // namespace

bool make_draw_constants(std::vector<uint32_t> &words, const DrawConstants &constants, const DrawConstantsBlock &block, uint32_t *still_read) {
    if (still_read)
        *still_read = ~0u;
    if (constants.size == 0)
        return false;
    Rewriter rewriter(words, constants, block);
    if (!rewriter.scan())
        return false;
    rewriter.run();
    words = rewriter.finish();
    if (still_read)
        *still_read = rewriter.still_read;
    return true;
}

} // namespace shader
