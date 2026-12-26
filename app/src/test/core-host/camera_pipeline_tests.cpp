// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// Host tests for the camera frame pipeline (YUV decode, rotation, crop/scale, primaries, guest formats).
// The scene fixtures and most expectations are the ones the SDL surface path was verified with on a device
// (limited range NV12 scene, exact 16/235 luma for limited range, chroma 240/90 for the red/blue blocks).

#include <camera/frame_pipeline.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

using namespace ecv_camera;

namespace {

// 4x4 NV12 scene: black, white / red, blue 2x2 blocks. Row padding (8 byte rows for 4 pixels) is noisy.
struct Nv12Scene {
    std::array<uint8_t, 48> bytes{};
    explicit Nv12Scene(bool full_range = false) {
        bytes.fill(0xCD);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x) {
                if (full_range)
                    bytes[y * 8 + x] = y < 2 ? (x < 2 ? 0 : 255) : (x < 2 ? 76 : 29);
                else
                    bytes[y * 8 + x] = y < 2 ? (x < 2 ? 16 : 235) : (x < 2 ? 81 : 41);
            }
        const uint8_t limited[] = { 128, 128, 128, 128, 90, 240, 240, 110 };
        const uint8_t full[] = { 128, 128, 128, 128, 85, 255, 255, 107 };
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 4; ++x)
                bytes[32 + y * 8 + x] = (full_range ? full : limited)[y * 4 + x];
    }
    Yuv420View view() const {
        Yuv420View v;
        v.y = bytes.data();
        v.u = bytes.data() + 32;
        v.v = bytes.data() + 33;
        v.y_stride = v.u_stride = v.v_stride = 8;
        v.u_pixel_stride = v.v_pixel_stride = 2;
        v.w = v.h = 4;
        return v;
    }
};

bool render(const Nv12Scene &scene, YuvStd std_, GuestKind kind, bool limited, int size, GuestFrame &out) {
    Scratch scratch;
    RenderPlan plan;
    plan.width = plan.height = size;
    plan.kind = kind;
    plan.limited = limited;
    return render_yuv_frame(scene.view(), std_, plan, scratch, out);
}

// B,G,R,A of pixel (x, y) of an ARGB guest frame.
struct Px {
    int r, g, b, a;
};
Px argb_at(const GuestFrame &f, int x, int y) {
    const uint8_t *p = f.data.data() + static_cast<size_t>(y) * f.pitch + x * 4;
    return { p[2], p[1], p[0], p[3] };
}

void expect_rgb_scene(const GuestFrame &f) {
    Px p = argb_at(f, 0, 0);
    EXPECT_LE(p.r, 2);
    EXPECT_LE(p.g, 2);
    EXPECT_LE(p.b, 2);
    EXPECT_EQ(p.a, 255);
    p = argb_at(f, f.w - 1, 0);
    EXPECT_GE(p.r, 253);
    EXPECT_GE(p.g, 253);
    EXPECT_GE(p.b, 253);
    EXPECT_EQ(p.a, 255);
    p = argb_at(f, 0, f.h - 1);
    EXPECT_GT(p.r, p.g + 100);
    EXPECT_GT(p.r, p.b + 100);
    EXPECT_EQ(p.a, 255);
    p = argb_at(f, f.w - 1, f.h - 1);
    EXPECT_GT(p.b, p.r + 100);
    EXPECT_GT(p.b, p.g + 100);
    EXPECT_EQ(p.a, 255);
}

} // namespace

TEST(CameraPipeline, LimitedNv12ToArgbHasOpaqueCorrectChannels) {
    GuestFrame f;
    ASSERT_TRUE(render(Nv12Scene(), YuvStd::Bt601Limited, GuestKind::Argb, false, 4, f));
    EXPECT_EQ(f.size(), 4u * 4 * 4);
    expect_rgb_scene(f);
}

