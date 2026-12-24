// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#include <ngs/rate_converter.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace ngs {
namespace {
// Weights of the four frames around a place: w0 + z * (w1 + z * w2), z = fraction - 0.5
constexpr float w0[4] = { 0.07668732202139628f, 0.42334633257225274f, 0.42334633257225274f, 0.07668732202139628f };
constexpr float w1[4] = { -0.24778879018226652f, -0.26126047291143606f, 0.26126047291143606f, 0.24778879018226652f };
constexpr float w2[4] = { 0.21303593243799016f, -0.213439787561776841f, -0.213439787561776841f, 0.21303593243799016f };
constexpr uint32_t fraction_mask = RateConverter::step_one - 1;

void interpolate(float *out, const float *in, uint32_t position, const uint32_t step, const uint32_t count) {
#if defined(__aarch64__)
    const float32x4_t a = vld1q_f32(w0), b = vld1q_f32(w1), c = vld1q_f32(w2);
    for (uint32_t n = 0; n < count; n++, position += step, out += 2) {
        const float *const frames = in + static_cast<size_t>(position >> RateConverter::fraction_bits) * 2;
        const float z = vcvts_n_f32_u32(position & fraction_mask, RateConverter::fraction_bits) - 0.5f;
        const float32x4_t w = vfmaq_n_f32(a, vfmaq_n_f32(b, c, z), z);
        const float32x4_t sum = vfmaq_f32(vmulq_f32(vld1q_f32(frames), vzip1q_f32(w, w)), vld1q_f32(frames + 4), vzip2q_f32(w, w));
        vst1_f32(out, vadd_f32(vget_low_f32(sum), vget_high_f32(sum)));
    }
#else
    for (uint32_t n = 0; n < count; n++, position += step, out += 2) {
        const float *const frames = in + static_cast<size_t>(position >> RateConverter::fraction_bits) * 2;
        const float z = static_cast<float>(position & fraction_mask) / RateConverter::step_one - 0.5f;
        float left = 0.0f, right = 0.0f;
        for (int k = 0; k < 4; k++) {
            const float w = w0[k] + z * (w1[k] + z * w2[k]);
            left += frames[2 * k] * w;
            right += frames[2 * k + 1] * w;
        }
        out[0] = left;
        out[1] = right;
    }
#endif
}
} // namespace

uint32_t RateConverter::step_of(const float frequency, const float scalar, const int32_t system_rate) {
    const double step = static_cast<double>(frequency) * scalar / std::max(system_rate, 1) * step_one;
    if (!(step > 0.0)) // NaN too
        return 0;
    return static_cast<uint32_t>(std::min(step, static_cast<double>(step_max)));
}

void RateConverter::reset() {
    running = false;
    position = 0;
    pending.assign(2, 0.0f);
}

void RateConverter::passed_by(const float *const last) {
    pending.assign(last, last + 2);
}

void RateConverter::feed(const float *const frames, const uint32_t count) {
    running = true;
    pending.insert(pending.end(), frames, frames + static_cast<size_t>(count) * 2);
}

uint32_t RateConverter::input_for(const uint32_t count, const uint32_t step) const {
    if (count == 0)
        return 0;
    const uint64_t last = (position + static_cast<uint64_t>(count - 1) * step) >> fraction_bits;
    const uint64_t have = pending.size() / 2;
    return last + 4 > have ? static_cast<uint32_t>(last + 4 - have) : 0;
}

uint32_t RateConverter::take(uint32_t count, const uint32_t step, std::vector<float> &out) {
    const uint64_t frames = pending.size() / 2;
    // the last place that can be made has three frames from there on
    const uint64_t end = frames >= 4 ? (frames - 3) << fraction_bits : 0;
    if (position >= end)
        count = 0;
    else if (step != 0)
        count = static_cast<uint32_t>(std::min<uint64_t>(count, (end - position + step - 1) / step));
    if (count == 0)
        return 0;

    const size_t old = out.size();
    out.resize(old + static_cast<size_t>(count) * 2);
    if (step == step_one)
        std::copy_n(pending.data() + (static_cast<size_t>(position >> fraction_bits) + 1) * 2, static_cast<size_t>(count) * 2, out.data() + old);
    else
        interpolate(out.data() + old, pending.data(), position, step, count);

    const uint64_t next = position + static_cast<uint64_t>(count) * step;
    // a fast sound may stand behind the frames it has: the ones it will skip are still to come
    const uint64_t used = std::min<uint64_t>(next >> fraction_bits, frames - 1);
    pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(used * 2));
    position = static_cast<uint32_t>(next - (used << fraction_bits));
    return count;
}

uint32_t RateConverter::finish(const uint32_t count, const uint32_t step, std::vector<float> &out) {
    if (!running)
        return 0;
    if (step == 0) // it would never end
        return 0;
    constexpr float zeros[tail_frames * 2] = {};
    feed(zeros, tail_frames);
    return take(count, step, out);
}

bool RateConverter::is_valid() const {
    // what take() leaves is less than a step behind the newest frame
    return pending.size() >= 2 && pending.size() % 2 == 0 && pending.size() <= (1u << 20) && position < 8 * step_one
        && std::ranges::all_of(pending, [](const float value) { return std::isfinite(value); });
}

} // namespace ngs
