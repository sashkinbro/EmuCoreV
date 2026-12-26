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

// See fetch_blend.h.

#define SPV_ENABLE_UTILITY_CODE
#include <SPIRV/GLSL.std.450.h>
#include <SPIRV/spirv.hpp>

#include <shader/fetch_blend.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <initializer_list>
#include <span>

namespace shader {

namespace {

// Which words of an instruction with a result are ids that can depend on the colour
struct Shape {
    bool known = false;
    uint32_t first = 3;
    uint32_t end = ~0u;
};

Shape shape_of(const spv::Op op) {
    switch (op) {
    case spv::OpCompositeExtract:
        return { true, 3, 4 };
    case spv::OpCompositeInsert:
    case spv::OpVectorShuffle:
        return { true, 3, 5 };
    case spv::OpExtInst:
        return { true, 5 };
    case spv::OpPhi: // the labels among them never depend on anything
    case spv::OpCopyObject:
    case spv::OpCompositeConstruct:
    case spv::OpVectorExtractDynamic:
    case spv::OpVectorInsertDynamic:
    case spv::OpTranspose:
    case spv::OpSelect:
    case spv::OpBitcast:
    case spv::OpQuantizeToF16:
    case spv::OpAny:
    case spv::OpAll:
    case spv::OpIsNan:
    case spv::OpIsInf:
        return { true };
    default:
        break;
    }
    const bool plain = (op >= spv::OpConvertFToU && op <= spv::OpFConvert) || (op >= spv::OpSNegate && op <= spv::OpSMulExtended)
        || (op >= spv::OpLogicalEqual && op <= spv::OpFUnordGreaterThanEqual) || (op >= spv::OpShiftRightLogical && op <= spv::OpBitCount);
    return { plain };
}

struct Maker {
    const std::vector<uint32_t> &in;
    std::vector<uint32_t> out;
    uint32_t bound;

    uint32_t fetch_var = 0, colour_var = 0, colour_twin = 0;
    uint32_t colour_type = 0; // of the variable (a pointer)
    std::vector<uint32_t> type_of; // the type of every result
    std::vector<uint32_t> def; // where a declaration is
    std::vector<uint32_t> root; // of a pointer: the variable it points into
    std::vector<uint32_t> twin; // the copy for a colour of 1 (a value, a variable or a pointer into one)
    std::vector<uint32_t> nulls; // per type
    std::vector<uint32_t> declarations;
    uint32_t declarations_end = 0;

    explicit Maker(const std::vector<uint32_t> &words)
        : in(words)
        , bound(words.size() > 5 ? words[3] : 0) {}

    spv::Op op_at(const size_t pc) const { return static_cast<spv::Op>(in[pc] & 0xFFFFu); }
    uint32_t size_at(const size_t pc) const { return in[pc] >> 16; }

    static void put(std::vector<uint32_t> &to, const spv::Op op, std::initializer_list<uint32_t> words) {
        to.push_back(static_cast<uint32_t>(op) | static_cast<uint32_t>(words.size() + 1) << 16);
        to.insert(to.end(), words);
    }

    void copy(const size_t pc) {
        out.insert(out.end(), in.begin() + pc, in.begin() + pc + size_at(pc));
    }

    uint32_t null_of(const uint32_t type) {
        if (!nulls[type]) {
            nulls[type] = bound++;
            put(declarations, spv::OpConstantNull, { type, nulls[type] });
        }
        return nulls[type];
    }

    uint32_t doubled(const uint32_t id) const { return twin[id] ? twin[id] : id; }

    bool scan();
    bool spread();
    void write();

    // the watched variant (make_fetch_blend)
    struct Watch {
        bool wanted = false;
        uint32_t entry = 0, mask = 0, address = 0; // the entry point, the two members of the block
        uint32_t flag_pointer = 0, one = 0;
        uint32_t f32 = 0, u32 = 0, boolean = 0, vec = 0, uvec = 0, bvec = 0, glsl = 0;
        uint32_t zero4 = 0, one4 = 0, step4 = 0, over4 = 0, lane_bits4 = 0, uzero4 = 0;
        bool early_tests = true;
        bool addresses = false; // the module knows them already
    } watch;
    std::vector<uint32_t> watch_decorations;

