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

#include <xxhash.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace renderer {

// The programs of the pipelines in the prewarm list, kept beside it: with them the pipelines are made before the game starts, on the
// device of the user and by its driver, instead of when the game has loaded its shaders. Nothing in the file depends on the driver
// or on the translator: after an update of either the same programs are built again.
struct StoredProgram {
    enum class Kind : uint8_t {
        Vertex,
        Fragment,
        MaskUpdate,
    };
    Kind kind = Kind::Vertex;
    uint32_t output_format = 0; // fragment: named by the game at creation
    uint64_t id = 0; // identity in the prewarm list
    uint64_t state_hash = 0; // vertex: hash of the attribute layout, fragment: hash of the blending
    uint64_t vertex_code = 0; // fragment: the vertex program the game named, 0 for none
    std::vector<uint8_t> state; // renderer-defined: attributes and streams, or the blending
    std::shared_ptr<const std::vector<uint8_t>> code; // the GXP
};

inline constexpr uint32_t program_store_magic = 0x53504345; // "ECPS"
inline constexpr uint32_t program_store_version = 1;
inline constexpr size_t program_store_max_programs = 8192;
inline constexpr size_t program_store_max_bytes = 64u << 20;

namespace detail {
struct ProgramStoreHeader {
    uint32_t magic = program_store_magic;
    uint32_t version = program_store_version;
    uint32_t codes = 0;
    uint32_t programs = 0;
    uint64_t payload_hash = 0; // XXH3_64 of what follows
};
static_assert(sizeof(ProgramStoreHeader) == 24, "header must have no padding");

struct ProgramStoreEntry {
    uint64_t id = 0;
    uint64_t state_hash = 0;
    uint64_t vertex_code = 0;
    uint32_t output_format = 0;
    uint32_t code = 0; // index
    uint32_t state_size = 0;
    uint32_t kind = 0;
};
static_assert(sizeof(ProgramStoreEntry) == 40, "entry must have no padding");
} // namespace detail

inline std::vector<uint8_t> encode_program_store(const std::vector<std::shared_ptr<const StoredProgram>> &programs) {
    std::vector<uint8_t> codes, entries;
    std::unordered_map<uint64_t, uint32_t> index; // the same shader with another blending or layout is there once
    detail::ProgramStoreHeader header;
    const auto append = [](std::vector<uint8_t> &out, const void *data, size_t size) {
        const auto *bytes = static_cast<const uint8_t *>(data);
        out.insert(out.end(), bytes, bytes + size);
    };
    for (const auto &program : programs) {
        if (!program || !program->code || program->code->empty() || header.programs == program_store_max_programs)
            continue;
        if (codes.size() + entries.size() + program->code->size() + program->state.size() + sizeof(detail::ProgramStoreEntry) + sizeof(uint32_t) > program_store_max_bytes)
            break;
        const auto [it, added] = index.try_emplace(XXH3_64bits(program->code->data(), program->code->size()), header.codes);
        if (added) {
            const uint32_t size = static_cast<uint32_t>(program->code->size());
            append(codes, &size, sizeof(size));
            append(codes, program->code->data(), size);
            header.codes++;
        }
        const detail::ProgramStoreEntry entry{
            .id = program->id,
            .state_hash = program->state_hash,
            .vertex_code = program->vertex_code,
            .output_format = program->output_format,
            .code = it->second,
            .state_size = static_cast<uint32_t>(program->state.size()),
            .kind = static_cast<uint32_t>(program->kind),
        };
        append(entries, &entry, sizeof(entry));
        append(entries, program->state.data(), program->state.size());
        header.programs++;
    }
    std::vector<uint8_t> out(sizeof(header));
    append(out, codes.data(), codes.size());
    append(out, entries.data(), entries.size());
    header.payload_hash = XXH3_64bits(out.data() + sizeof(header), out.size() - sizeof(header));
    std::memcpy(out.data(), &header, sizeof(header));
    return out;
}

