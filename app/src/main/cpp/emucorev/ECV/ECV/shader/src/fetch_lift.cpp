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

// See fetch_lift.h. The interpreter runs the program once per draw on "lanes" (one 32-bit scalar each):
//  - Const: a known value (the draw's uniform data and the program's constants),
//  - Scaled: dst[ch] * k (dst is the fetched colour, in [0, 1]),
//  - Range: unknown, independent of dst, but within known bounds (a sampled normalized texture, a saturated value, ...),
//  - Affine: s + dst[ch] * f with s and f unknown but within known bounds,
//  - Packed: two halves (packHalf2x16), each of them a known half or one of the other kinds,
//  - Free: unknown, but independent of dst (varyings, float textures, ...),
//  - Poison: depends on dst in a way that is not modelled.
// The bounds say nothing about a NaN: a program that makes one of its varyings has no defined result in an unsigned normalised surface.
// A branch on an unknown value is followed both ways, one run per way; the answer holds for all of them.
// Anything the interpreter does not know refuses the lift: it is never needed for correctness.

#define SPV_ENABLE_UTILITY_CODE
#include <SPIRV/GLSL.std.450.h>
#include <SPIRV/spirv.hpp>

#include <shader/fetch_blend.h>
#include <shader/fetch_lift.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>
#include <unordered_map>

