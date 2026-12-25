// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

// Which pictures of the GPU need not be copied into memory. On a real console the GPU draws into the memory itself; here every copy of a
// finished picture costs the GPU time, and hardly anybody reads them. So a picture whose last ones nobody has read stays on the GPU, and
// somebody who reads it after all has to wait for it once (GuestForward::leave). How long it is copied every time from then on depends on
// how often that has happened.

#include <mem/ptr.h>

#include <algorithm>
#include <cstdint>
#include <unordered_map>

namespace renderer::vulkan {

class UnreadPictures {
public:
    static constexpr uint64_t frames_to_begin = 4; // without a reader, from the first picture on
    static constexpr uint64_t frames_after_read = 30; // the picture was there
    static constexpr uint64_t frames_after_wait = 240; // the reader had to wait; twice as long each time
    static constexpr uint64_t frames_at_most = 36000;
    static constexpr size_t max_known = 512;

    // Somebody has read the picture at this address. `waited`: it was not there.
    void read(const Address address, const uint64_t frame, const bool waited) {
        if (known.size() >= max_known && !known.contains(address)) {
            std::erase_if(known, [&](const auto &entry) { return frame >= entry.second.last + entry.second.frames; });
            if (known.size() >= max_known)
                known.clear();
        }
        Reader &reader = known[address];
        reader.last = frame;
        if (waited)
            reader.frames = std::min(std::max(frames_after_wait, reader.waits++ == 0 ? 0 : reader.frames * 2), frames_at_most);
        else
            reader.frames = std::max(reader.frames, frames_after_read);
    }

    // It can stay on the GPU. `first_frame`: there have been pictures at this address since
    bool unread(const Address address, const uint64_t frame, const uint64_t first_frame) const {
        if (frame < first_frame + frames_to_begin)
            return false;
        const auto reader = known.find(address);
        return reader == known.end() || frame >= reader->second.last + reader->second.frames;
    }

    void forget() { known.clear(); }

private:
    struct Reader {
        uint64_t last = 0;
        uint64_t frames = 0;
        uint32_t waits = 0;
    };
    std::unordered_map<Address, Reader> known;
};

} // namespace renderer::vulkan
