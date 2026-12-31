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

#include <gtest/gtest.h>
#include <renderer/shader_variant.h>
#include <renderer/vulkan/vertex_stream.h>
#include <shader/uniform_block.h>
#include <shader/vertex_pull.h>

#include <cstdint>
#include <cstring>
#include <vector>

// With memory mapping the vertex shader reads the attributes Vulkan cannot fetch from guest memory (vertex pulling). The renderer and the
// shader translator decide which ones with one predicate.
namespace {
SceGxmVertexAttribute make_attribute(uint16_t stream, uint16_t offset, SceGxmAttributeFormat format, uint8_t components) {
    SceGxmVertexAttribute attribute{};
    attribute.streamIndex = stream;
    attribute.offset = offset;
    attribute.format = format;
    attribute.componentCount = components;
    return attribute;
}
} // namespace

TEST(GxmVertexPull, GodOfWarStrideNineteenPullsTheOddF16AttributesOnly) {
    // stream 1 of the GoW title background: F16x4 @3, F16x2 @11, U8x4 @15, stride 19
    const SceGxmVertexStream stream{ 19, 0 };
    EXPECT_TRUE(shader::vertex_attribute_is_pulled(make_attribute(1, 3, SCE_GXM_ATTRIBUTE_FORMAT_F16, 4), stream));
    EXPECT_TRUE(shader::vertex_attribute_is_pulled(make_attribute(1, 11, SCE_GXM_ATTRIBUTE_FORMAT_F16, 2), stream));
    EXPECT_FALSE(shader::vertex_attribute_is_pulled(make_attribute(1, 15, SCE_GXM_ATTRIBUTE_FORMAT_U8, 4), stream));
}

TEST(GxmVertexPull, AlignmentIsStrideAndOffsetAgainstTheComponentSize) {
    const auto pulled = [](uint16_t stride, uint16_t offset, SceGxmAttributeFormat format) {
        return shader::vertex_attribute_is_pulled(make_attribute(0, offset, format, 1), SceGxmVertexStream{ stride, 0 });
    };
    // the component size is 1 (U8/S8/U8N/S8N), 2 (U16/S16/U16N/S16N/F16) or 4 (F32/untyped)
    EXPECT_FALSE(pulled(31, 27, SCE_GXM_ATTRIBUTE_FORMAT_S8N));
    EXPECT_TRUE(pulled(7, 0, SCE_GXM_ATTRIBUTE_FORMAT_U16));
    EXPECT_TRUE(pulled(8, 1, SCE_GXM_ATTRIBUTE_FORMAT_S16N));
    EXPECT_FALSE(pulled(8, 2, SCE_GXM_ATTRIBUTE_FORMAT_F16));
    EXPECT_TRUE(pulled(10, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32));
    EXPECT_TRUE(pulled(12, 2, SCE_GXM_ATTRIBUTE_FORMAT_UNTYPED));
    EXPECT_FALSE(pulled(12, 4, SCE_GXM_ATTRIBUTE_FORMAT_F32));
    // an instanced stream with stride 0 only depends on the offset
    EXPECT_FALSE(pulled(0, 4, SCE_GXM_ATTRIBUTE_FORMAT_F32));
    EXPECT_TRUE(pulled(0, 2, SCE_GXM_ATTRIBUTE_FORMAT_F32));
}

TEST(GxmVertexPull, AStreamThatTheProgramDoesNotHaveIsNotPulled) {
    const std::vector<SceGxmVertexStream> streams = { SceGxmVertexStream{ 19, 0 } };
    EXPECT_TRUE(shader::vertex_attribute_is_pulled(make_attribute(0, 3, SCE_GXM_ATTRIBUTE_FORMAT_F16, 4), streams));
    EXPECT_FALSE(shader::vertex_attribute_is_pulled(make_attribute(1, 3, SCE_GXM_ATTRIBUTE_FORMAT_F16, 4), streams));
}

TEST(GxmVertexPull, StreamInfoFollowsTheBufferAddressesAtASixteenByteBoundary) {
    using Block = shader::RenderVertUniformBlockExtended;
    // base block (44 bytes) padded to 48, then the 8 byte addresses, then the uvec4 array
    EXPECT_EQ(Block::get_buffer_addresses_offset(0), 48u);
    EXPECT_EQ(Block::get_stream_info_offset(0), 48u);
    EXPECT_EQ(Block::get_stream_info_offset(1), 64u);
    EXPECT_EQ(Block::get_stream_info_offset(2), 64u);
    EXPECT_EQ(Block::get_size(2, 0), 64u);
    EXPECT_EQ(Block::get_size(2, 3), 64u + 3u * 16u);
    EXPECT_GE(Block::get_max_size(), Block::get_size(SCE_GXM_REAL_MAX_UNIFORM_BUFFER, SCE_GXM_MAX_VERTEX_STREAMS));
}