namespace shader {

namespace {

enum LaneKind : uint8_t {
    L_CONST,
    L_SCALED,
    L_PACKED,
    L_FREE,
    L_POISON,
    L_RANGE,
    L_AFFINE,
};

// s + dst * f: the bounds of s and f (a Range has s only)
struct Form {
    float lo = 0.0f, hi = 0.0f;
    float flo = 0.0f, fhi = 0.0f;
};

struct Lane {
    uint8_t kind = L_FREE;
    uint8_t ext = 0; // a Const computed from the draw's data (a decision taken on it depends on the draw)
    uint8_t ch[2] = {}; // Scaled, Affine: ch[0]; Packed: channel of the lo / hi half
    uint8_t cut[2] = {}; // Affine: a half may have saturated it by a visible amount, so nothing may be computed from it any more (bounds_may_miss)
    uint8_t half[2] = {}; // Packed: kind of the lo / hi half (the bits of a known one are in `bits`)
    uint32_t bits = 0;
    float k[2] = {};
    Form form[2];
};

// a value was refused because of the bounds of the draw's data: another draw of the same program can do better
thread_local bool refused_by_bounds = false;
// FetchLiftIo::can_watch: a value that is linear in dst is kept when nothing bounds its two parts (the bounds are infinite then)
thread_local bool bounds_may_miss = false;

uint32_t f2u(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

float u2f(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

uint16_t float_to_half(float f) {
    const uint32_t x = f2u(f);
    const uint32_t sign = (x >> 16) & 0x8000u;
    const uint32_t exp = (x >> 23) & 0xFFu;
    uint32_t man = x & 0x7FFFFFu;
    if (exp == 0xFF)
        return static_cast<uint16_t>(sign | 0x7C00u | (man ? 0x200u | (man >> 13) : 0u));
    const int e = static_cast<int>(exp) - 127 + 15;
    if (e >= 0x1F)
        return static_cast<uint16_t>(sign | 0x7C00u);
    if (e <= 0) {
        if (e < -10)
            return static_cast<uint16_t>(sign);
        man |= 0x800000u;
        const uint32_t shift = static_cast<uint32_t>(14 - e);
        uint32_t h = man >> shift;
        const uint32_t rem = man & ((1u << shift) - 1u);
        const uint32_t half = 1u << (shift - 1u);
        if (rem > half || (rem == half && (h & 1u)))
            h++;
        return static_cast<uint16_t>(sign | h);
    }
    uint32_t h = (static_cast<uint32_t>(e) << 10) | (man >> 13);
    const uint32_t rem = man & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (h & 1u)))
        h++;
    return static_cast<uint16_t>(sign | h);
}

float half_to_float(uint16_t h) {
    const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t e = (h >> 10) & 0x1Fu;
    uint32_t m = h & 0x3FFu;
    uint32_t x;
    if (e == 0) {
        if (m == 0) {
            x = sign;
        } else {
            e = 127 - 15 + 1;
            while (!(m & 0x400u)) {
                m <<= 1;
                e--;
            }
            m &= 0x3FFu;
            x = sign | (e << 23) | (m << 13);
        }
    } else if (e == 31) {
        x = sign | 0x7F800000u | (m << 13);
    } else {
        x = sign | ((e + 112) << 23) | (m << 13);
    }
    return u2f(x);
}

Lane cst(uint32_t bits, uint8_t ext) {
    Lane l;
    l.kind = L_CONST;
    l.bits = bits;
    l.ext = ext;
    return l;
}

Lane cstf(float f, uint8_t ext) {
    return cst(f2u(f), ext);
}

Lane free_lane() {
    return Lane{};
}

Lane poison() {
    Lane l;
    l.kind = L_POISON;
    return l;
}

// dst[ch] * k; dst lies in [0, 1], so a finite k keeps it finite
Lane scaled(uint8_t ch, float k) {
    if (!std::isfinite(k))
        return poison();
    if (k == 0.0f)
        return cstf(0.0f, 0);
    Lane l;
    l.kind = L_SCALED;
    l.ch[0] = ch;
    l.k[0] = k;
    return l;
}

bool kind_dd(uint8_t kind) {
    return kind == L_SCALED || kind == L_AFFINE || kind == L_POISON;
}

bool dd(const Lane &l) {
    return kind_dd(l.kind) || (l.kind == L_PACKED && (kind_dd(l.half[0]) || kind_dd(l.half[1])));
}

float fv(const Lane &l) {
    return u2f(l.bits);
}

// an operation the algebra does not model
Lane opaque(const Lane &a) {
    return dd(a) ? poison() : free_lane();
}

Lane opaque(const Lane &a, const Lane &b) {
    return (dd(a) || dd(b)) ? poison() : free_lane();
}

Lane opaque(const Lane &a, const Lane &b, const Lane &c) {
    return (dd(a) || dd(b) || dd(c)) ? poison() : free_lane();
}

bool both_const(const Lane &a, const Lane &b) {
    return a.kind == L_CONST && b.kind == L_CONST;
}

Lane bounds_poison() {
    refused_by_bounds = true;
    return poison();
}

Lane range(float lo, float hi) {
    constexpr float inf = std::numeric_limits<float>::infinity();
    if (std::isnan(lo) || std::isnan(hi) || (lo == -inf && hi == inf))
        return free_lane();
    Lane l;
    l.kind = L_RANGE;
    l.form[0] = { lo, hi, 0.0f, 0.0f };
    return l;
}

Lane affine(uint8_t ch, const Form &f) {
    if (!std::isfinite(f.lo) || !std::isfinite(f.hi) || !std::isfinite(f.flo) || !std::isfinite(f.fhi)) {
        if (!bounds_may_miss || std::isnan(f.lo) || std::isnan(f.hi) || std::isnan(f.flo) || std::isnan(f.fhi))
            return bounds_poison();
    }
    Lane l;
    l.kind = L_AFFINE;
    l.ch[0] = ch;
    l.form[0] = f;
    return l;
}

bool as_range(const Lane &l, float &lo, float &hi) {
    if (l.kind == L_CONST) {
        lo = hi = fv(l);
        return !std::isnan(lo);
    }
    if (l.kind != L_RANGE)
        return false;
    lo = l.form[0].lo;
    hi = l.form[0].hi;
    return true;
}

bool is_affine(const Lane &l) {
    return l.kind == L_SCALED || l.kind == L_AFFINE;
}

Form form_of(const Lane &l) {
    return l.kind == L_SCALED ? Form{ 0.0f, 0.0f, l.k[0], l.k[0] } : l.form[0];
}

// The bounds of the other side of an operation with a linear value. An unknown one has none, which only a watched blend can use.
bool as_partner(const Lane &l, float &lo, float &hi) {
    if (as_range(l, lo, hi))
        return true;
    if (!bounds_may_miss || l.kind != L_FREE)
        return false;
    hi = std::numeric_limits<float>::infinity();
    lo = -hi;
    return true;
}

// a linear value that has been through the saturation of a half, or may have become infinite in one
Lane saturated(const Lane &l) {
    Lane r = l;
    const Form f = l.kind == L_SCALED ? Form{ 0.0f, 0.0f, l.k[0], l.k[0] } : l.form[0];
    // Such a value is beyond 65504. While dst moves it by a few units only, so it stays, whatever is computed from it: far outside of what
    // an attachment holds, or the units are nothing. A larger factor makes a bend within the range of dst.
    constexpr float few = 16.0f;
    if (!(f.flo >= -few && f.fhi <= few))
        r.cut[0] = 1;
    return r;
}

// the bounds of an affine value over dst in [0, 1]
void affine_range(const Lane &l, float &lo, float &hi) {
    const Form f = form_of(l);
    lo = f.lo + std::min(0.0f, f.flo);
    hi = f.hi + std::max(0.0f, f.fhi);
}

// the bounds of any value that has some
bool value_bounds(const Lane &l, float &lo, float &hi) {
    if (!is_affine(l))
        return as_range(l, lo, hi);
    affine_range(l, lo, hi);
    return true;
}

void mul_bounds(float alo, float ahi, float blo, float bhi, float &lo, float &hi) {
    const auto mul = [](float x, float y) { return (x == 0.0f || y == 0.0f) ? 0.0f : x * y; };
    const float p[4] = { mul(alo, blo), mul(alo, bhi), mul(ahi, blo), mul(ahi, bhi) };
    lo = *std::min_element(p, p + 4);
    hi = *std::max_element(p, p + 4);
}

Lane fmul(const Lane &a, const Lane &b) {
    if (a.cut[0] || b.cut[0])
        return bounds_poison();
    if (both_const(a, b))
        return cstf(fv(a) * fv(b), a.ext | b.ext);
    if (a.kind == L_SCALED && b.kind == L_CONST)
        return scaled(a.ch[0], a.k[0] * fv(b));
    if (b.kind == L_SCALED && a.kind == L_CONST)
        return scaled(b.ch[0], b.k[0] * fv(a));
    const Lane &x = is_affine(b) ? b : a, &y = is_affine(b) ? a : b;
    float ylo, yhi;
    if (is_affine(x) ? as_partner(y, ylo, yhi) : as_range(y, ylo, yhi)) {
        if (is_affine(x)) {
            const Form f = form_of(x);
            Form r;
            mul_bounds(f.lo, f.hi, ylo, yhi, r.lo, r.hi);
            mul_bounds(f.flo, f.fhi, ylo, yhi, r.flo, r.fhi);
            return affine(x.ch[0], r);
        }
        float xlo, xhi;
        if (as_range(x, xlo, xhi)) {
            float lo, hi;
            mul_bounds(xlo, xhi, ylo, yhi, lo, hi);
            return range(lo, hi);
        }
    }
    return opaque(a, b);
}

bool is_zero(const Lane &l) {
    return l.kind == L_CONST && (l.bits & 0x7FFFFFFFu) == 0;
}

Lane fadd(const Lane &a, const Lane &b) {
    if (a.cut[0] || b.cut[0])
        return bounds_poison();
    if (both_const(a, b))
        return cstf(fv(a) + fv(b), a.ext | b.ext);
    if (is_affine(a) && is_zero(b))
        return a;
    if (is_affine(b) && is_zero(a))
        return b;
    if (a.kind == L_SCALED && b.kind == L_SCALED && a.ch[0] == b.ch[0])
        return scaled(a.ch[0], a.k[0] + b.k[0]);
    if (is_affine(a) && is_affine(b)) {
        if (a.ch[0] != b.ch[0])
            return poison();
        const Form x = form_of(a), y = form_of(b);
        return affine(a.ch[0], { x.lo + y.lo, x.hi + y.hi, x.flo + y.flo, x.fhi + y.fhi });
    }
    const Lane &x = is_affine(b) ? b : a, &y = is_affine(b) ? a : b;
    float ylo, yhi;
    if (is_affine(x) ? as_partner(y, ylo, yhi) : as_range(y, ylo, yhi)) {
        if (is_affine(x)) {
            const Form f = form_of(x);
            return affine(x.ch[0], { f.lo + ylo, f.hi + yhi, f.flo, f.fhi });
        }
        float xlo, xhi;
        if (as_range(x, xlo, xhi))
            return range(xlo + ylo, xhi + yhi);
    }
    return opaque(a, b);
}

Lane fneg(const Lane &a) {
    if (a.cut[0])
        return bounds_poison();
    if (a.kind == L_CONST)
        return cst(a.bits ^ 0x80000000u, a.ext);
    if (a.kind == L_SCALED)
        return scaled(a.ch[0], -a.k[0]);
    const Form &f = a.form[0];
    if (a.kind == L_RANGE)
        return range(-f.hi, -f.lo);
    if (a.kind == L_AFFINE)
        return affine(a.ch[0], { -f.hi, -f.lo, -f.fhi, -f.flo });
    return opaque(a);
}

Lane fabs_lane(const Lane &a) {
    if (a.cut[0])
        return bounds_poison();
    if (a.kind == L_CONST)
        return cst(a.bits & 0x7FFFFFFFu, a.ext);
    if (a.kind == L_SCALED)
        return scaled(a.ch[0], std::fabs(a.k[0]));
    float lo, hi;
    if (a.kind == L_AFFINE) {
        affine_range(a, lo, hi);
        return lo >= 0.0f ? a : (hi <= 0.0f ? fneg(a) : bounds_poison());
    }
    if (as_range(a, lo, hi))
        return range((lo <= 0.0f && hi >= 0.0f) ? 0.0f : std::min(std::fabs(lo), std::fabs(hi)), std::max(std::fabs(lo), std::fabs(hi)));
    return dd(a) ? poison() : range(0.0f, std::numeric_limits<float>::infinity());
}

Lane fminmax_lane(const Lane &a, const Lane &b, bool max) {
    if (both_const(a, b)) {
        const float x = fv(a), y = fv(b);
        if (std::isnan(x) || std::isnan(y))
            return free_lane();
        return cstf(max ? (x < y ? y : x) : (y < x ? y : x), a.ext | b.ext);
    }
    float lo, hi, clo, chi;
    if (is_affine(a) != is_affine(b)) {
        const Lane &s = is_affine(a) ? a : b, &c = is_affine(a) ? b : a;
        if (!as_range(c, clo, chi))
            return poison();
        affine_range(s, lo, hi);
        if (max ? chi <= lo : clo >= hi)
            return s;
        if (max ? clo >= hi : chi <= lo)
            return c;
        // the saturation of a half
        if (bounds_may_miss && (max ? chi <= -65504.0f : clo >= 65504.0f))
            return saturated(s);
        return bounds_poison();
    }
    const bool ra = as_range(a, lo, hi), rb = as_range(b, clo, chi);
    if (ra && rb)
        return max ? range(std::max(lo, clo), std::max(hi, chi)) : range(std::min(lo, clo), std::min(hi, chi));
    // one bound of an unknown value
    constexpr float inf = std::numeric_limits<float>::infinity();
    if (ra && b.kind == L_FREE)
        return max ? range(lo, inf) : range(-inf, hi);
    if (rb && a.kind == L_FREE)
        return max ? range(clo, inf) : range(-inf, chi);
    return opaque(a, b);
}

Lane fmax_lane(const Lane &a, const Lane &b) {
    return fminmax_lane(a, b, true);
}

Lane fmin_lane(const Lane &a, const Lane &b) {
    return fminmax_lane(a, b, false);
}

// one of the two, it is not known which
Lane either(const Lane &a, const Lane &b) {
    float alo, ahi, blo, bhi;
    bool ra = as_range(a, alo, ahi), rb = as_range(b, blo, bhi);
    if (ra && rb)
        return range(std::min(alo, blo), std::max(ahi, bhi));
    if (is_affine(b))
        ra = ra || as_partner(a, alo, ahi);
    if (is_affine(a))
        rb = rb || as_partner(b, blo, bhi);
    if ((is_affine(a) || ra) && (is_affine(b) || rb)) {
        if (is_affine(a) && is_affine(b) && a.ch[0] != b.ch[0])
            return poison();
        const Form x = ra ? Form{ alo, ahi, 0.0f, 0.0f } : form_of(a), y = rb ? Form{ blo, bhi, 0.0f, 0.0f } : form_of(b);
        Lane r = affine(ra ? b.ch[0] : a.ch[0], { std::min(x.lo, y.lo), std::max(x.hi, y.hi), std::min(x.flo, y.flo), std::max(x.fhi, y.fhi) });
        r.cut[0] = a.cut[0] | b.cut[0];
        return r;
    }
    return opaque(a, b);
}

// what a value becomes when it is stored in a half (kept as the 32-bit value it stands for)
Lane round_to_half(const Lane &l) {
    const auto half = [](float f) { return half_to_float(float_to_half(f)); };
    if (l.kind == L_CONST)
        return cstf(half(fv(l)), l.ext);
    if (l.kind == L_RANGE)
        return range(half(l.form[0].lo), half(l.form[0].hi));
    if (l.kind == L_SCALED && std::fabs(l.k[0]) > 65504.0f)
        return poison();
    if (l.kind == L_AFFINE) {
        float lo, hi;
        affine_range(l, lo, hi);
        if (lo < -65504.0f || hi > 65504.0f)
            return bounds_may_miss ? saturated(l) : bounds_poison();
    }
    return l;
}

// The two halves of a 32-bit lane. A known half is its 16 bits; any other half is the float it stands for.
struct HalfLane {
    uint8_t kind = L_FREE;
    uint8_t ch = 0;
    uint8_t cut = 0;
    uint16_t bits = 0;
    float k = 0.0f;
    Form form;
};

HalfLane known_half(uint16_t bits) {
    HalfLane h;
    h.kind = L_CONST;
    h.bits = bits;
    return h;
}

HalfLane unknown_half(bool depends_on_dst) {
    HalfLane h;
    h.kind = depends_on_dst ? L_POISON : L_FREE;
    return h;
}

HalfLane half_of(const Lane &value) {
    if (value.kind == L_CONST)
        return known_half(float_to_half(fv(value)));
    const Lane l = round_to_half(value);
    if (l.kind == L_PACKED)
        return unknown_half(dd(l));
    HalfLane h;
    h.kind = l.kind;
    h.ch = l.ch[0];
    h.cut = l.cut[0];
    h.k = l.k[0];
    h.form = l.form[0];
    return h;
}

void split_halves(const Lane &l, HalfLane out[2]) {
    for (int i = 0; i < 2; i++) {
        if (l.kind == L_CONST || (l.kind == L_PACKED && l.half[i] == L_CONST)) {
            out[i] = known_half(static_cast<uint16_t>(l.bits >> (16 * i)));
        } else if (l.kind == L_PACKED) {
            out[i].kind = l.half[i];
            out[i].ch = l.ch[i];
            out[i].cut = l.cut[i];
            out[i].k = l.k[i];
            out[i].form = l.form[i];
        } else {
            out[i] = unknown_half(dd(l));
        }
    }
}

Lane join_halves(const HalfLane &lo, const HalfLane &hi, uint8_t ext) {
    if (lo.kind == L_CONST && hi.kind == L_CONST)
        return cst(static_cast<uint32_t>(lo.bits) | (static_cast<uint32_t>(hi.bits) << 16), ext);
    if (lo.kind == hi.kind && (lo.kind == L_FREE || lo.kind == L_POISON))
        return lo.kind == L_FREE ? free_lane() : poison();
    Lane l;
    l.kind = L_PACKED;
    l.ext = ext;
    const HalfLane *const halves[2] = { &lo, &hi };
    for (int i = 0; i < 2; i++) {
        l.half[i] = halves[i]->kind;
        l.ch[i] = halves[i]->ch;
        l.cut[i] = halves[i]->cut;
        l.k[i] = halves[i]->k;
        l.form[i] = halves[i]->form;
        l.bits |= static_cast<uint32_t>(halves[i]->bits) << (16 * i);
    }
    return l;
}

Lane pack_half(const Lane &x, const Lane &y) {
    return join_halves(half_of(x), half_of(y), x.ext | y.ext);
}

void unpack_half(const Lane &l, Lane out[2]) {
    HalfLane halves[2];
    split_halves(l, halves);
    for (int i = 0; i < 2; i++) {
        const HalfLane &h = halves[i];
        switch (h.kind) {
        case L_CONST: out[i] = cstf(half_to_float(h.bits), l.ext); break;
        case L_SCALED: out[i] = scaled(h.ch, h.k); break;
        case L_RANGE: out[i] = range(h.form.lo, h.form.hi); break;
        case L_AFFINE:
            out[i] = affine(h.ch, h.form);
            out[i].cut[0] = h.cut;
            break;
        case L_POISON: out[i] = poison(); break;
        default: out[i] = free_lane(); break;
        }
    }
}

// Integer operations that move whole halves (a program writes one half of a register at a time)
Lane bit_and(const Lane &a, const Lane &b) {
    if (both_const(a, b))
        return cst(a.bits & b.bits, a.ext | b.ext);
    if (a.kind != L_CONST && b.kind != L_CONST)
        return opaque(a, b);
    const Lane &mask = a.kind == L_CONST ? a : b;
    HalfLane x[2];
    split_halves(a.kind == L_CONST ? b : a, x);
    for (int i = 0; i < 2; i++) {
        const uint16_t m = static_cast<uint16_t>(mask.bits >> (16 * i));
        if (m == 0)
            x[i] = known_half(0);
        else if (x[i].kind == L_CONST)
            x[i].bits &= m;
        else if (m != 0xFFFF)
            x[i] = unknown_half(kind_dd(x[i].kind));
    }
    return join_halves(x[0], x[1], a.ext | b.ext);
}

Lane bit_or(const Lane &a, const Lane &b) {
    if (both_const(a, b))
        return cst(a.bits | b.bits, a.ext | b.ext);
    HalfLane x[2], y[2];
    split_halves(a, x);
    split_halves(b, y);
    for (int i = 0; i < 2; i++) {
        if (y[i].kind == L_CONST && y[i].bits == 0)
            continue;
        if (x[i].kind == L_CONST && x[i].bits == 0)
            x[i] = y[i];
        else if (x[i].kind == L_CONST && y[i].kind == L_CONST)
            x[i].bits |= y[i].bits;
        else
            x[i] = unknown_half(kind_dd(x[i].kind) || kind_dd(y[i].kind));
    }
    return join_halves(x[0], x[1], a.ext | b.ext);
}

bool same_lane(const Lane &a, const Lane &b) {
    if (a.kind != b.kind)
        return false;
    switch (a.kind) {
    case L_CONST: return a.bits == b.bits;
    case L_SCALED: return a.ch[0] == b.ch[0] && a.k[0] == b.k[0];
    default: return false;
    }
}

enum TypeKind : uint8_t {
    T_OTHER,
    T_VOID,
    T_BOOL,
    T_INT,
    T_FLOAT,
    T_VECTOR,
    T_MATRIX,
    T_ARRAY,
    T_RUNTIME_ARRAY,
    T_STRUCT,
    T_POINTER,
    T_IMAGE,
    T_SAMPLED_IMAGE,
    T_SAMPLER,
    T_FUNCTION,
};

struct Type {
    TypeKind kind = T_OTHER;
    bool is_signed = false;
    bool supported = false; // made of 32-bit scalars and halves only
    uint32_t width = 0;
    uint32_t elem = 0; // vector/matrix/array element, pointer pointee, image sampled type
    uint32_t count = 0; // vector/matrix/array length
    uint32_t storage = 0; // pointer storage class
    uint32_t dim = 0; // image dimension
    uint32_t lanes = 0;
    std::vector<uint32_t> members;
    std::vector<uint32_t> member_lane_offset;
};

// a half or a vector of halves
bool is_half(const Type &t) {
    return t.width == 16;
}

struct Decoration {
    bool has_set = false, has_binding = false, has_location = false, has_builtin = false, has_stride = false, has_spec_id = false;
    uint32_t set = 0, binding = 0, location = 0, builtin = 0, stride = 0, spec_id = 0;
};

enum ValTag : uint8_t {
    V_NONE,
    V_LANES,
    V_PTR,
    V_HANDLE,
};

struct ValRef {
    ValTag tag = V_NONE;
    uint32_t type = 0;
    uint32_t a = 0; // lanes: arena offset; ptr: pointer index; handle: variable id
    uint32_t n = 0; // lanes: count
    uint32_t epoch = 0; // the evaluation that made it; 0: a constant or a global variable, valid in every evaluation
};

const ValRef kNoVal;
const Type kNoType;

enum PtrSpace : uint8_t {
    P_MEM, // pool lanes (Private, Function, Output)
    P_BLOCK, // uniform block (set, binding), byte offset
    P_PSB, // physical storage buffer, address
    P_INPUT, // loads are Free
    P_OTHER, // loads are Free, stores refuse
    P_HANDLE, // an image / sampler variable
    P_TEXTURE, // only as a place that was read: is the texture at this binding (address / 4) a normalised one
};

struct PtrVal {
    PtrSpace space = P_OTHER;
    uint32_t type = 0; // pointee
    uint32_t var = 0;
    uint64_t pos = 0; // lane offset (P_MEM), byte offset (P_BLOCK), address (P_PSB)
    uint32_t set = 0, binding = 0;
};

struct Function {
    size_t body = 0; // word offset of the first instruction after the parameters
    std::vector<uint32_t> params;
};

struct GlobalVar {
    uint32_t id;
    uint32_t ptr_type;
    uint32_t storage;
    uint32_t init;
};

constexpr uint32_t kArenaLanes = 1u << 16;
constexpr uint32_t kPoolLanes = 1u << 16;
constexpr uint32_t kStepLimit = 200000;
constexpr int kCallDepth = 16;
constexpr uint32_t kCallArgs = 32;
constexpr size_t kPaths = 4;
constexpr size_t kAnswers = 512; // per path
constexpr uint32_t kWays = 64; // runs of one evaluation (branches on unknown values)
constexpr uint32_t kFruitless = 1024; // evaluations in a row refused by their bounds: the program is given up

// The registers of a running evaluation. Nothing in them outlives it, so all the modules of a thread share them.
struct Scratch {
    std::vector<Lane> arena = std::vector<Lane>(kArenaLanes);
    std::vector<Lane> pool = std::vector<Lane>(kPoolLanes);
};

Scratch &scratch() {
    static thread_local Scratch lanes;
    return lanes;
}

class Module final : public FetchLiftModule {
public:
    std::vector<uint32_t> words;
    uint32_t bound = 0;
    uint32_t glsl_set = 0;
    uint32_t entry = 0;
    std::vector<Type> types;
    std::vector<Decoration> decos;
    std::unordered_map<uint32_t, std::vector<uint32_t>> member_offsets; // struct id -> byte offset of each member
    std::vector<size_t> label_pos;
    std::unordered_map<uint32_t, Function> functions;
    size_t globals_begin = 0, globals_end = 0; // types, constants and global variables
    std::vector<GlobalVar> globals;
    uint32_t fetch_var = 0; // the float subpass input
    uint32_t color_var = 0; // Output at Location 0

