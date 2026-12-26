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

#include "config/state.h"

#include <array>
#include <atomic>
#include <cstdarg>
#include <memory>
#include <mutex>
#include <string_view>
#include <camera/camera.h>
#include <camera/capture.h>
#include <camera/state.h>
#include <camera/frame_copy.h>
#include <camera/frame_pipeline.h>
#include <rtc/rtc.h>
#include <stb_image.h>
#include <util/log.h>

#include <util/host_clock.h>

#if defined(__ANDROID__) && !defined(NDEBUG)
#include <android/log.h>

void ecv_camera_diag_log(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    __android_log_vprint(ANDROID_LOG_INFO, "ECV/CAMERA", fmt, args);
    va_end(args);
}

static int ECV_CameraDiagStats(const unsigned char *data, size_t length, int width, int height, int row_stride, int pixel_stride, unsigned long long out[6])
{
    if (!data || !out || !length || width <= 0 || height <= 0 || row_stride <= 0 || pixel_stride <= 0)
        return 0;
    if ((size_t)(width - 1) > (length - 1) / (size_t)pixel_stride)
        return 0;
    const size_t row_bytes = (size_t)(width - 1) * pixel_stride + 1;
    if (row_bytes > (size_t)row_stride || (size_t)(height - 1) > (length - row_bytes) / (size_t)row_stride)
        return 0;
    unsigned int hash = 2166136261u;
    unsigned long long lo = 255, hi = 0, sum = 0, count = 0, nonzero = 0;
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            const unsigned int value = data[(size_t)row * row_stride + (size_t)col * pixel_stride];
            if (value < lo) lo = value;
            if (value > hi) hi = value;
            sum += value; ++count; nonzero += value != 0;
            hash = (hash ^ value) * 16777619u;
        }
    }
    out[0] = lo; out[1] = hi; out[2] = sum; out[3] = count; out[4] = nonzero; out[5] = hash;
    return 1;
}

static void ecv_camera_diag_plane(const char *stage, unsigned int ordinal, int plane,
    const unsigned char *data, size_t capacity, int width, int height, int stride, int pixel_stride = 1) {
    unsigned long long stats[6];
    if (ECV_CameraDiagStats(data, capacity, width, height, stride, pixel_stride, stats))
        ecv_camera_diag_log("ECV_CAMERA_DIAG %s frame=%u plane=%d stride=%d min=%llu max=%llu mean=%llu nonzero=%llu count=%llu checksum=%llx", stage, ordinal, plane, stride, stats[0], stats[1], stats[2] / stats[3], stats[4], stats[3], stats[5]);
    else ecv_camera_diag_log("ECV_CAMERA_DIAG %s frame=%u plane=%d aggregate rejected capacity=%llu size=%dx%d stride=%d pixel=%d", stage, ordinal, plane, (unsigned long long)capacity, width, height, stride, pixel_stride);
}

static void ecv_camera_diag_frame(const char *stage, unsigned int ordinal, const ecv_camera::GuestFrame *frame, ecv_camera::GuestKind kind) {
    if (!frame) { ecv_camera_diag_log("ECV_CAMERA_DIAG %s frame=%u no frame", stage, ordinal); return; }
    ecv_camera_diag_log("ECV_CAMERA_DIAG %s frame=%u kind=%d size=%dx%d pitch=%d", stage, ordinal, static_cast<int>(kind), frame->w, frame->h, frame->pitch);
    const unsigned char *pixels = frame->data.data();
    if (kind == ecv_camera::GuestKind::Argb || kind == ecv_camera::GuestKind::Abgr)
        ecv_camera_diag_plane(stage, ordinal, 0, pixels, frame->data.size(), frame->w * 4, frame->h, frame->pitch);
    else if (kind == ecv_camera::GuestKind::Yuy2)
        ecv_camera_diag_plane(stage, ordinal, 0, pixels, frame->data.size(), frame->w * 2, frame->h, frame->pitch);
    else
        ecv_camera_diag_plane(stage, ordinal, 0, pixels, static_cast<size_t>(frame->pitch) * frame->h, frame->w, frame->h, frame->pitch);
}
#endif

struct stbi_deleter {
    void operator()(stbi_uc *d) const { stbi_image_free(d); }
};

using stbi_uc_ptr = std::unique_ptr<stbi_uc, stbi_deleter>;

