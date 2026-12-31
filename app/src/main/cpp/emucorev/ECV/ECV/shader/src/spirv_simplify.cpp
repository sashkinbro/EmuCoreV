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

// See spirv_simplify.h. Three steps:
//  1. walk the entry point (calls are walked in place) and write down what is computed, per lane, in blocks (Rec, Node);
//  2. mark the lanes that reach an output, a store, a branch or a discard;
//  3. write the marked ones as SPIR-V again, putting lanes together into vectors where they are used together.

#include <shader/spirv_simplify.h>

#include <SPIRV/GLSL.std.450.h>
#define SPV_ENABLE_UTILITY_CODE // HasResultAndType
#include <SPIRV/spirv.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>

namespace shader {

namespace {

// The pass makes thousands of short lists for a shader and throws all of them away at the end: they come from an arena, so that taking one
// is an addition and giving it back is nothing.
class Arena {
public:
    Arena()
        : before(current) {
        current = this;
    }
    ~Arena() {
        current = before;
    }
    Arena(const Arena &) = delete;
    Arena &operator=(const Arena &) = delete;

    static void *take(const size_t bytes) {
        Arena &a = *current;
        const size_t size = (bytes + 15) & ~size_t{ 15 };
        if (size > a.left) {
            const size_t piece = std::max(size, piece_size);
            a.pieces.emplace_back(new std::byte[piece]);
            a.next = a.pieces.back().get();
            a.left = piece;
        }
        void *const taken = a.next;
        a.next += size;
        a.left -= size;
        return taken;
    }

private:
    static constexpr size_t piece_size = size_t{ 256 } << 10;
    static inline thread_local Arena *current = nullptr;
    Arena *before;
    std::byte *next = nullptr;
    size_t left = 0;
    std::vector<std::unique_ptr<std::byte[]>> pieces;
};
template <typename T>
struct ArenaAllocator {
    using value_type = T;
    ArenaAllocator() = default;
    template <typename U>
    ArenaAllocator(const ArenaAllocator<U> &) {}
    T *allocate(const size_t count) {
        static_assert(alignof(T) <= 16);
        return static_cast<T *>(Arena::take(count * sizeof(T)));
    }
    void deallocate(T *, size_t) {}
    template <typename U>
    bool operator==(const ArenaAllocator<U> &) const { return true; }
};
template <typename T>
using List = std::vector<T, ArenaAllocator<T>>;
template <typename K, typename V, typename H = std::hash<K>>
using Table = std::unordered_map<K, V, H, std::equal_to<K>, ArenaAllocator<std::pair<const K, V>>>;

constexpr float infinity = std::numeric_limits<float>::infinity();
constexpr float half_largest = 65504.0f;
constexpr float half_overflow = 65520.0f; // from here on a value rounds to infinity
constexpr uint32_t none = ~0u;

struct Refused {
    const char *why;
};
// The private array `variable` is better left in memory: the walk starts again with that known
struct KeepInMemory {
    uint32_t variable;
};

float half_to_float(const uint32_t h) {
    const uint32_t sign = (h & 0x8000u) << 16;
    const uint32_t exponent = (h >> 10) & 0x1Fu;
    const uint32_t mantissa = h & 0x3FFu;
    if (exponent == 0)
        return std::copysign(static_cast<float>(mantissa) * 0x1p-24f, std::bit_cast<float>(sign | 0x3F800000u));
    if (exponent == 31)
        return std::bit_cast<float>(sign | 0x7F800000u | (mantissa << 13));
    return std::bit_cast<float>(sign | ((exponent + 112) << 23) | (mantissa << 13));
}

// round to nearest even, like the conversion of the GPUs
uint32_t double_to_half(const double value) {
    const uint32_t sign = std::signbit(value) ? 0x8000u : 0u;
    const double magnitude = std::fabs(value);
    if (std::isnan(value))
        return sign | 0x7E00u;
    if (magnitude >= half_overflow)
        return sign | 0x7C00u;
    if (magnitude == 0.0)
        return sign;
    int exponent;
    std::frexp(magnitude, &exponent);
    const int step = std::max(exponent - 11, -24);
    const double units = std::nearbyint(std::ldexp(magnitude, -step));
    if (step == -24)
        return sign | static_cast<uint32_t>(units); // a denormal, or the first normal when it rounded up to 1024
    // units is 1024..2048
    return sign | static_cast<uint32_t>(((step + 24) << 10) + static_cast<int>(units));
}

struct Type {
    spv::Op op = spv::OpNop;
    uint32_t width = 0; // scalars: 1 (bool), 16, 32, 64
    uint32_t elem = 0; // vector, array, pointer: what it holds
    uint32_t count = 0;
    uint32_t storage = 0;
    bool is_signed = false;
    List<uint32_t> members = {};
};

enum NodeKind : uint8_t {
    N_CONST, // a: the bits
    N_COMP, // lane b of what rec a computes
    N_HALF, // the lower (b = 0) or upper 16 bits of word a
    N_PAIR, // the word made of the 16 bit lanes a (lower) and b
};

struct Node {
    NodeKind kind;
    uint8_t width;
    uint32_t a;
    uint32_t b;
    // the value as a float of its width (NaN aside)
    float low = -infinity;
    float high = infinity;
};

enum RecKind : uint8_t {
    R_GLOBAL, // a declared id (a specialization constant, ...)
    R_LANES, // the same operation on every lane
    R_PLAIN, // any other instruction, taken over as it is
    R_PHI, // one lane, the operands follow the edges into the block
};

enum ValueKind : uint8_t {
    V_NONE,
    V_LANES, // count nodes from first on
    V_OPAQUE, // the result of rec first
    V_ID, // the declared id first
    V_CELLS, // a pointer to the registers from first on
    V_PICK, // a pointer to the row of an array of registers that picks[first] works out
};

struct Value {
    ValueKind kind = V_NONE;
    uint32_t type = 0; // V_CELLS: the type pointed to
    uint32_t first = 0;
    uint32_t count = 0;
};

// What a word can be, read as a signed whole number
struct Whole {
    int64_t low = std::numeric_limits<int32_t>::min();
    int64_t high = std::numeric_limits<int32_t>::max();
};

// operand of a R_PLAIN
struct Operand {
    bool literal;
    uint32_t word;
    Value value;
};

struct Rec {
    RecKind kind;
    bool effect = false;
    bool relaxed = false;
    bool no_contraction = false;
    spv::Op op = spv::OpNop;
    uint32_t ext = 0; // OpExtInst: the instruction
    uint32_t type = 0; // scalar type of a lane (R_LANES, R_PHI), else the result type
    uint32_t lanes = 0;
    uint32_t operand_count = 0; // R_LANES: per lane; else the number in all
    uint32_t operand_first = 0; // R_LANES: in node_lists [operand][lane]; R_PLAIN: in operands; R_PHI: in phi_ops
    uint32_t operand_types[3] = { 0, 0, 0 };
    uint32_t block = 0;
    uint32_t live = 0;
    // step 3
    uint32_t id = 0;
    uint32_t emitted_lanes = 0;
};

// A row of an array of registers, read at a place the program works out
struct Pick {
    uint32_t variable;
    uint32_t cells; // the first one of the array
    uint32_t rows;
    uint32_t pointer_type; // to a row
    Value index;
};
// Part of such an array that is a copy of memory: float n of the array is float n + shift of what `load` reads from
struct Copied {
    uint32_t load; // one of the loads
    int32_t shift;
    int32_t low, high; // floats of the array
    uint32_t hits;
};

struct PhiOp {
    uint32_t block;
    uint32_t node;
};

struct Edge {
    uint32_t from_label; // of the original
    uint32_t block;
    List<uint32_t> cells;
};

struct Block {
    uint32_t label = 0;
    uint32_t dominator = none;
    uint32_t depth = 0;
    List<uint32_t> recs;
    List<uint32_t> phis;
    // the end
    spv::Op end = spv::OpNop; // OpBranch, OpBranchConditional, OpSwitch, OpReturn, OpKill, OpUnreachable, ...
    uint32_t condition = none; // node
    List<uint32_t> targets; // blocks
    List<uint32_t> literals; // OpSwitch: the value of each target after the first
    spv::Op merge = spv::OpNop;
    uint32_t merge_block = none;
    uint32_t continue_block = none;
    uint32_t merge_control = 0;
    List<uint32_t> words; // step 3
};

struct Function {
    uint32_t first = 0; // word of OpFunction
    uint32_t end = 0;
    List<uint32_t> parameters;
};

struct LaneKey {
    uint32_t op, type, a, b, c;
    bool operator==(const LaneKey &) const = default;
};
struct LaneKeyHash {
    size_t operator()(const LaneKey &k) const {
        uint64_t h = k.op * 0x9E3779B97F4A7C15ull;
        for (const uint32_t v : { k.type, k.a, k.b, k.c })
            h = (h ^ (h >> 29) ^ v) * 0xBF58476D1CE4E5B9ull;
        return static_cast<size_t>(h ^ (h >> 32));
    }
};
struct WordsHash {
    size_t operator()(const List<uint32_t> &words) const {
        uint64_t h = words.size() * 0x9E3779B97F4A7C15ull;
        for (const uint32_t v : words)
            h = (h ^ (h >> 29) ^ v) * 0xBF58476D1CE4E5B9ull;
        return static_cast<size_t>(h ^ (h >> 32));
    }
};
struct Placed {
    uint32_t id;
    uint32_t block;
};

enum Shape : uint8_t {
    S_UNKNOWN,
    S_LANES, // works on every lane alone: result lanes = operand lanes
    S_PURE, // no effect, depends on the operands only
    S_READ, // no effect, but where it stands matters (a load of memory that changes, a derivative)
    S_EFFECT,
};

class Simplifier {
public:
    Simplifier(const std::vector<uint32_t> &code, const SimplifyOptions &options, const std::vector<uint32_t> &in_memory)
        : w(code)
        , options(options)
        , in_memory(in_memory) {}

    std::vector<uint32_t> run() {
        declarations();
        find_cells();
        walk_entry();
        find_numbers();
        drop_unseen_saturation();
        drop_empty_steps();
        limit_numbers();
        mark();
        lower_reads();
        write();
        return { out.begin(), out.end() };
    }

    uint32_t written = 0;
    uint32_t arrays_in_memory = 0;

private:
    const std::vector<uint32_t> &w;
    const SimplifyOptions &options;
    const std::vector<uint32_t> &in_memory; // arrays that are not to be taken apart
    List<uint32_t> out;

    // ---- declarations
    uint32_t bound = 0;
    List<Type> types;
    List<uint8_t> flags; // by id
    enum : uint8_t { F_RELAXED = 1,
        F_NO_CONTRACTION = 2,
        F_MEMORY = 4, // a private variable that is indexed at run time and stays in memory
        F_BOUNDED = 8,
        F_LOCAL = 16,
        F_UNIT = 32 };
    List<Value> values; // by id
    List<uint32_t> set_of, binding_of, spec_id_of, location_of;
    uint32_t glsl = 0;
    uint32_t entry = 0;
    Table<uint32_t, Function> functions;
    uint32_t declarations_end = 0;
    bool writes_memory = false;
    List<uint32_t> free_ids;
    List<uint32_t> initial_cells;
    Table<uint32_t, uint32_t> initializers; // function variable -> constant

    // ---- step 1
    List<Node> nodes;
    List<uint32_t> node_lists;
    List<Rec> recs;
    List<Operand> operands;
    List<List<PhiOp>> phi_ops;
    List<Block> blocks;
    List<uint32_t> sequence; // the blocks in the order of the original: every block behind the one that dominates it
    List<uint32_t> cells; // the registers now
    Table<LaneKey, uint32_t, LaneKeyHash> interned; // nodes
    Table<LaneKey, uint32_t, LaneKeyHash> computed; // lanes of R_LANES
    Table<List<uint32_t>, uint32_t, WordsHash> plain; // R_PLAIN
    List<Pick> picks;
    Table<List<uint32_t>, uint32_t, WordsHash> constant_arrays; // nodes -> variable
    uint32_t pick_cost = 0;
    uint32_t current = 0; // block
    uint32_t type_f32 = 0, type_half = 0, type_u32 = 0, type_bool = 0; // type_half: 16 bits wide, 0 if the module has no such type

    struct LoopPhi {
        uint32_t cell;
        uint32_t rec;
    };
    struct LoopValue {
        uint32_t value_id; // original id of the value of the back edge
        uint32_t first_node; // the phi nodes, one per lane
        uint32_t lanes;
        uint32_t from_label;
    };

    const Type &type(const uint32_t id) const {
        if (id >= types.size() || types[id].op == spv::OpNop)
            throw Refused{ "type" };
        return types[id];
    }
    bool is_scalar(const uint32_t id) const {
        const spv::Op op = type(id).op;
        return op == spv::OpTypeBool || op == spv::OpTypeInt || op == spv::OpTypeFloat;
    }
    // a scalar or a vector
    bool has_lanes(const uint32_t id) const {
        const Type &t = type(id);
        return is_scalar(id) || t.op == spv::OpTypeVector;
    }
    uint32_t scalar_of(const uint32_t id) const {
        return is_scalar(id) ? id : type(id).elem;
    }
    uint32_t lanes_of(const uint32_t id) const {
        return is_scalar(id) ? 1 : type(id).count;
    }
    bool is_float(const uint32_t scalar) const {
        return type(scalar).op == spv::OpTypeFloat;
    }
    // registers a type takes, 0 if it cannot be kept in them
    uint32_t cells_of(const uint32_t id) const {
        const Type &t = type(id);
        if (is_scalar(id))
            return t.width <= 32 ? 1 : 0;
        if (t.op == spv::OpTypeVector || t.op == spv::OpTypeArray)
            return cells_of(t.elem) * t.count;
        return 0;
    }
    uint32_t cell_width(const uint32_t id) const {
        const Type &t = type(id);
        return is_scalar(id) ? t.width : cell_width(t.elem);
    }

    // ---- nodes
    uint32_t intern(const Node &n) {
        const auto [it, fresh] = interned.try_emplace(LaneKey{ static_cast<uint32_t>(n.kind) | n.width << 8, 0, n.a, n.b, 0 }, static_cast<uint32_t>(nodes.size()));
        if (fresh)
            nodes.push_back(n);
        return it->second;
    }
    uint32_t constant(const uint32_t bits, const uint32_t width) {
        Node n{ N_CONST, static_cast<uint8_t>(width), width == 16 ? bits & 0xFFFFu : bits, 0 };
        if (width >= 16) {
            const float value = width == 16 ? half_to_float(n.a) : std::bit_cast<float>(n.a);
            if (!std::isnan(value))
                n.low = n.high = value;
        }
        return intern(n);
    }
    uint32_t half_of(const uint32_t word, const uint32_t which) {
        const Node n = nodes[word];
        if (n.width != 32)
            throw Refused{ "half of" };
        if (n.kind == N_CONST)
            return constant(which ? n.a >> 16 : n.a, 16);
        if (n.kind == N_PAIR)
            return which ? n.b : n.a;
        // an infinity in a register stays one, it is no overflow
        return intern({ N_HALF, 16, word, which, -half_largest, half_largest });
    }
    uint32_t pair_of(const uint32_t low, const uint32_t high) {
        const Node l = nodes[low], h = nodes[high];
        if (l.kind == N_CONST && h.kind == N_CONST)
            return constant(l.a | h.a << 16, 32);
        if (l.kind == N_HALF && h.kind == N_HALF && l.a == h.a && l.b == 0 && h.b == 1)
            return l.a;
        return intern({ N_PAIR, 32, low, high });
    }
    bool is_constant(const uint32_t node) const { return nodes[node].kind == N_CONST; }
    bool is_constant(const uint32_t node, const uint32_t bits) const { return nodes[node].kind == N_CONST && nodes[node].a == bits; }

    // the R_LANES a node comes from, with its operands
    const Rec *source(const uint32_t node, const spv::Op op) const {
        const Node &n = nodes[node];
        if (n.kind != N_COMP)
            return nullptr;
        const Rec &r = recs[n.a];
        return r.kind == R_LANES && r.op == op ? &r : nullptr;
    }
    uint32_t operand(const Rec &r, const uint32_t which, const uint32_t lane) const { return node_lists[r.operand_first + which * r.lanes + lane]; }

    bool is_rounding_target(const uint32_t node) const {
        const Node &n = nodes[node];
        return options.rounding_target_constant != none && n.kind == N_COMP && recs[n.a].kind == R_GLOBAL && spec_id_of[recs[n.a].id] == options.rounding_target_constant;
    }
    // The value is never above (below) the limit. The ranges of the nodes are kept a little wider than the values, a limit the program
    // itself puts is exact.
    bool stays(const uint32_t node, const float limit, const bool below, const uint32_t depth = 0) const {
        const Node &n = nodes[node];
        if (below ? n.high <= limit : n.low >= limit)
            return true;
        if (n.kind != N_COMP || recs[n.a].kind != R_LANES || depth > 6)
            return false;
        const Rec &r = recs[n.a];
        const auto of = [&](const uint32_t which) { return stays(operand(r, which, n.b), limit, below, depth + 1); };
        switch (r.op) {
        case spv::OpFConvert:
            return (limit == 0.0f || limit == 1.0f) && of(0); // both are halves, so the rounding does not pass them
        case spv::OpSelect:
            return of(1) && of(2);
        case spv::OpExtInst:
            switch (r.ext) {
            case GLSLstd450FMin:
                return below ? of(0) || of(1) : of(0) && of(1);
            case GLSLstd450FMax:
                return below ? of(0) && of(1) : of(0) || of(1);
            // beside a NaN the other one comes out: a limit one of them keeps holds only where that one is a constant, or both keep it
            case GLSLstd450NMin:
            case GLSLstd450NMax: {
                const auto alone = [&](const uint32_t which) { return is_constant(operand(r, which, n.b)) && of(which); };
                return (r.ext == GLSLstd450NMin && below) || (r.ext == GLSLstd450NMax && !below) ? alone(0) || alone(1) || (of(0) && of(1)) : of(0) && of(1);
            }
            case GLSLstd450FClamp:
            case GLSLstd450NClamp:
                return below ? of(2) : of(1);
            default:
                return false;
            }
        default:
            return false;
        }
    }
    // A lane of the colour the target already holds, as it was read (a float: the raw copy is read as whole numbers)
    bool is_old_colour(const uint32_t node) const {
        const Node &n = nodes[node];
        if (n.kind != N_COMP || n.width != 32 || recs[n.a].kind != R_PLAIN || recs[n.a].op != spv::OpImageRead || recs[n.a].relaxed)
            return false;
        const Value &image = operands[recs[n.a].operand_first].value;
        if (image.kind != V_OPAQUE || recs[image.first].op != spv::OpLoad)
            return false;
        const Type &t = type(recs[image.first].type);
        return t.op == spv::OpTypeImage && t.count == spv::DimSubpassData;
    }
    // float(uint(round(v * 255))) / 255 -> v, any other value stays what it is
    uint32_t before_rounding(const uint32_t node) const {
        const uint32_t scale = std::bit_cast<uint32_t>(255.0f);
        uint32_t at = node;
        const auto step = [&](const spv::Op op) -> const Rec * {
            const Rec *r = source(at, op);
            if (r && r->operand_types[0] && type(r->operand_types[0]).width != 32)
                return nullptr;
            if (r)
                at = operand(*r, 0, nodes[at].b);
            return r;
        };
        const Rec *r = source(at, spv::OpFDiv);
        if (!r || !is_constant(operand(*r, 1, nodes[at].b), scale) || !step(spv::OpFDiv) || !step(spv::OpConvertUToF) || !step(spv::OpConvertFToU))
            return node;
        r = step(spv::OpExtInst);
        if (!r || (r->ext != GLSLstd450Round && r->ext != GLSLstd450RoundEven))
            return node;
        r = source(at, spv::OpFMul);
        for (uint32_t i = 0; r && i < 2; i++) {
            const uint32_t v = operand(*r, i, nodes[at].b);
            if (is_constant(operand(*r, 1 - i, nodes[at].b), scale) && nodes[v].width == 32 && nodes[v].low >= 0.0f && nodes[v].high < 1.001f) // ranges are kept a little wider than the values
                return v;
        }
        return node;
    }

    // An attachment of bytes limits a colour to [0, 1] as well as it rounds it
    uint32_t before_limits(const uint32_t node) const {
        const Rec *r = source(node, spv::OpExtInst);
        if (!r || (r->ext != GLSLstd450FClamp && r->ext != GLSLstd450NClamp) || nodes[node].width != 32)
            return node;
        const uint32_t lane = nodes[node].b;
        return is_constant(operand(*r, 1, lane), 0) && is_constant(operand(*r, 2, lane), std::bit_cast<uint32_t>(1.0f)) ? operand(*r, 0, lane) : node;
    }

    Value lanes_value(const uint32_t type_id, std::span<const uint32_t> list) {
        const Value v{ V_LANES, type_id, static_cast<uint32_t>(node_lists.size()), static_cast<uint32_t>(list.size()) };
        node_lists.insert(node_lists.end(), list.begin(), list.end());
        return v;
    }
    // valid until the next lanes_value: copied out where it is kept
    List<uint32_t> lanes(const Value &v) const {
        if (v.kind != V_LANES)
            throw Refused{ "lanes expected" };
        return { node_lists.begin() + v.first, node_lists.begin() + v.first + v.count };
    }
    const Value &value(const uint32_t id) const {
        if (id >= values.size() || values[id].kind == V_NONE)
            throw Refused{ "value used before it is made" };
        return values[id];
    }

    bool dominates(const uint32_t a, uint32_t b) const {
        while (blocks[b].depth > blocks[a].depth)
            b = blocks[b].dominator;
        return a == b;
    }

    uint32_t add_rec(Rec r) {
        r.block = current;
        const auto index = static_cast<uint32_t>(recs.size());
        blocks[current].recs.push_back(index);
        recs.push_back(r);
        return index;
    }