    // evaluation state
    const FetchLiftIo *io = nullptr;
    std::vector<ValRef> ids;
    Lane *arena = nullptr; // the thread's scratch
    uint32_t arena_used = 0;
    Lane *pool = nullptr;
    uint32_t pool_used = 0;
    std::vector<PtrVal> ptrs;
    uint32_t steps = 0;
    bool decided_on_draw = false;
    // a refusal is an ordinary result (a program can refuse every draw of a frame): it is flagged, never thrown. Whoever sets it returns an
    // empty value, and the instruction loop stops before the next instruction.
    mutable bool failed = false;
    mutable bool failed_on_draw = false; // decided_on_draw at the first failure
    bool killed = false; // this run ended in a discard
    uint32_t epoch = 0;
    // the way taken at every branch on an unknown value, in the order they were met
    std::vector<uint8_t> ways;
    size_t ways_met = 0;
    uint32_t fruitless = 0;
    bool watch_tried = false, watch_possible = false;
    bool blend_tried = false, blend_possible = false; // make_fetch_blend, tried when a draw first asks for it

    // the constants and the global variables as init_globals leaves them: computed once for the same specialization values
    struct SpecValue {
        uint32_t id;
        bool given;
        uint32_t value;
    };
    bool base_ready = false;
    std::vector<SpecValue> base_specs;
    std::vector<Lane> base_pool;
    std::vector<Lane> base_arena;
    size_t base_ptrs = 0;
    std::vector<uint64_t> offset_scratch;

    // Answers already found. The program is deterministic, so an evaluation is fully described by the data it read: a path is the list of
    // places one evaluation read, an answer belongs to the exact values found there. The next draw reads the same places and compares.
    struct ReadSpan {
        PtrSpace space;
        uint32_t set, binding;
        uint64_t address;
        uint32_t first, count; // words in the value list
    };
    struct Answer {
        uint32_t write_mask;
        bool block_decides;
        uint32_t values; // position in answer_values
        FetchLiftResult result;
    };
    struct ReadPath {
        std::vector<ReadSpan> spans;
        uint32_t words = 0;
        std::vector<Answer> answers;
        std::vector<uint32_t> answer_values;
        std::unordered_multimap<uint64_t, uint32_t> by_hash;
    };
    std::vector<ReadPath> paths;
    size_t recent_path = 0;
    std::vector<ReadSpan> read_spans; // of the running evaluation
    std::vector<uint32_t> read_values;
    bool read_failed = false;
    std::vector<uint32_t> value_scratch;

    void note_read(const PtrVal &p, uint64_t address, uint32_t value);
    bool find_answer(ReadPath &path, uint32_t write_mask, FetchLiftResult &result);
    void keep_answer(uint32_t write_mask, const FetchLiftResult &result);

    bool parse_module(const uint32_t *code, size_t count);
    FetchLiftResult evaluate(const FetchLiftIo &io, uint32_t write_mask) override;
    bool can_blend() override;
    bool can_watch() override;

    // both ways of a branch on an unknown value are followed, one run each
    bool choose_way() {
        if (ways_met == ways.size())
            ways.push_back(1);
        return ways[ways_met++] != 0;
    }

    bool next_way() {
        while (!ways.empty() && !ways.back())
            ways.pop_back();
        if (ways.empty())
            return false;
        ways.back() = 0;
        return true;
    }

    bool unit_texture(uint32_t var) {
        if (!io->unit_texture || var >= decos.size() || !decos[var].has_set || !decos[var].has_binding)
            return false;
        PtrVal p;
        p.space = P_TEXTURE;
        p.set = decos[var].set;
        uint32_t unit = 0;
        const uint64_t address = 4ull * decos[var].binding;
        read_words(p.space, p.set, 0, address, 1, &unit);
        note_read(p, address, unit);
        if (!unit)
            refused_by_bounds = true;
        return unit != 0;
    }

    // --- helpers
    void fail() const {
        if (failed)
            return;
        failed = true;
        failed_on_draw = decided_on_draw;
    }

    bool live(const ValRef &v) const {
        return v.tag != V_NONE && (v.epoch == 0 || v.epoch == epoch);
    }

    bool spec_value(uint32_t spec_id, uint32_t &value) {
        const bool given = io->spec_constant && io->spec_constant(spec_id, value);
        base_specs.push_back({ spec_id, given, given ? value : 0u });
        return given;
    }

    bool base_still_valid() const {
        for (const SpecValue &spec : base_specs) {
            uint32_t value = 0;
            const bool given = io->spec_constant && io->spec_constant(spec.id, value);
            if (given != spec.given || (given && value != spec.value))
                return false;
        }
        return true;
    }

    const Type &type(uint32_t id) const {
        if (id >= types.size()) {
            fail();
            return kNoType;
        }
        return types[id];
    }

    uint32_t alloc_lanes(uint32_t n) {
        if (arena_used + n > kArenaLanes) {
            // the caller still writes its n lanes (a type never has more than the arena, see parse_module) before the loop stops: they land
            // on the constants, which are computed again
            fail();
            base_ready = false;
            return 0;
        }
        const uint32_t at = arena_used;
        arena_used += n;
        return at;
    }

    ValRef make_lanes(uint32_t type_id, uint32_t n) {
        ValRef v;
        v.tag = V_LANES;
        v.type = type_id;
        v.a = alloc_lanes(n);
        v.n = n;
        return v;
    }

    ValRef make_ptr(uint32_t ptr_type, const PtrVal &p) {
        ValRef v;
        v.tag = V_PTR;
        v.type = ptr_type;
        v.a = static_cast<uint32_t>(ptrs.size());
        ptrs.push_back(p);
        return v;
    }

    const ValRef &val(uint32_t id) const {
        if (id >= ids.size() || !live(ids[id])) {
            fail();
            return kNoVal;
        }
        return ids[id];
    }

    const ValRef &lanes_val(uint32_t id) const {
        const ValRef &v = val(id);
        if (v.tag != V_LANES) {
            fail();
            return kNoVal;
        }
        return v;
    }

    Lane *lanes(const ValRef &v) {
        return &arena[v.a];
    }

    // a known integer (index, selector): a decision taken on the draw's data refuses only this draw
    uint32_t const_u32(uint32_t id) {
        const ValRef &v = lanes_val(id);
        if (v.n != 1) {
            fail();
            return {};
        }
        const Lane &l = arena[v.a];
        if (l.kind != L_CONST) {
            fail();
            return {};
        }
        if (l.ext)
            decided_on_draw = true;
        return l.bits;
    }

    void set_result(uint32_t id, const ValRef &v) {
        if (id >= ids.size()) {
            fail();
            return;
        }
        ids[id] = v;
        ids[id].epoch = epoch;
    }

    bool read_words(PtrSpace space, uint32_t set, uint32_t binding, uint64_t address, uint32_t count, uint32_t *out) const {
        if (space == P_BLOCK)
            return io->read_block && io->read_block(set, binding, static_cast<uint32_t>(address), count * 4, out);
        if (space == P_PSB)
            return io->read_memory && io->read_memory(address, count * 4, out);
        if (space == P_TEXTURE) {
            for (uint32_t i = 0; i < count; i++)
                out[i] = io->unit_texture && io->unit_texture(set, static_cast<uint32_t>(address / 4) + i) ? 1 : 0;
            return true;
        }
        return false;
    }

    bool read_external(const PtrVal &p, uint64_t byte_offset, uint32_t &out) {
        const uint64_t address = p.space == P_BLOCK ? static_cast<uint32_t>(p.pos + byte_offset) : p.pos + byte_offset;
        if (!read_words(p.space, p.set, p.binding, address, 1, &out)) {
            read_failed = true;
            return false;
        }
        note_read(p, address, out);
        return true;
    }

    // the scalars of a value of type t laid out in a block / buffer from byte 0
    void collect_offsets(uint32_t t, uint64_t base, std::vector<uint64_t> &out) {
        const Type &ty = type(t);
        switch (ty.kind) {
        case T_BOOL:
        case T_INT:
        case T_FLOAT:
            if (ty.width != 32 && ty.kind != T_BOOL) {
                fail();
                return;
            }
            out.push_back(base);
            return;
        case T_VECTOR:
            for (uint32_t i = 0; i < ty.count; i++)
                collect_offsets(ty.elem, base + 4ull * i, out);
            return;
        case T_ARRAY: {
            if (!decos[t].has_stride) {
                fail();
                return;
            }
            for (uint32_t i = 0; i < ty.count; i++)
                collect_offsets(ty.elem, base + static_cast<uint64_t>(decos[t].stride) * i, out);
            return;
        }
        case T_STRUCT: {
            const auto found = member_offsets.find(t);
            if (found == member_offsets.end() || found->second.size() != ty.members.size()) {
                fail();
                return;
            }
            for (size_t m = 0; m < ty.members.size(); m++)
                collect_offsets(ty.members[m], base + found->second[m], out);
            return;
        }
        default:
            fail();
            return;
        }
    }

    ValRef load(uint32_t result_type, const PtrVal &p) {
        const Type &rt = type(result_type);
        if (p.space == P_HANDLE) {
            ValRef v;
            v.tag = V_HANDLE;
            v.type = result_type;
            v.a = p.var;
            return v;
        }
        if (rt.kind == T_POINTER) {
            fail(); // a loaded pointer (variable pointers) is not modelled
            return {};
        }
        if (!rt.supported) {
            fail();
            return {};
        }
        ValRef v = make_lanes(result_type, rt.lanes);
        Lane *out = lanes(v);
        switch (p.space) {
        case P_MEM:
            if (p.pos + rt.lanes > pool_used) {
                fail();
                return {};
            }
            std::copy_n(&pool[p.pos], rt.lanes, out);
            break;
        case P_BLOCK:
        case P_PSB: {
            std::vector<uint64_t> &offsets = offset_scratch;
            offsets.clear();
            collect_offsets(result_type, 0, offsets);
            if (offsets.size() != rt.lanes) {
                fail();
                return {};
            }
            for (uint32_t i = 0; i < rt.lanes; i++) {
                uint32_t word = 0;
                if (!read_external(p, offsets[i], word)) {
                    fail();
                    return {};
                }
                const bool own = p.space == P_PSB || io->block_decides_per_draw || static_cast<uint32_t>(p.pos + offsets[i]) >= io->block_draw_data;
                out[i] = cst(word, own ? 1 : 0);
            }
            break;
        }
        default: {
            const bool unit = p.space == P_INPUT && p.var < decos.size() && decos[p.var].has_location && decos[p.var].location < 32
                && ((io->unit_inputs >> decos[p.var].location) & 1u);
            for (uint32_t i = 0; i < rt.lanes; i++)
                out[i] = unit ? range(0.0f, 1.0f) : free_lane();
            break;
        }
        }
        return v;
    }

    void store(const PtrVal &p, const ValRef &v) {
        if (p.space != P_MEM) {
            fail(); // memory side effects are not modelled
            return;
        }
        if (v.tag != V_LANES) {
            fail();
            return;
        }
        const Type &pt = type(p.type);
        if (pt.lanes != v.n || p.pos + v.n > pool_used) {
            fail();
            return;
        }
        // the fetched colour must not reach a built-in output (depth, sample mask)
        if (p.var < decos.size() && decos[p.var].has_builtin) {
            for (uint32_t i = 0; i < v.n; i++)
                if (dd(arena[v.a + i])) {
                    fail();
                    return;
                }
        }
        std::copy_n(&arena[v.a], v.n, &pool[p.pos]);
    }

    PtrVal access_chain(const PtrVal &base, const uint32_t *indices, uint32_t index_count) {
        PtrVal p = base;
        uint32_t t = base.type;
        for (uint32_t i = 0; i < index_count; i++) {
            const Type &ty = type(t);
            switch (ty.kind) {
            case T_STRUCT: {
                const uint32_t m = const_u32(indices[i]);
                if (m >= ty.members.size()) {
                    fail();
                    return {};
                }
                if (p.space == P_MEM)
                    p.pos += ty.member_lane_offset[m];
                else if (p.space == P_BLOCK || p.space == P_PSB) {
                    const auto found = member_offsets.find(t);
                    if (found == member_offsets.end() || m >= found->second.size()) {
                        fail();
                        return {};
                    }
                    p.pos += found->second[m];
                }
                t = ty.members[m];
                break;
            }
            case T_ARRAY:
            case T_RUNTIME_ARRAY:
            case T_VECTOR:
            case T_MATRIX: {
                uint32_t idx;
                if (p.space == P_INPUT || p.space == P_OTHER || p.space == P_HANDLE) {
                    // nothing is read from these through the index
                    idx = 0;
                } else {
                    idx = const_u32(indices[i]);
                    if (ty.kind != T_RUNTIME_ARRAY && idx >= ty.count) {
                        fail();
                        return {};
                    }
                }
                const Type &et = type(ty.elem);
                if (p.space == P_MEM) {
                    if (ty.kind == T_RUNTIME_ARRAY) {
                        fail();
                        return {};
                    }
                    p.pos += static_cast<uint64_t>(et.lanes) * idx;
                } else if (p.space == P_BLOCK || p.space == P_PSB) {
                    if (ty.kind == T_VECTOR)
                        p.pos += 4ull * idx;
                    else if (ty.kind == T_MATRIX) {
                        fail();
                        return {};
                    } else {
                        if (!decos[t].has_stride) {
                            fail();
                            return {};
                        }
                        p.pos += static_cast<uint64_t>(decos[t].stride) * idx;
                    }
                }
                t = ty.elem;
                break;
            }
            default:
                fail();
                return {};
            }
        }
        p.type = t;
        return p;
    }