class Camera::CameraImpl {
public:
#if defined(__ANDROID__) && !defined(NDEBUG)
    unsigned int diag_frames = 0;
#endif
    // Host sensor chosen for a WebCamera source. The device itself is opened lazily on the guest thread
    // once the CAMERA permission is granted (read()/is_active()).
    bool web_selected = false;
    std::string device_id; // Camera2 id
    ecv_camera::CaptureMode capture_mode;
    std::unique_ptr<ecv_camera::Capture> capture;
    bool capture_failed = false; // the permission was granted but the device could not be set up
    bool have_timestamp_base = false; // first frame of this capture: camera clock -> host clock
    uint64_t base_camera_ns = 0;
    uint64_t base_host_ns = 0;
    // Host suspend (menu pause / background). Flipped from the UI thread without taking frame_mutex.
    std::atomic<bool> suspended{ false };
    // Set when the camera must be (re)opened; the guest thread does it lazily in read()/is_active().
    std::atomic<bool> needs_reopen{ false };
    int sensor_orientation = 0; // degrees, Android CameraCharacteristics.SENSOR_ORIENTATION
    int lens_facing = -1; // Android LENS_FACING: 0 front, 1 back, 2 external, -1 unknown
    ecv_camera::AttributeStore attrs;
    // Static source (image / solid colour) before the attribute adjustments; frame is derived from it.
    // Pixels are sRGB (BT.709 primaries) ARGB.
    std::unique_ptr<ecv_camera::Argb> static_source;
    std::unique_ptr<ecv_camera::GuestFrame> frame;
    ecv_camera::GuestKind format = ecv_camera::GuestKind::Argb;
    bool limited_range = false; // BT.601 limited range for the YUV guest formats
    ecv_camera::Scratch scratch;
    std::mutex frame_mutex;

    void close_web_camera() {
        capture.reset();
        web_selected = false;
        capture_failed = false;
        have_timestamp_base = false;
    }
};

Camera::Camera()
    : pImpl(std::make_unique<CameraImpl>()) {}
Camera::~Camera() = default;

// A camera id is either the full device name or the bare Android Camera2 id, which the
// device names carry as " [<id>]" suffix.
static bool camera_id_matches(const char *name, const std::string &id) {
    if (!name || id.empty()) return false;
    if (id == name) return true;
    const std::string_view n(name);
    const std::string suffix = " [" + id + "]";
    return n.size() >= suffix.size() && n.substr(n.size() - suffix.size()) == suffix;
}

static bool init_web_camera(Camera *self) {
    const auto devices = ecv_camera::list_devices();
    const ecv_camera::DeviceInfo *device = nullptr;
    for (const auto &candidate : devices) {
        if (camera_id_matches(candidate.name.c_str(), self->id)) {
            if (device) {
                LOG_ERROR("Ambiguous camera name '{}'; refusing to select a different sensor", self->id);
                return false;
            }
            device = &candidate;
        }
    }
    if (!device) {
        LOG_WARN_ONCE("Web camera with id '{}' not found.", self->id);
        return false;
    }
    uint16_t framerate_numerator = self->info.framerate;
    uint16_t framerate_denominator = 1;
    if (self->info.framerate == SCE_CAMERA_FRAMERATE_3_FPS) {
        framerate_numerator = 375;
        framerate_denominator = 100;
    } else if (self->info.framerate == SCE_CAMERA_FRAMERATE_7_FPS) {
        framerate_numerator = 75;
        framerate_denominator = 10;
    }
    self->frame_interval_us = 1000000ULL * framerate_denominator / framerate_numerator;
    // Open an exact native mode nearest the guest's size and rate; the guest resizing and range conversion
    // is done explicitly in the frame pipeline.
    ecv_camera::CaptureMode capture_mode{ self->info.width, self->info.height, framerate_numerator, framerate_denominator };
    int64_t best_score = INT64_MAX;
    for (const auto &mode : device->modes) {
        LOG_INFO("Camera '{}' supports {}x{} YUV_420_888 {}/{} FPS", self->id, mode.width, mode.height, mode.fps_num, mode.fps_den);
        const int64_t size_distance = std::abs(mode.width - self->info.width) + std::abs(mode.height - self->info.height);
        const int64_t fps_distance = mode.fps_den > 0
            ? std::abs(int64_t(mode.fps_num) * framerate_denominator - int64_t(framerate_numerator) * mode.fps_den) / mode.fps_den : 1000;
        const int64_t score = size_distance * 1000000 + fps_distance;
        if (score < best_score) { best_score = score; capture_mode = mode; }
    }
    auto &impl = *self->pImpl;
    impl.device_id = device->id;
    impl.capture_mode = capture_mode;
    impl.sensor_orientation = device->sensor_orientation;
    impl.lens_facing = device->lens_facing;
    impl.web_selected = true;
    impl.capture_failed = false;
    impl.have_timestamp_base = false;
    // A new capture asks for the permission right away; the Activity shows the prompt once per session.
    ecv_camera::reset_camera_permission();
    ecv_camera::camera_permission_state();
    return true;
}

// Clockwise rotation that makes a raw sensor frame upright for the current display rotation
// (Android camera2 recipe). The Emulator activity is sensorLandscape, so this is normally 0 or 180.
// The front camera is deliberately NOT mirrored: real Vita hardware delivers an unmirrored image
// and games mirror it themselves through the Reverse attribute (applied in ecv_camera_copy).
static int camera_frame_rotation(const Camera *self) {
#ifdef __ANDROID__
    if (self->pImpl->lens_facing < 0) return 0;
    const int display_rotation = ecv_camera::display_rotation_degrees();
    if (display_rotation < 0) return 0;
    const int sign = self->pImpl->lens_facing == 0 ? 1 : -1; // front: +, back/external: -
    return (self->pImpl->sensor_orientation + sign * display_rotation + 720) % 360;
#else
    (void)self;
    return 0;
#endif
}

