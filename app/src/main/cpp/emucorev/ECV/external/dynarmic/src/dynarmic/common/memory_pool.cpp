/* This file is part of the dynarmic project.
 * Copyright (c) 2016 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include "dynarmic/common/memory_pool.h"

#include <array>
#include <cstdlib>

namespace Dynarmic::Common {

namespace {

// Every block of the guest needs a slab for a moment. The last few stay with the thread: a slab from the system comes as untouched pages.
struct FreeSlabs {
    std::array<char*, 8> slabs{};
    size_t count = 0;
    size_t bytes = 0;  // all of them have the same size

    ~FreeSlabs() {
        while (count != 0) {
            std::free(slabs[--count]);
        }
        bytes = ~size_t(0);  // pools that live even longer than this get nothing here and leave nothing
    }
};
thread_local FreeSlabs free_slabs;

}  // namespace

Pool::Pool(size_t object_size, size_t initial_pool_size)
        : object_size(object_size), slab_size(initial_pool_size) {
    AllocateNewSlab();
}

Pool::~Pool() {
    Free(current_slab);

    for (char* slab : slabs) {
        Free(slab);
    }
}

void Pool::Free(char* slab) const {
    FreeSlabs& kept = free_slabs;
    const size_t bytes = object_size * slab_size;
    if (kept.count == 0 && kept.bytes != ~size_t(0)) {
        kept.bytes = bytes;
    }
    if (kept.bytes == bytes && kept.count < kept.slabs.size()) {
        kept.slabs[kept.count++] = slab;
    } else {
        std::free(slab);
    }
}

void* Pool::Alloc() {
    if (remaining == 0) {
        slabs.push_back(current_slab);
        AllocateNewSlab();
    }

    void* ret = static_cast<void*>(current_ptr);
    current_ptr += object_size;
    remaining--;

    return ret;
}

void Pool::AllocateNewSlab() {
    FreeSlabs& kept = free_slabs;
    const size_t bytes = object_size * slab_size;
    current_slab = kept.count != 0 && kept.bytes == bytes ? kept.slabs[--kept.count] : static_cast<char*>(std::malloc(bytes));
    current_ptr = current_slab;
    remaining = slab_size;
}

}  // namespace Dynarmic::Common