    void init_globals();
    void read_colour(uint32_t write_mask, std::array<Lane, 4> &colour, bool first);
    void read_factors(uint32_t write_mask, const std::array<Lane, 4> &colour, FetchLiftResult &result);
    ValRef call(uint32_t function, std::span<const ValRef> args, int depth);
    void exec_ext(const uint32_t *w, uint32_t wc);
    void exec_generic(const uint32_t *w, uint32_t wc, spv::Op op);
};

bool Module::parse_module(const uint32_t *code, size_t count) {
    if (count < 5 || code[0] != spv::MagicNumber)
        return false;
    words.assign(code, code + count);
    arena = scratch().arena.data();
    pool = scratch().pool.data();
    bound = words[3];
    if (bound == 0 || bound > (1u << 22))
        return false;
    types.assign(bound, Type{});
    decos.assign(bound, Decoration{});
    label_pos.assign(bound, 0);
    uint32_t fetch_uint_var = 0;
    std::vector<uint32_t> fetch_candidates;

    size_t pc = 5;
    Function *current = nullptr;
    bool in_function = false;
    while (pc < words.size()) {
        const uint32_t wc = words[pc] >> 16;
        const auto op = static_cast<spv::Op>(words[pc] & 0xFFFFu);
        if (wc == 0 || pc + wc > words.size())
            return false;
        const uint32_t *w = &words[pc];
        if (op >= spv::OpTypeVoid && op <= spv::OpTypeForwardPointer && wc > 1 && w[1] >= bound)
            return false;
        if ((op == spv::OpConstant || op == spv::OpVariable || op == spv::OpFunction || op == spv::OpFunctionParameter) && (wc < 3 || w[2] >= bound || w[1] >= bound))
            return false;
        switch (op) {
        case spv::OpExtInstImport: {
            const char *name = reinterpret_cast<const char *>(&w[2]);
            if (std::strncmp(name, "GLSL.std.450", (wc - 2) * 4) == 0)
                glsl_set = w[1];
            break;
        }
        case spv::OpEntryPoint:
            if (w[1] == spv::ExecutionModelFragment)
                entry = w[2];
            break;
        case spv::OpDecorate: {
            if (w[1] >= bound)
                return false;
            Decoration &d = decos[w[1]];
            switch (w[2]) {
            case spv::DecorationDescriptorSet: d.has_set = true; d.set = w[3]; break;
            case spv::DecorationBinding: d.has_binding = true; d.binding = w[3]; break;
            case spv::DecorationLocation: d.has_location = true; d.location = w[3]; break;
            case spv::DecorationBuiltIn: d.has_builtin = true; d.builtin = w[3]; break;
            case spv::DecorationArrayStride: d.has_stride = true; d.stride = w[3]; break;
            case spv::DecorationSpecId: d.has_spec_id = true; d.spec_id = w[3]; break;
            default: break;
            }
            break;
        }
        case spv::OpMemberDecorate:
            if (w[3] == spv::DecorationOffset) {
                auto &offsets = member_offsets[w[1]];
                if (offsets.size() <= w[2])
                    offsets.resize(w[2] + 1, 0);
                offsets[w[2]] = w[4];
            }
            break;
        case spv::OpTypeVoid: types[w[1]].kind = T_VOID; break;
        case spv::OpTypeBool:
            types[w[1]] = Type{ .kind = T_BOOL, .supported = true, .width = 32, .lanes = 1 };
            break;
        case spv::OpTypeInt:
            types[w[1]] = Type{ .kind = T_INT, .is_signed = w[3] != 0, .supported = w[2] == 32, .width = w[2], .lanes = 1 };
            break;
        case spv::OpTypeFloat:
            types[w[1]] = Type{ .kind = T_FLOAT, .supported = w[2] == 32 || w[2] == 16, .width = w[2], .lanes = 1 };
            break;
        case spv::OpTypeVector:
        case spv::OpTypeMatrix: {
            const Type &e = types[w[2]];
            types[w[1]] = Type{ .kind = op == spv::OpTypeVector ? T_VECTOR : T_MATRIX, .supported = e.supported, .width = e.width, .elem = w[2], .count = w[3], .lanes = e.lanes * w[3] };
            break;
        }
        case spv::OpTypeArray: {
            // the length is a constant defined before
            const uint32_t length_id = w[3];
            uint32_t length = 0;
            if (length_id < ids.size() && ids[length_id].tag == V_LANES)
                length = arena[ids[length_id].a].bits;
            const Type &e = types[w[2]];
            Type t{ .kind = T_ARRAY, .supported = e.supported && length > 0, .elem = w[2], .count = length };
            t.lanes = e.lanes * length;
            types[w[1]] = t;
            break;
        }
        case spv::OpTypeRuntimeArray:
            types[w[1]] = Type{ .kind = T_RUNTIME_ARRAY, .supported = false, .elem = w[2] };
            break;
        case spv::OpTypeStruct: {
            Type t{ .kind = T_STRUCT, .supported = true };
            for (uint32_t i = 2; i < wc; i++) {
                const Type &m = types[w[i]];
                t.members.push_back(w[i]);
                t.member_lane_offset.push_back(t.lanes);
                t.lanes += m.lanes;
                t.supported = t.supported && m.supported;
            }
            types[w[1]] = t;
            break;
        }
        case spv::OpTypePointer:
        case spv::OpTypeForwardPointer:
            if (op == spv::OpTypePointer)
                types[w[1]] = Type{ .kind = T_POINTER, .elem = w[3], .storage = w[2] };
            break;
        case spv::OpTypeImage:
            types[w[1]] = Type{ .kind = T_IMAGE, .elem = w[2], .dim = w[3] };
            break;
        case spv::OpTypeSampledImage:
            types[w[1]] = Type{ .kind = T_SAMPLED_IMAGE, .elem = w[2] };
            break;
        case spv::OpTypeSampler: types[w[1]].kind = T_SAMPLER; break;
        case spv::OpTypeFunction: types[w[1]].kind = T_FUNCTION; break;
        case spv::OpConstant:
            // array lengths need the value during parsing
            if (ids.size() < bound) {
                ids.assign(bound, ValRef{});
                arena_used = 0;
            }
            if (arena_used >= kArenaLanes)
                return false;
            if (types[w[1]].supported) {
                ValRef v;
                v.tag = V_LANES;
                v.type = w[1];
                v.a = arena_used++;
                v.n = 1;
                arena[v.a] = cst(w[3], 0);
                ids[w[2]] = v;
            }
            break;
        case spv::OpVariable:
            if (!in_function) {
                globals.push_back({ w[2], w[1], w[3], wc > 4 ? w[4] : 0 });
                const Type &pt = types[w[1]];
                if (w[3] == spv::StorageClassUniformConstant) {
                    const Type &it = types[pt.elem];
                    if (it.kind == T_IMAGE && it.dim == spv::DimSubpassData) {
                        const Type &st = types[it.elem];
                        if (st.kind == T_FLOAT)
                            fetch_candidates.push_back(w[2]);
                        else
                            fetch_uint_var = w[2];
                    }
                } else if (w[3] == spv::StorageClassOutput && decos[w[2]].has_location && decos[w[2]].location == 0) {
                    color_var = w[2];
                }
            }
            break;
        case spv::OpFunction:
            if (in_function)
                return false;
            in_function = true;
            current = &functions[w[2]];
            current->body = pc + wc;
            if (globals_end == 0)
                globals_end = pc;
            break;
        case spv::OpFunctionParameter:
            if (current) {
                current->params.push_back(w[2]);
                current->body = pc + wc;
            }
            break;
        case spv::OpFunctionEnd:
            in_function = false;
            current = nullptr;
            break;
        case spv::OpLabel:
            if (w[1] >= bound)
                return false;
            label_pos[w[1]] = pc;
            break;
        default:
            break;
        }
        pc += wc;
    }
    (void)fetch_uint_var;
    globals_begin = 5;
    if (globals_end == 0)
        globals_end = words.size();
    if (!entry || fetch_candidates.size() != 1 || !color_var || !glsl_set)
        return false;
    fetch_var = fetch_candidates[0];
    for (Type &t : types)
        if (t.lanes > kArenaLanes)
            t.supported = false;
    return true;
}

void Module::init_globals() {
    arena_used = 0;
    pool_used = 0;
    ptrs.clear();
    std::fill(ids.begin(), ids.end(), ValRef{});
    size_t pc = globals_begin;
    while (pc < globals_end) {
        const uint32_t wc = words[pc] >> 16;
        const auto op = static_cast<spv::Op>(words[pc] & 0xFFFFu);
        const uint32_t *w = &words[pc];
        switch (op) {
        case spv::OpConstant:
        case spv::OpSpecConstant: {
            const Type &t = types[w[1]];
            if (!t.supported)
                break;
            uint32_t bits = w[3];
            if (op == spv::OpSpecConstant && decos[w[2]].has_spec_id) {
                uint32_t value = 0;
                if (spec_value(decos[w[2]].spec_id, value))
                    bits = value;
            }
            ValRef v = make_lanes(w[1], 1);
            arena[v.a] = is_half(t) ? cstf(half_to_float(static_cast<uint16_t>(bits)), 0) : cst(bits, 0);
            ids[w[2]] = v;
            break;
        }
        case spv::OpConstantTrue:
        case spv::OpConstantFalse:
        case spv::OpSpecConstantTrue:
        case spv::OpSpecConstantFalse: {
            bool value = op == spv::OpConstantTrue || op == spv::OpSpecConstantTrue;
            if ((op == spv::OpSpecConstantTrue || op == spv::OpSpecConstantFalse) && decos[w[2]].has_spec_id) {
                uint32_t spec = 0;
                if (spec_value(decos[w[2]].spec_id, spec))
                    value = spec != 0;
            }
            ValRef v = make_lanes(w[1], 1);
            arena[v.a] = cst(value ? 1u : 0u, 0);
            ids[w[2]] = v;
            break;
        }
        case spv::OpConstantComposite:
        case spv::OpSpecConstantComposite: {
            const Type &t = types[w[1]];
            if (!t.supported)
                break;
            ValRef v = make_lanes(w[1], t.lanes);
            uint32_t at = 0;
            bool ok = true;
            for (uint32_t i = 3; i < wc && ok; i++) {
                if (w[i] >= ids.size() || ids[w[i]].tag != V_LANES) {
                    ok = false;
                    break;
                }
                const ValRef &part = ids[w[i]];
                if (at + part.n > t.lanes) {
                    ok = false;
                    break;
                }
                std::copy_n(&arena[part.a], part.n, &arena[v.a + at]);
                at += part.n;
            }
            if (ok && at == t.lanes)
                ids[w[2]] = v;
            break;
        }
        case spv::OpConstantNull: {
            const Type &t = types[w[1]];
            if (!t.supported)
                break;
            ValRef v = make_lanes(w[1], t.lanes);
            for (uint32_t i = 0; i < t.lanes; i++)
                arena[v.a + i] = cst(0, 0);
            ids[w[2]] = v;
            break;
        }
        case spv::OpSpecConstantOp:
        case spv::OpUndef: {
            const Type &t = types[w[1]];
            if (!t.supported)
                break;
            ValRef v = make_lanes(w[1], t.lanes);
            for (uint32_t i = 0; i < t.lanes; i++)
                arena[v.a + i] = free_lane();
            ids[w[2]] = v;
            break;
        }
        default:
            break;
        }
        pc += wc;
    }
    for (const GlobalVar &g : globals) {
        const Type &pt = type(g.ptr_type);
        PtrVal p;
        p.type = pt.elem;
        p.var = g.id;
        switch (g.storage) {
        case spv::StorageClassPrivate:
        case spv::StorageClassOutput: {
            const Type &t = type(pt.elem);
            if (!t.supported) {
                p.space = P_OTHER;
                break;
            }
            if (pool_used + t.lanes > kPoolLanes) {
                fail();
                return;
            }
            p.space = P_MEM;
            p.pos = pool_used;
            if (g.init && g.init < ids.size() && ids[g.init].tag == V_LANES && ids[g.init].n == t.lanes)
                std::copy_n(&arena[ids[g.init].a], t.lanes, &pool[pool_used]);
            else
                std::fill_n(&pool[pool_used], t.lanes, free_lane());
            pool_used += t.lanes;
            break;
        }
        case spv::StorageClassUniform:
            if (decos[g.id].has_set && decos[g.id].has_binding) {
                p.space = P_BLOCK;
                p.set = decos[g.id].set;
                p.binding = decos[g.id].binding;
            } else {
                p.space = P_OTHER;
            }
            break;
        case spv::StorageClassInput:
            p.space = P_INPUT;
            break;
        case spv::StorageClassUniformConstant:
            p.space = P_HANDLE;
            break;
        default:
            p.space = P_OTHER;
            break;
        }
        ids[g.id] = make_ptr(g.ptr_type, p);
    }
}

void Module::exec_generic(const uint32_t *w, uint32_t wc, spv::Op op) {
    // any instruction with a result that is not modelled: the result is unknown, and depends on dst when an operand does
    bool has_result = false, has_type = false;
    spv::HasResultAndType(op, &has_result, &has_type);
    if (!has_result || !has_type) {
        fail();
        return;
    }
    const Type &rt = type(w[1]);
    if (!rt.supported) {
        fail();
        return;
    }
    bool poisoned = false;
    for (uint32_t i = 3; i < wc; i++) {
        if (w[i] >= ids.size())
            continue; // a literal
        const ValRef &v = ids[w[i]];
        if (v.tag == V_LANES && live(v)) {
            for (uint32_t j = 0; j < v.n; j++)
                poisoned = poisoned || dd(arena[v.a + j]);
        }
    }
    ValRef r = make_lanes(w[1], rt.lanes);
    for (uint32_t i = 0; i < rt.lanes; i++)
        arena[r.a + i] = poisoned ? poison() : free_lane();
    set_result(w[2], r);
}

// the bounds of a function of unknown values
Lane bounded_result(GLSLstd450 inst, const Lane &x, const Lane &y) {
    constexpr float inf = std::numeric_limits<float>::infinity();
    float lo, hi, ylo, yhi;
    switch (inst) {
    case GLSLstd450Fract:
    case GLSLstd450Step:
    case GLSLstd450SmoothStep:
        return range(0.0f, 1.0f);
    case GLSLstd450Sin:
    case GLSLstd450Cos:
        return range(-1.0f, 1.0f);
    case GLSLstd450Sqrt:
        return as_range(x, lo, hi) ? range(std::sqrt(std::max(lo, 0.0f)), std::sqrt(std::max(hi, 0.0f))) : range(0.0f, inf);
    case GLSLstd450Pow:
        if (as_range(x, lo, hi) && hi <= 1.0f && as_range(y, ylo, yhi) && ylo >= 0.0f)
            return range(0.0f, 1.0f);
        return range(0.0f, inf);
    case GLSLstd450Exp:
    case GLSLstd450Exp2:
    case GLSLstd450InverseSqrt:
        return range(0.0f, inf);
    case GLSLstd450Round:
    case GLSLstd450RoundEven:
        return as_range(x, lo, hi) ? range(std::round(lo), std::round(hi)) : free_lane();
    default:
        return free_lane();
    }
}

void Module::exec_ext(const uint32_t *w, uint32_t wc) {
    const uint32_t result_type = w[1];
    const uint32_t result = w[2];
    if (w[3] != glsl_set) {
        exec_generic(w, wc, spv::OpExtInst);
        return;
    }
    const auto inst = static_cast<GLSLstd450>(w[4]);
    const uint32_t argc = wc - 5;
    const Type &rt = type(result_type);
    if (!rt.supported) {
        exec_generic(w, wc, spv::OpExtInst);
        return;
    }
    auto arg = [&](uint32_t i) -> const ValRef & {
        if (i >= argc) {
            fail();
            return kNoVal;
        }
        return lanes_val(w[5 + i]);
    };
    // component i of an argument (a scalar argument of a vector operation is used for every component)
    auto comp = [&](uint32_t a, uint32_t i) -> Lane {
        const ValRef &v = arg(a);
        return arena[v.a + (v.n == 1 ? 0 : i)];
    };

    switch (inst) {
    case GLSLstd450PackHalf2x16: {
        const ValRef &v = arg(0);
        if (v.n != 2 || rt.lanes != 1) {
            fail();
            return;
        }
        ValRef r = make_lanes(result_type, 1);
        arena[r.a] = pack_half(arena[v.a], arena[v.a + 1]);
        set_result(result, r);
        return;
    }
    case GLSLstd450UnpackHalf2x16: {
        const ValRef &v = arg(0);
        if (v.n != 1 || rt.lanes != 2) {
            fail();
            return;
        }
        ValRef r = make_lanes(result_type, 2);
        Lane out[2];
        unpack_half(arena[v.a], out);
        arena[r.a] = out[0];
        arena[r.a + 1] = out[1];
        set_result(result, r);
        return;
    }
    default:
        break;
    }

    ValRef r = make_lanes(result_type, rt.lanes);
    for (uint32_t i = 0; i < rt.lanes; i++) {
        Lane out;
        switch (inst) {
        case GLSLstd450FAbs: {
            out = fabs_lane(comp(0, i));
            break;
        }
        case GLSLstd450FMin:
        case GLSLstd450NMin:
            out = fmin_lane(comp(0, i), comp(1, i));
            break;
        case GLSLstd450FMax:
        case GLSLstd450NMax:
            out = fmax_lane(comp(0, i), comp(1, i));
            break;
        case GLSLstd450FClamp:
        case GLSLstd450NClamp:
            out = fmin_lane(fmax_lane(comp(0, i), comp(1, i)), comp(2, i));
            break;
        case GLSLstd450Fma:
            out = fadd(fmul(comp(0, i), comp(1, i)), comp(2, i));
            break;
        case GLSLstd450FMix: {
            const Lane x = comp(0, i), y = comp(1, i), a = comp(2, i);
            if (x.kind == L_CONST && y.kind == L_CONST && a.kind == L_CONST)
                out = cstf(fv(x) * (1.0f - fv(a)) + fv(y) * fv(a), x.ext | y.ext | a.ext);
            else {
                float lo, hi, unused;
                if (!dd(x) && !dd(y) && as_range(a, lo, hi) && lo >= 0.0f && hi <= 1.0f && as_range(x, unused, unused) && as_range(y, unused, unused))
                    out = either(x, y); // between the two
                else
                    out = fadd(fmul(x, fadd(cstf(1.0f, 0), fneg(a))), fmul(y, a));
            }
            break;
        }
        default: {
            // every other function is computed for known values only
            const uint32_t n = argc;
            bool all_const = n > 0 && n <= 3;
            Lane in[3];
            uint8_t ext = 0;
            for (uint32_t a = 0; a < n && a < 3; a++) {
                in[a] = comp(a, i);
                all_const = all_const && in[a].kind == L_CONST;
                ext |= in[a].ext;
            }
            if (!all_const) {
                bool p = false;
                for (uint32_t a = 0; a < n && a < 3; a++)
                    p = p || dd(in[a]);
                out = p ? poison() : bounded_result(inst, in[0], in[1]);
                break;
            }
            const float x = fv(in[0]);
            const float y = n > 1 ? fv(in[1]) : 0.0f;
            const float z = n > 2 ? fv(in[2]) : 0.0f;
            const int32_t sx = static_cast<int32_t>(in[0].bits), sy = n > 1 ? static_cast<int32_t>(in[1].bits) : 0, sz = n > 2 ? static_cast<int32_t>(in[2].bits) : 0;
            const uint32_t ux = in[0].bits, uy = n > 1 ? in[1].bits : 0, uz = n > 2 ? in[2].bits : 0;
            bool known = true;
            float f = 0.0f;
            uint32_t bits = 0;
            bool is_int = false;
            switch (inst) {
            case GLSLstd450Round: f = std::round(x); break;
            case GLSLstd450RoundEven: f = std::nearbyint(x); break;
            case GLSLstd450Trunc: f = std::trunc(x); break;
            case GLSLstd450FSign: f = x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f); break;
            case GLSLstd450Floor: f = std::floor(x); break;
            case GLSLstd450Ceil: f = std::ceil(x); break;
            case GLSLstd450Fract: f = x - std::floor(x); break;
            case GLSLstd450Sqrt: f = std::sqrt(x); break;
            case GLSLstd450InverseSqrt: f = 1.0f / std::sqrt(x); break;
            case GLSLstd450Exp: f = std::exp(x); break;
            case GLSLstd450Exp2: f = std::exp2(x); break;
            case GLSLstd450Log: f = std::log(x); break;
            case GLSLstd450Log2: f = std::log2(x); break;
            case GLSLstd450Pow: f = std::pow(x, y); break;
            case GLSLstd450Sin: f = std::sin(x); break;
            case GLSLstd450Cos: f = std::cos(x); break;
            case GLSLstd450Step: f = y < x ? 0.0f : 1.0f; break;
            case GLSLstd450SmoothStep: {
                const float t = std::clamp((z - x) / (y - x), 0.0f, 1.0f);
                f = t * t * (3.0f - 2.0f * t);
                break;
            }
            case GLSLstd450SAbs: is_int = true; bits = static_cast<uint32_t>(sx < 0 ? -static_cast<int64_t>(sx) : sx); break;
            case GLSLstd450SSign: is_int = true; bits = static_cast<uint32_t>(sx > 0 ? 1 : (sx < 0 ? -1 : 0)); break;
            case GLSLstd450UMin: is_int = true; bits = std::min(ux, uy); break;
            case GLSLstd450UMax: is_int = true; bits = std::max(ux, uy); break;
            case GLSLstd450SMin: is_int = true; bits = static_cast<uint32_t>(std::min(sx, sy)); break;
            case GLSLstd450SMax: is_int = true; bits = static_cast<uint32_t>(std::max(sx, sy)); break;
            case GLSLstd450UClamp: is_int = true; bits = std::min(std::max(ux, uy), uz); break;
            case GLSLstd450SClamp: is_int = true; bits = static_cast<uint32_t>(std::min(std::max(sx, sy), sz)); break;
            default: known = false; break;
            }
            if (!known)
                out = free_lane();
            else
                out = is_int ? cst(bits, ext) : cstf(f, ext);
            break;
        }
        }
        arena[r.a + i] = is_half(rt) ? round_to_half(out) : out;
    }
    set_result(result, r);
}

int32_t float_to_int_sat(float f) {
    if (std::isnan(f))
        return 0;
    if (f >= 2147483647.0f)
        return std::numeric_limits<int32_t>::max();
    if (f <= -2147483648.0f)
        return std::numeric_limits<int32_t>::min();
    return static_cast<int32_t>(f);
}

uint32_t float_to_uint_sat(float f) {
    if (std::isnan(f) || f <= 0.0f)
        return 0;
    if (f >= 4294967295.0f)
        return std::numeric_limits<uint32_t>::max();
    return static_cast<uint32_t>(f);
}

ValRef Module::call(uint32_t function, std::span<const ValRef> args, int depth) {
    if (depth > kCallDepth) {
        fail();
        return {};
    }
    const auto found = functions.find(function);
    if (found == functions.end()) {
        fail();
        return {};
    }
    const Function &fn = found->second;
    if (fn.params.size() != args.size()) {
        fail();
        return {};
    }
    for (size_t i = 0; i < args.size(); i++)
        set_result(fn.params[i], args[i]);

    size_t pc = fn.body;
    uint32_t prev_label = 0, cur_label = 0;
    auto jump = [&](uint32_t label) {
        if (label >= label_pos.size() || !label_pos[label]) {
            fail();
            return;
        }
        pc = label_pos[label];
    };

    while (true) {
        if (failed || killed)
            return {};
        if (++steps > kStepLimit || pc >= words.size()) {
            fail();
            return {};
        }
        const uint32_t *w = &words[pc];
        const uint32_t wc = w[0] >> 16;
        const auto op = static_cast<spv::Op>(w[0] & 0xFFFFu);
        size_t next = pc + wc;

        // component-wise operations on lanes
        const auto unary = [&](auto fn) {
            const ValRef &a = lanes_val(w[3]);
            const Type &rt = type(w[1]);
            if (!rt.supported || rt.lanes != a.n) {
                fail();
                return;
            }
            ValRef r = make_lanes(w[1], rt.lanes);
            for (uint32_t i = 0; i < rt.lanes; i++) {
                const Lane out = fn(arena[a.a + i]);
                arena[r.a + i] = is_half(rt) ? round_to_half(out) : out;
            }
            set_result(w[2], r);
        };
        const auto binary = [&](auto fn) {
            const ValRef &a = lanes_val(w[3]);
            const ValRef &b = lanes_val(w[4]);
            const Type &rt = type(w[1]);
            if (!rt.supported || rt.lanes != a.n || rt.lanes != b.n) {
                fail();
                return;
            }
            ValRef r = make_lanes(w[1], rt.lanes);
            for (uint32_t i = 0; i < rt.lanes; i++) {
                const Lane out = fn(arena[a.a + i], arena[b.a + i]);
                arena[r.a + i] = is_half(rt) ? round_to_half(out) : out;
            }
            set_result(w[2], r);
        };
        // an operation computed on known values only
        const auto int_unary = [&](auto fn) {
            unary([&](const Lane &a) { return a.kind == L_CONST ? cst(fn(a.bits), a.ext) : opaque(a); });
        };
        const auto int_binary = [&](auto fn) {
            binary([&](const Lane &a, const Lane &b) { return both_const(a, b) ? cst(fn(a.bits, b.bits), a.ext | b.ext) : opaque(a, b); });
        };
        const auto float_cmp = [&](auto fn) {
            binary([&](const Lane &a, const Lane &b) {
                if (both_const(a, b))
                    return cst(fn(fv(a), fv(b)) ? 1u : 0u, a.ext | b.ext);
                // The answer is known when it is the same for all values of both sides (the saturation of a half). An ordering has it at the
                // ends of the bounds, an equality only where they do not meet.
                float alo, ahi, blo, bhi;
                if (value_bounds(a, alo, ahi) && value_bounds(b, blo, bhi)) {
                    const bool first = fn(alo, blo);
                    const bool ordering = fn(0.0f, 1.0f) != fn(1.0f, 0.0f);
                    if (ordering ? (first == fn(alo, bhi) && first == fn(ahi, blo) && first == fn(ahi, bhi)) : (ahi < blo || bhi < alo))
                        return cst(first ? 1u : 0u, a.ext | b.ext);
                    if ((dd(a) || dd(b)) && (a.ext | b.ext))
                        refused_by_bounds = true;
                }
                return opaque(a, b);
            });
        };

        switch (op) {
        case spv::OpNop:
        case spv::OpLine:
        case spv::OpNoLine:
        case spv::OpSelectionMerge:
        case spv::OpLoopMerge:
        case spv::OpMemoryBarrier:
        case spv::OpControlBarrier:
            break;
        case spv::OpLabel:
            prev_label = cur_label;
            cur_label = w[1];
            break;
        case spv::OpBranch:
            jump(w[1]);
            continue;
        case spv::OpBranchConditional: {
            const ValRef &c = lanes_val(w[1]);
            if (failed)
                return {};
            const Lane &l = arena[c.a];
            if (l.kind != L_CONST) {
                if (dd(l)) {
                    fail();
                    return {};
                }
                jump(choose_way() ? w[2] : w[3]);
                continue;
            }
            if (l.ext)
                decided_on_draw = true;
            jump(l.bits ? w[2] : w[3]);
            continue;
        }
        case spv::OpSwitch: {
            const uint32_t selector = const_u32(w[1]);
            uint32_t target = w[2];
            for (uint32_t i = 3; i + 1 < wc; i += 2) {
                if (w[i] == selector) {
                    target = w[i + 1];
                    break;
                }
            }
            jump(target);
            continue;
        }
        case spv::OpReturn:
            return ValRef{};
        case spv::OpReturnValue:
            return val(w[1]);
        case spv::OpPhi: {
            bool done = false;
            for (uint32_t i = 3; i + 1 < wc; i += 2) {
                if (w[i + 1] == prev_label) {
                    set_result(w[2], val(w[i]));
                    done = true;
                    break;
                }
            }
            if (!done) {
                fail();
                return {};
            }
            break;
        }
        case spv::OpFunctionCall: {
            std::array<ValRef, kCallArgs> call_args;
            if (wc - 4 > kCallArgs) {
                fail();
                return {};
            }
            for (uint32_t i = 4; i < wc; i++)
                call_args[i - 4] = val(w[i]);
            if (failed)
                return {};
            const ValRef r = call(w[3], std::span(call_args).first(wc - 4), depth + 1);
            if (failed || killed)
                return {};
            if (type(w[1]).kind != T_VOID)
                set_result(w[2], r);
            break;
        }
        case spv::OpVariable: {
            const Type &pt = type(w[1]);
            const Type &t = type(pt.elem);
            PtrVal p;
            p.type = pt.elem;
            p.var = w[2];
            if (!t.supported) {
                p.space = P_OTHER;
            } else {
                if (pool_used + t.lanes > kPoolLanes) {
                    fail();
                    return {};
                }
                p.space = P_MEM;
                p.pos = pool_used;
                if (wc > 4) {
                    const ValRef &init = lanes_val(w[4]);
                    if (init.n != t.lanes) {
                        fail();
                        return {};
                    }
                    std::copy_n(&arena[init.a], t.lanes, &pool[pool_used]);
                } else {
                    std::fill_n(&pool[pool_used], t.lanes, free_lane());
                }
                pool_used += t.lanes;
            }
            set_result(w[2], make_ptr(w[1], p));
            break;
        }
        case spv::OpLoad: {
            const ValRef &p = val(w[3]);
            if (p.tag != V_PTR) {
                fail();
                return {};
            }
            const PtrVal pv = ptrs[p.a];
            set_result(w[2], load(w[1], pv));
            break;
        }
        case spv::OpStore: {
            const ValRef &p = val(w[1]);
            if (p.tag != V_PTR) {
                fail();
                return {};
            }
            const PtrVal pv = ptrs[p.a];
            store(pv, val(w[2]));
            break;
        }
        case spv::OpAccessChain:
        case spv::OpInBoundsAccessChain: {
            const ValRef &b = val(w[3]);
            if (b.tag != V_PTR) {
                fail();
                return {};
            }
            const PtrVal base = ptrs[b.a];
            const PtrVal p = access_chain(base, &w[4], wc - 4);
            if (type(type(w[1]).elem).kind != type(p.type).kind) {
                fail();
                return {};
            }
            set_result(w[2], make_ptr(w[1], p));
            break;
        }
        case spv::OpCopyObject:
        case spv::OpCopyLogical:
            set_result(w[2], val(w[3]));
            break;
        case spv::OpBitcast: {
            const Type &rt = type(w[1]);
            const ValRef &s = val(w[3]);
            if (rt.kind == T_POINTER) {
                // a buffer address (uvec2) becomes a physical storage buffer pointer
                if (rt.storage != spv::StorageClassPhysicalStorageBuffer || s.tag != V_LANES || s.n != 2) {
                    fail();
                    return {};
                }
                const Lane &lo = arena[s.a], &hi = arena[s.a + 1];
                if (lo.kind != L_CONST || hi.kind != L_CONST) {
                    fail();
                    return {};
                }
                if (lo.ext || hi.ext)
                    decided_on_draw = true;
                PtrVal p;
                p.space = P_PSB;
                p.type = rt.elem;
                p.pos = static_cast<uint64_t>(lo.bits) | (static_cast<uint64_t>(hi.bits) << 32);
                set_result(w[2], make_ptr(w[1], p));
                break;
            }
            const bool to_halves = is_half(rt), from_halves = s.tag == V_LANES && is_half(type(s.type));
            if (s.tag == V_LANES && rt.supported && to_halves != from_halves) {
                // two halves share one 32-bit lane
                if (to_halves ? rt.lanes != 2 * s.n : 2 * rt.lanes != s.n) {
                    fail();
                    return {};
                }
                const uint32_t from = s.a, words32 = to_halves ? s.n : rt.lanes;
                ValRef r = make_lanes(w[1], rt.lanes);
                for (uint32_t i = 0; i < words32; i++) {
                    if (to_halves)
                        unpack_half(Lane(arena[from + i]), &arena[r.a + 2 * i]);
                    else
                        arena[r.a + i] = pack_half(arena[from + 2 * i], arena[from + 2 * i + 1]);
                }
                set_result(w[2], r);
                break;
            }
            if (s.tag != V_LANES || !rt.supported || rt.lanes != s.n) {
                fail();
                return {};
            }
            // the same 32-bit lanes seen as another type
            ValRef r = s;
            r.type = w[1];
            set_result(w[2], r);
            break;
        }
        case spv::OpUndef: {
            const Type &rt = type(w[1]);
            if (!rt.supported) {
                fail();
                return {};
            }
            ValRef r = make_lanes(w[1], rt.lanes);
            for (uint32_t i = 0; i < rt.lanes; i++)
                arena[r.a + i] = free_lane();
            set_result(w[2], r);
            break;
        }
        case spv::OpCompositeConstruct: {
            const Type &rt = type(w[1]);
            if (!rt.supported) {
                fail();
                return {};
            }
            ValRef r = make_lanes(w[1], rt.lanes);
            uint32_t at = 0;
            for (uint32_t i = 3; i < wc; i++) {
                const ValRef &part = lanes_val(w[i]);
                if (at + part.n > rt.lanes) {
                    fail();
                    return {};
                }
                std::copy_n(&arena[part.a], part.n, &arena[r.a + at]);
                at += part.n;
            }
            if (at != rt.lanes) {
                fail();
                return {};
            }
            set_result(w[2], r);
            break;
        }
        case spv::OpCompositeExtract:
        case spv::OpCompositeInsert: {
            const bool insert = op == spv::OpCompositeInsert;
            const ValRef &object = insert ? lanes_val(w[3]) : ValRef{};
            const ValRef &composite = lanes_val(insert ? w[4] : w[3]);
            uint32_t t = composite.type, offset = 0;
            for (uint32_t i = insert ? 5 : 4; i < wc; i++) {
                const Type &ty = type(t);
                const uint32_t index = w[i];
                if (ty.kind == T_STRUCT) {
                    if (index >= ty.members.size()) {
                        fail();
                        return {};
                    }
                    offset += ty.member_lane_offset[index];
                    t = ty.members[index];
                } else if (ty.kind == T_VECTOR || ty.kind == T_MATRIX || ty.kind == T_ARRAY) {
                    if (index >= ty.count) {
                        fail();
                        return {};
                    }
                    offset += type(ty.elem).lanes * index;
                    t = ty.elem;
                } else {
                    fail();
                    return {};
                }
            }
            const uint32_t n = type(t).lanes;
            if (offset + n > composite.n) {
                fail();
                return {};
            }
            if (insert) {
                if (object.n != n) {
                    fail();
                    return {};
                }
                ValRef r = make_lanes(w[1], composite.n);
                std::copy_n(&arena[composite.a], composite.n, &arena[r.a]);
                std::copy_n(&arena[object.a], n, &arena[r.a + offset]);
                set_result(w[2], r);
            } else {
                ValRef r = make_lanes(w[1], n);
                std::copy_n(&arena[composite.a + offset], n, &arena[r.a]);
                set_result(w[2], r);
            }
            break;
        }
        case spv::OpVectorShuffle: {
            const ValRef &a = lanes_val(w[3]);
            const ValRef &b = lanes_val(w[4]);
            const Type &rt = type(w[1]);
            if (rt.lanes != wc - 5) {
                fail();
                return {};
            }
            ValRef r = make_lanes(w[1], rt.lanes);
            for (uint32_t i = 0; i < rt.lanes; i++) {
                const uint32_t c = w[5 + i];
                if (c == 0xFFFFFFFFu)
                    arena[r.a + i] = free_lane();
                else if (c < a.n)
                    arena[r.a + i] = arena[a.a + c];
                else if (c - a.n < b.n)
                    arena[r.a + i] = arena[b.a + (c - a.n)];
                else {
                    fail();
                    return {};
                }
            }
            set_result(w[2], r);
            break;
        }
        case spv::OpVectorExtractDynamic: {
            const ValRef &v = lanes_val(w[3]);
            const ValRef &idx = lanes_val(w[4]);
            ValRef r = make_lanes(w[1], 1);
            const Lane &il = arena[idx.a];
            if (il.kind == L_CONST) {
                if (il.ext)
                    decided_on_draw = true;
                arena[r.a] = il.bits < v.n ? arena[v.a + il.bits] : free_lane();
            } else {
                bool p = dd(il);
                for (uint32_t i = 0; i < v.n; i++)
                    p = p || dd(arena[v.a + i]);
                arena[r.a] = p ? poison() : free_lane();
            }
            set_result(w[2], r);
            break;
        }
        case spv::OpVectorInsertDynamic: {
            const ValRef &v = lanes_val(w[3]);
            const ValRef &c = lanes_val(w[4]);
            const ValRef &idx = lanes_val(w[5]);
            ValRef r = make_lanes(w[1], v.n);
            std::copy_n(&arena[v.a], v.n, &arena[r.a]);
            const Lane &il = arena[idx.a];
            if (il.kind == L_CONST) {
                if (il.ext)
                    decided_on_draw = true;
                if (il.bits < v.n)
                    arena[r.a + il.bits] = arena[c.a];
            } else {
                const bool p = dd(il) || dd(arena[c.a]);
                for (uint32_t i = 0; i < v.n; i++)
                    arena[r.a + i] = (p || dd(arena[r.a + i])) ? poison() : free_lane();
            }
            set_result(w[2], r);
            break;
        }
        case spv::OpSelect: {
            const ValRef &c = lanes_val(w[3]);
            const ValRef &a = lanes_val(w[4]);
            const ValRef &b = lanes_val(w[5]);
            const Type &rt = type(w[1]);
            if (!rt.supported || a.n != rt.lanes || b.n != rt.lanes || (c.n != 1 && c.n != rt.lanes)) {
                fail();
                return {};
            }
            ValRef r = make_lanes(w[1], rt.lanes);
            for (uint32_t i = 0; i < rt.lanes; i++) {
                const Lane &cl = arena[c.a + (c.n == 1 ? 0 : i)];
                const Lane &x = arena[a.a + i], &y = arena[b.a + i];
                Lane out;
                if (cl.kind == L_CONST) {
                    if (cl.ext)
                        decided_on_draw = true;
                    out = cl.bits ? x : y;
                } else if (dd(cl)) {
                    out = poison();
                } else if (same_lane(x, y)) {
                    out = x;
                } else {
                    out = either(x, y);
                }
                arena[r.a + i] = out;
            }
            set_result(w[2], r);
            break;
        }
        case spv::OpFAdd: binary(fadd); break;
        case spv::OpFSub: binary([](const Lane &a, const Lane &b) { return fadd(a, fneg(b)); }); break;
        case spv::OpFMul: binary(fmul); break;
        case spv::OpFDiv:
            binary([](const Lane &a, const Lane &b) {
                if (both_const(a, b))
                    return cstf(fv(a) / fv(b), a.ext | b.ext);
                if (a.kind == L_SCALED && b.kind == L_CONST && fv(b) != 0.0f)
                    return scaled(a.ch[0], a.k[0] / fv(b));
                if ((a.kind == L_RANGE || a.kind == L_AFFINE) && b.kind == L_CONST && std::isfinite(1.0f / fv(b)))
                    return fmul(a, cstf(1.0f / fv(b), b.ext));
                return opaque(a, b);
            });
            break;
        case spv::OpFNegate: unary(fneg); break;
        case spv::OpFRem:
        case spv::OpFMod:
            binary([&](const Lane &a, const Lane &b) {
                if (!both_const(a, b))
                    return opaque(a, b);
                const float x = fv(a), y = fv(b);
                const float res = op == spv::OpFRem ? std::fmod(x, y) : x - y * std::floor(x / y);
                return cstf(res, a.ext | b.ext);
            });
            break;
        case spv::OpVectorTimesScalar: {
            const ValRef &v = lanes_val(w[3]);
            const ValRef &s = lanes_val(w[4]);
            if (s.n != 1) {
                fail();
                return {};
            }
            ValRef r = make_lanes(w[1], v.n);
            for (uint32_t i = 0; i < v.n; i++)
                arena[r.a + i] = fmul(arena[v.a + i], arena[s.a]);
            set_result(w[2], r);
            break;
        }
        case spv::OpDot: {
            const ValRef &a = lanes_val(w[3]);
            const ValRef &b = lanes_val(w[4]);
            if (a.n != b.n || a.n == 0) {
                fail();
                return {};
            }
            Lane sum = fmul(arena[a.a], arena[b.a]);
            for (uint32_t i = 1; i < a.n; i++)
                sum = fadd(sum, fmul(arena[a.a + i], arena[b.a + i]));
            ValRef r = make_lanes(w[1], 1);
            arena[r.a] = sum;
            set_result(w[2], r);
            break;
        }
        case spv::OpIsNan:
        case spv::OpIsInf:
            unary([&](const Lane &a) {
                if (a.kind == L_CONST)
                    return cst((op == spv::OpIsNan ? std::isnan(fv(a)) : std::isinf(fv(a))) ? 1u : 0u, a.ext);
                if (is_affine(a))
                    return cst(0, 0); // finite bounds
                return opaque(a);
            });
            break;
        case spv::OpFOrdEqual: float_cmp([](float a, float b) { return a == b; }); break;
        case spv::OpFUnordEqual: float_cmp([](float a, float b) { return a == b || std::isnan(a) || std::isnan(b); }); break;
        case spv::OpFOrdNotEqual: float_cmp([](float a, float b) { return a != b && !std::isnan(a) && !std::isnan(b); }); break;
        case spv::OpFUnordNotEqual: float_cmp([](float a, float b) { return a != b; }); break;
        case spv::OpFOrdLessThan: float_cmp([](float a, float b) { return a < b; }); break;
        case spv::OpFUnordLessThan: float_cmp([](float a, float b) { return !(a >= b); }); break;
        case spv::OpFOrdGreaterThan: float_cmp([](float a, float b) { return a > b; }); break;
        case spv::OpFUnordGreaterThan: float_cmp([](float a, float b) { return !(a <= b); }); break;
        case spv::OpFOrdLessThanEqual: float_cmp([](float a, float b) { return a <= b; }); break;
        case spv::OpFUnordLessThanEqual: float_cmp([](float a, float b) { return !(a > b); }); break;
        case spv::OpFOrdGreaterThanEqual: float_cmp([](float a, float b) { return a >= b; }); break;
        case spv::OpFUnordGreaterThanEqual: float_cmp([](float a, float b) { return !(a < b); }); break;
        case spv::OpIAdd: int_binary([](uint32_t a, uint32_t b) { return a + b; }); break;
        case spv::OpISub: int_binary([](uint32_t a, uint32_t b) { return a - b; }); break;
        case spv::OpIMul: int_binary([](uint32_t a, uint32_t b) { return a * b; }); break;
        case spv::OpUDiv: int_binary([](uint32_t a, uint32_t b) { return b ? a / b : 0u; }); break;
        case spv::OpUMod: int_binary([](uint32_t a, uint32_t b) { return b ? a % b : 0u; }); break;
        case spv::OpSDiv:
            int_binary([](uint32_t a, uint32_t b) {
                const int32_t x = static_cast<int32_t>(a), y = static_cast<int32_t>(b);
                return (y == 0 || (x == std::numeric_limits<int32_t>::min() && y == -1)) ? 0u : static_cast<uint32_t>(x / y);
            });
            break;
        case spv::OpSRem:
        case spv::OpSMod:
            int_binary([&](uint32_t a, uint32_t b) {
                const int32_t x = static_cast<int32_t>(a), y = static_cast<int32_t>(b);
                if (y == 0 || (x == std::numeric_limits<int32_t>::min() && y == -1))
                    return 0u;
                int32_t r = x % y;
                if (op == spv::OpSMod && r != 0 && ((r < 0) != (y < 0)))
                    r += y;
                return static_cast<uint32_t>(r);
            });
            break;
        case spv::OpSNegate: int_unary([](uint32_t a) { return 0u - a; }); break;
        case spv::OpNot: int_unary([](uint32_t a) { return ~a; }); break;
        case spv::OpBitwiseAnd: binary(bit_and); break;
        case spv::OpBitwiseOr: binary(bit_or); break;
        case spv::OpBitwiseXor: int_binary([](uint32_t a, uint32_t b) { return a ^ b; }); break;
        case spv::OpShiftLeftLogical:
        case spv::OpShiftRightLogical:
            binary([&](const Lane &a, const Lane &b) {
                const bool left = op == spv::OpShiftLeftLogical;
                if (both_const(a, b))
                    return cst(b.bits < 32 ? (left ? a.bits << b.bits : a.bits >> b.bits) : 0u, a.ext | b.ext);
                if (b.kind != L_CONST || b.bits != 16)
                    return opaque(a, b);
                HalfLane x[2];
                split_halves(a, x);
                return left ? join_halves(known_half(0), x[0], a.ext) : join_halves(x[1], known_half(0), a.ext);
            });
            break;
        case spv::OpShiftRightArithmetic:
            int_binary([](uint32_t a, uint32_t b) { return static_cast<uint32_t>(static_cast<int32_t>(a) >> std::min<uint32_t>(b, 31)); });
            break;
        case spv::OpBitReverse:
            int_unary([](uint32_t a) {
                uint32_t r = 0;
                for (int i = 0; i < 32; i++)
                    r |= ((a >> i) & 1u) << (31 - i);
                return r;
            });
            break;
        case spv::OpBitCount:
            int_unary([](uint32_t a) {
                uint32_t n = 0;
                for (; a; a &= a - 1)
                    n++;
                return n;
            });
            break;
        case spv::OpBitFieldInsert:
        case spv::OpBitFieldSExtract:
        case spv::OpBitFieldUExtract: {
            const bool insert = op == spv::OpBitFieldInsert;
            const ValRef &base = lanes_val(w[3]);
            const ValRef &ins = insert ? lanes_val(w[4]) : base;
            const uint32_t offset_id = insert ? w[5] : w[4];
            const uint32_t count_id = insert ? w[6] : w[5];
            const ValRef &ov = lanes_val(offset_id);
            const ValRef &cv = lanes_val(count_id);
            const Lane &ol = arena[ov.a], &cl = arena[cv.a];
            ValRef r = make_lanes(w[1], base.n);
            for (uint32_t i = 0; i < base.n; i++) {
                const Lane &bl = arena[base.a + i];
                const Lane &il = arena[ins.a + (ins.n == 1 ? 0 : i)];
                if (ol.kind == L_CONST && cl.kind == L_CONST && cl.bits == 16 && (ol.bits == 0 || ol.bits == 16) && op != spv::OpBitFieldSExtract
                    && (bl.kind != L_CONST || il.kind != L_CONST)) {
                    // a whole half moves
                    HalfLane x[2], y[2];
                    split_halves(bl, x);
                    split_halves(il, y);
                    const uint32_t at = ol.bits / 16;
                    if (insert)
                        x[at] = y[0];
                    arena[r.a + i] = insert ? join_halves(x[0], x[1], bl.ext | il.ext) : join_halves(x[at], known_half(0), bl.ext);
                    continue;
                }
                if (bl.kind != L_CONST || il.kind != L_CONST || ol.kind != L_CONST || cl.kind != L_CONST) {
                    const bool p = dd(bl) || dd(il) || dd(ol) || dd(cl);
                    arena[r.a + i] = p ? poison() : free_lane();
                    continue;
                }
                const uint32_t off = ol.bits & 31u, cnt = std::min<uint32_t>(cl.bits, 32u - off);
                const uint32_t mask = cnt == 32 ? 0xFFFFFFFFu : ((1u << cnt) - 1u);
                uint32_t res;
                if (insert) {
                    res = (bl.bits & ~(mask << off)) | ((il.bits & mask) << off);
                } else {
                    res = (bl.bits >> off) & mask;
                    if (op == spv::OpBitFieldSExtract && cnt > 0 && cnt < 32 && (res >> (cnt - 1)) & 1u)
                        res |= ~mask;
                }
                arena[r.a + i] = cst(res, bl.ext | il.ext | ol.ext | cl.ext);
            }
            set_result(w[2], r);
            break;
        }
        case spv::OpIAddCarry:
        case spv::OpISubBorrow:
        case spv::OpUMulExtended:
        case spv::OpSMulExtended: {
            const ValRef &a = lanes_val(w[3]);
            const ValRef &b = lanes_val(w[4]);
            const Type &rt = type(w[1]);
            if (rt.kind != T_STRUCT || rt.lanes != 2 * a.n || a.n != b.n) {
                fail();
                return {};
            }
            ValRef r = make_lanes(w[1], rt.lanes);
            for (uint32_t i = 0; i < a.n; i++) {
                const Lane &x = arena[a.a + i], &y = arena[b.a + i];
                Lane lo, hi;
                if (both_const(x, y)) {
                    const uint8_t ext = x.ext | y.ext;
                    uint64_t res;
                    switch (op) {
                    case spv::OpIAddCarry:
                        res = static_cast<uint64_t>(x.bits) + y.bits;
                        lo = cst(static_cast<uint32_t>(res), ext);
                        hi = cst(static_cast<uint32_t>(res >> 32), ext);
                        break;
                    case spv::OpISubBorrow:
                        lo = cst(x.bits - y.bits, ext);
                        hi = cst(x.bits < y.bits ? 1u : 0u, ext);
                        break;
                    case spv::OpUMulExtended:
                        res = static_cast<uint64_t>(x.bits) * y.bits;
                        lo = cst(static_cast<uint32_t>(res), ext);
                        hi = cst(static_cast<uint32_t>(res >> 32), ext);
                        break;
                    default: {
                        const int64_t s = static_cast<int64_t>(static_cast<int32_t>(x.bits)) * static_cast<int32_t>(y.bits);
                        lo = cst(static_cast<uint32_t>(s), ext);
                        hi = cst(static_cast<uint32_t>(static_cast<uint64_t>(s) >> 32), ext);
                        break;
                    }
                    }
                } else {
                    lo = hi = opaque(x, y);
                }
                // struct { result vector, carry vector }
                arena[r.a + i] = lo;
                arena[r.a + a.n + i] = hi;
            }
            set_result(w[2], r);
            break;
        }
        case spv::OpIEqual: int_binary([](uint32_t a, uint32_t b) { return a == b ? 1u : 0u; }); break;
        case spv::OpINotEqual: int_binary([](uint32_t a, uint32_t b) { return a != b ? 1u : 0u; }); break;
        case spv::OpUGreaterThan: int_binary([](uint32_t a, uint32_t b) { return a > b ? 1u : 0u; }); break;
        case spv::OpUGreaterThanEqual: int_binary([](uint32_t a, uint32_t b) { return a >= b ? 1u : 0u; }); break;
        case spv::OpULessThan: int_binary([](uint32_t a, uint32_t b) { return a < b ? 1u : 0u; }); break;
        case spv::OpULessThanEqual: int_binary([](uint32_t a, uint32_t b) { return a <= b ? 1u : 0u; }); break;
        case spv::OpSGreaterThan: int_binary([](uint32_t a, uint32_t b) { return static_cast<int32_t>(a) > static_cast<int32_t>(b) ? 1u : 0u; }); break;
        case spv::OpSGreaterThanEqual: int_binary([](uint32_t a, uint32_t b) { return static_cast<int32_t>(a) >= static_cast<int32_t>(b) ? 1u : 0u; }); break;
        case spv::OpSLessThan: int_binary([](uint32_t a, uint32_t b) { return static_cast<int32_t>(a) < static_cast<int32_t>(b) ? 1u : 0u; }); break;
        case spv::OpSLessThanEqual: int_binary([](uint32_t a, uint32_t b) { return static_cast<int32_t>(a) <= static_cast<int32_t>(b) ? 1u : 0u; }); break;
        case spv::OpLogicalEqual: int_binary([](uint32_t a, uint32_t b) { return (a != 0) == (b != 0) ? 1u : 0u; }); break;
        case spv::OpLogicalNotEqual: int_binary([](uint32_t a, uint32_t b) { return (a != 0) != (b != 0) ? 1u : 0u; }); break;
        case spv::OpLogicalOr: int_binary([](uint32_t a, uint32_t b) { return (a || b) ? 1u : 0u; }); break;
        case spv::OpLogicalAnd: int_binary([](uint32_t a, uint32_t b) { return (a && b) ? 1u : 0u; }); break;
        case spv::OpLogicalNot: int_unary([](uint32_t a) { return a ? 0u : 1u; }); break;
        case spv::OpAny:
        case spv::OpAll: {
            const ValRef &v = lanes_val(w[3]);
            ValRef r = make_lanes(w[1], 1);
            bool all_const = true, any = false, all = true, p = false;
            uint8_t ext = 0;
            for (uint32_t i = 0; i < v.n; i++) {
                const Lane &l = arena[v.a + i];
                all_const = all_const && l.kind == L_CONST;
                p = p || dd(l);
                ext |= l.ext;
                any = any || (l.kind == L_CONST && l.bits);
                all = all && (l.kind == L_CONST && l.bits);
            }
            arena[r.a] = all_const ? cst((op == spv::OpAny ? any : all) ? 1u : 0u, ext) : (p ? poison() : free_lane());
            set_result(w[2], r);
            break;
        }
        case spv::OpConvertFToU: unary([](const Lane &a) { return a.kind == L_CONST ? cst(float_to_uint_sat(fv(a)), a.ext) : opaque(a); }); break;
        case spv::OpConvertFToS: unary([](const Lane &a) { return a.kind == L_CONST ? cst(static_cast<uint32_t>(float_to_int_sat(fv(a))), a.ext) : opaque(a); }); break;
        case spv::OpConvertUToF: unary([](const Lane &a) { return a.kind == L_CONST ? cstf(static_cast<float>(a.bits), a.ext) : opaque(a); }); break;
        case spv::OpConvertSToF: unary([](const Lane &a) { return a.kind == L_CONST ? cstf(static_cast<float>(static_cast<int32_t>(a.bits)), a.ext) : opaque(a); }); break;
        case spv::OpUConvert:
        case spv::OpSConvert:
        case spv::OpFConvert:
            // 32 bits, or halves (kept as their 32-bit value, rounded by unary())
            unary([](const Lane &a) { return a; });
            break;
        case spv::OpExtInst:
            exec_ext(w, wc);
            break;
        case spv::OpImage:
        case spv::OpSampledImage: {
            const ValRef &h = val(w[3]);
            if (h.tag != V_HANDLE) {
                fail();
                return {};
            }
            ValRef r = h;
            r.type = w[1];
            set_result(w[2], r);
            break;
        }
        case spv::OpImageSampleImplicitLod:
        case spv::OpImageSampleExplicitLod:
        case spv::OpImageSampleProjImplicitLod:
        case spv::OpImageSampleProjExplicitLod:
        case spv::OpImageFetch:
        case spv::OpImageGather: {
            exec_generic(w, wc, op);
            if (failed)
                return {};
            const ValRef &h = val(w[3]);
            const ValRef r = lanes_val(w[2]);
            if (failed)
                return {};
            if (h.tag == V_HANDLE && type(r.type).lanes == 4 && !dd(arena[r.a]) && unit_texture(h.a))
                std::fill_n(&arena[r.a], 4, range(0.0f, 1.0f));
            break;
        }
        case spv::OpImageRead: {
            const ValRef &h = val(w[3]);
            const Type &rt = type(w[1]);
            if (h.tag != V_HANDLE || !rt.supported) {
                fail();
                return {};
            }
            ValRef r = make_lanes(w[1], rt.lanes);
            for (uint32_t i = 0; i < rt.lanes; i++) {
                if (h.a == fetch_var && rt.lanes == 4)
                    arena[r.a + i] = scaled(static_cast<uint8_t>(i), 1.0f);
                else if (type(type(ids[h.a].type).elem).dim == spv::DimSubpassData)
                    arena[r.a + i] = poison(); // the raw colour
                else
                    arena[r.a + i] = free_lane();
            }
            set_result(w[2], r);
            break;
        }
        case spv::OpKill:
        case spv::OpTerminateInvocation:
            // the fragment is gone, whatever its colour was
            killed = true;
            return {};
        case spv::OpDemoteToHelperInvocation:
        case spv::OpUnreachable:
        case spv::OpFunctionEnd:
        case spv::OpFunction:
        case spv::OpImageWrite:
        case spv::OpPtrAccessChain:
        case spv::OpConvertUToPtr:
        case spv::OpConvertPtrToU:
        case spv::OpCopyMemory:
        case spv::OpCopyMemorySized:
            fail();
            return {};
        default:
            if (op >= spv::OpAtomicLoad && op <= spv::OpAtomicXor) {
                fail();
                return {};
            }
            exec_generic(w, wc, op);
            break;
        }
        pc = next;
    }
}

FetchLiftResult Module::evaluate(const FetchLiftIo &io_, uint32_t write_mask) {
    FetchLiftResult result;
    io = &io_;
    arena = scratch().arena.data();
    pool = scratch().pool.data();
    steps = 0;
    decided_on_draw = false;
    failed = false;
    failed_on_draw = false;
    refused_by_bounds = false;
    bounds_may_miss = io_.can_watch;

    if (base_ready && base_still_valid()) {
        for (size_t i = 0; i < paths.size(); i++) {
            const size_t at = (recent_path + i) % paths.size();
            if (find_answer(paths[at], write_mask, result)) {
                recent_path = at;
                io = nullptr;
                return result;
            }
        }
    } else {
        paths.clear();
        recent_path = 0;
        ids.assign(bound, ValRef{});
        base_specs.clear();
        base_ready = true;
        init_globals();
        base_arena.assign(arena, arena + arena_used);
        base_ptrs = ptrs.size();
        base_pool.assign(pool, pool + pool_used);
        if (failed)
            base_ready = false;
    }

    read_spans.clear();
    read_values.clear();
    read_failed = false;
    std::array<Lane, 4> colour;
    bool written = false;
    uint32_t runs = 0;
    ways.clear();
    while (!failed) {
        if (++epoch == 0) {
            // the values of old evaluations could look alive: start over with the next one
            epoch = 1;
            base_ready = false;
            fail();
            break;
        }
        std::copy(base_arena.begin(), base_arena.end(), arena);
        arena_used = static_cast<uint32_t>(base_arena.size());
        std::copy(base_pool.begin(), base_pool.end(), pool);
        pool_used = static_cast<uint32_t>(base_pool.size());
        ptrs.resize(base_ptrs);
        ways_met = 0;
        killed = false;
        call(entry, {}, 0);
        if (!failed && !killed) {
            read_colour(write_mask, colour, !written);
            written = true;
        }
        if (failed || !next_way())
            break;
        if (++runs == kWays)
            fail();
    }
    if (!failed && written)
        read_factors(write_mask, colour, result);
    if (failed) {
        const bool for_draw = failed_on_draw || (refused_by_bounds && ++fruitless < kFruitless);
        std::fill_n(result.factor, 4, 0.0f);
        result.status = for_draw ? FetchLiftStatus::RefusedForDraw : FetchLiftStatus::Refused;
    } else {
        fruitless = 0;
        if (!written) {
            // every fragment is discarded: nothing is written by any variant
            result.status = FetchLiftStatus::Lift;
            std::fill_n(result.factor, 4, 1.0f);
        }
    }
    if (base_ready && !read_failed)
        keep_answer(write_mask, result);
    io = nullptr;
    return result;
}

bool Module::can_blend() {
    if (!blend_tried) {
        blend_tried = true;
        std::vector<uint32_t> variant = words;
        blend_possible = make_fetch_blend(variant);
    }
    return blend_possible;
}

bool Module::can_watch() {
    if (!watch_tried) {
        watch_tried = true;
        std::vector<uint32_t> variant = words;
        watch_possible = make_fetch_blend(variant, true);
    }
    return watch_possible;
}

static uint64_t hash_words(const std::vector<uint32_t> &words) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ words.size();
    for (const uint32_t w : words) {
        h = (h ^ w) * 0xD6E8FEB86659FD93ull;
        h ^= h >> 32;
    }
    return h;
}