    void declarations();
    void find_cells();
    void walk_entry();
    void walk(const Function &f, Value *result);
    void instruction(spv::Op op, const uint32_t *x, uint32_t n);
    Value lane_op(spv::Op op, uint32_t ext, uint32_t result_type, std::span<const Value> args, uint8_t flag);
    uint32_t extract_bits(uint32_t &word, uint32_t &offset, uint32_t count);
    bool follow_bits(uint32_t &word, uint32_t &offset, uint32_t count) const;
    bool has_no_bits(uint32_t word, uint32_t mask) const;
    uint32_t largest(uint32_t word) const;
    Whole whole(uint32_t word, uint32_t depth = 0) const;
    bool is_plain(uint32_t node, uint32_t depth = 0) const;
    uint32_t same_step(uint32_t rounded, uint32_t lane_type) const;
    uint32_t insert_bits(uint32_t base, uint32_t bits, uint32_t offset, uint32_t count);
    uint32_t fold(spv::Op op, uint32_t ext, uint32_t type_id, const uint32_t *types_in, const uint32_t *a, uint32_t count);
    void range(spv::Op op, uint32_t ext, uint32_t type_id, const uint32_t *a, float &low, float &high) const;
    void dot_range(bool in_halves, const Value &a, const Value &b, float &low, float &high) const;
    Value plain_op(spv::Op op, uint32_t result_type, List<Operand> list, Shape shape, uint8_t flag);
    uint32_t make_phi(std::span<const PhiOp> ops, bool loop, uint32_t width);
    bool copied_from(uint32_t node, uint32_t &load, int32_t &place) const;
    bool same_array(uint32_t load_a, uint32_t load_b) const;
    Value pick_row(const Pick &p, uint32_t result_type);
    void drop_unseen_saturation();
    void drop_empty_steps();
    void find_numbers();
    void limit_numbers();
    bool looks_for_nan() const;
    void mark();
    void lower_reads();
    void write();

    List<uint8_t> is_number; // per node: never a NaN, whatever the program is given