static ecv_camera::RenderPlan render_plan(const Camera *self, int rotation_cw) {
    ecv_camera::RenderPlan plan;
    plan.width = self->info.width;
    plan.height = self->info.height;
    plan.kind = self->pImpl->format;
    plan.limited = self->pImpl->limited_range;
    plan.rotation_cw = rotation_cw;
    plan.zoom_x10 = self->pImpl->attrs.get(CameraAttributes::Zoom);
    plan.adjust = ecv_camera::adjust_from(self->pImpl->attrs);
    return plan;
}

static bool convert_camera_frame(Camera *self, const ecv_camera::Yuv420View &view, ecv_camera::YuvStd standard) {
    auto &impl = *self->pImpl;
    if (!impl.frame)
        impl.frame = std::make_unique<ecv_camera::GuestFrame>();
    if (!ecv_camera::render_yuv_frame(view, standard, render_plan(self, camera_frame_rotation(self)), impl.scratch, *impl.frame)) {
        impl.frame.reset();
        return false;
    }
    return true;
}

// Builds the guest-format frame of a static source (image / solid colour) with the current zoom and
// tone attributes. The source is kept so a later attribute change can re-render it.
static bool render_static_frame(Camera *self) {
    auto &impl = *self->pImpl;
    if (!impl.static_source)
        return false;
    auto out = std::make_unique<ecv_camera::GuestFrame>();
    if (!ecv_camera::render_guest_frame(*impl.static_source, ecv_camera::Primaries::Bt709, render_plan(self, 0), impl.scratch, *out)) {
        LOG_ERROR("Failed to render the static camera frame");
        return false;
    }
    impl.frame = std::move(out);
    return true;
}

static bool init_image(Camera *self) {
    FILE *f = FOPEN(fs_utils::utf8_to_path(self->image).c_str(), "rb");
    if (!f) {
        LOG_ERROR("Failed to open camera image file: {} Error: {}", self->image, strerror(errno));
        return false;
    }

    int32_t width = 0, height = 0;
    stbi_uc_ptr data(stbi_load_from_file(f, &width, &height, nullptr, STBI_rgb));
    fclose(f);
    if (!data) {
        LOG_ERROR("Failed to load camera image from {}: {}", self->image, stbi_failure_reason());
        return false;
    }

    // Keep an owning ARGB copy as the static source. The centre crop to the requested aspect ratio, the
    // scaling and the format conversion happen in render_static_frame().
    auto source = std::make_unique<ecv_camera::Argb>();
    source->reset(width, height);
    const stbi_uc *rgb = data.get();
    for (uint32_t &px : source->px) {
        px = 0xFF000000u | (uint32_t(rgb[0]) << 16) | (uint32_t(rgb[1]) << 8) | rgb[2];
        rgb += 3;
    }
    self->pImpl->static_source = std::move(source);
    if (!render_static_frame(self)) {
        self->pImpl->static_source.reset();
        return false;
    }
    return true;
}

static bool init_solid_color(Camera *self, uint32_t color) {
    if (self->info.width <= 0 || self->info.height <= 0) {
        LOG_ERROR("Failed to create the surface for a solid color: invalid size {}x{}", self->info.width, self->info.height);
        return false;
    }
    auto source = std::make_unique<ecv_camera::Argb>();
    source->reset(self->info.width, self->info.height);
    std::fill(source->px.begin(), source->px.end(), color);
    self->pImpl->static_source = std::move(source);
    if (!render_static_frame(self)) {
        self->pImpl->static_source.reset();
        return false;
    }
    return true;
}

// The one fallback every failed source ends in (no host camera, camera permission denied, missing or
// unreadable image): a working camera that delivers an opaque black frame, never an error to the guest.
static bool init_dark_frame(Camera *self) {
    self->pImpl->close_web_camera();
    self->pImpl->frame.reset();
    self->pImpl->static_source.reset();
    return init_solid_color(self, ecv_camera::kDarkFrameColor);
}

static bool refresh_camera_image(Camera *self) {
    self->pImpl->close_web_camera();
    self->pImpl->frame.reset();
    self->pImpl->static_source.reset();
    switch (self->type) {
    case CameraType::WebCamera:
        if (init_web_camera(self))
            return true;
        // A real Vita always has both cameras. When the host has no usable camera for this side
        // (e.g. handhelds without one), feed a dark frame instead of failing every open and
        // retry: the game sees a working, dark camera.
        LOG_WARN_ONCE("No host camera available for '{}'; using a dark frame", self->id);
        return init_dark_frame(self);
    case CameraType::Image:
        if (init_image(self))
            return true;
        LOG_WARN_ONCE("Camera image '{}' is missing or unreadable; using a dark frame", self->image);
        return init_dark_frame(self);
    case CameraType::SolidColor: return init_solid_color(self, self->color);
    }
    return false;
}

int Camera::get_attribute(CameraAttributes attribute) {
    const std::lock_guard lock(pImpl->frame_mutex);
    return pImpl->attrs.get(attribute);
}