    bool plan_watch();
    void report(uint32_t type, uint32_t colour, uint32_t factor);
    uint32_t declared(spv::Op op, std::initializer_list<uint32_t> operands);
    uint32_t constant(uint32_t type, uint32_t bits);
    uint32_t constant4(uint32_t type, uint32_t bits);
};

// The declarations, and the results of the only function
bool Maker::scan() {
    if (in.size() < 5 || in[0] != spv::MagicNumber || bound == 0 || bound > (1u << 22))
        return false;
    type_of.assign(bound, 0);
    def.assign(bound, 0);
    root.assign(bound, 0);
    twin.assign(bound, 0);
    nulls.assign(bound, 0);
    std::vector<uint8_t> at_location_0(bound, 0);
    uint32_t functions = 0;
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
            if (n <= at || w[at] >= bound || (has_type && w[1] >= bound))
                return false;
            type_of[w[at]] = has_type ? w[1] : 0;
            def[w[at]] = static_cast<uint32_t>(pc);
        }
        if (op == spv::OpDecorate && n == 4 && w[1] < bound) {
            if (w[2] == spv::DecorationLocation && w[3] == 0)
                at_location_0[w[1]] = 1;
            if (w[2] == spv::DecorationIndex)
                return false;
        } else if (op == spv::OpFunction) {
            if (++functions > 1)
                return false;
            declarations_end = static_cast<uint32_t>(pc);
        } else if (op == spv::OpVariable) {
            root[w[2]] = w[2];
            const uint32_t *pointer = &in[def[w[1]]];
            if (w[3] == spv::StorageClassOutput && at_location_0[w[2]]) {
                colour_var = w[2];
                colour_type = w[1];
            }
            if (w[3] == spv::StorageClassUniformConstant && op_at(def[w[1]]) == spv::OpTypePointer) {
                const uint32_t *image = &in[def[pointer[3]]];
                if ((image[0] & 0xFFFFu) == spv::OpTypeImage && image[3] == spv::DimSubpassData) {
                    if (fetch_var || (in[def[image[2]]] & 0xFFFFu) != spv::OpTypeFloat)
                        return false;
                    fetch_var = w[2];
                }
            }
        } else if (op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain) {
            root[w[2]] = root[w[3]];
        }
    }
    return functions == 1 && fetch_var && colour_var;
}

// Finds everything that depends on the colour and names its twin
bool Maker::spread() {
    std::vector<uint8_t> handle(bound, 0); // the loaded input attachment
    const uint32_t bound_in = bound;
    colour_twin = twin[colour_var] = bound++;
    for (bool changed = true; changed;) {
        changed = false;
        const auto mark = [&](const uint32_t id) {
            if (!twin[id]) {
                twin[id] = bound++;
                changed = true;
            }
        };
        for (size_t pc = declarations_end; pc < in.size(); pc += size_at(pc)) {
            const spv::Op op = op_at(pc);
            const uint32_t n = size_at(pc);
            const uint32_t *w = &in[pc];
            const auto is_doubled = [&](const uint32_t id) { return id < bound_in && twin[id] != 0; };
            switch (op) {
            case spv::OpLoad:
                if (w[3] == fetch_var) {
                    handle[w[2]] = 1;
                    continue;
                }
                if (root[w[3]] == colour_var)
                    return false; // the output read back
                if (is_doubled(w[3]) || (root[w[3]] && is_doubled(root[w[3]])))
                    mark(w[2]);
                continue;
            case spv::OpImageRead:
                if (handle[w[3]]) {
                    if (n > 5) // a sample or another operand
                        return false;
                    mark(w[2]);
                    continue;
                }
                break;
            case spv::OpAccessChain:
            case spv::OpInBoundsAccessChain:
                for (uint32_t i = 4; i < n; i++)
                    if (is_doubled(w[i]))
                        return false;
                if (is_doubled(w[3]))
                    mark(w[2]);
                continue;
            case spv::OpStore: {
                const uint32_t variable = root[w[1]];
                if (variable == colour_var) {
                    // f is a difference: floats only
                    const uint32_t type = type_of[w[2]];
                    const uint32_t *t = &in[def[type]];
                    if ((t[0] & 0xFFFFu) == spv::OpTypeVector)
                        t = &in[def[t[2]]];
                    if ((t[0] & 0xFFFFu) != spv::OpTypeFloat)
                        return false;
                    continue;
                }
                if (!is_doubled(w[2]))
                    continue;
                if (!variable || op_at(def[variable]) != spv::OpVariable)
                    return false;
                const uint32_t storage = in[def[variable] + 3];
                if (storage != spv::StorageClassFunction && storage != spv::StorageClassPrivate)
                    return false; // depth, a buffer
                mark(variable);
                continue;
            }
            case spv::OpVariable:
                continue;
            default:
                break;
            }
            // Any word that looks like a doubled id counts as one where the layout of the instruction is not known
            const Shape shape = shape_of(op);
            bool depends = false;
            for (uint32_t i = shape.known ? shape.first : 1; i < std::min(n, shape.end); i++) {
                depends = depends || is_doubled(w[i]);
                if (w[i] < bound_in && handle[w[i]])
                    return false;
            }
            if (!depends)
                continue;
            if (!shape.known)
                return false; // a branch on the colour, a texture read with it, ...
            mark(w[2]);
        }
    }
    return true;
}

