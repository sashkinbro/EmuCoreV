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

#include <camera/capture.h>

#include <util/log.h>

#include <atomic>
#include <cstring>
#include <mutex>

#ifdef __ANDROID__

#include <util/android_jni.h>

#include <android/data_space.h>
#include <android/native_window.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadata.h>
#include <camera/NdkCaptureRequest.h>
#include <dlfcn.h>
#include <media/NdkImage.h>
#include <media/NdkImageReader.h>

namespace ecv_camera {

namespace {

// ---- Activity calls (permission, display rotation) -------------------------------------------------

// Calls a no-argument method of the registered Emulator activity. `Result` is bool or int; the Kotlin side
// posts any UI work itself, so none of these block.
enum class Ret { Void, Bool, Int };

bool call_activity(const char *name, Ret ret, int *result) {
    auto *env = static_cast<JNIEnv *>(ecv::android_jni::env());
    auto activity = static_cast<jobject>(ecv::android_jni::context());
    if (!env || !activity)
        return false;
    bool ok = false;
    if (jclass clazz = env->GetObjectClass(activity)) {
        const char *signature = ret == Ret::Void ? "()V" : (ret == Ret::Bool ? "()Z" : "()I");
        if (jmethodID method = env->GetMethodID(clazz, name, signature)) {
            if (ret == Ret::Bool)
                *result = env->CallBooleanMethod(activity, method) == JNI_TRUE ? 1 : 0;
            else if (ret == Ret::Int)
                *result = env->CallIntMethod(activity, method);
            else
                env->CallVoidMethod(activity, method);
            ok = true;
        }
        env->DeleteLocalRef(clazz);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        ok = false;
    }
    env->DeleteLocalRef(activity);
    return ok;
}

std::mutex g_permission_mutex;
bool g_permission_requested = false; // the prompt was shown (or is being shown) for this capture attempt
bool g_permission_in_flight = false; // the prompt is on screen: no second one may be raised
bool g_permission_denied = false;

} // namespace

int camera_permission_state() {
    int granted = 1;
    // Without an Activity (no UI to ask with) the platform is left to decide when the device is opened.
    if (!call_activity("hasCameraPermission", Ret::Bool, &granted))
        return 1;
    if (granted)
        return 1;
    bool request = false;
    {
        const std::lock_guard lock(g_permission_mutex);
        if (g_permission_denied)
            return -1;
        if (!g_permission_requested) {
            g_permission_requested = g_permission_in_flight = request = true;
        }
    }
    if (request)
        call_activity("requestCameraPermission", Ret::Void, nullptr);
    return 0;
}

void reset_camera_permission() {
    const std::lock_guard lock(g_permission_mutex);
    if (g_permission_in_flight)
        return;
    g_permission_requested = false;
    g_permission_denied = false;
}

void camera_permission_result(bool granted) {
    const std::lock_guard lock(g_permission_mutex);
    g_permission_in_flight = false;
    g_permission_denied = !granted;
}

int display_rotation_degrees() {
    int surface_rotation = -1;
    if (!call_activity("getNativeDisplayRotation", Ret::Int, &surface_rotation) || surface_rotation < 0 || surface_rotation > 3)
        return -1;
    return surface_rotation * 90;
}

// ---- Enumeration -------------------------------------------------------------------------------

namespace {

struct ManagerDeleter {
    void operator()(ACameraManager *m) const { ACameraManager_delete(m); }
};
struct MetadataDeleter {
    void operator()(ACameraMetadata *m) const { ACameraMetadata_free(m); }
};
using ManagerPtr = std::unique_ptr<ACameraManager, ManagerDeleter>;
using MetadataPtr = std::unique_ptr<ACameraMetadata, MetadataDeleter>;

bool read_device(ACameraManager *manager, const char *id, DeviceInfo &info) {
    ACameraMetadata *raw = nullptr;
    // Fails for LEGACY level cameras that the NDK cannot reach; those are not offered.
    if (ACameraManager_getCameraCharacteristics(manager, id, &raw) != ACAMERA_OK || !raw)
        return false;
    const MetadataPtr metadata(raw);

    ACameraMetadata_const_entry configs;
    if (ACameraMetadata_getConstEntry(metadata.get(), ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS, &configs) != ACAMERA_OK)
        return false;
    ACameraMetadata_const_entry durations{};
    if (ACameraMetadata_getConstEntry(metadata.get(), ACAMERA_SCALER_AVAILABLE_MIN_FRAME_DURATIONS, &durations) != ACAMERA_OK)
        durations = {}; // capture still works; the rate is then a nominal 30 FPS

    std::string vendor;
    ACameraMetadata_const_entry version;
    if (ACameraMetadata_getConstEntry(metadata.get(), ACAMERA_INFO_VERSION, &version) == ACAMERA_OK && version.count > 0 && version.data.u8)
        vendor.assign(reinterpret_cast<const char *>(version.data.u8), strnlen(reinterpret_cast<const char *>(version.data.u8), version.count));

    ACameraMetadata_const_entry orientation;
    if (ACameraMetadata_getConstEntry(metadata.get(), ACAMERA_SENSOR_ORIENTATION, &orientation) == ACAMERA_OK && orientation.count > 0 && orientation.data.i32)
        info.sensor_orientation = orientation.data.i32[0];

    ACameraMetadata_const_entry facing;
    if (ACameraMetadata_getConstEntry(metadata.get(), ACAMERA_LENS_FACING, &facing) == ACAMERA_OK && facing.count > 0) {
        info.lens_facing = facing.data.u8[0];
        if (vendor.empty() && facing.data.u8[0] == ACAMERA_LENS_FACING_FRONT)
            vendor = "Front-facing camera";
        else if (vendor.empty() && facing.data.u8[0] == ACAMERA_LENS_FACING_BACK)
            vendor = "Back-facing camera";
    }
    if (vendor.empty())
        vendor = "Generic camera";
    // The vendor string describes an implementation, not a sensor: the stable Camera2 id makes the name unique.
    info.id = id;
    info.name = vendor + " [" + id + "]";

    for (uint32_t i = 0; i + 3 < configs.count; i += 4) {
        const int32_t *c = configs.data.i32 + i;
        if (c[0] != AIMAGE_FORMAT_YUV_420_888 || c[3] == ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS_INPUT || c[1] <= 0 || c[2] <= 0)
            continue;
        CaptureMode mode;
        mode.width = c[1];
        mode.height = c[2];
        for (uint32_t j = 0; j + 3 < durations.count; j += 4) {
            const int64_t *d = durations.data.i64 + j;
            if (d[3] > 0 && d[3] <= INT32_MAX && d[0] == c[0] && d[1] == c[1] && d[2] == c[2]) {
                mode.fps_num = 1000000000;
                mode.fps_den = static_cast<int>(d[3]);
                break;
            }
        }
        info.modes.push_back(mode);
    }
    return !info.modes.empty();
}

} // namespace

std::vector<DeviceInfo> list_devices() {
    std::vector<DeviceInfo> devices;
    const ManagerPtr manager(ACameraManager_create());
    if (!manager)
        return devices;
    ACameraIdList *list = nullptr;
    if (ACameraManager_getCameraIdList(manager.get(), &list) != ACAMERA_OK || !list)
        return devices;
    for (int i = 0; i < list->numCameras; ++i) {
        DeviceInfo info;
        if (read_device(manager.get(), list->cameraIds[i], info))
            devices.push_back(std::move(info));
    }
    ACameraManager_deleteCameraIdList(list);
    return devices;
}

// ---- Capture -----------------------------------------------------------------------------------

namespace {

// Shared with the NDK callbacks, which run on a camera thread. Freed only after the device is closed.
struct DeviceState {
    std::atomic<bool> disconnected{ false };
};

void on_disconnected(void *context, ACameraDevice *) {
    static_cast<DeviceState *>(context)->disconnected = true;
}

void on_error(void *context, ACameraDevice *, int) {
    static_cast<DeviceState *>(context)->disconnected = true;
}

void on_session_state(void *, ACameraCaptureSession *) {}

// The dataspace of an image tells the matrix and range the sensor pipeline produced. API 34 has it per
// image; older releases only expose it on the window. Anything unspecified keeps the mode's default
// (BT.601 limited range, what Camera2 documents for YUV_420_888).
YuvStd standard_of(int32_t dataspace) {
    const int standard = dataspace & ADATASPACE_STANDARD_MASK;
    const int range = dataspace & ADATASPACE_RANGE_MASK;
    if (range != ADATASPACE_RANGE_FULL && range != ADATASPACE_RANGE_LIMITED)
        return YuvStd::Bt601Limited;
    const bool full = range == ADATASPACE_RANGE_FULL;
    if (standard == ADATASPACE_STANDARD_BT601_625 || standard == ADATASPACE_STANDARD_BT601_525)
        return full ? YuvStd::Bt601Full : YuvStd::Bt601Limited;
    if (standard == ADATASPACE_STANDARD_BT709)
        return full ? YuvStd::Bt709Full : YuvStd::Bt709Limited;
    return YuvStd::Bt601Limited;
}

using GetImageDataSpace = media_status_t (*)(const AImage *, int32_t *);

GetImageDataSpace image_dataspace_getter() {
    static const GetImageDataSpace fn = reinterpret_cast<GetImageDataSpace>(dlsym(RTLD_DEFAULT, "AImage_getDataSpace"));
    return fn;
}

} // namespace

struct Capture::Impl {
    DeviceState *state = nullptr;
    ACameraManager *manager = nullptr;
    ACameraDevice *device = nullptr;
    AImageReader *reader = nullptr;
    ANativeWindow *window = nullptr; // owned by the reader
    ACaptureSessionOutputContainer *container = nullptr;
    ACaptureSessionOutput *output = nullptr;
    ACameraOutputTarget *target = nullptr;
    ACaptureRequest *request = nullptr;
    ACameraCaptureSession *session = nullptr;