int Camera::set_attribute(CameraAttributes attribute, int value) {
    const std::lock_guard lock(pImpl->frame_mutex);
    switch (pImpl->attrs.set(attribute, value)) {
    case ecv_camera::AttrStatus::BadValue: return SCE_CAMERA_ERROR_PARAM;
    case ecv_camera::AttrStatus::Unknown: return SCE_CAMERA_ERROR_ATTRIBUTE_UNKNOWN;
    case ecv_camera::AttrStatus::Ok: break;
    }
    // Zoom and tone attributes change the pixels: re-render a static source now; live frames pick the
    // new values up in convert_camera_frame(). Everything else is stored and reported back (a virtual
    // camera has no sensor control to drive).
    if (ecv_camera::AttributeStore::affects_pixels(attribute) && pImpl->static_source && is_started
        && !pImpl->suspended)
        render_static_frame(this);
    return 0;
}

int Camera::open(SceCameraInfo *info, uint64_t base_tick, uint64_t start_tick) {
    const std::lock_guard lock(pImpl->frame_mutex);
    if (info->format == SCE_CAMERA_FORMAT_RAW8)
        return SCE_CAMERA_ERROR_FORMAT_UNKNOWN;
    tick_diff_us = rtc_get_ticks(base_tick) - start_tick - (host_clock::ticks_ns() / host_clock::ns_per_us);
    this->is_opened = true;
    this->is_started = false;
    this->frame_idx = 0;
    this->last_frame_timestamp_us = 0;
    this->next_frame_timestamp_us = 0;
    pImpl->attrs.reset();
    pImpl->suspended = ecv_camera_host_suspended();
    pImpl->needs_reopen = false;
    this->info = {};
    memcpy(&(this->info), info, std::min<size_t>(sizeof(SceCameraInfo), info->size));
    switch (this->info.format) {
    case SCE_CAMERA_FORMAT_YUV420_PLANE: // YUV 4:2:0 planar
        this->pImpl->format = ecv_camera::GuestKind::Yv12;
        this->pImpl->limited_range = false;
        break;
    case SCE_CAMERA_FORMAT_YUV422_PLANE: // YUV 4:2:2 planar
        this->pImpl->format = ecv_camera::GuestKind::Yuy2; // packed here, frame_copy unpacks it to the planar layout
        this->pImpl->limited_range = false;
        break;
    case SCE_CAMERA_FORMAT_YUV422_PACKED: // YUV 4:2:2 packed
        this->pImpl->format = ecv_camera::GuestKind::Yuy2;
        this->pImpl->limited_range = false;
        break;
    case SCE_CAMERA_FORMAT_ARGB: // ARGB format
        this->pImpl->format = ecv_camera::GuestKind::Argb;
        this->pImpl->limited_range = false;
        break;
    case SCE_CAMERA_FORMAT_ABGR: // ABGR format
        this->pImpl->format = ecv_camera::GuestKind::Abgr;
        this->pImpl->limited_range = false;
        break;
    case SCE_CAMERA_FORMAT_RAW8: // unsupported, use default
    default:
        this->pImpl->format = ecv_camera::GuestKind::Argb;
        this->pImpl->limited_range = false;
    }

    if (this->info.range == SCE_CAMERA_DATA_RANGE_BT601 && this->info.format <= SCE_CAMERA_FORMAT_YUV420_PLANE) {
        this->pImpl->limited_range = true;
    }

    return 0;
}

int Camera::start() {
    const std::lock_guard lock(pImpl->frame_mutex);
    if (pImpl->suspended)
        return SCE_CAMERA_ERROR_NOT_ACTIVE;
    const uint64_t numerator = info.framerate == SCE_CAMERA_FRAMERATE_3_FPS ? 375
        : info.framerate == SCE_CAMERA_FRAMERATE_7_FPS ? 750 : info.framerate * 100;
    frame_interval_us = 1000000ULL * 100 / numerator;
    if (!refresh_camera_image(this))
        return SCE_CAMERA_ERROR_NOT_MOUNTED;
    pImpl->needs_reopen = false;
    is_started = true; // A capture request; IsActive stays zero while permission is pending.
    frame_idx = 0;
    last_frame_timestamp_us = 0;
    next_frame_timestamp_us = 0;
    return 0;
}

static bool camera_disconnected(Camera *self) {
    return self->pImpl->web_selected && (self->pImpl->capture_failed
        || (self->pImpl->capture && self->pImpl->capture->disconnected()));
}

// Permission state of the selected host camera: 1 granted (the device is open), 0 pending, -1 denied.
// Opens the device the first time the permission is granted. Caller holds frame_mutex.
static int web_camera_permission(Camera *self) {
    auto &impl = *self->pImpl;
    if (impl.capture || impl.capture_failed)
        return 1;
    const int permission = ecv_camera::camera_permission_state();
    if (permission <= 0)
        return permission;
    impl.capture = ecv_camera::Capture::open(impl.device_id, impl.capture_mode);
    if (!impl.capture) {
        // Setup failed after the permission was given: the camera counts as disconnected.
        impl.capture_failed = true;
        LOG_ERROR("Failed to open camera '{}'", self->id);
    }
    return 1;
}