// A type or constant with these operands: the module's own, or a new one
uint32_t Maker::declared(const spv::Op op, const std::initializer_list<uint32_t> operands) {
    const bool typed = op == spv::OpConstant || op == spv::OpConstantComposite; // the result is the second word
    const auto search = [&](const std::vector<uint32_t> &words, size_t pc, const size_t end) -> uint32_t {
        for (; pc < end; pc += words[pc] >> 16) {
            const uint32_t *w = &words[pc];
            if ((w[0] & 0xFFFFu) != op || (w[0] >> 16) != operands.size() + 2)
                continue;
            const uint32_t *operand = operands.begin();
            if (typed ? (w[1] == operand[0] && std::equal(operand + 1, operands.end(), w + 3)) : std::equal(operand, operands.end(), w + 2))
                return typed ? w[2] : w[1];
        }
        return 0;
    };
    uint32_t id = search(in, 5, declarations_end);
    if (!id)
        id = search(declarations, 0, declarations.size());
    if (id)
        return id;
    id = bound++;
    declarations.push_back(static_cast<uint32_t>(op) | static_cast<uint32_t>(operands.size() + 2) << 16);
    const uint32_t *operand = operands.begin();
    if (typed)
        declarations.push_back(*operand++);
    declarations.push_back(id);
    declarations.insert(declarations.end(), operand, operands.end());
    return id;
}

uint32_t Maker::constant(const uint32_t type, const uint32_t bits) {
    return declared(spv::OpConstant, { type, bits });
}

uint32_t Maker::constant4(const uint32_t type, const uint32_t bits) {
    const uint32_t lane = constant(in[def[type] + 2], bits);
    return declared(spv::OpConstantComposite, { type, lane, lane, lane, lane });
}

// Can the program watch its blend: it ends where it has written its colour, a vector of four 32-bit floats
bool Maker::plan_watch() {
    bool stored = false;
    uint32_t vector = 0;
    for (size_t pc = 5; pc < in.size(); pc += size_at(pc)) {
        const spv::Op op = op_at(pc);
        const uint32_t *w = &in[pc];
        if (op == spv::OpMemoryModel)
            watch.addresses = w[1] == spv::AddressingModelPhysicalStorageBuffer64;
        else if (op == spv::OpExtInstImport && !watch.glsl)
            watch.glsl = w[1];
        else if (op == spv::OpEntryPoint)
            watch.entry = w[2];
        else if (op == spv::OpExecutionMode && (w[2] == spv::ExecutionModeDepthReplacing || w[2] == spv::ExecutionModeEarlyFragmentTests))
            watch.early_tests = false; // it has to come late, or it is said already
        else if (op == spv::OpKill || op == spv::OpTerminateInvocation || op == spv::OpDemoteToHelperInvocation)
            watch.early_tests = false; // a discarded fragment must leave the depth as it is
        else if (op == spv::OpStore && root[w[1]] == colour_var) {
            if (w[1] != colour_var)
                return false; // channel by channel
            stored = true;
            vector = type_of[w[2]];
        } else if (stored && op != spv::OpStore) {
            // nothing between the colour and the end that a new block could disturb
            if (op == spv::OpReturn)
                stored = false;
            else if (op == spv::OpLabel || op == spv::OpBranch || op == spv::OpBranchConditional || op == spv::OpSwitch || op == spv::OpKill || op == spv::OpUnreachable
                || op == spv::OpLoopMerge || op == spv::OpSelectionMerge)
                return false;
        }
    }
    if (!vector || !watch.glsl || !watch.entry)
        return false;
    const uint32_t *v = &in[def[vector]];
    if ((v[0] & 0xFFFFu) != spv::OpTypeVector || v[3] != 4 || (in[def[v[2]]] & 0xFFFFu) != spv::OpTypeFloat || in[def[v[2]] + 2] != 32)
        return false;
    watch.vec = vector;
    watch.f32 = v[2];
    return true;
}