TEST(CameraPipeline, LimitedNv12ToAbgrSwapsRedAndBlueBytes) {
    GuestFrame argb, abgr;
    ASSERT_TRUE(render(Nv12Scene(), YuvStd::Bt601Limited, GuestKind::Argb, false, 4, argb));
    ASSERT_TRUE(render(Nv12Scene(), YuvStd::Bt601Limited, GuestKind::Abgr, false, 4, abgr));
    const uint8_t *red_argb = argb.data.data() + 3 * argb.pitch;
    const uint8_t *red_abgr = abgr.data.data() + 3 * abgr.pitch;
    EXPECT_GT(red_argb[2], red_argb[0] + 100); // B,G,R,A
    EXPECT_GT(red_abgr[0], red_abgr[2] + 100); // R,G,B,A
    for (size_t i = 0; i < argb.data.size(); i += 4) {
        EXPECT_EQ(argb.data[i], abgr.data[i + 2]);
        EXPECT_EQ(argb.data[i + 1], abgr.data[i + 1]);
        EXPECT_EQ(argb.data[i + 2], abgr.data[i]);
        EXPECT_EQ(argb.data[i + 3], 255);
    }
}

TEST(CameraPipeline, FullRangeNv12DecodesBlackWhiteAndOpaqueAlpha) {
    GuestFrame f;
    ASSERT_TRUE(render(Nv12Scene(true), YuvStd::Bt601Full, GuestKind::Argb, false, 4, f));
    expect_rgb_scene(f);
}

TEST(CameraPipeline, ResizeKeepsSceneAndAlpha) {
    for (int size : { 2, 8 }) {
        GuestFrame f;
        ASSERT_TRUE(render(Nv12Scene(), YuvStd::Bt601Limited, GuestKind::Abgr, false, size, f));
        EXPECT_EQ(f.w, size);
        EXPECT_EQ(f.h, size);
        // ABGR bytes are R,G,B,A: reuse the ARGB checks on a swapped copy.
        GuestFrame swapped = f;
        for (size_t i = 0; i < swapped.data.size(); i += 4)
            std::swap(swapped.data[i], swapped.data[i + 2]);
        expect_rgb_scene(swapped);
    }
}

TEST(CameraPipeline, Yv12FullAndLimitedRangeChangeLuma) {
    GuestFrame full, limited;
    ASSERT_TRUE(render(Nv12Scene(), YuvStd::Bt601Limited, GuestKind::Yv12, false, 4, full));
    ASSERT_TRUE(render(Nv12Scene(), YuvStd::Bt601Limited, GuestKind::Yv12, true, 4, limited));
    EXPECT_NEAR(full.data[0], 0, 1);
    EXPECT_NEAR(full.data[3], 255, 1);
    EXPECT_EQ(limited.data[0], 16);
    EXPECT_EQ(limited.data[3], 235);
}

TEST(CameraPipeline, Yuy2FullAndLimitedRangeChangeLuma) {
    GuestFrame full, limited;
    ASSERT_TRUE(render(Nv12Scene(), YuvStd::Bt601Limited, GuestKind::Yuy2, false, 4, full));
    ASSERT_TRUE(render(Nv12Scene(), YuvStd::Bt601Limited, GuestKind::Yuy2, true, 4, limited));
    EXPECT_NEAR(full.data[0], 0, 1);
    EXPECT_NEAR(full.data[6], 255, 1);
    EXPECT_EQ(limited.data[0], 16);
    EXPECT_EQ(limited.data[6], 235);
}

TEST(CameraPipeline, SameSpaceYuvKeepsActiveValuesAndNeverTouchesTheInput) {
    const Nv12Scene scene;
    const auto before = scene.bytes;
    GuestFrame f;
    ASSERT_TRUE(render(scene, YuvStd::Bt601Limited, GuestKind::Yv12, true, 4, f));
    EXPECT_EQ(scene.bytes, before);
    const uint8_t *y = f.data.data();
    EXPECT_EQ(y[0], 16);
    EXPECT_EQ(y[3], 235);
    EXPECT_EQ(y[3 * f.pitch], 81);
    EXPECT_EQ(y[3 * f.pitch + 3], 41);
    const int cp = (f.pitch + 1) / 2;
    const uint8_t *v = y + f.pitch * 4; // Y, V, U plane order
    const uint8_t *u = v + cp * 2;
    EXPECT_EQ(v[cp], 240);
    EXPECT_EQ(u[cp], 90);
}

