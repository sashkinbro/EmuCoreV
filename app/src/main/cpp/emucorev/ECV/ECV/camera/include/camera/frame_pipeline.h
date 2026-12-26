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

#pragma once

// Host camera frame -> guest camera frame, with no platform dependency (host unit tested).
//
// Pipeline (same stage order and arithmetic as the SDL surface path it replaces):
//   YUV 4:2:0 planes -> ARGB (8-bit fixed point, gamma encoded) -> rotation -> centre crop + bilinear
//   scale (7 bit fractions) -> tone attributes -> primaries conversion in linear light -> guest format.
// Pixels are 0xAARRGGBB words, i.e. the byte order B,G,R,A of SDL's ARGB8888 on a little endian host.

#include "camera_policy.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ecv_camera {

enum class Primaries { Bt601, Bt709 };

// Matrix + range of a YUV source (BT.601 full range is the JFIF/JPEG matrix).
enum class YuvStd { Bt601Full, Bt601Limited, Bt709Full, Bt709Limited };

inline Primaries primaries_of(YuvStd s) {
    return s == YuvStd::Bt709Full || s == YuvStd::Bt709Limited ? Primaries::Bt709 : Primaries::Bt601;
}

// The four guest frame layouts. Yv12 is Y, V, U planes; Yuy2 is packed Y0 U Y1 V (also used for the
// guest's planar 4:2:2 format, which frame_copy.h unpacks).
enum class GuestKind { Argb, Abgr, Yv12, Yuy2 };

struct Argb {
    int w = 0, h = 0;
    std::vector<uint32_t> px;

    void reset(int nw, int nh) {
        w = nw;
        h = nh;
        px.resize(static_cast<size_t>(nw) * static_cast<size_t>(nh));
    }
    int pitch() const { return w * 4; }
    unsigned char *bytes() { return reinterpret_cast<unsigned char *>(px.data()); }
};

// A YUV_420_888 style image: full resolution Y, half resolution U and V with their own strides.
struct Yuv420View {
    const uint8_t *y = nullptr, *u = nullptr, *v = nullptr;
    int y_stride = 0, u_stride = 0, v_stride = 0;
    int u_pixel_stride = 1, v_pixel_stride = 1;
    int w = 0, h = 0;
};

// True when a plane of `width` x `height` samples at the given strides lies completely inside `length`
// bytes. Android's flexible YUV planes can overlap and have any strides, so every plane is checked.
inline bool yuv_plane_fits(int length, int row_stride, int pixel_stride, int width, int height) {
    if (length <= 0 || width <= 0 || height <= 0 || pixel_stride <= 0 || row_stride <= 0)
        return false;
    const size_t row_bytes = static_cast<size_t>(width - 1) * pixel_stride + 1;
    return row_bytes <= static_cast<size_t>(row_stride)
        && static_cast<size_t>(height - 1) * row_stride + row_bytes <= static_cast<size_t>(length);
}

// ---- YUV -> ARGB ------------------------------------------------------------------------------