void Module::note_read(const PtrVal &p, uint64_t address, uint32_t value) {
    if (!read_spans.empty()) {
        ReadSpan &last = read_spans.back();
        if (last.space == p.space && last.set == p.set && last.binding == p.binding && last.address + 4ull * last.count == address) {
            last.count++;
            read_values.push_back(value);
            return;
        }
    }
    read_spans.push_back({ p.space, p.set, p.binding, address, static_cast<uint32_t>(read_values.size()), 1 });
    read_values.push_back(value);
}

bool Module::find_answer(ReadPath &path, uint32_t write_mask, FetchLiftResult &result) {
    value_scratch.resize(path.words);
    for (const ReadSpan &span : path.spans) {
        if (!read_words(span.space, span.set, span.binding, span.address, span.count, value_scratch.data() + span.first))
            return false;
    }
    const auto [first, last] = path.by_hash.equal_range(hash_words(value_scratch));
    for (auto it = first; it != last; ++it) {
        const Answer &answer = path.answers[it->second];
        if (answer.write_mask == write_mask && answer.block_decides == io->block_decides_per_draw
            && std::equal(value_scratch.begin(), value_scratch.end(), path.answer_values.begin() + answer.values)) {
            result = answer.result;
            return true;
        }
    }
    return false;
}

