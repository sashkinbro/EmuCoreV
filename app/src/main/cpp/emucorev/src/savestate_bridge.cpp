// EmuCoreV save-state JNI bridge (Layer 3).
//
// Kotlin calls these entry points from a background dispatcher. The bridge
// pauses the session, drains the renderer queue and then runs the core
// save-state engine.

#include <session/session.h>
#include "jni_util.h"
#include <app/session_controller.h>

#include <emucorev/savestate/savestate.h>
#include <emucorev/savestate/operation_mutex.h>
#include <emucorev/savestate/good_moment.h>
#include <emucorev/savestate/session_pause.h>

#include <display/state.h>
#include <emuenv/state.h>
#include <gxm/functions.h>
#include <gxm/state.h>
#include <io/state.h>
#include <ngs/update_admission.h>
#include <renderer/functions.h>
#include <renderer/state.h>
#include <util/fs.h>
#include <util/log.h>

#include <stb_image_write.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

std::string to_string_or_empty(JNIEnv *env, jstring value) {
    return value ? jstring_to_string(env, value) : std::string();
}

std::string json_escape(const std::string &value) {
    std::string out;
    out.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out += ch; break;
        }
    }
    return out;
}

jstring result_to_json(JNIEnv *env, const emucorev::savestate::Result &result) {
    std::string json = "{";
    json += "\"status\":\"" + std::string(emucorev::savestate::status_name(result.status)) + "\",";
    json += "\"error\":\"" + json_escape(result.error) + "\",";
    json += "\"bytes\":" + std::to_string(result.bytes) + ",";
    json += "\"title\":\"" + json_escape(result.meta.title_id) + "\",";
    json += "\"appVersion\":\"" + json_escape(result.meta.app_version) + "\",";
    json += "\"engineVersion\":" + std::to_string(result.meta.engine_version) + ",";
    json += "\"sessionMatch\":" + std::string(result.session_match ? "true" : "false") + ",";
    json += "\"sessionUsable\":" + std::string(result.session_usable ? "true" : "false") + ",";
    json += "\"timestamp\":" + std::to_string(result.meta.timestamp_ms);
    json += "}";
    return env->NewStringUTF(json.c_str());
}

jstring ok_json(JNIEnv *env) {
    emucorev::savestate::Result result;
    return result_to_json(env, result);
}

using emucorev::savestate::ScopedSaveStatePause;