// what the blend unit gets for this fragment against what the program means, behind the store of the two sources
void Maker::report(const uint32_t type, const uint32_t colour, const uint32_t factor) {
    const auto make = [&](const spv::Op op, const uint32_t result_type, const std::initializer_list<uint32_t> operands) {
        const uint32_t id = bound++;
        out.push_back(static_cast<uint32_t>(op) | static_cast<uint32_t>(operands.size() + 3) << 16);
        out.push_back(result_type);
        out.push_back(id);
        out.insert(out.end(), operands);
        return id;
    };
    const auto clamp = [&](const uint32_t value) { return make(spv::OpExtInst, type, { watch.glsl, GLSLstd450FClamp, value, watch.zero4, watch.one4 }); };
    // over a white pixel: the largest error of a source below 0 and of a factor below 0
    const uint32_t meant = clamp(make(spv::OpFAdd, type, { colour, factor }));
    const uint32_t drawn = clamp(make(spv::OpFAdd, type, { clamp(colour), clamp(factor) }));
    const uint32_t error = make(spv::OpExtInst, type, { watch.glsl, GLSLstd450FAbs, make(spv::OpFSub, type, { meant, drawn }) });
    const uint32_t same = make(spv::OpFOrdLessThanEqual, watch.bvec, { error, watch.step4 });
    // a factor above 1 errs in between, unless the source alone is white already
    const uint32_t factor_fits = make(spv::OpLogicalOr, watch.bvec, { make(spv::OpFOrdLessThanEqual, watch.bvec, { factor, watch.over4 }), make(spv::OpFOrdGreaterThanEqual, watch.bvec, { colour, watch.one4 }) });
    const uint32_t fits = make(spv::OpLogicalAnd, watch.bvec, { same, factor_fits });
    const uint32_t mask = make(spv::OpLoad, watch.u32, { watch.mask });
    const uint32_t lanes = make(spv::OpBitwiseAnd, watch.uvec, { make(spv::OpCompositeConstruct, watch.uvec, { mask, mask, mask, mask }), watch.lane_bits4 });
    const uint32_t not_written = make(spv::OpIEqual, watch.bvec, { lanes, watch.uzero4 });
    const uint32_t good = make(spv::OpAll, watch.boolean, { make(spv::OpLogicalOr, watch.bvec, { fits, not_written }) });
    const uint32_t tell = bound++, end = bound++;
    put(out, spv::OpSelectionMerge, { end, 0 });
    put(out, spv::OpBranchConditional, { good, end, tell });
    put(out, spv::OpLabel, { tell });
    const uint32_t word = make(spv::OpBitcast, watch.flag_pointer, { make(spv::OpLoad, declared(spv::OpTypeVector, { watch.u32, 2 }), { watch.address }) });
    put(out, spv::OpStore, { word, watch.one, spv::MemoryAccessAlignedMask, 4 });
    put(out, spv::OpBranch, { end });
    put(out, spv::OpLabel, { end });
}