void Module::keep_answer(uint32_t write_mask, const FetchLiftResult &result) {
    const auto same_span = [](const ReadSpan &a, const ReadSpan &b) {
        return a.space == b.space && a.set == b.set && a.binding == b.binding && a.address == b.address && a.first == b.first && a.count == b.count;
    };
    size_t at = 0;
    while (at < paths.size() && !std::equal(paths[at].spans.begin(), paths[at].spans.end(), read_spans.begin(), read_spans.end(), same_span))
        at++;
    if (at == paths.size()) {
        if (paths.size() < kPaths) {
            paths.emplace_back();
        } else {
            at = (recent_path + 1) % kPaths;
            paths[at] = ReadPath{};
        }
        paths[at].spans = read_spans;
        paths[at].words = static_cast<uint32_t>(read_values.size());
    }
    ReadPath &path = paths[at];
    recent_path = at;
    if (path.answers.size() >= kAnswers) {
        path.answers.clear();
        path.answer_values.clear();
        path.by_hash.clear();
    }
    path.by_hash.emplace(hash_words(read_values), static_cast<uint32_t>(path.answers.size()));
    path.answers.push_back({ write_mask, io->block_decides_per_draw, static_cast<uint32_t>(path.answer_values.size()), result });
    path.answer_values.insert(path.answer_values.end(), read_values.begin(), read_values.end());
}

