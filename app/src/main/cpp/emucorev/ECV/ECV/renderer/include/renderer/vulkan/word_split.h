// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team

#pragma once

#include <cstdint>

namespace renderer::vulkan {

// A game draws points of 64 bits and reads them as a picture of 32 bits (the lights of Uncharted: Golden Abyss and Assassin's Creed III
// Liberation bind the same surface twice, from byte 0 and from byte 4). surface_cast_reinterpret.comp writes such a picture from the surface.
enum class WordOrder : uint32_t {
    OneHalf = 0, // every column holds word half_index of its point: a scaled picture, any coordinate lands on the word the view addresses
    Pairs = 1, // both words of a point side by side: a scaled picture whose game picks the word by the coordinate
    AsInMemory = 2 // the words as they lie in the memory of the console from word half_index on: the picture in its own size
};

// The constants of the shader, in its order.
struct WordSplit {
    uint32_t out_width;
    uint32_t out_height;
    uint32_t store_width;
    uint32_t store_height;
    uint32_t ratio; // words in a point
    uint32_t half_index;
    WordOrder order;
    uint32_t store_pitch; // points from one row to the next

    struct Word {
        uint32_t x, y; // the point
        uint32_t index; // its word
    };
    // Which word of the surface stands at (x, y) of the picture. The shader does the same.
    constexpr Word at(uint32_t x, uint32_t y) const {
        Word word{ x / ratio, y, order == WordOrder::Pairs ? x % ratio : half_index };
        if (order == WordOrder::AsInMemory) {
            const uint32_t place = x + half_index;
            word.x = place / ratio;
            word.index = place % ratio;
            if (word.x >= store_pitch) { // the last word of a row that begins at the second word is the first one of the next row
                word.x -= store_pitch;
                word.y++;
            }
        }
        if (word.x >= store_width)
            word.x = store_width - 1;
        if (word.y >= store_height)
            word.y = store_height - 1;
        return word;
    }
};
static_assert(sizeof(WordSplit) == 32);

} // namespace renderer::vulkan
