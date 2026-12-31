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

#include <module/module.h>

#include <ctrl/state.h>
#include <motion/functions.h>
#include <motion/motion.h>

#include <util/host_clock.h>
#include <util/tracy.h>
TRACY_MODULE_NAME(SceMotion);

EXPORT(SceFloat, sceMotionGetAngleThreshold) {
    TRACY_FUNC(sceMotionGetAngleThreshold);
    const std::lock_guard guard(emuenv.motion.mutex);
    return get_angle_threshold(emuenv.motion);
}

EXPORT(int, sceMotionGetBasicOrientation, SceFVector3 *basicOrientation) {
    TRACY_FUNC(sceMotionGetBasicOrientation, basicOrientation);
    const std::lock_guard guard(emuenv.motion.mutex);
    if (!emuenv.motion.is_sampling) {
        return SCE_MOTION_ERROR_NOT_SAMPLING;
    }
    if (basicOrientation == nullptr) {
        return RET_ERROR(SCE_MOTION_ERROR_NULL_PARAMETER);
    }
    *basicOrientation = get_basic_orientation(emuenv.motion);

    return SCE_MOTION_OK;
}

EXPORT(SceBool, sceMotionGetDeadband) {
    TRACY_FUNC(sceMotionGetDeadband);
    const std::lock_guard guard(emuenv.motion.mutex);
    return get_deadband(emuenv.motion);
}

EXPORT(int, sceMotionGetDeadbandExt) {
    TRACY_FUNC(sceMotionGetDeadbandExt);
    return UNIMPLEMENTED();
}

EXPORT(int, sceMotionGetDeviceLocation, SceMotionDeviceLocation *devLocation) {
    TRACY_FUNC(sceMotionGetDeviceLocation, devLocation);
    return UNIMPLEMENTED();
}

EXPORT(SceBool, sceMotionGetGyroBiasCorrection) {
    TRACY_FUNC(sceMotionGetGyroBiasCorrection);
    const std::lock_guard guard(emuenv.motion.mutex);
    return get_gyro_bias_correction(emuenv.motion);
}

EXPORT(SceBool, sceMotionGetMagnetometerState) {
    TRACY_FUNC(sceMotionGetMagnetometerState);
    const std::lock_guard guard(emuenv.motion.mutex);
    return emuenv.motion.compass.is_on();
}

