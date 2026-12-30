// P15: region clip, point size register, point sprite UV flips, wide line brush.
#include <renderer/vulkan/raster_model.h>

#include <gtest/gtest.h>

#include <set>
#include <utility>

using namespace renderer::vulkan::raster;

// the answers of the console, lab program rclip: a target of 512x256
TEST(RegionClip, EveryModeButNoneLeavesTheTilesOfTheArea) {
    struct Case { int32_t x0, y0, x1, y1; Rect kept; };
    for (const Case &t : { Case{ 0, 0, 511, 255, { 0, 0, 512, 256 } }, { 64, 64, 191, 127, { 64, 64, 128, 64 } }, { 70, 70, 185, 120, { 64, 64, 128, 64 } },
             { 0, 0, 31, 31, { 0, 0, 32, 32 } }, { 0, 0, 0, 0, { 0, 0, 32, 32 } }, { 64, 64, 511, 255, { 64, 64, 448, 192 } }, { 100, 100, 50, 50, {} }, { 64, 0, 64, 255, { 64, 0, 32, 256 } } }) {
        for (const auto mode : { SCE_GXM_REGION_CLIP_ALL, SCE_GXM_REGION_CLIP_OUTSIDE, SCE_GXM_REGION_CLIP_INSIDE })
            EXPECT_EQ(region_clip(mode, t.x0, t.y0, t.x1, t.y1, 512, 256), t.kept) << std::hex << mode << std::dec << " " << t.x0 << "," << t.y0 << "," << t.x1 << "," << t.y1;
        EXPECT_EQ(region_clip(SCE_GXM_REGION_CLIP_NONE, t.x0, t.y0, t.x1, t.y1, 512, 256), (Rect{ 0, 0, 512, 256 }));
    }
}

// AeternoBlade asks for the area up to ~0: the last tile was one too many, nothing was left and the game stood black.
// The answers of the console, lab program rclip3: a target of 512x256
TEST(RegionClip, BordersFarOutsideAsTheConsoleTakesThem) {
    const auto kept = [](const uint32_t x0, const uint32_t y0, const uint32_t x1, const uint32_t y1, const uint32_t samples = 1) {
        const Rect r = region_clip(SCE_GXM_REGION_CLIP_OUTSIDE, clip_first(x0, samples), clip_first(y0, samples), clip_last(x1, samples), clip_last_line(y1, samples), 512 * samples, 256 * samples);
        const int32_t right = std::min<int32_t>(r.x + r.w, 512 * samples), low = std::min<int32_t>(r.y + r.h, 256 * samples); // what lies on the target
        return right <= r.x || low <= r.y ? Rect{} : Rect{ r.x, r.y, static_cast<uint32_t>(right - r.x), static_cast<uint32_t>(low - r.y) };
    };
    const Rect all{ 0, 0, 512, 256 };
    EXPECT_EQ(kept(0, 0, ~0u, ~0u), all);
    EXPECT_EQ(kept(64, 64, ~0u, ~0u), (Rect{ 64, 64, 448, 192 }));
    for (const uint32_t whole : { 0x7FFFFFFFu, 4095u, 4096u, 8191u, 16383u, 4096u + 64u })
        EXPECT_EQ(kept(0, 0, whole, whole), all) << whole;
    for (const uint32_t again : { 0x80000000u, 8192u, 16384u, 65536u }) // tile 256 is tile 0 again, but not downwards
        EXPECT_EQ(kept(0, 0, again, again), (Rect{ 0, 0, 32, 256 })) << again;
    EXPECT_EQ(kept(0, 0, 16384 + 64, 16384 + 64), (Rect{ 0, 0, 96, 256 }));
    EXPECT_EQ(kept(16384 + 64, 0, 511, 255), (Rect{ 64, 0, 448, 256 }));
    EXPECT_EQ(kept(0, 0, 0x7FFFFFFF, 100), (Rect{ 0, 0, 512, 128 }));
    EXPECT_EQ(kept(~31u, ~31u, ~0u, ~0u), Rect{});
    EXPECT_EQ(kept(4096, 0, ~0u, ~0u), Rect{});
    EXPECT_EQ(kept(0, 0, 32, 32), (Rect{ 0, 0, 64, 64 })); // the border itself is inside
    EXPECT_EQ(kept(0, 0, 64, 32), (Rect{ 0, 0, 96, 64 }));
    // antialiased target kept with all its samples: two pixels of the surface for one of the target
    EXPECT_EQ(kept(70, 70, 185, 120, 2), (Rect{ 128, 128, 256, 128 }));
    EXPECT_EQ(kept(0, 0, ~0u, ~0u, 2), (Rect{ 0, 0, 1024, 512 }));
}

// Ridge Racer: the whole screen under INSIDE was taken for "nothing is left", the game stood black from its title on
TEST(RegionClip, TheWholeScreenUnderInsideIsTheWholeScreen) {
    const Rect kept = region_clip(SCE_GXM_REGION_CLIP_INSIDE, 0, 0, 959, 543, 960, 544);
    EXPECT_EQ(kept.x, 0);
    EXPECT_EQ(kept.y, 0);
    EXPECT_GE(kept.w, 960u);
    EXPECT_GE(kept.h, 544u);
}

