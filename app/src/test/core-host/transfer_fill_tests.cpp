#include <gtest/gtest.h>

#include <renderer/transfer_fill.h>

#include <cstring>
#include <vector>

using namespace renderer;

TEST(TransferFill, PixelBytesRoundUp) {
    EXPECT_EQ(transfer_fill_pixel_bytes(8), 1u);
    EXPECT_EQ(transfer_fill_pixel_bytes(16), 2u);
    EXPECT_EQ(transfer_fill_pixel_bytes(24), 3u);
    EXPECT_EQ(transfer_fill_pixel_bytes(32), 4u);
    EXPECT_EQ(transfer_fill_pixel_bytes(64), 8u);
    EXPECT_EQ(transfer_fill_pixel_bytes(128), 16u);
    EXPECT_EQ(transfer_fill_pixel_bytes(4), 1u);
}

TEST(TransferFill, PatternForEveryFormatWidth) {
    const uint32_t color = 0xA1B2C3D4u; // little endian bytes: D4 C3 B2 A1
    for (const uint32_t bits : { 8u, 16u, 24u, 32u, 64u, 128u }) {
        const uint32_t bytes = transfer_fill_pixel_bytes(bits);
        uint8_t pixel[transfer_fill_max_pixel_bytes];
        std::memset(pixel, 0xEE, sizeof(pixel));
        ASSERT_EQ(build_transfer_fill_pixel(color, bytes, pixel), bytes) << bits;
        for (uint32_t i = 0; i < bytes; ++i) {
            const uint8_t expected = static_cast<uint8_t>(color >> (8 * (i % 4)));
            EXPECT_EQ(pixel[i], expected) << "bits " << bits << " byte " << i;
        }
        // nothing beyond the pixel is touched
        for (uint32_t i = bytes; i < transfer_fill_max_pixel_bytes; ++i)
            EXPECT_EQ(pixel[i], 0xEE) << "bits " << bits << " byte " << i;
    }
}

TEST(TransferFill, UnsupportedWidthWritesNothing) {
    uint8_t pixel[transfer_fill_max_pixel_bytes];
    std::memset(pixel, 0x11, sizeof(pixel));
    EXPECT_EQ(build_transfer_fill_pixel(0xFFFFFFFFu, 0, pixel), 0u);
    EXPECT_EQ(build_transfer_fill_pixel(0xFFFFFFFFu, 17, pixel), 0u);
    for (uint8_t b : pixel)
        EXPECT_EQ(b, 0x11);
}

TEST(TransferFill, RowFillMatchesPixelPattern) {
    uint8_t pixel[transfer_fill_max_pixel_bytes];
    ASSERT_EQ(build_transfer_fill_pixel(0x01020304u, 16, pixel), 16u);
    std::vector<uint8_t> row(5 * 16, 0);
    fill_transfer_row(row.data(), 5, pixel, 16);
    for (uint32_t x = 0; x < 5; ++x)
        EXPECT_EQ(0, std::memcmp(&row[x * 16], pixel, 16));
}

TEST(TransferFill, SpanForPositiveStride) {
    uint64_t first = 0, end = 0;
    ASSERT_TRUE(transfer_fill_span(0x1000, 2, 1, 4, 3, 64, 4, first, end));
    EXPECT_EQ(first, 0x1000u + 64 + 8);
    EXPECT_EQ(end, 0x1000u + 3 * 64 + 6 * 4);
}

TEST(TransferFill, SpanForNegativeStride) {
    uint64_t first = 0, end = 0;
    ASSERT_TRUE(transfer_fill_span(0x10000, 0, 2, 4, 3, -64, 4, first, end));
    // rows are at base-128, base-192, base-256
    EXPECT_EQ(first, 0x10000u - 256);
    EXPECT_EQ(end, 0x10000u - 128 + 16);
}

TEST(TransferFill, SpanRejectsOverflowAndEmpty) {
    uint64_t first = 0, end = 0;
    EXPECT_FALSE(transfer_fill_span(0x1000, 0, 0, 0, 4, 64, 4, first, end));
    EXPECT_FALSE(transfer_fill_span(0x1000, 0, 0, 4, 0, 64, 4, first, end));
    // below address 0
    EXPECT_FALSE(transfer_fill_span(0x100, 0, 4, 4, 2, -128, 4, first, end));
    // past the 32 bit guest address space
    EXPECT_FALSE(transfer_fill_span(0xFFFFF000u, 0, 0, 0x1000, 2, 0x1000, 16, first, end));
    EXPECT_FALSE(transfer_fill_span(0xFFFFFF00u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x7FFFFFFF, 16, first, end));
}

// Assassin's Creed III Liberation clears a surface of two 32 bit floats with a fill every frame. It was not known here, so the render thread
// waited for the whole frame before it, 69 ms on an Adreno 610.
TEST(TransferFill, ClearValueHoldsTheBytesOfThePixel) {
    const auto of = [](const FillChannel channel, const uint32_t count, const std::vector<uint8_t> &pixel) { return fill_clear_value(channel, count, pixel.data()); };
    const std::vector<uint8_t> nothing(16, 0);
    for (const FillChannel channel : { FillChannel::unorm8, FillChannel::half, FillChannel::full })
        EXPECT_EQ(of(channel, 2, nothing), (std::array<float, 4>{ 0, 0, 0, 0 }));
    EXPECT_EQ(of(FillChannel::unorm8, 4, { 0xFF, 0, 0xFF, 0 }), (std::array<float, 4>{ 1, 0, 1, 0 }));
    EXPECT_EQ(of(FillChannel::half, 2, { 0x00, 0x3C, 0x00, 0xC0 }), (std::array<float, 4>{ 1, -2, 0, 0 }));
    EXPECT_EQ(of(FillChannel::full, 2, { 0, 0, 0x80, 0x3F, 0, 0, 0, 0xC0 }), (std::array<float, 4>{ 1, -2, 0, 0 }));
    // the smallest and the largest normal half, and a third
    EXPECT_EQ(of(FillChannel::half, 4, { 0x00, 0x04, 0xFF, 0x7B, 0x55, 0x35, 0x00, 0x80 }), (std::array<float, 4>{ 0x1p-14f, 65504.0f, 0.333251953125f, -0.0f }));
    // every bit of a normal float comes back
    const auto exact = of(FillChannel::full, 1, { 0xD4, 0xC3, 0xB2, 0x21 });
    ASSERT_TRUE(exact);
    uint32_t bits;
    std::memcpy(&bits, exact->data(), sizeof(bits));
    EXPECT_EQ(bits, 0x21B2C3D4u);
}

TEST(TransferFill, NoClearWhereTheBitsNeedNotSurvive) {
    const auto full = [](const uint32_t bits) { uint8_t pixel[4]; std::memcpy(pixel, &bits, 4); return fill_clear_value(FillChannel::full, 1, pixel).has_value(); };
    const auto half = [](const uint16_t bits) { uint8_t pixel[2]; std::memcpy(pixel, &bits, 2); return fill_clear_value(FillChannel::half, 1, pixel).has_value(); };
    EXPECT_FALSE(full(0x7FC00001u) || full(0xFF800000u) || full(1u) || full(0x807FFFFFu));
    EXPECT_TRUE(full(0x80000000u) && full(0x00800000u) && full(0x7F7FFFFFu));
    EXPECT_FALSE(half(0x7E01) || half(0xFC00) || half(1));
    EXPECT_TRUE(half(0x8000) && half(0x0400) && half(0x7BFF));
}