TEST(CameraPipeline, GuestSizesAndPitches) {
    EXPECT_EQ(guest_pitch(GuestKind::Argb, 320), 1280);
    EXPECT_EQ(guest_pitch(GuestKind::Yv12, 320), 320);
    EXPECT_EQ(guest_pitch(GuestKind::Yuy2, 320), 640);
    EXPECT_EQ(guest_size(GuestKind::Yv12, 640, 480), 640u * 480 + 2 * 320 * 240);
    EXPECT_EQ(guest_size(GuestKind::Yuy2, 640, 480), 640u * 480 * 2);
}

TEST(CameraPipeline, PlanarAndSemiPlanarChromaGiveTheSameImage) {
    const Nv12Scene scene;
    // The same scene as three planes with pixel stride 1 and unequal strides.
    std::array<uint8_t, 4 * 8> y{};
    std::array<uint8_t, 2 * 5> u{}, v{};
    y.fill(0xCD);
    u.fill(0xCD);
    v.fill(0xCD);
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            y[r * 8 + c] = scene.bytes[r * 8 + c];
    for (int r = 0; r < 2; ++r)
        for (int c = 0; c < 2; ++c) {
            u[r * 5 + c] = scene.bytes[32 + r * 8 + 2 * c];
            v[r * 5 + c] = scene.bytes[32 + r * 8 + 2 * c + 1];
        }
    Yuv420View planar;
    planar.y = y.data();
    planar.u = u.data();
    planar.v = v.data();
    planar.y_stride = 8;
    planar.u_stride = planar.v_stride = 5;
    planar.w = planar.h = 4;
    Argb a, b;
    ASSERT_TRUE(decode_yuv420(scene.view(), YuvStd::Bt601Limited, a));
    ASSERT_TRUE(decode_yuv420(planar, YuvStd::Bt601Limited, b));
    EXPECT_EQ(a.px, b.px);
}

TEST(CameraPipeline, DecodeRejectsBadViews) {
    const Nv12Scene scene;
    Argb out;
    Yuv420View v = scene.view();
    v.u = nullptr;
    EXPECT_FALSE(decode_yuv420(v, YuvStd::Bt601Full, out));
    v = scene.view();
    v.y_stride = 2; // smaller than the width
    EXPECT_FALSE(decode_yuv420(v, YuvStd::Bt601Full, out));
    v = scene.view();
    v.w = 0;
    EXPECT_FALSE(decode_yuv420(v, YuvStd::Bt601Full, out));
}

TEST(CameraPipeline, JpegAndLimitedMatricesDecodeGreyIdentically) {
    // Mid grey with neutral chroma: full range 128 equals limited range 126 (+/- fixed point rounding).
    uint8_t y_full[4] = { 128, 128, 128, 128 }, y_lim[4] = { 126, 126, 126, 126 };
    uint8_t uv[2] = { 128, 128 };
    Yuv420View a, b;
    a.y = y_full;
    b.y = y_lim;
    a.u = b.u = uv;
    a.v = b.v = uv + 1;
    a.y_stride = b.y_stride = 2;
    a.u_stride = b.u_stride = a.v_stride = b.v_stride = 2;
    a.u_pixel_stride = b.u_pixel_stride = a.v_pixel_stride = b.v_pixel_stride = 2;
    a.w = a.h = b.w = b.h = 2;
    Argb ra, rb;
    ASSERT_TRUE(decode_yuv420(a, YuvStd::Bt601Full, ra));
    ASSERT_TRUE(decode_yuv420(b, YuvStd::Bt601Limited, rb));
    for (size_t i = 0; i < ra.px.size(); ++i)
        EXPECT_NEAR(static_cast<int>(ra.px[i] & 0xFF), static_cast<int>(rb.px[i] & 0xFF), 2);
}

// ---- geometry ---------------------------------------------------------------------------------------

TEST(CameraPipeline, RotationMapsPixelsClockwise) {
    Argb src;
    src.reset(3, 2);
    for (int i = 0; i < 6; ++i)
        src.px[i] = static_cast<uint32_t>(i + 1); // row 0: 1 2 3, row 1: 4 5 6
    Argb r90, r180, r270;
    rotate_argb(src, 90, r90);
    rotate_argb(src, 180, r180);
    rotate_argb(src, 270, r270);
    EXPECT_EQ(r90.w, 2);
    EXPECT_EQ(r90.h, 3);
    EXPECT_EQ(r90.px, (std::vector<uint32_t>{ 4, 1, 5, 2, 6, 3 }));
    EXPECT_EQ(r180.px, (std::vector<uint32_t>{ 6, 5, 4, 3, 2, 1 }));
    EXPECT_EQ(r270.px, (std::vector<uint32_t>{ 3, 6, 2, 5, 1, 4 }));
}