// Re-opens the source after a host suspend. Runs on the guest thread (read / is_active) so the UI thread
// that flips the suspend flag never opens a camera. Caller holds frame_mutex.
static void resume_source_if_needed(Camera *self) {
    if (!self->pImpl->needs_reopen.load() || self->pImpl->suspended.load() || !self->is_started)
        return;
    self->pImpl->needs_reopen = false;
    if (!refresh_camera_image(self))
        LOG_WARN("Could not resume camera '{}'", self->id);
}

int Camera::is_active() {
    const std::lock_guard lock(pImpl->frame_mutex);
    if (!is_started || pImpl->suspended) return 0;
    resume_source_if_needed(this);
    // Solid/Image sources, and a real camera that fell back to a dark frame (no host camera).
    if (type != CameraType::WebCamera || !pImpl->web_selected) return pImpl->frame ? 1 : 0;
    if (camera_disconnected(this)) return 0;
    const int permission = web_camera_permission(this);
    if (permission < 0) {
        // Denied: behave exactly like a device without a camera (dark frame), not like a broken one.
        LOG_WARN_ONCE("Camera permission denied for '{}'; using a dark frame", id);
        return init_dark_frame(this) ? 1 : 0;
    }
    if (camera_disconnected(this)) return 0;
    return permission > 0 ? 1 : 0;
}