    // ---- step 3
    Table<List<uint32_t>, uint32_t, WordsHash> declared; // new types and constants
    List<uint32_t> new_declarations;
    Table<List<uint32_t>, Placed, WordsHash> placed; // what was put together, and where
    List<uint32_t> new_decorations;
    uint32_t new_id() {
        if (!free_ids.empty()) {
            const uint32_t id = free_ids.back();
            free_ids.pop_back();
            return id;
        }
        return bound++;
    }
    static void put(List<uint32_t> &to, const spv::Op op, std::initializer_list<uint32_t> list, std::span<const uint32_t> more = {}) {
        to.push_back(static_cast<uint32_t>(list.size() + more.size() + 1) << 16 | op);
        to.insert(to.end(), list);
        to.insert(to.end(), more.begin(), more.end());
    }
    uint32_t declare(const spv::Op op, const uint32_t result_type, List<uint32_t> list);
    uint32_t vector_type(uint32_t scalar, uint32_t count);
    uint32_t constant_id(uint32_t node, uint32_t scalar);
    uint32_t emit(spv::Op op, uint32_t result_type, std::span<const uint32_t> list, bool reuse = true);
    uint32_t scalar_id(uint32_t node, uint32_t scalar);
    uint32_t vector_id(std::span<const uint32_t> list, uint32_t scalar);
    // the vector (or scalar) a lane is a part of, if there is one of the wanted type
    bool part_of(uint32_t node, uint32_t scalar, uint32_t &id, uint32_t &count, uint32_t &index);
    uint32_t value_id(const Value &v);
    void write_rec(Rec &r);
    void write_declarations(const List<uint32_t> &body);
};

// Instructions that work on every lane alone and depend on nothing else
Shape shape_of(const spv::Op op) {
    switch (op) {
    case spv::OpFAdd:
    case spv::OpFSub:
    case spv::OpFMul:
    case spv::OpFDiv:
    case spv::OpFRem:
    case spv::OpFMod:
    case spv::OpFNegate:
    case spv::OpIAdd:
    case spv::OpISub:
    case spv::OpIMul:
    case spv::OpUDiv:
    case spv::OpSDiv:
    case spv::OpUMod:
    case spv::OpSRem:
    case spv::OpSMod:
    case spv::OpSNegate:
    case spv::OpNot:
    case spv::OpBitwiseAnd:
    case spv::OpBitwiseOr:
    case spv::OpBitwiseXor:
    case spv::OpShiftLeftLogical:
    case spv::OpShiftRightLogical:
    case spv::OpShiftRightArithmetic:
    case spv::OpBitCount:
    case spv::OpBitReverse:
    case spv::OpConvertFToU:
    case spv::OpConvertFToS:
    case spv::OpConvertSToF:
    case spv::OpConvertUToF:
    case spv::OpFConvert:
    case spv::OpSConvert:
    case spv::OpUConvert:
    case spv::OpIsNan:
    case spv::OpIsInf:
    case spv::OpLogicalAnd:
    case spv::OpLogicalOr:
    case spv::OpLogicalNot:
    case spv::OpLogicalEqual:
    case spv::OpLogicalNotEqual:
    case spv::OpIEqual:
    case spv::OpINotEqual:
    case spv::OpUGreaterThan:
    case spv::OpUGreaterThanEqual:
    case spv::OpULessThan:
    case spv::OpULessThanEqual:
    case spv::OpSGreaterThan:
    case spv::OpSGreaterThanEqual:
    case spv::OpSLessThan:
    case spv::OpSLessThanEqual:
    case spv::OpFOrdEqual:
    case spv::OpFUnordEqual:
    case spv::OpFOrdNotEqual:
    case spv::OpFUnordNotEqual:
    case spv::OpFOrdLessThan:
    case spv::OpFUnordLessThan:
    case spv::OpFOrdGreaterThan:
    case spv::OpFUnordGreaterThan:
    case spv::OpFOrdLessThanEqual:
    case spv::OpFUnordLessThanEqual:
    case spv::OpFOrdGreaterThanEqual:
    case spv::OpFUnordGreaterThanEqual:
        return S_LANES;

    // the operands are ids only
    case spv::OpDot:
    case spv::OpAny:
    case spv::OpAll:
    case spv::OpOuterProduct:
    case spv::OpIAddCarry:
    case spv::OpISubBorrow:
    case spv::OpUMulExtended:
    case spv::OpSMulExtended:
    case spv::OpBitFieldInsert:
    case spv::OpBitFieldSExtract:
    case spv::OpBitFieldUExtract:
    case spv::OpConvertUToPtr:
    case spv::OpConvertPtrToU:
    case spv::OpImage:
    case spv::OpImageQuerySize:
    case spv::OpImageQuerySizeLod:
    case spv::OpImageQueryLevels:
    case spv::OpImageQuerySamples:
        return S_PURE;

    case spv::OpSampledImage: // must stand in the block that uses it
    case spv::OpDPdx:
    case spv::OpDPdy:
    case spv::OpFwidth:
    case spv::OpDPdxFine:
    case spv::OpDPdyFine:
    case spv::OpFwidthFine:
    case spv::OpDPdxCoarse:
    case spv::OpDPdyCoarse:
    case spv::OpFwidthCoarse:
    case spv::OpImageQueryLod:
    case spv::OpIsHelperInvocationEXT:
        return S_READ;

    case spv::OpBeginInvocationInterlockEXT:
    case spv::OpEndInvocationInterlockEXT:
    case spv::OpDemoteToHelperInvocationEXT:
        return S_EFFECT;

    default:
        return S_UNKNOWN;
    }
}

// GLSL.std.450: does it work on every lane alone?
bool is_lane_ext(const uint32_t ext) {
    switch (ext) {
    case GLSLstd450Round:
    case GLSLstd450RoundEven:
    case GLSLstd450Trunc:
    case GLSLstd450FAbs:
    case GLSLstd450SAbs:
    case GLSLstd450FSign:
    case GLSLstd450SSign:
    case GLSLstd450Floor:
    case GLSLstd450Ceil:
    case GLSLstd450Fract:
    case GLSLstd450Radians:
    case GLSLstd450Degrees:
    case GLSLstd450Sin:
    case GLSLstd450Cos:
    case GLSLstd450Tan:
    case GLSLstd450Asin:
    case GLSLstd450Acos:
    case GLSLstd450Atan:
    case GLSLstd450Atan2:
    case GLSLstd450Pow:
    case GLSLstd450Exp:
    case GLSLstd450Log:
    case GLSLstd450Exp2:
    case GLSLstd450Log2:
    case GLSLstd450Sqrt:
    case GLSLstd450InverseSqrt:
    case GLSLstd450FMin:
    case GLSLstd450UMin:
    case GLSLstd450SMin:
    case GLSLstd450FMax:
    case GLSLstd450UMax:
    case GLSLstd450SMax:
    case GLSLstd450FClamp:
    case GLSLstd450UClamp:
    case GLSLstd450SClamp:
    case GLSLstd450FMix:
    case GLSLstd450Step:
    case GLSLstd450SmoothStep:
    case GLSLstd450Fma:
    case GLSLstd450NMin:
    case GLSLstd450NMax:
    case GLSLstd450NClamp:
        return true;
    default:
        return false;
    }
}

void Simplifier::declarations() {
    if (w.size() < 5 || w[0] != spv::MagicNumber)
        throw Refused{ "not a module" };
    bound = w[3];
    if (bound == 0 || bound > (1u << 20))
        throw Refused{ "bound" };
    types.resize(bound);
    flags.assign(bound, 0);
    values.resize(bound);
    set_of.assign(bound, none);
    binding_of.assign(bound, none);
    spec_id_of.assign(bound, none);
    location_of.assign(bound, none);

    const auto check = [&](const uint32_t id) {
        if (id >= bound)
            throw Refused{ "id" };
        return id;
    };

    Function *f = nullptr;
    for (uint32_t pc = 5; pc < w.size();) {
        const uint32_t *x = &w[pc];
        const uint32_t n = x[0] >> 16;
        const auto op = static_cast<spv::Op>(x[0] & 0xFFFFu);
        if (n == 0 || pc + n > w.size())
            throw Refused{ "length" };
        if (f || op == spv::OpFunction) {
            // the body is walked later: here only where the functions are and what they write
            if (op == spv::OpFunction) {
                if (declarations_end == 0)
                    declarations_end = pc;
                f = &functions[check(x[2])];
                f->first = pc;
            } else if (op == spv::OpFunctionParameter) {
                f->parameters.push_back(check(x[2]));
            } else if (op == spv::OpFunctionEnd) {
                f->end = pc;
                f = nullptr;
            }
            bool has_result = false, has_type = false;
            spv::HasResultAndType(op, &has_result, &has_type);
            if (has_result) {
                const uint32_t id = check(x[has_type ? 2 : 1]);
                flags[id] |= F_LOCAL;
                free_ids.push_back(id);
            }
            pc += n;
            continue;
        }
        switch (op) {
        case spv::OpExtInstImport:
            if (std::strcmp(reinterpret_cast<const char *>(&x[2]), "GLSL.std.450") == 0)
                glsl = x[1];
            break;
        case spv::OpEntryPoint:
            if (entry)
                throw Refused{ "two entry points" };
            entry = x[2];
            break;
        case spv::OpDecorate:
            check(x[1]);
            if (x[2] == spv::DecorationRelaxedPrecision)
                flags[x[1]] |= F_RELAXED;
            else if (x[2] == spv::DecorationNoContraction)
                flags[x[1]] |= F_NO_CONTRACTION;
            else if (x[2] == spv::DecorationDescriptorSet)
                set_of[x[1]] = x[3];
            else if (x[2] == spv::DecorationBinding)
                binding_of[x[1]] = x[3];
            else if (x[2] == spv::DecorationLocation)
                location_of[x[1]] = x[3];
            else if (x[2] == spv::DecorationSpecId)
                spec_id_of[x[1]] = x[3];
            break;
        case spv::OpGroupDecorate:
        case spv::OpDecorationGroup:
            throw Refused{ "decoration group" };
        case spv::OpTypeVoid:
        case spv::OpTypeSampler:
        case spv::OpTypeSampledImage:
        case spv::OpTypeFunction:
            types[check(x[1])].op = op;
            break;
        case spv::OpTypeImage:
            types[check(x[1])] = { .op = op, .count = x[3] }; // the dimension
            break;
        case spv::OpTypeBool:
            types[check(x[1])] = { .op = op, .width = 1 };
            type_bool = x[1];
            break;
        case spv::OpTypeInt:
            types[check(x[1])] = { .op = op, .width = x[2], .is_signed = x[3] != 0 };
            if (x[2] == 32 && x[3] == 0)
                type_u32 = x[1];
            if (x[2] == 16 && type_half == 0)
                type_half = x[1];
            break;
        case spv::OpTypeFloat:
            types[check(x[1])] = { .op = op, .width = x[2] };
            if (x[2] == 32)
                type_f32 = x[1];
            else if (x[2] == 16)
                type_half = x[1];
            break;
        case spv::OpTypeVector:
        case spv::OpTypeMatrix:
            types[check(x[1])] = { .op = op, .elem = x[2], .count = x[3] };
            break;
        case spv::OpTypeArray: {
            const Value &length = value(x[3]);
            if (length.kind != V_LANES || !is_constant(node_lists[length.first]))
                throw Refused{ "array length" };
            types[check(x[1])] = { .op = op, .elem = x[2], .count = nodes[node_lists[length.first]].a };
            break;
        }
        case spv::OpTypeRuntimeArray:
            types[check(x[1])] = { .op = op, .elem = x[2] };
            break;
        case spv::OpTypeStruct:
            types[check(x[1])].op = op;
            types[x[1]].members.assign(x + 2, x + n);
            break;
        case spv::OpTypePointer:
            types[check(x[1])] = { .op = op, .elem = x[3], .storage = x[2] };
            break;
        case spv::OpTypeForwardPointer:
            break;
        case spv::OpConstantTrue:
        case spv::OpConstantFalse: {
            const uint32_t node = constant(op == spv::OpConstantTrue, 1);
            values[check(x[2])] = lanes_value(x[1], { &node, 1 });
            break;
        }
        case spv::OpConstant:
            check(x[2]);
            if (type(x[1]).width <= 32) {
                const uint32_t node = constant(x[3], type(x[1]).width);
                values[x[2]] = lanes_value(x[1], { &node, 1 });
                break;
            }
            [[fallthrough]];
        case spv::OpSpecConstantTrue:
        case spv::OpSpecConstantFalse:
        case spv::OpSpecConstant:
        case spv::OpSpecConstantComposite:
        case spv::OpSpecConstantOp: {
            check(x[2]);
            if (!has_lanes(x[1])) {
                values[x[2]] = { V_ID, x[1], x[2], 0 };
                break;
            }
            if ((op == spv::OpSpecConstantTrue || op == spv::OpSpecConstantFalse) && spec_id_of[x[2]] < 32 && (options.false_constants >> spec_id_of[x[2]] & 1)) {
                const uint32_t node = constant(0, 1);
                values[x[2]] = lanes_value(x[1], { &node, 1 });
                break;
            }
            const auto index = static_cast<uint32_t>(recs.size());
            recs.push_back({ .kind = R_GLOBAL, .type = scalar_of(x[1]), .lanes = lanes_of(x[1]), .id = x[2], .emitted_lanes = (1u << lanes_of(x[1])) - 1 });
            List<uint32_t> list;
            for (uint32_t i = 0; i < lanes_of(x[1]); i++)
                list.push_back(intern({ N_COMP, static_cast<uint8_t>(type(scalar_of(x[1])).width), index, i }));
            values[x[2]] = lanes_value(x[1], list);
            break;
        }
        case spv::OpConstantComposite: {
            check(x[2]);
            const Type &t = type(x[1]);
            if (t.op != spv::OpTypeVector && t.op != spv::OpTypeArray) {
                values[x[2]] = { V_ID, x[1], x[2], 0 };
                break;
            }
            List<uint32_t> list;
            bool simple = true;
            for (uint32_t i = 3; i < n; i++) {
                const Value &v = value(x[i]);
                simple = simple && v.kind == V_LANES;
                if (simple)
                    list.insert(list.end(), node_lists.begin() + v.first, node_lists.begin() + v.first + v.count);
            }
            values[x[2]] = simple ? lanes_value(x[1], list) : Value{ V_ID, x[1], x[2], 0 };
            break;
        }
        case spv::OpConstantNull: {
            check(x[2]);
            const Type &t = type(x[1]);
            const uint32_t count = is_scalar(x[1]) || t.op == spv::OpTypeVector || t.op == spv::OpTypeArray ? cells_of(x[1]) : 0;
            if (count == 0) {
                values[x[2]] = { V_ID, x[1], x[2], 0 };
                break;
            }
            values[x[2]] = lanes_value(x[1], List<uint32_t>(count, constant(0, cell_width(x[1]))));
            break;
        }
        case spv::OpUndef:
            check(x[2]);
            values[x[2]] = has_lanes(x[1]) && cells_of(x[1]) ? lanes_value(x[1], List<uint32_t>(lanes_of(x[1]), constant(0, cell_width(x[1])))) : Value{ V_ID, x[1], x[2], 0 };
            break;
        case spv::OpVariable:
            values[check(x[2])] = { V_ID, x[1], x[2], 0 };
            if (set_of[x[2]] == options.bounded_set && binding_of[x[2]] < 32 && (options.bounded_bindings >> binding_of[x[2]] & 1))
                flags[x[2]] |= F_BOUNDED | (options.unit_bindings >> binding_of[x[2]] & 1 ? F_UNIT : 0);
            if (x[3] == spv::StorageClassInput && location_of[x[2]] < 32 && (options.unit_inputs >> location_of[x[2]] & 1))
                flags[x[2]] |= F_BOUNDED;
            break;
        default:
            break;
        }
        pc += n;
    }
    if (f || declarations_end == 0 || !functions.contains(entry))
        throw Refused{ "functions" };
    std::erase(free_ids, entry);
    std::reverse(free_ids.begin(), free_ids.end());
    if (!type_bool)
        type_bool = declare(spv::OpTypeBool, 0, {});
}

// Private and function variables become registers of the walk; the ones that are indexed at run time stay in memory
void Simplifier::find_cells() {
    List<uint8_t> candidate(bound, 0); // 1: every index is known, 2: read at computed places, 3: stays in memory
    List<uint32_t> computed_place(bound, 0); // a pointer into an array at a computed place -> the array
    const auto into_memory = [&](const uint32_t pointer) {
        if (pointer < bound && computed_place[pointer])
            candidate[computed_place[pointer]] = 3;
    };
    List<std::pair<uint32_t, uint32_t>> variables; // id, position
    const auto look = [&](const uint32_t from, const uint32_t to) {
        for (uint32_t pc = from; pc < to; pc += w[pc] >> 16) {
            const uint32_t *x = &w[pc];
            const uint32_t n = x[0] >> 16;
            switch (static_cast<spv::Op>(x[0] & 0xFFFFu)) {
            case spv::OpVariable:
                if ((x[3] == spv::StorageClassPrivate || x[3] == spv::StorageClassFunction)) {
                    if (cells_of(type(x[1]).elem) == 0)
                        throw Refused{ "private variable of a type" };
                    candidate[x[2]] = 1;
                    variables.emplace_back(x[2], pc);
                }
                break;
            case spv::OpAccessChain:
            case spv::OpInBoundsAccessChain:
                into_memory(x[3]);
                if (candidate[x[3]]) {
                    for (uint32_t i = 4; i < n; i++) {
                        const Value &index = values[x[i]];
                        if (index.kind == V_LANES && is_constant(node_lists[index.first]))
                            continue;
                        const Type &row = type(type(x[1]).elem);
                        const bool readable = options.split_arrays && n == 5 && row.op == spv::OpTypeVector && row.count == 4 && row.elem == type_f32
                            && std::find(in_memory.begin(), in_memory.end(), x[3]) == in_memory.end();
                        candidate[x[3]] = std::max<uint8_t>(candidate[x[3]], readable ? 2 : 3);
                        computed_place[x[2]] = x[3];
                    }
                }
                break;
            case spv::OpFunctionCall:
                for (uint32_t i = 4; i < n; i++) {
                    if (candidate[x[i]])
                        throw Refused{ "a variable as an argument" };
                    into_memory(x[i]);
                }
                break;
            case spv::OpStore:
                if (candidate[x[2]])
                    throw Refused{ "a pointer is stored" };
                into_memory(x[1]);
                into_memory(x[2]);
                break;
            case spv::OpCopyMemory:
                throw Refused{ "copy memory" };
            case spv::OpImageWrite:
            case spv::OpAtomicStore:
            case spv::OpAtomicExchange:
            case spv::OpAtomicIAdd:
            case spv::OpAtomicOr:
            case spv::OpAtomicAnd:
                writes_memory = true;
                break;
            default:
                break;
            }
        }
    };
    look(5, declarations_end);
    look(declarations_end, static_cast<uint32_t>(w.size()));

    for (const auto &[id, pc] : variables) {
        if (candidate[id] == 3 || (candidate[id] == 2 && w[pc + 3] != spv::StorageClassPrivate)) {
            if (w[pc + 3] != spv::StorageClassPrivate)
                throw Refused{ "a local array indexed at run time" };
            flags[id] |= F_MEMORY;
            arrays_in_memory++;
            continue;
        }
        const uint32_t pointee = type(w[pc + 1]).elem;
        const uint32_t count = cells_of(pointee);
        values[id] = { V_CELLS, pointee, static_cast<uint32_t>(initial_cells.size()), count };
        if ((w[pc] >> 16) > 4) {
            const Value &init = value(w[pc + 4]);
            if (init.kind != V_LANES || init.count != count)
                throw Refused{ "initializer" };
            for (uint32_t i = 0; i < count; i++)
                initial_cells.push_back(node_lists[init.first + i]);
        } else {
            // never written: the value is undefined, so any will do
            initial_cells.insert(initial_cells.end(), count, constant(0, cell_width(pointee)));
        }
    }
    // stores through anything that is no register
    List<uint32_t> storage_of(bound, none);
    for (uint32_t pc = declarations_end; pc < w.size(); pc += w[pc] >> 16) {
        const uint32_t op = w[pc] & 0xFFFFu;
        if (op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain) {
            storage_of[w[pc + 2]] = type(w[pc + 1]).storage;
        } else if (op == spv::OpStore) {
            const uint32_t target = w[pc + 1];
            const uint32_t storage = values[target].kind == V_CELLS ? static_cast<uint32_t>(spv::StorageClassPrivate)
                : values[target].kind == V_ID                       ? type(values[target].type).storage
                                                                    : storage_of[target];
            if (storage != spv::StorageClassOutput && storage != spv::StorageClassPrivate && storage != spv::StorageClassFunction)
                writes_memory = true;
        }
    }
}

// The node an operation gives without computing anything, none if there is no such node
// Between which whole numbers a word lies. The numbers a game works places in memory out of are narrow: a 16 bit index times the size of a
// matrix can not leave the memory window it starts in, and the checks for that go away.
Whole Simplifier::whole(const uint32_t word, const uint32_t depth) const {
    const Whole any;
    const Node &n = nodes[word];
    if (n.width != 32 || depth > 10)
        return any;
    if (n.kind == N_CONST)
        return { static_cast<int32_t>(n.a), static_cast<int32_t>(n.a) };
    if (n.kind != N_COMP)
        return any;
    const auto within = [&](const int64_t low, const int64_t high) { return low >= any.low && high <= any.high ? Whole{ low, high } : any; };
    const Rec &r = recs[n.a];
    if (r.kind == R_PLAIN && (r.op == spv::OpBitFieldSExtract || r.op == spv::OpBitFieldUExtract)) {
        const uint32_t count = lanes(operands[r.operand_first + 2].value)[0];
        if (!is_constant(count) || nodes[count].a == 0 || nodes[count].a >= 32)
            return any;
        const int64_t values = int64_t{ 1 } << nodes[count].a;
        return r.op == spv::OpBitFieldUExtract ? Whole{ 0, values - 1 } : Whole{ -values / 2, values / 2 - 1 };
    }
    if (r.kind != R_LANES || type(r.type).width != 32 || is_float(r.type))
        return any;
    const auto of = [&](const uint32_t i) { return whole(operand(r, i, n.b), depth + 1); };
    const auto by = [&] { const uint32_t c = operand(r, 1, n.b); return is_constant(c) && nodes[c].a < 32 ? static_cast<int>(nodes[c].a) : -1; };
    switch (r.op) {
    case spv::OpConvertFToS:
    case spv::OpConvertFToU: {
        const Node &from = nodes[operand(r, 0, n.b)];
        if (!(from.low > -0x1p31f && from.high < 0x1p31f) || (r.op == spv::OpConvertFToU && from.low <= -1.0f))
            return any;
        return { static_cast<int64_t>(from.low), static_cast<int64_t>(from.high) };
    }
    case spv::OpIAdd: {
        const Whole a = of(0), b = of(1);
        return within(a.low + b.low, a.high + b.high);
    }
    case spv::OpISub: {
        const Whole a = of(0), b = of(1);
        return within(a.low - b.high, a.high - b.low);
    }
    case spv::OpIMul: {
        const Whole a = of(0), b = of(1);
        const auto [low, high] = std::minmax({ a.low * b.low, a.low * b.high, a.high * b.low, a.high * b.high });
        return within(low, high);
    }
    case spv::OpShiftLeftLogical: {
        const Whole a = of(0);
        return by() < 0 ? any : within(a.low * (int64_t{ 1 } << by()), a.high * (int64_t{ 1 } << by()));
    }
    case spv::OpShiftRightArithmetic: {
        const Whole a = of(0);
        return by() < 0 ? any : Whole{ a.low >> by(), a.high >> by() };
    }
    case spv::OpShiftRightLogical: {
        const Whole a = of(0);
        if (by() < 0 || (a.low < 0 && by() == 0))
            return any;
        return a.low >= 0 ? Whole{ a.low >> by(), a.high >> by() } : Whole{ 0, int64_t{ 0xFFFFFFFF } >> by() };
    }
    case spv::OpBitwiseAnd: {
        const Whole a = of(0), b = of(1);
        if (a.low < 0 && b.low < 0)
            return any;
        return { 0, a.low < 0 ? b.high : b.low < 0 ? a.high : std::min(a.high, b.high) };
    }
    case spv::OpSelect: {
        const Whole a = of(1), b = of(2);
        return { std::min(a.low, b.low), std::max(a.high, b.high) };
    }
    default:
        return any;
    }
}

// The largest number a word can be, read as an unsigned one
uint32_t Simplifier::largest(const uint32_t word) const {
    const Node &n = nodes[word];
    if (n.kind == N_CONST)
        return n.a;
    if (n.kind == N_PAIR && is_constant(n.b))
        return nodes[n.b].a << 16 | 0xFFFFu;
    if (n.kind != N_COMP)
        return ~0u;
    const Rec &r = recs[n.a];
    if (r.kind == R_LANES && r.op == spv::OpConvertFToU) {
        const Node &from = nodes[operand(r, 0, n.b)];
        return from.low > -1.0f && from.high < 0x1p31f ? static_cast<uint32_t>(from.high) : ~0u;
    }
    if (r.kind == R_LANES && r.op == spv::OpBitwiseAnd) {
        uint32_t least = ~0u;
        for (uint32_t i = 0; i < 2; i++)
            if (is_constant(operand(r, i, n.b)))
                least = std::min(least, nodes[operand(r, i, n.b)].a);
        return least;
    }
    if (r.kind == R_PLAIN && r.op == spv::OpBitFieldUExtract) {
        const uint32_t count = lanes(operands[r.operand_first + 2].value)[0];
        if (is_constant(count) && nodes[count].a < 32)
            return (1u << nodes[count].a) - 1;
    }
    const Whole range = whole(word);
    return range.low >= 0 ? static_cast<uint32_t>(range.high) : ~0u;
}

// Is a float known to be a finite number that is not below 0 and no negative zero: then 0 times it is 0, and 0 more is the same number
bool Simplifier::is_plain(const uint32_t node, const uint32_t depth) const {
    const Node &n = nodes[node];
    if (n.kind == N_CONST) {
        const float v = n.width == 16 ? half_to_float(n.a) : std::bit_cast<float>(n.a);
        return n.width >= 16 && std::isfinite(v) && !std::signbit(v);
    }
    if (n.kind != N_COMP || recs[n.a].kind != R_LANES || depth > 8)
        return false;
    const Rec &r = recs[n.a];
    const float limit = n.width == 16 ? half_largest : 0x1p100f;
    switch (r.op) {
    case spv::OpConvertUToF:
        return n.high < limit;
    case spv::OpFDiv: {
        const uint32_t by = operand(r, 1, n.b);
        return is_constant(by) && nodes[by].low >= 1.0f && nodes[by].low < limit && is_plain(operand(r, 0, n.b), depth + 1);
    }
    case spv::OpFAdd:
    case spv::OpFMul:
        return n.high < limit && is_plain(operand(r, 0, n.b), depth + 1) && is_plain(operand(r, 1, n.b), depth + 1);
    case spv::OpFConvert:
        return n.high < limit && is_plain(operand(r, 0, n.b), depth + 1);
    default:
        return false;
    }
}

// A whole number u became the colour u / c and is now put into steps of c again: round(clamp(u / c, 0, 1) * c) is u, none if it is not that
uint32_t Simplifier::same_step(const uint32_t rounded, const uint32_t lane_type) const {
    const auto ext_source = [&](const uint32_t node, const std::initializer_list<uint32_t> which) -> const Rec * {
        const Rec *r = source(node, spv::OpExtInst);
        return r && std::find(which.begin(), which.end(), r->ext) != which.end() ? r : nullptr;
    };
    const Rec *round = ext_source(rounded, { GLSLstd450Round, GLSLstd450RoundEven });
    if (!round || type(lane_type).width != 32)
        return none;
    const uint32_t product = operand(*round, 0, nodes[rounded].b);
    const Rec *mul = source(product, spv::OpFMul);
    if (!mul)
        return none;
    const uint32_t clamped = operand(*mul, 0, nodes[product].b), steps = operand(*mul, 1, nodes[product].b);
    const Rec *clamp = ext_source(clamped, { GLSLstd450FClamp, GLSLstd450NClamp });
    if (!clamp || !is_constant(steps) || !is_constant(operand(*clamp, 1, nodes[clamped].b), 0) || !is_constant(operand(*clamp, 2, nodes[clamped].b), 0x3F800000u))
        return none;
    const uint32_t color = operand(*clamp, 0, nodes[clamped].b);
    const Rec *div = source(color, spv::OpFDiv);
    if (!div || operand(*div, 1, nodes[color].b) != steps)
        return none;
    const uint32_t number = operand(*div, 0, nodes[color].b);
    const Rec *convert = source(number, spv::OpConvertUToF);
    if (!convert)
        return none;
    // up to 16 bits the error of the division stays far below half a step
    const uint32_t whole = operand(*convert, 0, nodes[number].b);
    const float c = nodes[steps].low;
    return c >= 1.0f && c <= 65535.0f && c == std::floor(c) && static_cast<float>(largest(whole)) <= c ? whole : none;
}

// Follows a field of a word to where its bits come from, through the words that were put together on the way. False: there is nothing to follow
bool Simplifier::follow_bits(uint32_t &word, uint32_t &offset, const uint32_t count) const {
    const Node &n = nodes[word];
    if (n.kind != N_COMP)
        return false;
    const Rec &r = recs[n.a];
    if (r.kind == R_PLAIN && (r.op == spv::OpBitFieldInsert || r.op == spv::OpBitFieldUExtract)) {
        const auto operand_node = [&](const uint32_t i) { return lanes(operands[r.operand_first + i].value)[i < r.operand_count - 2 ? n.b : 0]; };
        const uint32_t at_node = operand_node(r.operand_count - 2), size_node = operand_node(r.operand_count - 1);
        if (!is_constant(at_node) || !is_constant(size_node))
            return false;
        const uint32_t at = nodes[at_node].a, size = nodes[size_node].a;
        if (r.op == spv::OpBitFieldUExtract) {
            if (offset + count > size)
                return false;
            word = operand_node(0);
            offset += at;
            return true;
        }
        if (offset >= at + size || at >= offset + count) {
            word = operand_node(0);
            return true;
        }
        if (offset < at || offset + count > at + size)
            return false;
        word = operand_node(1);
        offset -= at;
        return true;
    }
    if (r.kind != R_LANES || type(r.type).width != 32)
        return false;
    const uint32_t field = ((1u << count) - 1) << offset;
    if (r.op == spv::OpBitwiseAnd || r.op == spv::OpBitwiseOr) {
        for (uint32_t i = 0; i < 2; i++) {
            const uint32_t mask = operand(r, i, n.b), other = operand(r, 1 - i, n.b);
            if (r.op == spv::OpBitwiseAnd && is_constant(mask) && (nodes[mask].a & field) == field) {
                word = other;
                return true;
            }
            if (r.op == spv::OpBitwiseOr && has_no_bits(mask, field)) {
                word = other;
                return true;
            }
        }
        return false;
    }
    const uint32_t by = r.operand_count == 2 ? operand(r, 1, n.b) : none;
    if (by == none || !is_constant(by) || nodes[by].a >= 32)
        return false;
    if (r.op == spv::OpShiftLeftLogical && offset >= nodes[by].a) {
        word = operand(r, 0, n.b);
        offset -= nodes[by].a;
        return true;
    }
    if (r.op == spv::OpShiftRightLogical && offset + count + nodes[by].a <= 32) {
        word = operand(r, 0, n.b);
        offset += nodes[by].a;
        return true;
    }
    return false;
}

// Are the bits of the mask known to be 0
bool Simplifier::has_no_bits(const uint32_t word, const uint32_t mask) const {
    if (is_constant(word))
        return (nodes[word].a & mask) == 0;
    if (const Rec *r = source(word, spv::OpBitwiseAnd))
        for (uint32_t i = 0; i < 2; i++)
            if (const uint32_t kept = operand(*r, i, nodes[word].b); is_constant(kept) && (nodes[kept].a & mask) == 0)
                return true;
    const uint32_t lowest = mask & (0u - mask);
    return largest(word) < lowest;
}

// Bit fields at a fixed place, none if the instruction has to stay: then word and offset say where the bits are found first
uint32_t Simplifier::extract_bits(uint32_t &word, uint32_t &offset, const uint32_t count) {
    if (count == 32)
        return word;
    const uint32_t mask = (1u << count) - 1;
    uint32_t fits = none; // a word that is just these bits; where they come from may be simpler still
    while (true) {
        if (is_constant(word))
            return constant(nodes[word].a >> offset & mask, 32);
        if (nodes[word].kind == N_PAIR) {
            if (count == 16 && offset % 16 == 0)
                return pair_of(half_of(word, offset / 16), constant(0, 16));
            const uint32_t half = offset / 16 == (offset + count - 1) / 16 ? half_of(word, offset / 16) : none;
            if (half != none && is_constant(half))
                return constant(nodes[half].a >> offset % 16 & mask, 32);
            return fits;
        }
        if (offset == 0 && largest(word) <= mask)
            fits = word;
        if (has_no_bits(word, mask << offset))
            return constant(0, 32);
        if (!follow_bits(word, offset, count))
            return fits;
    }
}

uint32_t Simplifier::insert_bits(const uint32_t base, const uint32_t bits, const uint32_t offset, const uint32_t count) {
    if (count == 32)
        return bits;
    const uint32_t mask = ((1u << count) - 1) << offset;
    if (is_constant(base) && is_constant(bits))
        return constant((nodes[base].a & ~mask) | (nodes[bits].a << offset & mask), 32);
    // half a word
    if (type_half && count == 16 && offset % 16 == 0 && nodes[bits].width == 32) {
        const uint32_t half = half_of(bits, 0);
        return offset ? pair_of(half_of(base, 0), half) : pair_of(half, half_of(base, 1));
    }
    return none;
}

uint32_t Simplifier::fold(const spv::Op op, const uint32_t ext, const uint32_t type_id, const uint32_t *types_in, const uint32_t *a, const uint32_t count) {
    const uint32_t width = type(type_id).width;
    const auto boolean = [&](const bool v) { return constant(v, 1); };
    const auto u = [&](const uint32_t i) { return nodes[a[i]].a; };
    const auto s = [&](const uint32_t i) { return static_cast<int32_t>(nodes[a[i]].a); };
    const uint32_t width_in = type(types_in[0]).width;
    const auto real = [&](const uint32_t i) { return nodes[a[i]].width == 16 ? half_to_float(nodes[a[i]].a) : std::bit_cast<float>(nodes[a[i]].a); };
    const auto result = [&](const double v) { return width == 16 ? constant(double_to_half(v), 16) : constant(std::bit_cast<uint32_t>(static_cast<float>(v)), 32); };
    bool known = true;
    for (uint32_t i = 0; i < count; i++)
        known = known && is_constant(a[i]);
    // the result of numbers that are known, unless a GPU may see it in another way: denormals (which it may flush), infinities, NaN
    const auto exact = [&](const double v) {
        const double least = width == 16 ? 0x1p-14 : 0x1p-126, most = width == 16 ? half_largest : 0x1.fffffep127;
        const auto common = [&](const double x) { return x == 0.0 || (std::fabs(x) >= least && std::fabs(x) <= most); };
        for (uint32_t i = 0; i < count; i++)
            if (!common(real(i)))
                return none;
        return width <= 32 && common(v) ? result(v) : none;
    };

    switch (op) {
    case spv::OpSelect:
        if (is_constant(a[0]))
            return u(0) ? a[1] : a[2];
        return a[1] == a[2] ? a[1] : none;
    case spv::OpLogicalNot:
        return known ? boolean(!u(0)) : none;
    case spv::OpLogicalAnd:
        for (uint32_t i = 0; i < 2; i++)
            if (is_constant(a[i]))
                return u(i) ? a[1 - i] : a[i];
        return a[0] == a[1] ? a[0] : none;
    case spv::OpLogicalOr:
        for (uint32_t i = 0; i < 2; i++)
            if (is_constant(a[i]))
                return u(i) ? a[i] : a[1 - i];
        return a[0] == a[1] ? a[0] : none;

    case spv::OpFOrdGreaterThan:
        // a NaN gives false as well
        return nodes[a[0]].high <= nodes[a[1]].low ? boolean(false) : known ? boolean(real(0) > real(1)) : none;
    case spv::OpFOrdLessThan:
        return nodes[a[0]].low >= nodes[a[1]].high ? boolean(false) : known ? boolean(real(0) < real(1)) : none;
    case spv::OpIsNan:
        return known ? boolean(std::isnan(real(0))) : none;

    case spv::OpFNegate:
        if (known)
            return constant(u(0) ^ (width == 16 ? 0x8000u : 0x80000000u), width);
        if (const Rec *r = source(a[0], op); r && r->type == type_id)
            return operand(*r, 0, nodes[a[0]].b);
        return none;
    case spv::OpFConvert:
        if (width > 32 || width_in > 32)
            return none;
        if (known)
            return std::isnan(real(0)) ? none : result(real(0));
        // a half that was widened is that half
        if (const Rec *r = width == 16 ? source(a[0], op) : nullptr) {
            const uint32_t half = operand(*r, 0, nodes[a[0]].b);
            if (nodes[half].width == 16)
                return half;
        }
        return none;
    case spv::OpFMul:
        for (uint32_t i = 0; i < 2; i++) {
            if (is_constant(a[i], width == 16 ? 0x3C00u : 0x3F800000u))
                return a[1 - i];
            if (is_constant(a[i], 0) && is_plain(a[1 - i]))
                return a[i];
        }
        return known ? exact(real(0) * static_cast<double>(real(1))) : none;
    case spv::OpFAdd:
        for (uint32_t i = 0; i < 2; i++)
            if (is_constant(a[i], 0) && is_plain(a[1 - i]))
                return a[1 - i];
        return known ? exact(real(0) + static_cast<double>(real(1))) : none;
    case spv::OpFSub:
        if (is_constant(a[1], 0))
            return a[0];
        return known ? exact(real(0) - static_cast<double>(real(1))) : none;
    case spv::OpFDiv:
        if (is_constant(a[1], width == 16 ? 0x3C00u : 0x3F800000u))
            return a[0];
        return known && real(1) != 0.0f ? exact(real(0) / static_cast<double>(real(1))) : none;
    case spv::OpConvertFToU:
        if (width != 32 || width_in != 32)
            return none;
        if (known)
            return real(0) >= 0.0f && real(0) < 0x1p32f ? constant(static_cast<uint32_t>(real(0)), 32) : none;
        return same_step(a[0], types_in[0]);

    case spv::OpBitwiseAnd:
        if (width != 32)
            return none;
        if (known)
            return constant(u(0) & u(1), 32);
        for (uint32_t i = 0; i < 2; i++) {
            if (is_constant(a[i], 0))
                return a[i];
            if (is_constant(a[i], ~0u))
                return a[1 - i];
            if (type_half && is_constant(a[i], 0xFFFFu))
                return pair_of(half_of(a[1 - i], 0), constant(0, 16));
            if (type_half && is_constant(a[i], 0xFFFF0000u))
                return pair_of(constant(0, 16), half_of(a[1 - i], 1));
        }
        return none;
    case spv::OpBitwiseOr:
        if (width != 32)
            return none;
        if (known)
            return constant(u(0) | u(1), 32);
        for (uint32_t i = 0; i < 2; i++)
            if (is_constant(a[i], 0))
                return a[1 - i];
        if (nodes[a[0]].kind == N_PAIR || nodes[a[1]].kind == N_PAIR) {
            uint32_t half[2];
            for (uint32_t i = 0; i < 2; i++) {
                const bool has[2] = { nodes[a[0]].kind != N_COMP, nodes[a[1]].kind != N_COMP };
                if (has[0] && is_constant(half_of(a[0], i), 0))
                    half[i] = half_of(a[1], i);
                else if (has[1] && is_constant(half_of(a[1], i), 0))
                    half[i] = half_of(a[0], i);
                else
                    return none;
            }
            return pair_of(half[0], half[1]);
        }
        return none;
    case spv::OpBitwiseXor:
        return known && width == 32 ? constant(u(0) ^ u(1), 32) : none;
    case spv::OpNot:
        return known && width == 32 ? constant(~u(0), 32) : none;
    case spv::OpShiftLeftLogical:
    case spv::OpShiftRightLogical:
        if (width != 32 || !is_constant(a[1]) || u(1) >= 32)
            return none;
        if (u(1) == 0)
            return a[0];
        if (known)
            return constant(op == spv::OpShiftLeftLogical ? u(0) << u(1) : u(0) >> u(1), 32);
        if (op == spv::OpShiftRightLogical)
            if (const Whole range = whole(a[0]); range.low >= 0 && range.low >> u(1) == range.high >> u(1))
                return constant(static_cast<uint32_t>(range.low >> u(1)), 32);
        if (u(1) == 16 && nodes[a[0]].kind == N_PAIR)
            return op == spv::OpShiftLeftLogical ? pair_of(constant(0, 16), half_of(a[0], 0)) : pair_of(half_of(a[0], 1), constant(0, 16));
        return none;
    case spv::OpShiftRightArithmetic:
        if (width != 32 || !is_constant(a[1]) || u(1) >= 32)
            return none;
        if (u(1) == 0)
            return a[0];
        if (const Whole range = whole(a[0]); range.low >> u(1) == range.high >> u(1))
            return constant(static_cast<uint32_t>(range.low >> u(1)), 32);
        return none;

    case spv::OpSGreaterThan:
    case spv::OpSGreaterThanEqual:
    case spv::OpSLessThan:
    case spv::OpSLessThanEqual: {
        if (width_in != 32)
            return none;
        const bool swap = op == spv::OpSLessThan || op == spv::OpSLessThanEqual;
        const Whole x = whole(a[swap]), y = whole(a[!swap]); // is x greater than y
        const int64_t least = op == spv::OpSGreaterThan || op == spv::OpSLessThan;
        return x.low >= y.high + least ? boolean(true) : x.high < y.low + least ? boolean(false)
                                                                                 : none;
    }

    case spv::OpIAdd:
        if (width != 32)
            return none;
        if (known)
            return constant(u(0) + u(1), 32);
        for (uint32_t i = 0; i < 2; i++)
            if (is_constant(a[i], 0))
                return a[1 - i];
        return none;
    case spv::OpISub:
        if (width != 32)
            return none;
        return known ? constant(u(0) - u(1), 32) : is_constant(a[1], 0) ? a[0]
                                                                         : none;
    case spv::OpIMul:
        if (width != 32)
            return none;
        if (known)
            return constant(u(0) * u(1), 32);
        for (uint32_t i = 0; i < 2; i++) {
            if (is_constant(a[i], 1))
                return a[1 - i];
            if (is_constant(a[i], 0))
                return a[i];
        }
        return none;
    default:
        break;
    }

    if (!known)
        return none;
    if (op == spv::OpExtInst) {
        if (width == 32 && !is_float(type_id)) {
            switch (ext) {
            case GLSLstd450UMin: return constant(std::min(u(0), u(1)), 32);
            case GLSLstd450UMax: return constant(std::max(u(0), u(1)), 32);
            case GLSLstd450SMin: return constant(static_cast<uint32_t>(std::min(s(0), s(1))), 32);
            case GLSLstd450SMax: return constant(static_cast<uint32_t>(std::max(s(0), s(1))), 32);
            default: return none;
            }
        }
        if (is_float(type_id) && width <= 32 && ext == GLSLstd450FAbs)
            return constant(u(0) & (width == 16 ? 0x7FFFu : 0x7FFFFFFFu), width);
        if (is_float(type_id) && width == 32) {
            switch (ext) {
            case GLSLstd450FClamp:
            case GLSLstd450NClamp:
                return real(1) <= real(2) && !std::isnan(real(0)) ? exact(std::clamp(real(0), real(1), real(2))) : none;
            case GLSLstd450Round:
            case GLSLstd450RoundEven:
                // which way a tie goes is left to the GPU
                return std::fabs(real(0)) < 0x1p22f && std::fabs(real(0) - std::trunc(real(0))) != 0.5f ? exact(std::copysign(std::round(real(0)), real(0))) : none;
            default:
                return none;
            }
        }
        return none;
    }
    if (width_in != 32 || is_float(types_in[0])) {
        // the other operations on floats are left to the GPU, which may flush denormals
        return none;
    }
    switch (op) {
    case spv::OpIEqual: return boolean(u(0) == u(1));
    case spv::OpINotEqual: return boolean(u(0) != u(1));
    case spv::OpUGreaterThan: return boolean(u(0) > u(1));
    case spv::OpUGreaterThanEqual: return boolean(u(0) >= u(1));
    case spv::OpULessThan: return boolean(u(0) < u(1));
    case spv::OpULessThanEqual: return boolean(u(0) <= u(1));
    case spv::OpSGreaterThan: return boolean(s(0) > s(1));
    case spv::OpSGreaterThanEqual: return boolean(s(0) >= s(1));
    case spv::OpSLessThan: return boolean(s(0) < s(1));
    case spv::OpSLessThanEqual: return boolean(s(0) <= s(1));
    case spv::OpUDiv: return width == 32 && u(1) ? constant(u(0) / u(1), 32) : none;
    case spv::OpUMod: return width == 32 && u(1) ? constant(u(0) % u(1), 32) : none;
    case spv::OpSNegate: return width == 32 ? constant(0u - u(0), 32) : none;
    case spv::OpConvertUToF: return width == 32 ? constant(std::bit_cast<uint32_t>(static_cast<float>(u(0))), 32) : none;
    case spv::OpConvertSToF: return width == 32 ? constant(std::bit_cast<uint32_t>(static_cast<float>(s(0))), 32) : none;
    default: return none;
    }
}

// Between which values a result lies (when it is no NaN). An infinite bound: not known
void Simplifier::range(const spv::Op op, const uint32_t ext, const uint32_t type_id, const uint32_t *a, float &low, float &high) const {
    low = -infinity;
    high = infinity;
    if (!is_float(type_id))
        return;
    const auto add = [](const Node &x, const Node &y, const float sign, float &l, float &h) {
        l = x.low + (sign > 0 ? y.low : -y.high);
        h = x.high + (sign > 0 ? y.high : -y.low);
    };
    const auto mul = [](const Node &x, const Node &y, float &l, float &h) {
        l = infinity;
        h = -infinity;
        for (const float p : { x.low, x.high })
            for (const float q : { y.low, y.high }) {
                const float r = p == 0.0f || q == 0.0f ? 0.0f : p * q;
                l = std::min(l, r);
                h = std::max(h, r);
            }
    };
    const auto n = [&](const uint32_t i) -> const Node & { return nodes[a[i]]; };
    switch (op) {
    case spv::OpFAdd: add(n(0), n(1), 1, low, high); break;
    case spv::OpFSub: add(n(0), n(1), -1, low, high); break;
    case spv::OpFMul:
        mul(n(0), n(1), low, high);
        if (a[0] == a[1])
            low = 0.0f;
        break;
    case spv::OpFNegate:
        low = -n(0).high;
        high = -n(0).low;
        break;
    case spv::OpFConvert:
        low = n(0).low;
        high = n(0).high;
        break;
    case spv::OpSelect: {
        const Node *x = &n(1), *y = &n(2);
        low = std::min(x->low, y->low);
        high = std::max(x->high, y->high);
        // the saturation: c < v ? c : v and the other way round
        const Rec *greater = source(a[0], spv::OpFOrdGreaterThan), *less = source(a[0], spv::OpFOrdLessThan);
        const uint32_t lane = nodes[a[0]].b;
        if (greater && is_constant(a[1]) && operand(*greater, 0, lane) == a[2] && operand(*greater, 1, lane) == a[1]) {
            low = std::min(y->low, x->low);
            high = std::min(y->high, x->high);
        } else if (less && is_constant(a[1]) && operand(*less, 0, lane) == a[2] && operand(*less, 1, lane) == a[1]) {
            low = std::max(y->low, x->low);
            high = std::max(y->high, x->high);
        }
        break;
    }
    case spv::OpConvertUToF:
        low = 0.0f;
        high = static_cast<float>(largest(a[0]));
        break;
    case spv::OpFDiv:
        if (is_constant(a[1]) && n(1).low >= 0x1p-60f && n(1).low < 0x1p60f) {
            low = n(0).low / n(1).low;
            high = n(0).high / n(1).low;
        }
        break;
    case spv::OpConvertSToF:
        low = -0x1p31f;
        high = 0x1p31f;
        break;
    case spv::OpExtInst:
        switch (ext) {
        case GLSLstd450FAbs:
            low = n(0).low > 0 ? n(0).low : n(0).high < 0 ? -n(0).high
                                                          : 0.0f;
            high = std::max(std::fabs(n(0).low), std::fabs(n(0).high));
            break;
        case GLSLstd450FMin:
            low = std::min(n(0).low, n(1).low);
            high = std::min(n(0).high, n(1).high);
            break;
        case GLSLstd450FMax:
            low = std::max(n(0).low, n(1).low);
            high = std::max(n(0).high, n(1).high);
            break;
        // beside a NaN the other one comes out, whatever the limits of the first; a constant is no NaN
        case GLSLstd450NMin:
            low = std::min(n(0).low, n(1).low);
            high = is_constant(a[1]) ? n(1).high : is_constant(a[0]) ? n(0).high
                                                                     : std::max(n(0).high, n(1).high);
            break;
        case GLSLstd450NMax:
            low = is_constant(a[1]) ? n(1).low : is_constant(a[0]) ? n(0).low
                                                                   : std::min(n(0).low, n(1).low);
            high = std::max(n(0).high, n(1).high);
            break;
        case GLSLstd450FClamp:
        case GLSLstd450NClamp:
            low = std::min(std::max(n(0).low, n(1).low), n(2).high);
            high = std::max(std::min(n(0).high, n(2).high), n(1).low);
            break;
        case GLSLstd450Fma: {
            Node product{ N_CONST, 32, 0, 0 };
            mul(n(0), n(1), product.low, product.high);
            if (a[0] == a[1])
                product.low = 0.0f;
            add(product, n(2), 1, low, high);
            break;
        }
        case GLSLstd450Fract:
            low = 0.0f;
            high = 1.0f;
            break;
        case GLSLstd450Sin:
        case GLSLstd450Cos:
        case GLSLstd450FSign:
            low = -1.0f;
            high = 1.0f;
            break;
        case GLSLstd450Sqrt:
            low = 0.0f;
            high = n(0).high >= 0 && n(0).high < infinity ? std::max(1.0f, n(0).high) : infinity;
            break;
        case GLSLstd450InverseSqrt:
            // a number below the smallest half may be flushed to 0 on the way
            low = 0.0f;
            if (n(0).low >= 0x1p-14f)
                high = 1.01f / std::sqrt(n(0).low);
            break;
        case GLSLstd450Exp2:
            // a little more than the precision a driver may give a half
            low = 0.0f;
            if (n(0).high < 100.0f)
                high = std::exp2(n(0).high + 0.05f);
            break;
        case GLSLstd450Log2:
            // of 0 it is -infinity, of a negative number a NaN
            if (n(0).high > 0 && n(0).high < infinity)
                high = std::log2(n(0).high) + 0.1f;
            if (n(0).low >= 0x1p-14f)
                low = std::log2(n(0).low) - 0.1f;
            break;
        case GLSLstd450Round:
        case GLSLstd450RoundEven:
            // a tie goes either way
            low = std::ceil(n(0).low - 0.5f);
            high = std::floor(n(0).high + 0.5f);
            break;
        case GLSLstd450Floor:
        case GLSLstd450Ceil:
        case GLSLstd450Trunc:
            low = n(0).low - 1.0f;
            high = n(0).high + 1.0f;
            break;
        default:
            break;
        }
        break;
    default:
        break;
    }
    if (std::isnan(low))
        low = -infinity;
    if (std::isnan(high))
        high = infinity;
    // below 65520 a half rounds to the largest one
    if (type(type_id).width == 16) {
        if (std::fabs(low) < half_overflow - 1.0f)
            low = std::clamp(low, -half_largest, half_largest);
        if (std::fabs(high) < half_overflow - 1.0f)
            high = std::clamp(high, -half_largest, half_largest);
    } else {
        // the rounding of the sums above
        low = low > 0 ? low * (1 - 0x1p-20f) : low * (1 + 0x1p-20f);
        high = high > 0 ? high * (1 + 0x1p-20f) : high * (1 - 0x1p-20f);
    }
}

// The same for the dot product of two vectors, worked out in halves or not
void Simplifier::dot_range(const bool in_halves, const Value &a, const Value &b, float &low, float &high) const {
    low = -infinity;
    high = infinity;
    if (a.kind != V_LANES || b.kind != V_LANES || a.count != b.count)
        return;
    float sum_low = 0.0f, sum_high = 0.0f, size = 0.0f;
    for (uint32_t i = 0; i < a.count; i++) {
        const uint32_t pair[2] = { node_lists[a.first + i], node_lists[b.first + i] };
        float l, h;
        range(spv::OpFMul, 0, scalar_of(a.type), pair, l, h);
        sum_low += l;
        sum_high += h;
        size += std::max(std::fabs(l), std::fabs(h));
    }
    // the squares of a vector are never below 0, whatever their size is
    if (sum_low >= 0.0f)
        low = 0.0f;
    // a part of the sum that leaves the numbers is an infinity, whatever comes after it
    if (size < (in_halves ? half_largest : 0x1p100f)) {
        low = std::max(low, sum_low - size * 0x1p-8f);
        high = sum_high + size * 0x1p-8f;
    }
}

Value Simplifier::lane_op(const spv::Op op, const uint32_t ext, const uint32_t result_type, std::span<const Value> args, const uint8_t flag) {
    const uint32_t scalar = scalar_of(result_type);
    const uint32_t count = lanes_of(result_type);
    const auto arity = static_cast<uint32_t>(args.size());
    if (arity == 0 || arity > 3)
        throw Refused{ "operands" };
    List<uint32_t> in[3];
    uint32_t types_in[3] = { 0, 0, 0 };
    for (uint32_t i = 0; i < arity; i++) {
        in[i] = lanes(args[i]);
        types_in[i] = scalar_of(args[i].type);
        if (in[i].size() == 1 && count > 1)
            in[i].resize(count, in[i][0]); // the condition of a select, the factor of a vector times scalar
        if (in[i].size() != count)
            throw Refused{ "lane count" };
    }

    List<uint32_t> list(count, none);
    const uint32_t key_op = static_cast<uint32_t>(op) | ext << 16 | (flag & (F_RELAXED | F_NO_CONTRACTION)) << 28;
    // which lanes have to be computed; the same lane twice is computed once
    List<uint32_t> todo;
    List<LaneKey> keys;
    List<uint32_t> same(count, none);
    for (uint32_t lane = 0; lane < count; lane++) {
        uint32_t a[3] = { 0, 0, 0 };
        for (uint32_t i = 0; i < arity; i++)
            a[i] = in[i][lane];
        list[lane] = fold(op, ext, scalar, types_in, a, arity);
        if (list[lane] != none)
            continue;
        // x + 60 + 4: one sum
        if (op == spv::OpIAdd && type(scalar).width == 32) {
            for (uint32_t i = 0; i < 2; i++) {
                const Rec *inner = is_constant(a[i]) ? source(a[1 - i], op) : nullptr;
                for (uint32_t k = 0; inner && k < 2; k++) {
                    const uint32_t more = operand(*inner, k, nodes[a[1 - i]].b);
                    if (!is_constant(more))
                        continue;
                    const uint32_t sum = constant(nodes[a[i]].a + nodes[more].a, 32);
                    a[1 - i] = operand(*inner, 1 - k, nodes[a[1 - i]].b);
                    a[i] = sum;
                    in[0][lane] = a[0];
                    in[1][lane] = a[1];
                    i = 2;
                    break;
                }
            }
            if (is_constant(a[0], 0) || is_constant(a[1], 0)) {
                list[lane] = is_constant(a[0], 0) ? a[1] : a[0];
                continue;
            }
        }
        // a value between the limits already
        if (op == spv::OpExtInst && (ext == GLSLstd450FClamp || ext == GLSLstd450NClamp) && is_constant(a[1]) && is_constant(a[2])
            && nodes[a[1]].low <= nodes[a[2]].low && stays(a[0], nodes[a[2]].low, true) && stays(a[0], nodes[a[1]].low, false)) {
            list[lane] = a[0];
            continue;
        }
        const LaneKey key{ key_op, scalar, a[0], a[1], a[2] };
        if (const auto it = computed.find(key); it != computed.end() && dominates(recs[nodes[it->second].a].block, current)) {
            list[lane] = it->second;
            continue;
        }
        const auto twin = std::find(keys.begin(), keys.end(), key);
        same[lane] = static_cast<uint32_t>(twin - keys.begin());
        if (twin == keys.end()) {
            keys.push_back(key);
            todo.push_back(lane);
        }
    }
    if (!todo.empty()) {
        Rec r{ .kind = R_LANES, .relaxed = (flag & F_RELAXED) != 0, .no_contraction = (flag & F_NO_CONTRACTION) != 0, .op = op, .ext = ext, .type = scalar };
        r.lanes = static_cast<uint32_t>(todo.size());
        r.operand_count = arity;
        r.operand_first = static_cast<uint32_t>(node_lists.size());
        std::copy_n(types_in, 3, r.operand_types);
        for (uint32_t i = 0; i < arity; i++)
            for (const uint32_t lane : todo)
                node_lists.push_back(in[i][lane]);
        const uint32_t rec = add_rec(r);
        List<uint32_t> made;
        for (uint32_t i = 0; i < todo.size(); i++) {
            uint32_t a[3] = { 0, 0, 0 };
            for (uint32_t k = 0; k < arity; k++)
                a[k] = in[k][todo[i]];
            Node n{ N_COMP, static_cast<uint8_t>(type(scalar).width), rec, i };
            range(op, ext, scalar, a, n.low, n.high);
            made.push_back(intern(n));
            computed.insert_or_assign(keys[i], made.back());
        }
        for (uint32_t lane = 0; lane < count; lane++)
            if (list[lane] == none)
                list[lane] = made[same[lane]];
    }
    return lanes_value(result_type, list);
}

Value Simplifier::plain_op(const spv::Op op, const uint32_t result_type, List<Operand> list, const Shape shape, const uint8_t flag) {
    List<uint32_t> key;
    if (shape == S_PURE) {
        key = { static_cast<uint32_t>(op), result_type, flag & static_cast<uint32_t>(F_RELAXED | F_NO_CONTRACTION) };
        for (const Operand &o : list) {
            if (o.literal) {
                key.push_back(o.word);
            } else if (o.value.kind == V_LANES) {
                key.push_back(o.value.type);
                key.insert(key.end(), node_lists.begin() + o.value.first, node_lists.begin() + o.value.first + o.value.count);
            } else {
                key.push_back(o.value.kind | 0x80000000u);
                key.push_back(o.value.first);
            }
        }
    }
    uint32_t rec = none;
    if (shape == S_PURE)
        if (const auto it = plain.find(key); it != plain.end() && dominates(recs[it->second].block, current))
            rec = it->second;
    if (rec == none) {
        Rec r{ .kind = R_PLAIN, .effect = shape == S_EFFECT, .relaxed = (flag & F_RELAXED) != 0, .no_contraction = (flag & F_NO_CONTRACTION) != 0, .op = op, .type = result_type };
        r.operand_first = static_cast<uint32_t>(operands.size());
        r.operand_count = static_cast<uint32_t>(list.size());
        operands.insert(operands.end(), list.begin(), list.end());
        if (result_type)
            r.lanes = has_lanes(result_type) ? lanes_of(result_type) : 0;
        rec = add_rec(r);
        if (shape == S_PURE)
            plain.insert_or_assign(std::move(key), rec);
    }
    if (!result_type)
        return {};
    if (!has_lanes(result_type))
        return { V_OPAQUE, result_type, rec, 0 };
    List<uint32_t> made;
    for (uint32_t i = 0; i < lanes_of(result_type); i++) {
        Node node{ N_COMP, static_cast<uint8_t>(type(scalar_of(result_type)).width), rec, i };
        if (op == spv::OpDot)
            dot_range(node.width == 16 || (flag & F_RELAXED), operands[recs[rec].operand_first].value, operands[recs[rec].operand_first + 1].value, node.low, node.high);
        made.push_back(intern(node));
    }
    return lanes_value(result_type, made);
}

uint32_t Simplifier::make_phi(std::span<const PhiOp> ops, const bool loop, const uint32_t width) {
    if (!loop) {
        bool same = true, halves = false;
        for (const PhiOp &o : ops) {
            same = same && o.node == ops[0].node;
            halves = halves || nodes[o.node].kind == N_PAIR;
        }
        if (same)
            return ops[0].node;
        if (halves) {
            List<PhiOp> part[2] = { { ops.begin(), ops.end() }, { ops.begin(), ops.end() } };
            for (uint32_t i = 0; i < 2; i++)
                for (PhiOp &o : part[i])
                    o.node = half_of(o.node, i);
            const uint32_t low = make_phi(part[0], false, 16);
            return pair_of(low, make_phi(part[1], false, 16));
        }
    }
    uint32_t scalar = width == 1 ? type_bool : width == 16 ? type_half
                                                            : type_f32;
    Rec r{ .kind = R_PHI, .lanes = 1 };
    if (width == 32) {
        // the type most of the sources have already
        for (const PhiOp &o : ops)
            if (nodes[o.node].kind == N_COMP) {
                const Rec &from = recs[nodes[o.node].a];
                const uint32_t have = from.kind == R_PLAIN ? scalar_of(from.type) : from.type;
                if (type(have).width == 32) {
                    scalar = have;
                    break;
                }
            }
    }
    if (!scalar)
        throw Refused{ "phi type" };
    r.type = scalar;
    r.block = current;
    r.operand_first = static_cast<uint32_t>(phi_ops.size());
    phi_ops.emplace_back(ops.begin(), ops.end());
    const auto rec = static_cast<uint32_t>(recs.size());
    recs.push_back(r);
    blocks[current].phis.push_back(rec);
    Node n{ N_COMP, static_cast<uint8_t>(width), rec, 0 };
    if (!loop && is_float(scalar)) {
        n.low = infinity;
        n.high = -infinity;
        for (const PhiOp &o : ops) {
            n.low = std::min(n.low, nodes[o.node].low);
            n.high = std::max(n.high, nodes[o.node].high);
        }
        if (n.low > n.high) {
            n.low = -infinity;
            n.high = infinity;
        }
    } else if (width == 16) {
        n.low = -half_largest;
        n.high = half_largest;
    }
    return intern(n);
}

void Simplifier::walk_entry() {
    blocks.emplace_back();
    current = 0;
    sequence.push_back(0);
    cells = initial_cells;
    walk(functions.at(entry), nullptr);
    if (blocks[current].end == spv::OpNop)
        blocks[current].end = spv::OpReturn;
}

void Simplifier::walk(const Function &f, Value *result) {
    // where the blocks of this function are, which are loops and what is written in them
    struct Original {
        uint32_t pc;
        uint32_t loop_merge = 0;
    };
    List<std::pair<uint32_t, Original>> order; // label
    for (uint32_t pc = f.first; pc < f.end; pc += w[pc] >> 16) {
        const uint32_t op = w[pc] & 0xFFFFu;
        if (op == spv::OpLabel)
            order.push_back({ w[pc + 1], { pc + 2 } });
        else if (op == spv::OpLoopMerge)
            order.back().second.loop_merge = w[pc + 1];
    }
    if (order.empty())
        throw Refused{ "empty function" };
    const auto position = [&](const uint32_t label) {
        for (uint32_t i = 0; i < order.size(); i++)
            if (order[i].first == label)
                return i;
        throw Refused{ "label" };
    };

    Table<uint32_t, uint32_t> begin; // label -> block
    Table<uint32_t, List<Edge>> edges; // label -> edges into it
    Table<uint32_t, uint32_t> wanted; // merge blocks nobody may reach: label -> block
    struct Loop {
        List<LoopPhi> cells;
        List<LoopValue> values;
    };
    Table<uint32_t, Loop> loops; // header label

    const auto block_of = [&](const uint32_t label) {
        if (const auto it = begin.find(label); it != begin.end())
            return it->second;
        const auto index = static_cast<uint32_t>(blocks.size());
        blocks.emplace_back();
        begin.emplace(label, index);
        return index;
    };

    // the one return, where the walk goes on behind the call
    uint32_t return_block = none;
    List<uint32_t> return_cells;
    for (uint32_t at = 0; at < order.size(); at++) {
        const uint32_t label = order[at].first;
        const bool is_loop = order[at].second.loop_merge != 0;
        if (at == 0) {
            begin.emplace(label, current);
            if (is_loop)
                throw Refused{ "loop at the start of a function" };
        } else {
            const auto found = edges.find(label);
            if (found == edges.end()) {
                // never reached; a merge block has to exist all the same
                if (const auto it = begin.find(label); it != begin.end())
                    wanted.emplace(label, it->second);
                continue;
            }
            List<Edge> in = std::move(found->second);
            edges.erase(found);
            current = block_of(label);
            sequence.push_back(current);
            Block &block = blocks[current];
            uint32_t dominator = in[0].block;
            for (const Edge &e : in) {
                uint32_t other = e.block;
                while (dominator != other) {
                    if (blocks[dominator].depth >= blocks[other].depth)
                        dominator = blocks[dominator].dominator;
                    else
                        other = blocks[other].dominator;
                }
            }
            block.dominator = dominator;
            block.depth = blocks[dominator].depth + 1;

            List<uint8_t> changes;
            if (is_loop) {
                // the registers written from here to the end of the loop
                changes.assign(in[0].cells.size(), 0);
                const uint32_t last = position(order[at].second.loop_merge);
                Table<uint32_t, std::pair<uint32_t, uint32_t>> chains;
                const auto scan = [&](auto &self, const uint32_t from, const uint32_t to) -> void {
                    for (uint32_t pc = from; pc < to; pc += w[pc] >> 16) {
                        const uint32_t op = w[pc] & 0xFFFFu;
                        if (op == spv::OpFunctionCall) {
                            const Function &g = functions.at(w[pc + 3]);
                            self(self, g.first, g.end);
                        } else if (op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain) {
                            const Value &base = values[w[pc + 3]];
                            if (base.kind != V_CELLS)
                                continue;
                            uint32_t t = base.type, first = base.first;
                            bool known = true; // nothing is written at a computed place (find_cells)
                            for (uint32_t i = 4; i < (w[pc] >> 16); i++) {
                                const Value &index = values[w[pc + i]];
                                known = known && index.kind == V_LANES && is_constant(node_lists[index.first]);
                                if (!known)
                                    break;
                                t = type(t).elem;
                                first += cells_of(t) * nodes[node_lists[index.first]].a;
                            }
                            if (known)
                                chains[w[pc + 2]] = { first, cells_of(t) };
                        } else if (op == spv::OpStore) {
                            std::pair<uint32_t, uint32_t> to_cells{ 0, 0 };
                            if (const auto it = chains.find(w[pc + 1]); it != chains.end())
                                to_cells = it->second;
                            else if (const Value &v = values[w[pc + 1]]; v.kind == V_CELLS)
                                to_cells = { v.first, v.count };
                            for (uint32_t i = 0; i < to_cells.second; i++)
                                if (to_cells.first + i < changes.size())
                                    changes[to_cells.first + i] = 1;
                        } else if (op == spv::OpVariable) {
                            const Value &v = values[w[pc + 2]];
                            for (uint32_t i = 0; v.kind == V_CELLS && i < v.count; i++)
                                changes[v.first + i] = 1;
                        }
                    }
                };
                scan(scan, order[at].second.pc, order[last].second.pc);
            }
            List<PhiOp> ops(in.size());
            cells.resize(in[0].cells.size());
            for (uint32_t c = 0; c < cells.size(); c++) {
                bool same = true;
                for (uint32_t i = 0; i < in.size(); i++) {
                    ops[i] = { in[i].block, in[i].cells[c] };
                    same = same && in[i].cells[c] == in[0].cells[c];
                }
                const bool loop = is_loop && changes[c];
                if (same && !loop) {
                    cells[c] = in[0].cells[c];
                    continue;
                }
                cells[c] = make_phi(ops, loop, nodes[in[0].cells[c]].width);
                if (loop)
                    loops[label].cells.push_back({ c, nodes[cells[c]].a });
            }
            // the phis of the original
            for (uint32_t pc = order[at].second.pc; pc < f.end; pc += w[pc] >> 16) {
                const uint32_t *x = &w[pc];
                const uint32_t n = x[0] >> 16;
                const uint32_t op = x[0] & 0xFFFFu;
                if (op == spv::OpLine || op == spv::OpNoLine)
                    continue;
                if (op != spv::OpPhi)
                    break;
                if (!has_lanes(x[1]))
                    throw Refused{ "phi of a pointer" };
                List<uint32_t> made;
                for (uint32_t lane = 0; lane < lanes_of(x[1]); lane++) {
                    for (uint32_t i = 0; i < in.size(); i++) {
                        uint32_t id = none;
                        for (uint32_t k = 3; k + 1 < n; k += 2)
                            if (x[k + 1] == in[i].from_label)
                                id = x[k];
                        if (id == none)
                            throw Refused{ "phi without its edge" };
                        ops[i] = { in[i].block, node_lists[value(id).first + lane] };
                    }
                    made.push_back(make_phi(ops, is_loop, type(scalar_of(x[1])).width));
                }
                if (is_loop) {
                    for (uint32_t k = 3; k + 1 < n; k += 2) {
                        if (std::none_of(in.begin(), in.end(), [&](const Edge &e) { return e.from_label == x[k + 1]; })) {
                            const Value kept = lanes_value(x[1], made);
                            loops[label].values.push_back({ x[k], kept.first, kept.count, x[k + 1] });
                        }
                    }
                }
                values[x[2]] = lanes_value(x[1], made);
            }
            if (is_loop)
                loops.try_emplace(label);
        }

        // the instructions
        const auto go = [&](const uint32_t target) {
            const uint32_t to = block_of(target);
            if (position(target) <= at) {
                const auto loop = loops.find(target);
                if (loop == loops.end())
                    throw Refused{ "jump back" };
                for (const LoopPhi &p : loop->second.cells)
                    phi_ops[recs[p.rec].operand_first].push_back({ current, cells[p.cell] });
                for (const LoopValue &v : loop->second.values) {
                    if (v.from_label != label)
                        continue;
                    const Value &from = value(v.value_id);
                    for (uint32_t i = 0; i < v.lanes; i++)
                        phi_ops[recs[nodes[node_lists[v.first_node + i]].a].operand_first].push_back({ current, node_lists[from.first + i] });
                }
            } else {
                List<Edge> &list = edges[target];
                if (std::none_of(list.begin(), list.end(), [&](const Edge &e) { return e.block == current; }))
                    list.push_back({ label, current, cells });
            }
            blocks[current].targets.push_back(to);
        };

        spv::Op merge = spv::OpNop;
        uint32_t merge_label = 0, continue_label = 0, merge_control = 0;
        const auto keep_merge = [&] {
            if (merge == spv::OpNop)
                return;
            const uint32_t target = block_of(merge_label);
            blocks[current].merge = merge;
            blocks[current].merge_block = target;
            blocks[current].merge_control = merge_control;
            if (merge == spv::OpLoopMerge) {
                const uint32_t next = block_of(continue_label);
                blocks[current].continue_block = next;
            }
        };
        bool ended = false;
        for (uint32_t pc = order[at].second.pc; !ended; pc += w[pc] >> 16) {
            if (pc >= f.end)
                throw Refused{ "block without an end" };
            const uint32_t *x = &w[pc];
            const uint32_t n = x[0] >> 16;
            const auto op = static_cast<spv::Op>(x[0] & 0xFFFFu);
            switch (op) {
            case spv::OpPhi:
            case spv::OpLine:
            case spv::OpNoLine:
            case spv::OpNop:
                break;
            case spv::OpSelectionMerge:
                merge = op;
                merge_label = x[1];
                merge_control = x[2];
                break;
            case spv::OpLoopMerge:
                if (n > 4)
                    throw Refused{ "loop control" };
                merge = op;
                merge_label = x[1];
                continue_label = x[2];
                merge_control = x[3];
                break;
            case spv::OpBranch:
                blocks[current].end = spv::OpBranch;
                keep_merge();
                go(x[1]);
                ended = true;
                break;
            case spv::OpBranchConditional: {
                const uint32_t condition = node_lists[value(x[1]).first];
                if (is_constant(condition) && merge != spv::OpLoopMerge) {
                    // the other side is never taken
                    blocks[current].end = spv::OpBranch;
                    go(nodes[condition].a ? x[2] : x[3]);
                } else {
                    blocks[current].end = op;
                    blocks[current].condition = condition;
                    keep_merge();
                    go(x[2]);
                    go(x[3]);
                }
                ended = true;
                break;
            }
            case spv::OpSwitch:
                blocks[current].end = op;
                blocks[current].condition = node_lists[value(x[1]).first];
                keep_merge();
                go(x[2]);
                for (uint32_t i = 3; i + 1 < n; i += 2) {
                    blocks[current].literals.push_back(x[i]);
                    go(x[i + 1]);
                }
                ended = true;
                break;
            case spv::OpKill:
            case spv::OpTerminateInvocation:
            case spv::OpUnreachable:
                blocks[current].end = op;
                ended = true;
                break;
            case spv::OpReturn:
            case spv::OpReturnValue:
                if (return_block != none)
                    throw Refused{ "two returns" };
                if (op == spv::OpReturnValue && result)
                    *result = value(x[1]);
                return_block = current;
                return_cells = cells;
                ended = true;
                break;
            case spv::OpFunctionCall: {
                const auto callee = functions.find(x[3]);
                if (callee == functions.end() || callee->second.parameters.size() != n - 4)
                    throw Refused{ "call" };
                for (uint32_t i = 4; i < n; i++)
                    values[callee->second.parameters[i - 4]] = value(x[i]);
                Value returns;
                walk(callee->second, &returns);
                if (blocks[current].end != spv::OpNop)
                    throw Refused{ "a call that does not come back" };
                if (type(x[1]).op != spv::OpTypeVoid)
                    values[x[2]] = returns;
                break;
            }
            default:
                instruction(op, x, n);
                break;
            }
        }
    }
    if (return_block == none)
        throw Refused{ "no return" };
    current = return_block;
    cells = std::move(return_cells);
    for (const auto &[label, index] : wanted) {
        blocks[index].end = spv::OpUnreachable;
        sequence.push_back(index);
        // stands nowhere: nothing is looked up from here
        blocks[index].dominator = 0;
        blocks[index].depth = 1;
    }
    // a loop whose end is never reached would need another shape
    for (const Block &b : blocks)
        if (b.merge == spv::OpLoopMerge && wanted.size())
            for (const auto &[label, index] : wanted)
                if (index == b.continue_block)
                    throw Refused{ "loop without a way back" };
}

// Is a register a float of an array of vectors in memory nobody writes to? Then the load it came with, and which float of the array it is
bool Simplifier::copied_from(const uint32_t node, uint32_t &load, int32_t &place) const {
    const Node &n = nodes[node];
    if (n.kind != N_COMP || writes_memory)
        return false;
    const Rec &r = recs[n.a];
    if (r.kind != R_PLAIN || r.op != spv::OpLoad || r.lanes != 4 || scalar_of(r.type) != type_f32 || operands[r.operand_first].value.kind != V_OPAQUE)
        return false;
    const Rec &chain = recs[operands[r.operand_first].value.first];
    if ((chain.op != spv::OpAccessChain && chain.op != spv::OpInBoundsAccessChain) || chain.operand_count < 2)
        return false;
    const uint32_t storage = type(chain.type).storage;
    if (storage != spv::StorageClassUniform && storage != spv::StorageClassStorageBuffer && storage != spv::StorageClassPhysicalStorageBuffer)
        return false;
    const auto constant_operand = [&](const uint32_t i, uint32_t &number) {
        const Value &v = operands[chain.operand_first + i].value;
        if (v.kind != V_LANES || v.count != 1 || !is_constant(node_lists[v.first]))
            return false;
        number = nodes[node_lists[v.first]].a;
        return true;
    };
    uint32_t held = type(operands[chain.operand_first].value.type).elem;
    for (uint32_t i = 1; i + 1 < chain.operand_count; i++) {
        uint32_t member = 0;
        if (type(held).op != spv::OpTypeStruct)
            held = type(held).elem;
        else if (constant_operand(i, member) && member < type(held).members.size())
            held = type(held).members[member];
        else
            return false;
    }
    const spv::Op array = type(held).op;
    uint32_t row = 0;
    if ((array != spv::OpTypeArray && array != spv::OpTypeRuntimeArray) || !constant_operand(chain.operand_count - 1, row) || row > 0xFFFFFFu)
        return false;
    load = n.a;
    place = static_cast<int32_t>(row * 4 + n.b);
    return true;
}

// Do two loads copied_from() accepts read from one array?
bool Simplifier::same_array(const uint32_t load_a, const uint32_t load_b) const {
    if (load_a == load_b)
        return true;
    const Rec &a = recs[operands[recs[load_a].operand_first].value.first], &b = recs[operands[recs[load_b].operand_first].value.first];
    if (a.type != b.type || a.operand_count != b.operand_count)
        return false;
    for (uint32_t i = 0; i + 1 < a.operand_count; i++) {
        const Value &x = operands[a.operand_first + i].value, &y = operands[b.operand_first + i].value;
        if (x.kind != y.kind || x.count != y.count)
            return false;
        if (x.kind != V_LANES && x.first != y.first)
            return false;
        for (uint32_t k = 0; x.kind == V_LANES && k < x.count; k++)
            if (node_lists[x.first + k] != node_lists[y.first + k])
                return false;
    }
    return true;
}

// A row of an array of registers at a computed place, without the array. A program that fills an array and then reads it at a computed place
// needs real memory for every vertex, and the driver of the Mali takes twice as long for it. But what is in the array is known: constants,
// a copy of a uniform buffer, and a few rows that were worked out. The row is read from where it came from.
Value Simplifier::pick_row(const Pick &p, const uint32_t result_type) {
    constexpr uint32_t COST_LIMIT = 96; // selections; with more of them the memory is cheaper
    if (!type_u32 || !glsl || lanes_of(result_type) != 4)
        throw KeepInMemory{ p.variable };
    const int32_t floats = static_cast<int32_t>(p.rows * 4);
    const auto cell = [&](const int32_t i) { return cells[p.cells + i]; };

    // the parts that are copies
    List<Copied> parts;
    List<uint32_t> load_of(floats, none);
    List<int32_t> shift_of(floats, 0);
    for (int32_t i = 0; i < floats; i++) {
        uint32_t load = 0;
        int32_t place = 0;
        if (!copied_from(cell(i), load, place))
            continue;
        load_of[i] = load;
        shift_of[i] = place - i;
        const auto part = std::find_if(parts.begin(), parts.end(), [&](const Copied &c) { return c.shift == place - i && same_array(c.load, load); });
        if (part == parts.end()) {
            parts.push_back({ load, place - i, i, i, 1 });
        } else {
            part->high = i;
            part->hits++;
        }
    }
    std::erase_if(parts, [](const Copied &c) { return c.hits < 8 || c.hits * 4 < static_cast<uint32_t>(c.high - c.low + 1) * 3; });

    // what the parts do not give
    const auto part_at = [&](const int32_t i) {
        uint32_t found = none;
        for (uint32_t k = 0; k < parts.size(); k++)
            if (i >= parts[k].low && i <= parts[k].high)
                found = k; // the later one is chosen last
        return found;
    };
    List<uint32_t> fixed(floats, constant(0, 32));
    List<uint32_t> worked_out; // rows
    List<uint8_t> single(floats, 0);
    for (int32_t i = 0; i < floats; i++) {
        const uint32_t part = part_at(i);
        if (part != none && load_of[i] != none && shift_of[i] == parts[part].shift && same_array(load_of[i], parts[part].load))
            continue;
        if (part == none && is_constant(cell(i))) {
            fixed[i] = cell(i);
            continue;
        }
        single[i] = 1;
        if (worked_out.empty() || worked_out.back() != static_cast<uint32_t>(i) / 4)
            worked_out.push_back(static_cast<uint32_t>(i) / 4);
    }
    pick_cost += static_cast<uint32_t>(worked_out.size() + parts.size() * 2);
    if (pick_cost > COST_LIMIT)
        throw KeepInMemory{ p.variable };

    const uint32_t vec4_u32 = vector_type(type_u32, 4), vec4_bool = vector_type(type_bool, 4);
    const auto number = [&](const uint32_t v) {
        const uint32_t node = constant(v, 32);
        return lanes_value(type_u32, { &node, 1 });
    };
    const auto op2 = [&](const spv::Op op, const uint32_t type_id, const Value &a, const Value &b) {
        const Value args[] = { a, b };
        return lane_op(op, 0, type_id, args, 0);
    };
    const auto at_most = [&](const Value &a, const uint32_t limit) {
        const Value args[] = { a, number(limit) };
        return lane_op(spv::OpExtInst, GLSLstd450UMin, type_u32, args, 0);
    };
    Value row = p.index;
    row.type = type_u32;

    // the constants
    Value result{};
    const bool one_value = [&] {
        for (int32_t i = 4; i < floats; i++)
            if (fixed[i] != fixed[i & 3])
                return false;
        return true;
    }();
    if (one_value) {
        result = lanes_value(result_type, std::span(fixed).first(4));
    } else {
        uint32_t &variable = constant_arrays[fixed];
        uint32_t pointer = none; // the type of the variable
        for (uint32_t pc = 5; pc < declarations_end; pc += w[pc] >> 16)
            if ((w[pc] & 0xFFFFu) == spv::OpVariable && w[pc + 2] == p.variable)
                pointer = w[pc + 1];
        if (!variable) {
            const uint32_t array = type(pointer).elem;
            List<uint32_t> rows;
            for (int32_t i = 0; i < floats; i += 4) {
                List<uint32_t> four;
                for (int32_t k = 0; k < 4; k++)
                    four.push_back(constant_id(fixed[i + k], type_f32));
                rows.push_back(declare(spv::OpConstantComposite, result_type, std::move(four)));
            }
            const uint32_t content = declare(spv::OpConstantComposite, array, std::move(rows));
            variable = new_id();
            put(new_declarations, spv::OpVariable, { pointer, variable, spv::StorageClassPrivate, content });
        }
        const Value chain = plain_op(spv::OpAccessChain, p.pointer_type, { { false, 0, { V_ID, pointer, variable, 0 } }, { false, 0, at_most(row, p.rows - 1) } }, S_PURE, 0);
        result = plain_op(spv::OpLoad, result_type, { { false, 0, chain } }, S_PURE, 0);
    }

    // the copies
    for (const Copied &c : parts) {
        const auto floor4 = [](const int32_t v) { return v >> 2; };
        const int32_t first_row = floor4(c.low + c.shift), last_row = floor4(c.high + c.shift);
        const auto vector_at = [&](const int32_t beside) {
            // row + beside, kept within the rows that are there
            const Value from_first = op2(spv::OpIAdd, type_u32, row, number(static_cast<uint32_t>(beside - first_row)));
            const Value place = op2(spv::OpIAdd, type_u32, at_most(from_first, static_cast<uint32_t>(last_row - first_row)), number(static_cast<uint32_t>(first_row)));
            const Rec load = recs[c.load];
            const Rec chain = recs[operands[load.operand_first].value.first];
            List<Operand> way(operands.begin() + chain.operand_first, operands.begin() + chain.operand_first + chain.operand_count);
            way.back().value = place;
            List<Operand> from(operands.begin() + load.operand_first, operands.begin() + load.operand_first + load.operand_count);
            from[0].value = plain_op(chain.op, chain.type, std::move(way), S_PURE, 0);
            return lanes(plain_op(spv::OpLoad, result_type, std::move(from), S_PURE, 0));
        };
        List<uint32_t> got, lowest, count;
        for (int32_t lane = 0; lane < 4; lane++) {
            got.push_back(vector_at(floor4(lane + c.shift))[(lane + c.shift) & 3]);
            const int32_t from = floor4(c.low - lane + 3), to = floor4(c.high - lane);
            lowest.push_back(constant(static_cast<uint32_t>(from), 32));
            count.push_back(constant(static_cast<uint32_t>(std::max(to - from + 1, 0)), 32));
        }
        const Value copy = lanes_value(result_type, got);
        if (c.low == 0 && c.high == floats - 1) {
            result = copy;
            continue;
        }
        const Value behind = op2(spv::OpISub, vec4_u32, row, lanes_value(vec4_u32, lowest));
        const Value args[] = { op2(spv::OpULessThan, vec4_bool, behind, lanes_value(vec4_u32, count)), copy, result };
        result = lane_op(spv::OpSelect, 0, result_type, args, 0);
    }

    // the rows that were worked out
    for (const uint32_t r : worked_out) {
        const Value here = op2(spv::OpIEqual, type_bool, row, number(r));
        List<uint32_t> list = lanes(result);
        for (uint32_t lane = 0; lane < 4; lane++)
            if (single[r * 4 + lane])
                list[lane] = cell(static_cast<int32_t>(r * 4 + lane));
        const Value args[] = { here, lanes_value(result_type, list), result };
        result = lane_op(spv::OpSelect, 0, result_type, args, 0);
    }
    return result;
}

void Simplifier::instruction(const spv::Op op, const uint32_t *x, const uint32_t n) {
    const auto id = [&](const uint32_t i) { return Operand{ false, 0, value(x[i]) }; };
    const auto literal = [&](const uint32_t i) { return Operand{ true, x[i], {} }; };
    const auto flag = [&] { return flags[x[2]]; };

    switch (op) {
    case spv::OpVariable: {
        // a local variable starts anew with every call
        const Value &v = value(x[2]);
        std::copy_n(initial_cells.begin() + v.first, v.count, cells.begin() + v.first);
        return;
    }
    case spv::OpUndef:
        if (!has_lanes(x[1]) || !cells_of(x[1]))
            throw Refused{ "undefined value" };
        values[x[2]] = lanes_value(x[1], List<uint32_t>(lanes_of(x[1]), constant(0, cell_width(x[1]))));
        return;
    case spv::OpCopyObject:
        values[x[2]] = value(x[3]);
        return;

    case spv::OpAccessChain:
    case spv::OpInBoundsAccessChain: {
        const Value base = value(x[3]);
        if (base.kind == V_CELLS) {
            Value v = base;
            for (uint32_t i = 4; i < n; i++) {
                const Type &t = type(v.type);
                const uint32_t node = lanes(value(x[i]))[0];
                const uint32_t index = nodes[node].a;
                if (!is_constant(node) && n == 5 && t.op == spv::OpTypeArray) {
                    picks.push_back({ x[3], v.first, t.count, x[1], value(x[i]) });
                    values[x[2]] = { V_PICK, t.elem, static_cast<uint32_t>(picks.size()) - 1, 0 };
                    return;
                }
                if (!is_constant(node) || index >= t.count)
                    throw Refused{ "index" };
                v.type = t.elem;
                v.count = cells_of(t.elem);
                v.first += index * v.count;
            }
            values[x[2]] = v;
            return;
        }
        List<Operand> list;
        for (uint32_t i = 3; i < n; i++)
            list.push_back(id(i));
        values[x[2]] = plain_op(op, x[1], std::move(list), S_PURE, 0);
        return;
    }
    case spv::OpLoad: {
        const Value from = value(x[3]);
        if (from.kind == V_CELLS) {
            if (from.count != cells_of(x[1]) || !has_lanes(x[1]))
                throw Refused{ "load" };
            values[x[2]] = lanes_value(x[1], List<uint32_t>(cells.begin() + from.first, cells.begin() + from.first + from.count));
            return;
        }
        if (from.kind == V_PICK) {
            const Pick p = picks[from.first];
            values[x[2]] = pick_row(p, x[1]);
            return;
        }
        if (n > 4 && (x[4] & spv::MemoryAccessVolatileMask))
            throw Refused{ "volatile" };
        List<Operand> list{ id(3) };
        for (uint32_t i = 4; i < n; i++)
            list.push_back(literal(i));
        const uint32_t storage = type(from.type).storage;
        const bool fixed = storage == spv::StorageClassInput || storage == spv::StorageClassUniformConstant || storage == spv::StorageClassPushConstant
            || ((storage == spv::StorageClassUniform || storage == spv::StorageClassStorageBuffer || storage == spv::StorageClassPhysicalStorageBuffer) && !writes_memory);
        values[x[2]] = plain_op(op, x[1], std::move(list), fixed ? S_PURE : S_READ, flag());
        if (from.kind == V_ID && (flags[from.first] & F_BOUNDED) && values[x[2]].kind == V_OPAQUE)
            recs[values[x[2]].first].ext = flags[from.first] & F_UNIT ? 2 : 1; // an image with bounded texels
        if (from.kind == V_ID && (flags[from.first] & F_BOUNDED) && values[x[2]].kind == V_LANES)
            for (uint32_t i = 0; i < values[x[2]].count; i++) {
                // the interpolation may leave the range by its rounding
                Node &node = nodes[node_lists[values[x[2]].first + i]];
                node.low = -0.125f;
                node.high = 1.125f;
            }
        return;
    }
    case spv::OpStore: {
        const Value to = value(x[1]);
        const Value from = value(x[2]);
        if (to.kind == V_CELLS) {
            if (from.kind != V_LANES || from.count != to.count)
                throw Refused{ "store" };
            std::copy_n(node_lists.begin() + from.first, to.count, cells.begin() + to.first);
            return;
        }
        List<Operand> list{ id(1), id(2) };
        for (uint32_t i = 3; i < n; i++)
            list.push_back(literal(i));
        plain_op(op, 0, std::move(list), S_EFFECT, 0);
        return;
    }

    case spv::OpBitcast: {
        const Value from = value(x[3]);
        if (from.kind == V_LANES && has_lanes(x[1])) {
            const uint32_t have = type(scalar_of(from.type)).width, want = type(scalar_of(x[1])).width;
            const List<uint32_t> in = lanes(from);
            if (have == want) {
                values[x[2]] = lanes_value(x[1], in);
                return;
            }
            List<uint32_t> list;
            if (have == 32 && want == 16) {
                for (const uint32_t word : in) {
                    list.push_back(half_of(word, 0));
                    list.push_back(half_of(word, 1));
                }
                values[x[2]] = lanes_value(x[1], list);
                return;
            }
            if (have == 16 && want == 32) {
                for (uint32_t i = 0; i + 1 < in.size(); i += 2)
                    list.push_back(pair_of(in[i], in[i + 1]));
                values[x[2]] = lanes_value(x[1], list);
                return;
            }
        }
        values[x[2]] = plain_op(op, x[1], { id(3) }, S_PURE, 0);
        return;
    }
    case spv::OpCompositeConstruct: {
        if (type(x[1]).op == spv::OpTypeVector) {
            List<uint32_t> list;
            for (uint32_t i = 3; i < n; i++) {
                const List<uint32_t> part = lanes(value(x[i]));
                list.insert(list.end(), part.begin(), part.end());
            }
            if (list.size() != type(x[1]).count)
                throw Refused{ "construct" };
            values[x[2]] = lanes_value(x[1], list);
            return;
        }
        List<Operand> list;
        for (uint32_t i = 3; i < n; i++)
            list.push_back(id(i));
        values[x[2]] = plain_op(op, x[1], std::move(list), S_PURE, 0);
        return;
    }
    case spv::OpCompositeExtract: {
        const Value from = value(x[3]);
        if (from.kind == V_LANES) {
            // a scalar out of a vector, or out of a constant array of anything
            uint32_t t = from.type, first = 0;
            for (uint32_t i = 4; i < n; i++) {
                const Type &ty = type(t);
                if ((ty.op != spv::OpTypeVector && ty.op != spv::OpTypeArray) || x[i] >= ty.count)
                    throw Refused{ "extract" };
                t = ty.elem;
                first += x[i] * cells_of(t);
            }
            const List<uint32_t> in = lanes(from);
            const uint32_t count = std::max(cells_of(t), 1u);
            values[x[2]] = lanes_value(x[1], std::span(in).subspan(first, count));
            return;
        }
        List<Operand> list{ id(3) };
        for (uint32_t i = 4; i < n; i++)
            list.push_back(literal(i));
        values[x[2]] = plain_op(op, x[1], std::move(list), S_PURE, flag());
        return;
    }
    case spv::OpCompositeInsert: {
        if (type(x[1]).op != spv::OpTypeVector || n != 6)
            throw Refused{ "insert" };
        List<uint32_t> list = lanes(value(x[4]));
        list.at(x[5]) = lanes(value(x[3]))[0];
        values[x[2]] = lanes_value(x[1], list);
        return;
    }
    case spv::OpVectorShuffle: {
        List<uint32_t> from = lanes(value(x[3]));
        const List<uint32_t> second = lanes(value(x[4]));
        from.insert(from.end(), second.begin(), second.end());
        List<uint32_t> list;
        for (uint32_t i = 5; i < n; i++)
            list.push_back(x[i] == none ? constant(0, nodes[from[0]].width) : from.at(x[i]));
        values[x[2]] = lanes_value(x[1], list);
        return;
    }
    case spv::OpVectorExtractDynamic: {
        const uint32_t index = lanes(value(x[4]))[0];
        if (is_constant(index)) {
            const uint32_t node = lanes(value(x[3])).at(nodes[index].a);
            values[x[2]] = lanes_value(x[1], { &node, 1 });
            return;
        }
        values[x[2]] = plain_op(op, x[1], { id(3), id(4) }, S_PURE, flag());
        return;
    }
    case spv::OpVectorInsertDynamic: {
        const uint32_t index = lanes(value(x[5]))[0];
        if (is_constant(index)) {
            List<uint32_t> list = lanes(value(x[3]));
            list.at(nodes[index].a) = lanes(value(x[4]))[0];
            values[x[2]] = lanes_value(x[1], list);
            return;
        }
        values[x[2]] = plain_op(op, x[1], { id(3), id(4), id(5) }, S_PURE, flag());
        return;
    }

    case spv::OpSelect: {
        const Value args[3] = { value(x[3]), value(x[4]), value(x[5]) };
        if (args[1].kind != V_LANES || args[2].kind != V_LANES)
            throw Refused{ "select of a pointer" };
        if (is_rounding_target(lanes(args[0])[0])) {
            List<uint32_t> exact = lanes(args[1]);
            for (uint32_t &lane : exact)
                lane = before_limits(before_rounding(lane));
            const Value arms[3] = { args[0], lanes_value(args[1].type, exact), args[2] };
            values[x[2]] = lane_op(op, 0, x[1], arms, flag());
            return;
        }
        values[x[2]] = lane_op(op, 0, x[1], args, flag());
        return;
    }
    case spv::OpDot: {
        // The programs give every product four lanes: (v, 0) . (v, 1). In the square of a vector the lane that is 0 adds nothing
        // (elsewhere it decides the sign of a zero).
        const Value a = value(x[3]), b = value(x[4]);
        if (a.kind != V_LANES || b.kind != V_LANES)
            break;
        const List<uint32_t> list_a = lanes(a), list_b = lanes(b);
        List<uint32_t> kept_a, kept_b;
        bool square = list_a.size() == list_b.size();
        for (uint32_t i = 0; square && i < list_a.size(); i++) {
            const uint32_t p = list_a[i], q = list_b[i];
            const auto finite = [&](const uint32_t node) { return is_constant(node) && std::isfinite(nodes[node].low); };
            if (finite(p) && finite(q) && (nodes[p].low == 0.0f || nodes[q].low == 0.0f))
                continue;
            square = p == q;
            kept_a.push_back(p);
            kept_b.push_back(q);
        }
        if (!square || kept_a.size() < 2 || kept_a.size() == list_a.size())
            break;
        const uint32_t kept_type = vector_type(scalar_of(a.type), static_cast<uint32_t>(kept_a.size()));
        values[x[2]] = plain_op(op, x[1], { Operand{ false, 0, lanes_value(kept_type, kept_a) }, Operand{ false, 0, lanes_value(kept_type, kept_b) } }, S_PURE, flag());
        return;
    }
    case spv::OpVectorTimesScalar: {
        const Value args[2] = { value(x[3]), value(x[4]) };
        values[x[2]] = lane_op(spv::OpFMul, 0, x[1], args, flag());
        return;
    }
    case spv::OpIAddCarry: {
        const uint32_t a = lanes(value(x[3]))[0], b = lanes(value(x[4]))[0];
        if (value(x[3]).count == 1 && (is_constant(a, 0) || is_constant(b, 0))) {
            const uint32_t list[2] = { is_constant(a, 0) ? b : a, constant(0, 32) };
            // extracted by the members of the structure
            values[x[2]] = lanes_value(vector_type(scalar_of(value(x[3]).type), 2), list);
            return;
        }
        break;
    }

    case spv::OpExtInst: {
        if (x[3] != glsl)
            throw Refused{ "extended instruction set" };
        if (is_lane_ext(x[4])) {
            List<Value> args;
            for (uint32_t i = 5; i < n; i++)
                args.push_back(value(x[i]));
            values[x[2]] = lane_op(op, x[4], x[1], args, flag());
            return;
        }
        List<Operand> list{ { true, x[3], {} }, literal(4) };
        for (uint32_t i = 5; i < n; i++)
            list.push_back(id(i));
        const bool interpolates = x[4] >= GLSLstd450InterpolateAtCentroid && x[4] <= GLSLstd450InterpolateAtOffset;
        if (x[4] == GLSLstd450Modf || x[4] == GLSLstd450Frexp)
            throw Refused{ "a result through a pointer" };
        values[x[2]] = plain_op(op, x[1], std::move(list), interpolates ? S_READ : S_PURE, flag());
        return;
    }

    case spv::OpImageSampleImplicitLod:
    case spv::OpImageSampleExplicitLod:
    case spv::OpImageSampleDrefImplicitLod:
    case spv::OpImageSampleDrefExplicitLod:
    case spv::OpImageSampleProjImplicitLod:
    case spv::OpImageSampleProjExplicitLod:
    case spv::OpImageSampleProjDrefImplicitLod:
    case spv::OpImageSampleProjDrefExplicitLod:
    case spv::OpImageFetch:
    case spv::OpImageGather:
    case spv::OpImageDrefGather:
    case spv::OpImageRead: {
        uint32_t fixed = 5; // where the image operands begin
        switch (op) {
        case spv::OpImageSampleDrefImplicitLod:
        case spv::OpImageSampleDrefExplicitLod:
        case spv::OpImageSampleProjDrefImplicitLod:
        case spv::OpImageSampleProjDrefExplicitLod:
        case spv::OpImageGather:
        case spv::OpImageDrefGather:
            fixed = 6;
            break;
        default:
            break;
        }
        List<Operand> list;
        for (uint32_t i = 3; i < n; i++)
            list.push_back(i == fixed ? literal(i) : id(i));
        const Value image = value(x[3]);
        const Value v = plain_op(op, x[1], std::move(list), op == spv::OpImageSampleExplicitLod || op == spv::OpImageFetch ? S_PURE : S_READ, flag());
        if (image.kind == V_OPAQUE && recs[image.first].op == spv::OpLoad && recs[image.first].ext != 0) {
            const bool unit = recs[image.first].ext == 2;
            for (uint32_t i = 0; i < v.count; i++) {
                Node &node = nodes[node_lists[v.first + i]];
                node.low = unit ? 0.0f : -options.texture_limit;
                node.high = unit ? 1.0f : options.texture_limit;
            }
        }
        values[x[2]] = v;
        return;
    }
    case spv::OpImageWrite: {
        List<Operand> list{ id(1), id(2), id(3) };
        for (uint32_t i = 4; i < n; i++)
            list.push_back(i == 4 ? literal(i) : id(i));
        plain_op(op, 0, std::move(list), S_EFFECT, 0);
        return;
    }
    default:
        break;
    }

    if (op == spv::OpBitFieldSExtract && has_lanes(x[1]) && lanes_of(x[1]) == 1 && type(scalar_of(x[1])).width == 32) {
        const uint32_t offset = lanes(value(x[4]))[0], count = lanes(value(x[5]))[0];
        if (is_constant(offset) && is_constant(count) && nodes[count].a > 0 && nodes[count].a < 32 && nodes[offset].a <= 32 - nodes[count].a) {
            uint32_t word = lanes(value(x[3]))[0], place = nodes[offset].a;
            while (follow_bits(word, place, nodes[count].a)) {
            }
            const int64_t numbers = int64_t{ 1 } << nodes[count].a;
            if (const Whole range = whole(word); place == 0 && range.low >= -numbers / 2 && range.high < numbers / 2) {
                values[x[2]] = lanes_value(x[1], { &word, 1 });
                return;
            }
        }
    }
    if ((op == spv::OpBitFieldInsert || op == spv::OpBitFieldUExtract) && has_lanes(x[1]) && type(scalar_of(x[1])).width == 32) {
        const uint32_t operands_here = op == spv::OpBitFieldInsert ? 4 : 3;
        const uint32_t offset = lanes(value(x[1 + operands_here]))[0], count = lanes(value(x[2 + operands_here]))[0];
        if (is_constant(offset) && is_constant(count) && nodes[count].a > 0 && nodes[offset].a < 32 && nodes[count].a <= 32 - nodes[offset].a) {
            const List<uint32_t> base = lanes(value(x[3]));
            const List<uint32_t> insert = op == spv::OpBitFieldInsert ? lanes(value(x[4])) : List<uint32_t>{};
            List<uint32_t> list(base.size());
            bool folded = true;
            for (size_t i = 0; i < base.size() && folded; i++) {
                uint32_t word = base[i], place = nodes[offset].a;
                list[i] = insert.empty() ? extract_bits(word, place, nodes[count].a) : insert_bits(base[i], insert[i], nodes[offset].a, nodes[count].a);
                folded = list[i] != none;
            }
            if (folded) {
                values[x[2]] = lanes_value(x[1], list);
                return;
            }
            if (insert.empty() && base.size() == 1) {
                // straight out of the word the bits were in first
                uint32_t word = base[0], place = nodes[offset].a;
                extract_bits(word, place, nodes[count].a);
                if (word != base[0]) {
                    const Value size = value(x[5]);
                    const uint32_t from = word, at = constant(place, 32);
                    const Value taken = lanes_value(x[1], { &from, 1 });
                    const Value where = lanes_value(value(x[4]).type, { &at, 1 });
                    values[x[2]] = plain_op(op, x[1], { Operand{ false, 0, taken }, Operand{ false, 0, where }, Operand{ false, 0, size } }, S_PURE, flag());
                    return;
                }
            }
        }
    }

    const Shape shape = shape_of(op);
    if (shape == S_LANES) {
        List<Value> args;
        for (uint32_t i = 3; i < n; i++)
            args.push_back(value(x[i]));
        if (type(scalar_of(args[0].type)).width <= 32 && type(scalar_of(x[1])).width <= 32) {
            values[x[2]] = lane_op(op, 0, x[1], args, flag());
            return;
        }
    }
    if (shape == S_UNKNOWN)
        throw Refused{ "instruction" };
    if (shape == S_EFFECT) {
        if (n != 1)
            throw Refused{ "effect with operands" };
        plain_op(op, 0, {}, S_EFFECT, 0);
        return;
    }
    List<Operand> list;
    for (uint32_t i = 3; i < n; i++)
        list.push_back(id(i));
    values[x[2]] = plain_op(op, x[1], std::move(list), shape == S_LANES ? S_PURE : shape, flag());
}

// The saturation of a half makes the largest half of an infinity. Where nothing that uses the value can tell the two apart (it is clamped
// to a smaller range, or compared with something smaller) the saturation goes. Followed from the uses back to the values, for both signs.
void Simplifier::drop_unseen_saturation() {
    enum : uint8_t { UPPER = 1,
        LOWER = 2,
        BOTH = 3 };
    List<uint8_t> seen(nodes.size(), 0);
    const auto see = [&](auto &self, const uint32_t node, const uint8_t what) -> void {
        if (!what)
            return;
        const Node &n = nodes[node];
        const bool first = seen[node] == 0;
        seen[node] |= what;
        if (!first)
            return;
        if (n.kind == N_HALF || n.kind == N_PAIR)
            self(self, n.a, BOTH);
        if (n.kind == N_PAIR)
            self(self, n.b, BOTH);
    };
    const auto see_value = [&](const Value &v) {
        if (v.kind == V_LANES)
            for (uint32_t i = 0; i < v.count; i++)
                see(see, node_lists[v.first + i], BOTH);
    };
    for (const Block &b : blocks) {
        if (b.condition != none)
            see(see, b.condition, BOTH);
        for (const uint32_t phi : b.phis)
            for (const PhiOp &o : phi_ops[recs[phi].operand_first])
                see(see, o.node, BOTH);
    }
    // what is smaller than the largest half in magnitude on that side cannot tell it from an infinity
    const auto below = [&](const uint32_t node) { return nodes[node].high < half_largest; };
    const auto above = [&](const uint32_t node) { return nodes[node].low > -half_largest; };

    // a record uses only what was recorded before it
    List<List<uint32_t>> lane_nodes(recs.size());
    for (uint32_t i = 0; i < nodes.size(); i++) {
        const Node &n = nodes[i];
        if (n.kind != N_COMP || recs[n.a].kind != R_LANES)
            continue;
        lane_nodes[n.a].resize(recs[n.a].lanes, none);
        lane_nodes[n.a][n.b] = i;
    }
    for (uint32_t index = static_cast<uint32_t>(recs.size()); index-- > 0;) {
        const Rec &r = recs[index];
        if (r.kind == R_PLAIN) {
            for (uint32_t i = 0; i < r.operand_count; i++)
                if (!operands[r.operand_first + i].literal)
                    see_value(operands[r.operand_first + i].value);
            continue;
        }
        if (r.kind != R_LANES)
            continue;
        for (uint32_t lane = 0; lane < r.lanes; lane++) {
            const uint8_t what = seen[lane_nodes[index][lane]];
            if (!what)
                continue;
            uint32_t a[3] = { none, none, none };
            uint8_t s[3] = { BOTH, BOTH, BOTH };
            for (uint32_t i = 0; i < r.operand_count; i++)
                a[i] = operand(r, i, lane);
            const auto lower = static_cast<uint8_t>(what & LOWER), upper = static_cast<uint8_t>(what & UPPER);
            switch (r.op) {
            case spv::OpSelect:
                s[1] = s[2] = what;
                break;
            case spv::OpFConvert:
                s[0] = what;
                break;
            case spv::OpFNegate:
                s[0] = static_cast<uint8_t>((lower ? UPPER : 0) | (upper ? LOWER : 0));
                break;
            case spv::OpFOrdGreaterThan:
            case spv::OpFOrdGreaterThanEqual:
            case spv::OpFOrdLessThan:
            case spv::OpFOrdLessThanEqual:
            case spv::OpFOrdEqual:
            case spv::OpFOrdNotEqual:
            case spv::OpFUnordGreaterThan:
            case spv::OpFUnordGreaterThanEqual:
            case spv::OpFUnordLessThan:
            case spv::OpFUnordLessThanEqual:
            case spv::OpFUnordEqual:
            case spv::OpFUnordNotEqual:
                for (uint32_t i = 0; i < 2; i++)
                    s[i] = static_cast<uint8_t>((below(a[1 - i]) ? 0 : UPPER) | (above(a[1 - i]) ? 0 : LOWER));
                break;
            case spv::OpExtInst:
                switch (r.ext) {
                case GLSLstd450FMin:
                case GLSLstd450NMin:
                    for (uint32_t i = 0; i < 2; i++)
                        s[i] = static_cast<uint8_t>(below(a[1 - i]) ? lower : what);
                    break;
                case GLSLstd450FMax:
                case GLSLstd450NMax:
                    for (uint32_t i = 0; i < 2; i++)
                        s[i] = static_cast<uint8_t>(above(a[1 - i]) ? upper : what);
                    break;
                case GLSLstd450FClamp:
                case GLSLstd450NClamp:
                    s[0] = static_cast<uint8_t>((below(a[2]) ? 0 : upper) | (above(a[1]) ? 0 : lower));
                    break;
                default:
                    break;
                }
                break;
            default:
                break;
            }
            for (uint32_t i = 0; i < r.operand_count; i++)
                see(see, a[i], s[i]);
        }
    }

    // v > largest ? largest : v, whose upper side nobody sees, is v; the same with the lower one
    List<uint32_t> instead(nodes.size());
    for (uint32_t i = 0; i < nodes.size(); i++) {
        instead[i] = i;
        const Rec *r = nodes[i].width == 16 ? source(i, spv::OpSelect) : nullptr;
        if (!r)
            continue;
        const uint32_t lane = nodes[i].b;
        const uint32_t test = operand(*r, 0, lane), limit = operand(*r, 1, lane), v = operand(*r, 2, lane);
        const bool upper = is_constant(limit, 0x7BFF);
        const Rec *compare = upper ? source(test, spv::OpFOrdGreaterThan) : is_constant(limit, 0xFBFF) ? source(test, spv::OpFOrdLessThan)
                                                                                                         : nullptr;
        if (compare && operand(*compare, 0, nodes[test].b) == v && operand(*compare, 1, nodes[test].b) == limit && !(seen[i] & (upper ? UPPER : LOWER)))
            instead[i] = instead[v]; // v was made before
    }
    for (uint32_t &node : node_lists)
        node = instead[node];
    for (Node &n : nodes)
        if (n.kind == N_PAIR) {
            n.a = instead[n.a];
            n.b = instead[n.b];
        }
}

// Two detours that the other rules still had to see:
// - float(uint(round(v))) is round(v) without the sign of a zero;
// - the old colour in steps of a byte. A target that rounds the colours by itself holds nothing else, so there it is the colour as it was read.
void Simplifier::drop_empty_steps() {
    uint32_t target = none;
    List<uint32_t> divided(recs.size(), none); // the node of the first lane
    for (uint32_t i = 0; i < nodes.size(); i++) {
        if (is_rounding_target(i))
            target = i;
        const Node &n = nodes[i];
        if (n.kind == N_COMP && n.b == 0 && n.width == 32 && recs[n.a].kind == R_LANES && recs[n.a].op == spv::OpFDiv)
            divided[n.a] = i;
    }
    const auto put_list = [&](const List<uint32_t> &list) {
        const auto first = static_cast<uint32_t>(node_lists.size());
        node_lists.insert(node_lists.end(), list.begin(), list.end());
        return first;
    };
    const auto count = static_cast<uint32_t>(recs.size());
    // the colours first: they are known by the conversions
    for (uint32_t index = 0; target != none && index < count; index++) {
        if (divided[index] == none)
            continue;
        const Rec r = recs[index];
        List<uint32_t> list(r.lanes, target);
        for (uint32_t lane = 0; lane < r.lanes && !list.empty(); lane++) {
            const uint32_t node = intern(Node{ N_COMP, 32, index, lane });
            const uint32_t limited = before_rounding(node);
            const Rec *clamp = limited != node ? source(limited, spv::OpExtInst) : nullptr;
            const uint32_t colour = clamp && (clamp->ext == GLSLstd450FClamp || clamp->ext == GLSLstd450NClamp) ? operand(*clamp, 0, nodes[limited].b) : none;
            if (colour != none && is_old_colour(colour))
                list.push_back(colour);
            else
                list.clear();
        }
        if (list.empty())
            continue;
        // the division goes to a record of its own right before this one, which becomes the choice between the two
        const auto division = static_cast<uint32_t>(recs.size());
        recs.push_back(r);
        List<uint32_t> &order = blocks[r.block].recs;
        order.insert(std::find(order.begin(), order.end(), index), division);
        for (uint32_t lane = 0; lane < r.lanes; lane++)
            list.push_back(intern(Node{ N_COMP, 32, division, lane, 0.0f, 1.001f }));
        Rec &choice = recs[index];
        choice.op = spv::OpSelect;
        choice.relaxed = choice.no_contraction = false;
        choice.operand_count = 3;
        choice.operand_first = put_list(list);
        choice.operand_types[0] = recs[nodes[target].a].type;
        choice.operand_types[1] = choice.operand_types[2] = r.type;
    }
    for (uint32_t index = 0; index < count; index++) {
        const Rec r = recs[index];
        if (r.kind != R_LANES || r.op != spv::OpConvertUToF || type(r.type).width != 32)
            continue;
        List<uint32_t> list;
        for (uint32_t lane = 0; lane < r.lanes; lane++) {
            const uint32_t number = operand(r, 0, lane);
            const Rec *whole_number = source(number, spv::OpConvertFToU);
            const uint32_t rounded = whole_number && type(whole_number->type).width == 32 ? operand(*whole_number, 0, nodes[number].b) : none;
            const Rec *round = rounded != none && nodes[rounded].width == 32 ? source(rounded, spv::OpExtInst) : nullptr;
            if (!round || (round->ext != GLSLstd450Round && round->ext != GLSLstd450RoundEven) || !(nodes[rounded].low > -1.0f && nodes[rounded].high < 0x1p31f))
                break;
            list.push_back(rounded);
        }
        if (list.size() != r.lanes)
            continue;
        Rec &absolute = recs[index];
        absolute.op = spv::OpExtInst;
        absolute.ext = GLSLstd450FAbs;
        absolute.operand_first = put_list(list);
        absolute.operand_types[0] = r.type;
    }
}

void Simplifier::mark() {
    List<uint32_t> work; // nodes, and recs with the top bit
    const auto want = [&](const uint32_t node) { work.push_back(node); };
    const auto want_value = [&](const Value &v) {
        if (v.kind == V_LANES)
            for (uint32_t i = 0; i < v.count; i++)
                want(node_lists[v.first + i]);
        else if (v.kind == V_OPAQUE)
            work.push_back(v.first | 0x80000000u);
        else if (v.kind == V_CELLS)
            throw Refused{ "a register used as memory" };
    };
    const auto want_operands = [&](const Rec &r) {
        for (uint32_t i = 0; i < r.operand_count; i++)
            if (!operands[r.operand_first + i].literal)
                want_value(operands[r.operand_first + i].value);
    };
    for (Block &b : blocks) {
        for (const uint32_t rec : b.recs)
            if (recs[rec].effect) {
                recs[rec].live = 1;
                want_operands(recs[rec]);
            }
        if (b.condition != none)
            want(b.condition);
    }
    while (!work.empty()) {
        const uint32_t item = work.back();
        work.pop_back();
        uint32_t rec = item & 0x7FFFFFFFu, lane = 0;
        if (!(item & 0x80000000u)) {
            const Node &n = nodes[item];
            if (n.kind == N_HALF || n.kind == N_PAIR) {
                want(n.a);
                if (n.kind == N_PAIR)
                    want(n.b);
            }
            if (n.kind != N_COMP)
                continue;
            rec = n.a;
            lane = n.b;
        }
        Rec &r = recs[rec];
        if (r.kind == R_GLOBAL)
            continue;
        const uint32_t bit = r.kind == R_LANES ? 1u << lane : 1u;
        if (r.live & bit)
            continue;
        r.live |= bit;
        if (r.kind == R_LANES)
            for (uint32_t i = 0; i < r.operand_count; i++)
                want(operand(r, i, lane));
        else if (r.kind == R_PLAIN)
            want_operands(r);
        else
            for (const PhiOp &o : phi_ops[r.operand_first])
                want(o.node);
    }
}

uint32_t Simplifier::declare(const spv::Op op, const uint32_t result_type, List<uint32_t> list) {
    List<uint32_t> key{ static_cast<uint32_t>(op), result_type };
    key.insert(key.end(), list.begin(), list.end());
    if (declared.empty()) {
        // what is there already
        for (uint32_t pc = 5; pc < declarations_end; pc += w[pc] >> 16) {
            const uint32_t *x = &w[pc];
            const uint32_t n = x[0] >> 16;
            const uint32_t have = x[0] & 0xFFFFu;
            const bool typed = have == spv::OpConstant || have == spv::OpConstantComposite || have == spv::OpConstantTrue || have == spv::OpConstantFalse;
            if (!typed && have != spv::OpTypeVector && have != spv::OpTypeBool)
                continue;
            List<uint32_t> k{ have, typed ? x[1] : 0 };
            k.insert(k.end(), x + (typed ? 3 : 2), x + n);
            declared.emplace(std::move(k), x[typed ? 2 : 1]);
        }
    }
    const auto [it, fresh] = declared.try_emplace(std::move(key), 0);
    if (fresh) {
        const uint32_t id = it->second = new_id();
        if (result_type)
            put(new_declarations, op, { result_type, id }, list);
        else
            put(new_declarations, op, { id }, list);
        if (op == spv::OpTypeVector || op == spv::OpTypeBool) {
            if (types.size() <= id)
                types.resize(id + 1);
            types[id] = op == spv::OpTypeBool ? Type{ .op = op, .width = 1 } : Type{ .op = op, .elem = list[0], .count = list[1] };
        }
    }
    return it->second;
}

uint32_t Simplifier::vector_type(const uint32_t scalar, const uint32_t count) {
    return count == 1 ? scalar : declare(spv::OpTypeVector, 0, { scalar, count });
}

uint32_t Simplifier::constant_id(const uint32_t node, const uint32_t scalar) {
    const Node &n = nodes[node];
    if (n.width == 1)
        return declare(n.a ? spv::OpConstantTrue : spv::OpConstantFalse, scalar, {});
    uint32_t bits = n.a;
    if (n.width == 16 && type(scalar).is_signed)
        bits = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(bits)));
    return declare(spv::OpConstant, scalar, { bits });
}

