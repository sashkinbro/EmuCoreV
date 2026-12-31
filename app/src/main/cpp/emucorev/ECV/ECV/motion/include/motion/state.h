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

#pragma once

#include <motion/compass.h>
#include <motion/motion_input.h>
#include <motion/sensor_history.h>

#include <hostio/hostio.h>

#include <memory>
#include <mutex>

enum DeviceRotation : int32_t {
    ROTATION_UNKNOWN = -1,
    ROTATION_0,
    ROTATION_90,
    ROTATION_180,
    ROTATION_270
};

struct MotionState {
    mutable std::mutex mutex;
    struct Snapshot {
        bool is_sampling = false;
        uint32_t last_counter = 0;
        uint64_t last_gyro_timestamp = 0, last_accel_timestamp = 0;
        uint64_t last_updated_gyro_timestamp = 0, last_updated_accel_timestamp = 0;
        MotionInput::Snapshot data;
        uint8_t compass = 0; // Compass::saved
    };
    Snapshot capture_snapshot() const;
    static bool validate_snapshot(const Snapshot &snapshot, std::string &error);
    bool apply_snapshot(const Snapshot &snapshot, std::string &error);
    static Snapshot legacy_snapshot();
    MotionInput motion_data;
    Compass compass; // the times are those of host_clock
    uint32_t last_counter = 0;
    uint64_t last_gyro_timestamp = 0;
    uint64_t last_accel_timestamp = 0;
    DeviceRotation device_native_rotation = ROTATION_0;
    // The device sensor thread (hostio) runs while sampling is on and the device has both sensors.
    bool device_sensors_running = false;
    uint64_t last_updated_gyro_timestamp = 0;
    uint64_t last_updated_accel_timestamp = 0;

    bool has_device_motion_support = false;
    bool is_sampling = false;

    // Transient host clocks and event admission never belong in the archive.
    struct SensorClock {
        bool anchored = true;
        uint64_t raw_base = 0, logical_base = 0;
        uint64_t map(uint64_t raw_timestamp, uint64_t last_logical_timestamp);
    } gyro_clock, accel_clock;
    uint64_t minimum_event_timestamp = 0;
    SensorHistory history; // of the host sensors; a quick load starts it anew

    void init();
    void clear_device_motion_support();
    void refresh_device_motion_support();
    void stop_sensor_sampling();
    void start_sensor_sampling();
    void reset_runtime();
    // Caller owns mutex; public lifecycle methods acquire it themselves.
    void stop_sensor_sampling_locked();
    void start_sensor_sampling_locked();
    void reset_runtime_locked();
};