    ~Impl() {
        if (session)
            ACameraCaptureSession_close(session);
        if (request)
            ACaptureRequest_free(request);
        if (target)
            ACameraOutputTarget_free(target);
        if (container)
            ACaptureSessionOutputContainer_free(container);
        if (output)
            ACaptureSessionOutput_free(output);
        if (reader)
            AImageReader_delete(reader); // also releases the window
        if (device)
            ACameraDevice_close(device);
        if (manager)
            ACameraManager_delete(manager);
        delete state;
    }
};

Capture::Capture(std::unique_ptr<Impl> i)
    : impl(std::move(i)) {}
Capture::~Capture() = default;

std::unique_ptr<Capture> Capture::open(const std::string &camera_id, const CaptureMode &mode) {
    auto impl = std::make_unique<Impl>();
    impl->state = new DeviceState();
    impl->manager = ACameraManager_create();
    if (!impl->manager) {
        LOG_ERROR("Camera: could not create the camera manager");
        return nullptr;
    }
    ACameraDevice_StateCallbacks device_callbacks{};
    device_callbacks.context = impl->state;
    device_callbacks.onDisconnected = on_disconnected;
    device_callbacks.onError = on_error;
    ACameraCaptureSession_stateCallbacks session_callbacks{};
    session_callbacks.context = impl->state;
    session_callbacks.onClosed = on_session_state;
    session_callbacks.onReady = on_session_state;
    session_callbacks.onActive = on_session_state;

    camera_status_t status = ACameraManager_openCamera(impl->manager, camera_id.c_str(), &device_callbacks, &impl->device);
    media_status_t media = AMEDIA_OK;
    const char *failed = nullptr;
    if (status != ACAMERA_OK) {
        failed = "ACameraManager_openCamera";
    } else if ((media = AImageReader_new(mode.width, mode.height, AIMAGE_FORMAT_YUV_420_888, 10, &impl->reader)) != AMEDIA_OK) {
        failed = "AImageReader_new";
    } else if ((media = AImageReader_getWindow(impl->reader, &impl->window)) != AMEDIA_OK) {
        failed = "AImageReader_getWindow";
    } else if ((status = ACaptureSessionOutput_create(impl->window, &impl->output)) != ACAMERA_OK) {
        failed = "ACaptureSessionOutput_create";
    } else if ((status = ACaptureSessionOutputContainer_create(&impl->container)) != ACAMERA_OK) {
        failed = "ACaptureSessionOutputContainer_create";
    } else if ((status = ACaptureSessionOutputContainer_add(impl->container, impl->output)) != ACAMERA_OK) {
        failed = "ACaptureSessionOutputContainer_add";
    } else if ((status = ACameraOutputTarget_create(impl->window, &impl->target)) != ACAMERA_OK) {
        failed = "ACameraOutputTarget_create";
    } else if ((status = ACameraDevice_createCaptureRequest(impl->device, TEMPLATE_RECORD, &impl->request)) != ACAMERA_OK) {
        failed = "ACameraDevice_createCaptureRequest";
    } else if ((status = ACaptureRequest_addTarget(impl->request, impl->target)) != ACAMERA_OK) {
        failed = "ACaptureRequest_addTarget";
    } else if ((status = ACameraDevice_createCaptureSession(impl->device, impl->container, &session_callbacks, &impl->session)) != ACAMERA_OK) {
        failed = "ACameraDevice_createCaptureSession";
    } else if ((status = ACameraCaptureSession_setRepeatingRequest(impl->session, nullptr, 1, &impl->request, nullptr)) != ACAMERA_OK) {
        failed = "ACameraCaptureSession_setRepeatingRequest";
    }
    if (failed) {
        LOG_ERROR("Camera: {} failed (camera status {}, media status {})", failed, static_cast<int>(status), static_cast<int>(media));
        return nullptr;
    }
    return std::unique_ptr<Capture>(new Capture(std::move(impl)));
}

bool Capture::disconnected() const {
    return impl->state->disconnected.load();
}

Capture::Result Capture::acquire_latest(const FrameFn &fn) {
    AImage *image = nullptr;
    const media_status_t status = AImageReader_acquireLatestImage(impl->reader, &image);
    if (status == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE)
        return Result::None;
    if (status != AMEDIA_OK || !image) {
        impl->state->disconnected = true;
        LOG_ERROR("Camera: AImageReader_acquireLatestImage failed ({})", static_cast<int>(status));
        return Result::Error;
    }

    int32_t width = 0, height = 0;
    int64_t timestamp = 0;
    AImage_getWidth(image, &width);
    AImage_getHeight(image, &height);
    if (AImage_getTimestamp(image, &timestamp) != AMEDIA_OK)
        timestamp = 0;

    uint8_t *data[3] = {};
    int length[3] = {};
    int32_t row_stride[3] = {}, pixel_stride[3] = {};
    bool valid = (width & 1) == 0 && (height & 1) == 0;
    for (int i = 0; i < 3 && valid; ++i) {
        valid = AImage_getPlaneData(image, i, &data[i], &length[i]) == AMEDIA_OK
            && AImage_getPlaneRowStride(image, i, &row_stride[i]) == AMEDIA_OK
            && AImage_getPlanePixelStride(image, i, &pixel_stride[i]) == AMEDIA_OK
            && data[i] && yuv_plane_fits(length[i], row_stride[i], pixel_stride[i], i ? width / 2 : width, i ? height / 2 : height);
    }
    valid = valid && pixel_stride[0] == 1; // luma is always tightly packed
    if (!valid) {
        AImage_delete(image);
        impl->state->disconnected = true;
        LOG_ERROR("Camera: invalid YUV_420_888 plane layout ({}x{})", width, height);
        return Result::Error;
    }

    int32_t dataspace = 0;
    if (const auto getter = image_dataspace_getter(); !getter || getter(image, &dataspace) != AMEDIA_OK || dataspace <= 0)
        dataspace = impl->window ? ANativeWindow_getBuffersDataSpace(impl->window) : 0;

    Yuv420View view;
    view.y = data[0];
    view.u = data[1];
    view.v = data[2];
    view.y_stride = row_stride[0];
    view.u_stride = row_stride[1];
    view.v_stride = row_stride[2];
    view.u_pixel_stride = pixel_stride[1];
    view.v_pixel_stride = pixel_stride[2];
    view.w = width;
    view.h = height;
    fn(view, standard_of(dataspace > 0 ? dataspace : 0), static_cast<uint64_t>(timestamp));
    AImage_delete(image);
    return Result::Frame;
}

} // namespace ecv_camera

#else // !__ANDROID__

namespace ecv_camera {

std::vector<DeviceInfo> list_devices() { return {}; }
int camera_permission_state() { return 1; }
void reset_camera_permission() {}
void camera_permission_result(bool) {}
int display_rotation_degrees() { return -1; }

struct Capture::Impl {};
Capture::Capture(std::unique_ptr<Impl> i)
    : impl(std::move(i)) {}
Capture::~Capture() = default;
std::unique_ptr<Capture> Capture::open(const std::string &, const CaptureMode &) { return nullptr; }
bool Capture::disconnected() const { return true; }
Capture::Result Capture::acquire_latest(const FrameFn &) { return Result::Error; }

} // namespace ecv_camera

#endif
