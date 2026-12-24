// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vkutil {

// A list that has nearly always only a few entries: the first N live in the object itself, only more of them take memory from the heap
template <typename T, size_t N>
class Few {
public:
    void push_back(const T &value) {
        if (count == N && more.empty()) {
            more.reserve(2 * N);
            more.assign(here.begin(), here.end());
        }
        if (count < N)
            here[count] = value;
        else
            more.push_back(value);
        count++;
    }
    void clear() {
        count = 0;
        more.clear();
    }

    T *data() { return more.empty() ? here.data() : more.data(); }
    const T *data() const { return more.empty() ? here.data() : more.data(); }
    T *begin() { return data(); }
    T *end() { return data() + count; }
    const T *begin() const { return data(); }
    const T *end() const { return data() + count; }
    T &operator[](size_t i) { return data()[i]; }
    const T &operator[](size_t i) const { return data()[i]; }
    size_t size() const { return count; }
    bool empty() const { return count == 0; }

private:
    std::array<T, N> here;
    size_t count = 0;
    std::vector<T> more; // all of them, once there are more than N
};

} // namespace vkutil