TEST(GxmVertexPull, StreamInfoIsWrittenAfterTheAddressesAndOnlyChangesOnANewValue) {
    shader::RenderVertUniformBlockExtended block;
    block.set_buffer_count(1);
    block.set_buffer_address(0, 0x1122334455667788ull);
    block.changed = false;

    block.set_stream_info(2, 0xAABBCCDD11223344ull, 640);
    EXPECT_TRUE(block.changed);
    EXPECT_EQ(block.stream_info_count, 3u);
    EXPECT_EQ(block.get_size(), 64u + 3u * 16u);

    std::vector<uint8_t> bytes(block.get_size());
    block.copy_to(bytes.data());
    EXPECT_FALSE(block.changed);
    uint64_t address = 0;
    std::memcpy(&address, bytes.data() + 48, sizeof(address));
    EXPECT_EQ(address, 0x1122334455667788ull);
    uint32_t info[4] = {};
    std::memcpy(info, bytes.data() + 64 + 2 * 16, sizeof(info));
    EXPECT_EQ(info[0], 0x11223344u);
    EXPECT_EQ(info[1], 0xAABBCCDDu);
    EXPECT_EQ(info[2], 640u);

    block.set_stream_info(2, 0xAABBCCDD11223344ull, 640);
    EXPECT_FALSE(block.changed);
    block.set_stream_info(2, 0xAABBCCDD11223344ull, 641);
    EXPECT_TRUE(block.changed);
}

TEST(GxmVertexPull, ShaderKeyCoversThePulledAttributesAndOnlyThem) {
    const std::vector<SceGxmVertexAttribute> attributes = {
        make_attribute(0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3),
        make_attribute(0, 8, SCE_GXM_ATTRIBUTE_FORMAT_F16, 2),
    };
    const std::vector<SceGxmVertexStream> aligned = { SceGxmVertexStream{ 12, 0 } };
    const std::vector<SceGxmVertexStream> misaligned = { SceGxmVertexStream{ 19, 0 } };
    const std::vector<SceGxmVertexStream> misaligned_instanced = { SceGxmVertexStream{ 19, SCE_GXM_INDEX_SOURCE_EACH_INSTANCE_16BIT } };

    shader::Hints hints{};
    hints.attributes = &attributes;
    const auto key = [&](const std::vector<SceGxmVertexStream> *streams) {
        hints.vertex_streams = streams;
        return renderer::vulkan_shader_variant_key_bytes(true, hints, 0, false);
    };

    // a stream without misaligned attributes keeps the key of a shader that pulls nothing
    EXPECT_EQ(key(nullptr), key(&aligned));
    // the stride and the index source are part of what the shader does
    EXPECT_NE(key(nullptr), key(&misaligned));
    EXPECT_NE(key(&misaligned), key(&misaligned_instanced));
    // the fragment shader never depends on it
    hints.vertex_streams = &misaligned;
    const auto fragment = renderer::vulkan_shader_variant_key_bytes(false, hints, 0, false);
    hints.vertex_streams = nullptr;
    EXPECT_EQ(fragment, renderer::vulkan_shader_variant_key_bytes(false, hints, 0, false));
}

// Ratchet & Clank: Full Frontal Assault: the letters "PRESS START" were torn on Mali. Their vertices (20 bytes, floats in them) have the right
// stride and offsets, but the stream begins at 0x8E4B734A.
TEST(GxmVertexStream, AStreamThatBeginsAtAnOddPlaceIsFetchedFromAnAlignedCopy) {
    using renderer::vulkan::VertexFetchAttribute;
    using renderer::vulkan::vertex_stream_alignment;
    using renderer::vulkan::vertex_stream_needs_aligned_copy;
    const std::vector<VertexFetchAttribute> letters{ { 0, 4, 1 }, { 4, 8, 4 }, { 12, 8, 4 } }, halves{ { 0, 6, 2 }, { 8, 4, 1 } }, bytes{ { 0, 4, 1 } };

    EXPECT_EQ(vertex_stream_alignment(letters), 4u);
    EXPECT_EQ(vertex_stream_alignment(halves), 2u);
    EXPECT_EQ(vertex_stream_alignment(bytes), 1u);
    EXPECT_EQ(vertex_stream_alignment({}), 1u); // nothing is fetched

    EXPECT_TRUE(vertex_stream_needs_aligned_copy(0x8E4B734A, 400, 4));
    EXPECT_FALSE(vertex_stream_needs_aligned_copy(0x8E4AB7D4, 400, 4));
    // 16 bit components may begin at any even place, bytes anywhere: they stay where they are
    EXPECT_FALSE(vertex_stream_needs_aligned_copy(0x8E4B734A, 400, 2));
    EXPECT_TRUE(vertex_stream_needs_aligned_copy(0x8E4B734B, 400, 2));
    EXPECT_FALSE(vertex_stream_needs_aligned_copy(0x8E4B734B, 400, 1));
    EXPECT_FALSE(vertex_stream_needs_aligned_copy(0x8E4B734A, renderer::vulkan::LARGEST_REALIGNED_STREAM + 1, 4));
}
