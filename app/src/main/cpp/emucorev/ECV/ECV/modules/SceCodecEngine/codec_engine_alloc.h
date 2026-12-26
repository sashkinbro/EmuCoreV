// The memory of the codec engine (sceCodecEngine*UnmapMemBlock): the program gives a block away and takes parts of it for
// its decoders. Kept free of kernel types so that it can be tested on the host.
// Measured on the console (lab program twin40, SDK 3.15): what was given back is given out again, parts are taken from
// the end of the block and start at multiples of 256 bytes, an alignment that is no power of two is not refused, and
// when there is no room (or the size is 0) the answer is 0: an address that is none, not an error code.
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>

namespace codec_engine {

// An unmap memory block is invisible to the CPU: the codec engine reaches it through its own mapping, so the
// address handed back by the allocator is a device-side address, never dereferenced by the guest. It is kept
// positive (callers test the int result for < 0) and distinct per block.
constexpr uint32_t DEVICE_BASE = 0x00100000;
constexpr uint32_t DEVICE_STRIDE = 0x03000000;
constexpr uint32_t UNIT = 0x100;

using Parts = std::map<uint32_t, uint32_t>; // start inside the block -> length

constexpr uint32_t device_base(int32_t uid) {
    return DEVICE_BASE + (static_cast<uint32_t>(uid) & 0x1F) * DEVICE_STRIDE;
}

// The address of a new part, 0 = no room. Nothing below `floor` is given out: a saved game of a version that never
// took parts back knows only how far it had come.
inline uint32_t alloc(int32_t uid, uint32_t block_size, uint32_t floor, Parts &parts, uint32_t size, uint32_t alignment) {
    if (size == 0 || size > block_size)
        return 0;
    if (alignment < UNIT || (alignment & (alignment - 1)))
        alignment = UNIT;
    uint32_t end = block_size; // of the free room looked at, from the last one down
    for (auto next = parts.rbegin();; ++next) {
        const uint32_t from = next == parts.rend() ? floor : std::max(floor, next->first + next->second);
        if (end >= from && end - from >= size) {
            const uint32_t start = (end - size) & ~(alignment - 1);
            if (start >= from) {
                parts.emplace(start, size);
                return device_base(uid) + start;
            }
        }
        if (next == parts.rend())
            return 0;
        end = next->first;
    }
}

// False = no part starts at this address.
inline bool free(int32_t uid, uint32_t floor, Parts &parts, uint32_t vaddr) {
    const uint32_t start = vaddr - device_base(uid);
    return parts.erase(start) != 0 || start < floor;
}

} // namespace codec_engine