TEST(CameraPipeline, SameSizeScaleIsTheIdentity) {
    Argb src, dst;
    src.reset(5, 4);
    for (size_t i = 0; i < src.px.size(); ++i)
        src.px[i] = 0xFF000000u | static_cast<uint32_t>(i * 7919u & 0xFFFFFF);
    ASSERT_TRUE(crop_scale_argb(src, { 0, 0, 5, 4 }, 5, 4, dst));
    EXPECT_EQ(dst.px, src.px);
}

TEST(CameraPipeline, BilinearUpscaleUsesPixelCentresAndClampedEdges) {
    Argb src, dst;
    src.reset(2, 1);
    src.px = { 0xFF000000u, 0xFFFFFFFFu };
    ASSERT_TRUE(crop_scale_argb(src, { 0, 0, 2, 1 }, 4, 1, dst));
    // 7 bit weights, truncating: 0, 63, 191, 255 per channel (alpha stays 255).
    const uint32_t grey[4] = { 0, 63, 191, 255 };
    for (int i = 0; i < 4; ++i) {
        const uint32_t v = grey[i];
        EXPECT_EQ(dst.px[i], 0xFF000000u | (v << 16) | (v << 8) | v) << i;
    }
}

TEST(CameraPipeline, DownscaleOfAConstantImageStaysConstant) {
    Argb src, dst;
    src.reset(16, 12);
    std::fill(src.px.begin(), src.px.end(), 0xFF336699u);
    ASSERT_TRUE(crop_scale_argb(src, { 0, 0, 16, 12 }, 4, 3, dst));
    for (const uint32_t p : dst.px)
        EXPECT_EQ(p, 0xFF336699u);
}

TEST(CameraPipeline, CropOutsideTheImageIsRejected) {
    Argb src, dst;
    src.reset(4, 4);
    EXPECT_FALSE(crop_scale_argb(src, { 2, 2, 4, 4 }, 4, 4, dst));
    EXPECT_FALSE(crop_scale_argb(src, { 0, 0, 0, 4 }, 4, 4, dst));
    EXPECT_FALSE(crop_scale_argb(src, { 0, 0, 4, 4 }, 0, 4, dst));
}

TEST(CameraPipeline, WideSourceIsCentreCroppedNotStretched) {
    // Four 2-pixel bands R,G,B,W in an 8x4 image; a 4x4 target keeps only the centre bands G,B.
    Argb src;
    src.reset(8, 4);
    const uint32_t bands[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu };
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 8; ++x)
            src.px[y * 8 + x] = bands[x / 2];
    Scratch scratch;
    RenderPlan plan;
    plan.width = plan.height = 4;
    GuestFrame f;
    ASSERT_TRUE(render_guest_frame(src, Primaries::Bt709, plan, scratch, f));
    Px p = argb_at(f, 0, 0);
    EXPECT_GT(p.g, 200);
    EXPECT_LT(p.r, 60);
    EXPECT_LT(p.b, 60);
    p = argb_at(f, 3, 0);
    EXPECT_GT(p.b, 200);
    EXPECT_LT(p.r, 60);
    EXPECT_LT(p.g, 60);
    EXPECT_EQ(src.px[0], bands[0]); // a persistent source is never edited
}

TEST(CameraPipeline, ZoomAndRotationApplyBeforeScaling) {
    // 4x2 source rotated 90 degrees clockwise becomes 2x4: left column of the result is the bottom row.
    Argb src;
    src.reset(4, 2);
    for (int x = 0; x < 4; ++x) {
        src.px[x] = 0xFFFF0000u; // top row red
        src.px[4 + x] = 0xFF0000FFu; // bottom row blue
    }
    Scratch scratch;
    RenderPlan plan;
    plan.width = 2;
    plan.height = 4;
    plan.rotation_cw = 90;
    GuestFrame f;
    ASSERT_TRUE(render_guest_frame(src, Primaries::Bt709, plan, scratch, f));
    EXPECT_EQ(argb_at(f, 0, 0).b, 255); // bottom row (blue) is now the left column
    EXPECT_EQ(argb_at(f, 1, 0).r, 255);
}