// the answers of the console, lab programs lines and lines2
TEST(PolygonMode, NamesTheObjectAndThePrimitiveMustHaveItsCorners) {
    using enum Object;
    const SceGxmPolygonMode modes[] = { SCE_GXM_POLYGON_MODE_TRIANGLE_FILL, SCE_GXM_POLYGON_MODE_LINE, SCE_GXM_POLYGON_MODE_POINT_10UV, SCE_GXM_POLYGON_MODE_POINT, SCE_GXM_POLYGON_MODE_POINT_01UV,
        SCE_GXM_POLYGON_MODE_TRIANGLE_LINE, SCE_GXM_POLYGON_MODE_TRIANGLE_POINT };
    const Object triangle[] = { Triangle, Line, Point, Point, Point, Outline, Corners }, point[] = { Nothing, Nothing, Point, Point, Point, Nothing, Nothing };
    for (int m = 0; m < 7; m++) {
        for (const auto p : { SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_PRIMITIVE_TRIANGLE_FAN, SCE_GXM_PRIMITIVE_TRIANGLE_EDGES })
            EXPECT_EQ(object_of(p, modes[m], true), triangle[m]) << m;
        EXPECT_EQ(object_of(SCE_GXM_PRIMITIVE_POINTS, modes[m], true), point[m]) << m;
        EXPECT_EQ(object_of(SCE_GXM_PRIMITIVE_POINTS, modes[m], false), Nothing) << m; // no size written: no point
    }
    EXPECT_EQ(object_of(SCE_GXM_PRIMITIVE_LINES, SCE_GXM_POLYGON_MODE_LINE, false), Line);
    EXPECT_EQ(object_of(SCE_GXM_PRIMITIVE_LINES, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL, false), Nothing);
    EXPECT_EQ(object_of(SCE_GXM_PRIMITIVE_LINES, SCE_GXM_POLYGON_MODE_TRIANGLE_LINE, false), Nothing);
}

TEST(PointSize, RegisterIsThePointWidthClampedToTheDevice) {
    EXPECT_FLOAT_EQ(point_size(4, 1.0f, true, 64.0f), 4.0f);
    EXPECT_FLOAT_EQ(point_size(4, 2.0f, true, 64.0f), 8.0f); // scaled with the resolution
    EXPECT_FLOAT_EQ(point_size(0, 1.0f, true, 64.0f), 1.0f); // never smaller than one pixel
    EXPECT_FLOAT_EQ(point_size(200, 1.0f, true, 64.0f), 64.0f);
    EXPECT_FLOAT_EQ(point_size(8, 1.0f, false, 64.0f), 1.0f); // no largePoints: only 1.0 is guaranteed
}

// the answers of the console, lab program sprite
TEST(PointSprite, UvModes) {
    EXPECT_EQ(point_uv(SCE_GXM_POLYGON_MODE_POINT), (PointUv{ false, false }));
    EXPECT_EQ(point_uv(SCE_GXM_POLYGON_MODE_POINT_10UV), (PointUv{ true, true }));
    EXPECT_EQ(point_uv(SCE_GXM_POLYGON_MODE_POINT_01UV), (PointUv{ true, false }));
}

TEST(WideLineBrush, OneDrawForThinLines) {
    EXPECT_EQ(line_brush(1.0f).size(), 1u);
    EXPECT_EQ(line_brush(0.0f).size(), 1u);
    EXPECT_EQ(line_brush(1.0f)[0], (Offset{ 0.0f, 0.0f }));
}

TEST(WideLineBrush, OffsetsAreCentredAndDistinct) {
    for (const float width : { 2.0f, 3.0f, 4.0f, 5.0f, 8.0f }) {
        const auto brush = line_brush(width);
        std::set<std::pair<float, float>> unique;
        float sum_x = 0, sum_y = 0;
        for (const Offset &o : brush) {
            unique.insert({ o.x, o.y });
            sum_x += o.x;
            sum_y += o.y;
        }
        EXPECT_EQ(unique.size(), brush.size()) << width;
        EXPECT_NEAR(sum_x, 0.0f, 1e-4f) << width;
        EXPECT_NEAR(sum_y, 0.0f, 1e-4f) << width;
        const int steps = static_cast<int>(width + 0.5f);
        // a horizontal line shifted across covers `steps` rows, a vertical one `steps` columns
        int rows = 0, cols = 0;
        for (const Offset &o : brush) {
            if (o.x == 0.0f) rows++;
            if (o.y == 0.0f) cols++;
        }
        EXPECT_EQ(rows, steps) << width;
        EXPECT_EQ(cols, steps) << width;
    }
}

TEST(WideLineBrush, WidthIsClamped) {
    EXPECT_EQ(line_brush(100.0f).size(), line_brush(max_brush_width).size());
}