int Camera::read(SceCameraRead *read, void *pIBase, void *pUBase, void *pVBase, SceSize sizeIBase, SceSize sizeUBase, SceSize sizeVBase) {
    std::unique_lock lock(pImpl->frame_mutex);
    read->frame = frame_idx;
    read->timestamp = last_frame_timestamp_us;
    read->status = SCE_CAMERA_STATUS_IS_NOT_ACTIVE;
    if (!is_started) return SCE_CAMERA_ERROR_NOT_START;
    if (pImpl->suspended) {
        read->status = SCE_CAMERA_STATUS_IS_FORCED_STOP;
        return SCE_CAMERA_ERROR_NOT_ACTIVE;
    }
    resume_source_if_needed(this);
    if (read->mode != SCE_CAMERA_READ_MODE_WAIT_NEXTFRAME_ON && read->mode != SCE_CAMERA_READ_MODE_WAIT_NEXTFRAME_OFF)
        return SCE_CAMERA_ERROR_PARAM;
    const auto deadline = host_clock::ticks_ns() + host_clock::ns_per_second;
    const auto now_us = host_clock::ticks_ns() / host_clock::ns_per_us;
    if (next_frame_timestamp_us && now_us < next_frame_timestamp_us) {
        if (read->mode == SCE_CAMERA_READ_MODE_WAIT_NEXTFRAME_OFF) {
            read->status = SCE_CAMERA_STATUS_IS_ALREADY_READ;
            return 0;
        }
        const auto delay_ns = (next_frame_timestamp_us - now_us) * host_clock::ns_per_us;
        lock.unlock();
        host_clock::delay_ns(delay_ns);
        lock.lock();
        if (!is_started) return SCE_CAMERA_ERROR_NOT_START;
        if (pImpl->suspended) return SCE_CAMERA_ERROR_NOT_ACTIVE;
    }
#if defined(__ANDROID__) && !defined(NDEBUG)
    unsigned int diag_frame = 0;
    bool diag_sample = false;
#endif
    uint64_t timestamp_ns = 0;
    uint64_t taken_us = 0;
    if (type == CameraType::WebCamera && (pImpl->web_selected || !pImpl->frame)) {
        for (;;) {
            if (!pImpl->web_selected || camera_disconnected(this))
                return SCE_CAMERA_ERROR_NOT_MOUNTED;
            const int permission = web_camera_permission(this);
            if (permission < 0) {
                // Denied: same outcome as "no camera" (a dark frame), not NOT_MOUNTED.
                LOG_WARN_ONCE("Camera permission denied for '{}'; using a dark frame", id);
                if (!init_dark_frame(this)) return SCE_CAMERA_ERROR_NOT_MOUNTED;
                timestamp_ns = host_clock::ticks_ns();
                taken_us = timestamp_ns / host_clock::ns_per_us;
                break;
            }
            if (permission == 0) {
                // the user is still being asked: to the game a camera that is waking up
                read->status = SCE_CAMERA_STATUS_IS_NOT_STABLE;
                return 0;
            }
            if (camera_disconnected(this))
                return SCE_CAMERA_ERROR_NOT_MOUNTED;
            // The newest queued image only: older ones are dropped, a read returns a genuinely new frame.
            bool converted = true;
            taken_us = host_clock::ticks_ns() / host_clock::ns_per_us;
            const auto result = pImpl->capture->acquire_latest(
                [&](const ecv_camera::Yuv420View &view, ecv_camera::YuvStd standard, uint64_t camera_ns) {
                    // The camera clock is mapped onto the host clock at the first frame; later frames keep their spacing.
                    if (!pImpl->have_timestamp_base) {
                        pImpl->have_timestamp_base = true;
                        pImpl->base_camera_ns = camera_ns;
                        pImpl->base_host_ns = host_clock::ticks_ns();
                    }
                    timestamp_ns = camera_ns - pImpl->base_camera_ns + pImpl->base_host_ns;
#if defined(__ANDROID__) && !defined(NDEBUG)
                    diag_frame = pImpl->diag_frames < 121 ? ++pImpl->diag_frames : 121;
                    diag_sample = diag_frame <= 3 || diag_frame == 30 || diag_frame == 60 || diag_frame == 120;
                    if (diag_sample) ecv_camera_diag_log("ECV_CAMERA_DIAG acquired frame=%u size=%dx%d standard=%d timestamp=%llu", diag_frame, view.w, view.h, static_cast<int>(standard), (unsigned long long)camera_ns);
#endif
                    converted = convert_camera_frame(this, view, standard);
                });
            if (result == ecv_camera::Capture::Result::Frame) {
                if (camera_disconnected(this))
                    return SCE_CAMERA_ERROR_NOT_MOUNTED;
#if defined(__ANDROID__) && !defined(NDEBUG)
                if (diag_sample) ecv_camera_diag_frame("converted", diag_frame, pImpl->frame.get(), pImpl->format);
#endif
                if (!converted) return SCE_CAMERA_ERROR_FATAL;
                break;
            }
            switch (ecv_camera::without_new_frame(frame_idx != 0, read->mode == SCE_CAMERA_READ_MODE_WAIT_NEXTFRAME_ON,
                host_clock::ticks_ns() - (deadline - host_clock::ns_per_second), frame_interval_us * host_clock::ns_per_us, host_clock::ns_per_second)) {
            case ecv_camera::NoFrame::AlreadyRead:
                read->status = SCE_CAMERA_STATUS_IS_ALREADY_READ;
                return 0;
            case ecv_camera::NoFrame::WakingUp:
                read->status = SCE_CAMERA_STATUS_IS_NOT_STABLE;
                return 0;
            case ecv_camera::NoFrame::Timeout:
                return SCE_CAMERA_ERROR_TIMEOUT;
            case ecv_camera::NoFrame::Wait:
                break;
            }
            lock.unlock();
            host_clock::delay_ms(1);
            lock.lock();
            if (!is_started) return SCE_CAMERA_ERROR_NOT_START;
            if (pImpl->suspended) return SCE_CAMERA_ERROR_NOT_ACTIVE;
        }
    } else {
        // Explicit image/solid-color sources remain available; never fallback to them.
        const auto now = host_clock::ticks_ns() / host_clock::ns_per_us;
        if (next_frame_timestamp_us && now < next_frame_timestamp_us) {
            if (read->mode == SCE_CAMERA_READ_MODE_WAIT_NEXTFRAME_OFF) {
                read->status = SCE_CAMERA_STATUS_IS_ALREADY_READ;
                return 0;
            }
            const auto delay = next_frame_timestamp_us - now;
            lock.unlock();
            host_clock::delay_ns(delay * host_clock::ns_per_us);
            lock.lock();
            if (!is_started) return SCE_CAMERA_ERROR_NOT_START;
        }
        timestamp_ns = host_clock::ticks_ns();
        taken_us = timestamp_ns / host_clock::ns_per_us;
    }
    if (!pImpl->frame || pImpl->frame->w != info.width || pImpl->frame->h != info.height)
        return SCE_CAMERA_ERROR_FATAL;
    auto *frame = pImpl->frame.get();
    const bool copied = ecv_camera_copy(info.format, info.width, info.height, info.pitch, pImpl->attrs.get(CameraAttributes::Reverse),
        frame->data.data(), frame->pitch, frame->data.size(),
        static_cast<unsigned char *>(pIBase), sizeIBase, static_cast<unsigned char *>(pUBase), sizeUBase,
        static_cast<unsigned char *>(pVBase), sizeVBase);
#if defined(__ANDROID__) && !defined(NDEBUG)
    if (diag_sample) {
        ecv_camera_diag_log("ECV_CAMERA_DIAG guest copy frame=%u copied=%d format=%u size=%ux%u padding=%u capacity=%u/%u/%u", diag_frame, copied, (unsigned int)info.format, info.width, info.height, info.pitch, sizeIBase, sizeUBase, sizeVBase);
        if (copied) {
            const int bytes = info.format == SCE_CAMERA_FORMAT_ARGB || info.format == SCE_CAMERA_FORMAT_ABGR ? 4 : (info.format == SCE_CAMERA_FORMAT_YUV422_PACKED ? 2 : 1);
            ecv_camera_diag_plane("guest written", diag_frame, 0, static_cast<const unsigned char *>(pIBase), sizeIBase, info.width * bytes, info.height, info.width * bytes + info.pitch);
            if (info.format == SCE_CAMERA_FORMAT_YUV420_PLANE || info.format == SCE_CAMERA_FORMAT_YUV422_PLANE) {
                const int height = info.format == SCE_CAMERA_FORMAT_YUV420_PLANE ? info.height / 2 : info.height;
                const int pitch = (info.width + info.pitch + 1) / 2;
                ecv_camera_diag_plane("guest written", diag_frame, 1, static_cast<const unsigned char *>(pUBase), sizeUBase, info.width / 2, height, pitch);
                ecv_camera_diag_plane("guest written", diag_frame, 2, static_cast<const unsigned char *>(pVBase), sizeVBase, info.width / 2, height, pitch);
            }
        }
    }
#endif
    if (!copied) return SCE_CAMERA_ERROR_PARAM;
    last_frame_timestamp_us = timestamp_ns / host_clock::ns_per_us + tick_diff_us;
    next_frame_timestamp_us = ecv_camera::next_frame_due(next_frame_timestamp_us, taken_us, frame_interval_us);
    read->frame = ++frame_idx;
    read->timestamp = last_frame_timestamp_us;
    read->status = SCE_CAMERA_STATUS_IS_ACTIVE;
    read->exposure_time = 0; // Not reported by the host; do not fabricate sensor exposure.
    read->exposure_time_gap = 0;
    read->raw8_format = SCE_CAMERA_RAW8_FORMAT_UNKNOWN;
    return 0;
}