// Answers and records measured on the console (programs twin44 and twin45)
EXPORT(int, sceMotionGetSensorState, SceMotionSensorState *sensorState, int numRecords) {
    TRACY_FUNC(sceMotionGetSensorState, sensorState, numRecords);
    const std::lock_guard guard(emuenv.motion.mutex);
    if (!emuenv.motion.is_sampling)
        return SCE_MOTION_ERROR_NOT_SAMPLING;
    if (numRecords < 1 || numRecords > static_cast<int>(SensorHistory::capacity))
        return SCE_MOTION_ERROR_OUT_OF_BOUNDS;
    if (!sensorState)
        return RET_ERROR(SCE_MOTION_ERROR_NULL_PARAMETER);

    const bool sensors = (emuenv.ctrl.has_motion_support || emuenv.motion.has_device_motion_support) && !emuenv.cfg.disable_motion;
    if (sensors && !emuenv.motion.history.empty()) {
        emuenv.motion.history.read(sensorState, numRecords);
        return SCE_MOTION_OK;
    }

    SceMotionSensorState newest{};
    if (sensors) { // no reading has come yet
        newest.accelerometer = get_acceleration(emuenv.motion);
        newest.gyro = get_gyroscope(emuenv.motion);
        newest.hostTimestamp = emuenv.motion.last_accel_timestamp;
        newest.counter = emuenv.motion.last_counter;
    } else { // lies on its back
        newest.accelerometer.z = -1.0f;
        newest.hostTimestamp = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        newest.counter = static_cast<SceUInt32>(newest.hostTimestamp / SensorHistory::period_us);
    }
    newest.timestamp = static_cast<SceUInt32>(newest.hostTimestamp);
    SensorHistory::read_resting(sensorState, numRecords, newest);
    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionGetState, SceMotionState *motionState) {
    TRACY_FUNC(sceMotionGetState, motionState);
    const std::lock_guard guard(emuenv.motion.mutex);
    if (!emuenv.motion.is_sampling) {
        return SCE_MOTION_ERROR_NOT_SAMPLING;
    }
    if (motionState == nullptr) {
        return RET_ERROR(SCE_MOTION_ERROR_NULL_PARAMETER);
    }

    if ((emuenv.ctrl.has_motion_support || emuenv.motion.has_device_motion_support) && !emuenv.cfg.disable_motion) {
        motionState->timestamp = emuenv.motion.last_accel_timestamp;

        motionState->acceleration = get_acceleration(emuenv.motion);
        motionState->angularVelocity = get_gyroscope(emuenv.motion);

        Util::Quaternion dev_quat = get_orientation(emuenv.motion);
        motionState->basicOrientation = get_basic_orientation(emuenv.motion);

        static_assert(sizeof(motionState->deviceQuat) == sizeof(dev_quat));
        memcpy(&motionState->deviceQuat, &dev_quat, sizeof(motionState->deviceQuat));

        *reinterpret_cast<decltype(dev_quat.ToMatrix()) *>(&motionState->rotationMatrix) = dev_quat.ToMatrix();

        motionState->hostTimestamp = motionState->timestamp;
        motionState->dataInfo = 0;
    } else {
        // put some default values
        memset(motionState, 0, sizeof(SceMotionState));

        std::chrono::time_point<std::chrono::steady_clock> ts = std::chrono::steady_clock::now();
        uint64_t timestamp = std::chrono::duration_cast<std::chrono::microseconds>(ts.time_since_epoch()).count();
        motionState->timestamp = timestamp;
        motionState->hostTimestamp = timestamp;

        motionState->acceleration.z = -1.0;
        motionState->deviceQuat.w = 1;
        for (int i = 0; i < 4; i++) {
            // identity matrix
            reinterpret_cast<float *>(&motionState->rotationMatrix.x.x)[i * 4 + i] = 1;
        }
    }

    static_assert(sizeof(Compass::Matrix) == sizeof(motionState->nedMatrix));
    Compass::Matrix rotation;
    memcpy(rotation.data(), &motionState->rotationMatrix, sizeof(rotation));
    const Compass::Matrix directions = emuenv.motion.compass.north_east_down(rotation);
    memcpy(&motionState->nedMatrix, directions.data(), sizeof(directions));
    motionState->magnFieldStability = emuenv.motion.compass.is_stable(host_clock::ticks_ns() / 1000) ? SCE_MOTION_MAGNETIC_FIELD_VERYSTABLE : SCE_MOTION_MAGNETIC_FIELD_UNSTABLE;

    motionState->basicOrientation = get_basic_orientation(emuenv.motion);
    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionGetStateExt) {
    TRACY_FUNC(sceMotionGetStateExt);
    return UNIMPLEMENTED();
}

EXPORT(int, sceMotionGetStateInternal) {
    TRACY_FUNC(sceMotionGetStateInternal);
    return UNIMPLEMENTED();
}

EXPORT(SceBool, sceMotionGetTiltCorrection) {
    TRACY_FUNC(sceMotionGetTiltCorrection);
    const std::lock_guard guard(emuenv.motion.mutex);
    return get_tilt_correction(emuenv.motion);
}

EXPORT(int, sceMotionGetTiltCorrectionExt) {
    TRACY_FUNC(sceMotionGetTiltCorrectionExt);
    return UNIMPLEMENTED();
}

EXPORT(int, sceMotionInitLibraryExt) {
    TRACY_FUNC(sceMotionInitLibraryExt);
    return UNIMPLEMENTED();
}