uint32_t Simplifier::emit(const spv::Op op, const uint32_t result_type, std::span<const uint32_t> list, const bool reuse) {
    List<uint32_t> key;
    if (reuse) {
        key = { static_cast<uint32_t>(op), result_type };
        key.insert(key.end(), list.begin(), list.end());
        if (const auto it = placed.find(key); it != placed.end() && dominates(it->second.block, current))
            return it->second.id;
    }
    const uint32_t id = new_id();
    put(blocks[current].words, op, { result_type, id }, list);
    written++;
    if (reuse)
        placed.insert_or_assign(std::move(key), Placed{ id, current });
    return id;
}

bool Simplifier::part_of(const uint32_t node, const uint32_t scalar, uint32_t &id, uint32_t &count, uint32_t &index) {
    const Node n = nodes[node];
    if (n.kind == N_COMP) {
        const Rec &r = recs[n.a];
        const uint32_t have = r.kind == R_PLAIN ? scalar_of(r.type) : r.type;
        id = r.id;
        if (id == 0)
            throw Refused{ "used before it is written" };
        count = static_cast<uint32_t>(std::popcount(r.emitted_lanes));
        index = static_cast<uint32_t>(std::popcount(r.emitted_lanes & ((1u << n.b) - 1)));
        if (have == scalar)
            return true;
        // the same bits as another type
        if (count > 1) {
            const uint32_t from[1] = { id };
            id = emit(spv::OpBitcast, vector_type(scalar, count), from);
            return true;
        }
        const uint32_t from[1] = { id };
        id = emit(spv::OpBitcast, scalar, from);
        return true;
    }
    if (n.kind == N_HALF) {
        // the words next to each other are taken apart together
        const Node word = nodes[n.a];
        uint32_t from, words, at;
        const uint32_t word_type = word.kind == N_COMP ? (recs[word.a].kind == R_PLAIN ? scalar_of(recs[word.a].type) : recs[word.a].type) : type_f32;
        if (!part_of(n.a, word_type, from, words, at))
            return false;
        uint32_t wide = words;
        if (words > 2) {
            const uint32_t first = at & ~1u;
            if (first + 1 < words) {
                const uint32_t two[4] = { from, from, first, first + 1 };
                from = emit(spv::OpVectorShuffle, vector_type(word_type, 2), two);
                at -= first;
                wide = 2;
            } else {
                const uint32_t one[2] = { from, at };
                from = emit(spv::OpCompositeExtract, word_type, one);
                at = 0;
                wide = 1;
            }
        }
        const uint32_t whole[1] = { from };
        id = emit(spv::OpBitcast, vector_type(scalar, wide * 2), whole);
        count = wide * 2;
        index = at * 2 + n.b;
        return true;
    }
    return false;
}