namespace detail {

constexpr int kFixedShift = 6; // 6 fractional bits, as in the reference converter
constexpr int fx(double v) { return static_cast<int>(v * (1 << kFixedShift) + 0.5); }

struct YuvParam {
    int y_shift, y_factor, v_r, u_g, v_g, u_b;
};

inline const YuvParam &yuv_param(YuvStd s) {
    static const YuvParam table[] = {
        { 0, fx(1.0), fx(1.402), -fx(0.3441), -fx(0.7141), fx(1.772) }, // BT.601 full (JPEG)
        { 16, fx(1.1644), fx(1.596), -fx(0.3918), -fx(0.813), fx(2.0172) }, // BT.601 limited
        { 0, fx(1.0), fx(1.581), -fx(0.1881), -fx(0.47), fx(1.8629) }, // BT.709 full
        { 16, fx(1.1644), fx(1.7927), -fx(0.2132), -fx(0.5329), fx(2.1124) }, // BT.709 limited
    };
    return table[static_cast<int>(s)];
}

inline uint32_t clamp_shift(int v) {
    v >>= kFixedShift;
    return static_cast<uint32_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

} // namespace detail

inline bool decode_yuv420(const Yuv420View &s, YuvStd std_, Argb &out) {
    if (!s.y || !s.u || !s.v || s.w <= 0 || s.h <= 0 || s.y_stride < s.w || s.u_stride <= 0 || s.v_stride <= 0
        || s.u_pixel_stride <= 0 || s.v_pixel_stride <= 0)
        return false;
    out.reset(s.w, s.h);
    const detail::YuvParam &p = detail::yuv_param(std_);
    for (int y = 0; y < s.h; ++y) {
        const uint8_t *yr = s.y + static_cast<size_t>(y) * s.y_stride;
        const uint8_t *ur = s.u + static_cast<size_t>(y >> 1) * s.u_stride;
        const uint8_t *vr = s.v + static_cast<size_t>(y >> 1) * s.v_stride;
        uint32_t *dst = out.px.data() + static_cast<size_t>(y) * s.w;
        for (int x = 0; x < s.w; ++x) {
            const int u = ur[static_cast<size_t>(x >> 1) * s.u_pixel_stride] - 128;
            const int v = vr[static_cast<size_t>(x >> 1) * s.v_pixel_stride] - 128;
            const int yt = (yr[x] - p.y_shift) * p.y_factor;
            const uint32_t r = detail::clamp_shift(yt + v * p.v_r);
            const uint32_t g = detail::clamp_shift(yt + u * p.u_g + v * p.v_g);
            const uint32_t b = detail::clamp_shift(yt + u * p.u_b);
            dst[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
    return true;
}

// ---- Rotation, crop and bilinear scale ----------------------------------------------------------

// Clockwise rotation by 0/90/180/270 degrees.
inline void rotate_argb(const Argb &src, int rotation_cw, Argb &dst) {
    const bool swap = rotation_cw == 90 || rotation_cw == 270;
    dst.reset(swap ? src.h : src.w, swap ? src.w : src.h);
    const int sw = src.w, sh = src.h, dw = dst.w;
    for (int y = 0; y < sh; ++y) {
        const uint32_t *in = src.px.data() + static_cast<size_t>(y) * sw;
        switch (rotation_cw) {
        case 90:
            for (int x = 0; x < sw; ++x)
                dst.px[static_cast<size_t>(x) * dw + (sh - 1 - y)] = in[x];
            break;
        case 180: {
            uint32_t *out = dst.px.data() + static_cast<size_t>(sh - 1 - y) * dw;
            for (int x = 0; x < sw; ++x)
                out[sw - 1 - x] = in[x];
            break;
        }
        default: // 270
            for (int x = 0; x < sw; ++x)
                dst.px[static_cast<size_t>(sw - 1 - x) * dw + y] = in[x];
            break;
        }
    }
}

namespace detail {

constexpr int kScaleFrac = 7; // fraction bits of the interpolation weights
constexpr int kScaleOne = 1 << kScaleFrac;

struct ScalerAxis {
    int start = 0; // 16.16 source position of the first destination pixel centre, minus half a pixel
    int step = 0; // 16.16 source step per destination pixel
};

inline ScalerAxis scaler_axis(int src_n, int dst_n) {
    ScalerAxis a;
    a.step = static_cast<int>((static_cast<uint32_t>(src_n) << 16) / static_cast<uint32_t>(dst_n));
    const int64_t first = (static_cast<int64_t>(a.step) * 0x8000 + 0x8000) >> 16; // (step + 1) / 2
    a.start = static_cast<int>(first) - 0x8000;
    return a;
}

// a * (1 - f) + b * f per 8-bit channel, truncating, f in [0, 128].
inline uint32_t blend(uint32_t a, uint32_t b, uint32_t f) {
    const uint32_t g = kScaleOne - f;
    const uint32_t lo = (((a & 0x00FF00FFu) * g + (b & 0x00FF00FFu) * f) >> kScaleFrac) & 0x00FF00FFu;
    const uint32_t hi = ((((a >> 8) & 0x00FF00FFu) * g + ((b >> 8) & 0x00FF00FFu) * f) >> kScaleFrac) & 0x00FF00FFu;
    return lo | (hi << 8);
}

} // namespace detail

// Bilinear resample of `crop` of src to dw x dh: pixel centre aligned, edges clamped, 7 bit weights,
// vertical pass first (the behaviour of the reference scaler).
inline bool crop_scale_argb(const Argb &src, const Rect &crop, int dw, int dh, Argb &dst) {
    if (crop.w <= 0 || crop.h <= 0 || dw <= 0 || dh <= 0 || crop.x < 0 || crop.y < 0
        || crop.x + crop.w > src.w || crop.y + crop.h > src.h)
        return false;
    dst.reset(dw, dh);
    const detail::ScalerAxis ax = detail::scaler_axis(crop.w, dw);
    const detail::ScalerAxis ay = detail::scaler_axis(crop.h, dh);

    struct Tap {
        int index;
        uint32_t frac;
    };
    std::vector<Tap> taps(static_cast<size_t>(dw));
    auto tap_at = [](const detail::ScalerAxis &a, int n, int i) {
        const int64_t fp = static_cast<int64_t>(a.start) + static_cast<int64_t>(a.step) * i;
        if (fp < 0)
            return Tap{ 0, 0u };
        const int index = static_cast<int>(static_cast<uint32_t>(fp) >> 16);
        if (index > n - 2)
            return Tap{ std::max(n - 2, 0), n >= 2 ? static_cast<uint32_t>(detail::kScaleOne) : 0u };
        return Tap{ index, (static_cast<uint32_t>(fp) >> (16 - detail::kScaleFrac)) & (detail::kScaleOne - 1) };
    };
    for (int i = 0; i < dw; ++i)
        taps[static_cast<size_t>(i)] = tap_at(ax, crop.w, i);

    const uint32_t *base = src.px.data() + static_cast<size_t>(crop.y) * src.w + crop.x;
    for (int j = 0; j < dh; ++j) {
        const Tap ty = tap_at(ay, crop.h, j);
        const uint32_t *r0 = base + static_cast<size_t>(ty.index) * src.w;
        const uint32_t *r1 = ty.frac ? r0 + src.w : r0;
        uint32_t *out = dst.px.data() + static_cast<size_t>(j) * dw;
        for (int i = 0; i < dw; ++i) {
            const Tap tx = taps[static_cast<size_t>(i)];
            const int x1 = tx.frac ? tx.index + 1 : tx.index;
            const uint32_t left = detail::blend(r0[tx.index], r1[tx.index], ty.frac);
            const uint32_t right = detail::blend(r0[x1], r1[x1], ty.frac);
            out[i] = detail::blend(left, right, tx.frac);
        }
    }
    return true;
}

// ---- Colour primaries -----------------------------------------------------------------------------

namespace detail {

struct PrimariesTables {
    float linear[256];
    uint8_t encode[16385]; // sRGB OETF of i / 16384, rounded to 8 bits
    PrimariesTables() {
        for (int i = 0; i < 256; ++i) {
            const float v = static_cast<float>(i) / 255.0f;
            linear[i] = v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
        }
        for (int i = 0; i <= 16384; ++i) {
            const float v = static_cast<float>(i) / 16384.0f;
            const float e = v <= 0.0031308f ? v * 12.92f : std::pow(v, 1.0f / 2.4f) * 1.055f - 0.055f;
            encode[i] = static_cast<uint8_t>(std::lround(std::clamp(e, 0.0f, 1.0f) * 255.0f));
        }
    }
};

} // namespace detail

// Converts gamma encoded (sRGB transfer) pixels between BT.601 and BT.709 primaries through linear light.
// Alpha is untouched. A no-op when the primaries already match.
inline void convert_primaries(Argb &img, Primaries from, Primaries to) {
    if (from == to)
        return;
    static const detail::PrimariesTables tables;
    static const float k601to709[9] = { 0.939542f, 0.050181f, 0.010277f, 0.017772f, 0.965793f, 0.016435f, -0.001622f, -0.004370f, 1.005991f };
    static const float k709to601[9] = { 1.065379f, -0.055401f, -0.009978f, -0.019633f, 1.036363f, -0.016731f, 0.001632f, 0.004412f, 0.993956f };
    const float *m = from == Primaries::Bt601 ? k601to709 : k709to601;
    const auto encode = [&](float v) {
        int i = static_cast<int>(v * 16384.0f + 0.5f);
        i = v < 0.0f ? 0 : (i > 16384 ? 16384 : i);
        return static_cast<uint32_t>(tables.encode[i]);
    };
    for (uint32_t &p : img.px) {
        const float r = tables.linear[(p >> 16) & 0xFF];
        const float g = tables.linear[(p >> 8) & 0xFF];
        const float b = tables.linear[p & 0xFF];
        const uint32_t nr = encode(m[0] * r + m[1] * g + m[2] * b);
        const uint32_t ng = encode(m[3] * r + m[4] * g + m[5] * b);
        const uint32_t nb = encode(m[6] * r + m[7] * g + m[8] * b);
        p = (p & 0xFF000000u) | (nr << 16) | (ng << 8) | nb;
    }
}

// ---- ARGB -> guest formats ----------------------------------------------------------------------

inline int guest_pitch(GuestKind kind, int width) {
    switch (kind) {
    case GuestKind::Argb:
    case GuestKind::Abgr: return width * 4;
    case GuestKind::Yv12: return (width + 3) & ~3;
    case GuestKind::Yuy2: return (4 * ((width + 1) / 2) + 3) & ~3;
    }
    return 0;
}

inline size_t guest_size(GuestKind kind, int width, int height) {
    const size_t pitch = static_cast<size_t>(guest_pitch(kind, width));
    size_t size = pitch * static_cast<size_t>(height);
    if (kind == GuestKind::Yv12)
        size += 2 * ((pitch + 1) / 2) * static_cast<size_t>((height + 1) / 2);
    return size;
}

struct GuestFrame {
    std::vector<uint8_t> data;
    int w = 0, h = 0, pitch = 0;
    size_t size() const { return data.size(); }
    explicit operator bool() const { return !data.empty(); }
};

namespace detail {

struct RgbToYuv {
    int y_offset;
    float y[3], u[3], v[3];
};

inline const RgbToYuv &rgb_to_yuv(bool limited) {
    static const RgbToYuv full = { 0, { 0.2990f, 0.5870f, 0.1140f }, { -0.1687f, -0.3313f, 0.5000f }, { 0.5000f, -0.4187f, -0.0813f } };
    static const RgbToYuv lim = { 16, { 0.2568f, 0.5041f, 0.0979f }, { -0.1482f, -0.2910f, 0.4392f }, { 0.4392f, -0.3678f, -0.0714f } };
    return limited ? lim : full;
}

inline uint8_t quantize(const float *k, int offset, unsigned r, unsigned g, unsigned b) {
    const int v = static_cast<int>(k[0] * static_cast<float>(r) + k[1] * static_cast<float>(g) + k[2] * static_cast<float>(b) + 0.5f) + offset;
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

} // namespace detail

// Writes the guest layout of `in` (BT.601 full or limited range for the YUV kinds). The primaries of `in`
// must already match the guest's (BT.709 for ARGB/ABGR, BT.601 for the YUV kinds).
inline void encode_guest(const Argb &in, GuestKind kind, bool limited, GuestFrame &out) {
    const int w = in.w, h = in.h;
    out.w = w;
    out.h = h;
    out.pitch = guest_pitch(kind, w);
    out.data.assign(guest_size(kind, w, h), 0);
    uint8_t *dst = out.data.data();
    const size_t pitch = static_cast<size_t>(out.pitch);
    switch (kind) {
    case GuestKind::Argb:
        for (int y = 0; y < h; ++y)
            std::copy_n(reinterpret_cast<const uint8_t *>(in.px.data() + static_cast<size_t>(y) * w), static_cast<size_t>(w) * 4, dst + y * pitch);
        return;
    case GuestKind::Abgr:
        for (int y = 0; y < h; ++y) {
            const uint32_t *s = in.px.data() + static_cast<size_t>(y) * w;
            uint32_t *d = reinterpret_cast<uint32_t *>(dst + y * pitch);
            for (int x = 0; x < w; ++x) {
                const uint32_t p = s[x];
                d[x] = (p & 0xFF00FF00u) | ((p >> 16) & 0xFFu) | ((p & 0xFFu) << 16);
            }
        }
        return;
    default: break;
    }

    const detail::RgbToYuv &k = detail::rgb_to_yuv(limited);
    const auto unpack = [](uint32_t p, unsigned &r, unsigned &g, unsigned &b) {
        r = (p >> 16) & 0xFF;
        g = (p >> 8) & 0xFF;
        b = p & 0xFF;
    };
    if (kind == GuestKind::Yv12) {
        const size_t cpitch = (pitch + 1) / 2;
        uint8_t *v_plane = dst + pitch * h;
        uint8_t *u_plane = v_plane + cpitch * ((h + 1) / 2);
        for (int y = 0; y < h; ++y) {
            const uint32_t *s = in.px.data() + static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                unsigned r, g, b;
                unpack(s[x], r, g, b);
                dst[y * pitch + x] = detail::quantize(k.y, k.y_offset, r, g, b);
            }
        }
        for (int j = 0; j < h / 2; ++j) {
            const uint32_t *s0 = in.px.data() + static_cast<size_t>(2 * j) * w;
            const uint32_t *s1 = s0 + w;
            for (int i = 0; i < w / 2; ++i) {
                const uint32_t p1 = s0[2 * i], p2 = s0[2 * i + 1], p3 = s1[2 * i], p4 = s1[2 * i + 1];
                const unsigned r = (((p1 >> 16) & 0xFF) + ((p2 >> 16) & 0xFF) + ((p3 >> 16) & 0xFF) + ((p4 >> 16) & 0xFF)) >> 2;
                const unsigned g = (((p1 >> 8) & 0xFF) + ((p2 >> 8) & 0xFF) + ((p3 >> 8) & 0xFF) + ((p4 >> 8) & 0xFF)) >> 2;
                const unsigned b = ((p1 & 0xFF) + (p2 & 0xFF) + (p3 & 0xFF) + (p4 & 0xFF)) >> 2;
                u_plane[j * cpitch + i] = detail::quantize(k.u, 128, r, g, b);
                v_plane[j * cpitch + i] = detail::quantize(k.v, 128, r, g, b);
            }
        }
        return;
    }
    // Yuy2: Y0 U Y1 V, chroma from the pair average.
    for (int y = 0; y < h; ++y) {
        const uint32_t *s = in.px.data() + static_cast<size_t>(y) * w;
        uint8_t *d = dst + y * pitch;
        for (int i = 0; i < w / 2; ++i) {
            unsigned r, g, b, r1, g1, b1;
            unpack(s[2 * i], r, g, b);
            unpack(s[2 * i + 1], r1, g1, b1);
            const unsigned ar = (r + r1) / 2, ag = (g + g1) / 2, ab = (b + b1) / 2;
            d[4 * i] = detail::quantize(k.y, k.y_offset, r, g, b);
            d[4 * i + 1] = detail::quantize(k.u, 128, ar, ag, ab);
            d[4 * i + 2] = detail::quantize(k.y, k.y_offset, r1, g1, b1);
            d[4 * i + 3] = detail::quantize(k.v, 128, ar, ag, ab);
        }
    }
}

// ---- Whole frame ----------------------------------------------------------------------------------

struct RenderPlan {
    int width = 0, height = 0; // guest frame size
    GuestKind kind = GuestKind::Argb;
    bool limited = false; // BT.601 limited range for the YUV kinds
    int rotation_cw = 0;
    int zoom_x10 = kZoomMin;
    Adjust adjust;
};

struct Scratch {
    Argb a, b;
};

// Renders `src` (gamma encoded ARGB with the given primaries) into the guest frame. `src` may be a
// persistent static image or the scratch.a buffer the caller just decoded into (it is then reused).
inline bool render_guest_frame(const Argb &src, Primaries src_primaries, const RenderPlan &plan, Scratch &scratch, GuestFrame &out) {
    if (plan.width <= 0 || plan.height <= 0 || src.w <= 0 || src.h <= 0 || src.px.size() < static_cast<size_t>(src.w) * src.h)
        return false;
    const Argb *cur = &src;
    const auto spare = [&]() -> Argb & { return cur == &scratch.a ? scratch.b : scratch.a; };
    // A stage that edits pixels in place must not touch a persistent source.
    const auto own = [&]() -> Argb & {
        if (cur != &scratch.a && cur != &scratch.b) {
            Argb &copy = spare();
            copy = *cur;
            cur = &copy;
        }
        return cur == &scratch.a ? scratch.a : scratch.b;
    };

    if (plan.rotation_cw != 0) {
        Argb &dst = spare();
        rotate_argb(*cur, plan.rotation_cw, dst);
        cur = &dst;
    }
    const Rect full{ 0, 0, cur->w, cur->h };
    const Rect crop = center_crop(cur->w, cur->h, plan.width, plan.height, plan.zoom_x10);
    if (crop.w <= 0 || crop.h <= 0)
        return false;
    if (!(crop == full) || cur->w != plan.width || cur->h != plan.height) {
        Argb &dst = spare();
        if (!crop_scale_argb(*cur, crop, plan.width, plan.height, dst))
            return false;
        cur = &dst;
    }
    if (!plan.adjust.identity()) {
        Argb &img = own();
        adjust_argb(img.bytes(), img.w, img.h, img.pitch(), plan.adjust);
    }
    const Primaries target = plan.kind == GuestKind::Argb || plan.kind == GuestKind::Abgr ? Primaries::Bt709 : Primaries::Bt601;
    if (src_primaries != target) {
        Argb &img = own();
        convert_primaries(img, src_primaries, target);
    }
    encode_guest(*cur, plan.kind, plan.limited, out);
    return true;
}

// A YUV source whose matrix and range already are the guest's, and that needs no geometry or tone
// change, is only re-laid-out (Y, V, U planes / packed 4:2:2 with the chroma row repeated): the values
// are copied, not converted through RGB.
inline bool yuv_is_passthrough(YuvStd std_, const RenderPlan &plan, int src_w, int src_h) {
    if (plan.kind != GuestKind::Yv12 && plan.kind != GuestKind::Yuy2)
        return false;
    if (std_ != (plan.limited ? YuvStd::Bt601Limited : YuvStd::Bt601Full))
        return false;
    return plan.rotation_cw == 0 && plan.zoom_x10 <= kZoomMin && plan.adjust.identity()
        && src_w == plan.width && src_h == plan.height;
}

inline bool repack_yuv420(const Yuv420View &s, GuestKind kind, GuestFrame &out) {
    if (!s.y || !s.u || !s.v || s.w <= 0 || s.h <= 0 || s.y_stride < s.w || s.u_stride <= 0 || s.v_stride <= 0
        || s.u_pixel_stride <= 0 || s.v_pixel_stride <= 0 || (kind != GuestKind::Yv12 && kind != GuestKind::Yuy2))
        return false;
    out.w = s.w;
    out.h = s.h;
    out.pitch = guest_pitch(kind, s.w);
    out.data.assign(guest_size(kind, s.w, s.h), 0);
    uint8_t *dst = out.data.data();
    const size_t pitch = static_cast<size_t>(out.pitch);
    const auto u_at = [&](int x, int y) { return s.u[static_cast<size_t>(y >> 1) * s.u_stride + static_cast<size_t>(x >> 1) * s.u_pixel_stride]; };
    const auto v_at = [&](int x, int y) { return s.v[static_cast<size_t>(y >> 1) * s.v_stride + static_cast<size_t>(x >> 1) * s.v_pixel_stride]; };
    if (kind == GuestKind::Yv12) {
        const size_t cpitch = (pitch + 1) / 2;
        uint8_t *v_plane = dst + pitch * s.h;
        uint8_t *u_plane = v_plane + cpitch * ((s.h + 1) / 2);
        for (int y = 0; y < s.h; ++y)
            std::copy_n(s.y + static_cast<size_t>(y) * s.y_stride, static_cast<size_t>(s.w), dst + y * pitch);
        for (int j = 0; j < s.h / 2; ++j)
            for (int i = 0; i < s.w / 2; ++i) {
                u_plane[j * cpitch + i] = u_at(2 * i, 2 * j);
                v_plane[j * cpitch + i] = v_at(2 * i, 2 * j);
            }
        return true;
    }
    for (int y = 0; y < s.h; ++y) {
        const uint8_t *yr = s.y + static_cast<size_t>(y) * s.y_stride;
        uint8_t *d = dst + y * pitch;
        for (int i = 0; i < s.w / 2; ++i) {
            d[4 * i] = yr[2 * i];
            d[4 * i + 1] = u_at(2 * i, y);
            d[4 * i + 2] = yr[2 * i + 1];
            d[4 * i + 3] = v_at(2 * i, y);
        }
    }
    return true;
}

// Camera frame in, guest frame out (decode into scratch.a, then the common path).
inline bool render_yuv_frame(const Yuv420View &src, YuvStd std_, const RenderPlan &plan, Scratch &scratch, GuestFrame &out) {
    if (yuv_is_passthrough(std_, plan, src.w, src.h))
        return repack_yuv420(src, plan.kind, out);
    if (!decode_yuv420(src, std_, scratch.a))
        return false;
    return render_guest_frame(scratch.a, primaries_of(std_), plan, scratch, out);
}

// What a read answers while the host camera has no new picture. The console (measured, 26 Dec 2026): a camera that has just been started
// answers without an error, status "not stable", in the waiting mode as well, until its first picture is there. An error here makes a
// game believe that there is no camera. Only a camera that was already running can time out.
enum class NoFrame { Wait, AlreadyRead, WakingUp, Timeout };
constexpr NoFrame without_new_frame(const bool had_frame, const bool waits, const uint64_t waited_ns, const uint64_t frame_ns, const uint64_t limit_ns) {
    if (!had_frame)
        return waits && waited_ns < frame_ns ? NoFrame::Wait : NoFrame::WakingUp;
    if (!waits)
        return NoFrame::AlreadyRead;
    return waited_ns < limit_ns ? NoFrame::Wait : NoFrame::Timeout;
}

// When the picture after this one is due. Counted from when this one was due, not from when the game has got it: otherwise the time
// spent on each picture adds up until one of the camera's is missed (19 pictures took 700-800 ms on a tablet, 634 ms on the console).
// `taken_us`: when this one was taken. A game that reads more slowly than the camera delivers does not collect a debt.
constexpr uint64_t next_frame_due(const uint64_t due_us, const uint64_t taken_us, const uint64_t frame_us) {
    if (due_us == 0)
        return taken_us + frame_us;
    return due_us + frame_us > taken_us ? due_us + frame_us : taken_us;
}

} // namespace ecv_camera