// the colour one run leaves, together with those of the runs before it
void Module::read_colour(uint32_t write_mask, std::array<Lane, 4> &colour, bool first) {
    const ValRef &color = val(color_var);
    if (color.tag != V_PTR) {
        fail();
        return;
    }
    const PtrVal &p = ptrs[color.a];
    if (p.space != P_MEM || type(p.type).lanes != 4) {
        fail();
        return;
    }
    for (uint32_t c = 0; c < 4; c++) {
        if (!(write_mask & (1u << c)))
            continue;
        const Lane &l = pool[p.pos + c];
        colour[c] = first ? l : (same_lane(colour[c], l) ? l : either(colour[c], l));
    }
}

void Module::read_factors(uint32_t write_mask, const std::array<Lane, 4> &colour, FetchLiftResult &result) {
    // dst times a known factor in every channel
    bool scales = true;
    for (uint32_t c = 0; c < 4; c++) {
        if (!(write_mask & (1u << c)))
            continue;
        const Lane &l = colour[c];
        if (l.kind == L_SCALED && l.ch[0] == c)
            result.factor[c] = l.k[0];
        else if (is_zero(l))
            result.factor[c] = 0.0f; // dst * 0
        else
            scales = false;
    }
    if (scales) {
        result.status = FetchLiftStatus::Lift;
        return;
    }
    // s + dst * f: the blend unit clamps s and f to [0, 1] before it uses them, the attachment only the sum. That is the same for s >= 0 and
    // f in [0, 1]. The slack is far below a step of an 8-bit channel.
    constexpr float slack = 1.0f / 8192.0f;
    bool unproven = false;
    for (uint32_t c = 0; c < 4; c++) {
        if (!(write_mask & (1u << c)))
            continue;
        const Lane &l = colour[c];
        float lo, hi;
        bool linear = true;
        if (as_range(l, lo, hi)) {
            if (lo >= -slack)
                continue;
            refused_by_bounds = true;
        } else if (bounds_may_miss && l.kind == L_FREE) {
            refused_by_bounds = true;
        } else if (is_affine(l) && l.ch[0] == c) {
            const Form f = form_of(l);
            if (f.lo >= -slack && f.flo >= -slack && f.fhi <= 1.0f + slack)
                continue;
            refused_by_bounds = true;
        } else {
            linear = false; // another channel's colour, or no blend at all
        }
        if (bounds_may_miss && linear) {
            unproven = true;
            continue;
        }
        const Form f = is_affine(l) ? form_of(l) : l.form[0];
        result.refused_channel = static_cast<uint8_t>(c);
        result.refused_bounds[0] = f.lo;
        result.refused_bounds[1] = f.hi;
        result.refused_bounds[2] = f.flo;
        result.refused_bounds[3] = f.fhi;
        fail();
        return;
    }
    result.status = unproven ? FetchLiftStatus::Unproven : FetchLiftStatus::Blend;
}

} // namespace

std::unique_ptr<FetchLiftModule> FetchLiftModule::parse(const uint32_t *words, size_t word_count) {
    auto module = std::make_unique<Module>();
    if (!module->parse_module(words, word_count))
        return nullptr;
    return module;
}

} // namespace shader
