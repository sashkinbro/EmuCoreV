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

#include <vulkan/vulkan.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace renderer::vulkan {

// Measures what GPU texture decodes cost on this GPU (GPU timestamps around each decode) and turns that into the amount of decode work one
// submit may carry: a few milliseconds of GPU time, so a burst of decodes reaches the queue in light portions instead of one big one (a long
// submit starves the display and, on some GPUs, risks a device loss). Unit of work: decoded output bytes.
class DecodeCostMeter {
public:
    // Target GPU time of one decode submit (milliseconds). A design constant shared by every device; the work that fits it is measured.
    static constexpr double target_ms = 4.0;
    // Work of a submit until the first measurement arrived (output bytes): small on purpose, the measured rate raises it. Provisional.
    static constexpr uint64_t initial_budget_bytes = 1ull << 20;
    static constexpr uint32_t slot_count = 64;

    void init(vk::Device device, vk::Semaphore timeline, uint32_t timestamp_valid_bits, float timestamp_period_ns) {
        if (!timeline || timestamp_valid_bits == 0 || timestamp_period_ns <= 0.0f)
            return;
        vk::QueryPoolCreateInfo info{ .queryType = vk::QueryType::eTimestamp, .queryCount = slot_count * 2 };
        pool_ = device.createQueryPool(info);
        device_ = device;
        timeline_ = timeline;
        period_ns_ = timestamp_period_ns;
        mask_ = timestamp_valid_bits >= 64 ? ~0ull : ((1ull << timestamp_valid_bits) - 1);
    }

    void destroy() {
        if (pool_)
            device_.destroyQueryPool(pool_);
        pool_ = nullptr;
    }

    // Records the start timestamp of a decode of `bytes` output bytes; returns the slot to pass to end(), or ~0u when not measured.
    uint32_t begin(vk::CommandBuffer cmd, uint64_t bytes) {
        if (!pool_ || bytes == 0)
            return ~0u;
        Slot &slot = slots_[next_];
        if (slot.bytes != 0)
            return ~0u; // the oldest measurement is still in flight: this decode goes unmeasured
        const uint32_t index = next_;
        next_ = (next_ + 1) % slot_count;
        slot = { cmd, bytes };
        ++active_slots_;
        cmd.resetQueryPool(pool_, index * 2, 2);
        cmd.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, pool_, index * 2);
        return index;
    }

    void end(vk::CommandBuffer cmd, uint32_t slot) {
        if (slot != ~0u)
            cmd.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, pool_, slot * 2 + 1);
    }

    void on_submit(std::span<const vk::CommandBuffer> commands, uint64_t value, bool completed = false) {
        if (active_slots_ == 0)
            return;
        for (Slot &slot : slots_) {
            if (slot.recording && std::find(commands.begin(), commands.end(), slot.recording) != commands.end()) {
                slot.recording = nullptr;
                slot.submit_value = value;
            }
        }
        // Until the queue executes the reset and writes, the queries are uninitialized or still hold old results.
        uint64_t done = value;
        if (!completed && device_.getSemaphoreCounterValueKHR(timeline_, &done) != vk::Result::eSuccess)
            return;
        harvest(done);
    }

    void discard(vk::CommandBuffer cmd) {
        if (active_slots_ == 0)
            return;
        for (Slot &slot : slots_) {
            if (slot.bytes != 0 && slot.recording == cmd) {
                slot = {};
                --active_slots_;
            }
        }
    }

    // Output bytes one submit of decodes may carry.
    uint64_t budget_bytes() const {
        if (bytes_per_ms_ <= 0.0)
            return initial_budget_bytes;
        return std::max<uint64_t>(256ull << 10, static_cast<uint64_t>(bytes_per_ms_ * target_ms));
    }

    double measured_bytes_per_ms() const { return bytes_per_ms_; }

private:
    struct Slot {
        vk::CommandBuffer recording{};
        uint64_t bytes = 0;
        uint64_t submit_value = 0;
    };

    void harvest(uint64_t done) {
        for (uint32_t i = 0; i < slot_count; ++i) {
            Slot &slot = slots_[i];
            if (slot.bytes == 0 || slot.recording || slot.submit_value > done)
                continue;
            std::array<uint64_t, 2> timestamps{};
            const vk::Result result = device_.getQueryPoolResults(pool_, i * 2, 2, sizeof(timestamps), timestamps.data(),
                sizeof(uint64_t), vk::QueryResultFlagBits::e64);
            if (result == vk::Result::eSuccess) {
                const uint64_t ticks = (timestamps[1] - timestamps[0]) & mask_;
                if (ticks != 0) {
                    const double ms = static_cast<double>(ticks) * period_ns_ * 1e-6;
                    const double rate = static_cast<double>(slot.bytes) / ms;
                    bytes_per_ms_ = bytes_per_ms_ <= 0.0 ? rate : bytes_per_ms_ * 0.8 + rate * 0.2;
                }
            }
            slot = {};
            --active_slots_;
        }
    }

    vk::Device device_;
    vk::Semaphore timeline_;
    vk::QueryPool pool_;
    float period_ns_ = 0.0f;
    uint64_t mask_ = 0;
    std::array<Slot, slot_count> slots_{};
    uint32_t next_ = 0;
    uint32_t active_slots_ = 0;
    double bytes_per_ms_ = 0.0;
};

} // namespace renderer::vulkan
