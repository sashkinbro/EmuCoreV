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

// See float_resampler.h. The structure (filter design, start-up reflection, input buffering, output counts, kernels)
// follows libswresample of FFmpeg 7.1 (libswresample/resample.c, resample_template.c, swresample.c and the AArch64
// kernels), which this has to match bit for bit; av_bessel_i0 and av_reduce are the libavutil functions of that
// release (the Bessel polynomials come from the Boost project, Boost Software License 1.0).
//
// The order of every floating point operation below is deliberate; it is the order of the code libswresample was
// built from. Contraction is therefore off for the whole file and fused operations are spelled out (fmaf / fma /
// vfmaq).
#pragma clang fp contract(off)

#include <ngs/float_resampler.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <climits>
#include <cstring>
#include <list>
#include <mutex>
#include <unordered_map>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#define EMUCOREV_FLOAT_RESAMPLER_NEON 1
#else
#define EMUCOREV_FLOAT_RESAMPLER_NEON 0
#endif

namespace ngs {

struct FloatFilterBank {
    int phase_count = 0;
    int filter_length = 0;
    int filter_alloc = 0;
    // libswresample's layout: (phase_count + 1) rows of filter_alloc coefficients; the last row is the first one
    // shifted by one tap (the filter of the next sample's phase 0).
    std::vector<float> rows;
    size_t bytes() const { return rows.size() * sizeof(float); }
};

namespace {

std::atomic<bool> g_scalar_only{ false };

constexpr int filter_size = 32;
constexpr double filter_cutoff = 0.97;
constexpr int phase_shift = 8;
constexpr int max_exact_phase_count = 160;
constexpr double kaiser_beta = 9.0;
constexpr int max_filter_length = 4096;
constexpr size_t bank_cache_budget_bytes = 48u << 20;

// ---------------------------------------------------------------- libavutil pieces

double eval_poly(const double *coeff, const int size, const double x) {
    double sum = coeff[size - 1];
    for (int i = size - 2; i >= 0; --i) {
        sum *= x;
        sum += coeff[i];
    }
    return sum;
}

// av_bessel_i0: modified Bessel function of the first kind, order 0.
// Boost Software License - Version 1.0 - August 17th, 2003; the notice of the original code applies.
double bessel_i0(double x) {
    static const double p1[] = {
        -2.2335582639474375249e+15,
        -5.5050369673018427753e+14,
        -3.2940087627407749166e+13,
        -8.4925101247114157499e+11,
        -1.1912746104985237192e+10,
        -1.0313066708737980747e+08,
        -5.9545626019847898221e+05,
        -2.4125195876041896775e+03,
        -7.0935347449210549190e+00,
        -1.5453977791786851041e-02,
        -2.5172644670688975051e-05,
        -3.0517226450451067446e-08,
        -2.6843448573468483278e-11,
        -1.5982226675653184646e-14,
        -5.2487866627945699800e-18,
    };
    static const double q1[] = {
        -2.2335582639474375245e+15,
        7.8858692566751002988e+12,
        -1.2207067397808979846e+10,
        1.0377081058062166144e+07,
        -4.8527560179962773045e+03,
        1.0,
    };
    static const double p2[] = {
        -2.2210262233306573296e-04,
        1.3067392038106924055e-02,
        -4.4700805721174453923e-01,
        5.5674518371240761397e+00,
        -2.3517945679239481621e+01,
        3.1611322818701131207e+01,
        -9.6090021968656180000e+00,
    };
    static const double q2[] = {
        -5.5194330231005480228e-04,
        3.2547697594819615062e-02,
        -1.1151759188741312645e+00,
        1.3982595353892851542e+01,
        -6.0228002066743340583e+01,
        8.5539563258012929600e+01,
        -3.1446690275135491500e+01,
        1.0,
    };
    if (x == 0)
        return 1.0;
    x = std::fabs(x);
    if (x <= 15) {
        const double y = x * x;
        return eval_poly(p1, 15, y) / eval_poly(q1, 6, y);
    }
    const double y = 1 / x - 1.0 / 15;
    const double r = eval_poly(p2, 7, y) / eval_poly(q2, 8, y);
    const double factor = std::exp(x) / std::sqrt(x);
    return factor * r;
}

int64_t gcd64(int64_t a, int64_t b) {
    while (b) {
        const int64_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

struct Rational {
    int64_t num;
    int64_t den;
};

// av_reduce; returns true when the result is exact.
bool reduce(int *dst_num, int *dst_den, int64_t num, int64_t den, const int64_t max) {
    Rational a0 = { 0, 1 }, a1 = { 1, 0 };
    const int64_t gcd = gcd64(num < 0 ? -num : num, den < 0 ? -den : den);
    if (gcd) {
        num = (num < 0 ? -num : num) / gcd;
        den = (den < 0 ? -den : den) / gcd;
    }
    if (num <= max && den <= max) {
        a1 = { num, den };
        den = 0;
    }
    while (den) {
        uint64_t x = static_cast<uint64_t>(num) / static_cast<uint64_t>(den);
        const int64_t next_den = num - den * static_cast<int64_t>(x);
        const int64_t a2n = static_cast<int64_t>(x) * a1.num + a0.num;
        const int64_t a2d = static_cast<int64_t>(x) * a1.den + a0.den;
        if (a2n > max || a2d > max) {
            if (a1.num)
                x = static_cast<uint64_t>((max - a0.num) / a1.num);
            if (a1.den)
                x = std::min<uint64_t>(x, static_cast<uint64_t>((max - a0.den) / a1.den));
            if (den * (2 * static_cast<int64_t>(x) * a1.den + a0.den) > num * a1.den)
                a1 = { static_cast<int64_t>(x) * a1.num + a0.num, static_cast<int64_t>(x) * a1.den + a0.den };
            break;
        }
        a0 = a1;
        a1 = { a2n, a2d };
        num = den;
        den = next_den;
    }
    *dst_num = static_cast<int>(a1.num);
    *dst_den = static_cast<int>(a1.den);
    return den == 0;
}

enum class Rounding { NearInf, Up, Down };

// av_rescale_rnd for AV_ROUND_NEAR_INF / AV_ROUND_UP: a * b / c with a 128 bit intermediate.
int64_t rescale(int64_t a, const int64_t b, const int64_t c, const Rounding rnd) {
    bool negative = false;
    Rounding mode = rnd;
    if (a < 0) {
        negative = true;
        a = -a;
        if (mode == Rounding::Up) // rounding up a negative value rounds the magnitude down
            mode = Rounding::Down;
    }
    __int128 r = 0;
    if (mode == Rounding::NearInf)
        r = c / 2;
    else if (mode == Rounding::Up)
        r = c - 1;
    const __int128 value = (static_cast<__int128>(a) * b + r) / c;
    return negative ? -static_cast<int64_t>(value) : static_cast<int64_t>(value);
}

// ---------------------------------------------------------------- filter bank

std::shared_ptr<const FloatFilterBank> build_filter_bank(const double factor_in, const int tap_count, const int alloc, const int phase_count) {
    auto bank = std::make_shared<FloatFilterBank>();
    bank->phase_count = phase_count;
    bank->filter_length = tap_count;
    bank->filter_alloc = alloc;
    bank->rows.assign(static_cast<size_t>(alloc) * (static_cast<size_t>(phase_count) + 1), 0.0f);
    float *filter = bank->rows.data();

    const int ph_nb = phase_count % 2 ? phase_count : phase_count / 2 + 1;
    const int center = (tap_count - 1) / 2;
    double factor = factor_in;
    double norm = 0;
    std::vector<double> tab(static_cast<size_t>(tap_count) + 1);
    std::vector<double> sin_lut(static_cast<size_t>(ph_nb));
    constexpr double pi = 3.14159265358979323846;

    // if upsampling, only need to interpolate, no filter
    if (factor > 1.0)
        factor = 1.0;

    double sin_dx = 0.0, cos_dx = 1.0;
    if (factor == 1.0) {
        for (int ph = 0; ph < ph_nb; ph++)
            sin_lut[ph] = std::sin(pi * ph / phase_count) * (center & 1 ? 1 : -1);
    } else {
        const double dx = pi * factor;
        sin_dx = std::sin(dx);
        cos_dx = std::cos(dx);
    }
    for (int ph = 0; ph < ph_nb; ph++) {
        double s = factor == 1.0 ? sin_lut[ph] : 0.0;
        double c = 0.0;
        for (int i = 0; i < tap_count; i++) {
            double x = pi * (static_cast<double>(i - center) - static_cast<double>(ph) / phase_count) * factor;
            double y;
            if (x == 0) {
                y = 1.0;
                if (factor != 1.0) {
                    s = 0.0;
                    c = 1.0;
                }
            } else if (factor == 1.0) {
                y = s / x;
            } else {
                if ((i & 63) == 0) {
                    s = std::sin(x);
                    c = std::cos(x);
                } else {
                    const double ns = s * cos_dx + c * sin_dx;
                    const double nc = c * cos_dx - s * sin_dx;
                    s = ns;
                    c = nc;
                }
                y = s / x;
            }
            const double w = 2.0 * x / (factor * tap_count * pi);
            const double radicand = std::fma(-w, w, 1.0);
            y *= bessel_i0(kaiser_beta * std::sqrt(radicand > 0 ? radicand : 0));
            tab[i] = y;
            if (factor == 1.0)
                s = -s;
            if (!ph)
                norm += y;
        }

        // normalize so that an uniform color remains the same
        for (int i = 0; i < tap_count; i++)
            filter[static_cast<size_t>(ph) * alloc + i] = static_cast<float>(tab[i] * 1 / norm);
        if (phase_count % 2)
            continue;
        for (int i = 0; i < tap_count; i++)
            filter[static_cast<size_t>(phase_count - ph) * alloc + tap_count - 1 - i] = filter[static_cast<size_t>(ph) * alloc + i];
    }

    std::memcpy(filter + static_cast<size_t>(alloc) * phase_count + 1, filter, static_cast<size_t>(alloc - 1) * sizeof(float));
    std::memcpy(filter + static_cast<size_t>(alloc) * phase_count, filter + alloc - 1, sizeof(float));

    // the linear kernel works on whole blocks of eight, past the last tap with zeros
    std::fill(filter + static_cast<size_t>(alloc) * phase_count + tap_count, filter + static_cast<size_t>(alloc) * (phase_count + 1), 0.0f);
    return bank;
}

struct BankKey {
    int phase_count;
    int filter_length;
    uint64_t factor_bits;
    bool operator==(const BankKey &o) const { return phase_count == o.phase_count && filter_length == o.filter_length && factor_bits == o.factor_bits; }
};

struct BankKeyHash {
    size_t operator()(const BankKey &k) const noexcept {
        uint64_t h = k.factor_bits * 0x9e3779b97f4a7c15ull;
        h ^= (static_cast<uint64_t>(static_cast<uint32_t>(k.phase_count)) << 32)
            | static_cast<uint64_t>(static_cast<uint32_t>(k.filter_length));
        h ^= h >> 33;
        h *= 0xff51afd7ed558ccdull;
        h ^= h >> 33;
        return static_cast<size_t>(h);
    }
};

using BankCacheList = std::list<std::pair<BankKey, std::shared_ptr<const FloatFilterBank>>>;
std::mutex g_bank_mutex;
BankCacheList g_bank_cache; // most recently used first
std::unordered_map<BankKey, BankCacheList::iterator, BankKeyHash> g_bank_index;
size_t g_bank_cache_bytes = 0;

std::shared_ptr<const FloatFilterBank> get_filter_bank(const double factor, const int filter_length, const int alloc, const int phase_count) {
    BankKey key{ phase_count, filter_length, 0 };
    static_assert(sizeof(double) == sizeof(uint64_t));
    std::memcpy(&key.factor_bits, &factor, sizeof(factor));
    {
        const std::lock_guard<std::mutex> lock(g_bank_mutex);
        const auto found = g_bank_index.find(key);
        if (found != g_bank_index.end()) {
            g_bank_cache.splice(g_bank_cache.begin(), g_bank_cache, found->second);
            return found->second->second;
        }
    }
    // Built outside the lock (it takes a while); two threads racing build the same bank, which is harmless.
    std::shared_ptr<const FloatFilterBank> bank = build_filter_bank(factor, filter_length, alloc, phase_count);
    const std::lock_guard<std::mutex> lock(g_bank_mutex);
    if (const auto found = g_bank_index.find(key); found != g_bank_index.end()) {
        g_bank_cache.splice(g_bank_cache.begin(), g_bank_cache, found->second);
        return found->second->second;
    }
    g_bank_cache.emplace_front(key, bank);
    g_bank_index.emplace(key, g_bank_cache.begin());
    g_bank_cache_bytes += bank->bytes();
    // Banks still used by a converter stay alive through their shared_ptr; the cache only forgets them.
    while (g_bank_cache_bytes > bank_cache_budget_bytes && g_bank_cache.size() > 1) {
        const auto &victim = g_bank_cache.back();
        g_bank_cache_bytes -= victim.second->bytes();
        g_bank_index.erase(victim.first);
        g_bank_cache.pop_back();
    }
    return bank;
}

// The cutoff the filter bank is designed for. A ratio that is an exact fraction (phase_count below 1 << phase_shift: the
// rates a game plays at) keeps libswresample's cutoff to the bit. Any other downsampling ratio comes from a pitch
// (playback_scalar), which games move a little on every update: designed exactly, every new pitch would build a new bank
// (half a million Bessel and sine evaluations, most of the NGS time of a racing game). Its cutoff is rounded to 1/64
// instead, so nearby pitches share one cached bank; the cutoff moves by at most 0.8 % of the band, far above hearing.
// Filter length, phases and timing still follow the exact ratio.
double bank_design_factor(const double factor, const int phase_count) {
    constexpr double step = 64.0;
    if (factor >= 1.0 || phase_count < (1 << phase_shift))
        return factor;
    const double rounded = std::round(factor * step) / step;
    return rounded > 0.0 ? rounded : factor;
}

// ---------------------------------------------------------------- kernels

// The kernels read the input as two planes; planes[c] + si[k] is the first frame under the filter of output k.

// Linear interpolation between the sums with two neighbouring phases, for `m` outputs (any m). Four lane accumulators over the taps, added
// pairwise at the end.
void linear_scalar(const FloatFilterBank &bank, const double inv_src_incr, const float *const planes[2], const int *si, const int *ph, const int *fr, const int m, float *dst) {
    const int alloc = bank.filter_alloc;
    for (int k = 0; k < m; k++) {
        const float *f = bank.rows.data() + static_cast<size_t>(ph[k]) * alloc;
        const float *f2 = f + alloc;
        const float w = static_cast<float>(fr[k] * inv_src_incr);
        for (int ch = 0; ch < 2; ch++) {
            const float *s = planes[ch] + si[k];
            float near[4] = {}, next[4] = {};
            for (int i = 0; i < bank.filter_length; i++) {
                near[i % 4] = std::fmaf(s[i], f[i], near[i % 4]);
                next[i % 4] = std::fmaf(s[i], f2[i], next[i % 4]);
            }
            const float a = (near[0] + near[1]) + (near[2] + near[3]), b = (next[0] + next[1]) + (next[2] + next[3]);
            dst[k * 2 + ch] = std::fmaf(b - a, w, a);
        }
    }
}

// The exactly-rational / frac == 0 case, in the operation order of libswresample's AArch64 kernel: four
// lane accumulators over the taps (fused), added pairwise at the end, the taps past the last block of 8 (or 4) fused
// one by one.
void common_scalar(const FloatFilterBank &bank, const float *const planes[2], const int *si, const int *ph, const int m, float *dst) {
    const int len = bank.filter_length;
    const int alloc = bank.filter_alloc;
    const int x4 = len & ~3;
    const int x8 = len & ~7;
    for (int k = 0; k < m; k++) {
        const float *f = bank.rows.data() + static_cast<size_t>(ph[k]) * alloc;
        for (int ch = 0; ch < 2; ch++) {
            const float *s = planes[ch] + si[k];
            float val = 0.0f;
            int i = 0;
            if (x8 >= 8) {
                float acc[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                for (; i < x8; i += 8) {
                    for (int l = 0; l < 4; l++)
                        acc[l] = std::fmaf(s[i + l], f[i + l], acc[l]);
                    for (int l = 0; l < 4; l++)
                        acc[l] = std::fmaf(s[i + 4 + l], f[i + 4 + l], acc[l]);
                }
                val = (acc[0] + acc[1]) + (acc[2] + acc[3]);
            } else if (x4 >= 4) {
                float acc[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                for (; i < x4; i += 4) {
                    for (int l = 0; l < 4; l++)
                        acc[l] = std::fmaf(s[i + l], f[i + l], acc[l]);
                }
                val = (acc[0] + acc[1]) + (acc[2] + acc[3]);
            }
            for (; i < len; i++)
                val = std::fmaf(s[i], f[i], val);
            dst[k * 2 + ch] = val;
        }
    }
}

#if EMUCOREV_FLOAT_RESAMPLER_NEON

inline float horizontal_sum(const float32x4_t acc) {
    const float32x4_t t = vpaddq_f32(acc, acc);
    return vgetq_lane_f32(vpaddq_f32(t, t), 0);
}

// Two outputs at a time: the accumulators {left, right} x {output 0, output 1} are independent chains, each one
// adding its taps in the order (and with the fused multiply-add) of libswresample's AArch64 filter kernel.
// With one channel the right plane is not looked at, and both sides of the output are the left one.
template <bool one_channel, int outputs>
inline void common_outputs(const FloatFilterBank &bank, const float *const planes[2], const int *si, const int *ph, float *dst) {
    constexpr int channels = one_channel ? 1 : 2;
    const int len = bank.filter_length;
    const int x8 = len & ~7;
    const float *f[outputs], *in[outputs][channels];
    float32x4_t acc[outputs][channels];
    for (int o = 0; o < outputs; o++) {
        f[o] = bank.rows.data() + static_cast<size_t>(ph[o]) * bank.filter_alloc;
        for (int c = 0; c < channels; c++) {
            in[o][c] = planes[c] + si[o];
            acc[o][c] = vdupq_n_f32(0.0f);
        }
    }
    int i = 0;
    for (; i < x8; i += 8) {
        for (int o = 0; o < outputs; o++) {
            const float32x4_t a = vld1q_f32(f[o] + i), b = vld1q_f32(f[o] + i + 4);
            for (int c = 0; c < channels; c++)
                acc[o][c] = vfmaq_f32(vfmaq_f32(acc[o][c], vld1q_f32(in[o][c] + i), a), vld1q_f32(in[o][c] + i + 4), b);
        }
    }
    for (int o = 0; o < outputs; o++) {
        float sum[channels];
        for (int c = 0; c < channels; c++) {
            sum[c] = horizontal_sum(acc[o][c]);
            for (int rest = i; rest < len; rest++)
                sum[c] = std::fmaf(in[o][c][rest], f[o][rest], sum[c]);
        }
        dst[o * 2 + 0] = sum[0];
        dst[o * 2 + 1] = sum[channels - 1];
    }
}

template <bool one_channel>
void common_neon(const FloatFilterBank &bank, const float *const planes[2], const int *si, const int *ph, const int m, float *dst) {
    constexpr int outputs = one_channel ? 4 : 2;
    int k = 0;
    for (; k + outputs <= m; k += outputs)
        common_outputs<one_channel, outputs>(bank, planes, si + k, ph + k, dst + k * 2);
    for (; k < m; k++)
        common_outputs<one_channel, 1>(bank, planes, si + k, ph + k, dst + k * 2);
}

// linear_scalar, two outputs at a time. The planes reach at least seven frames past the last tap of the last output.
template <bool one_channel>
void linear_neon(const FloatFilterBank &bank, const double inv_src_incr, const float *const planes[2], const int *si, const int *ph, const int *fr, const int m,
    float *dst) {
    constexpr int channels = one_channel ? 1 : 2;
    const int alloc = bank.filter_alloc;
    for (int k = 0; k < m; k += 2) {
        const int at[2] = { k, std::min(k + 1, m - 1) };
        const float *f[2], *in[2][channels];
        // [output][channel]: the sums with the filters of the two phases around the output
        float32x4_t near[2][channels], next[2][channels];
        for (int o = 0; o < 2; o++) {
            f[o] = bank.rows.data() + static_cast<size_t>(ph[at[o]]) * alloc;
            for (int c = 0; c < channels; c++) {
                in[o][c] = planes[c] + si[at[o]];
                near[o][c] = next[o][c] = vdupq_n_f32(0.0f);
            }
        }
        for (int i = 0; i < alloc; i += 4) {
            for (int o = 0; o < 2; o++) {
                const float32x4_t a = vld1q_f32(f[o] + i), b = vld1q_f32(f[o] + alloc + i);
                for (int c = 0; c < channels; c++) {
                    const float32x4_t x = vld1q_f32(in[o][c] + i);
                    near[o][c] = vfmaq_f32(near[o][c], x, a);
                    next[o][c] = vfmaq_f32(next[o][c], x, b);
                }
            }
        }
        constexpr int r = channels - 1;
        const float32x4_t a = vpaddq_f32(vpaddq_f32(near[0][0], near[0][r]), vpaddq_f32(near[1][0], near[1][r]));
        const float32x4_t b = vpaddq_f32(vpaddq_f32(next[0][0], next[0][r]), vpaddq_f32(next[1][0], next[1][r]));
        const float w0 = static_cast<float>(fr[at[0]] * inv_src_incr), w1 = static_cast<float>(fr[at[1]] * inv_src_incr);
        const float32x4_t both = vfmaq_f32(a, vsubq_f32(b, a), vcombine_f32(vdup_n_f32(w0), vdup_n_f32(w1)));
        if (k + 1 < m)
            vst1q_f32(dst + k * 2, both);
        else
            vst1_f32(dst + k * 2, vget_low_f32(both));
    }
}

#endif // EMUCOREV_FLOAT_RESAMPLER_NEON

inline bool use_neon() {
#if EMUCOREV_FLOAT_RESAMPLER_NEON
    return !g_scalar_only.load(std::memory_order_relaxed);
#else
    return false;
#endif
}

} // namespace

// ---------------------------------------------------------------- converter

StereoFloatResampler::~StereoFloatResampler() = default;

void StereoFloatResampler::set_scalar_kernels_only(const bool scalar_only) {
    g_scalar_only.store(scalar_only, std::memory_order_relaxed);
}

std::unique_ptr<StereoFloatResampler> StereoFloatResampler::create(const int source_rate, const int dest_rate) {
    if (source_rate <= 0 || dest_rate <= 0)
        return nullptr;
    std::unique_ptr<StereoFloatResampler> r(new StereoFloatResampler());
    if (source_rate == dest_rate) {
        r->source_rate_ = source_rate;
        r->dest_rate_ = dest_rate;
        r->passthrough_ = true;
        return r;
    }
    if (!r->set_ratio(source_rate, dest_rate, false))
        return nullptr;
    r->index_ = -r->phase_count_ * ((r->filter_length_ - 1) / 2);
    r->frac_ = 0;
    return r;
}

// `moving`: the pitch of a voice that plays. It always takes the general filter with interpolation, an exact fraction it happens to pass
// would only cost a filter of its own.
bool StereoFloatResampler::set_ratio(const int source_rate, const int dest_rate, const bool moving) {
    const double factor = std::min(dest_rate * filter_cutoff / source_rate, 1.0);
    int phase_count = 1 << phase_shift;
    int filter_length = std::max(static_cast<int>(std::ceil(filter_size / factor)), 1);
    if (filter_length > 1)
        filter_length = (filter_length + 1) & ~1;
    {
        int exact = 0, exact_den = 0;
        reduce(&exact, &exact_den, dest_rate, source_rate, INT_MAX);
        if (exact <= max_exact_phase_count && !moving)
            phase_count = exact;
    }
    if (filter_length > max_filter_length)
        return false;
    int src_incr = 0, dst_incr = 0;
    if (!reduce(&src_incr, &dst_incr, dest_rate, static_cast<int64_t>(source_rate) * phase_count, INT_MAX / 2))
        return false;
    while (dst_incr < (1 << 20) && src_incr < (1 << 20)) {
        dst_incr *= 2;
        src_incr *= 2;
    }
    const int filter_alloc = (filter_length + 7) & ~7;
    bank_ = get_filter_bank(bank_design_factor(factor, phase_count), filter_length, filter_alloc, phase_count);
    source_rate_ = source_rate;
    dest_rate_ = dest_rate;
    phase_count_ = phase_count;
    filter_length_ = filter_length;
    filter_alloc_ = filter_alloc;
    src_incr_ = src_incr;
    dst_incr_ = dst_incr;
    dst_incr_div_ = dst_incr / src_incr;
    dst_incr_mod_ = dst_incr % src_incr;
    return true;
}

bool StereoFloatResampler::change_rates(const int source_rate, const int dest_rate) {
    if (passthrough_ || index_ < 0 || source_rate <= 0 || dest_rate <= 0)
        return false;
    if (source_rate == source_rate_ && dest_rate == dest_rate_)
        return true;

    // the next output lies at the middle of its filter, counted in input frames from in_buf_index_
    const int old_length = filter_length_;
    const double middle = (index_ + static_cast<double>(frac_) / src_incr_) / phase_count_ + (old_length - 1) / 2;
    const double factor = std::min(dest_rate * filter_cutoff / source_rate, 1.0);
    const int new_length = (std::max(static_cast<int>(std::ceil(filter_size / factor)), 1) + 1) & ~1;
    double begin = middle - (new_length - 1) / 2;
    int older = 0; // frames before in_buf_index_ that a longer filter starts with; they stay in the buffer until it is compacted
    if (begin < 0.0) {
        older = static_cast<int>(std::ceil(-begin));
        // the outermost coefficients are close to zero: a few frames that are gone already may be the oldest one repeated
        if (older > in_buf_index_ + 4 || (older > in_buf_index_ && in_buf_count_ == 0))
            return false;
        begin += older;
    }
    if (!set_ratio(source_rate, dest_rate, true))
        return false;
    if (const int missing = older - in_buf_index_; missing > 0) {
        for (std::vector<float> &plane : planes_)
            plane.insert(plane.begin(), static_cast<size_t>(missing), plane.front());
        in_buf_index_ += missing;
    }
    in_buf_index_ -= older;
    in_buf_count_ += older;
    const double phase = begin * phase_count_;
    index_ = static_cast<int>(phase);
    frac_ = std::min(static_cast<int>((phase - index_) * src_incr_), src_incr_ - 1);
    return true;
}

std::unique_ptr<StereoFloatResampler> StereoFloatResampler::continue_stream(const int source_rate, const int dest_rate, const Position &position,
    const float *history, const int frames) {
    if (source_rate <= 0 || dest_rate <= 0 || position.index < 0 || position.frac < 0 || position.buffered < 0 || position.buffered > frames)
        return nullptr;
    std::unique_ptr<StereoFloatResampler> r(new StereoFloatResampler());
    if (!r->set_ratio(source_rate, dest_rate, true) || position.frac >= r->src_incr_ || position.index / r->phase_count_ > max_filter_length)
        return nullptr;
    r->append(history, frames);
    r->in_buf_index_ = frames - position.buffered;
    r->in_buf_count_ = position.buffered;
    r->index_ = position.index;
    r->frac_ = position.frac;
    return r;
}

int StereoFloatResampler::get_out_samples(const int in_frames) const {
    if (in_frames < 0)
        return -1;
    if (passthrough_)
        return in_frames;
    // The + 2 allow implementations to be slightly inaccurate; swr keeps them for the same reason.
    int64_t num = in_buf_count_ + 2LL + in_frames;
    num *= phase_count_;
    num -= index_;
    num = rescale(num, dest_rate_, static_cast<int64_t>(source_rate_) * phase_count_, Rounding::Up) + 2;
    if (num > INT_MAX)
        return -1;
    return static_cast<int>(num);
}

int64_t StereoFloatResampler::get_delay(const int64_t base) const {
    if (passthrough_)
        return 0;
    int64_t num = in_buf_count_ - (filter_length_ - 1) / 2;
    num *= phase_count_;
    num -= index_;
    num *= src_incr_;
    num -= frac_;
    return rescale(num, base, static_cast<int64_t>(source_rate_) * src_incr_ * phase_count_, Rounding::NearInf);
}

// Behind the input there are always as many zeros as a vector kernel reads past the last tap
static constexpr int read_past = 8;
// Used input that stays: change_rates() may need it for a longer filter
static constexpr int kept_frames = 128;

void StereoFloatResampler::append(const float *in, const int in_frames) {
    const int used = in_buf_index_ + in_buf_count_, drop = std::max(in_buf_index_ - kept_frames, 0);
    if (const size_t need = static_cast<size_t>(used) + in_frames + read_past; planes_[0].size() < need) {
        for (std::vector<float> &plane : planes_)
            plane.resize(need);
    }
    float *left = planes_[0].data(), *right = planes_[1].data();
    if (drop > 0) {
        std::memmove(left, left + drop, static_cast<size_t>(used - drop) * sizeof(float));
        std::memmove(right, right + drop, static_cast<size_t>(used - drop) * sizeof(float));
        in_buf_index_ -= drop;
    }
    left += used - drop;
    right += used - drop;
    uint32_t different = 0;
    for (int i = 0; i < in_frames; i++) {
        const float l = in[i * 2], r = in[i * 2 + 1];
        left[i] = l;
        right[i] = r;
        different |= std::bit_cast<uint32_t>(l) ^ std::bit_cast<uint32_t>(r);
    }
    std::fill_n(left + in_frames, read_past, 0.0f);
    std::fill_n(right + in_frames, read_past, 0.0f);
    in_buf_count_ += in_frames;
    // Most voices of a game have one channel, which is played on both sides
    one_channel_frames_ = different ? 0 : std::min(one_channel_frames_, all_frames - in_frames) + in_frames;
}

int StereoFloatResampler::convert(float *out, const int out_capacity, const float *in, const int in_frames) {
    if (in_frames <= 0)
        return 0;
    if (passthrough_) {
        const int n = std::max(std::min(in_frames, out_capacity), 0);
        std::memcpy(out, in, static_cast<size_t>(n) * 2 * sizeof(float));
        return n;
    }
    append(in, in_frames);
    if (index_ < 0 && !mirror_beginning())
        return 0;

    const int64_t end_index = (1LL + in_buf_count_ - filter_length_) * phase_count_;
    const int64_t delta_frac = (end_index - index_) * src_incr_ - frac_;
    const int n = static_cast<int>(std::clamp<int64_t>((delta_frac + dst_incr_ - 1) / dst_incr_, 0, std::max(out_capacity, 0)));
    if (n > 0) {
        const int consumed = filter(out, n);
        in_buf_count_ -= consumed;
        in_buf_index_ += consumed;
    }
    return n;
}

// libswresample resample_init's invert_initial_buffer: the first samples of the stream are mirrored around the first
// one so the filter starts primed with a reflection instead of silence. False: there are not enough of them yet.
bool StereoFloatResampler::mirror_beginning() {
    const int length = filter_length_;
    if (in_buf_count_ < length + 1)
        return false;
    for (std::vector<float> &plane : planes_) {
        plane.insert(plane.begin(), static_cast<size_t>(length), 0.0f);
        for (int n = 1; n <= length; n++)
            plane[length - n] = plane[length + n];
    }
    const int back = (phase_count_ - 1 - index_) / phase_count_;
    in_buf_index_ = length - back;
    in_buf_count_ += back;
    index_ += back * phase_count_;
    return true;
}

// `n` outputs from where the stream stands; returns the input frames that are not needed any more
int StereoFloatResampler::filter(float *dst, const int n) {
    const bool between_phases = frac_ || dst_incr_mod_;
    [[maybe_unused]] const bool one_channel = one_channel_frames_ >= in_buf_count_;
    const float *const planes[2] = { planes_[0].data() + in_buf_index_, planes_[1].data() + in_buf_index_ };
    int sample = index_ / phase_count_, index = index_ % phase_count_, frac = frac_;
    const int step_samples = dst_incr_div_ / phase_count_, step_index = dst_incr_div_ % phase_count_;

    constexpr int chunk = 256;
    int si[chunk], ph[chunk], fr[chunk];
    for (int done = 0; done < n; done += chunk) {
        const int m = std::min(chunk, n - done);
        for (int k = 0; k < m; k++) {
            si[k] = sample;
            ph[k] = index;
            fr[k] = frac;
            frac += dst_incr_mod_;
            const int carry = frac >= src_incr_;
            frac -= carry ? src_incr_ : 0;
            index += step_index + carry;
            const int next = index >= phase_count_;
            index -= next ? phase_count_ : 0;
            sample += step_samples + next;
        }
        float *const to = dst + static_cast<size_t>(done) * 2;
        // both have the same behaviour when frac and dst_incr_mod are zero
#if EMUCOREV_FLOAT_RESAMPLER_NEON
        if (use_neon() && between_phases) {
            (one_channel ? linear_neon<true> : linear_neon<false>)(*bank_, 1.0 / src_incr_, planes, si, ph, fr, m, to);
            continue;
        }
        if (use_neon() && filter_length_ >= 8) {
            (one_channel ? common_neon<true> : common_neon<false>)(*bank_, planes, si, ph, m, to);
            continue;
        }
#endif
        if (between_phases)
            linear_scalar(*bank_, 1.0 / src_incr_, planes, si, ph, fr, m, to);
        else
            common_scalar(*bank_, planes, si, ph, m, to);
    }
    frac_ = frac;
    index_ = index;
    return sample;
}

} // namespace ngs