EXPORT(int, sceMotionMagnetometerOff) {
    TRACY_FUNC(sceMotionMagnetometerOff);
    const std::lock_guard guard(emuenv.motion.mutex);
    emuenv.motion.compass.switch_off(host_clock::ticks_ns() / 1000);
    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionMagnetometerOn) {
    TRACY_FUNC(sceMotionMagnetometerOn);
    const std::lock_guard guard(emuenv.motion.mutex);
    emuenv.motion.compass.switch_on(host_clock::ticks_ns() / 1000);
    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionReset) {
    TRACY_FUNC(sceMotionReset);
    const std::lock_guard guard(emuenv.motion.mutex);
    emuenv.motion.motion_data.ResetQuaternion();
    emuenv.motion.motion_data.ResetRotations();
    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionResetExt) {
    TRACY_FUNC(sceMotionResetExt);
    return UNIMPLEMENTED();
}

EXPORT(int, sceMotionRotateYaw, const float radians) {
    TRACY_FUNC(sceMotionRotateYaw, radians);
    const std::lock_guard guard(emuenv.motion.mutex);
    emuenv.motion.motion_data.RotateYaw(radians);
    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionSetAngleThreshold, SceFloat angle) {
    TRACY_FUNC(sceMotionSetAngleThreshold, angle);
    const std::lock_guard guard(emuenv.motion.mutex);
    if (std::isnan(angle) || angle > 45.0f) {
        return SCE_MOTION_ERROR_ANGLE_OUT_OF_RANGE;
    }

    set_angle_threshold(emuenv.motion, angle);
    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionSetDeadband, SceBool setValue) {
    TRACY_FUNC(sceMotionSetDeadband, setValue);
    const std::lock_guard guard(emuenv.motion.mutex);
    set_deadband(emuenv.motion, setValue);

    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionSetDeadbandExt) {
    TRACY_FUNC(sceMotionSetDeadbandExt);
    return UNIMPLEMENTED();
}

EXPORT(int, sceMotionSetGyroBiasCorrection, SceBool setValue) {
    TRACY_FUNC(sceMotionSetGyroBiasCorrection, setValue);
    const std::lock_guard guard(emuenv.motion.mutex);
    set_gyro_bias_correction(emuenv.motion, setValue);

    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionSetTiltCorrection, SceBool setValue) {
    TRACY_FUNC(sceMotionSetTiltCorrection, setValue);
    const std::lock_guard guard(emuenv.motion.mutex);
    set_tilt_correction(emuenv.motion, setValue);

    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionSetTiltCorrectionExt) {
    TRACY_FUNC(sceMotionSetTiltCorrectionExt);
    return UNIMPLEMENTED();
}

EXPORT(int, sceMotionStartSampling) {
    TRACY_FUNC(sceMotionStartSampling);
    const std::lock_guard guard(emuenv.motion.mutex);
    if (emuenv.motion.is_sampling) {
        return SCE_MOTION_ERROR_ALREADY_SAMPLING;
    }

    emuenv.motion.start_sensor_sampling_locked();
    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionStartSamplingExt) {
    TRACY_FUNC(sceMotionStartSamplingExt);
    return UNIMPLEMENTED();
}

EXPORT(int, sceMotionStopSampling) {
    TRACY_FUNC(sceMotionStopSampling);
    const std::lock_guard guard(emuenv.motion.mutex);
    if (!emuenv.motion.is_sampling) {
        return SCE_MOTION_ERROR_NOT_SAMPLING;
    }

    emuenv.motion.stop_sensor_sampling_locked();
    return SCE_MOTION_OK;
}

EXPORT(int, sceMotionStopSamplingExt) {
    TRACY_FUNC(sceMotionStopSamplingExt);
    return UNIMPLEMENTED();
}

EXPORT(int, sceMotionTermLibraryExt) {
    TRACY_FUNC(sceMotionTermLibraryExt);
    return UNIMPLEMENTED();
}
