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

#include <hostio/hostio.h>

#include <util/host_clock.h>

#ifdef __ANDROID__
#include <android/looper.h>
#include <android/sensor.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <thread>
#endif

namespace hostio {

#ifdef __ANDROID__

namespace {

std::mutex sensors_mutex;
std::thread sensor_thread;
std::atomic<bool> sensor_running{ false };

struct Sources {
    ASensorManager *manager = nullptr;
    const ASensor *accel = nullptr;
    const ASensor *gyro = nullptr;
};

Sources find_sensors() {
    Sources sources;
    sources.manager = ASensorManager_getInstance();
    if (sources.manager) {
        sources.accel = ASensorManager_getDefaultSensor(sources.manager, ASENSOR_TYPE_ACCELEROMETER);
        sources.gyro = ASensorManager_getDefaultSensor(sources.manager, ASENSOR_TYPE_GYROSCOPE);
    }
    return sources;
}

void sample_loop(Sources sources) {
    // The sensor events are time critical for the guest's motion input.
    setpriority(PRIO_PROCESS, static_cast<id_t>(gettid()), -8);
    ALooper *looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);

    constexpr int loop_id = 1;
    ASensorEventQueue *accel_queue = ASensorManager_createEventQueue(sources.manager, looper, loop_id, nullptr, nullptr);
    ASensorEventQueue *gyro_queue = ASensorManager_createEventQueue(sources.manager, looper, loop_id, nullptr, nullptr);
    // 60 Hz where the sensor allows it.
    const auto enable = [](ASensorEventQueue *queue, const ASensor *sensor) {
        if (!queue || !sensor || ASensorEventQueue_enableSensor(queue, sensor) < 0)
            return;
        ASensorEventQueue_setEventRate(queue, sensor, std::max(1000000 / 60, ASensor_getMinDelay(sensor)));
    };
    enable(accel_queue, sources.accel);
    enable(gyro_queue, sources.gyro);

    while (sensor_running.load()) {
        int events = 0;
        void *data = nullptr;
        // The timeout bounds how long a stop request waits for this thread.
        if (ALooper_pollOnce(100, nullptr, &events, &data) != loop_id)
            continue;
        const uint64_t now = host_clock::ticks_ns();
        const auto drain = [now](ASensorEventQueue *queue, SensorType type) {
            if (!queue)
                return;
            ASensorEvent raw;
            while (ASensorEventQueue_getEvents(queue, &raw, 1) > 0) {
                Event event;
                event.type = EventType::Sensor;
                event.sensor.type = type;
                // Both stamps are the delivery time, like the former sensor backend: the guest clocks are built from it.
                event.sensor.timestamp = now;
                event.sensor.sensor_timestamp = now;
                for (int i = 0; i < 3; ++i)
                    event.sensor.data[i] = raw.data[i];
                post(std::move(event));
            }
        };
        drain(accel_queue, SENSOR_ACCEL);
        drain(gyro_queue, SENSOR_GYRO);
    }

    if (accel_queue) {
        ASensorEventQueue_disableSensor(accel_queue, sources.accel);
        ASensorManager_destroyEventQueue(sources.manager, accel_queue);
    }
    if (gyro_queue) {
        ASensorEventQueue_disableSensor(gyro_queue, sources.gyro);
        ASensorManager_destroyEventQueue(sources.manager, gyro_queue);
    }
}

} // namespace

bool device_sensors_present() {
    const Sources sources = find_sensors();
    return sources.accel && sources.gyro;
}

void sensors_start() {
    const std::lock_guard lock(sensors_mutex);
    if (sensor_thread.joinable())
        return;
    const Sources sources = find_sensors();
    if (!sources.accel || !sources.gyro)
        return;
    sensor_running.store(true);
    sensor_thread = std::thread(sample_loop, sources);
}

void sensors_stop() {
    std::thread worker;
    {
        const std::lock_guard lock(sensors_mutex);
        if (!sensor_thread.joinable())
            return;
        sensor_running.store(false);
        worker = std::move(sensor_thread);
    }
    worker.join();
}

#else

bool device_sensors_present() { return false; }
void sensors_start() {}
void sensors_stop() {}

#endif

} // namespace hostio