void Maker::write() {
    // the constants of the two colours
    uint32_t read_type = 0;
    for (size_t pc = declarations_end; pc < in.size() && !read_type; pc += size_at(pc))
        if (op_at(pc) == spv::OpImageRead && op_at(def[in[pc + 3]]) == spv::OpLoad && in[def[in[pc + 3]] + 3] == fetch_var)
            read_type = in[pc + 1];
    uint32_t one = 0;
    if (read_type) {
        const uint32_t lane_type = in[def[read_type] + 2];
        const uint32_t lane_one = bound++;
        one = bound++;
        const uint32_t lane_bits = in[def[lane_type] + 2] == 16 ? 0x3C00u : 0x3F800000u;
        put(declarations, spv::OpConstant, { lane_type, lane_one, lane_bits });
        put(declarations, spv::OpConstantComposite, { read_type, one, lane_one, lane_one, lane_one, lane_one });
    }

    uint32_t block = 0;
    if (watch.wanted) {
        // its own view of the block of the renderer: a second variable of the same binding
        watch.boolean = declared(spv::OpTypeBool, {});
        watch.u32 = declared(spv::OpTypeInt, { 32, 0 });
        watch.uvec = declared(spv::OpTypeVector, { watch.u32, 4 });
        watch.bvec = declared(spv::OpTypeVector, { watch.boolean, 4 });
        const uint32_t pair = declared(spv::OpTypeVector, { watch.u32, 2 });
        watch.flag_pointer = declared(spv::OpTypePointer, { spv::StorageClassPhysicalStorageBuffer, watch.u32 });
        watch.zero4 = constant4(watch.vec, 0);
        watch.one4 = constant4(watch.vec, 0x3F800000u);
        watch.step4 = constant4(watch.vec, 0x3B000000u); // 1 / 512
        watch.over4 = constant4(watch.vec, 0x3F804000u); // 1 + 1 / 512
        watch.one = constant(watch.u32, 1);
        watch.uzero4 = declared(spv::OpConstantComposite, { watch.uvec, constant(watch.u32, 0), constant(watch.u32, 0), constant(watch.u32, 0), constant(watch.u32, 0) });
        watch.lane_bits4 = declared(spv::OpConstantComposite, { watch.uvec, constant(watch.u32, 1), constant(watch.u32, 2), constant(watch.u32, 4), constant(watch.u32, 8) });
        const uint32_t members = bound++;
        block = bound++;
        put(declarations, spv::OpTypeStruct, { members, watch.u32, pair });
        put(declarations, spv::OpVariable, { declared(spv::OpTypePointer, { spv::StorageClassUniform, members }), block, spv::StorageClassUniform });
        put(watch_decorations, spv::OpDecorate, { members, spv::DecorationBlock });
        put(watch_decorations, spv::OpMemberDecorate, { members, 0, spv::DecorationOffset, 52 });
        put(watch_decorations, spv::OpMemberDecorate, { members, 1, spv::DecorationOffset, 56 });
        put(watch_decorations, spv::OpDecorate, { block, spv::DecorationDescriptorSet, 0 });
        put(watch_decorations, spv::OpDecorate, { block, spv::DecorationBinding, 1 });
    }

    std::vector<uint32_t> body;
    out.swap(body); // the function first: it asks for constants
    std::array<uint32_t, 3> pending{}; // the colour to report on at the end
    for (size_t pc = declarations_end; pc < in.size(); pc += size_at(pc)) {
        const spv::Op op = op_at(pc);
        const uint32_t n = size_at(pc);
        const uint32_t *w = &in[pc];
        if (op == spv::OpReturn && pending[0]) {
            report(pending[0], pending[1], pending[2]);
            pending = {};
        }
        if (op == spv::OpLoad && w[3] == fetch_var)
            continue;
        if (op == spv::OpImageRead && twin[w[2]]) {
            put(out, spv::OpCopyObject, { w[1], w[2], null_of(w[1]) });
            put(out, spv::OpCopyObject, { w[1], twin[w[2]], one });
            continue;
        }
        copy(pc);
        if (op == spv::OpStore) {
            if (root[w[1]] == colour_var) {
                const uint32_t type = type_of[w[2]];
                uint32_t factor = 0;
                if (twin[w[2]]) {
                    factor = bound++;
                    put(out, spv::OpFSub, { type, factor, twin[w[2]], w[2] });
                } else {
                    factor = null_of(type);
                }
                put(out, spv::OpStore, { twin[w[1]], factor });
                if (watch.wanted) {
                    const uint32_t mask_pointer = declared(spv::OpTypePointer, { spv::StorageClassUniform, watch.u32 });
                    const uint32_t pair_pointer = declared(spv::OpTypePointer, { spv::StorageClassUniform, declared(spv::OpTypeVector, { watch.u32, 2 }) });
                    put(out, spv::OpAccessChain, { mask_pointer, watch.mask = bound++, block, constant(watch.u32, 0) });
                    put(out, spv::OpAccessChain, { pair_pointer, watch.address = bound++, block, constant(watch.u32, 1) });
                    pending = { type, w[2], factor };
                }
            } else if (root[w[1]] && twin[root[w[1]]]) {
                put(out, spv::OpStore, { twin[w[1]], doubled(w[2]) });
            }
            continue;
        }
        bool has_result = false, has_type = false;
        spv::HasResultAndType(op, &has_result, &has_type);
        if (!has_result || !has_type || !twin[w[2]])
            continue;
        const size_t at = out.size();
        copy(pc);
        out[at + 2] = twin[w[2]];
        if (op == spv::OpVariable) {
            if (n > 4)
                out[at + 4] = doubled(w[4]);
        } else if (op == spv::OpLoad || op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain) {
            out[at + 3] = doubled(w[3]);
        } else {
            const Shape shape = shape_of(op);
            for (uint32_t i = shape.first; i < std::min(n, shape.end); i++)
                out[at + i] = doubled(w[i]);
        }
    }
    out.swap(body);

    out.reserve(in.size() + body.size() + declarations.size());
    out.insert(out.end(), in.begin(), in.begin() + 5);
    bool decorated = false;
    for (size_t pc = 5; pc < declarations_end; pc += size_at(pc)) {
        const spv::Op op = op_at(pc);
        const uint32_t n = size_at(pc);
        const uint32_t *w = &in[pc];
        // the input attachment is gone
        if (((op == spv::OpName || op == spv::OpDecorate) && w[1] == fetch_var) || (op == spv::OpVariable && w[2] == fetch_var))
            continue;
        if (op == spv::OpDecorate && w[1] < twin.size() && op_at(def[w[1]]) == spv::OpLoad && in[def[w[1]] + 3] == fetch_var && def[w[1]])
            continue;
        if (op == spv::OpName && w[1] < twin.size() && def[w[1]] && op_at(def[w[1]]) == spv::OpLoad && in[def[w[1]] + 3] == fetch_var)
            continue;
        if (watch.wanted && !watch.addresses && op == spv::OpMemoryModel) {
            put(out, spv::OpMemoryModel, { spv::AddressingModelPhysicalStorageBuffer64, w[2] });
            continue;
        }
        if (watch.wanted && !watch.addresses && op == spv::OpCapability && w[1] == spv::CapabilityShader)
            put(out, spv::OpCapability, { spv::CapabilityPhysicalStorageBufferAddresses });
        if (watch.wanted && !watch.addresses && op == spv::OpExtInstImport && w[1] == watch.glsl) {
            // extensions stand before the imports
            const char name[] = "SPV_KHR_physical_storage_buffer";
            std::array<uint32_t, sizeof(name) / 4> text{};
            static_assert(sizeof(name) % 4 == 0);
            std::memcpy(text.data(), name, sizeof(name));
            out.push_back(static_cast<uint32_t>(spv::OpExtension) | static_cast<uint32_t>(text.size() + 1) << 16);
            out.insert(out.end(), text.begin(), text.end());
        }
        if (op == spv::OpEntryPoint) {
            const size_t at = out.size();
            uint32_t names_end = 3;
            while (names_end < n && (w[names_end] >> 24) != 0)
                names_end++;
            names_end++;
            for (uint32_t i = 0; i < n; i++)
                if (i < names_end || w[i] != fetch_var)
                    out.push_back(w[i]);
            out.push_back(colour_twin);
            for (uint32_t id = 0; id < twin.size(); id++)
                if (twin[id] && id != colour_var && def[id] >= 5 && def[id] < declarations_end && op_at(def[id]) == spv::OpVariable
                    && std::find(w + names_end, w + n, id) != w + n)
                    out.push_back(twin[id]);
            out[at] = static_cast<uint32_t>(spv::OpEntryPoint) | static_cast<uint32_t>(out.size() - at) << 16;
            // the report must not cost the early depth test
            if (watch.wanted && watch.early_tests)
                put(out, spv::OpExecutionMode, { watch.entry, spv::ExecutionModeEarlyFragmentTests });
            continue;
        }
        if (!decorated && ((op >= spv::OpTypeVoid && op <= spv::OpTypeForwardPointer) || (op >= spv::OpConstantTrue && op <= spv::OpSpecConstantOp) || op == spv::OpVariable)) {
            decorated = true;
            put(out, spv::OpDecorate, { colour_var, spv::DecorationIndex, 0 });
            put(out, spv::OpDecorate, { colour_twin, spv::DecorationLocation, 0 });
            put(out, spv::OpDecorate, { colour_twin, spv::DecorationIndex, 1 });
            out.insert(out.end(), watch_decorations.begin(), watch_decorations.end());
        }
        copy(pc);
        if (op == spv::OpVariable && twin[w[2]]) {
            const size_t at = out.size();
            copy(pc);
            out[at + 2] = twin[w[2]];
        }
    }
    out.insert(out.end(), declarations.begin(), declarations.end());
    out.insert(out.end(), body.begin(), body.end());
    out[3] = bound;
}

} // namespace

bool make_fetch_blend(std::vector<uint32_t> &words, const bool watched) {
    Maker maker(words);
    if (!maker.scan() || (watched && !maker.plan_watch()) || !maker.spread())
        return false;
    maker.watch.wanted = watched;
    maker.write();
    words = std::move(maker.out);
    return true;
}

} // namespace shader