TEST(CameraPipeline, PlanAndSourceValidation) {
    Argb src;
    src.reset(4, 4);
    Scratch scratch;
    RenderPlan plan;
    GuestFrame f;
    EXPECT_FALSE(render_guest_frame(src, Primaries::Bt709, plan, scratch, f)); // 0x0 target
    plan.width = plan.height = 4;
    Argb empty;
    EXPECT_FALSE(render_guest_frame(empty, Primaries::Bt709, plan, scratch, f));
    EXPECT_TRUE(render_guest_frame(src, Primaries::Bt709, plan, scratch, f));
}

// ---- tone and primaries -----------------------------------------------------------------------------

TEST(CameraPipeline, ToneAdjustmentIsAppliedToTheRenderedFrame) {
    Argb src;
    src.reset(2, 2);
    std::fill(src.px.begin(), src.px.end(), 0xFF202020u);
    Scratch scratch;
    RenderPlan plan;
    plan.width = plan.height = 2;
    plan.adjust.effect = 1; // negative
    GuestFrame f;
    ASSERT_TRUE(render_guest_frame(src, Primaries::Bt709, plan, scratch, f));
    EXPECT_EQ(argb_at(f, 0, 0).r, 255 - 0x20);
    EXPECT_EQ(src.px[0], 0xFF202020u);
}

TEST(CameraPipeline, GreysAndAlphaSurvivePrimariesConversion) {
    Argb img;
    img.reset(256, 1);
    for (int i = 0; i < 256; ++i)
        img.px[i] = (static_cast<uint32_t>(i) << 0) | (static_cast<uint32_t>(i) << 8) | (static_cast<uint32_t>(i) << 16) | 0x80000000u;
    Argb original = img;
    convert_primaries(img, Primaries::Bt601, Primaries::Bt709);
    convert_primaries(img, Primaries::Bt709, Primaries::Bt601);
    for (int i = 0; i < 256; ++i) {
        EXPECT_EQ(img.px[i] >> 24, 0x80u);
        for (int shift : { 0, 8, 16 })
            EXPECT_NEAR(static_cast<int>((img.px[i] >> shift) & 0xFF), static_cast<int>((original.px[i] >> shift) & 0xFF), 2) << i;
    }
}

TEST(CameraPipeline, PureRedMovesBetweenPrimariesLikeTheReferenceMatrix) {
    Argb img;
    img.reset(1, 1);
    img.px[0] = 0xFFFF0000u;
    convert_primaries(img, Primaries::Bt601, Primaries::Bt709);
    // linear (1,0,0) * 601->709 matrix = (0.939542, 0.017772, -0.001622) -> sRGB encode -> (248, 36, 0)
    EXPECT_NEAR(static_cast<int>((img.px[0] >> 16) & 0xFF), 248, 1);
    EXPECT_NEAR(static_cast<int>((img.px[0] >> 8) & 0xFF), 36, 1);
    EXPECT_EQ(img.px[0] & 0xFF, 0u);
}

TEST(CameraPipeline, SamePrimariesAreLeftBitExact) {
    Argb img;
    img.reset(2, 1);
    img.px = { 0xFF123456u, 0xFFFEDCBAu };
    const auto before = img.px;
    convert_primaries(img, Primaries::Bt709, Primaries::Bt709);
    EXPECT_EQ(img.px, before);
}

TEST(CameraPipeline, StaticRgbSourceToYuvGuestGoesThroughBt601Primaries) {
    // White and black are primaries independent; a saturated red changes (709 source -> 601 guest).
    Argb src;
    src.reset(2, 2);
    src.px = { 0xFFFFFFFFu, 0xFF000000u, 0xFFFF0000u, 0xFFFF0000u };
    Scratch scratch;
    RenderPlan plan;
    plan.width = plan.height = 2;
    plan.kind = GuestKind::Yuy2;
    plan.limited = true;
    GuestFrame f;
    ASSERT_TRUE(render_guest_frame(src, Primaries::Bt709, plan, scratch, f));
    EXPECT_NEAR(f.data[0], 235, 1); // white luma, limited range
    EXPECT_NEAR(f.data[2], 16, 1); // black luma
    // Red luma: BT.601 limited of (255,0,0) is 82; the primaries step raises R slightly (255 -> 255, G/B stay ~0).
    EXPECT_NEAR(f.data[f.pitch], 82, 3);
}

