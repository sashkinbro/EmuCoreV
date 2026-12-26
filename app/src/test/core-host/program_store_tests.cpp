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

// Host tests for the programs kept beside the prewarm list (renderer/program_store.h).

#include <renderer/program_store.h>

#include <atomic>
#include <thread>
#include <gtest/gtest.h>

using namespace renderer;

namespace {
std::shared_ptr<const StoredProgram> program(uint64_t id, std::vector<uint8_t> code, std::vector<uint8_t> state, StoredProgram::Kind kind = StoredProgram::Kind::Vertex) {
    return std::make_shared<const StoredProgram>(StoredProgram{
        .kind = kind, .output_format = 5, .id = id, .state_hash = id * 3, .vertex_code = id * 7, .state = std::move(state), .code = std::make_shared<const std::vector<uint8_t>>(std::move(code)) });
}
} // namespace

TEST(ProgramStore, ComesBackAsWritten) {
    const std::vector<std::shared_ptr<const StoredProgram>> in{
        program(1, { 1, 2, 3 }, { 9, 9 }), program(2, { 1, 2, 3 }, {}, StoredProgram::Kind::Fragment), program(3, { 4 }, { 7 }, StoredProgram::Kind::MaskUpdate)
    };
    std::vector<std::shared_ptr<const StoredProgram>> out;
    ASSERT_TRUE(decode_program_store(encode_program_store(in), out));
    ASSERT_EQ(out.size(), 3u);
    for (size_t i = 0; i < 3; i++) {
        EXPECT_EQ(out[i]->kind, in[i]->kind);
        EXPECT_EQ(out[i]->id, in[i]->id);
        EXPECT_EQ(out[i]->state_hash, in[i]->state_hash);
        EXPECT_EQ(out[i]->vertex_code, in[i]->vertex_code);
        EXPECT_EQ(out[i]->output_format, 5u);
        EXPECT_EQ(out[i]->state, in[i]->state);
        EXPECT_EQ(*out[i]->code, *in[i]->code);
    }
    EXPECT_EQ(out[0]->code, out[1]->code) << "the same shader is kept once";
}

TEST(ProgramStore, ADamagedFileIsRefusedWhole) {
    const std::vector<uint8_t> good = encode_program_store({ program(1, { 1, 2, 3 }, { 9, 9 }), program(2, { 5, 6 }, {}) });
    std::vector<std::shared_ptr<const StoredProgram>> out;
    ASSERT_TRUE(decode_program_store(good, out));
    for (size_t i = 0; i < good.size(); i++) {
        std::vector<uint8_t> bad = good;
        bad[i] ^= 0x40;
        EXPECT_FALSE(decode_program_store(bad, out)) << "byte " << i;
        EXPECT_TRUE(out.empty());
    }
    for (size_t size = 0; size < good.size(); size++)
        EXPECT_FALSE(decode_program_store(std::vector<uint8_t>(good.begin(), good.begin() + size), out)) << size;
    // sizes that lie, under a payload hash that fits
    std::vector<uint8_t> lies = good;
    const uint32_t huge = 0xFFFFFFF0u;
    std::memcpy(lies.data() + sizeof(detail::ProgramStoreHeader), &huge, sizeof(huge));
    const uint64_t hash = XXH3_64bits(lies.data() + sizeof(detail::ProgramStoreHeader), lies.size() - sizeof(detail::ProgramStoreHeader));
    std::memcpy(lies.data() + offsetof(detail::ProgramStoreHeader, payload_hash), &hash, sizeof(hash));
    EXPECT_FALSE(decode_program_store(lies, out));
}

TEST(ProgramStore, TheShelfWritesOnlyWhatPipelinesUseAndOnlyWhenItIsNew) {
    ProgramShelf shelf;
    shelf.load({ program(1, { 1 }, {}) });
    shelf.add(program(2, { 2 }, {}));
    shelf.add(program(3, { 3 }, {}));
    EXPECT_TRUE(shelf.contains(3));
    ASSERT_EQ(shelf.from_file().size(), 1u);
    EXPECT_EQ(shelf.from_file()[0]->id, 1u);
    EXPECT_TRUE(shelf.file_for({ 1 }).empty()) << "in the file already";
    EXPECT_TRUE(shelf.file_for({ 1, 99 }).empty()) << "a program nobody has";
    std::vector<std::shared_ptr<const StoredProgram>> out;
    ASSERT_TRUE(decode_program_store(shelf.file_for({ 2, 1, 2 }), out));
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[0]->id, 2u);
    EXPECT_EQ(out[1]->id, 1u);
    EXPECT_TRUE(shelf.file_for({ 1, 2 }).empty());
}

TEST(ProgramStore, ANewGameGetsAShelfOfItsOwnWhileTheOldOneIsStillUsed) {
    CurrentShelf current;
    const std::shared_ptr<ProgramShelf> queued_write = current.get();
    std::atomic<bool> stop{ false };
    std::thread game([&] {
        for (uint64_t id = 1; !stop; id++)
            current.get()->add(program(id, { 1 }, {}));
    });
    for (int i = 0; i < 2000; i++)
        current.replace(std::make_shared<ProgramShelf>());
    stop = true;
    game.join();
    queued_write->add(program(1u << 30, { 2 }, {}));
    EXPECT_NE(current.get(), queued_write);
    EXPECT_FALSE(current.get()->contains(1u << 30));
    EXPECT_FALSE(queued_write->file_for({ 1u << 30 }).empty());
}

// A start without the preparation still reads the file: programs of levels nobody visits this time must stay in it.
TEST(ProgramStore, ProgramsOfLevelsNotVisitedStayInTheFile) {
    std::vector<std::shared_ptr<const StoredProgram>> file;
    ASSERT_TRUE(decode_program_store(encode_program_store({ program(1, { 1 }, {}), program(2, { 2 }, {}) }), file));
    ProgramShelf shelf;
    shelf.load(file);
    shelf.add(program(3, { 3 }, {})); // the only one of this session
    ASSERT_TRUE(decode_program_store(shelf.file_for({ 1, 2, 3 }), file));
    EXPECT_EQ(file.size(), 3u);
}
