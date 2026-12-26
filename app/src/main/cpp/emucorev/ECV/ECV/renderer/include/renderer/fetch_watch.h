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

// The words that programs which blend on trust report to (shader/fetch_blend.h). One word per program: 0 while every fragment it has drawn
// kept within the bounds of the blend unit. A program that has written its word reads the colour itself from then on. The GPU writes the
// words some frames behind the CPU, so nothing ever sets one back while the renderer lives.

#include <atomic>
#include <cstdint>

namespace renderer {

class FetchWatch {
public:
    static constexpr uint32_t capacity = 1024;
    static constexpr uint32_t bytes = capacity * sizeof(uint32_t);

    // words: `bytes` of memory the GPU writes, seen by it at `address`
    void start(uint32_t *words, uint64_t address) {
        memory = words;
        base = address;
        used = 1;
        for (uint32_t i = 0; words && i < capacity; i++)
            words[i] = 0;
    }

    void stop() { start(nullptr, 0); }

    bool ready() const { return memory && base; }

    // May the program of this word (0: it has none yet, and gets one) blend on trust?
    bool trusts(uint32_t &word) {
        if (!ready())
            return false;
        if (word == 0) {
            if (used == capacity)
                return false;
            word = used++;
        }
        return std::atomic_ref<uint32_t>(memory[word]).load(std::memory_order_relaxed) == 0;
    }

    uint64_t address_of(uint32_t word) const { return base + word * sizeof(uint32_t); }

private:
    uint32_t *memory = nullptr;
    uint64_t base = 0;
    uint32_t used = 1; // 0 stands for no word
};

} // namespace renderer