uint32_t Simplifier::scalar_id(const uint32_t node, const uint32_t scalar) {
    const Node n = nodes[node];
    if (n.kind == N_CONST)
        return constant_id(node, scalar);
    if (n.kind == N_PAIR) {
        const Node low = nodes[n.a], high = nodes[n.b];
        // part of a word next to a zero: bits of that word
        for (uint32_t i = 0; i < 2; i++) {
            const Node &half = i ? high : low, &other = i ? low : high;
            if (half.kind != N_HALF || other.kind != N_CONST || other.a != 0)
                continue;
            const uint32_t word = scalar_id(half.a, type_u32);
            uint32_t bits;
            if (half.b == i) {
                const uint32_t list[2] = { word, constant_id(constant(i ? 0xFFFF0000u : 0xFFFFu, 32), type_u32) };
                bits = emit(spv::OpBitwiseAnd, type_u32, list);
            } else {
                const uint32_t list[2] = { word, constant_id(constant(16, 32), type_u32) };
                bits = emit(i ? spv::OpShiftLeftLogical : spv::OpShiftRightLogical, type_u32, list);
            }
            if (scalar == type_u32)
                return bits;
            const uint32_t list[1] = { bits };
            return emit(spv::OpBitcast, scalar, list);
        }
        const uint32_t halves[2] = { n.a, n.b };
        const uint32_t list[1] = { vector_id(halves, type_half) };
        // The Adreno driver refuses the whole module when two halves become one float directly
        const uint32_t word[1] = { emit(spv::OpBitcast, type_u32, list) };
        return scalar == type_u32 ? word[0] : emit(spv::OpBitcast, scalar, word);
    }
    if (n.kind == N_COMP) {
        // take the lane out first, so that nothing but it is converted
        const Rec &r = recs[n.a];
        const uint32_t have = r.kind == R_PLAIN ? scalar_of(r.type) : r.type;
        uint32_t id, count, index;
        part_of(node, have, id, count, index);
        if (count > 1) {
            const uint32_t list[2] = { id, index };
            id = emit(spv::OpCompositeExtract, have, list);
        }
        if (have == scalar)
            return id;
        const uint32_t list[1] = { id };
        return emit(spv::OpBitcast, scalar, list);
    }
    uint32_t id, count, index;
    if (!part_of(node, scalar, id, count, index)) {
        // half of a word that is put together here
        const uint32_t word[1] = { scalar_id(n.a, type_f32) };
        id = emit(spv::OpBitcast, vector_type(scalar, 2), word);
        index = n.b;
        count = 2;
    }
    if (count == 1)
        return id;
    const uint32_t list[2] = { id, index };
    return emit(spv::OpCompositeExtract, scalar, list);
}