class ScopedThumbnailRendererGate {
public:
    explicit ScopedThumbnailRendererGate(renderer::SnapshotGate &gate) : gate_(&gate) {
        if (!gate_->acquire(std::chrono::seconds(2)))
            gate_ = nullptr;
    }
    ~ScopedThumbnailRendererGate() {
        if (gate_)
            gate_->release();
    }
    explicit operator bool() const { return gate_ != nullptr; }
    ScopedThumbnailRendererGate(const ScopedThumbnailRendererGate &) = delete;
    ScopedThumbnailRendererGate &operator=(const ScopedThumbnailRendererGate &) = delete;

private:
    renderer::SnapshotGate *gate_;
};

} // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_sbro_emucorev_core_SaveStateBridge_nativeSaveState(JNIEnv *env, jobject, jstring path, jstring app_version) {
    const std::lock_guard<std::mutex> operation(emucorev::savestate::save_state_operation_mutex());
    const std::string path_str = to_string_or_empty(env, path);
    const std::string app_version_str = to_string_or_empty(env, app_version);
    if (path_str.empty()) {
        emucorev::savestate::Result result;
        result.status = emucorev::savestate::Status::IoError;
        result.error = "empty path";
        return result_to_json(env, result);
    }

    auto *emuenv = ecv::session().emuenv();
    if (!emuenv) {
        emucorev::savestate::Result result;
        result.status = emucorev::savestate::Status::NotRunning;
        result.error = "no active session";
        return result_to_json(env, result);
    }

    int attempts = 0;
    const auto attempt = [&](const std::chrono::milliseconds run_first) -> emucorev::savestate::Result {
        ++attempts;
        emucorev::savestate::ScopedSaveStateDrain drain(ecv::session().controller());
        if (!drain) {
            emucorev::savestate::Result result;
            result.status = emucorev::savestate::Status::NotRunning;
            result.error = "session cannot drain audio callbacks";
            return result;
        }
        if (run_first.count() > 0)
            std::this_thread::sleep_for(run_first); // the game goes on, see good_moment.h
        ngs::UpdateAdmission::SnapshotLease audio_gate;
        if (ngs::system_update_admission().close_and_drain(std::chrono::seconds(2), audio_gate)
            != ngs::UpdateAdmission::DrainStatus::drained) {
            emucorev::savestate::Result result;
            result.status = emucorev::savestate::Status::InternalError;
            const auto *controller = ecv::session().controller();
            const auto pause_reasons = controller ? controller->pause_reasons() : 0;
            auto &admission = ngs::system_update_admission();
            const auto active_updates = admission.active_update_count();
            const auto rack_release_waits = admission.active_wait_count(ngs::UpdateAdmission::WaitKind::RackRelease);
            const auto system_release_waits = admission.active_wait_count(ngs::UpdateAdmission::WaitKind::SystemRelease);
            result.error = "audio callback did not complete before capture [pause_reasons=" + std::to_string(pause_reasons)
                + "; active_ngs_updates=" + std::to_string(active_updates)
                + "; rack_release_waits=" + std::to_string(rack_release_waits)
                + "; system_release_waits=" + std::to_string(system_release_waits) + "]";
            LOG_ERROR("Save state failed: {}", result.error);
            return result;
        }
        ScopedSaveStatePause pause(ecv::session().controller());
        drain.finish();
        if (!pause) {
            emucorev::savestate::Result result;
            result.status = emucorev::savestate::Status::NotRunning;
            result.error = "no active session";
            return result;
        }
        auto result = emucorev::savestate::save_state(*emuenv, fs::path(path_str), app_version_str);
        if (!result.ok())
            LOG_WARN("Save try {} was refused: {}", attempts, result.error);
        return result;
    };
    const auto result = emucorev::savestate::save_at_a_good_moment(attempt, [] { return std::chrono::steady_clock::now(); });
    if (attempts > 1)
        LOG_INFO("The save took {} tries", attempts);
    if (result.status == emucorev::savestate::Status::Ok)
        LOG_INFO("Save state completed for {} ({} bytes)", result.meta.title_id, result.bytes);
    else
        LOG_ERROR("Save state failed ({}): {}", emucorev::savestate::status_name(result.status), result.error);
    return result_to_json(env, result);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_sbro_emucorev_core_SaveStateBridge_nativeLoadState(JNIEnv *env, jobject, jstring path, jboolean allow_cross_session) {
    const std::lock_guard<std::mutex> operation(emucorev::savestate::save_state_operation_mutex());
    const std::string path_str = to_string_or_empty(env, path);
    if (path_str.empty()) {
        emucorev::savestate::Result result;
        result.status = emucorev::savestate::Status::IoError;
        result.error = "empty path";
        return result_to_json(env, result);
    }

    auto *emuenv = ecv::session().emuenv();
    if (!emuenv) {
        emucorev::savestate::Result result;
        result.status = emucorev::savestate::Status::NotRunning;
        result.error = "no active session";
        return result_to_json(env, result);
    }

    ScopedSaveStatePause pause(ecv::session().controller());
    if (!pause) {
        emucorev::savestate::Result result;
        result.status = emucorev::savestate::Status::NotRunning;
        result.error = "no active session";
        return result_to_json(env, result);
    }
    ecv::session().register_state_frame_readiness(*emuenv->renderer);
    const auto result = emucorev::savestate::load_state(*emuenv, fs::path(path_str), allow_cross_session == JNI_TRUE);
    if (result.status == emucorev::savestate::Status::Ok)
        LOG_INFO("Load state completed for {}", result.meta.title_id);
    else
        LOG_ERROR("Load state failed ({}; session usable={}): {}",
            emucorev::savestate::status_name(result.status), result.session_usable, result.error);
    if (!result.session_usable) {
        if (auto *controller = ecv::session().controller())
            controller->stop(app::AppSessionStopReason::LaunchFailure);
    }
    return result_to_json(env, result);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_sbro_emucorev_core_SaveStateBridge_nativeInspectSaveState(JNIEnv *env, jobject, jstring path) {
    const std::lock_guard<std::mutex> operation(emucorev::savestate::save_state_operation_mutex());
    const std::string path_str = to_string_or_empty(env, path);
    auto result = emucorev::savestate::inspect_state(fs::path(path_str));
    if (auto *emuenv = ecv::session().emuenv())
        result.session_match = emucorev::savestate::is_current_session(*emuenv, result.meta);
    return result_to_json(env, result);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_sbro_emucorev_core_SaveStateBridge_nativeDeleteSaveState(JNIEnv *env, jobject, jstring path) {
    const std::lock_guard<std::mutex> operation(emucorev::savestate::save_state_operation_mutex());
    const std::string path_str = to_string_or_empty(env, path);
    const auto result = emucorev::savestate::delete_state(fs::path(path_str));
    return result_to_json(env, result);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_sbro_emucorev_core_SaveStateBridge_nativeGetRunningTitleId(JNIEnv *env, jobject) {
    const std::lock_guard<std::mutex> operation(emucorev::savestate::save_state_operation_mutex());
    auto *emuenv = ecv::session().emuenv();
    if (!emuenv)
        return env->NewStringUTF("");
    return env->NewStringUTF(emuenv->io.title_id.c_str());
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_sbro_emucorev_core_SaveStateBridge_nativeCaptureThumbnail(JNIEnv *env, jobject, jstring path, jint max_width) {
    const std::lock_guard<std::mutex> operation(emucorev::savestate::save_state_operation_mutex());
    const std::string path_str = to_string_or_empty(env, path);
    if (path_str.empty())
        return JNI_FALSE;

    auto *emuenv = ecv::session().emuenv();
    if (!emuenv || !emuenv->renderer)
        return JNI_FALSE;

    ScopedSaveStatePause pause(ecv::session().controller());
    if (!pause)
        return JNI_FALSE;
    // dump_frame uses the render worker's surface cache and Vulkan command pool.
    // GPU idle alone does not prevent the worker from recording the next batch.
    ScopedThumbnailRendererGate rendering(emuenv->renderer->snapshot_gate);
    if (!rendering)
        return JNI_FALSE;
    emuenv->renderer->wait_gpu_idle();

    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint32_t> frame = emuenv->renderer->dump_frame(emuenv->display, width, height);
    if (frame.empty() || width == 0 || height == 0 || frame.size() != static_cast<size_t>(width) * height)
        return JNI_FALSE;

    for (uint32_t &pixel : frame)
        pixel |= 0xFF000000;

    const uint32_t target_width = std::min<uint32_t>(width, max_width > 0 ? static_cast<uint32_t>(max_width) : 384);
    const uint32_t target_height = std::max<uint32_t>(1, static_cast<uint32_t>(static_cast<uint64_t>(height) * target_width / width));
    std::vector<uint32_t> thumbnail(static_cast<size_t>(target_width) * target_height);

    for (uint32_t y = 0; y < target_height; y++) {
        const uint32_t source_y = static_cast<uint32_t>(static_cast<uint64_t>(y) * height / target_height);
        for (uint32_t x = 0; x < target_width; x++) {
            const uint32_t source_x = static_cast<uint32_t>(static_cast<uint64_t>(x) * width / target_width);
            thumbnail[static_cast<size_t>(y) * target_width + x] = frame[static_cast<size_t>(source_y) * width + source_x];
        }
    }

    const int written = stbi_write_jpg(path_str.c_str(), static_cast<int>(target_width), static_cast<int>(target_height), 4, thumbnail.data(), 82);
    return written == 1 ? JNI_TRUE : JNI_FALSE;
}