TEST(CameraPipeline, SameSpacePackedYuvRepeatsTheChromaRowAndKeepsValues) {
    GuestFrame f;
    ASSERT_TRUE(render(Nv12Scene(), YuvStd::Bt601Limited, GuestKind::Yuy2, true, 4, f));
    ASSERT_EQ(f.pitch, 8);
    // Rows 2 and 3 share chroma row 1: (U, V) = (90, 240) then (240, 110); luma 81 / 41.
    for (int row : { 2, 3 }) {
        const uint8_t *r = f.data.data() + row * f.pitch;
        EXPECT_EQ(r[0], 81);
        EXPECT_EQ(r[1], 90);
        EXPECT_EQ(r[3], 240);
        EXPECT_EQ(r[5], 240);
        EXPECT_EQ(r[7], 110);
        EXPECT_EQ(r[4], 41);
    }
}

TEST(CameraPipeline, DifferentRangeIsNotAPassthrough) {
    RenderPlan plan;
    plan.width = plan.height = 4;
    plan.kind = GuestKind::Yv12;
    plan.limited = true;
    EXPECT_TRUE(yuv_is_passthrough(YuvStd::Bt601Limited, plan, 4, 4));
    EXPECT_FALSE(yuv_is_passthrough(YuvStd::Bt601Full, plan, 4, 4));
    EXPECT_FALSE(yuv_is_passthrough(YuvStd::Bt709Limited, plan, 4, 4));
    EXPECT_FALSE(yuv_is_passthrough(YuvStd::Bt601Limited, plan, 8, 4));
    plan.zoom_x10 = 20;
    EXPECT_FALSE(yuv_is_passthrough(YuvStd::Bt601Limited, plan, 4, 4));
    plan.zoom_x10 = kZoomMin;
    plan.kind = GuestKind::Argb;
    EXPECT_FALSE(yuv_is_passthrough(YuvStd::Bt601Limited, plan, 4, 4));
}

TEST(CameraPipeline, ACameraThatWakesUpIsNotAnError) {
    constexpr uint64_t ms = 1000000, frame = 33 * ms, limit = 1000 * ms;
    // not started long ago: never an error, however long it takes
    for (const uint64_t waited : { uint64_t{ 0 }, 32 * ms, 33 * ms, 5000 * ms }) {
        EXPECT_EQ(without_new_frame(false, false, waited, frame, limit), NoFrame::WakingUp);
        EXPECT_EQ(without_new_frame(false, true, waited, frame, limit), waited < frame ? NoFrame::Wait : NoFrame::WakingUp);
    }
    // running
    EXPECT_EQ(without_new_frame(true, false, 0, frame, limit), NoFrame::AlreadyRead);
    EXPECT_EQ(without_new_frame(true, true, 999 * ms, frame, limit), NoFrame::Wait);
    EXPECT_EQ(without_new_frame(true, true, limit, frame, limit), NoFrame::Timeout);
}

// The camera delivers a picture every 33.3 ms, a read takes 10 ms: every picture reaches the game
TEST(CameraPipeline, NoPictureOfTheCameraIsMissed) {
    constexpr uint64_t frame = 33333, work = 10000;
    const auto last_picture = [&](const uint64_t between_reads, const int reads) {
        uint64_t now = 0, due = 0, picture = 0; // picture n is there at n * frame + 0..4 ms
        const auto there = [&](const uint64_t n) { return n * frame + n % 5 * 1000; };
        for (int i = 0; i < reads; i++) {
            now = std::max(now, due);
            now = std::max(now, there(picture + 1)); // waits for a new one
            while (there(picture + 1) <= now)
                picture++; // only the newest is kept
            due = next_frame_due(due, now, frame);
            now += work + between_reads;
        }
        return picture;
    };
    EXPECT_EQ(last_picture(0, 300), 300u);
    EXPECT_EQ(last_picture(15000, 300), 300u);
    // a slow game gets the newest one each time and never a pause on top
    EXPECT_EQ(next_frame_due(1000, 100000, frame), 100000u);
    EXPECT_EQ(next_frame_due(0, 5000, frame), 5000u + frame);
}