uint32_t Simplifier::vector_id(std::span<const uint32_t> list, const uint32_t scalar) {
    const auto count = static_cast<uint32_t>(list.size());
    if (count == 1)
        return scalar_id(list[0], scalar);
    const uint32_t result_type = vector_type(scalar, count);
    const uint32_t width = type(scalar).width;

    const bool all_constant = std::all_of(list.begin(), list.end(), [&](const uint32_t n) { return is_constant(n); });
    if (all_constant) {
        List<uint32_t> ids;
        for (const uint32_t n : list)
            ids.push_back(constant_id(n, scalar));
        return declare(spv::OpConstantComposite, result_type, std::move(ids));
    }
    if (std::all_of(list.begin(), list.end(), [&](const uint32_t n) { return n == list[0]; })) {
        const List<uint32_t> ids(count, scalar_id(list[0], scalar));
        return emit(spv::OpCompositeConstruct, result_type, ids);
    }
    // two words of four halves
    if (width == 32 && count == 2 && nodes[list[0]].kind == N_PAIR && nodes[list[1]].kind == N_PAIR) {
        const uint32_t halves[4] = { nodes[list[0]].a, nodes[list[0]].b, nodes[list[1]].a, nodes[list[1]].b };
        const uint32_t from[1] = { vector_id(halves, type_half) };
        return emit(spv::OpBitcast, result_type, from);
    }

    // lanes of at most two vectors, constants may be one of them
    struct Part {
        uint32_t id = 0, count = 1, index = 0;
        bool vector = false;
    };
    List<Part> parts(count);
    uint32_t sources[2] = { 0, 0 }, source_counts[2] = { 0, 0 };
    uint32_t found = 0;
    bool shuffle = true, constants = false;
    for (uint32_t i = 0; i < count; i++) {
        if (is_constant(list[i])) {
            constants = true;
            continue;
        }
        Part &p = parts[i];
        if (nodes[list[i]].kind == N_PAIR || !part_of(list[i], scalar, p.id, p.count, p.index) || p.count == 1) {
            shuffle = false;
            continue;
        }
        p.vector = true;
        if (std::find(sources, sources + found, p.id) == sources + found) {
            if (found == 2) {
                shuffle = false;
                continue;
            }
            source_counts[found] = p.count;
            sources[found++] = p.id;
        }
    }
    if (constants && found == 2)
        shuffle = false;
    if (shuffle) {
        bool whole = found == 1 && source_counts[0] == count && !constants;
        for (uint32_t i = 0; i < count && whole; i++)
            whole = parts[i].index == i;
        if (whole)
            return sources[0];
        List<uint32_t> words{ sources[0], found == 2 ? sources[1] : sources[0] };
        if (constants) {
            List<uint32_t> ids;
            for (const uint32_t n : list)
                ids.push_back(constant_id(is_constant(n) ? n : constant(0, width), scalar));
            words[1] = declare(spv::OpConstantComposite, result_type, std::move(ids));
        }
        for (uint32_t i = 0; i < count; i++) {
            if (is_constant(list[i]))
                words.push_back(source_counts[0] + i);
            else
                words.push_back(parts[i].index + (parts[i].id == sources[0] ? 0 : source_counts[0]));
        }
        return emit(spv::OpVectorShuffle, result_type, words);
    }
    List<uint32_t> ids;
    for (uint32_t i = 0; i < count; i++) {
        if (parts[i].vector) {
            const uint32_t from[2] = { parts[i].id, parts[i].index };
            ids.push_back(emit(spv::OpCompositeExtract, scalar, from));
        } else {
            ids.push_back(scalar_id(list[i], scalar));
        }
    }
    return emit(spv::OpCompositeConstruct, result_type, ids);
}