int Camera::close() {
    const std::lock_guard lock(pImpl->frame_mutex);
    is_started = false;
    is_opened = false;
    pImpl->needs_reopen = false;
    pImpl->frame.reset();
    pImpl->static_source.reset();
    pImpl->close_web_camera();
    last_frame_timestamp_us = next_frame_timestamp_us = 0;
    return 0;
}

int Camera::stop() {
    const std::lock_guard lock(pImpl->frame_mutex);
    is_started = false;
    pImpl->needs_reopen = false;
    pImpl->frame.reset();
    pImpl->static_source.reset();
    pImpl->close_web_camera();
    last_frame_timestamp_us = next_frame_timestamp_us = 0;
    return 0;
}

static std::atomic<bool> g_host_suspended{ false };

void ecv_camera_set_host_suspended(bool suspended) { g_host_suspended = suspended; }
bool ecv_camera_host_suspended() { return g_host_suspended.load(); }

// UI-thread entry. Suspending closes the host camera (the OS camera indicator must go off while the
// menu is open); resuming only raises a flag, the guest thread re-opens lazily in read()/is_active().
void Camera::set_suspended(bool suspended) {
    if (pImpl->suspended.exchange(suspended) == suspended) return;
    if (suspended) {
        const std::lock_guard lock(pImpl->frame_mutex);
        pImpl->needs_reopen = false;
        pImpl->frame.reset();
        pImpl->static_source.reset();
        pImpl->close_web_camera();
        last_frame_timestamp_us = next_frame_timestamp_us = 0;
    } else {
        pImpl->needs_reopen = true;
    }
}

void Camera::update_config(int type, const std::string &id, const std::string &image, uint32_t color) {
    const std::lock_guard lock(pImpl->frame_mutex);
    if (static_cast<int>(this->type) == type && this->id == id && this->image == image && this->color == color)
        return;
    this->type = static_cast<CameraType>(type);
    this->id = id;
    this->image = image;
    this->color = color;
    if (is_started && !pImpl->suspended)
        refresh_camera_image(this);
}

void CameraState::deinit() {
    for (auto &cam : cameras) {
        if (cam.is_started)
            cam.stop();

        cam.is_opened = false;
        cam.is_started = false;
        cam.info = {};
        cam.frame_idx = 0;
        cam.last_frame_timestamp_us = 0;
        cam.next_frame_timestamp_us = 0;
        cam.frame_interval_us = 0;
        cam.tick_diff_us = 0;
    }
    active_camera = SCE_CAMERA_DEVICE_UNKNOWN;
}

void init_default_cameras(Config &cfg) {
#ifndef __ANDROID__
    if (!((cfg.front_camera_type == WebCamera && cfg.front_camera_id.empty()) || (cfg.back_camera_type == WebCamera && cfg.back_camera_id.empty())))
        return;
#endif
    LOG_DEBUG("Initialize default cameras...");
    const auto devices = ecv_camera::list_devices();
    if (devices.empty()) return;
    std::string default_front, default_back;
    bool front_valid = false, back_valid = false;
    for (const auto &device : devices) {
        LOG_TRACE("Found camera: name='{}' facing={}", device.name, device.lens_facing);
        if (device.lens_facing == ecv_camera::kLensFacingFront) {
#ifdef __ANDROID__
            if (default_front.empty()) default_front = device.name;
            front_valid = front_valid || camera_id_matches(device.name.c_str(), cfg.front_camera_id);
#else
            cfg.front_camera_id = device.name;
            cfg.front_camera_type = WebCamera;
#endif
        }
        if (device.lens_facing == ecv_camera::kLensFacingBack) {
#ifdef __ANDROID__
            if (default_back.empty()) default_back = device.name;
            back_valid = back_valid || camera_id_matches(device.name.c_str(), cfg.back_camera_id);
#else
            cfg.back_camera_id = device.name;
            cfg.back_camera_type = WebCamera;
#endif
        }
    }
#ifdef __ANDROID__
    // Device names include stable Camera2 IDs. Preserve a valid selected sensor,
    // migrate legacy vendor-version names, and never assign unknown-facing USB cameras.
    // The user's Solid colour / Image choice is honoured; only a real camera needs a valid sensor.
    if (cfg.front_camera_type == WebCamera && !front_valid) cfg.front_camera_id = default_front;
    if (cfg.back_camera_type == WebCamera && !back_valid) cfg.back_camera_id = default_back;
#else
    if (cfg.front_camera_id.empty()) cfg.front_camera_id = devices.front().name;
    if (cfg.back_camera_id.empty()) cfg.back_camera_id = devices.front().name;
#endif
}