// false: nothing of the file is used
inline bool decode_program_store(const std::vector<uint8_t> &file, std::vector<std::shared_ptr<const StoredProgram>> &programs) {
    programs.clear();
    detail::ProgramStoreHeader header;
    if (file.size() < sizeof(header) || file.size() > program_store_max_bytes + sizeof(header))
        return false;
    std::memcpy(&header, file.data(), sizeof(header));
    if (header.magic != program_store_magic || header.version != program_store_version || header.programs > program_store_max_programs || header.codes > header.programs
        || XXH3_64bits(file.data() + sizeof(header), file.size() - sizeof(header)) != header.payload_hash)
        return false;
    size_t at = sizeof(header);
    const auto room = [&] { return file.size() - at; };
    std::vector<std::shared_ptr<const std::vector<uint8_t>>> codes;
    for (uint32_t i = 0; i < header.codes; i++) {
        uint32_t size = 0;
        if (room() < sizeof(size))
            return false;
        std::memcpy(&size, file.data() + at, sizeof(size));
        at += sizeof(size);
        if (size == 0 || size > room())
            return false;
        codes.push_back(std::make_shared<const std::vector<uint8_t>>(file.begin() + at, file.begin() + at + size));
        at += size;
    }
    std::vector<std::shared_ptr<const StoredProgram>> read;
    for (uint32_t i = 0; i < header.programs; i++) {
        detail::ProgramStoreEntry entry;
        if (room() < sizeof(entry))
            return false;
        std::memcpy(&entry, file.data() + at, sizeof(entry));
        at += sizeof(entry);
        if (entry.state_size > room() || entry.code >= codes.size() || entry.kind > static_cast<uint32_t>(StoredProgram::Kind::MaskUpdate))
            return false;
        read.push_back(std::make_shared<const StoredProgram>(StoredProgram{
            .kind = static_cast<StoredProgram::Kind>(entry.kind),
            .output_format = entry.output_format,
            .id = entry.id,
            .state_hash = entry.state_hash,
            .vertex_code = entry.vertex_code,
            .state = std::vector<uint8_t>(file.begin() + at, file.begin() + at + entry.state_size),
            .code = codes[entry.code],
        }));
        at += entry.state_size;
    }
    if (room() != 0)
        return false;
    programs = std::move(read);
    return true;
}

// Every program the game made in this session and those of the file. Used by the threads of the game, the render thread and the
// thread that writes the cache files.
class ProgramShelf {
public:
    bool contains(uint64_t id) {
        const std::lock_guard<std::mutex> lock(mutex);
        return programs.contains(id);
    }

    void add(std::shared_ptr<const StoredProgram> program) {
        const std::lock_guard<std::mutex> lock(mutex);
        if (program)
            programs.try_emplace(program->id, std::move(program));
    }

    // the file as it was read
    void load(const std::vector<std::shared_ptr<const StoredProgram>> &stored) {
        const std::lock_guard<std::mutex> lock(mutex);
        for (const auto &program : stored) {
            programs.try_emplace(program->id, program);
            written.insert(program->id);
        }
    }

    // what load() brought
    std::vector<std::shared_ptr<const StoredProgram>> from_file() {
        const std::lock_guard<std::mutex> lock(mutex);
        std::vector<std::shared_ptr<const StoredProgram>> found;
        for (const uint64_t id : written)
            found.push_back(programs.at(id));
        return found;
    }

    // The file for the pipelines that need these programs. Empty when the last one holds them all already.
    std::vector<uint8_t> file_for(const std::vector<uint64_t> &ids) {
        std::vector<std::shared_ptr<const StoredProgram>> used;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            std::unordered_set<uint64_t> seen;
            bool added = false;
            for (const uint64_t id : ids) {
                const auto it = programs.find(id);
                if (it == programs.end() || !seen.insert(id).second)
                    continue;
                used.push_back(it->second);
                added = added || !written.contains(id);
            }
            if (!added)
                return {};
            written = std::move(seen);
        }
        return encode_program_store(used);
    }

private:
    std::mutex mutex;
    std::unordered_map<uint64_t, std::shared_ptr<const StoredProgram>> programs;
    std::unordered_set<uint64_t> written;
};

// The shelf of the game that runs. A new game gets a new one while threads of the old one may still be at work, and a write that is
// queued keeps the shelf it was made for.
class CurrentShelf {
public:
    std::shared_ptr<ProgramShelf> get() {
        const std::lock_guard<std::mutex> lock(mutex);
        return shelf;
    }

    void replace(std::shared_ptr<ProgramShelf> next) {
        const std::lock_guard<std::mutex> lock(mutex);
        shelf.swap(next);
    }

private:
    std::mutex mutex;
    std::shared_ptr<ProgramShelf> shelf = std::make_shared<ProgramShelf>();
};

} // namespace renderer
