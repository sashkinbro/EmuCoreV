// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace renderer {

// What a texture of the guest was bound to, remembered for as long as the answer cannot be another one: within one scene, until something
// changes the textures or surfaces of the renderer. Games name the same few textures again for every draw (four fifths of all binds), and
// the whole way through both caches gives them what it gave them a moment ago.
// All four words of the guest's descriptor are the key: the address, the size and the sampler state together.
template <typename Answer>
class TextureAnswers {
public:
    using Key = std::array<uint32_t, 4>;
    static constexpr size_t slot_count = 256;

    // `changes`: a number that is never the same again after anything has changed
    void enter(const uint64_t scene, const uint64_t changes) {
        if (scene != current_scene || changes != current_changes) {
            current_scene = scene;
            current_changes = changes;
            ++epoch;
        }
    }

    const Answer *find(const Key &key) const {
        const Slot &slot = slots[place(key)];
        return slot.epoch == epoch && slot.key == key ? &slot.answer : nullptr;
    }

    void learn(const Key &key, const Answer &answer) {
        slots[place(key)] = { key, epoch, answer };
    }

    static constexpr size_t place(const Key &key) {
        uint64_t mixed = (static_cast<uint64_t>(key[1]) << 32 | key[0]) * 0x9E3779B97F4A7C15ull;
        mixed ^= (static_cast<uint64_t>(key[3]) << 32 | key[2]) * 0xC2B2AE3D27D4EB4Full;
        return static_cast<size_t>((mixed ^ mixed >> 29) >> 24) % slot_count;
    }

private:
    struct Slot {
        Key key{};
        uint64_t epoch = 0; // 0: never filled
        Answer answer{};
    };
    std::array<Slot, slot_count> slots{};
    uint64_t epoch = 1;
    uint64_t current_scene = ~uint64_t{ 0 };
    uint64_t current_changes = 0;
};

} // namespace renderer