#if defined(__ANDROID__) && !defined(NDEBUG)
// Explicit debug Activity entry; never runs a guest title or writes image files.
extern "C" __attribute__((visibility("default"))) int ECV_FrontCameraProbe(int, char **) {
    int count = 0;
    std::string selected;
    for (const auto &device : ecv_camera::list_devices()) {
        ++count;
        if (device.lens_facing == ecv_camera::kLensFacingFront) {
            selected = device.name;
            break;
        }
    }
    if (selected.empty()) {
        ecv_camera_diag_log("ECV_FRONT_CAMERA_PROBE FAIL no_front_sensor enumerated=%d", count);
        return 1;
    }
    ecv_camera_diag_log("ECV_FRONT_CAMERA_PROBE sensor facing=FRONT name=%s", selected.c_str());
    Camera camera;
    camera.update_config(WebCamera, selected, "", 0);
    struct CameraGuard {
        Camera &camera;
        ~CameraGuard() { camera.stop(); camera.close(); }
    } camera_guard{camera};
    SceCameraInfo info{};
    info.size = sizeof(info);
    info.format = SCE_CAMERA_FORMAT_ABGR;
    info.width = 640; info.height = 480;
    info.framerate = SCE_CAMERA_FRAMERATE_30_FPS;
    info.sizeIBase = 640 * 480 * 4;
    info.buffer = SCE_CAMERA_BUFFER_SETBYREAD;
    const int opened = camera.open(&info, 0, 0);
    const int started = opened == 0 ? camera.start() : opened;
    if (opened != 0 || started != 0) {
        ecv_camera_diag_log("ECV_FRONT_CAMERA_PROBE FAIL open=0x%x start=0x%x", opened, started);
        return 1;
    }
    auto buffer = std::make_unique<unsigned char[]>(info.sizeIBase + 32);
    std::fill_n(buffer.get(), info.sizeIBase + 32, 0xCD);
    const uint64_t deadline = host_clock::ticks_ns() + 5 * host_clock::ns_per_second;
    uint64_t last_timestamp = 0, last_frame = 0;
    int received = 0, last_result = 0;
    while (received < 2 && host_clock::ticks_ns() < deadline) {
        SceCameraRead read{};
        read.size = sizeof(read);
        read.mode = SCE_CAMERA_READ_MODE_WAIT_NEXTFRAME_OFF;
        last_result = camera.read(&read, buffer.get() + 16, nullptr, nullptr, info.sizeIBase, 0, 0);
        if (last_result == 0 && read.status == SCE_CAMERA_STATUS_IS_ACTIVE && read.timestamp > last_timestamp && read.frame > last_frame) {
            size_t nonblack = 0;
            unsigned int hash = 2166136261u, lo = 255, hi = 0;
            bool opaque = true, canaries = true;
            for (size_t i = 16; i < 16 + info.sizeIBase; i += 4) {
                nonblack += buffer[i] != 0 || buffer[i + 1] != 0 || buffer[i + 2] != 0;
                opaque = opaque && buffer[i + 3] == 255;
                for (int channel = 0; channel < 3; ++channel) {
                    const unsigned int value = buffer[i + channel];
                    lo = std::min(lo, value); hi = std::max(hi, value);
                    hash = (hash ^ value) * 16777619u;
                }
            }
            for (int i = 0; i < 16; ++i)
                canaries = canaries && buffer[i] == 0xCD && buffer[16 + info.sizeIBase + i] == 0xCD;
            ecv_camera_diag_log("ECV_FRONT_CAMERA_PROBE frame=%llu timestamp_us=%llu size=640x480 capacity=%u nonblack=%zu rgb_min=%u rgb_max=%u checksum=%x opaque=%d canaries=%d", (unsigned long long)read.frame, (unsigned long long)read.timestamp, info.sizeIBase, nonblack, lo, hi, hash, opaque, canaries);
            if (!nonblack || !opaque || !canaries) {
                ecv_camera_diag_log("ECV_FRONT_CAMERA_PROBE FAIL invalid_guest_frame");
                return 1;
            }
            last_timestamp = read.timestamp; last_frame = read.frame;
            ++received;
        }
        if (received < 2) host_clock::delay_ms(10);
    }
    const int stopped = camera.stop(), closed = camera.close();
    const bool passed = received == 2 && stopped == 0 && closed == 0;
    ecv_camera_diag_log("ECV_FRONT_CAMERA_PROBE %s frames=%d last_read=0x%x stop=0x%x close=0x%x", passed ? "PASS" : "FAIL", received, last_result, stopped, closed);
    return passed ? 0 : 1;
}
#endif