uint32_t Simplifier::value_id(const Value &v) {
    switch (v.kind) {
    case V_ID:
        return v.first;
    case V_OPAQUE:
        if (!recs[v.first].id)
            throw Refused{ "used before it is written" };
        return recs[v.first].id;
    case V_LANES: {
        if (!has_lanes(v.type))
            throw Refused{ "an array as an operand" };
        const List<uint32_t> list = lanes(v);
        return vector_id(list, scalar_of(v.type));
    }
    default:
        throw Refused{ "operand" };
    }
}

// Which values can never be a NaN. A NaN comes from outside (a uniform, an input, a texture of floats) or from an operation on infinities;
// what is below stays a number. The console interpolates a NaN of a vertex as a NaN, and an infinity of a vertex as a NaN too, and its max(NaN, 0)
// is 0 (vita-real/probe/nanin.c): an input is never taken for a number. Asked before anything is rewritten: the operands of a node are older than the node.
void Simplifier::find_numbers() {
    is_number.assign(nodes.size(), 0);
    const auto finite = [&](const uint32_t i) {
        const float most = nodes[i].width == 16 ? half_overflow - 1.0f : 0x1p126f;
        return is_number[i] && nodes[i].low >= -most && nodes[i].high <= most;
    };
    for (uint32_t i = 0; i < nodes.size(); i++) {
        const Node &n = nodes[i];
        if (n.kind == N_CONST) {
            is_number[i] = n.width == 16 ? (n.a & 0x7FFFu) <= 0x7C00u : n.width == 32 && (n.a & 0x7FFFFFFFu) <= 0x7F800000u;
            continue;
        }
        if (n.kind != N_COMP)
            continue;
        const Rec &r = recs[n.a];
        if (r.kind == R_PHI) {
            bool all = true;
            for (const PhiOp &o : phi_ops[r.operand_first])
                all &= o.node < i && is_number[o.node];
            is_number[i] = all;
            continue;
        }
        if (r.kind == R_PLAIN) {
            if (r.op == spv::OpDot) {
                // no product and no sum of products gets near an infinity
                bool small = true;
                for (uint32_t which = 0; which < 2; which++) {
                    const Value &v = operands[r.operand_first + which].value;
                    small &= v.kind == V_LANES;
                    for (uint32_t lane = 0; small && lane < v.count; lane++) {
                        const uint32_t part = node_lists[v.first + lane];
                        small = finite(part) && std::max(std::fabs(nodes[part].low), std::fabs(nodes[part].high)) <= (n.width == 16 ? 0x1p6f : 0x1p60f);
                    }
                }
                is_number[i] = small;
            } else if (r.op == spv::OpImageSampleImplicitLod || r.op == spv::OpImageSampleExplicitLod) {
                // channels of normalized whole numbers
                const Value &image = operands[r.operand_first].value;
                is_number[i] = image.kind == V_OPAQUE && recs[image.first].op == spv::OpLoad && recs[image.first].ext == 2;
            }
            continue;
        }
        if (r.kind != R_LANES)
            continue;
        const auto a = [&](const uint32_t which) { return operand(r, which, n.b); };
        const auto number = [&](const uint32_t which) { return a(which) < i && is_number[a(which)]; };
        const auto limited = [&](const uint32_t which) { return a(which) < i && finite(a(which)); };
        switch (r.op) {
        case spv::OpFConvert:
        case spv::OpFNegate:
            is_number[i] = number(0);
            break;
        case spv::OpConvertUToF:
        case spv::OpConvertSToF:
            is_number[i] = 1;
            break;
        case spv::OpSelect:
            is_number[i] = number(1) && number(2);
            break;
        case spv::OpFAdd:
        case spv::OpFSub:
        case spv::OpFMul:
            is_number[i] = limited(0) && limited(1);
            break;
        case spv::OpFDiv:
            is_number[i] = limited(0) && is_constant(a(1)) && number(1) && nodes[a(1)].low != 0.0f;
            break;
        case spv::OpExtInst:
            switch (r.ext) {
            case GLSLstd450Fma:
                is_number[i] = limited(0) && limited(1) && limited(2);
                break;
            case GLSLstd450FMin:
            case GLSLstd450FMax:
                is_number[i] = number(0) && number(1);
                break;
            case GLSLstd450NMin:
            case GLSLstd450NMax:
                is_number[i] = number(0) || number(1);
                break;
            case GLSLstd450FClamp:
                is_number[i] = number(0) && number(1) && number(2);
                break;
            case GLSLstd450NClamp:
                is_number[i] = number(1) && number(2);
                break;
            case GLSLstd450FAbs:
            case GLSLstd450Exp2:
                is_number[i] = number(0);
                break;
            case GLSLstd450Fract:
            case GLSLstd450Floor:
            case GLSLstd450Ceil:
            case GLSLstd450Trunc:
            case GLSLstd450Round:
            case GLSLstd450RoundEven:
                is_number[i] = limited(0);
                break;
            case GLSLstd450Sqrt:
            case GLSLstd450InverseSqrt:
            case GLSLstd450Log2:
                is_number[i] = limited(0) && nodes[a(0)].low >= 0.0f;
                break;
            default:
                break;
            }
            break;
        default:
            break;
        }
    }
}

