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

// Host camera access: Camera2 NDK enumeration and capture (YUV_420_888 through an AImageReader), the
// CAMERA runtime permission and the display rotation. Android only; other hosts see no cameras.

#include "frame_pipeline.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ecv_camera {

// ACAMERA_LENS_FACING_* values as reported in DeviceInfo::lens_facing.
constexpr int kLensFacingFront = 0;
constexpr int kLensFacingBack = 1;

struct CaptureMode {
    int width = 0, height = 0;
    int fps_num = 30, fps_den = 1; // frames per second as a fraction
};

struct DeviceInfo {
    std::string id; // Camera2 id
    std::string name; // "<vendor name> [<Camera2 id>]", the name stored in front/back-camera-id
    int lens_facing = -1; // ACAMERA_LENS_FACING_*: 0 front, 1 back, 2 external, -1 unknown
    int sensor_orientation = 0; // degrees, ACAMERA_SENSOR_ORIENTATION
    std::vector<CaptureMode> modes; // YUV_420_888 output modes
};

// Cameras with at least one YUV_420_888 mode, in Camera2 id order.
std::vector<DeviceInfo> list_devices();

// CAMERA runtime permission: 1 granted, 0 a request is pending, -1 denied. The first query without the
// permission shows the system prompt (asynchronously, never blocking); a new capture attempt calls
// reset_camera_permission() first so that a previous denial is asked again. The Activity reports the
// answer through camera_permission_result().
int camera_permission_state();
void reset_camera_permission();
void camera_permission_result(bool granted);

// Display rotation in degrees (0/90/180/270, Surface.ROTATION_* * 90); -1 when unknown.
int display_rotation_degrees();

// An open Camera2 device streaming into an image reader. Frames are polled, never pushed.
class Capture {
public:
    enum class Result { Frame, None, Error };
    using FrameFn = std::function<void(const Yuv420View &view, YuvStd std_, uint64_t timestamp_ns)>;

    // Opens `camera_id` and starts a repeating TEMPLATE_RECORD request at the exact mode. The camera
    // permission must already be granted. Null (and a logged reason) on failure.
    static std::unique_ptr<Capture> open(const std::string &camera_id, const CaptureMode &mode);
    ~Capture();

    // Hands the newest queued image (older ones are discarded) to `fn`; the planes are only valid inside it.
    Result acquire_latest(const FrameFn &fn);
    // The device went away, was taken by another app, or the reader failed.
    bool disconnected() const;

private:
    struct Impl;
    explicit Capture(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl;
};

} // namespace ecv_camera
