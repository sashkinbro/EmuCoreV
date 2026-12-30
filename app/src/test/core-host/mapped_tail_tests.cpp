// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.

// A Mali also shades vertices no index names and takes a bone number out of whatever stands there. The matrix it then reads has to lie in the
// buffer, wherever in a guest range the palette is: Dead or Alive 5 lost the GPU in its main menu.
#include <renderer/vulkan/mapped_tail.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace renderer::vulkan;

namespace {

// Is what a bone of the palette reads inside the buffer of the range?
bool bone_is_readable(const uint64_t buffer_bytes, const uint32_t range_begin, const uint64_t palette, const uint32_t bone, const uint32_t step) {
    return range_begin + palette + uint64_t{ bone } * step + step <= buffer_bytes;
}

std::string source(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), {} };
}

size_t count(const std::string &text, const std::string &what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size()))
        n++;
    return n;
}

TEST(MappedTail, AnyByteAsABoneNumberStaysInTheBuffer) {
    constexpr uint32_t size = 0x100000;
    for (const uint32_t begin : { 0u, 1u, 4095u, 4096u, 12288u }) { // where the range begins in its buffer
        for (const uint32_t step : { 16u, 24u, 32u, 48u, 64u }) { // the steps the programs of the games take
            for (uint32_t bone = 0; bone < 256; bone++)
                EXPECT_TRUE(bone_is_readable(mapped_buffer_bytes(size, begin), begin, size - 4, bone, step)) << begin << " " << step << " " << bone;
        }
    }
}

TEST(MappedTail, TheMenuOfDeadOrAlive5) {
    // four bones of 48 bytes, 240 bytes before the end of their range, and a byte of a position as the number
    constexpr uint32_t size = 0x100000, palette = size - 240;
    EXPECT_TRUE(bone_is_readable(mapped_buffer_bytes(size), 0, palette, 255, 48));
    EXPECT_FALSE(bone_is_readable(size + 4096, 0, palette, 255, 48)); // what there was before
}

TEST(MappedTail, TheSizeDoesNotWrap) {
    EXPECT_EQ(mapped_buffer_bytes(0xFFFFFFFFu, 4096), 0xFFFFFFFFull + 4096 + mapped_tail_bytes);
}

TEST(MappedTail, EveryWayToMapHasIt) {
    const std::string text = source(std::filesystem::path(ECV_MODULES_DIR).parent_path() / "renderer" / "src" / "vulkan" / "renderer.cpp");
    const size_t begin = text.find("bool VKState::map_memory_page_table_fallback("), end = text.find("void VKState::release_cached_native_buffer(");
    ASSERT_NE(begin, std::string::npos);
    ASSERT_NE(end, std::string::npos);
    const std::string body = text.substr(begin, end - begin);
    // two page tables, the double buffer and the native buffer (the imported memory of the host is the memory of the game itself)
    EXPECT_EQ(count(body, "vkutil::Buffer buffer(mapped_buffer_bytes(size"), 3u);
    EXPECT_EQ(count(body, "vkutil::Buffer buffer("), 3u);
    EXPECT_EQ(count(body, "native_buffer::import(*this, mapped_buffer_bytes(size, page_offset)"), 1u);
    EXPECT_EQ(count(body, "native_buffer::import("), 1u);
}

TEST(MappedTail, TheSavesAskTheSameQuestion) { // they once counted with 4 KiB of their own, and no save loaded after the room had grown
    const std::string text = source(std::filesystem::path(ECV_MODULES_DIR).parent_path().parent_path().parent_path() / "src" / "savestate" / "gpu_state_io.cpp");
    ASSERT_FALSE(text.empty());
    EXPECT_EQ(count(text, "buffer->size !="), 0u);
    EXPECT_EQ(count(text, "buffer->size =="), 0u);
    EXPECT_EQ(count(text, "std::get_if<vkutil::Buffer>(&"), count(text, "mirrors_mapping(buffer, ") + 1); // the one that zero-copies has been asked before
    EXPECT_EQ(count(text, "mirror_of_memory(gpu, "), 2u);
}

} // namespace