// v > most ? most : v lets a NaN through, FMin does not say what it does with one. Where v is a number the two are the same, and one
// instruction instead of two; both limits of a half together are one FClamp.
void Simplifier::limit_numbers() {
    const auto put_list = [&](const List<uint32_t> &list) {
        const auto first = static_cast<uint32_t>(node_lists.size());
        node_lists.insert(node_lists.end(), list.begin(), list.end());
        return first;
    };
    for (uint32_t index = 0; index < recs.size(); index++) {
        const Rec r = recs[index];
        if (r.kind != R_LANES || r.op != spv::OpSelect || type(r.type).op != spv::OpTypeFloat)
            continue;
        const Rec *test = source(operand(r, 0, 0), spv::OpFOrdGreaterThan);
        const bool upper = test != nullptr;
        if (!upper)
            test = source(operand(r, 0, 0), spv::OpFOrdLessThan);
        if (!test)
            continue;
        List<uint32_t> values_in, limits, before, lower; // the lanes; those of the limit already put on them
        bool nan_ends = false;
        for (uint32_t lane = 0; lane < r.lanes; lane++) {
            const uint32_t condition = operand(r, 0, lane), limit = operand(r, 1, lane), v = operand(r, 2, lane);
            if (source(condition, test->op) != test || !is_constant(limit) || nodes[limit].low == 0.0f || operand(*test, 0, nodes[condition].b) != v
                || operand(*test, 1, nodes[condition].b) != limit || v >= is_number.size() || !is_number[v] || !is_number[limit])
                break;
            values_in.push_back(v);
            limits.push_back(limit);
            const Rec *other = source(v, spv::OpExtInst);
            const uint32_t at = nodes[v].b;
            const bool tolerant = other && other->ext == (upper ? GLSLstd450NMax : GLSLstd450NMin); // the limit it puts takes the place of a NaN
            // (NClamp puts the lower limit first: a NaN becomes that one)
            if (other && ((tolerant && upper) || other->ext == (upper ? GLSLstd450FMax : GLSLstd450FMin)) && is_constant(operand(*other, 1, at))
                && (upper ? nodes[operand(*other, 1, at)].low <= nodes[limit].low : nodes[operand(*other, 1, at)].low >= nodes[limit].low)) {
                before.push_back(operand(*other, 0, at));
                lower.push_back(operand(*other, 1, at));
                nan_ends |= tolerant;
            }
        }
        if (limits.size() != r.lanes)
            continue;
        Rec &one = recs[index];
        one.op = spv::OpExtInst;
        one.operand_types[0] = one.operand_types[1] = one.operand_types[2] = r.type;
        if (before.size() == r.lanes) {
            List<uint32_t> list = before;
            const List<uint32_t> &least = upper ? lower : limits, &most = upper ? limits : lower;
            list.insert(list.end(), least.begin(), least.end());
            list.insert(list.end(), most.begin(), most.end());
            one.ext = nan_ends ? GLSLstd450NClamp : GLSLstd450FClamp;
            one.operand_count = 3;
            one.operand_first = put_list(list);
        } else {
            values_in.insert(values_in.end(), limits.begin(), limits.end());
            one.ext = upper ? GLSLstd450FMin : GLSLstd450FMax;
            one.operand_count = 2;
            one.operand_first = put_list(values_in);
        }
    }
}

// Is there still something in the program that treats a NaN on purpose?
bool Simplifier::looks_for_nan() const {
    for (const Block &b : blocks)
        for (const uint32_t index : b.recs) {
            const Rec &r = recs[index];
            if (!r.live)
                continue;
            if (r.op == spv::OpIsNan || r.op == spv::OpIsInf)
                return true;
            if (r.kind != R_LANES || r.op != spv::OpSelect || type(r.type).op != spv::OpTypeFloat || type(r.type).width != 16)
                continue;
            for (uint32_t lane = 0; lane < r.lanes; lane++)
                if ((r.live >> lane & 1) && (is_constant(operand(r, 1, lane), 0x7BFF) || is_constant(operand(r, 1, lane), 0xFBFF)))
                    return true;
        }
    return false;
}

// Texels that only go into halves are read as halves: the GPU then has no second register and no conversion for them. Asked after mark():
// a texture that holds raw words is read for its 16 bits as well, and is left alone as long as that part of the program lives.
void Simplifier::lower_reads() {
    List<uint8_t> whole_use(recs.size(), 0);
    List<uint32_t> work;
    const auto use = [&](const uint32_t node) {
        work.push_back(node);
        while (!work.empty()) {
            const Node &n = nodes[work.back()];
            work.pop_back();
            if (n.kind == N_COMP)
                whole_use[n.a] = 1;
            else if (n.kind == N_HALF || n.kind == N_PAIR) {
                work.push_back(n.a);
                if (n.kind == N_PAIR)
                    work.push_back(n.b);
            }
        }
    };
    const auto use_value = [&](const Value &v) {
        if (v.kind == V_LANES)
            for (uint32_t i = 0; i < v.count; i++)
                use(node_lists[v.first + i]);
        else if (v.kind == V_OPAQUE)
            whole_use[v.first] = 1;
    };
    for (const Block &b : blocks) {
        if (b.condition != none)
            use(b.condition);
        for (const uint32_t index : b.recs) {
            const Rec &r = recs[index];
            if (!r.live || r.kind == R_GLOBAL)
                continue;
            if (r.kind == R_LANES) {
                const bool to_halves = r.op == spv::OpFConvert && type(r.type).width == 16;
                for (uint32_t i = 0; i < r.operand_count; i++)
                    for (uint32_t lane = 0; lane < r.lanes; lane++)
                        if (r.live >> lane & 1)
                            if (const uint32_t node = operand(r, i, lane); !to_halves || nodes[node].kind != N_COMP)
                                use(node);
            } else if (r.kind == R_PLAIN) {
                for (uint32_t i = 0; i < r.operand_count; i++)
                    if (!operands[r.operand_first + i].literal)
                        use_value(operands[r.operand_first + i].value);
            } else {
                for (const PhiOp &o : phi_ops[r.operand_first])
                    use(o.node);
            }
        }
    }
    for (uint32_t index = 0; index < recs.size(); index++) {
        Rec &r = recs[index];
        if (!r.live || r.kind != R_PLAIN || whole_use[index])
            continue;
        switch (r.op) {
        case spv::OpImageSampleImplicitLod:
        case spv::OpImageSampleExplicitLod:
        case spv::OpImageSampleProjImplicitLod:
        case spv::OpImageSampleProjExplicitLod: {
            const Type &t = type(r.type);
            const Type &lane = t.op == spv::OpTypeVector ? type(t.elem) : t;
            r.relaxed |= lane.op == spv::OpTypeFloat && lane.width == 32;
            break;
        }
        default:
            break;
        }
    }
}

void Simplifier::write_rec(Rec &r) {
    if (!r.live)
        return;
    List<uint32_t> words;
    uint32_t result_type = r.type;
    if (r.kind == R_LANES) {
        r.emitted_lanes = r.live;
        List<uint32_t> which;
        for (uint32_t i = 0; i < r.lanes; i++)
            if (r.live >> i & 1)
                which.push_back(i);
        result_type = vector_type(r.type, static_cast<uint32_t>(which.size()));
        if (r.op == spv::OpExtInst)
            words = { glsl, r.ext };
        for (uint32_t i = 0; i < r.operand_count; i++) {
            List<uint32_t> list;
            for (const uint32_t lane : which)
                list.push_back(operand(r, i, lane));
            words.push_back(vector_id(list, r.operand_types[i]));
        }
    } else {
        r.emitted_lanes = (1u << r.lanes) - 1;
        for (uint32_t i = 0; i < r.operand_count; i++) {
            const Operand &o = operands[r.operand_first + i];
            words.push_back(o.literal ? o.word : value_id(o.value));
        }
    }
    written++;
    if (!result_type) {
        put(blocks[current].words, r.op, {}, words);
        return;
    }
    r.id = new_id();
    put(blocks[current].words, r.op, { result_type, r.id }, words);
    if (r.relaxed)
        put(new_decorations, spv::OpDecorate, { r.id, spv::DecorationRelaxedPrecision });
    if (r.no_contraction)
        put(new_decorations, spv::OpDecorate, { r.id, spv::DecorationNoContraction });
}

void Simplifier::write() {
    for (Block &b : blocks) {
        b.label = new_id();
        for (const uint32_t rec : b.phis)
            if (recs[rec].live) {
                recs[rec].id = new_id();
                recs[rec].emitted_lanes = 1;
            }
    }
    List<uint32_t> conditions(blocks.size(), 0);
    for (const uint32_t block : sequence) {
        current = block;
        // rec by rec: write_rec adds nothing to this list
        for (uint32_t i = 0; i < blocks[current].recs.size(); i++)
            write_rec(recs[blocks[current].recs[i]]);
        if (blocks[current].condition != none)
            conditions[current] = scalar_id(blocks[current].condition, blocks[current].end == spv::OpSwitch ? type_u32 : type_bool);
    }
    // the operands of the phis are made at the end of the blocks they come from
    List<List<uint32_t>> phi_words(blocks.size());
    for (const uint32_t b : sequence) {
        for (const uint32_t rec : blocks[b].phis) {
            const Rec &r = recs[rec];
            if (!r.live)
                continue;
            List<uint32_t> words;
            for (const PhiOp &o : phi_ops[r.operand_first]) {
                current = o.block;
                const uint32_t from = scalar_id(o.node, r.type);
                words.push_back(from);
                words.push_back(blocks[o.block].label);
            }
            put(phi_words[b], spv::OpPhi, { r.type, r.id }, words);
            written++;
        }
    }

    List<uint32_t> body;
    const uint32_t first = functions.at(entry).first;
    body.insert(body.end(), w.begin() + first, w.begin() + first + 5);
    for (const uint32_t i : sequence) {
        const Block &b = blocks[i];
        put(body, spv::OpLabel, { b.label });
        body.insert(body.end(), phi_words[i].begin(), phi_words[i].end());
        body.insert(body.end(), b.words.begin(), b.words.end());
        if (b.merge == spv::OpSelectionMerge)
            put(body, b.merge, { blocks[b.merge_block].label, b.merge_control });
        else if (b.merge == spv::OpLoopMerge)
            put(body, b.merge, { blocks[b.merge_block].label, blocks[b.continue_block].label, b.merge_control });
        switch (b.end) {
        case spv::OpBranch:
            put(body, b.end, { blocks[b.targets[0]].label });
            break;
        case spv::OpBranchConditional:
            put(body, b.end, { conditions[i], blocks[b.targets[0]].label, blocks[b.targets[1]].label });
            break;
        case spv::OpSwitch: {
            List<uint32_t> words;
            for (uint32_t k = 0; k < b.literals.size(); k++) {
                words.push_back(b.literals[k]);
                words.push_back(blocks[b.targets[k + 1]].label);
            }
            put(body, b.end, { conditions[i], blocks[b.targets[0]].label }, words);
            break;
        }
        case spv::OpNop:
            throw Refused{ "a block without an end" };
        default:
            put(body, b.end, {});
            break;
        }
    }
    put(body, spv::OpFunctionEnd, {});
    write_declarations(body);
}

// The declarations that are still used, then the body
void Simplifier::write_declarations(const List<uint32_t> &body) {
    List<uint8_t> used(bound, 0);
    // every word of the body that could be an id: a literal that looks like one keeps a declaration too many, no more
    for (uint32_t pc = 0; pc < body.size(); pc += body[pc] >> 16)
        for (uint32_t i = 1; i < (body[pc] >> 16); i++)
            if (body[pc + i] < bound)
                used[body[pc + i]] = 1;

    struct Line {
        const uint32_t *x;
        bool added;
    };
    List<Line> lines;
    for (uint32_t pc = 5; pc < declarations_end; pc += w[pc] >> 16)
        lines.push_back({ &w[pc], false });
    for (uint32_t pc = 0; pc < new_declarations.size(); pc += new_declarations[pc] >> 16)
        lines.push_back({ &new_declarations[pc], true });

    // the result of a declaration, 0: it has none
    const auto result = [](const uint32_t *x) -> uint32_t {
        bool has_result = false, has_type = false;
        spv::HasResultAndType(static_cast<spv::Op>(x[0] & 0xFFFFu), &has_result, &has_type);
        return has_result ? x[has_type ? 2 : 1] : 0;
    };
    // the ids of the old bodies may stand for something new now
    const auto is_old = [&](const uint32_t id) { return !(flags.size() > id && (flags[id] & F_LOCAL)); };
    const auto is_register = [&](const uint32_t id) { return is_old(id) && id < values.size() && values[id].kind == V_CELLS; };
    for (const Line &l : lines) {
        const uint32_t op = l.x[0] & 0xFFFFu, n = l.x[0] >> 16;
        // the interface keeps its variables
        if (op == spv::OpVariable && !is_register(l.x[2]) && l.x[3] != spv::StorageClassPrivate)
            used[l.x[2]] = 1;
        if (op == spv::OpExecutionModeId)
            for (uint32_t i = 3; i < n; i++)
                used[l.x[i]] = 1;
        if (op == spv::OpExtInstImport)
            used[l.x[1]] = 1;
    }
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        const uint32_t *x = it->x;
        const uint32_t op = x[0] & 0xFFFFu, n = x[0] >> 16;
        const uint32_t id = result(x);
        if (!id || !used[id] || (op < spv::OpTypeVoid && op != spv::OpUndef) || op == spv::OpTypeForwardPointer)
            continue;
        const uint32_t from = op == spv::OpTypeInt || op == spv::OpTypeFloat ? n : 1;
        const uint32_t to = op == spv::OpConstant || op == spv::OpSpecConstant ? 2 : op == spv::OpTypeImage ? 3
                                                                                                          : n;
        for (uint32_t i = from; i < to; i++)
            if (x[i] < bound)
                used[x[i]] = 1;
    }
    // a pointer declared ahead points to a structure that comes later
    for (bool again = true; again;) {
        again = false;
        for (const Line &l : lines) {
            const uint32_t op = l.x[0] & 0xFFFFu, n = l.x[0] >> 16;
            const uint32_t id = result(l.x);
            if (!id || !used[id] || op < spv::OpTypeVoid || op > spv::OpTypePointer || op == spv::OpTypeInt || op == spv::OpTypeFloat)
                continue;
            for (uint32_t i = 2; i < (op == spv::OpTypeImage ? 3 : n); i++)
                if (l.x[i] < bound && !used[l.x[i]])
                    used[l.x[i]] = again = true;
        }
    }

    // SignedZeroInfNanPreserve is there for the tests for a NaN and for the limits that let one through. It is not free: without it a
    // driver joins and reorders more.
    const bool nan_matters = looks_for_nan();
    out.assign(w.begin(), w.begin() + 5);
    const auto copy = [&](const uint32_t *x) { out.insert(out.end(), x, x + (x[0] >> 16)); };
    bool decorated = false;
    for (const Line &l : lines) {
        const uint32_t *x = l.x;
        const uint32_t op = x[0] & 0xFFFFu, n = x[0] >> 16;
        if (!decorated && op >= spv::OpTypeVoid && op != spv::OpDecorate && op != spv::OpMemberDecorate && op != spv::OpDecorateString && op != spv::OpDecorateId) {
            out.insert(out.end(), new_decorations.begin(), new_decorations.end());
            decorated = true;
        }
        switch (op) {
        case spv::OpExecutionMode:
            if (nan_matters || x[2] != spv::ExecutionModeSignedZeroInfNanPreserve)
                copy(x);
            break;
        case spv::OpCapability:
            if (nan_matters || x[1] != spv::CapabilitySignedZeroInfNanPreserve)
                copy(x);
            break;
        case spv::OpSource:
        case spv::OpSourceExtension:
        case spv::OpSourceContinued:
        case spv::OpString:
        case spv::OpLine:
        case spv::OpNoLine:
        case spv::OpModuleProcessed:
            break;
        case spv::OpName:
        case spv::OpMemberName:
        case spv::OpDecorate:
        case spv::OpMemberDecorate:
            if (used[x[1]] && is_old(x[1]) && !is_register(x[1]))
                copy(x);
            break;
        case spv::OpEntryPoint: {
            // the registers are no variables any more
            const size_t at = out.size();
            uint32_t i = 3;
            while (i < n && (x[i] & 0xFF000000u) && (x[i] & 0xFF0000u) && (x[i] & 0xFF00u) && (x[i] & 0xFFu))
                i++;
            out.insert(out.end(), x, x + i + 1);
            for (i++; i < n; i++)
                if (!is_register(x[i]))
                    out.push_back(x[i]);
            out[at] = static_cast<uint32_t>(out.size() - at) << 16 | op;
            break;
        }
        case spv::OpTypeForwardPointer:
            if (used[x[1]])
                copy(x);
            break;
        default: {
            const uint32_t id = result(x);
            if (!id || (used[id] && !is_register(id)))
                copy(x);
            break;
        }
        }
    }
    out.insert(out.end(), body.begin(), body.end());
    out[3] = bound;
}

uint32_t count_instructions(const std::vector<uint32_t> &code) {
    uint32_t count = 0;
    bool inside = false;
    for (size_t pc = 5; pc < code.size() && (code[pc] >> 16) != 0; pc += code[pc] >> 16) {
        const uint32_t op = code[pc] & 0xFFFFu;
        inside = inside || op == spv::OpFunction;
        count += inside && op != spv::OpLine;
    }
    return count;
}

} // namespace

bool simplify_spirv(std::vector<uint32_t> &code, const SimplifyOptions &options, SimplifyStats *stats) {
    if (stats)
        stats->instructions_before = count_instructions(code);
    try {
        std::vector<uint32_t> in_memory;
        for (;;) {
            const Arena arena;
            Simplifier s(code, options, in_memory);
            try {
                std::vector<uint32_t> result = s.run();
                code = std::move(result);
            } catch (const KeepInMemory &keep) {
                in_memory.push_back(keep.variable);
                continue;
            }
            if (stats) {
                stats->instructions_after = count_instructions(code);
                stats->arrays_in_memory = s.arrays_in_memory;
            }
            return true;
        }
    } catch (const Refused &r) {
        if (stats)
            stats->refused = r.why;
    } catch (const std::out_of_range &) {
        if (stats)
            stats->refused = "out of range";
    }
    if (stats)
        stats->instructions_after = stats->instructions_before;
    return false;
}

} // namespace shader
