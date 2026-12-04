// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

#include <ngs/modules/output.h>

#include <util/log.h>

#include <algorithm>

namespace ngs {
void OutputModule::initialize_voice_data(ModuleData &data) const {
    Module::initialize_voice_data(data);
    data.guest_state_data.resize(static_cast<size_t>(data.parent->rack->system->granularity) * sizeof(std::uint16_t) * 2);
}

bool OutputModule::process(KernelState &kern, const MemState &mem, const SceUID thread_id, ModuleData &data, std::unique_lock<std::recursive_mutex> &scheduler_lock, std::unique_lock<std::mutex> &voice_lock) {
    const float *source_data = reinterpret_cast<const float *>(data.parent->inputs.data(0));
    if (!source_data) {
        std::fill(data.guest_state_data.begin(), data.guest_state_data.end(), 0);
        return false;
    }

    int16_t *dest_data = reinterpret_cast<std::int16_t *>(data.guest_state_data.data());
    const size_t frames = std::max(data.parent->rack->system->granularity, 0);
    const size_t samples = std::min(frames * 2, data.guest_state_data.size() / sizeof(int16_t));

    // Convert each sample of the stereo mix to S16.
    for (size_t i = 0; i < samples; i++) {
        dest_data[i] = static_cast<std::int16_t>(std::clamp(source_data[i] * 32768.0f, -32768.0f, 32767.0f));
    }
    std::fill(data.guest_state_data.begin() + samples * sizeof(int16_t), data.guest_state_data.end(), 0);

    return false;
}
} // namespace ngs
