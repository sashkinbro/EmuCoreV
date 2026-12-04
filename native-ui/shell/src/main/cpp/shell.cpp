#include <emucorev/paf/animation_curve.h>
#include <emucorev/paf/bubble_reference.h>
#include <emucorev/paf/bubble_renderer.h>
#include <emucorev/paf/bubble_env_renderer.h>
#include <emucorev/paf/bubble_shaders.h>
#include <emucorev/paf/bubble_motion.h>
#include <emucorev/paf/device_status.h>
#include <emucorev/paf/focus_cursor_renderer.h>
#include <emucorev/paf/home_edit.h>
#include <emucorev/paf/home_layout.h>
#include <emucorev/paf/livearea_sheet.h>
#include <emucorev/paf/sprite_renderer.h>
#include <emucorev/paf/busy_indicator.h>
#include <emucorev/paf/charging_indicator.h>
#include <emucorev/paf/page_turn_renderer.h>
#include <emucorev/paf/page_turn_material.h>
#include <emucorev/paf/page_turn_shaders.h>
#include <emucorev/paf/plane_div.h>
#include <emucorev/paf/wave_preset.h>
#include <emucorev/paf/wave_renderer.h>
#include "app_screen.h"
#include "shell_session_state.h"
#include "shell_transfers.h"
#include <android/choreographer.h>
#include <fstream>
#include <android/input.h>
#include <android_native_app_glue.h>
#include <android/log.h>
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <atomic>
#include <chrono>
#include <deque>
#include <thread>
#include <pthread.h>
#include <semaphore.h>
#include <sys/system_properties.h>

namespace {
std::mutex status_mutex;
emucorev::paf::DeviceStatus device_status;
// A direction of a gamepad's hat or left stick is delivered to the shell as a D-pad key press: while it is injected
// the wrappers answer for a key event without reading the real (motion) event.
struct InjectedKey { bool active = false; int code = 0; } injected_key;
inline int input_type(const AInputEvent* e) { return injected_key.active ? AINPUT_EVENT_TYPE_KEY : AInputEvent_getType(e); }
inline int key_code(const AInputEvent* e) { return injected_key.active ? injected_key.code : AKeyEvent_getKeyCode(e); }
inline int key_action(const AInputEvent* e) { return injected_key.active ? AKEY_EVENT_ACTION_DOWN : AKeyEvent_getAction(e); }
inline int key_repeat(const AInputEvent* e) { return injected_key.active ? 0 : AKeyEvent_getRepeatCount(e); }

struct HostImage {
    unsigned width = 0, height = 0;
    std::vector<std::uint8_t> rgba;
    std::uint64_t revision = 0;
};
struct HomeCatalogItem {
    std::string id, title, content_id;
    std::uint32_t icon_image_id = 0, label_image_id = 0;
    std::uint32_t flags = 0;  // catalog_flag_*
};
// Which options the firmware offers for a title (shell.elf FUN_810d4948 builds the list of the
// applauncher "DispInfomationDialogJob", FUN_810d52dc shows it; labels from its 5-entry table):
// 0 Create Folder (d8d28dad) while the bubble is on a Home page, 1 Delete (f1811d32) when the
// app.db attribute cf78b9ed has bit 0, 2 Update History (3db0979d) when
// ux0:patch/<id>/sce_sys/changeinfo/changeinfo.xml exists, 3 Intellectual Property Notices
// (ed93a379, app.db attribute faea72ad; no source for it here, never offered) and 4 Information
// (87a898a2), always. The host decides the two flags; folders get no such list (no app.db entry).
constexpr std::uint32_t catalog_flag_deletable = 1u;
constexpr std::uint32_t catalog_flag_update_history = 2u;
using ScreenRect = std::array<float, 4>;
struct LiveAreaLayer { std::uint32_t image_id = 0; ScreenRect rect{}; std::uint32_t color = 0xffffffffu; };
struct LiveAreaTarget { std::string id; ScreenRect rect{}; };
struct LiveAreaSnapshot {
    std::string title_id;
    std::uint64_t serial = 0; // livearea_catalog_revision at insertion; tells a cached copy it is outdated
    std::uint32_t background_id = 0, gate_id = 0;
    std::uint32_t gate_start_label_id = 0, gate_control_id = 0;
    ScreenRect background_rect{}, gate_rect{};
    std::vector<LiveAreaLayer> frames, texts;
    std::vector<LiveAreaTarget> targets;
    std::vector<emucorev::paf::PlaneDivScreenQuad> gate_frame_quads;
    std::vector<emucorev::paf::PlaneDivScreenQuad> gate_glow_quads;
    std::vector<emucorev::paf::PlaneDivScreenQuad> gate_control_quads;
    float gate_label_width = 136.f;
};
struct LockPageConfig {
    emucorev::paf::PagePoint size{960.f, 512.f};
    emucorev::paf::PagePoint position{0.f, -16.f}; // recovered centered, Y-up PageTurn SetPos
    emucorev::paf::PagePoint margin{32.f, 32.f}; // original Graphic inset from the shell
    float fold_fraction = std::bit_cast<float>(0x3e6b851fu); // PageTurnBase(.23, .85)
    float corner_aspect = std::bit_cast<float>(0x3f59999au);
};
constexpr LockPageConfig lock_page_config{};
constexpr float preview_width = 960.f, preview_height = 544.f;
constexpr std::uint32_t home_icon_image_min = 1000, home_icon_image_limit = 2000;
constexpr std::uint32_t home_highlight_image_id = 0xa952ef1eu;
constexpr std::uint32_t home_focus_ring_image_id = 0xcf115394u;
constexpr std::uint32_t home_page_dot_active_id = 0x21ad6d05u;
constexpr std::uint32_t home_page_dot_inactive_id = 0x266627f6u;
constexpr std::uint32_t lock_empty_bg_image_id = 0xca707736u;
constexpr std::uint32_t raw_keylock_image_id = 103u;
constexpr std::uint32_t status_bar_bg_id = 0xbef34d7fu;
constexpr std::uint32_t status_home_icon_id = 0x56aebd5fu;
constexpr std::uint32_t status_notif_orb_idle_id = 0x6821404au;
constexpr std::uint32_t status_notif_orb_glow_id = 0x94de0b89u;
constexpr std::uint32_t status_app_chip_mask_id = 0xfbc7297eu;
constexpr std::uint32_t topmenu_arrow_left_id = 0x8ca9d181u;
constexpr std::uint32_t topmenu_arrow_right_id = 0x168e9e6bu;
constexpr std::uint32_t livearea_gate_frame_id = 0xca6a6db1u;
constexpr std::uint32_t livearea_gate_glow_id = 0xd5dd35e7u;
constexpr std::uint32_t livearea_start_control_id = 0x1e6a33deu;
constexpr std::uint32_t edit_new_page_icon_id = 0x23ab06c5u;
constexpr std::uint32_t edit_wallpaper_icon_id = 0x02024c2cu;
constexpr std::uint32_t edit_dots_badge_id = 0xfede49bfu;
constexpr std::uint32_t edit_back_icon_id = 0x352ffde1u;   // paf-common corner back arrow
constexpr std::uint32_t edit_back_bg_id = 0xfb2979d5u;     // paf-common corner button quarter plane
constexpr std::uint32_t folder_panel_bg_id = 0xd8cdfae1u;
constexpr std::uint32_t folder_icon_id = 0xe35fe13au;
constexpr std::uint32_t folder_title_pill_id = 0xf1455f7eu;
constexpr std::uint32_t folder_ring_id = 0xf9b2f483u;
constexpr std::uint32_t home_chip_image_base = 40000u;
constexpr std::uint32_t folder_label_image_id = 45000u;
constexpr std::uint32_t folder_pill_title_image_id = 45012u;
constexpr std::uint32_t folder_edit_text_image_id = 45013u;
constexpr std::uint32_t edit_create_folder_label_id = 45001u;
// Host rasters of the other option labels (localized firmware strings, see catalog_flag_*).
constexpr std::uint32_t edit_delete_label_id = 45004u;
constexpr std::uint32_t edit_update_history_label_id = 45005u;
constexpr std::uint32_t edit_information_label_id = 45006u;
// Home dialog (delete confirmation, Information, Update History): host rasters of its content and
// of up to two button labels. Frame and fill are the applauncher dialog planes (style 5515d341):
// base_frame 60501e4b (3x3_border) and base_fill 65fe4933 (3x3_opaque, style bdb0eaff colour),
// both 64x64, margins 12, div ratio 0.49 (paf common resource).
constexpr std::uint32_t home_dialog_content_id = 45030u;
constexpr std::uint32_t home_dialog_button_ids[2]{45031u, 45032u};
// The title icon of the Information page (host raster of its icon0).
constexpr std::uint32_t home_dialog_icon_id = 45033u;
constexpr std::uint32_t dialog_frame_id = 0x60501e4bu;
constexpr std::uint32_t dialog_fill_id = 0x65fe4933u;
constexpr std::array<float, 4> dialog_fill_color{0.149000004f, 0.157000005f, 0.180000007f, 1.f};
// Popup list type 3 item plates and their glows (shell.elf FUN_8134513e, table 8151ee6c): single,
// top, middle, bottom; paf common 86x74 textures, div 3x1, margins 7, div ratio 0.49.
constexpr std::uint32_t option_plate_ids[4]{0x8c2646d7u, 0x7717044eu, 0x6d3f263eu, 0xa80b82f6u};
constexpr std::uint32_t option_glow_ids[4]{0x8cfd89bfu, 0x5bc99fc5u, 0xc54cddaau, 0xdaed2de8u};
// Common dialog button style 41b7f005: bg 74319925, glow 9b7bed4b (blend 2), 100x60, div 3x3,
// margins 7, div ratio 0.49.
constexpr std::uint32_t dialog_button_bg_id = 0x74319925u;
constexpr std::uint32_t dialog_button_glow_id = 0x9b7bed4bu;
constexpr std::uint32_t dialog_busy_ball_id = 0xba195a37u;  // applauncher busyindicator texture
const float kDiv049 = std::bit_cast<float>(0x3efae148u);  // 0.49000001
// Quick menu label rasters (impose_plugin strings, rasterized by the host).
constexpr std::uint32_t qm_image_power = 46000u, qm_image_standby = 46001u, qm_image_power_off = 46002u;
constexpr std::uint32_t qm_image_brightness = 46003u, qm_image_network = 46004u, qm_image_flight = 46005u;
constexpr std::uint32_t qm_image_music = 46009u, qm_image_no_songs = 46010u, qm_image_disable_mic = 46011u;
constexpr std::uint32_t qm_image_party_audio = 46012u;
constexpr std::uint32_t busy_ball_image_id = 0x754463d1u;
constexpr std::uint32_t notification_balloon_id = 0xfec9dfd8u; // indicator_plugin balloon with tail
constexpr std::uint32_t notification_text_image_id = 45010u;
// Guest transfers in the notification list and on Home bubbles (resource hashes and their sources:
// shell_transfers.h). Host rasters: the cancel question, Yes, No, then one title/status text per entry.
constexpr std::uint32_t notif_orb_lit_id = 0xe062c41fu;
constexpr std::uint32_t notif_entry_bg_id = 0xe1e2f764u;
constexpr std::uint32_t notif_entry_glow_id = 0xa753c6d6u;
constexpr std::uint32_t notif_icon_download_id = 0xbb2891acu;
constexpr std::uint32_t notif_icon_application_id = 0x7fe74d8eu;
constexpr std::uint32_t progress_base_id = 0x53e25bfau;
constexpr std::uint32_t progress_fore_id = 0x301ef5d2u;
constexpr std::uint32_t progress_back_id = 0x3315b17bu;
constexpr std::uint32_t progress_signal_id = 0xa9315c75u;
constexpr std::uint32_t transfer_confirm_text_id = 45020u;
constexpr std::uint32_t transfer_yes_text_id = 45021u;
constexpr std::uint32_t transfer_no_text_id = 45022u;
constexpr std::uint32_t transfer_clear_text_id = 45023u;
constexpr std::array<float, 3> busy_ball_tint{0.66f, 0.9f, 1.f};
constexpr int sound_decide = 1;
constexpr int sound_cancel = 2;
constexpr int sound_focus = 3;
constexpr int sound_page_scroll = 4;
constexpr int sound_page_turn = 5;
std::unordered_map<std::uint32_t, HostImage> host_images;
std::vector<HomeCatalogItem> home_catalog;
std::uint64_t home_catalog_revision = 0;
std::unordered_map<std::string, LiveAreaSnapshot> livearea_catalog;
std::uint64_t livearea_catalog_revision = 0;
std::string persisted_home_layout;
std::uint64_t persisted_home_layout_revision = 0;
std::atomic<bool> native_back_requested{false};
// Guest transfers from the host (newest first), guarded by status_mutex.
std::vector<shell_transfers::Entry> host_transfers;
std::uint64_t host_transfers_revision = 0;
// A title is being started from the shell (LiveArea Start, Quick Saves): 1 show the launch
// transition, 2 the launch did not happen (hide it again). Consumed on the render thread.
std::atomic<int> native_launch_request{0};
std::atomic<int> native_ready_scene{-1};
std::atomic<bool> native_preview_failed{false};
std::atomic<bool> native_preview_loading{false};
ALooper* native_preview_looper = nullptr;
JavaVM* preview_java_vm = nullptr;
jobject preview_activity_ref = nullptr;
jmethodID livearea_target_callback = nullptr;
jmethodID request_livearea_callback = nullptr;
jmethodID exit_request_callback = nullptr;
jmethodID app_row_callback = nullptr;
jmethodID app_back_callback = nullptr;
// Host-built application pages waiting for the render thread.
struct PendingAppPage { shell_app::Page page; int transition = 0; };
std::vector<PendingAppPage> pending_app_pages;
bool pending_app_close = false;
jmethodID ui_sound_callback = nullptr;
jmethodID save_home_layout_callback = nullptr;
jmethodID transfer_action_callback = nullptr;
// onNativeHomeAction(action, title id): a Home option or a dialog button the host must act on.
jmethodID home_action_callback = nullptr;
// Home dialog requests from the host (guarded by status_mutex), consumed on the render thread.
struct PendingHomeDialog {
    std::string action, title_id;
    float content_w = 0.f, content_h = 0.f;
    int buttons = 0;
};
std::optional<PendingHomeDialog> pending_home_dialog;
bool pending_home_dialog_close = false;
// Window brightness and shell music volume (0..1) the quick menu starts from (host, status_mutex).
float host_quick_menu_brightness = 0.5f, host_quick_menu_music = 0.5f;
bool host_quick_menu_mic_off = false;  // the emulator's microphone is disabled (core mic-enabled false)
std::vector<std::string> pending_deleted_titles;
std::vector<std::pair<std::string, std::string>> pending_folder_renames;  // folder id, new name
bool pending_folder_edit_end = false;  // the host finished the folder name edit
std::uint64_t image_revision = 0;
std::atomic<int> preview_scene{0}; // 0 bubble, 1 busy indicator, 2 lock screen, 3 home, 4 wave
std::string resource_root;
// Physical safe area from the host window, in surface pixels:
// cutout insets (left, top, right, bottom) and rounded corner radii (TL, TR, BR, BL).
std::array<float, 8> safe_area_px{};
// Settings > Sound & Display > Display Area: 0 full screen, 1 original 960x544.
std::atomic<int> display_area_mode{0};
// Theme: Home page backgrounds (host image ids, page order; 0 = the wave on that page,
// a page past the end repeats the last), and the information bar colour (ARGB, 0 = default).
std::vector<std::uint32_t> home_wallpaper_ids;
// Settings > Notifications: Enable Notification Alerts with Download Status > Show on Screen.
// Off: the notification orb is never lit.
std::atomic<bool> notification_alerts{true};
std::atomic<bool> show_battery_percent{false};
// Settings > Theme & Background > Home Screen Backgrounds > Enter Edit Mode, consumed on the
// render thread (guarded by status_mutex).
bool pending_enter_home_edit = false;
// A popup list over the open application (Settings lists and options), guarded by status_mutex:
// host label rasters, the row it belongs to (or shell_app::kOptionsRow), the caller's min width.
struct PendingAppPopup { std::vector<std::uint32_t> labels; int row = -1; float min_width = 0.f; int focus = -1; };
std::vector<PendingAppPopup> pending_app_popups;
// Uptime (ms) of the last input event; Settings > Sound & Display > Screensaver measures idle time from it.
std::atomic<std::int64_t> last_input_uptime_ms{0};
std::uint32_t theme_bar_color = 0;
std::string requested_wave_theme = "effects_default_0512_01";
// Localized default name of a new Home folder, set by the host (native_ui_new_folder); guarded by
// status_mutex. The English fallback only applies until the host has provided the string.
std::string default_folder_title = "Folders";  // applauncher ec7f98d1 (shell.elf FUN_810d2c58 names a new folder with it)
std::string current_default_folder_title() {
    const std::lock_guard lock(status_mutex);
    return default_folder_title;
}
std::uint64_t wave_theme_revision = 1;
template<class T> std::vector<T> read_path(const std::string& relative, std::size_t count) {
    std::string path; { const std::lock_guard lock(status_mutex); path = resource_root + "/" + relative; }
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() != static_cast<std::streamoff>(count * sizeof(T)))
        throw std::runtime_error("Missing or invalid local preview asset: " + path);
    std::vector<T> values(count); file.seekg(0);
    file.read(reinterpret_cast<char*>(values.data()), count * sizeof(T));
    if (!file) throw std::runtime_error("Incomplete preview asset: " + path);
    return values;
}
// The render/input thread is a native thread, not attached by the glue. Attaching and detaching on
// every UI sound / event cost an ART thread peer each time; attach once and detach when the
// thread exits.
struct ThreadAttachment {
    JavaVM* vm = nullptr;
    ~ThreadAttachment() { if (vm) vm->DetachCurrentThread(); }
};
JNIEnv* thread_env(JavaVM* vm) {
    JNIEnv* env = nullptr;
    const jint state = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (state == JNI_OK) return env;
    if (state != JNI_EDETACHED || vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return nullptr;
    thread_local ThreadAttachment attachment;
    attachment.vm = vm;
    return env;
}
// onNativeHomeAction takes (String, String): actions without a second value pass this empty string.
const std::string kNoSecondArg;

// The render thread never calls into Java: every emit_* below only enqueues (microseconds) and
// two dedicated host threads deliver the callbacks (see "Host callback delivery").
void emit_activity_strings(jmethodID* slot, const std::string& first, const std::string* second);
void emit_app_event(jmethodID* slot, const std::string& app, int key, int row, bool with_row);
void emit_ui_sound(int sound_id);
void emit_save_home_layout(const std::string& layout);

// Calls a void (String) or (String, String) method on the host Activity (host delivery threads only).
void deliver_activity_strings(jmethodID* slot, const std::string& first, const std::string* second) {
    JavaVM* vm = nullptr;
    { const std::lock_guard lock_guard(status_mutex); vm = preview_java_vm; }
    if (!vm) return;
    JNIEnv* env = thread_env(vm);
    if (!env) return;

    jobject activity = nullptr;
    jmethodID callback = nullptr;
    {
        const std::lock_guard lock_guard(status_mutex);
        callback = *slot;
        if (preview_activity_ref && callback) activity = env->NewGlobalRef(preview_activity_ref);
    }
    if (activity && callback) {
        const auto a = env->NewStringUTF(first.c_str());
        const auto b = second ? env->NewStringUTF(second->c_str()) : nullptr;
        if (a && (!second || b)) {
            if (second) env->CallVoidMethod(activity, callback, a, b);
            else env->CallVoidMethod(activity, callback, a);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (a) env->DeleteLocalRef(a);
        if (b) env->DeleteLocalRef(b);
        env->DeleteGlobalRef(activity);
    }
}

void emit_livearea_target_request(const std::string& title_id, const std::string& target) {
    emit_activity_strings(&livearea_target_callback, title_id, &target);
}

// Calls onNativeAppRow(String, int, int) / onNativeAppBack(String, int).
void deliver_app_event(jmethodID* slot, const std::string& app, int key, int row, bool with_row) {
    JavaVM* vm = nullptr;
    { const std::lock_guard lock_guard(status_mutex); vm = preview_java_vm; }
    if (!vm) return;
    JNIEnv* env = thread_env(vm);
    if (!env) return;
    jobject activity = nullptr;
    jmethodID callback = nullptr;
    {
        const std::lock_guard lock_guard(status_mutex);
        callback = *slot;
        if (preview_activity_ref && callback) activity = env->NewGlobalRef(preview_activity_ref);
    }
    if (activity && callback) {
        if (const auto name = env->NewStringUTF(app.c_str())) {
            if (with_row) env->CallVoidMethod(activity, callback, name, jint(key), jint(row));
            else env->CallVoidMethod(activity, callback, name, jint(key));
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(name);
        }
        env->DeleteGlobalRef(activity);
    }
}

// Back on an otherwise idle Home: the host decides whether to leave the shell.
void emit_exit_request() {
    emit_activity_strings(&exit_request_callback, "back", nullptr);
}

void emit_request_livearea(const std::string& title_id) {
    emit_activity_strings(&request_livearea_callback, title_id, nullptr);
}

void deliver_ui_sound(int sound_id) {
    JavaVM* vm = nullptr;
    { const std::lock_guard lock_guard(status_mutex); vm = preview_java_vm; }
    if (!vm) return;
    JNIEnv* env = thread_env(vm);
    if (!env) return;

    jobject activity = nullptr;
    jmethodID callback = nullptr;
    {
        const std::lock_guard lock_guard(status_mutex);
        if (preview_activity_ref && ui_sound_callback)
            activity = env->NewGlobalRef(preview_activity_ref);
        callback = ui_sound_callback;
    }
    if (activity && callback) {
        env->CallVoidMethod(activity, callback, static_cast<jint>(sound_id));
        env->DeleteGlobalRef(activity);
    }
}

void deliver_save_home_layout(const std::string& layout) {
    JavaVM* vm = nullptr;
    { const std::lock_guard lock_guard(status_mutex); vm = preview_java_vm; }
    if (!vm) return;
    JNIEnv* env = thread_env(vm);
    if (!env) return;

    jobject activity = nullptr;
    jmethodID callback = nullptr;
    {
        const std::lock_guard lock_guard(status_mutex);
        if (preview_activity_ref && save_home_layout_callback)
            activity = env->NewGlobalRef(preview_activity_ref);
        callback = save_home_layout_callback;
    }
    if (activity && callback) {
        const auto value = env->NewStringUTF(layout.c_str());
        if (value) {
            env->CallVoidMethod(activity, callback, value);
            env->DeleteLocalRef(value);
        }
        env->DeleteGlobalRef(activity);
    }
}

// ---- Host callback delivery.
// Every host callback is fire-and-forget, but the Java side may do real work in it (the layout file
// write, a worker hand-off, a SoundPool stream). Called directly on the render thread, each one paid
// two mutex round trips, a global reference and a JNI transition per call, and a slow handler stalled
// the frame. Now the render thread only enqueues: UI sounds go through per-sound atomic flags (no
// lock, no allocation) to a sound thread that does nothing else, so a slow event handler can never
// delay a sound; every other callback goes through a short-critical-section queue to an event thread
// that keeps their order. The latest home layout replaces an older one that was not yet delivered.
constexpr int kSoundSlots = 8;
struct HostEvent {
    enum Kind { strings, strings2, app, app_row };
    jmethodID* slot = nullptr;
    std::string first, second;
    int key = 0, row = 0;
    Kind kind = strings;
};
std::atomic<unsigned> pending_sounds[kSoundSlots];
sem_t sound_wake, event_wake;
std::mutex event_mutex;            // held only to push or pop, never across a callback
std::deque<HostEvent> event_queue;
std::optional<std::string> pending_layout;
std::once_flag host_threads_started;

#ifndef NDEBUG
// Debug builds only. A callback that takes long here is work the Java side does on a host thread,
// which used to be a render-thread stall; logged (tag NativeShellPerf) for measurement.
struct DeliveryTimer {
    const char* what;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    explicit DeliveryTimer(const char* name) : what(name) {}
    ~DeliveryTimer() {
        const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (ms > 2.f) __android_log_print(ANDROID_LOG_INFO, "NativeShellPerf",
            "host callback %s took %.2f ms (off the render thread)", what, ms);
    }
};
// Cost of one enqueue on the calling (render) thread; above 0.2 ms the caller waited.
struct EnqueueTimer {
    const char* what;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    explicit EnqueueTimer(const char* name) : what(name) {}
    ~EnqueueTimer() {
        const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (ms > 0.2f) __android_log_print(ANDROID_LOG_WARN, "NativeShellPerf",
            "enqueue %s took %.2f ms on the caller thread", what, ms);
    }
};
// Render-thread work that can block on the GPU driver or a lock (texture uploads): above 3 ms it is logged.
struct RenderBlockTimer {
    const char* what;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    explicit RenderBlockTimer(const char* name) : what(name) {}
    ~RenderBlockTimer() {
        const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (ms > 3.f) __android_log_print(ANDROID_LOG_WARN, "NativeShellPerf",
            "render thread blocked %.2f ms in %s", ms, what);
    }
};
#define ECV_RENDER_TIMER(name) RenderBlockTimer render_timer_(name)
#define ECV_DELIVERY_TIMER(name) DeliveryTimer delivery_timer_(name)
#define ECV_ENQUEUE_TIMER(name) EnqueueTimer enqueue_timer_(name)
#else
#define ECV_RENDER_TIMER(name) ((void)0)
#define ECV_DELIVERY_TIMER(name) ((void)0)
#define ECV_ENQUEUE_TIMER(name) ((void)0)
#endif

void sound_thread_main() {
    pthread_setname_np(pthread_self(), "native-ui-snd");
    for (;;) {
        while (sem_wait(&sound_wake) != 0) {}
        for (int id = 1; id < kSoundSlots; ++id) {
            // One start per wake: the voice policy drops a retrigger inside the same millisecond anyway.
            if (pending_sounds[id].exchange(0, std::memory_order_acquire)) {
                ECV_DELIVERY_TIMER("sound");
                deliver_ui_sound(id);
            }
        }
    }
}

void event_thread_main() {
    pthread_setname_np(pthread_self(), "native-ui-evt");
    for (;;) {
        while (sem_wait(&event_wake) != 0) {}
        for (;;) {
            HostEvent event;
            std::optional<std::string> layout;
            {
                const std::lock_guard lock(event_mutex);
                if (!event_queue.empty()) {
                    event = std::move(event_queue.front());
                    event_queue.pop_front();
                } else if (pending_layout) {
                    layout = std::move(pending_layout);
                    pending_layout.reset();
                } else break;
            }
            if (layout) {
                ECV_DELIVERY_TIMER("save_home_layout");
                deliver_save_home_layout(*layout);
                continue;
            }
            ECV_DELIVERY_TIMER("event");
            switch (event.kind) {
                case HostEvent::strings: deliver_activity_strings(event.slot, event.first, nullptr); break;
                case HostEvent::strings2: deliver_activity_strings(event.slot, event.first, &event.second); break;
                case HostEvent::app: deliver_app_event(event.slot, event.first, event.key, 0, false); break;
                case HostEvent::app_row: deliver_app_event(event.slot, event.first, event.key, event.row, true); break;
            }
        }
    }
}

void start_host_threads() {
    std::call_once(host_threads_started, [] {
        sem_init(&sound_wake, 0, 0);
        sem_init(&event_wake, 0, 0);
        std::thread(sound_thread_main).detach();
        std::thread(event_thread_main).detach();
    });
}

void enqueue_host_event(HostEvent&& event) {
    start_host_threads();
    {
        const std::lock_guard lock(event_mutex);
        event_queue.push_back(std::move(event));
    }
    sem_post(&event_wake);
}

void emit_activity_strings(jmethodID* slot, const std::string& first, const std::string* second) {
    ECV_ENQUEUE_TIMER("strings");
    HostEvent event;
    event.slot = slot;
    event.first = first;
    if (second) { event.second = *second; event.kind = HostEvent::strings2; }
    enqueue_host_event(std::move(event));
}

void emit_app_event(jmethodID* slot, const std::string& app, int key, int row, bool with_row) {
    ECV_ENQUEUE_TIMER("app");
    HostEvent event;
    event.slot = slot;
    event.first = app;
    event.key = key;
    event.row = row;
    event.kind = with_row ? HostEvent::app_row : HostEvent::app;
    enqueue_host_event(std::move(event));
}

void emit_ui_sound(int sound_id) {
    if (sound_id <= 0 || sound_id >= kSoundSlots) return;
    ECV_ENQUEUE_TIMER("sound");
    start_host_threads();
    pending_sounds[sound_id].store(1, std::memory_order_release);
    sem_post(&sound_wake);
}

void emit_save_home_layout(const std::string& layout) {
    ECV_ENQUEUE_TIMER("layout");
    start_host_threads();
    {
        const std::lock_guard lock(event_mutex);
        pending_layout = layout;
    }
    sem_post(&event_wake);
}

// Shell state that must outlive a surface: Android destroys the native window
// while a game runs, but the Vita returns to the game's LiveArea, unlocked.
struct ShellSession {
    bool unlocked = false;
    emucorev::paf::LiveAreaDeck deck;
    int focus_page = 0, focus_slot = 0;
    // The application that was open (Quick Saves after loading a save, ...): the Vita returns
    // into the application a title was started from, not to its LiveArea (B160).
    shell_app::AppScreen app;
};
std::optional<ShellSession> shell_session;
// The host persists the session across process death (the :native_shell process is often killed
// while a game runs); without it the recreated shell would come back on the lock screen.
// All three are guarded by status_mutex except the atomic flag.
std::string published_session_text;                      // what the host should store
std::optional<shell_session::State> pending_session_restore; // stored session waiting for the next Home window
std::atomic<bool> session_reset_requested{false};        // the user left the shell: forget the session

#ifndef NDEBUG
// Debug builds only: per-frame timing for on-device measurement. Every kReportFrames frames it logs
// (tag NativeShellPerf) the frame interval, the CPU time spent recording the frame, the time
// eglSwapBuffers blocked, late frames (interval > 20 ms at 60 Hz) and the texture-upload backlog.
// Disable with `adb shell setprop debug.emucorev.shell.perf 0`.
class FramePerf {
public:
    FramePerf() {
        char value[PROP_VALUE_MAX] = {};
        enabled_ = !(__system_property_get("debug.emucorev.shell.perf", value) > 0 && value[0] == '0');
    }
    void begin(int scene) {
        if (!enabled_) return;
        const auto now = Clock::now();
        if (have_start_) interval_.push_back(ms(now - start_));
        start_ = now;
        have_start_ = true;
        scene_ = scene;
    }
    void submitted() { if (enabled_) submitted_ = Clock::now(); }
    void end(unsigned uploads_pending) {
        if (!enabled_) return;
        const auto now = Clock::now();
        submit_.push_back(ms(submitted_ - start_));
        swap_.push_back(ms(now - submitted_));
        pending_ = std::max(pending_, uploads_pending);
        if (submit_.size() >= kReportFrames) report();
    }
private:
    using Clock = std::chrono::steady_clock;
    static constexpr std::size_t kReportFrames = 120;
    static float ms(Clock::duration d) { return std::chrono::duration<float, std::milli>(d).count(); }
    static float percentile(std::vector<float> values, float p) {
        if (values.empty()) return 0.f;
        const auto index = static_cast<std::size_t>(p * float(values.size() - 1));
        std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(index), values.end());
        return values[index];
    }
    static float mean(const std::vector<float>& values) {
        float sum = 0.f;
        for (const float v : values) sum += v;
        return values.empty() ? 0.f : sum / float(values.size());
    }
    void report() {
        unsigned late = 0;
        float worst = 0.f;
        for (const float v : interval_) { late += v > 20.f; worst = std::max(worst, v); }
        __android_log_print(ANDROID_LOG_INFO, "NativeShellPerf",
            "scene=%d frames=%zu interval avg=%.2f p95=%.2f max=%.2f late=%u | record avg=%.2f p95=%.2f max=%.2f"
            " | swap avg=%.2f p95=%.2f | pending_uploads=%u",
            scene_, submit_.size(), mean(interval_), percentile(interval_, .95f), worst, late,
            mean(submit_), percentile(submit_, .95f), percentile(submit_, 1.f),
            mean(swap_), percentile(swap_, .95f), pending_);
        interval_.clear(); submit_.clear(); swap_.clear();
        pending_ = 0;
    }
    bool enabled_ = true, have_start_ = false;
    int scene_ = 0;
    unsigned pending_ = 0;
    Clock::time_point start_{}, submitted_{};
    std::vector<float> interval_, submit_, swap_;
};
#else
struct FramePerf {
    void begin(int) {}
    void submitted() {}
    void end(unsigned) {}
};
#endif

struct Window {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    GLuint target = 0, color = 0, depth = 0;
    std::unique_ptr<emucorev::paf::BubbleRenderer> bubble;
    std::unique_ptr<emucorev::paf::BubbleEnvRenderer> bubble_env;
    std::unique_ptr<emucorev::paf::FocusCursorRenderer> focus_cursor;
    std::unique_ptr<emucorev::paf::SpriteRenderer> sprites;
    std::unique_ptr<emucorev::paf::PageTurnRenderer> lock;
    std::unique_ptr<emucorev::paf::PageTurnRenderer> livearea_pageturn;
    std::unique_ptr<emucorev::paf::WaveRenderer> wave;
    std::uint64_t applied_wave_theme_revision = 0;
    std::size_t wave_theme_index = 0;
    GLuint livearea_fbo = 0, livearea_tex = 0;

    // Adaptive canvas. The original 960x544 layout stays intact and centred
    // (content origin cx0/cy0); the canvas grows along the longer axis so the
    // background, status bar and edge-anchored chrome fill the whole display
    // instead of letterboxing. safe_* keep edge chrome clear of rounded
    // corners and cutouts (logical units).
    float cw = 960.f, ch = 544.f, cx0 = 0.f, cy0 = 0.f, surf_scale = 1.f;
    float safe_l = 0.f, safe_r = 0.f, safe_t = 0.f, safe_b = 0.f;
    // Notification orb enlargement on panels whose top-right corner is rounded,
    // so the part left visible stays comfortably tappable (1 = original size).
    float orb_scale = 1.f;
    int target_w = 0, target_h = 0;
    // The canvas (960x544 units or wider) is drawn into a target of ss x its size and presented with a
    // linear blit: at the device's 2x or more a 1x target shows the stair steps of every geometry edge
    // (bubbles, quads) magnified; supersampling keeps the edges smooth. Scissor rectangles are in
    // target pixels (scissor_rect).
    int ss = 1;
    void scissor_rect(GLint x, GLint y, GLsizei w, GLsizei h) {
        glScissor(x * ss, y * ss, w * ss, h * ss);
    }
    EGLint surface_w = 0, surface_h = 0;
    // Content-space coordinates of the visible canvas edges (safe area applied).
    float edge_left() const noexcept { return -cx0 + safe_l; }
    float edge_right() const noexcept { return 960.f + cx0 - safe_r; }
    float edge_bottom() const noexcept { return 544.f + cy0 - safe_b; }
    float canvas_top() const noexcept { return -cy0; }
    // The Vita LiveArea sheet is flush with the panel bottom (content y 44..544);
    // on taller canvases it is shifted down by cy0 so it stays anchored to the
    // bottom edge. Zero for the original 960x544 layout.
    float livearea_shift_y() const noexcept { return cy0; }
    // Side arrows follow the sheet only while it is on screen (Home keeps them put).
    float livearea_arrow_shift_y() const noexcept {
        return cy0 * std::clamp(livearea_deck.pager_position(), 0.f, 1.f);
    }
    // Horizontal pager distance between Home and LiveArea pages on this canvas.
    float pager_scale() const noexcept { return cw / 960.f; }
    void sprites_begin() {
        sprites->begin(cw, ch);
        sprites->set_origin(cx0, cy0);
    }

    struct BubbleVisualSlot {
        emucorev::paf::HomeBubbleFloatState float_state{};
        float wobble_phase_offset = 0.f;
    };
    std::vector<HomeCatalogItem> home_catalog_items;
    std::vector<std::string> home_catalog_ids;
    std::shared_ptr<const emucorev::paf::BubbleShared> bubble_shared; // before the renderers: destroyed after them
    std::vector<std::unique_ptr<emucorev::paf::BubbleRenderer>> catalog_bubble_renderers;
    std::unordered_map<std::string, BubbleVisualSlot> bubble_slots;
    emucorev::paf::HomeDesktopState desktop;
    emucorev::paf::HomeEditVisualState edit_visual;
    std::uint64_t applied_home_layout_revision = 0;

    emucorev::paf::LiveAreaDeck livearea_deck;
    emucorev::paf::PageTurnMesh livearea_mesh;
    std::unordered_map<std::string, LiveAreaSnapshot> cached_livearea_snapshots;

    bool home_visible = false;
    int home_page = 0, home_focus_page = 0, home_focus_slot = 0;
    shell_session::State published_state; // last state handed to the host (see publish_session_if_changed)
    int home_touch_page = -1, home_touch_slot = -1;
    bool home_touch_down = false;
    float home_hold_elapsed = 0.f;
    float home_enter_elapsed = 1.f;
    emucorev::paf::PagePoint home_touch_start{};
    emucorev::paf::HomeVerticalScroll home_scroll;
    float home_motion_phase = 0.f;
    float home_focus_pulse = 0.f;
    // Focus cursor travel between bubbles. PROVISIONAL: the firmware's cursor-move timing is not
    // recovered (no shell.elf evidence); 0.20 s quadratic_out slide is a plausible stand-in.
    int focus_drawn_page = -1, focus_drawn_slot = -1;
    float focus_drawn_x = 0.f, focus_drawn_y = 0.f;   // last drawn centre, without home_offset_x
    float focus_slide_dx = 0.f, focus_slide_dy = 0.f;  // remaining offset from the new bubble
    float focus_slide_t = 1.f;                         // seconds since the focus changed
    float status_orb_phase = 0.f;
    float home_drag_last_x = 0.f, home_drag_last_y = 0.f;
    std::int64_t home_drag_last_event_ns = 0;
    bool home_drag_moved = false;
    bool home_horiz_drag = false;
    bool topbar_drag = false;

    // Edit Mode & Folder interaction state
    bool edit_drag_active = false;
    int edit_drag_src_page = -1, edit_drag_src_slot = -1;
    float edit_drag_x = 0.f, edit_drag_y = 0.f;
    float edit_edge_scroll_cooldown = 0.f;
    int edit_edge_dir = 0;
    float edit_edge_dwell = 0.f;
    bool callout_open = false;
    int callout_press = -1;
    int callout_page = -1, callout_slot = -1;
    float callout_x = 0.f, callout_y = 0.f;
    int folder_focus_idx = 0, folder_touch_idx = -1;
    // The option menu of an application inside the open folder (edit mode, its '...' badge): the member
    // index, -1 for the callout of a Home slot.
    int callout_member = -1;
    // A hold (0.55 s, as on Home) on a member or the name of the open folder enters edit mode.
    bool folder_hold_active = false, folder_hold_fired = false;
    float folder_hold_elapsed = 0.f;
    // An application dragged out of the open folder (edit mode): follows the finger; released outside
    // the panel it lands on the Home slot under the finger and the folder closes.
    bool folder_drag_active = false;
    // The name field of the open folder (applauncher template eed0f97e text_box db885465) has the keyboard.
    bool folder_editing = false;
    float folder_caret_t = 0.f;
    float folder_drag_x = 0.f, folder_drag_y = 0.f;
    // A folder just created by a drop pops in (shell.elf FUN_810d2c58): SetScale 0, then after a 200 ms delay
    // (250.0 - 50.0) SetScale 1 over 300 ms with Timer function 0x20 = back-out (overshoot c 1.70158, paf
    // DoFunc case 0x20).
    std::unordered_map<std::string, float> folder_pop;
    static constexpr float kFolderPopDelay = 0.2f, kFolderPopSeconds = 0.3f;
    bool peeker_peel_drag = false;

    // Options of the bubble under the callout, in the firmware order (see catalog_flag_*). Folders
    // have none: they have no app.db entry, so the firmware list job fails for them; a folder is
    // emptied by dragging its applications out of it (edit mode) and then disappears.
    enum class HomeOption { create_folder, delete_app, update_history, information };
    // The catalog index of the application the callout belongs to inside the open folder, else -1.
    int callout_member_catalog() const {
        if (callout_member < 0 || !edit_visual.folder_open) return -1;
        const auto* folder = desktop.entry_at(edit_visual.open_folder_page, edit_visual.open_folder_slot);
        if (!folder || folder->kind != emucorev::paf::HomeEntryKind::folder
            || callout_member >= static_cast<int>(folder->members.size())) return -1;
        const int cat = folder->members[static_cast<std::size_t>(callout_member)];
        return cat >= 0 && static_cast<std::size_t>(cat) < home_catalog_items.size() ? cat : -1;
    }
    std::vector<HomeOption> callout_options() const {
        std::vector<HomeOption> options;
        if (callout_member >= 0) {
            // The options of an application in a folder: as on Home without Create Folder.
            const int cat = callout_member_catalog();
            if (cat < 0) return options;
            const std::uint32_t flags = home_catalog_items[static_cast<std::size_t>(cat)].flags;
            if (flags & catalog_flag_deletable) options.push_back(HomeOption::delete_app);
            if (flags & catalog_flag_update_history) options.push_back(HomeOption::update_history);
            options.push_back(HomeOption::information);
            return options;
        }
        const auto* entry = desktop.entry_at(callout_page, callout_slot);
        if (!entry || entry->kind == emucorev::paf::HomeEntryKind::folder) return options;
        // The callout opens on Home pages only, never inside a folder: Create Folder is offered.
        options.push_back(HomeOption::create_folder);
        const std::uint32_t flags = entry->catalog_index >= 0
            && static_cast<std::size_t>(entry->catalog_index) < home_catalog_items.size()
            ? home_catalog_items[static_cast<std::size_t>(entry->catalog_index)].flags : 0u;
        if (flags & catalog_flag_deletable) options.push_back(HomeOption::delete_app);
        if (flags & catalog_flag_update_history) options.push_back(HomeOption::update_history);
        options.push_back(HomeOption::information);
        return options;
    }
    static std::uint32_t option_label_id(HomeOption option) noexcept {
        switch (option) {
        case HomeOption::create_folder: return edit_create_folder_label_id;
        case HomeOption::delete_app: return edit_delete_label_id;
        case HomeOption::update_history: return edit_update_history_label_id;
        case HomeOption::information: return edit_information_label_id;
        }
        return 0;
    }
    // remove_from_folder() puts the application back without its title id: name it after the catalog.
    void name_extracted_app(int catalog_index) {
        if (catalog_index < 0 || static_cast<std::size_t>(catalog_index) >= home_catalog_ids.size()) return;
        for (int p = 0; p < desktop.page_count(); ++p)
            for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s)
                if (auto* e = desktop.entry_at(p, s); e && e->kind == emucorev::paf::HomeEntryKind::app
                    && e->catalog_index == catalog_index && e->id.empty())
                    e->id = home_catalog_ids[static_cast<std::size_t>(catalog_index)];
    }
    // The options are a PAF popup list of type 3 (shell.elf FUN_810d52dc -> FUN_81346758 ->
    // FUN_813451da: template 81ec253a, list_item 4750f628, button style a41017d6): 60 px per item
    // (types 2..4), the list 200..760 px wide (caller min/max size) with 20 px side margins
    // (caller 0xa0/0xa4), plates from FUN_8134513e table 8151ee6c (single / top / middle / bottom).
    static constexpr float kOptionItemHeight = 60.f;
    // on_row code of an application popup choice: kAppPopupRowBase - index.
    static constexpr int kAppPopupRowBase = -3000;
    static constexpr float kOptionMinWidth = 200.f, kOptionMaxWidth = 760.f, kOptionMargin = 20.f;
    // The popup's balloon plane takes the pointer texture of the side the bubble is on
    // (FUN_813451da): with the bubble less than 100 px above/below the screen centre the
    // horizontal rows of table 8151eda4 (by the side of the centre), otherwise the first row of
    // table 8151ecfc whose angle bound exceeds atan2(y, x) of the bubble. Each row: PAF align
    // (0 centre, 1 min, 2 max) of the popup against the bubble, offset of that edge, pointer
    // texture, horizontal flip. The popup stays inside the caller's bounds (+-480, +-240).
    struct PopupRow { float angle_max; int align_x, align_y; float off_x, off_y; std::uint32_t tex; bool flip; };
    static constexpr PopupRow kPopupSide[2]{
        {0.f, 1, 0, 23.f, 0.f, 0x8d37c3f6u, true}, {0.f, 2, 0, -23.f, 0.f, 0x8d37c3f6u, false}};
    static constexpr PopupRow kPopupAngle[6]{
        {-2.35619450f, 1, 1, 22.f, -21.f, 0x4eb6e6dcu, true},
        {-0.785398185f, 0, 1, 12.f, 21.f, 0x581892bau, false},
        {0.f, 2, 1, -22.f, -21.f, 0x4eb6e6dcu, false},
        {0.785398185f, 2, 2, -22.f, 21.f, 0x97764502u, false},
        {2.35619450f, 0, 2, -12.f, -21.f, 0xa4e24c7bu, true},
        {3.14159274f, 1, 2, 22.f, 21.f, 0x97764502u, true}};
    PopupRow popup_row() const { return popup_row_at(callout_x, callout_y); }
    PopupRow popup_row_at(float anchor_x, float anchor_y) const {
        const float ax = anchor_x - 480.f, ay = 272.f - anchor_y;
        if (ay < 100.f && ay > -100.f) return kPopupSide[ax < 0.f ? 0 : 1];
        const float angle = std::atan2(ay, ax);
        for (const auto& row : kPopupAngle)
            if (angle < row.angle_max) return row;
        return kPopupAngle[5];
    }
    struct CalloutBox { float cx = 0.f, top = 0.f, h = 0.f, w = 0.f; };
    float option_list_width(const std::vector<HomeOption>& options) const {
        float label = 0.f;
        const std::lock_guard lock_guard(status_mutex);
        for (const auto option : options)
            if (const auto it = host_images.find(option_label_id(option)); it != host_images.end())
                label = std::max(label, float(it->second.width));
        return std::clamp(label + 2.f * kOptionMargin, kOptionMinWidth, kOptionMaxWidth);
    }
    CalloutBox callout_box(const std::vector<HomeOption>& options, float offset_x) const {
        const float w = option_list_width(options);
        const float h = kOptionItemHeight * static_cast<float>(options.size());
        const auto row = popup_row();
        const float px = callout_x - 480.f + row.off_x, py = 272.f - callout_y + row.off_y;  // PAF, +Y up
        float left = row.align_x == 1 ? px : row.align_x == 2 ? px - w : px - w * .5f;
        float top = row.align_y == 1 ? py + h : row.align_y == 2 ? py : py + h * .5f;
        left = std::clamp(left, -480.f, std::max(-480.f, 480.f - w));
        top = std::clamp(top, std::min(240.f, -240.f + h), 240.f);
        return {480.f + left + w * .5f + offset_x, 272.f - top, h, w};
    }
    // A w x h popup list placed against the anchor point (content coordinates) as FUN_813451da does.
    CalloutBox popup_box_at(float anchor_x, float anchor_y, float w, float h) const {
        const auto row = popup_row_at(anchor_x, anchor_y);
        const float px = anchor_x - 480.f + row.off_x, py = 272.f - anchor_y + row.off_y;  // PAF, +Y up
        float left = row.align_x == 1 ? px : row.align_x == 2 ? px - w : px - w * .5f;
        float top = row.align_y == 1 ? py + h : row.align_y == 2 ? py : py + h * .5f;
        left = std::clamp(left, -480.f, std::max(-480.f, 480.f - w));
        top = std::clamp(top, std::min(240.f, -240.f + h), 240.f);
        return {480.f + left + w * .5f, 272.f - top, h, w};
    }
    // The balloon plane under the items, with its pointer (paf common texture divisions).
    void draw_popup_balloon(const CalloutBox& box, float alpha) { draw_popup_balloon(box, alpha, popup_row()); }
    void draw_popup_balloon(const CalloutBox& box, float alpha, const PopupRow& row) {
        emucorev::paf::PlaneDivSpec spec{};
        spec.size_x = box.w;
        spec.size_y = box.h;
        switch (row.tex) {
        case 0x8d37c3f6u:  // 128x90, 3x5, margin_h 10/32, margin_v 3/13, div_h .4/.57, div_v .23/.34, stretch .015
            spec.tex_width = 128; spec.tex_height = 90; spec.div_mode = emucorev::paf::PlaneDivMode::Grid3x5;
            spec.div_ratio_h = {0.4f, 0.57f}; spec.div_ratio_v = {0.23f, 0.34f}; spec.div_ratio_stretch = {0.015f, 0.f};
            spec.margin_left = 10; spec.margin_right = 32; spec.margin_top = 3; spec.margin_bottom = 13;
            break;
        case 0x4eb6e6dcu:  // 128x90, 3x3, margin_h 10/32, margin_v 3/13, div_h .4/.57, div_v .27/.71
            spec.tex_width = 128; spec.tex_height = 90; spec.div_mode = emucorev::paf::PlaneDivMode::Grid3x3;
            spec.div_ratio_h = {0.4f, 0.57f}; spec.div_ratio_v = {0.27f, 0.71f};
            spec.margin_left = 10; spec.margin_right = 32; spec.margin_top = 3; spec.margin_bottom = 13;
            break;
        case 0x97764502u:  // 128x90, 3x3, margin_h 10/32, margin_v 3/13, div_h .4/.57, div_v .67/.32
            spec.tex_width = 128; spec.tex_height = 90; spec.div_mode = emucorev::paf::PlaneDivMode::Grid3x3;
            spec.div_ratio_h = {0.4f, 0.57f}; spec.div_ratio_v = {0.67f, 0.32f};
            spec.margin_left = 10; spec.margin_right = 32; spec.margin_top = 3; spec.margin_bottom = 13;
            break;
        case 0xa4e24c7bu:  // 96x96, 5x3, margin_h 7/7, margin_v 24/12, div_h .28, div_v .54/.42, stretch .03
            spec.tex_width = 96; spec.tex_height = 96; spec.div_mode = emucorev::paf::PlaneDivMode::Grid5x3;
            spec.div_ratio_h = {0.28f, 0.28f}; spec.div_ratio_v = {0.54f, 0.42f}; spec.div_ratio_stretch = {0.03f, 0.f};
            spec.margin_left = 7; spec.margin_right = 7; spec.margin_top = 24; spec.margin_bottom = 12;
            break;
        default:  // 0x581892ba: 96x96, 5x3, margin_h 7/7, margin_v 2/34, div_h .28, div_v .32/.66, stretch .03
            spec.tex_width = 96; spec.tex_height = 96; spec.div_mode = emucorev::paf::PlaneDivMode::Grid5x3;
            spec.div_ratio_h = {0.28f, 0.28f}; spec.div_ratio_v = {0.32f, 0.66f}; spec.div_ratio_stretch = {0.03f, 0.f};
            spec.margin_left = 7; spec.margin_right = 7; spec.margin_top = 2; spec.margin_bottom = 34;
            break;
        }
        const float cx = box.cx, cy = box.top + box.h * .5f;
        for (const auto& q : emucorev::paf::build_plane_div_screen_quads(spec, cx, cy)) {
            if (!row.flip) {
                sprites->draw_patch(row.tex, q.x, q.y, q.width, q.height, q.u, q.v, q.uv_width, q.uv_height,
                    {1.f, 1.f, 1.f, alpha});
            } else {  // mirrored about the plane's centre (scale x -1)
                sprites->draw_patch(row.tex, 2.f * cx - q.x - q.width, q.y, q.width, q.height,
                    q.u + q.uv_width, q.v, -q.uv_width, q.uv_height, {1.f, 1.f, 1.f, alpha});
            }
        }
    }
    int callout_option_at(float px, float py, const std::vector<HomeOption>& options) const {
        const auto box = callout_box(options, 0.f);
        if (std::abs(px - box.cx) > box.w * .5f || py < box.top) return -1;
        const int index = static_cast<int>((py - box.top) / kOptionItemHeight);
        return index < static_cast<int>(options.size()) ? index : -1;
    }

    // The same PAF popup list (type 3) over an open application: a Settings list's choices
    // (system_settings_core page_popup_list_view) or a page's options (options corner button /
    // triangle). Anchored at the row's value end or at the options button (PROVISIONAL anchors).
    struct AppPopup {
        bool open = false;
        std::vector<std::uint32_t> labels;
        float anchor_x = 0.f, anchor_y = 0.f, width = 0.f;
        int press = -1, focus = -1;
        // A list taller than kAppPopupMaxHeight scrolls: drag with inertia, a thin scroll bar while it moves.
        float scroll = 0.f, velocity = 0.f, down_y = 0.f, last_y = 0.f;
        bool dragging = false;
        std::int64_t last_ns = 0;
    } app_popup;
    // PROVISIONAL: the visible height of a long popup list (the firmware list is a scroll_view in the popup).
    static constexpr float kAppPopupMaxHeight = 420.f;
    float app_popup_total() const { return kOptionItemHeight * static_cast<float>(app_popup.labels.size()); }
    float app_popup_view_h() const { return std::min(app_popup_total(), kAppPopupMaxHeight); }
    float app_popup_max_scroll() const { return std::max(0.f, app_popup_total() - kAppPopupMaxHeight); }
    void app_popup_reveal(int index) {
        const float top = kOptionItemHeight * static_cast<float>(index);
        const float view = app_popup_view_h();
        if (top < app_popup.scroll) app_popup.scroll = top;
        else if (top + kOptionItemHeight > app_popup.scroll + view) app_popup.scroll = top + kOptionItemHeight - view;
        app_popup.scroll = std::clamp(app_popup.scroll, 0.f, app_popup_max_scroll());
    }
    void open_app_popup(PendingAppPopup popup) {
        if (!app_screen.active() || popup.labels.empty()) return;
        float label = 0.f;
        {
            const std::lock_guard lock_guard(status_mutex);
            for (const auto id : popup.labels)
                if (const auto it = host_images.find(id); it != host_images.end())
                    label = std::max(label, float(it->second.width));
        }
        float ax = 0.f, ay = 0.f;
        if (!app_screen.anchor(popup.row, ax, ay)) return;
        app_popup.labels = std::move(popup.labels);
        app_popup.anchor_x = ax;
        app_popup.anchor_y = ay;
        app_popup.width = std::clamp(std::max(label + 2.f * kOptionMargin, popup.min_width), kOptionMinWidth, kOptionMaxWidth);
        app_popup.press = -1;
        app_popup.focus = popup.focus;
        app_popup.scroll = 0.f;
        app_popup.velocity = 0.f;
        app_popup.dragging = false;
        app_popup.open = true;
        if (app_popup.focus >= 0) app_popup_reveal(app_popup.focus);
    }
    CalloutBox app_popup_box() const {
        return popup_box_at(app_popup.anchor_x, app_popup.anchor_y, app_popup.width, app_popup_view_h());
    }
    int app_popup_item_at(float px, float py) const {
        const auto box = app_popup_box();
        if (std::abs(px - box.cx) > box.w * .5f || py < box.top || py >= box.top + box.h) return -1;
        return std::min(static_cast<int>((py - box.top + app_popup.scroll) / kOptionItemHeight),
            static_cast<int>(app_popup.labels.size()) - 1);
    }
    void draw_app_popup() {
        if (!app_popup.open || !app_screen.active()) return;
        sprites_begin();
        const auto box = app_popup_box();
        draw_popup_balloon(box, 1.f, popup_row_at(app_popup.anchor_x, app_popup.anchor_y));
        const std::size_t n = app_popup.labels.size();
        const bool scrolls = app_popup_max_scroll() > 0.f;
        if (scrolls) {
            glEnable(GL_SCISSOR_TEST);
            scissor_rect(GLint(std::floor(cx0 + box.cx - box.w * .5f)),
                GLint(std::floor(ch - (cy0 + box.top + box.h))), GLsizei(std::ceil(box.w)), GLsizei(std::ceil(box.h)));
        }
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t kind = n == 1 ? 0 : i == 0 ? 1 : i + 1 == n ? 3 : 2;
            const float row_y = box.top - app_popup.scroll + kOptionItemHeight * static_cast<float>(i);
            if (scrolls && (row_y + kOptionItemHeight < box.top || row_y > box.top + box.h)) continue;
            draw_plane_div(option_plate_ids[kind], box.cx, row_y + kOptionItemHeight * .5f, box.w, kOptionItemHeight,
                86, 74, emucorev::paf::PlaneDivMode::Grid3x1, 7, 7, {kDiv049, kDiv049}, {0.f, 0.f}, {1.f, 1.f, 1.f, 1.f});
            if (app_popup.press == static_cast<int>(i) || app_popup.focus == static_cast<int>(i)) {
                sprites->set_additive_blend(true);
                draw_plane_div(option_glow_ids[kind], box.cx, row_y + kOptionItemHeight * .5f, box.w, kOptionItemHeight,
                    86, 74, emucorev::paf::PlaneDivMode::Grid3x1, 7, 7, {kDiv049, kDiv049}, {0.f, 0.f},
                    {1.f, 1.f, 1.f, app_popup.press == static_cast<int>(i) ? 1.f : .75f});
                sprites->set_additive_blend(false);
            }
            float lw = 0.f, lh = 0.f;
            {
                const std::lock_guard lock_guard(status_mutex);
                if (const auto it = host_images.find(app_popup.labels[i]); it != host_images.end()) {
                    lw = float(it->second.width);
                    lh = float(it->second.height);
                }
            }
            sprites->draw(app_popup.labels[i], std::round(box.cx - box.w * .5f + kOptionMargin),
                std::round(row_y + (kOptionItemHeight - lh) * .5f), lw, lh, {1.f, 1.f, 1.f, 1.f});
        }
        if (scrolls) {
            glDisable(GL_SCISSOR_TEST);
            if (app_popup.dragging || std::abs(app_popup.velocity) > 1.f) {
                const float bar_h = std::max(24.f, box.h * box.h / app_popup_total());
                const float t = app_popup.scroll / app_popup_max_scroll();
                sprites->draw(0, box.cx + box.w * .5f - 8.f, box.top + 4.f + (box.h - 8.f - bar_h) * t, 4.f, bar_h,
                    {1.f, 1.f, 1.f, 0.45f});
            }
        }
    }
    void step_app_popup(float elapsed) {
        if (!app_popup.open || app_popup.dragging || app_popup_max_scroll() <= 0.f) return;
        if (std::abs(app_popup.velocity) < 1.f) { app_popup.velocity = 0.f; return; }
        app_popup.scroll += app_popup.velocity * elapsed;
        if (app_popup.scroll < 0.f || app_popup.scroll > app_popup_max_scroll()) {
            app_popup.scroll = std::clamp(app_popup.scroll, 0.f, app_popup_max_scroll());
            app_popup.velocity = 0.f;
        }
        app_popup.velocity *= std::pow(0.1f, elapsed);  // PROVISIONAL friction
    }
    void choose_app_popup(int index) {
        app_popup.open = false;
        emit_ui_sound(index >= 0 ? sound_decide : sound_cancel);
        if (index >= 0) emit_app_event(&app_row_callback, app_screen.app(), app_screen.page_key(), kAppPopupRowBase - index, true);
    }
    // Input while the popup is open: it takes every event (a tap outside closes it).
    int32_t handle_app_popup_input(AInputEvent* event) {
        const int n = static_cast<int>(app_popup.labels.size());
        if (input_type(event) == AINPUT_EVENT_TYPE_KEY) {
            if (key_action(event) != AKEY_EVENT_ACTION_DOWN) return 1;
            const int key = key_code(event);
            if (key == AKEYCODE_DPAD_UP && n) {
                app_popup.focus = app_popup.focus <= 0 ? n - 1 : app_popup.focus - 1;
                app_popup_reveal(app_popup.focus);
                emit_ui_sound(sound_focus);
            } else if (key == AKEYCODE_DPAD_DOWN && n) {
                app_popup.focus = (app_popup.focus + 1) % n;
                app_popup_reveal(app_popup.focus);
                emit_ui_sound(sound_focus);
            }
            else if (key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER || key == AKEYCODE_DPAD_CENTER) {
                if (app_popup.focus >= 0 && app_popup.focus < n) choose_app_popup(app_popup.focus);
            } else if (key == AKEYCODE_BUTTON_B || key == AKEYCODE_BACK || key == AKEYCODE_ESCAPE
                || key == AKEYCODE_BUTTON_Y) choose_app_popup(-1);
            return 1;
        }
        if (input_type(event) != AINPUT_EVENT_TYPE_MOTION || surface_w <= 0) return 0;
        const int action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        const auto [px, py] = to_content(AMotionEvent_getX(event, 0), AMotionEvent_getY(event, 0));
        const std::int64_t now = AMotionEvent_getEventTime(event);
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            app_popup.press = app_popup_item_at(px, py);
            app_popup.down_y = app_popup.last_y = py;
            app_popup.last_ns = now;
            app_popup.velocity = 0.f;
            app_popup.dragging = false;
            if (app_popup.press < 0) choose_app_popup(-1);
        } else if (action == AMOTION_EVENT_ACTION_MOVE) {
            if (app_popup_max_scroll() > 0.f && (app_popup.dragging || std::abs(py - app_popup.down_y) > 10.f)) {
                app_popup.dragging = true;
                app_popup.press = -1;
                const float dt = std::clamp(float(now - app_popup.last_ns) * 1e-9f, 0.001f, 0.1f);
                const float dy = py - app_popup.last_y;
                app_popup.scroll = std::clamp(app_popup.scroll - dy, 0.f, app_popup_max_scroll());
                app_popup.velocity = -dy / dt * 0.6f + app_popup.velocity * 0.4f;
            }
            app_popup.last_y = py;
            app_popup.last_ns = now;
        } else if (action == AMOTION_EVENT_ACTION_UP) {
            const bool was_dragging = std::exchange(app_popup.dragging, false);
            const int pressed = std::exchange(app_popup.press, -1);
            if (!was_dragging && pressed >= 0 && app_popup_item_at(px, py) == pressed) choose_app_popup(pressed);
        } else if (action == AMOTION_EVENT_ACTION_CANCEL) { app_popup.press = -1; app_popup.dragging = false; }
        return 1;
    }

    // Home dialog: delete confirmation, Information and Update History. The host rasterizes the
    // content and the button labels. Two buttons are common_gui_dialog button set 8100d484:
    // Cancel (slot 0xc, left, paf common adcd9adf) then OK (slot 0xd, right, 805beca6).
    struct HomeDialog {
        bool open = false, busy = false, key_focus = false, dragging = false;
        std::string action, title_id;
        float content_w = 0.f, content_h = 0.f, scroll = 0.f, drag_y = 0.f;
        float anim_t = 1e3f;  // seconds since the dialog last opened (open) or started closing
        int buttons = 0, press = -1, focus = 0;
    } home_dialog;
    emucorev::paf::BusyIndicator dialog_busy{32.f, 8.f};
    // Deleted titles whose bubble is leaving (seconds since the deletion); they stay hidden until
    // the catalog no longer lists them.
    std::unordered_map<std::string, float> removing_bubbles;
    // shell.elf FUN_810bc560 (animated release of an applauncher icon item, via FUN_810cfe1c): scale
    // to 0.1 (810bc734) with a 250 ms curve 0x15 (quadratic out) timer, then the widget's hide
    // (vtable +0x94) over that timer's duration. PROVISIONAL: that the delete path releases the
    // icon animated, and the alpha following the same curve, are inferred, not traced.
    static constexpr float kBubbleRemoveSeconds = 0.25f;

    // Layout of the shell's common GUI dialog content (applauncher template fea43112: vertical box,
    // top/bottom margin 24, the host-rastered icon / title / message, then paf common template
    // 85e95feb: buttons in a row, top margin 6, 40 apart, 310 wide, button style 41b7f005 =
    // min height 46). The message part (template 808d0901) is 736 wide; taller content scrolls.
    // PROVISIONAL: the screen margin of 16 that caps the content height.
    static constexpr float kDialogMargin = 24.f, kDialogButtonTop = 6.f, kDialogButtonGap = 40.f;
    static constexpr float kDialogButtonWidth = 310.f, kDialogButtonHeight = 46.f, kDialogWidth = 736.f;
    struct DialogBox { float x = 0.f, y = 0.f, w = 0.f, h = 0.f, content_y = 0.f, content_h = 0.f; };
    // The Information page (applauncher template 6677a4d5, shell.elf FUN_810d8fc8) is not a dialog:
    // a 960x480 plane (style 65fdb884, black 0.8, centred: y 32..512) holding the title icon (plane
    // 96x96 at PAF y +188, sized to its texture), the list_view aa21c75b (840x346 at PAF y -70, so
    // 60..900 x 169..515) and the back button of paf common template 5fca1779 (style b032e738,
    // 46x46, anchor left/top, pos (39, -39): centre (39, 71)). The rows are the host raster 840
    // wide (40 px cells), scrolled inside the list. PROVISIONAL: the page's open/close motion
    // (not traced; a 250 ms linear fade here); the plane is stretched over the canvas width.
    bool home_info_page() const noexcept { return home_dialog.action == "information"; }
    // The page covers the whole display: FUN_810d8fc8 resizes the template's plane (960x480 in the RCO)
    // to its parent's size, so nothing of Home (bubbles, icons) shows through; only the background
    // behind it (the wave / wallpaper) is dimmed by the plane's black 0.8. PROVISIONAL: the Home
    // layers go away when the page opens, not in the page's own open motion.
    bool info_page_covers_home() const { return home_info_page() && home_dialog_visual().has_value(); }
    static constexpr float kInfoIconCentreY = 272.f - 188.f;
    static constexpr float kInfoListX = 60.f, kInfoListY = 272.f + 70.f - 173.f, kInfoListW = 840.f, kInfoListH = 346.f;
    static constexpr float kInfoBackX = 39.f - 23.f, kInfoBackY = 32.f + 39.f - 23.f, kInfoBackSize = 46.f;
    static constexpr float kInfoFadeSeconds = 0.25f;
    shell_transfers::Rect home_info_back() const noexcept { return {kInfoBackX, kInfoBackY, kInfoBackSize, kInfoBackSize}; }
    DialogBox home_dialog_box() const {
        if (home_info_page())
            return {kInfoListX, kInfoListY, kInfoListW, kInfoListH, kInfoListY, kInfoListH};
        // No buttons: the waiting dialog's busy indicator (applauncher template d804efa3: box
        // margins 12, busyindicator 32x32).
        const float buttons_h = home_dialog.buttons > 0 ? kDialogButtonTop + kDialogButtonHeight : 12.f + 32.f + 12.f;
        const float max_content = 544.f - 32.f - 2.f * kDialogMargin - buttons_h;
        const float content_h = std::min(home_dialog.content_h, max_content);
        const float w = std::max(kDialogWidth, home_dialog.content_w);
        // Information / Update History sit in applauncher dialog template e3650494 (min 760x440).
        const bool info = home_dialog.action == "information" || home_dialog.action == "update_history";
        const float h = std::max(info ? 440.f : 0.f, 2.f * kDialogMargin + content_h + buttons_h);
        const float x = 480.f - w * .5f, y = 272.f - h * .5f;
        return {x, y, w, h, y + kDialogMargin + std::max(0.f, (h - 2.f * kDialogMargin - content_h - buttons_h) * .5f), content_h};
    }
    shell_transfers::Rect home_dialog_button(int index) const {
        const auto box = home_dialog_box();
        const float n = static_cast<float>(home_dialog.buttons);
        const float total = kDialogButtonWidth * n + kDialogButtonGap * (n - 1.f);
        return {480.f - total * .5f + static_cast<float>(index) * (kDialogButtonWidth + kDialogButtonGap),
            box.content_y + box.content_h + kDialogButtonTop, kDialogButtonWidth, kDialogButtonHeight};
    }
    static bool box_contains(const DialogBox& box, float px, float py) {
        return px >= box.x && px < box.x + box.w && py >= box.y && py < box.y + box.h;
    }
    int home_dialog_button_at(float px, float py) const {
        for (int i = 0; i < home_dialog.buttons; ++i)
            if (home_dialog_button(i).contains(px, py)) return i;
        return -1;
    }
    float home_dialog_max_scroll() const {
        return std::max(0.f, home_dialog.content_h - home_dialog_box().content_h);
    }

    shell_app::AppScreen app_screen;
    shell_app::Canvas app_canvas() const noexcept {
        return {cw, ch, cx0, cy0, edge_left(), edge_bottom(), float(ss)};
    }
    void wire_app_screen() {
        app_screen.on_row = [](const std::string& app, int key, int row) {
            emit_app_event(&app_row_callback, app, key, row, true);
        };
        app_screen.on_back = [](const std::string& app, int key) {
            emit_app_event(&app_back_callback, app, key, 0, false);
        };
        app_screen.on_sound = [](int id) { emit_ui_sound(id); };
        app_screen.back_icon = 0x352ffde1u;
        app_screen.back_bg = 0xfb2979d5u;
        app_screen.back_highlight = 0xc903feecu;
        app_screen.options_icon = 0x4fdb2f08u;
        app_screen.slider_base = progress_base_id;
        app_screen.slider_knob = 0x375407d1u;
    }
    void apply_pending_app_pages() {
        std::vector<PendingAppPage> pages;
        bool close = false;
        bool enter_edit = false;
        std::vector<PendingAppPopup> popups;
        {
            const std::lock_guard lock_guard(status_mutex);
            pages.swap(pending_app_pages);
            popups.swap(pending_app_popups);
            close = pending_app_close;
            pending_app_close = false;
            enter_edit = pending_enter_home_edit;
            pending_enter_home_edit = false;
        }
        for (auto& p : pages)
            app_screen.show(std::move(p.page), static_cast<shell_app::Transition>(p.transition));
        if (close) { app_screen.close(); app_popup.open = false; }
        if (!pages.empty()) app_popup.open = false;
        for (auto& popup : popups) open_app_popup(std::move(popup));
        if (enter_edit) {
            // The application leaves, Home comes forward (open LiveAreas stay) in edit mode.
            app_screen.close();
            livearea_deck.slide_to_home();
            edit_visual.set_edit_mode(true);
        }
    }

    // Title launch transition: the shell fades out to black and the PAF busy indicator runs
    // until the game takes the display (the surface goes away with this Window).
    // PROVISIONAL: 300 ms linear fade, centred 72 px busy indicator (the busy profile of the
    // startup screen); the firmware's own launch curve is not traced yet.
    float launch_fade = -1.f;  // < 0: no launch in progress
    emucorev::paf::BusyIndicator launch_busy{72, 16};
    bool launching() const noexcept { return launch_fade >= 0.f; }
    void step_launch(float elapsed) {
        const int request = native_launch_request.exchange(0);
        if (request == 1 && !launching()) { launch_fade = 0.f; launch_busy.start(); }
        if (request == 2 && launching()) { launch_fade = -1.f; launch_busy.stop(); }
        if (!launching()) return;
        launch_fade = std::min(1.f, launch_fade + elapsed / 0.3f);
        launch_busy.tick(elapsed);
    }
    void draw_launch_overlay() {
        if (!launching()) return;
        sprites_begin();
        sprites->draw(0, -cx0, -cy0, cw, ch, {0.f, 0.f, 0.f, launch_fade});
        const auto& busy = launch_busy.snapshot();
        if (busy.state == emucorev::paf::BusyState::idle) return;
        for (const auto& dot : busy.dots)
            if (dot.size > 0 && dot.alpha)
                sprites->draw(busy_ball_image_id, 480 + dot.x - dot.size * .5f, 272 - dot.y - dot.size * .5f,
                    dot.size, dot.size, {busy_ball_tint[0], busy_ball_tint[1], busy_ball_tint[2],
                        float(dot.alpha) * (1.f / 255.f) * launch_fade});
    }

    // Notification indicator balloon (top-right orb).
    bool notif_open = false;
    float notif_blend = 0.f;
    // Guest transfers in the notification list: render-thread copy of host_transfers (newest first).
    std::vector<shell_transfers::Entry> transfers;
    // Home bubbles of titles with an active transfer: title id -> bar fill (newest transfer wins).
    std::unordered_map<std::string, float> transfer_bubble_fraction;
    std::uint64_t applied_transfers_revision = 0;
    std::unordered_set<std::string> transfers_seen;
    float transfer_clock = 0.f;
    float notif_scroll = 0.f;
    bool notif_touch = false, notif_touch_moved = false;
    float notif_touch_x = 0.f, notif_touch_y = 0.f, notif_touch_last_y = 0.f;
    int notif_press_entry = -1, notif_press_button = -1;
    // PROVISIONAL (a request beyond the firmware): swiping a finished or failed card sideways throws it out
    // (slide out, the rest pulls up), and the Clear All button under the list removes all of those.
    struct NotifRemoval { std::string key; float dir = 1.f, from = 0.f, t = 0.f, delay = 0.f; };
    std::vector<NotifRemoval> notif_removals;
    int notif_swipe_cand = -1, notif_swipe_idx = -1;   // the card under the finger, the card being dragged sideways
    float notif_swipe_dx = 0.f;
    bool notif_press_clear = false;
    bool notif_removing(const std::string& key) const {
        return std::any_of(notif_removals.begin(), notif_removals.end(), [&](const auto& r) { return r.key == key; });
    }
    bool notif_clearable() const {
        return notif_confirm_key.empty() && std::any_of(transfers.begin(), transfers.end(), [&](const auto& t) {
            return shell_transfers::can_dismiss(t.phase) && !notif_removing(t.key); });
    }
    void start_notif_removal(const std::string& key, float dir, float from, float delay) {
        if (notif_removing(key)) return;
        notif_removals.push_back({key, dir, from, 0.f, delay});
    }
    // Slide / alpha / collapse (0..1) of a card that is leaving.
    void notif_removal_state(const std::string& key, float& slide, float& alpha, float& collapse) const {
        slide = 0.f; alpha = 1.f; collapse = 0.f;
        for (const auto& r : notif_removals) {
            if (r.key != key) continue;
            const float t = std::max(0.f, r.t - r.delay);
            const float k = std::clamp(t / shell_transfers::kRemoveSeconds, 0.f, 1.f);
            const float e = emucorev::paf::evaluate_curve(emucorev::paf::AnimationCurve::quadratic_out, k);
            slide = r.from + r.dir * (shell_transfers::kListWidth - r.from * r.dir) * e;
            alpha = 1.f - k;
            collapse = emucorev::paf::evaluate_curve(emucorev::paf::AnimationCurve::quadratic_out,
                std::clamp((t - 0.1f) / (shell_transfers::kRemoveSeconds - 0.1f), 0.f, 1.f));
        }
    }
    void step_notif(float elapsed) {
        for (auto& r : notif_removals) r.t += elapsed;
        std::vector<std::string> done;
        for (const auto& r : notif_removals)
            if (r.t - r.delay >= shell_transfers::kRemoveSeconds) done.push_back(r.key);
        for (const auto& key : done) {
            notif_removals.erase(std::remove_if(notif_removals.begin(), notif_removals.end(),
                [&](const auto& r) { return r.key == key; }), notif_removals.end());
            finish_transfer(key, "dismiss");
        }
        if (!notif_touch && notif_swipe_idx >= 0) {
            notif_swipe_dx *= std::pow(0.75f, elapsed * 60.f);  // a card released short of the distance springs back
            if (std::abs(notif_swipe_dx) < 1.f) { notif_swipe_dx = 0.f; notif_swipe_idx = -1; }
        }
    }
    void clear_all_notifications() {
        float delay = 0.f;
        for (const auto& t : transfers) {
            if (!shell_transfers::can_dismiss(t.phase) || notif_removing(t.key)) continue;
            start_notif_removal(t.key, 1.f, 0.f, delay);
            delay += 0.04f;
        }
        emit_ui_sound(sound_decide);
    }
    std::string notif_confirm_key; // entry whose "Do you want to cancel this download?" is shown
    // Cancelled/dismissed here: hidden until the host's list no longer has them.
    std::unordered_set<std::string> finished_transfer_keys;

    GLuint focus_ring_tex = 0;
    std::uint64_t focus_ring_rev = 0;
    std::uint64_t applied_home_catalog_revision = 0;
    std::vector<emucorev::paf::BubbleVertex> bubble_vertices;
    std::vector<std::uint16_t> bubble_indices;
    std::vector<std::uint8_t> bubble_environment;
    std::vector<std::uint8_t> reference_icon;
    GLuint lock_page = 0, lock_corner = 0, lock_exp = 0, lock_empty_bg = 0;
    std::array<std::uint64_t, 4> lock_texture_revisions{};
    std::array<unsigned, 4> lock_texture_widths{}, lock_texture_heights{};
    emucorev::paf::PageTurnMesh lock_mesh;
    std::array<float, 112> lock_top_material{};
    std::array<float, 48> lock_bottom_material{};
    std::array<float, 36> lock_empty_material{};
    emucorev::paf::PageTurnMaterialStyle lock_material_style{};
    emucorev::paf::PageTurnEffectStyle lock_effect_style{};
    bool lock_ready = false;
    emucorev::paf::PagePoint lock_point{0.f, 0.f};
    emucorev::paf::PageTurnLayout lock_layout{};
    emucorev::paf::PagePoint drag_initial{0.f, 0.f};
    emucorev::paf::PagePoint drag_offset{0.f, 0.f};
    bool is_dragging = false;

    enum class LockAnimState { idle, returning, peeling, unlocked };
    LockAnimState lock_anim_state = LockAnimState::idle;
    float anim_elapsed = 0.f;
    float anim_duration = 0.f;
    emucorev::paf::PagePoint anim_start_point{0.f, 0.f};
    emucorev::paf::PagePoint anim_target_point{0.f, 0.f};
    float lock_page_alpha = 1.f;
    float lock_exit_z = 0.f;

    std::unordered_map<std::uint32_t, std::uint64_t> uploaded_images;
    std::uint64_t uploaded_revision = 0;
    unsigned frames_drawn = 0, upload_backlog = 0;
    FramePerf perf;
    std::array<float, 96> vertex{};
    std::array<float, 96> base_vertex{};
    std::array<float, 10> material{};
    emucorev::paf::BubbleBasis initial_basis{};
    float initial_phase = 0;

    ~Window() {
        const int scene = preview_scene.load();
        if ((scene == 2 || scene == 3) && (home_visible || lock_anim_state == LockAnimState::unlocked)
            && !session_reset_requested.load()) {
            ShellSession session;
            session.unlocked = true;
            session.deck = livearea_deck;
            session.focus_page = home_focus_page;
            session.focus_slot = home_focus_slot;
            // Pages the host published but this surface never applied belong to the session too.
            apply_pending_app_pages();
            session.app = app_screen;
            session.app.settle();
            shell_session = std::move(session);
            publish_session_state();
        }
        // GPU resources must die before their context, including partial init.
        if (context != EGL_NO_CONTEXT && surface != EGL_NO_SURFACE)
            eglMakeCurrent(display, surface, surface, context);
        // Catalog bubble renderers own GL objects; destroy them while their
        // originating context is current, before EGL teardown below.
        catalog_bubble_renderers.clear();
        bubble_shared.reset();
        bubble_env.reset();
        focus_cursor.reset();
        wave.reset();
        bubble.reset();
        sprites.reset();
        livearea_pageturn.reset();
        lock.reset();
        if (livearea_fbo) glDeleteFramebuffers(1, &livearea_fbo);
        if (livearea_tex) glDeleteTextures(1, &livearea_tex);
        if (focus_ring_tex) glDeleteTextures(1, &focus_ring_tex);
        if (lock_page) glDeleteTextures(1, &lock_page);
        if (lock_corner) glDeleteTextures(1, &lock_corner);
        if (lock_exp) glDeleteTextures(1, &lock_exp);
        if (lock_empty_bg) glDeleteTextures(1, &lock_empty_bg);
        if (target) glDeleteFramebuffers(1, &target);
        if (depth) glDeleteRenderbuffers(1, &depth);
        if (color) glDeleteTextures(1, &color);
        if (display != EGL_NO_DISPLAY) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
            if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
            eglTerminate(display);
        }
    }

    static ShellSession session_from_state(const shell_session::State& state) {
        ShellSession session;
        session.unlocked = state.unlocked;
        session.focus_page = state.focus_page;
        session.focus_slot = state.focus_slot;
        std::vector<std::pair<std::string, int>> tabs;
        {
            const std::lock_guard lock_guard(status_mutex);
            for (const auto& title : state.tabs) {
                const auto found = std::find_if(home_catalog.begin(), home_catalog.end(),
                    [&](const HomeCatalogItem& item) { return item.id == title; });
                tabs.emplace_back(title, found == home_catalog.end() ? -1
                    : static_cast<int>(found - home_catalog.begin()));
            }
        }
        session.deck.restore(tabs, state.active);
        return session;
    }

    shell_session::State session_state() const {
        shell_session::State state;
        state.unlocked = true;
        state.focus_page = home_focus_page;
        state.focus_slot = home_focus_slot;
        state.active = livearea_deck.active_tab_index();
        for (const auto& tab : livearea_deck.tabs()) state.tabs.push_back(tab.title_id);
        return state;
    }

    void publish_session_state() {
        if (session_reset_requested.load()) return;
        published_state = session_state();
        const auto text = shell_session::serialize(published_state);
        const std::lock_guard lock_guard(status_mutex);
        published_session_text = text;
    }

    // Cheap per-frame check; builds and publishes text only when the persisted fields changed.
    void publish_session_if_changed() {
        const bool unlocked = preview_scene.load() == 3 || lock_anim_state == LockAnimState::unlocked;
        if (!unlocked) return;
        bool same = published_state.unlocked && published_state.focus_page == home_focus_page
            && published_state.focus_slot == home_focus_slot
            && published_state.active == livearea_deck.active_tab_index()
            && published_state.tabs.size() == livearea_deck.tabs().size();
        for (std::size_t i = 0; same && i < published_state.tabs.size(); ++i)
            same = published_state.tabs[i] == livearea_deck.tabs()[i].title_id;
        if (!same) publish_session_state();
    }

    void initialize(android_app* app) {
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        EGLint major, minor, count;
        if (!eglInitialize(display, &major, &minor)) throw std::runtime_error("Cannot initialize preview EGL");
        constexpr EGLint config_attributes[]{EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE,
            EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
        EGLConfig config;
        if (!eglChooseConfig(display, config_attributes, &config, 1, &count) || !count)
            throw std::runtime_error("No preview EGL configuration");
        EGLint format;
        eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &format);
        ANativeWindow_setBuffersGeometry(app->window, 0, 0, format);
        surface = eglCreateWindowSurface(display, config, app->window, nullptr);
        constexpr EGLint context_attributes[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attributes);
        if (!eglMakeCurrent(display, surface, surface, context)) throw std::runtime_error("Cannot activate preview context");
        eglSwapInterval(display, 1);

        // Busy preview is isolated; lock and Home scenes share this original
        // bubble mesh, material, and environment resource set.
        if (preview_scene.load() == 0 || preview_scene.load() == 2 || preview_scene.load() == 3) {
            // The bubble mesh and base material are generated in process (no pack files).
            auto reference = emucorev::paf::bubble_reference();
            bubble_vertices = std::move(reference.vertices);
            bubble_indices = std::move(reference.indices);
            std::copy(reference.vertex_uniforms.begin(), reference.vertex_uniforms.end(), vertex.begin());
            base_vertex = vertex;
            initial_phase = std::atan2(vertex[14 * 4 + 1], vertex[14 * 4]);
            initial_basis = emucorev::paf::bubble_wobble_basis(std::cos(initial_phase), std::sin(initial_phase), 1);
            std::copy(reference.fragment_uniforms.begin(), reference.fragment_uniforms.end(), material.begin());
            bubble_environment = emucorev::paf::bubble_environment_map();
            reference_icon = emucorev::paf::bubble_placeholder_icon();
            if (preview_scene.load() == 0) {
                bubble = std::make_unique<emucorev::paf::BubbleRenderer>(
                    emucorev::paf::opaque_bubble_vertex_shader(), emucorev::paf::opaque_bubble_fragment_shader(),
                    bubble_vertices, bubble_indices,
                    emucorev::paf::BubbleImage{128, 128, reference_icon},
                    emucorev::paf::BubbleImage{64, 64, bubble_environment});
            }
        }
        sprites = std::make_unique<emucorev::paf::SpriteRenderer>();
        if (preview_scene.load() == 2 || preview_scene.load() == 3) {
            bubble_env = std::make_unique<emucorev::paf::BubbleEnvRenderer>();
            focus_cursor = std::make_unique<emucorev::paf::FocusCursorRenderer>();
            livearea_pageturn = std::make_unique<emucorev::paf::PageTurnRenderer>(
                emucorev::paf::PageSurfaceShaders{emucorev::paf::page_turn_bottom_vertex_shader(),
                    emucorev::paf::page_turn_bottom_fragment_shader()},
                emucorev::paf::PageSurfaceShaders{emucorev::paf::page_turn_top_vertex_shader(),
                    emucorev::paf::page_turn_top_fragment_shader()});
            glGenTextures(1, &livearea_tex);
            glBindTexture(GL_TEXTURE_2D, livearea_tex);
            glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, 840, 500);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glGenFramebuffers(1, &livearea_fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, livearea_fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, livearea_tex, 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                throw std::runtime_error("Cannot create 840x500 LiveArea sheet framebuffer");
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
        if (preview_scene.load() == 2) {
            lock = std::make_unique<emucorev::paf::PageTurnRenderer>(
                emucorev::paf::PageSurfaceShaders{emucorev::paf::page_turn_bottom_round_vertex_shader(),
                    emucorev::paf::page_turn_bottom_round_fragment_shader()},
                emucorev::paf::PageSurfaceShaders{emucorev::paf::page_turn_top_round_vertex_shader(),
                    emucorev::paf::page_turn_top_round_fragment_shader()},
                emucorev::paf::PageSurfaceShaders{},
                emucorev::paf::PageSurfaceShaders{emucorev::paf::page_turn_empty_back_vertex_shader(),
                    emucorev::paf::page_turn_empty_back_fragment_shader()});

            lock_anim_state = LockAnimState::idle;
            lock_page_alpha = 1.f;
            lock_exit_z = 0.f;
            lock_layout = emucorev::paf::page_turn_layout(lock_page_config.size,
                lock_page_config.fold_fraction, lock_page_config.corner_aspect);
            update_lock_fold(lock_fold_point(lock_layout.rest));
        }
        home_visible = preview_scene.load() == 3;

        EGLint sw = 0, sh = 0;
        eglQuerySurface(display, surface, EGL_WIDTH, &sw);
        eglQuerySurface(display, surface, EGL_HEIGHT, &sh);
        ensure_canvas(sw, sh);

        wire_app_screen();
        // A launch transition never carries over to a new surface (the shell is back).
        native_launch_request.store(0);
        if (preview_scene.load() == 2 || preview_scene.load() == 3) {
            // A session persisted by the host (process death) applies once; the user having left
            // the shell discards whatever this process still remembers.
            if (session_reset_requested.exchange(false)) shell_session.reset();
            std::optional<shell_session::State> restore;
            {
                const std::lock_guard lock_guard(status_mutex);
                restore = std::move(pending_session_restore);
                pending_session_restore.reset();
            }
            if (!shell_session && restore && restore->unlocked) shell_session = session_from_state(*restore);
        }
        if ((preview_scene.load() == 2 || preview_scene.load() == 3) && shell_session) {
            livearea_deck = shell_session->deck;
            home_focus_page = shell_session->focus_page;
            home_focus_slot = shell_session->focus_slot;
            app_screen = shell_session->app;
            wire_app_screen();
            if (shell_session->unlocked) {
                lock_anim_state = LockAnimState::unlocked;
                home_visible = true;
                home_enter_elapsed = 1.f;
                // The host may be paused before the first tick: keep what it stores current.
                publish_session_state();
            }
        }
    }

    // 1x rasterization at the original UI density: the logical canvas keeps
    // 544 rows (or 960 columns on narrower panels) and extends the other axis
    // to the display aspect.
    void ensure_canvas(EGLint width, EGLint height) {
        float w = 960.f, h = 544.f;
        const bool original_area = display_area_mode.load() == 1;
        if (width > 0 && height > 0 && !original_area) {
            const float aspect = float(width) / float(height);
            if (aspect >= 960.f / 544.f) w = std::min(std::round(544.f * aspect), 1600.f);
            else h = std::min(std::round(960.f / aspect), 900.f);
        }
        float l = 0, t = 0, r = 0, b = 0;
        if (width > 0 && height > 0) {
            std::array<float, 8> area{};
            { const std::lock_guard lock_guard(status_mutex); area = safe_area_px; }
            const float scale = std::min(float(width) / w, float(height) / h);
            // A rounded corner of radius R clips content at distance d from an
            // edge by R - sqrt(R^2 - (R - d)^2); probe the status bar centre line.
            auto corner = [&](float radius_px) {
                const float d = 16.f * scale;
                if (radius_px <= d) return 0.f;
                const float k = radius_px - d;
                return (radius_px - std::sqrt(radius_px * radius_px - k * k)) / scale;
            };
            if (!original_area) {
                l = std::max(area[0] / scale, std::max(corner(area[4]), corner(area[7])));
                r = std::max(area[2] / scale, std::max(corner(area[5]), corner(area[6])));
                t = area[1] / scale;
                b = area[3] / scale;
            }
            surf_scale = scale;
            orb_scale = original_area ? 1.f : 1.f + std::clamp(area[5] / scale / 72.f, 0.f, 0.45f);
            surface_w = width;
            surface_h = height;
        }
        safe_l = l; safe_r = r; safe_t = t; safe_b = b;
        const bool resized = cw != w || ch != h;
        cw = w; ch = h;
        cx0 = (w - 960.f) * .5f;
        cy0 = (h - 544.f) * .5f;
        ss = surf_scale >= 1.6f ? 2 : 1;
        const int tw = int(w) * ss, th = int(h) * ss;
        // Lock PageTurn transforms bake the canvas projection; rebuild them.
        if (resized && lock && lock_mesh.vertex_count) update_lock_fold(lock_point);
        if (tw == target_w && th == target_h && target) return;
        if (target) glDeleteFramebuffers(1, &target);
        if (depth) glDeleteRenderbuffers(1, &depth);
        if (color) glDeleteTextures(1, &color);
        target = depth = color = 0;
        glGenTextures(1, &color);
        glBindTexture(GL_TEXTURE_2D, color);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, tw, th);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, tw, th);
        glGenFramebuffers(1, &target);
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Cannot create 1x preview framebuffer");
        target_w = tw;
        target_h = th;
    }

    // Maps a physical touch point to the original 960x544 content space.
    std::pair<float, float> to_content(float raw_x, float raw_y) const {
        const float ox = (float(surface_w) - cw * surf_scale) * .5f;
        const float oy = (float(surface_h) - ch * surf_scale) * .5f;
        return {(raw_x - ox) / surf_scale - cx0, (raw_y - oy) / surf_scale - cy0};
    }

    void set_phase(float phase) {
        const auto basis = emucorev::paf::bubble_wobble_basis(std::cos(phase), std::sin(phase), 1);
        // Development placement retains the supplied reference transform while
        // applying the recovered cone motion relative to its initial basis.
        // This is not yet the shell's complete per-widget animation controller.
        std::array<std::array<float, 3>, 3> delta{};
        for (unsigned row = 0; row < 3; ++row)
            for (unsigned column = 0; column < 3; ++column)
                for (unsigned axis = 0; axis < 3; ++axis)
                    delta[row][column] += basis[axis][row] * initial_basis[axis][column];
        for (const unsigned first : {4u, 12u})
            for (unsigned column = first; column < first + 3; ++column)
                for (unsigned row = 0; row < 3; ++row) {
                    float value = 0;
                    for (unsigned axis = 0; axis < 3; ++axis)
                        value += delta[row][axis] * base_vertex[column * 4 + axis];
                    vertex[column * 4 + row] = value;
                }
    }

    emucorev::paf::PagePoint lock_render_size() const {
        return {lock_page_config.size.x - 2.f * lock_page_config.margin.x,
            lock_page_config.size.y - 2.f * lock_page_config.margin.y};
    }

    emucorev::paf::PagePoint lock_fold_point(emucorev::paf::PagePoint centered_page_point) const {
        const auto inner_aspect = emucorev::paf::page_turn_normalized_aspect(lock_render_size());
        const emucorev::paf::PagePoint root_position{
            (centered_page_point.x + lock_page_config.size.x * .5f) / lock_page_config.size.x,
            (centered_page_point.y + lock_page_config.size.y * .5f) / lock_page_config.size.y};
        return {root_position.x * inner_aspect.x, root_position.y * inner_aspect.y};
    }

    emucorev::paf::PageTurnPose lock_pose() const {
        emucorev::paf::PageTurnPose pose{};
        pose.position = {lock_page_config.position.x, lock_page_config.position.y, 0.f};
        return pose;
    }

    emucorev::paf::PageTurnMatrix lock_projection() const {
        const float zoom = 1.f / std::max(0.25f, 1.f - lock_exit_z / 960.f);
        return {(2.f / cw) * zoom, 0.f, 0.f, 0.f,
            0.f, (2.f / ch) * zoom, 0.f, 0.f,
            0.f, 0.f, 0.f, 0.f,
            0.f, 0.f, 0.f, 1.f};
    }

    void persist_home_layout() const {
        if (home_catalog_ids.empty()) return;
        emit_save_home_layout(desktop.serialize_layout(home_catalog_ids));
    }

    emucorev::paf::HomeScreenPoint entry_screen_position(
        int page, int slot, const std::string& entry_id, float offset_x = 0.f) const {
        const auto base = emucorev::paf::home_slot_screen_position(
            page, slot, home_scroll.scroll_y());
        const auto it = bubble_slots.find(entry_id);
        emucorev::paf::HomeScreenPoint float_off{};
        if (it != bubble_slots.end()) {
            float_off = emucorev::paf::bubble_float_offset(it->second.float_state);
        }
        const float lift_y = edit_visual.edit_wiggle_lift_y(page, slot);
        return {base.x + float_off.x + offset_x, base.y + float_off.y + lift_y};
    }

    void ensure_focus_ring_texture() {
        ECV_RENDER_TIMER("ensure_focus_ring_texture");
        const std::lock_guard lock_guard(status_mutex);
        const auto it = host_images.find(home_focus_ring_image_id);
        if (it == host_images.end()) return;
        const auto& src = it->second;
        if (focus_ring_tex && focus_ring_rev == src.revision) return;
        if (!focus_ring_tex) glGenTextures(1, &focus_ring_tex);
        glBindTexture(GL_TEXTURE_2D, focus_ring_tex);
        if (focus_ring_rev != 0) {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, src.width, src.height,
                GL_RGBA, GL_UNSIGNED_BYTE, src.rgba.data());
        } else {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, src.width, src.height, 0,
                GL_RGBA, GL_UNSIGNED_BYTE, src.rgba.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        focus_ring_rev = src.revision;
    }

    void sync_visual_slots_with_desktop() {
        std::unordered_map<std::string, BubbleVisualSlot> next;
        for (int p = 0; p < desktop.page_count(); ++p) {
            for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                const auto* entry = desktop.entry_at(p, s);
                if (!entry) continue;
                const auto existing = bubble_slots.find(entry->id);
                if (existing != bubble_slots.end()) {
                    next.emplace(entry->id, existing->second);
                } else {
                    BubbleVisualSlot slot_vis{};
                    slot_vis.float_state = emucorev::paf::make_bubble_float_state(
                        p, s, home_scroll.scroll_y());
                    slot_vis.wobble_phase_offset = static_cast<float>(s) * 0.73f
                        + static_cast<float>(p) * 1.41f;
                    next.emplace(entry->id, slot_vis);
                }
            }
        }
        bubble_slots = std::move(next);
    }

    bool ensure_home_initialized() {
        std::vector<HomeCatalogItem> catalog;
        std::uint64_t cat_rev = 0;
        std::uint64_t layout_rev = 0;
        std::string layout_str;
        {
            const std::lock_guard lock_guard(status_mutex);
            cat_rev = home_catalog_revision;
            layout_rev = persisted_home_layout_revision;
            if (!cat_rev) return false;
            if (cat_rev == applied_home_catalog_revision
                && layout_rev == applied_home_layout_revision) {
                return true;
            }
            if (cat_rev != applied_home_catalog_revision) catalog = home_catalog;
            if (layout_rev != applied_home_layout_revision) layout_str = persisted_home_layout;
        }
        if (cat_rev != applied_home_catalog_revision) {
            home_catalog_items = std::move(catalog);
            home_catalog_ids.clear();
            home_catalog_ids.reserve(home_catalog_items.size());
            for (const auto& item : home_catalog_items) home_catalog_ids.push_back(item.id);
            catalog_bubble_renderers.clear();
            catalog_bubble_renderers.resize(home_catalog_items.size());
            desktop.sync_with_catalog(home_catalog_ids);
            std::erase_if(removing_bubbles, [&](const auto& removing) {
                return std::find(home_catalog_ids.begin(), home_catalog_ids.end(), removing.first)
                    == home_catalog_ids.end(); });
            applied_home_catalog_revision = cat_rev;
            // Open LiveAreas follow their title when the catalog changed (a restored or carried-over
            // session may predate installs/uninstalls); vanished titles close.
            if (livearea_deck.tab_count() > 0)
                livearea_deck.remap_catalog([&](const std::string& id) {
                    const auto found = std::find(home_catalog_ids.begin(), home_catalog_ids.end(), id);
                    return found == home_catalog_ids.end() ? -1 : static_cast<int>(found - home_catalog_ids.begin());
                });
        }
        if (layout_rev != applied_home_layout_revision) {
            if (!layout_str.empty()) {
                desktop.apply_serialized_layout(layout_str, home_catalog_ids);
            }
            applied_home_layout_revision = layout_rev;
        }
        sync_visual_slots_with_desktop();
        const auto* focused = desktop.entry_at(home_focus_page, home_focus_slot);
        if (!focused) {
            const auto first_occ = desktop.find_first_occupied(0);
            home_focus_page = first_occ.first;
            home_focus_slot = first_occ.second;
        }
        home_scroll.set_page_count(desktop.page_count());
        home_page = std::clamp(home_focus_page, 0, desktop.page_count() - 1);
        home_scroll.jump_to_page(home_page);
        return true;
    }

    emucorev::paf::BubbleRenderer* ensure_catalog_bubble_renderer(int catalog_index) {
        if (catalog_index < 0 || static_cast<std::size_t>(catalog_index) >= home_catalog_items.size())
            return nullptr;
        auto& slot_ptr = catalog_bubble_renderers[static_cast<std::size_t>(catalog_index)];
        if (slot_ptr) return slot_ptr.get();
        // One program/mesh for every bubble (compiled once per GL context, not per game).
        if (!bubble_shared)
            bubble_shared = emucorev::paf::make_bubble_shared(
                emucorev::paf::opaque_bubble_vertex_shader(), emucorev::paf::opaque_bubble_fragment_shader(),
                bubble_vertices, bubble_indices, emucorev::paf::BubbleImage{64, 64, bubble_environment});
        {
            // The icon goes straight from the host image to the GPU; no per-bubble copy of its pixels.
            const std::lock_guard lock_guard(status_mutex);
            const auto image = host_images.find(
                home_catalog_items[static_cast<std::size_t>(catalog_index)].icon_image_id);
            if (image == host_images.end()) return nullptr;
            slot_ptr = std::make_unique<emucorev::paf::BubbleRenderer>(bubble_shared,
                emucorev::paf::BubbleImage{image->second.width, image->second.height, image->second.rgba});
        }
        return slot_ptr.get();
    }

    std::array<float, 96> home_bubble_transform(float phase, float phase_offset,
        float screen_x, float screen_y, float scale,
        float spin_y_rad = 0.f, float roll_z_rad = 0.f) const {
        auto output = base_vertex;
        const float item_phase = phase + phase_offset;
        const auto basis = emucorev::paf::bubble_wobble_basis(std::cos(item_phase), std::sin(item_phase), 1.f);
        std::array<std::array<float, 3>, 3> rot{};
        for (unsigned row = 0; row < 3; ++row)
            for (unsigned column = 0; column < 3; ++column)
                for (unsigned axis = 0; axis < 3; ++axis)
                    rot[row][column] += basis[axis][row] * initial_basis[axis][column];

        auto mul_left = [&](const std::array<std::array<float, 3>, 3>& lhs) {
            std::array<std::array<float, 3>, 3> out{};
            for (unsigned r = 0; r < 3; ++r)
                for (unsigned c = 0; c < 3; ++c)
                    for (unsigned k = 0; k < 3; ++k)
                        out[r][c] += lhs[r][k] * rot[k][c];
            rot = out;
        };
        if (std::abs(spin_y_rad) > 1.0e-4f) {
            const float cy = std::cos(spin_y_rad), sy = std::sin(spin_y_rad);
            mul_left({{{cy, 0.f, sy}, {0.f, 1.f, 0.f}, {-sy, 0.f, cy}}});
        }
        if (std::abs(roll_z_rad) > 1.0e-4f) {
            const float cz = std::cos(roll_z_rad), sz = std::sin(roll_z_rad);
            mul_left({{{cz, -sz, 0.f}, {sz, cz, 0.f}, {0.f, 0.f, 1.f}}});
        }

        for (const unsigned first : {4u, 12u})
            for (unsigned column = first; column < first + 3; ++column)
                for (unsigned row = 0; row < 3; ++row) {
                    float value = 0;
                    for (unsigned axis = 0; axis < 3; ++axis)
                        value += rot[row][axis] * base_vertex[column * 4 + axis];
                    output[column * 4 + row] = (first == 4u) ? (value * scale) : value;
                }

        // Keep the bubble's original pixel size on the adaptive canvas.
        output[0] *= 960.f / cw;
        output[5] *= 544.f / ch;
        const float depth = output[7 * 4 + 2];
        const float clip_w = output[2 * 4 + 3] * depth + output[3 * 4 + 3];
        const float ndc_x = ((screen_x + cx0) / (cw * .5f)) - 1.f;
        const float ndc_y = 1.f - ((screen_y + cy0) / (ch * .5f));
        output[7 * 4] = ndc_x * clip_w / output[0];
        output[7 * 4 + 1] = ndc_y * clip_w / output[5];
        return output;
    }

    void draw_nine_slice(std::uint32_t tex_id, float cx, float cy, float w, float h,
        std::uint16_t tex_w, std::uint16_t tex_h, std::uint16_t mh, std::uint16_t mv,
        std::array<float, 2> div_h, std::array<float, 2> div_v,
        std::array<float, 4> tint = {1.f, 1.f, 1.f, 1.f}) {
        emucorev::paf::PlaneDivSpec spec{};
        spec.size_x = w;
        spec.size_y = h;
        spec.tex_width = static_cast<std::int16_t>(tex_w);
        spec.tex_height = static_cast<std::int16_t>(tex_h);
        spec.div_mode = emucorev::paf::PlaneDivMode::Grid3x3;
        spec.div_ratio_h = div_h;
        spec.div_ratio_v = div_v;
        spec.margin_left = spec.margin_right = mh;
        spec.margin_top = spec.margin_bottom = mv;
        const auto quads = emucorev::paf::build_plane_div_screen_quads(spec, cx, cy);
        for (const auto& q : quads) {
            sprites->draw_patch(tex_id, q.x, q.y, q.width, q.height,
                q.u, q.v, q.uv_width, q.uv_height, tint);
        }
    }

    // A PAF planeobj with its texture division (plane_div), centred at (cx, cy).
    void draw_plane_div(std::uint32_t tex_id, float cx, float cy, float w, float h,
        std::uint16_t tex_w, std::uint16_t tex_h, emucorev::paf::PlaneDivMode mode, std::uint16_t mh,
        std::uint16_t mv, std::array<float, 2> div_h, std::array<float, 2> div_v, std::array<float, 4> tint) {
        emucorev::paf::PlaneDivSpec spec{};
        spec.size_x = w;
        spec.size_y = h;
        spec.tex_width = static_cast<std::int16_t>(tex_w);
        spec.tex_height = static_cast<std::int16_t>(tex_h);
        spec.div_mode = mode;
        spec.div_ratio_h = div_h;
        spec.div_ratio_v = div_v;
        spec.margin_left = spec.margin_right = mh;
        spec.margin_top = spec.margin_bottom = mv;
        for (const auto& q : emucorev::paf::build_plane_div_screen_quads(spec, cx, cy))
            sprites->draw_patch(tex_id, q.x, q.y, q.width, q.height, q.u, q.v, q.uv_width, q.uv_height, tint);
    }

    // Title images of a folder (host-rendered per title: bubble label, open view pill). The host is
    // asked once per title; until its images arrive the shared default label is used.
    struct FolderLabel { int slot = 0; std::string title; bool requested = false; std::uint64_t pill_revision = 0; };
    std::unordered_map<std::string, FolderLabel> folder_labels;
    static constexpr int kFolderLabelSlots = 64;
    static constexpr std::uint32_t kFolderTitleImageBase = 48000u;
    std::pair<std::uint32_t, std::uint32_t> folder_label_images(const emucorev::paf::HomeSlotEntry& entry) {
        const std::pair<std::uint32_t, std::uint32_t> fallback{folder_label_image_id, folder_pill_title_image_id};
        auto it = folder_labels.find(entry.id);
        if (it == folder_labels.end()) {
            if (static_cast<int>(folder_labels.size()) >= kFolderLabelSlots) return fallback;
            it = folder_labels.emplace(entry.id, FolderLabel{static_cast<int>(folder_labels.size()), {}, false}).first;
        }
        auto& label = it->second;
        if (label.title != entry.title) { label.title = entry.title; label.requested = false; }
        const std::uint32_t bubble = kFolderTitleImageBase + static_cast<std::uint32_t>(label.slot) * 2u;
        bool ready = false;
        {
            const std::lock_guard lock_guard(status_mutex);
            const auto b = host_images.find(bubble), pill = host_images.find(bubble + 1u);
            const bool present = b != host_images.end() && pill != host_images.end();
            if (!label.requested) label.pill_revision = pill != host_images.end() ? pill->second.revision : 0;
            ready = label.requested && present && pill->second.revision != label.pill_revision;
        }
        if (!label.requested) {
            label.requested = true;
            emit_activity_strings(&home_action_callback,
                "folder_label:" + std::to_string(label.slot) + ":" + label.title, &kNoSecondArg);
        }
        return ready ? std::pair<std::uint32_t, std::uint32_t>{bubble, bubble + 1u} : fallback;
    }

    // The option list of the callout (popup list type 3 plates, glow of the pressed item).
    void draw_callout_box(const std::vector<HomeOption>& options, float eb, float offset_x) {
        if (options.empty()) return;
        const auto box = callout_box(options, offset_x);
        draw_popup_balloon(box, eb);
        const std::size_t n = options.size();
        for (std::size_t i = 0; i < n; ++i) {
            // FUN_8134513e plates: single item, else top / middle / bottom.
            const std::size_t kind = n == 1 ? 0 : i == 0 ? 1 : i + 1 == n ? 3 : 2;
            const float row_y = box.top + kOptionItemHeight * static_cast<float>(i);
            draw_plane_div(option_plate_ids[kind], box.cx, row_y + kOptionItemHeight * .5f,
                box.w, kOptionItemHeight, 86, 74, emucorev::paf::PlaneDivMode::Grid3x1, 7, 7,
                {kDiv049, kDiv049}, {0.f, 0.f}, {1.f, 1.f, 1.f, eb});
            if (callout_press == static_cast<int>(i)) {
                sprites->set_additive_blend(true);
                draw_plane_div(option_glow_ids[kind], box.cx, row_y + kOptionItemHeight * .5f,
                    box.w, kOptionItemHeight, 86, 74, emucorev::paf::PlaneDivMode::Grid3x1, 7, 7,
                    {kDiv049, kDiv049}, {0.f, 0.f}, {1.f, 1.f, 1.f, eb});
                sprites->set_additive_blend(false);
            }
            float lw = 0.f, lh = 0.f;
            {
                const std::lock_guard lock_guard(status_mutex);
                if (const auto it = host_images.find(option_label_id(options[i])); it != host_images.end()) {
                    lw = float(it->second.width);
                    lh = float(it->second.height);
                }
            }
            sprites->draw(option_label_id(options[i]), std::round(box.cx - box.w * .5f + kOptionMargin),
                std::round(row_y + (kOptionItemHeight - lh) * .5f), lw, lh, {1.f, 1.f, 1.f, eb});
        }
    }

    void draw_folder_bubble_badge(const emucorev::paf::HomeSlotEntry& entry,
        float bx, float by, float scale, float alpha) {
        const float d = emucorev::paf::kHomeBubbleSize * scale;
        sprites->draw(status_app_chip_mask_id, bx - d * 0.5f, by - d * 0.5f, d, d,
            {0.12f, 0.24f, 0.44f, 0.72f * alpha});
        sprites->draw(folder_icon_id, bx - 38.f * scale, by - 28.f * scale,
            76.f * scale, 57.f * scale, {0.88f, 0.94f, 1.f, 0.52f * alpha});
        const int show_count = std::min(4, static_cast<int>(entry.members.size()));
        for (int m = 0; m < show_count; ++m) {
            const float mx = (m % 2 == 0) ? -19.f * scale : 19.f * scale;
            const float my = (m < 2) ? -18.f * scale : 18.f * scale;
            const std::uint32_t chip_id = home_chip_image_base
                + static_cast<std::uint32_t>(entry.members[static_cast<std::size_t>(m)]);
            const float chip_s = 34.f * scale;
            sprites->draw(chip_id, bx + mx - chip_s * 0.5f, by + my - chip_s * 0.5f,
                chip_s, chip_s, {1.f, 1.f, 1.f, alpha});
        }
    }

    void draw_home_bubbles(float home_offset_x = 0.f, float home_alpha = 1.f,
        int exclude_catalog_idx = -1) {
        if (!ensure_home_initialized() || home_alpha <= 0.005f) return;
        const int pages = desktop.page_count();
        const float scroll_y = home_scroll.scroll_y();
        const int p_min = std::clamp(
            static_cast<int>(std::floor(scroll_y / emucorev::paf::kHomePageHeight)), 0, pages - 1);
        const int p_max = std::clamp(
            static_cast<int>(std::ceil(scroll_y / emucorev::paf::kHomePageHeight)), 0, pages - 1);

        ensure_focus_ring_texture();
        if (bubble_env) bubble_env->capture(color);
        const std::uint32_t env_tex = bubble_env ? bubble_env->texture() : 0u;

        // 1. Edit mode frosted page frames and empty slot indicator dots.
        if (edit_visual.edit_blend > 0.01f) {
            sprites_begin();
            const float eb = edit_visual.edit_blend * home_alpha;
            for (int p = p_min; p <= p_max; ++p) {
                const auto center = emucorev::paf::home_slot_screen_position(p, 5, scroll_y);
                const float page_cy = center.y - 4.f;
                draw_nine_slice(folder_panel_bg_id, 480.f + home_offset_x, page_cy, 888.f, 466.f,
                    64, 64, 16, 16, {0.5f, 0.5f}, {0.5f, 0.5f},
                    {0.85f, 0.92f, 1.f, 0.34f * eb});
                for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                    if (desktop.entry_at(p, s)) continue;
                    const auto sp = emucorev::paf::home_slot_screen_position(p, s, scroll_y);
                    sprites->draw(home_page_dot_active_id, sp.x + home_offset_x - 6.f, sp.y - 6.f,
                        12.f, 12.f, {1.f, 1.f, 1.f, 0.72f * eb});
                }
            }
        }

        // Helper computes entrance stagger slide/scale after lock unlock peel.
        auto enter_params = [&](int slot, float& dx_out, float& s_out, float& a_out) {
            dx_out = 0.f;
            s_out = 1.f;
            a_out = home_alpha;
            if (home_enter_elapsed < 0.36f) {
                const float t = std::clamp(
                    (home_enter_elapsed - 0.12f - static_cast<float>(slot) * 0.016f) / 0.19f,
                    0.f, 1.f);
                const float e = 1.f - (1.f - t) * (1.f - t);
                dx_out = -95.f * (1.f - e);
                s_out = 0.72f + 0.28f * e;
                a_out *= e;
            }
        };
        // A deleted title's bubble shrinks to 0.1 and fades out (kBubbleRemoveSeconds).
        auto removal_params = [&](const std::string& id, float& s_out, float& a_out) {
            const auto it = removing_bubbles.find(id);
            if (it == removing_bubbles.end()) return;
            const float e = emucorev::paf::evaluate_curve(emucorev::paf::AnimationCurve::quadratic_out,
                it->second / kBubbleRemoveSeconds);
            s_out *= 1.f + (0.1f - 1.f) * e;
            a_out *= 1.f - e;
        };
        auto pop_scale = [&](const std::string& id) {
            const auto it = folder_pop.find(id);
            if (it == folder_pop.end()) return 1.f;
            const float t = std::clamp((it->second - kFolderPopDelay) / kFolderPopSeconds, 0.f, 1.f);
            if (t <= 0.f) return 0.f;
            if (t >= 1.f) return 1.f;
            const float p = 1.f - t;
            return 1.f - p * p * (p * 2.70158f - 1.70158f);
        };

        // 2. Render opaque 3D app bubbles (excluding actively dragged or transitioning bubble).
        auto mat_copy = material;
        for (int p = p_min; p <= p_max; ++p) {
            for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                const auto* entry = desktop.entry_at(p, s);
                if (!entry || entry->kind != emucorev::paf::HomeEntryKind::app) continue;
                if (entry->catalog_index == exclude_catalog_idx) continue;
                if (edit_drag_active && p == edit_drag_src_page && s == edit_drag_src_slot) continue;
                auto* renderer = ensure_catalog_bubble_renderer(entry->catalog_index);
                if (!renderer) continue;
                const auto pos = entry_screen_position(p, s, entry->id, home_offset_x);
                float enter_dx = 0.f, enter_s = 1.f, enter_a = 1.f;
                enter_params(s, enter_dx, enter_s, enter_a);
                removal_params(entry->id, enter_s, enter_a);
                if (enter_a <= 0.01f) continue;
                const auto& slot_vis = bubble_slots[entry->id];
                const float roll = edit_visual.edit_wiggle_roll_rad(p, s);
                const auto params = home_bubble_transform(home_motion_phase,
                    slot_vis.wobble_phase_offset, pos.x + enter_dx, pos.y,
                    slot_vis.float_state.press_scale * enter_s, 0.f, roll);
                mat_copy[0] = enter_a;
                renderer->draw(params, mat_copy, env_tex);
            }
        }

        // 3a. Focus halo: the genuine shell draws title text above the cursor ring.
        if (!edit_visual.edit_mode && !edit_visual.folder_open && home_alpha > 0.85f) {
            const auto* focused = desktop.entry_at(home_focus_page, home_focus_slot);
            if (focused && !(focused->kind == emucorev::paf::HomeEntryKind::app
                    && focused->catalog_index == exclude_catalog_idx)
                && home_focus_page >= p_min && home_focus_page <= p_max) {
                const auto fpos = entry_screen_position(
                    home_focus_page, home_focus_slot, focused->id, home_offset_x);
                const float fscale = bubble_slots[focused->id].float_state.press_scale;
                const float fbx = fpos.x - home_offset_x, fby = fpos.y;
                if (home_offset_x == 0.f) {
                    if (focus_drawn_page >= 0 && (focus_drawn_page != home_focus_page
                            || focus_drawn_slot != home_focus_slot)) {
                        // Start a slide from wherever the ring was last drawn (continues mid-slide).
                        focus_slide_dx = focus_drawn_x - fbx;
                        focus_slide_dy = focus_drawn_y - fby;
                        focus_slide_t = 0.f;
                    }
                    focus_drawn_page = home_focus_page;
                    focus_drawn_slot = home_focus_slot;
                }
                float slide_k = 0.f;
                if (focus_slide_t < 0.20f)
                    slide_k = 1.f - emucorev::paf::evaluate_curve(
                        emucorev::paf::AnimationCurve::quadratic_out, focus_slide_t / 0.20f);
                const float fdx = focus_slide_dx * slide_k, fdy = focus_slide_dy * slide_k;
                if (home_offset_x == 0.f) { focus_drawn_x = fbx + fdx; focus_drawn_y = fby + fdy; }
                if (focus_cursor && focus_ring_tex) {
                    focus_cursor->draw(focus_ring_tex, fpos.x + fdx + cx0, fpos.y + fdy + cy0,
                        emucorev::paf::kHomeFocusRingSize * fscale,
                        home_focus_pulse, std::uint32_t(cw), std::uint32_t(ch));
                } else {
                    sprites_begin();
                    const float r = emucorev::paf::kHomeBubbleSize * 0.5f;
                    sprites->draw(home_highlight_image_id, fpos.x - r, fpos.y - r, r * 2.f, r * 2.f,
                        {1.f, 1.f, 1.f, 128.f / 255.f});
                }
            }
        }

        // 3. Render folder icons, labels, Edit '...' badges, focus cursor, and page dots.
        sprites_begin();
        for (int p = p_min; p <= p_max; ++p) {
            for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                const auto* entry = desktop.entry_at(p, s);
                if (!entry) continue;
                if (entry->kind == emucorev::paf::HomeEntryKind::app
                    && entry->catalog_index == exclude_catalog_idx) continue;
                if (edit_drag_active && p == edit_drag_src_page && s == edit_drag_src_slot) continue;
                const auto pos = entry_screen_position(p, s, entry->id, home_offset_x);
                float enter_dx = 0.f, enter_s = 1.f, enter_a = 1.f;
                enter_params(s, enter_dx, enter_s, enter_a);
                removal_params(entry->id, enter_s, enter_a);
                if (enter_a <= 0.01f) continue;
                const float bx = pos.x + enter_dx;
                const float by = pos.y;
                if (entry->kind == emucorev::paf::HomeEntryKind::folder) {
                    draw_folder_bubble_badge(*entry, bx, by,
                        bubble_slots[entry->id].float_state.press_scale * enter_s * pop_scale(entry->id), enter_a);
                }
                const std::uint32_t label_id = (entry->kind == emucorev::paf::HomeEntryKind::folder)
                    ? folder_label_images(*entry).first
                    : home_catalog_items[static_cast<std::size_t>(entry->catalog_index)].label_image_id;
                {
                    // Titles stay on the slot while only the bubble sways: two
                    // SceShell frames show the label bbox pixel-identical with
                    // the bubble displaced. Following the sub-pixel sway made
                    // the upscaled 1x text shimmer.
                    const auto slot = emucorev::paf::home_slot_screen_position(p, s, scroll_y);
                    const float lx = std::round(slot.x + home_offset_x + enter_dx);
                    const float ly = slot.y;
                    const std::lock_guard lock_guard(status_mutex);
                    const auto label = host_images.find(label_id);
                    if (label_id && label != host_images.end()) {
                        sprites->draw(label_id, lx - float(label->second.width) * .5f,
                            ly + 40.f, float(label->second.width), float(label->second.height),
                            {1.f, 1.f, 1.f, enter_a});
                    }
                }
                // A title being downloaded/installed carries the indicator progress bar over its bubble
                // (PROVISIONAL placement, shell_transfers::bubble_bar_rect) until it is installed.
                if (entry->kind == emucorev::paf::HomeEntryKind::app) {
                    if (const auto it = transfer_bubble_fraction.find(entry->id); it != transfer_bubble_fraction.end())
                        draw_transfer_bar(shell_transfers::bubble_bar_rect(bx, by), it->second, enter_a);
                }
                if (edit_visual.edit_blend > 0.05f) {
                    float removal_s = 1.f, removal_a = 1.f;
                    removal_params(entry->id, removal_s, removal_a);
                    const float ba = edit_visual.edit_blend * home_alpha * removal_a;
                    const float badge_cx = bx + 46.f, badge_cy = by - 36.f;
                    sprites->draw(status_app_chip_mask_id, badge_cx - 17.f, badge_cy - 17.f,
                        34.f, 34.f, {0.95f, 0.96f, 0.98f, 0.94f * ba});
                    sprites->draw(edit_dots_badge_id, badge_cx - 19.f, badge_cy - 19.f,
                        38.f, 38.f, {0.2f, 0.2f, 0.25f, ba});
                }
            }
        }

        // 5. Render dragged entry on top of other bubbles at cursor position.
        if (edit_drag_active) {
            const auto* dragged = desktop.entry_at(edit_drag_src_page, edit_drag_src_slot);
            if (dragged) {
                if (dragged->kind == emucorev::paf::HomeEntryKind::app) {
                    if (auto* r = ensure_catalog_bubble_renderer(dragged->catalog_index)) {
                        const auto& slot_vis = bubble_slots[dragged->id];
                        const auto params = home_bubble_transform(home_motion_phase,
                            slot_vis.wobble_phase_offset, edit_drag_x, edit_drag_y, 1.12f, 0.f, 0.f);
                        mat_copy[0] = 0.92f;
                        r->draw(params, mat_copy, env_tex);
                    }
                } else {
                    sprites_begin();
                    draw_folder_bubble_badge(*dragged, edit_drag_x, edit_drag_y, 1.12f, 0.92f);
                }
            }
        }

        // 6. Left-rail page indicator dots + Edit Mode corner tools + Callout.
        sprites_begin();
        const int active_dot_page = std::clamp(
            static_cast<int>(std::lround(scroll_y / emucorev::paf::kHomePageHeight)), 0, pages - 1);
        constexpr float dot_size = 22.f;
        constexpr float dot_spacing = 24.f;
        const float dot_start_y = 272.f - static_cast<float>(pages - 1) * dot_spacing * 0.5f;
        for (int p = 0; p < pages; ++p) {
            const std::uint32_t dot_id = (p == active_dot_page)
                ? home_page_dot_active_id : home_page_dot_inactive_id;
            sprites->draw(dot_id, edge_left() + 19.5f + home_offset_x - dot_size * 0.5f,
                dot_start_y + static_cast<float>(p) * dot_spacing - dot_size * 0.5f,
                dot_size, dot_size, {1.f, 1.f, 1.f, home_alpha});
        }

        if (edit_visual.edit_blend > 0.01f) {
            const float eb = edit_visual.edit_blend * home_alpha;
            const float er = edge_right() + home_offset_x;
            const float eb_y = edge_bottom();
            // Back (Done): the same paf-common corner button as the other pages (app_screen.h): a 90x90
            // quarter plane flush with the bottom-left corner (tint 0.16, 0.15, 0.22, 0.8) and the
            // 64x64 arrow offset (-13, -11) from its centre.
            const float bx = -cx0, by = 544.f + cy0 - 90.f;
            sprites->draw(edit_back_bg_id, bx + home_offset_x, by, 90.f, 90.f, {0.16f, 0.15f, 0.22f, 0.8f * eb});
            sprites->draw(edit_back_icon_id, bx + home_offset_x + 45.f - 13.f - 32.f, by + 45.f + 11.f - 32.f,
                64.f, 64.f, {1.f, 1.f, 1.f, eb});
            sprites->draw(edit_wallpaper_icon_id, er - 152.f, eb_y - 60.f, 64.f, 48.f,
                {1.f, 1.f, 1.f, eb});
            sprites->draw(edit_new_page_icon_id, er - 80.f, eb_y - 64.f, 70.f, 56.f,
                {1.f, 1.f, 1.f, eb});

            if (callout_open && callout_member < 0) draw_callout_box(callout_options(), eb, home_offset_x);
        }
    }

    // The open folder's circular drawer (template eed0f97e d676e8d1, 861.35 square): shell.elf
    // FUN_810d80b0 / FUN_810d8310 build a draw object from the 26-vertex strip at 0x815081e0, a 12-sided
    // ring (outer radius 0.5 with v = 0, inner radius 0.442 with v = 1; u alternates 0.039 / 0.961 per
    // vertex pair) with texture f9b2f483 (242x48). PROVISIONAL: the centre (screen centre), plain alpha
    // blending with white, and the open scale / fade (the interior fill, if any, is not decoded).
    void draw_folder_ring(float cx, float cy, float scale, float alpha) {
        constexpr float kSize = 861.35f;
        constexpr float kInner = 0.442f / 0.5f;
        constexpr int kSegments = 12;
        const float radius = kSize * 0.5f * scale;
        auto point = [&](int j, float r) {
            const float a = static_cast<float>(j) * 6.28318530718f / kSegments;
            // PAF y up: vertex 0 is (0, -r), then counter-clockwise (x grows first).
            return std::array<float, 2>{cx + std::sin(a) * r, cy - (-std::cos(a)) * r};
        };
        for (int j = 0; j < kSegments; ++j) {
            const bool odd = (j & 1) != 0;
            const float u0 = odd ? 0.961f : 0.039f, u1 = odd ? 0.039f : 0.961f;
            const float iu0 = odd ? 0.907f : 0.093f, iu1 = odd ? 0.093f : 0.907f;
            sprites->draw_quad(folder_ring_id,
                {point(j, radius), point(j, radius * kInner), point(j + 1, radius), point(j + 1, radius * kInner)},
                {std::array<float, 2>{u0, 0.f}, std::array<float, 2>{iu0, 1.f},
                 std::array<float, 2>{u1, 0.f}, std::array<float, 2>{iu1, 1.f}},
                {1.f, 1.f, 1.f, alpha});
        }
    }

    void draw_folder_overlay() {
        if (!edit_visual.is_folder_visible()) return;
        const auto* folder = desktop.entry_at(
            edit_visual.open_folder_page, edit_visual.open_folder_slot);
        if (!folder || folder->kind != emucorev::paf::HomeEntryKind::folder) return;

        const float t = edit_visual.folder_blend;
        const float cx = edit_visual.folder_origin_x + (480.f - edit_visual.folder_origin_x) * t;
        const float cy = edit_visual.folder_origin_y + (284.f - edit_visual.folder_origin_y) * t;
        const float ph = 133.f + (454.f - 133.f) * t;

        sprites_begin();
        sprites->draw(0, -cx0, -cy0, cw, ch, {0.f, 0.f, 0.f, 0.38f * t});
        draw_folder_ring(480.f, 272.f, 0.5f + 0.5f * t, t);

        if (t > 0.25f) {
            const float inner_a = std::clamp((t - 0.25f) / 0.75f, 0.f, 1.f);
            const float top_y = cy - ph * 0.5f + 16.f;
            // Title button (applauncher template 30b02ef8, style f5920bcf): the pill f1455f7e as the
            // button background around the label (font 28.4, colour 0.9) with margins 40 left/right and
            // 10 top/bottom, centred, its top at the panel's title line.
            float lw = 0.f, lh = 0.f;
            const std::uint32_t pill_title_id = folder_label_images(*folder).second;
            {
                const std::lock_guard lock_guard(status_mutex);
                if (const auto it = host_images.find(pill_title_id); it != host_images.end()) {
                    lw = float(it->second.width);
                    lh = float(it->second.height);
                }
            }
            if (folder_editing) {
                // The text_box (style 2b95f04f): plate 35e0295d 500 wide with margins 12 / 9 around the 28 px
                // line, focus glow 5cd8fdbb (additive); the text and the caret are drawn here. PROVISIONAL:
                // the plate's nine-slice margins (16), the glow's size and the caret blink (0.5 s).
                float tw = 0.f, th = 0.f;
                {
                    const std::lock_guard lock_guard(status_mutex);
                    if (const auto it = host_images.find(folder_edit_text_image_id); it != host_images.end()) {
                        tw = float(it->second.width);
                        th = float(it->second.height);
                    }
                }
                if (th <= 0.f) th = 34.f;
                const float fh = th + 18.f;
                draw_nine_slice(0x35e0295du, cx, top_y + fh * .5f, 500.f, fh, 56, 56, 16, 16,
                    {0.5f, 0.5f}, {0.5f, 0.5f}, {1.f, 1.f, 1.f, inner_a});
                sprites->set_additive_blend(true);
                draw_nine_slice(0x5cd8fdbbu, cx, top_y + fh * .5f, 500.f + 16.f, fh + 16.f, 64, 64, 24, 24,
                    {0.5f, 0.5f}, {0.5f, 0.5f}, {1.f, 1.f, 1.f, inner_a});
                sprites->set_additive_blend(false);
                if (tw > 0.f)
                    sprites->draw(folder_edit_text_image_id, std::round(cx - tw * .5f), std::round(top_y + 9.f), tw, th,
                        {1.f, 1.f, 1.f, inner_a});
                if (std::fmod(folder_caret_t, 1.f) < 0.5f)
                    sprites->draw(0, std::round(cx + tw * .5f + 1.f), std::round(top_y + 9.f), 2.f, th,
                        {1.f, 1.f, 1.f, inner_a});
            } else if (lw > 0.f && lh > 0.f) {
                const float bw = lw + 80.f, bh = lh + 20.f;
                sprites->draw(folder_title_pill_id, std::round(cx - bw * .5f), top_y, bw, bh,
                    {1.f, 1.f, 1.f, inner_a});
                sprites->draw(pill_title_id, std::round(cx - lw * .5f), std::round(top_y + 10.f), lw, lh,
                    {0.9f, 0.9f, 0.9f, inner_a});
            }
        }

        if (t > 0.18f && !folder->members.empty()) {
            const std::uint32_t env_tex = bubble_env ? bubble_env->texture() : 0u;
            const float member_a = std::clamp((t - 0.18f) / 0.82f, 0.f, 1.f);
            auto mat_copy = material;
            mat_copy[0] = member_a;
            const int n = std::min(static_cast<int>(folder->members.size()),
                emucorev::paf::kHomeSlotsPerPage);
            for (int m = 0; m < n; ++m) {
                const int cat_idx = folder->members[static_cast<std::size_t>(m)];
                auto* renderer = ensure_catalog_bubble_renderer(cat_idx);
                if (!renderer) continue;
                const auto sp = emucorev::paf::home_slot_screen_position(
                    0, m, 0.f, emucorev::paf::HomeGridLayout::folder);
                const float mx = edit_visual.folder_origin_x
                    + (sp.x - edit_visual.folder_origin_x) * t;
                const float my = edit_visual.folder_origin_y
                    + ((sp.y + 18.f) - edit_visual.folder_origin_y) * t;
                const float press = (m == folder_touch_idx) ? 0.93f : 1.0f;
                const bool lifted = folder_drag_active && m == folder_touch_idx;
                const auto params = home_bubble_transform(home_motion_phase,
                    static_cast<float>(m) * 0.73f, lifted ? folder_drag_x : mx, lifted ? folder_drag_y : my,
                    lifted ? 1.12f : (0.4f + 0.52f * t) * press);
                renderer->draw(params, mat_copy, env_tex);
            }
            if (t > 0.55f && folder_focus_idx >= 0 && folder_focus_idx < n) {
                const auto sp = emucorev::paf::home_slot_screen_position(
                    0, folder_focus_idx, 0.f, emucorev::paf::HomeGridLayout::folder);
                if (focus_cursor && focus_ring_tex) {
                    focus_cursor->draw(focus_ring_tex, sp.x + cx0, sp.y + 18.f + cy0,
                        emucorev::paf::kHomeFocusRingSize * 0.92f, home_focus_pulse,
                        std::uint32_t(cw), std::uint32_t(ch));
                }
            }
            sprites_begin();
            for (int m = 0; m < n; ++m) {
                const int cat_idx = folder->members[static_cast<std::size_t>(m)];
                const std::uint32_t lid =
                    home_catalog_items[static_cast<std::size_t>(cat_idx)].label_image_id;
                const auto sp = emucorev::paf::home_slot_screen_position(
                    0, m, 0.f, emucorev::paf::HomeGridLayout::folder);
                const float mx = edit_visual.folder_origin_x
                    + (sp.x - edit_visual.folder_origin_x) * t;
                const float my = edit_visual.folder_origin_y
                    + ((sp.y + 18.f) - edit_visual.folder_origin_y) * t;
                const std::lock_guard lock_guard(status_mutex);
                const auto label = host_images.find(lid);
                if (lid && label != host_images.end()) {
                    sprites->draw(lid, mx - float(label->second.width) * .5f,
                        my + 35.f, float(label->second.width), float(label->second.height),
                        {1.f, 1.f, 1.f, member_a});
                }
                if (edit_visual.edit_blend > 0.05f && !(folder_drag_active && m == folder_touch_idx)) {
                    // The '...' badge of an application in edit mode, as on Home.
                    const float ba = edit_visual.edit_blend * member_a;
                    sprites->draw(status_app_chip_mask_id, mx + 46.f - 17.f, my - 36.f - 17.f, 34.f, 34.f,
                        {0.95f, 0.96f, 0.98f, 0.94f * ba});
                    sprites->draw(edit_dots_badge_id, mx + 46.f - 19.f, my - 36.f - 19.f, 38.f, 38.f,
                        {0.2f, 0.2f, 0.25f, ba});
                }
            }
            if (callout_open && callout_member >= 0)
                draw_callout_box(callout_options(), std::max(edit_visual.edit_blend, 0.f) * member_a, 0.f);
        }
    }

    const LiveAreaSnapshot* ensure_livearea_snapshot(const std::string& title_id) {
        if (title_id.empty()) return nullptr;
        {
            const std::lock_guard lock_guard(status_mutex);
            const auto entry = livearea_catalog.find(title_id);
            if (entry == livearea_catalog.end()) return nullptr;
            // Only the changed title is rebuilt. Clearing the whole cache whenever any LiveArea arrived
            // freed snapshots another caller in the same frame still held a pointer to.
            if (const auto cached = cached_livearea_snapshots.find(title_id);
                cached != cached_livearea_snapshots.end() && cached->second.serial == entry->second.serial) {
                return &cached->second;
            }
            LiveAreaSnapshot copy = entry->second;
            const auto& gate = copy.gate_rect;
            const float gcx = gate[0] + gate[2] * 0.5f - emucorev::paf::kLiveAreaSheetLeft;
            const float gcy = gate[1] + gate[3] * 0.5f - emucorev::paf::kLiveAreaSheetTop;

            emucorev::paf::PlaneDivSpec frame_spec{};
            frame_spec.size_x = 292.f;
            frame_spec.size_y = 170.f;
            frame_spec.tex_width = 74;
            frame_spec.tex_height = 82;
            frame_spec.div_mode = emucorev::paf::PlaneDivMode::Grid3x3;
            frame_spec.div_ratio_h = {0.487800002f, 0.487800002f};
            frame_spec.div_ratio_v = {0.487800002f, 0.487800002f};
            frame_spec.margin_left = frame_spec.margin_right = 5;
            frame_spec.margin_top = frame_spec.margin_bottom = 9;
            copy.gate_frame_quads = emucorev::paf::build_plane_div_screen_quads(frame_spec, gcx, gcy);

            emucorev::paf::PlaneDivSpec glow_spec{};
            glow_spec.size_x = 292.f;
            glow_spec.size_y = 170.f;
            glow_spec.tex_width = 82;
            glow_spec.tex_height = 82;
            glow_spec.div_mode = emucorev::paf::PlaneDivMode::Grid3x3;
            glow_spec.div_ratio_h = {0.49000001f, 0.49000001f};
            glow_spec.div_ratio_v = {0.49000001f, 0.49000001f};
            copy.gate_glow_quads = emucorev::paf::build_plane_div_screen_quads(glow_spec, gcx, gcy);

            emucorev::paf::PlaneDivSpec control_spec{};
            // Widened with the localized label (host raster is 136..260 px wide).
            control_spec.size_x = 136.f;
            if (const auto label = host_images.find(copy.gate_start_label_id); label != host_images.end())
                control_spec.size_x = std::clamp(float(label->second.width), 136.f, 260.f);
            copy.gate_label_width = control_spec.size_x;
            control_spec.size_y = 36.f;
            control_spec.tex_width = 40;
            control_spec.tex_height = 36;
            control_spec.div_mode = emucorev::paf::PlaneDivMode::Grid3x1;
            control_spec.div_ratio_h = emucorev::paf::resolve_plane_div_ratio(
                emucorev::paf::PlaneDivRatioPreset::Third);
            control_spec.div_ratio_v = emucorev::paf::resolve_plane_div_ratio(
                emucorev::paf::PlaneDivRatioPreset::Third);
            copy.gate_control_quads = emucorev::paf::build_plane_div_screen_quads(
                control_spec, gcx, gcy + 54.f);

            auto& slot = cached_livearea_snapshots[title_id];
            slot = std::move(copy);
            return &slot;
        }
    }

    void render_livearea_sheet_to_fbo(const emucorev::paf::LiveAreaTab& tab,
        float gate_alpha, float glow_intro, float frames_alpha) {
        if (!livearea_fbo || !livearea_tex) return;
        const auto* page = ensure_livearea_snapshot(tab.title_id);
        glBindFramebuffer(GL_FRAMEBUFFER, livearea_fbo);
        glViewport(0, 0, 840, 500);
        glClearColor(0.05f, 0.18f, 0.46f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        sprites->begin(840.f, 500.f);

        auto shift_x = [](float sx) { return sx - emucorev::paf::kLiveAreaSheetLeft; };
        auto shift_y = [](float sy) { return sy - emucorev::paf::kLiveAreaSheetTop; };
        auto draw_layer = [&](std::uint32_t id, const ScreenRect& rect,
            std::array<float, 4> tint = {1.f, 1.f, 1.f, 1.f}) {
            if (!id || rect[2] <= 0.f || rect[3] <= 0.f || tint[3] <= 0.005f) return;
            sprites->draw(id, shift_x(rect[0]), shift_y(rect[1]), rect[2], rect[3], tint);
        };

        if (page) {
            draw_layer(page->background_id, page->background_rect);
            if (frames_alpha > 0.005f) {
                for (const auto& frame : page->frames) {
                    draw_layer(frame.image_id, frame.rect, {1.f, 1.f, 1.f, frames_alpha});
                }
                for (const auto& text : page->texts) {
                    const float inv = 1.f / 255.f;
                    const std::array<float, 4> tint{
                        float((text.color >> 16) & 0xff) * inv,
                        float((text.color >> 8) & 0xff) * inv,
                        float(text.color & 0xff) * inv,
                        float((text.color >> 24) & 0xff) * inv * frames_alpha};
                    draw_layer(text.image_id, text.rect, tint);
                }
            }
            if (gate_alpha > 0.005f) {
                if (page->gate_id) {
                    draw_layer(page->gate_id, page->gate_rect, {1.f, 1.f, 1.f, gate_alpha});
                } else if (tab.catalog_index >= 0
                    && static_cast<std::size_t>(tab.catalog_index) < home_catalog_items.size()) {
                    const auto& g = page->gate_rect;
                    const float icon_x = shift_x(g[0] + g[2] * 0.5f) - 48.f;
                    const float icon_y = shift_y(g[1] + g[3] * 0.5f) - 17.f - 48.f;
                    sprites->draw(home_catalog_items[static_cast<std::size_t>(tab.catalog_index)]
                        .icon_image_id, icon_x, icon_y, 96.f, 96.f, {1.f, 1.f, 1.f, gate_alpha});
                }
                for (const auto& quad : page->gate_frame_quads) {
                    sprites->draw_patch(livearea_gate_frame_id, quad.x, quad.y, quad.width, quad.height,
                        quad.u, quad.v, quad.uv_width, quad.uv_height, {1.f, 1.f, 1.f, gate_alpha});
                }
                const std::uint32_t ctrl_id = page->gate_control_id
                    ? page->gate_control_id : livearea_start_control_id;
                for (const auto& quad : page->gate_control_quads) {
                    sprites->draw_patch(ctrl_id, quad.x, quad.y, quad.width, quad.height,
                        quad.u, quad.v, quad.uv_width, quad.uv_height, {1.f, 1.f, 1.f, gate_alpha});
                }
                if (page->gate_start_label_id) {
                    const auto& g = page->gate_rect;
                    const float lw = page->gate_label_width;
                    const float lx = shift_x(g[0] + g[2] * 0.5f) - lw * .5f;
                    const float ly = shift_y(g[1] + g[3] * 0.5f) + 54.f - 18.f;
                    sprites->draw(page->gate_start_label_id, lx, ly, lw, 36.f,
                        {1.f, 1.f, 1.f, gate_alpha});
                }
                if (glow_intro > 0.005f) {
                    const float pulse = 0.5f + 0.5f * std::sin(livearea_deck.gate_focus_pulse());
                    const float glow_alpha = (0.20f + 0.72f * pulse) * glow_intro * gate_alpha;
                    sprites->set_additive_blend(true);
                    for (const auto& quad : page->gate_glow_quads) {
                        sprites->draw_patch(livearea_gate_glow_id, quad.x, quad.y,
                            quad.width, quad.height, quad.u, quad.v, quad.uv_width, quad.uv_height,
                            {0.05f, 0.96f, 1.f, glow_alpha});
                    }
                    sprites->set_additive_blend(false);
                }
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glViewport(0, 0, target_w, target_h);
    }

    void draw_livearea_tab(int tab_index) {
        if (!livearea_pageturn || !livearea_deck.is_tab_visible(tab_index)) return;
        const bool is_opening_tab = (tab_index == 0) && livearea_deck.is_open_anim_active();
        if (is_opening_tab && !livearea_deck.is_opening_sheet_visible()) return;
        ensure_exp_texture();
        if (!lock_exp) return;

        const auto& tab = livearea_deck.tabs()[static_cast<std::size_t>(tab_index)];
        const float gate_a = is_opening_tab ? livearea_deck.sheet_gate_alpha() : 1.f;
        const float glow_a = is_opening_tab ? livearea_deck.sheet_gate_glow_intro() : 1.f;
        const float frames_a = is_opening_tab ? livearea_deck.sheet_frames_alpha() : 1.f;
        render_livearea_sheet_to_fbo(tab, gate_a, glow_a, frames_a);

        const auto fold_pt = (tab.peel_state == emucorev::paf::LiveAreaPeelState::rest && !tab.is_dragging)
            ? livearea_deck.effective_fold_point(tab_index) : tab.fold_point;
        const auto aspect = emucorev::paf::page_turn_normalized_aspect(emucorev::paf::kLiveAreaSheetSize);
        const auto shape = emucorev::paf::page_turn_fold_shape(fold_pt, aspect);
        emucorev::paf::page_turn_mesh(shape, livearea_mesh);
        livearea_pageturn->upload_mesh(livearea_mesh);

        const float offset_x = livearea_deck.tab_offset_x(tab_index) * pager_scale();
        const float yaw = livearea_deck.tab_yaw_rad(tab_index);
        const float slide_frac = std::min(std::abs(offset_x) / preview_width, 1.f);
        const float depth_arc = -85.f * std::sin(slide_frac * 1.5707963f);

        emucorev::paf::PageTurnPose pose{};
        pose.position = {
            emucorev::paf::kLiveAreaSheetPosition.x + offset_x,
            emucorev::paf::kLiveAreaSheetPosition.y - livearea_shift_y(),
            tab.exit_z + depth_arc,
        };
        const float s = is_opening_tab ? livearea_deck.sheet_open_scale() : 1.f;
        pose.scale = {s, s, s};
        pose.rotation = {0.f, std::sin(yaw * 0.5f), 0.f, std::cos(yaw * 0.5f)};

        const emucorev::paf::PageTurnMatrix persp{
            2.f / cw, 0.f, 0.f, 0.f,
            0.f, 2.f / ch, 0.f, 0.f,
            0.f, 0.f, 0.f, -1.f / preview_width,
            0.f, 0.f, 0.f, 1.f,
        };

        const emucorev::paf::PageTurnShapeStyle shape_style{};
        const auto shape_mat = emucorev::paf::page_turn_shape_material(fold_pt, shape, shape_style);
        const auto lights = emucorev::paf::page_turn_light_parameters({});
        const auto transforms = emucorev::paf::page_turn_transforms(
            emucorev::paf::kLiveAreaSheetSize, pose, persp, emucorev::paf::page_turn_identity);
        const auto page_material = emucorev::paf::page_turn_material_pack(
            shape_mat.fresnel_multiplier, lock_material_style);
        constexpr std::array<float, 4> fbo_uv_rect{1.f, -1.f, 0.f, 1.f};

        std::array<float, 48> bottom_mat{};
        std::copy(transforms.model_view_projection.begin(), transforms.model_view_projection.end(),
            bottom_mat.begin());
        bottom_mat[16] = lock_effect_style.shadow;
        bottom_mat[17] = lock_effect_style.shadow_level;
        bottom_mat[18] = 1.f;
        bottom_mat[19] = 1.f;
        std::copy(fbo_uv_rect.begin(), fbo_uv_rect.end(), bottom_mat.begin() + 20);
        bottom_mat[24] = 1.f; bottom_mat[25] = 1.f; bottom_mat[26] = 1.f; bottom_mat[27] = 1.f;
        bottom_mat[28] = 5.f;
        bottom_mat[29] = 0.2f;
        std::copy_n(shape_mat.deepest.begin(), 4, bottom_mat.begin() + 30);
        bottom_mat[34] = shape_mat.grep.x;
        bottom_mat[35] = shape_mat.grep.y;
        std::copy(shape_mat.params.begin(), shape_mat.params.end(), bottom_mat.begin() + 36);
        std::copy(shape_mat.fold_plane.begin(), shape_mat.fold_plane.end(), bottom_mat.begin() + 40);
        std::copy(shape_mat.aspect.begin(), shape_mat.aspect.end(), bottom_mat.begin() + 44);

        std::array<float, 112> top_mat{};
        std::copy(transforms.model_view_projection.begin(), transforms.model_view_projection.end(),
            top_mat.begin());
        std::copy(transforms.model.begin(), transforms.model.end(), top_mat.begin() + 16);
        std::copy(page_material.begin(), page_material.end(), top_mat.begin() + 32);
        std::copy(fbo_uv_rect.begin(), fbo_uv_rect.end(), top_mat.begin() + 48);
        top_mat[52] = 1.f; top_mat[53] = 1.f; top_mat[54] = 1.f; top_mat[55] = 1.f;
        std::copy(shape_mat.deepest.begin(), shape_mat.deepest.end(), top_mat.begin() + 56);
        top_mat[60] = shape_mat.grep.x;
        top_mat[61] = shape_mat.grep.y;
        top_mat[62] = shape_mat.normal_scale_z;
        top_mat[63] = 0.f;
        std::copy(shape_mat.params.begin(), shape_mat.params.end(), top_mat.begin() + 64);
        std::copy(shape_mat.fold_plane.begin(), shape_mat.fold_plane.end(), top_mat.begin() + 68);
        std::copy(shape_mat.aspect.begin(), shape_mat.aspect.end(), top_mat.begin() + 72);
        std::copy(lights.color.begin(), lights.color.end(), top_mat.begin() + 76);
        std::copy(lights.position.begin(), lights.position.end(), top_mat.begin() + 92);
        top_mat[108] = 0.f; top_mat[109] = 0.f; top_mat[110] = 0.f; top_mat[111] = 1.f;

        const std::array<float, 12> flat_frag_state{
            0.f, 0.f, 1.f, 0.f,
            1.f, 0.f, 0.f,
            1.f / cw, 1.f / ch,
            0.f, 80.f, 0.f
        };

        std::array<float, 8> flat_bottom_frag{};
        std::array<float, 36> flat_top_frag{};
        flat_top_frag[0] = lock_material_style.back_side_opacity;
        std::copy_n(page_material.begin(), 4, flat_top_frag.begin() + 2);
        std::copy_n(lights.color.begin(), 16, flat_top_frag.begin() + 18);

        emucorev::paf::PageSurfaceDraw front_draw{};
        front_draw.viewport = {1.f, 1.f, 1.f, 1.f,  1.f, cw, ch, .5f, .5f, 0.f, 0.f, 0.f};
        front_draw.fragment_state = flat_frag_state;
        front_draw.textures = {livearea_tex, 0, 0, 0, lock_exp};
        front_draw.blend = true;
        front_draw.vertex_parameters = bottom_mat;
        front_draw.fragment_parameters = flat_bottom_frag;
        front_draw.meta_alpha = tab.sheet_alpha;

        emucorev::paf::PageSurfaceDraw folded_draw{};
        folded_draw.viewport = front_draw.viewport;
        folded_draw.fragment_state = flat_frag_state;
        folded_draw.textures = {livearea_tex, 0, 0, 0, lock_exp};
        folded_draw.blend = true;
        folded_draw.vertex_parameters = top_mat;
        folded_draw.fragment_parameters = flat_top_frag;
        folded_draw.meta_alpha = tab.sheet_alpha;

        livearea_pageturn->draw(emucorev::paf::PageSurface::front, front_draw);
        livearea_pageturn->draw(emucorev::paf::PageSurface::folded, folded_draw);
    }

    void draw_livearea_and_home_composition() {
        const bool opening_bubble = livearea_deck.is_open_anim_active();
        const int exclude_cat = opening_bubble ? livearea_deck.open_bubble_catalog_index() : -1;
        if (livearea_deck.is_home_visible()) {
            const float hx = livearea_deck.home_offset_x() * pager_scale();
            const float ha = opening_bubble ? livearea_deck.open_other_home_alpha() : 1.f;
            draw_home_bubbles(hx, ha, exclude_cat);
        }
        for (int i = livearea_deck.tab_count() - 1; i >= 0; --i) {
            if (i != livearea_deck.active_tab_index()) draw_livearea_tab(i);
        }
        if (livearea_deck.active_tab_index() >= 0) {
            draw_livearea_tab(livearea_deck.active_tab_index());
        }
        // Swelling/spinning bubble renders on top of emerging LiveArea sheet during 0..430ms!
        if (livearea_deck.is_open_bubble_visible()) {
            const int cat_idx = livearea_deck.open_bubble_catalog_index();
            if (auto* renderer = ensure_catalog_bubble_renderer(cat_idx)) {
                if (bubble_env) bubble_env->capture(color);
                const std::uint32_t env_tex = bubble_env ? bubble_env->texture() : 0u;
                const auto bpos = livearea_deck.open_bubble_pos();
                const auto params = home_bubble_transform(home_motion_phase, 0.f, bpos.x, bpos.y,
                    livearea_deck.open_bubble_scale(), livearea_deck.open_bubble_spin_y_rad(), 0.f);
                auto mat_copy = material;
                mat_copy[0] = livearea_deck.open_bubble_alpha();
                renderer->draw(params, mat_copy, env_tex);
            }
        }
        draw_folder_overlay();
        if (!edit_visual.edit_mode && !edit_visual.is_folder_visible()) {
            sprites_begin();
            if (livearea_deck.pager_position() > 0.25f) {
                sprites->draw(topmenu_arrow_left_id, edge_left(), 258.f + livearea_arrow_shift_y(), 60.f, 60.f);
            }
            if (livearea_deck.tab_count() > 0
                && livearea_deck.pager_position() < static_cast<float>(livearea_deck.tab_count()) - 0.25f) {
                sprites->draw(topmenu_arrow_right_id, edge_right() - 60.f, 258.f + livearea_arrow_shift_y(), 60.f, 60.f);
            }
        }
    }

    bool notification_orb_hit(float px, float py) const {
        if (edit_visual.edit_mode || edit_visual.is_folder_visible()) return false;
        return py - canvas_top() < 64.f * orb_scale && px > 960.f + cx0 - 84.f * orb_scale;
    }

    // Geometry measured on the emulated SceShell frame (Lenovo, 3.333x):
    // balloon body 85.5 px tall from y=57, text centred with 29 px padding,
    // tail tip at (orb right edge - 59.4, 60). Texture fec9dfd8 is 90x94:
    // body columns 7..49, tail in columns 30..90 / rows 0..58.
    // Draws the balloon with its tail under the orb; returns its left edge. The body starts 7 px
    // right of it and 4 px below the top (57 on the canvas), tex_h includes the 10 px shadow.
    float draw_notification_balloon(float body_w, float tex_h, const std::array<float, 4>& tint) {
        const float tex_w = body_w + 48.f;
        const float tip_x = 960.f + cx0 - 59.4f * orb_scale;
        const float right = tip_x + 6.f, left = right - tex_w, top = canvas_top() + 53.f;
        constexpr float tw = 90.f, th = 94.f;
        const std::array<float, 4> xs{0.f, 20.f, 30.f, 90.f};
        const std::array<float, 4> ys{0.f, 58.f, 68.f, 94.f};
        const std::array<float, 4> dx{left, left + 20.f, right - 60.f, right};
        const std::array<float, 4> dy{top, top + 58.f, top + tex_h - 26.f, top + tex_h};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                sprites->draw_patch(notification_balloon_id, dx[c], dy[r], dx[c + 1] - dx[c], dy[r + 1] - dy[r],
                    xs[c] / tw, ys[r] / th, (xs[c + 1] - xs[c]) / tw, (ys[r + 1] - ys[r]) / th, tint);
        return left;
    }

    // Where the transfer list (or the cancel question) sits: the 398 px list_view inside the balloon
    // body, kListPadding (provisional) around it.
    struct NotifListGeometry { float list_x = 0.f, list_y = 0.f, content_h = 0.f; };
    NotifListGeometry notif_list_geometry() const {
        using namespace shell_transfers;
        const float content_h = notif_confirm_key.empty() ? viewport_height(transfers.size()) : confirm_height();
        const float tex_w = kListWidth + 2.f * kListPadding + 48.f;
        const float left = 960.f + cx0 - 59.4f * orb_scale + 6.f - tex_w;
        return {left + 7.f + kListPadding, canvas_top() + 57.f + kListPadding, content_h};
    }

    // indicator_plugin progressbar 2fd67bcb (style db7e2ecd): back, green fore, base frame, then the
    // additive signal glint sweeping over the filled part (signal_anim=1). The 3x1 textures carry
    // no div_ratio in the RCO: half/half is PROVISIONAL, and so is the draw order.
    void draw_transfer_bar(const shell_transfers::Rect& bar, float fraction, float alpha) {
        using namespace shell_transfers;
        auto slices = [&](std::uint32_t id, const Rect& r, std::array<float, 4> tint) {
            if (r.w <= 0.f) return;
            emucorev::paf::PlaneDivSpec spec{};
            spec.size_x = r.w;
            spec.size_y = r.h;
            spec.tex_width = static_cast<std::int16_t>(kBarTexWidth);
            spec.tex_height = static_cast<std::int16_t>(kBarTexHeight);
            spec.div_mode = emucorev::paf::PlaneDivMode::Grid3x1;
            spec.div_ratio_h = emucorev::paf::resolve_plane_div_ratio(emucorev::paf::PlaneDivRatioPreset::Half);
            spec.margin_left = spec.margin_right = spec.margin_top = spec.margin_bottom = 1;
            for (const auto& q : emucorev::paf::build_plane_div_screen_quads(spec, r.x + r.w * .5f, r.y + r.h * .5f))
                sprites->draw_patch(id, q.x, q.y, q.width, q.height, q.u, q.v, q.uv_width, q.uv_height, tint);
        };
        slices(progress_back_id, bar, {1.f, 1.f, 1.f, alpha});
        slices(progress_fore_id, bar_fill(bar, fraction), {0.6f, 1.f, 0.f, alpha});
        slices(progress_base_id, bar, {1.f, 1.f, 1.f, alpha});
        const float span = fraction < 0.f ? bar.w : bar_fill(bar, fraction).w;
        if (span <= 0.f) return;
        // Signal texture 64x14, clipped to the swept span.
        const float sx = signal_x(bar, fraction, transfer_clock);
        const float x0 = std::max(sx - 32.f, bar.x), x1 = std::min(sx + 32.f, bar.x + span);
        if (x1 <= x0) return;
        const float u0 = (x0 - (sx - 32.f)) / 64.f, u1 = (x1 - (sx - 32.f)) / 64.f;
        sprites->set_additive_blend(true);
        sprites->draw_patch(progress_signal_id, x0, bar.y + bar.h * .5f - 7.f, x1 - x0, 14.f,
            u0, 0.f, u1 - u0, 1.f, {1.f, 1.f, 1.f, alpha});
        sprites->set_additive_blend(false);
    }

    std::uint32_t transfer_icon(const shell_transfers::Entry& t) const {
        using shell_transfers::Phase;
        // The title's own icon0 as soon as the host has it (package or installed title).
        if (t.icon_image_id) {
            const std::lock_guard lock_guard(status_mutex);
            if (host_images.contains(t.icon_image_id)) return t.icon_image_id;
        }
        if (t.phase == Phase::installed) {
            // An installed title shows its own icon once Home has its bubble.
            const auto found = std::find(home_catalog_ids.begin(), home_catalog_ids.end(), t.title_id);
            if (found != home_catalog_ids.end())
                return home_catalog_items[static_cast<std::size_t>(found - home_catalog_ids.begin())].icon_image_id;
        }
        return (t.phase == Phase::installing || t.phase == Phase::installed || t.phase == Phase::install_failed)
            ? notif_icon_application_id : notif_icon_download_id;
    }

    // Host raster centred in a box (canvas units: the rasters are made at 1x).
    void draw_host_image_centered(std::uint32_t id, float x, float y, float w, float h, const std::array<float, 4>& tint) {
        float iw = 0.f, ih = 0.f;
        {
            const std::lock_guard lock_guard(status_mutex);
            const auto it = host_images.find(id);
            if (it == host_images.end()) return;
            iw = float(it->second.width);
            ih = float(it->second.height);
        }
        sprites->draw(id, std::round(x + (w - iw) * .5f), std::round(y + (h - ih) * .5f), iw, ih, tint);
    }

    // List entry plate: button style a04d2130 (bg e1e2f764 3x3 div 0.48; glow a753c6d6 3x3 div 0.4,
    // additive, while pressed). The 2 px gap between plates is PROVISIONAL.
    void draw_notif_plate(const shell_transfers::Rect& r, bool pressed, float b) {
        const float div_bg = std::bit_cast<float>(0x3ef5c28fu);   // 0.479999989
        const float div_glow = std::bit_cast<float>(0x3ecccccdu); // 0.400000006
        draw_nine_slice(notif_entry_bg_id, r.x + r.w * .5f, r.y + r.h * .5f, r.w, r.h, 32, 32, 0, 0,
            {div_bg, div_bg}, {div_bg, div_bg}, {1.f, 1.f, 1.f, b});
        if (!pressed) return;
        sprites->set_additive_blend(true);
        draw_nine_slice(notif_entry_glow_id, r.x + r.w * .5f, r.y + r.h * .5f, r.w, r.h, 64, 64, 0, 0,
            {div_glow, div_glow}, {div_glow, div_glow}, {1.f, 1.f, 1.f, b});
        sprites->set_additive_blend(false);
    }

    void draw_transfer_list(float b) {
        using namespace shell_transfers;
        const std::array<float, 4> tint{1.f, 1.f, 1.f, b};
        const auto g = notif_list_geometry();
        const bool clear_visible = notif_clearable();
        draw_notification_balloon(kListWidth + 2.f * kListPadding,
            g.content_h + 2.f * kListPadding + 14.f + (clear_visible ? kClearAreaHeight : 0.f), tint);
        if (!notif_confirm_key.empty()) {
            draw_host_image_centered(transfer_confirm_text_id, g.list_x, g.list_y, kListWidth, kConfirmMessageHeight, tint);
            const std::array<std::uint32_t, 2> labels{transfer_yes_text_id, transfer_no_text_id};
            for (int i = 0; i < 2; ++i) {
                auto r = confirm_button(i);
                r.x += g.list_x;
                r.y += g.list_y;
                draw_notif_plate(r, notif_press_button == i, b);
                draw_host_image_centered(labels[static_cast<std::size_t>(i)], r.x, r.y, r.w, r.h, tint);
            }
            return;
        }
        // Clip the entries to the list viewport (the framebuffer is the canvas at 1x).
        glEnable(GL_SCISSOR_TEST);
        scissor_rect(GLint(std::floor(g.list_x + cx0)), GLint(std::floor(ch - (g.list_y + g.content_h + cy0))),
            GLsizei(std::ceil(kListWidth)), GLsizei(std::ceil(g.content_h)));
        float top = g.list_y - notif_scroll;  // the cards above this one, the leaving ones shrunk
        for (std::size_t i = 0; i < transfers.size(); ++i) {
            const auto& t = transfers[i];
            float slide = 0.f, alpha = 1.f, collapse = 0.f;
            notif_removal_state(t.key, slide, alpha, collapse);
            if (static_cast<int>(i) == notif_swipe_idx) slide = notif_swipe_dx;
            const float y = top;
            top += kEntryHeight * (1.f - collapse);
            if (y + kEntryHeight < g.list_y || y > g.list_y + g.content_h) continue;
            const float x = g.list_x + slide;
            const std::array<float, 4> card_tint{1.f, 1.f, 1.f, b * alpha};
            draw_notif_plate({x + 2.f, y + 2.f, kListWidth - 4.f, kEntryHeight - 4.f},
                notif_press_entry == static_cast<int>(i), b * alpha);
            const auto icon = icon_rect(x, y);
            sprites->draw(transfer_icon(t), icon.x, icon.y, icon.w, icon.h, card_tint);
            const auto text = text_rect(x, y);
            if (t.text_image_id) sprites->draw(t.text_image_id, text.x, text.y, text.w, text.h, card_tint);
            if (shows_bar(t.phase)) draw_transfer_bar(bar_rect(x, y), t.fraction, b * alpha);
        }
        glDisable(GL_SCISSOR_TEST);
        if (clear_visible) {
            // Clear All (PROVISIONAL, beyond the firmware): a button plate like the cancel question's Yes / No.
            const auto r = clear_button(g.list_x, g.list_y, g.content_h);
            draw_notif_plate(r, notif_press_clear, b);
            draw_host_image_centered(transfer_clear_text_id, r.x, r.y, r.w, r.h, tint);
        }
    }

    // common_gui_dialog open/close (common_gui_dialog.suprx 81005c86 / 81005676, libpaf effects
    // 6CF3A3C8 / B48C9BDC). Open: the full-screen dim plane (SetColor 0,0,0,0.3) runs effect 5,
    // meta alpha 0 -> 1 in 350 ms curve 0x1e; the dialog runs effect 1, z from -0.16 x the camera
    // distance to 0 in 450 ms curve 0x20 (back-out) with meta alpha 0 -> 1 in 225 ms linear; the
    // content box 918215f3 fades 0 -> 1 in 360 ms curve 9 (quartic in). Close: the dialog z goes
    // to -0.18 x the distance in 250 ms curve 7 (quadratic in), meta alpha -> 0 in 175 ms curve 7;
    // the content -> 0 in 175 ms curve 1 (sqrt) after 75 ms; the dim -> 0 in 250 ms linear after
    // 150 ms. A depth z under the PAF camera (eye at distance d, Camera::Setup) scales the dialog
    // about the screen centre by d / (d - z).
    struct DialogVisual { float dim = 0.f, alpha = 0.f, content = 0.f, scale = 1.f; };
    static constexpr float kDialogCloseSeconds = 0.4f;
    std::optional<DialogVisual> home_dialog_visual() const {
        using emucorev::paf::AnimationCurve;
        using emucorev::paf::evaluate_curve;
        const float t = home_dialog.anim_t;
        DialogVisual v;
        if (home_info_page()) {
            const float k = std::clamp(t / kInfoFadeSeconds, 0.f, 1.f);
            if (!home_dialog.open && t >= kInfoFadeSeconds) return std::nullopt;
            v.alpha = v.content = home_dialog.open ? k : 1.f - k;
            return v;
        }
        if (home_dialog.open) {
            v.dim = paf_curve_1e(std::min(t / 0.35f, 1.f));
            const float x = 1.f - std::min(t / 0.45f, 1.f);  // curve 0x20 (libpaf Timer::DoFunc)
            v.scale = 1.f / (1.f + 0.16f * (x * x * (x * 2.70158f - 1.70158f)));
            v.alpha = evaluate_curve(AnimationCurve::linear, t / 0.225f);
            const float c = std::clamp(t / 0.36f, 0.f, 1.f);
            v.content = c * c * c * c;
            return v;
        }
        if (t >= kDialogCloseSeconds) return std::nullopt;
        v.scale = 1.f / (1.f + 0.18f * evaluate_curve(AnimationCurve::quadratic_in, t / 0.25f));
        v.alpha = 1.f - evaluate_curve(AnimationCurve::quadratic_in, t / 0.175f);
        v.content = 1.f - evaluate_curve(AnimationCurve::slower, (t - 0.075f) / 0.175f);
        v.dim = 1.f - evaluate_curve(AnimationCurve::linear, (t - 0.15f) / 0.25f);
        return v;
    }

    // Home dialog over the dimmed Home: applauncher dialog style 5515d341 (no base planes of its
    // own) with its children in RCO order, frame plane 60501e4b (no style) then fill plane
    // 65fe4933 (style bdb0eaff, colour 0.149, 0.157, 0.18).
    void draw_home_dialog() {
        const auto visual = home_dialog_visual();
        if (!visual) return;
        const float b = visual->alpha, s = visual->scale;
        const std::array<float, 4> tint{1.f, 1.f, 1.f, b};
        sprites_begin();
        if (home_info_page()) {
            draw_home_info_page(b * visual->content);
            return;
        }
        sprites->draw(0, -cx0, -cy0, cw, ch, {0.f, 0.f, 0.f, 0.3f * visual->dim});
        // The dialog's depth: the canvas shrinks by s about the screen centre (480, 272).
        sprites->begin(cw / s, ch / s);
        sprites->set_origin(cx0 / s + 480.f * (1.f / s - 1.f), cy0 / s + 272.f * (1.f / s - 1.f));
        const auto box = home_dialog_box();
        const float div = std::bit_cast<float>(0x3efae148u);  // 0.49000001
        draw_nine_slice(dialog_frame_id, 480.f, box.y + box.h * .5f, box.w, box.h, 64, 64, 12, 12,
            {div, div}, {div, div}, tint);
        draw_nine_slice(dialog_fill_id, 480.f, box.y + box.h * .5f, box.w, box.h, 64, 64, 12, 12,
            {div, div}, {div, div}, {dialog_fill_color[0], dialog_fill_color[1], dialog_fill_color[2], b});
        if (home_dialog.content_h > 0.f) {
            // Scissor in framebuffer pixels (the canvas at 1x), scaled like the dialog.
            const float sx = cx0 + 480.f + (box.x - 480.f) * s;
            const float sy = cy0 + 272.f + (box.content_y + box.content_h - 272.f) * s;
            glEnable(GL_SCISSOR_TEST);
            scissor_rect(GLint(std::floor(sx)), GLint(std::floor(ch - sy)),
                GLsizei(std::ceil(box.w * s)), GLsizei(std::ceil(box.content_h * s)));
            sprites->draw(home_dialog_content_id, std::round(480.f - home_dialog.content_w * .5f),
                std::round(box.content_y - home_dialog.scroll), home_dialog.content_w, home_dialog.content_h,
                {1.f, 1.f, 1.f, b * visual->content});
            glDisable(GL_SCISSOR_TEST);
        }
        if (home_dialog.buttons == 0) {
            // Busy indicator style 7f5d82fb (ball 8) with texture ba195a37, under the message.
            const auto& dots = dialog_busy.snapshot();
            const float cy = box.content_y + box.content_h + 12.f + 16.f;
            if (dots.state != emucorev::paf::BusyState::idle)
                for (const auto& dot : dots.dots)
                    if (dot.size > 0 && dot.alpha)
                        sprites->draw(dialog_busy_ball_id, 480.f + dot.x - dot.size * .5f, cy - dot.y - dot.size * .5f,
                            dot.size, dot.size, {1.f, 1.f, 1.f, float(dot.alpha) * (1.f / 255.f) * b});
        }
        const float button_b = home_dialog.busy ? b * .5f : b;
        for (int i = 0; i < home_dialog.buttons; ++i) {
            const auto r = home_dialog_button(i);
            draw_plane_div(dialog_button_bg_id, r.x + r.w * .5f, r.y + r.h * .5f, r.w, r.h, 100, 60,
                emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049},
                {1.f, 1.f, 1.f, button_b});
            if (home_dialog.press == i || (home_dialog.key_focus && home_dialog.focus == i)) {
                sprites->set_additive_blend(true);
                draw_plane_div(dialog_button_glow_id, r.x + r.w * .5f, r.y + r.h * .5f, r.w, r.h, 100, 60,
                    emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049},
                    {1.f, 1.f, 1.f, button_b});
                sprites->set_additive_blend(false);
            }
            draw_host_image_centered(home_dialog_button_ids[i], r.x, r.y, r.w, r.h, {1.f, 1.f, 1.f, button_b});
        }
    }

    // Information page: plane, icon, rows in the list rectangle, back button (see home_info_page).
    void draw_home_info_page(float a) {
        sprites->draw(0, -cx0, -cy0, cw, ch, {0.f, 0.f, 0.f, 0.8f * a});
        draw_host_image_centered(home_dialog_icon_id, 480.f - 100.f, kInfoIconCentreY - 100.f, 200.f, 200.f,
            {1.f, 1.f, 1.f, a});
        if (home_dialog.content_h > 0.f) {
            const float sx = cx0 + kInfoListX, sy = cy0 + kInfoListY + kInfoListH;
            glEnable(GL_SCISSOR_TEST);
            scissor_rect(GLint(std::floor(sx)), GLint(std::floor(ch - sy)), GLsizei(std::ceil(kInfoListW)),
                GLsizei(std::ceil(kInfoListH)));
            sprites->draw(home_dialog_content_id, std::round(480.f - home_dialog.content_w * .5f),
                std::round(kInfoListY - home_dialog.scroll), home_dialog.content_w, home_dialog.content_h,
                {1.f, 1.f, 1.f, a});
            glDisable(GL_SCISSOR_TEST);
        }
        const auto back = home_info_back();
        sprites->draw(0x11c027f5u, back.x, back.y, back.w, back.h, {1.f, 1.f, 1.f, a});
        if (home_dialog.press == 0 || (home_dialog.key_focus && home_dialog.focus == 0)) {
            sprites->set_additive_blend(true);
            sprites->draw(0xf5b88e4au, back.x, back.y, back.w, back.h, {1.f, 1.f, 1.f, a});
            sprites->set_additive_blend(false);
        }
    }

    void close_home_info_page() {
        if (!home_dialog.open) return;
        home_dialog.open = false;
        home_dialog.anim_t = 0.f;
        emit_ui_sound(sound_cancel);
    }

    void apply_home_dialog_requests() {
        std::optional<PendingHomeDialog> request;
        bool close = false;
        std::vector<std::string> deleted;
        std::vector<std::pair<std::string, std::string>> renamed;
        {
            const std::lock_guard lock_guard(status_mutex);
            request.swap(pending_home_dialog);
            close = std::exchange(pending_home_dialog_close, false);
            deleted.swap(pending_deleted_titles);
            renamed.swap(pending_folder_renames);
            if (std::exchange(pending_folder_edit_end, false)) folder_editing = false;
        }
        for (const auto& [folder_id, name] : renamed) {
            for (int p = 0; p < desktop.page_count(); ++p)
                for (int sl = 0; sl < emucorev::paf::kHomeSlotsPerPage; ++sl) {
                    auto* e = desktop.entry_at(p, sl);
                    if (e && e->kind == emucorev::paf::HomeEntryKind::folder && e->id == folder_id) e->title = name;
                }
            persist_home_layout();
        }
        if ((close || !deleted.empty()) && home_dialog.open) {
            home_dialog.open = false;
            home_dialog.anim_t = 0.f;
        }
        if (close || !deleted.empty()) home_dialog.busy = false;
        for (const auto& id : deleted) removing_bubbles.try_emplace(id, 0.f);
        if (request) {
            // A dialog replacing an open one swaps its content in place.
            if (!home_dialog.open) home_dialog.anim_t = 0.f;
            home_dialog.open = true;
            home_dialog.busy = false;
            home_dialog.dragging = false;
            home_dialog.action = request->action;
            home_dialog.title_id = request->title_id;
            home_dialog.content_w = request->content_w;
            home_dialog.content_h = request->content_h;
            home_dialog.buttons = std::clamp(request->buttons, 0, 2);
            if (home_dialog.buttons == 0) dialog_busy.start(); else dialog_busy.stop();
            home_dialog.press = -1;
            home_dialog.scroll = 0.f;
            // Keys start on the first button: Cancel of a confirmation, the only one otherwise.
            home_dialog.focus = 0;
            home_dialog.key_focus = false;
        }
    }

    void step_home_dialog(float elapsed) {
        step_app_popup(elapsed);
        apply_home_dialog_requests();
        dialog_busy.tick(elapsed);
        home_dialog.anim_t = std::min(home_dialog.anim_t + elapsed, 1e3f);
        folder_caret_t += elapsed;
        if (!edit_visual.folder_open) folder_editing = false;
        for (auto it = folder_pop.begin(); it != folder_pop.end();) {
            it->second += elapsed;
            it = it->second >= kFolderPopDelay + kFolderPopSeconds ? folder_pop.erase(it) : std::next(it);
        }
        for (auto& [id, t] : removing_bubbles) {
            if (t >= kBubbleRemoveSeconds) continue;
            t += elapsed;
            // Gone: the host reloads the catalog without it.
            if (t >= kBubbleRemoveSeconds) emit_activity_strings(&home_action_callback, "deleted", &id);
        }
    }

    // Button i of the open dialog: buttons[1] (OK) of a two-button dialog asks the host to go ahead
    // (action "<dialog action>_confirm") and waits for it; any other button closes the dialog.
    void activate_home_dialog_button(int index) {
        if (!home_dialog.open || home_dialog.busy || index < 0 || index >= home_dialog.buttons) return;
        if (home_dialog.action == "page_background") {
            // The edit-mode wallpaper tool's choice (Default / Select): each button reports itself.
            home_dialog.open = false;
            emit_ui_sound(sound_decide);
            emit_activity_strings(&home_action_callback, home_dialog.action + "_" + std::to_string(index),
                &home_dialog.title_id);
            return;
        }
        if (home_dialog.buttons == 2 && index == 1) {
            home_dialog.busy = true;
            emit_ui_sound(sound_decide);
            const std::string action = home_dialog.action + "_confirm";
            emit_activity_strings(&home_action_callback, action, &home_dialog.title_id);
            return;
        }
        home_dialog.open = false;
        home_dialog.anim_t = 0.f;
        emit_ui_sound(home_dialog.buttons == 2 ? sound_cancel : sound_decide);
    }

    int32_t handle_home_dialog_touch(int action, float px, float py) {
        const auto box = home_dialog_box();
        if (home_info_page()) {
            // The page has the back button and the scrolling list, no dialog buttons.
            if (action == AMOTION_EVENT_ACTION_DOWN) {
                home_dialog.press = home_info_back().contains(px, py) ? 0 : -1;
                home_dialog.dragging = home_dialog.press < 0 && box_contains(box, px, py);
                home_dialog.drag_y = py;
                home_dialog.key_focus = false;
            } else if (action == AMOTION_EVENT_ACTION_MOVE) {
                if (home_dialog.dragging) {
                    home_dialog.scroll = std::clamp(home_dialog.scroll - (py - home_dialog.drag_y), 0.f, home_dialog_max_scroll());
                    home_dialog.drag_y = py;
                }
            } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
                const int pressed = std::exchange(home_dialog.press, -1);
                home_dialog.dragging = false;
                if (action == AMOTION_EVENT_ACTION_UP && pressed == 0 && home_info_back().contains(px, py))
                    close_home_info_page();
            }
            return 1;
        }
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            home_dialog.press = home_dialog.busy ? -1 : home_dialog_button_at(px, py);
            home_dialog.dragging = home_dialog.press < 0 && py >= box.content_y && py < box.content_y + box.content_h;
            home_dialog.drag_y = py;
            home_dialog.key_focus = false;
        } else if (action == AMOTION_EVENT_ACTION_MOVE) {
            if (home_dialog.dragging) {
                home_dialog.scroll = std::clamp(home_dialog.scroll - (py - home_dialog.drag_y), 0.f, home_dialog_max_scroll());
                home_dialog.drag_y = py;
            }
        } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            const int pressed = std::exchange(home_dialog.press, -1);
            home_dialog.dragging = false;
            if (action == AMOTION_EVENT_ACTION_UP && pressed >= 0 && home_dialog_button_at(px, py) == pressed)
                activate_home_dialog_button(pressed);
        }
        return 1;
    }

    void handle_home_option(HomeOption option) {
        if (callout_member >= 0) {
            const int cat = callout_member_catalog();
            callout_open = false;
            callout_member = -1;
            if (cat < 0 || option == HomeOption::create_folder) return;
            emit_ui_sound(sound_decide);
            const std::string action = option == HomeOption::delete_app ? "delete"
                : option == HomeOption::update_history ? "update_history" : "information";
            emit_activity_strings(&home_action_callback, action, &home_catalog_ids[static_cast<std::size_t>(cat)]);
            return;
        }
        const auto* entry = desktop.entry_at(callout_page, callout_slot);
        callout_open = false;
        if (!entry) return;
        switch (option) {
        case HomeOption::create_folder:
            desktop.create_folder_at(callout_page, callout_slot, current_default_folder_title());
            home_scroll.set_page_count(desktop.page_count());
            sync_visual_slots_with_desktop();
            persist_home_layout();
            emit_ui_sound(sound_decide);
            return;
        case HomeOption::delete_app:
        case HomeOption::update_history:
        case HomeOption::information: {
            // The host builds the dialog (nativeHomeDialog) for this title.
            emit_ui_sound(sound_decide);
            const std::string action = option == HomeOption::delete_app ? "delete"
                : option == HomeOption::update_history ? "update_history" : "information";
            emit_activity_strings(&home_action_callback, action, &entry->id);
            return;
        }
        }
    }

    // ---- Quick menu (impose_plugin), opened by holding the PS button ----
    // Base template eadff4f2: a full-screen plane (style a067be45, colour 0.16), the lower half
    // gradient 8c2e658d (style 578e3212, 960x288 from the centre down; impose_plugin.rco: style
    // colour (1, 1, 1, 1), planeobj with texture0 only, plain alpha blending; style a067be45 colour
    // (0.16, 0.16, 0.16, 1), no texture; at open shell.elf FUN_8114c460 sets the band's colour to
    // (0.5, 0.5, 0.5, 1) and its rotation to (pi, 0, 0), see draw_quick_menu), a 960x512 scroll view at
    // PAF y -16 holding a vertical box (top margin 18, bottom 30) and the close plane_button
    // (style b032e738: 11c027f5 + additive f5b88e4a) 46x46 at PAF (-449, 209). Rows are 728x70
    // groups centred in the box, each section followed by the 835x20 separator 0a829e02 (style
    // 26c7781e). Sections as shell.elf FUN_8114c460 adds them on a handheld system: Power
    // (fae265f7), Brightness (abc42164; Master Volume 84e0f33a is the PS TV alternative,
    // ScePafMisc 7ED8F03C), Network (950bfa5a), Music (8b23313d), Disable Microphone (1b8f1fe1),
    // Prioritize Chat Audio for [Party] (d2f5bb83). Row parts: icon (80x80 at the group's left
    // edge), label (style 2c64a9f4: 24 px bold) 44 px right of it, Standby / Power Off buttons
    // (styles aa8fd8a1 green / 8e1395ea red on 3d132ed4, highlight 74319925, glow 9b7bed4b,
    // 300x54, right edge 12 px past the group), slidebars (style 30396cea: base 53e25bfa tinted
    // 0.8/0.3, knob 375407d1 64x64, 380x14 centred 180 px right of the group centre, end icons
    // 50x50), check boxes (style 9f20f898: 23f741a2 two frames, 46x46, right edge 7 px past),
    // Network composite buttons (style 65e10055: 74319925, 6 apart, 68 px below the group centre;
    // without a mobile modem FUN_81158e12 removes Mobile Network and widens the other three to
    // 256 px). Accessibility (8a49dcb4) only with /CONFIG/ACCESSIBILITY/shortcut set
    // (FUN_8114b246); the shell has no such setting, so it stays hidden as on a default system.
    // Opening/closing: paf effect 0xf on the base plane (ScePafCommon 6CF3A3C8 / B48C9BDC,
    // durations C85E4F3A / DE5322EB): in 400 ms sliding up from one screen height below (curve
    // 0x1d) while fading in over 320 ms (quad-out); out 250 ms sliding down (quad-in) while fading
    // out over 150 ms (quad-in). Sounds as the paf common sound styles: buttons 20413274 and
    // composite 4ecae460 = decide, close 20ef7a84 = cancel, check box 3245a8d0 = decide when
    // checked, cancel when unchecked. PROVISIONAL: the PS hold time (the hold is detected outside
    // shell.self) and that the network radios cannot be switched here (shown disabled).
    enum class QmKind { label, icon, disabled_icon, button_green, button_red, slider, checkbox, composite, separator };
    enum class QmAction { none, standby, power_off, brightness, music, mic, party };
    struct QmItem {
        QmKind kind; QmAction action; std::uint32_t tex; std::uint32_t image; float x, y, w, h;  // y: content
        std::uint32_t tex2 = 0, tex3 = 0;
    };
    struct QuickMenu {
        bool open = false, closing = false, dragging = false;
        float anim_t = 0.f, scroll = 0.f, drag_y = 0.f, down_y = 0.f, velocity = 0.f;
        float brightness = 0.5f, music = 0.5f;
        bool mic_off = false, party = false;
        int press = -1, slide = -1;
        bool close_press = false;
    } qm;
    // The scroll view (impose template eadff4f2) is adjust-fit to its 960x544 parent in height (paf
    // Widget::UpdateAdjustChildSize: mode 2 takes the parent's size) at pos y -16: PAF y 256..-288, so
    // the clip starts 16 px below the screen top; the box inside has a top margin of 18.
    static constexpr float kQmTop = 16.f + 18.f, kQmViewTop = 16.f, kQmViewHeight = 544.f,
        kQmContent = 18.f + 830.f + 30.f;
    std::vector<QmItem> qm_items() const {
        std::vector<QmItem> items;
        const float gl = 480.f - 364.f, gr = 480.f + 364.f;  // 728 wide groups
        auto row_label = [&](std::uint32_t image, std::uint32_t icon, float y) {
            items.push_back({QmKind::icon, QmAction::none, icon, 0, gl - 40.f, y + 35.f - 40.f, 80.f, 80.f});
            items.push_back({QmKind::label, QmAction::none, 0, image, gl + 44.f, y + 35.f, 0.f, 0.f});
        };
        auto separator = [&](float y) {
            items.push_back({QmKind::separator, QmAction::none, 0x0a829e02u, 0, 480.f - 417.5f, y, 835.f, 20.f});
        };
        auto slider = [&](QmAction action, float y, std::uint32_t min_icon, std::uint32_t max_icon, float min_m, float max_m) {
            QmItem s{QmKind::slider, action, 0, 0, 660.f - 190.f, y + 35.f - 7.f, 380.f, 14.f};
            s.tex2 = min_icon; s.tex3 = max_icon;
            items.push_back(s);
            items.push_back({QmKind::icon, QmAction::none, min_icon, 0, 470.f - min_m - 50.f, y + 10.f, 50.f, 50.f});
            items.push_back({QmKind::icon, QmAction::none, max_icon, 0, 850.f + max_m, y + 10.f, 50.f, 50.f});
        };
        auto checkbox = [&](QmAction action, float y) {
            items.push_back({QmKind::checkbox, action, 0x23f741a2u, 0, gr + 7.f - 46.f, y + 12.f, 46.f, 46.f});
        };
        float y = 0.f;
        // Power: Standby, then Power Off on its own row.
        row_label(qm_image_power, 0x407d36feu, y);
        items.push_back({QmKind::button_green, QmAction::standby, 0, qm_image_standby, gr + 12.f - 300.f, y + 8.f, 300.f, 54.f});
        items.push_back({QmKind::button_red, QmAction::power_off, 0, qm_image_power_off, gr + 12.f - 300.f, y + 78.f, 300.f, 54.f});
        y += 140.f; separator(y); y += 20.f;
        row_label(qm_image_brightness, 0x48bebf9fu, y);
        slider(QmAction::brightness, y, 0x9684c4d6u, 0x54db00a6u, 20.f, 18.f);
        y += 70.f; separator(y); y += 20.f;
        // Network: a 240 tall group, title 85 above its centre, the switches 68 below.
        items.push_back({QmKind::icon, QmAction::none, 0x68744fc2u, 0, gl - 40.f, y + 120.f - 85.f - 40.f, 80.f, 80.f});
        items.push_back({QmKind::label, QmAction::none, 0, qm_image_network, gl + 44.f, y + 120.f - 85.f, 0.f, 0.f});
        // Flight Mode, Wi-Fi, Bluetooth (no mobile modem: Mobile Network removed, the rest 256 wide).
        const std::uint32_t net_icons[3]{0x84aeb193u, 0x5dd183bfu, 0x7937bed4u};
        const std::uint32_t net_labels[3]{qm_image_flight, qm_image_flight + 1u, qm_image_flight + 3u};
        for (int i = 0; i < 3; ++i)
            items.push_back({QmKind::composite, QmAction::none, net_icons[i], net_labels[i],
                90.f + static_cast<float>(i) * 262.f, y + 120.f + 68.f - 40.f, 256.f, 80.f});
        y += 240.f; separator(y); y += 20.f;
        row_label(qm_image_music, 0x3464cf21u, y);
        slider(QmAction::music, y, 0x1c76b622u, 0xffdd8dc3u, 16.f, 22.f);
        items.push_back({QmKind::label, QmAction::none, 0, qm_image_no_songs, gl + 44.f, y + 70.f + 35.f, 0.f, 0.f});
        // Previous / play / next: disabled plane_buttons (enable 0) at the group centre + 43/180/317.
        const std::uint32_t transport[3]{0xcc20a8b7u, 0x5407d026u, 0xc6573aa8u};
        for (int i = 0; i < 3; ++i)
            items.push_back({QmKind::disabled_icon, QmAction::none, transport[i], 0,
                480.f + (i == 0 ? 43.f : i == 1 ? 180.f : 317.f) - 32.f, y + 70.f + 35.f - 8.f - 32.f, 64.f, 64.f});
        y += 140.f; separator(y); y += 20.f;
        row_label(qm_image_disable_mic, 0x9aa5cd22u, y);
        checkbox(QmAction::mic, y);
        y += 70.f; separator(y); y += 20.f;
        row_label(qm_image_party_audio, 0x03e9e310u, y);
        checkbox(QmAction::party, y);
        return items;
    }
    float qm_max_scroll() const { return std::max(0.f, kQmContent - kQmViewHeight); }
    float qm_value(QmAction a) const { return a == QmAction::brightness ? qm.brightness : qm.music; }
    bool qm_checked(QmAction a) const { return a == QmAction::mic ? qm.mic_off : qm.party; }

    // libpaf LUT curves: 1 - lut(1 - t), lut = 33 samples linearly interpolated.
    static float paf_lut_curve(const std::uint32_t (&lut)[33], float t) {
        if (!(t > 0.f)) return 0.f;
        const float x = 1.f - t;
        if (!(x > 0.f)) return 1.f;
        const float s = x * 32.f;
        const int i = static_cast<int>(s);
        const float f = s - static_cast<float>(i);
        const float v = std::bit_cast<float>(lut[i + 1]) * f + std::bit_cast<float>(lut[i]) * (1.f - f);
        return 1.f - v;
    }
    // paf curve 0x1e (libpaf FUN_8104a9f0, table 81298c18).
    static float paf_curve_1e(float t) {
        static constexpr std::uint32_t lut[33]{0x0u, 0x3b5d6170u, 0x3becfa6au, 0x3c3e596du, 0x3c87e38fu,
            0x3cb5daadu, 0x3ce99e95u, 0x3d11e215u, 0x3d32799au, 0x3d56f438u, 0x3d7fbacbu, 0x3d96a0dcu,
            0x3db00581u, 0x3dcc53b1u, 0x3debdc27u, 0x3e077c46u, 0x3e1b0707u, 0x3e30c5a8u, 0x3e48f6cfu,
            0x3e63df6eu, 0x3e80e68eu, 0x3e918aecu, 0x3ea40ce9u, 0x3eb8a1e0u, 0x3ecf8594u, 0x3ee8fa37u,
            0x3f02a4fdu, 0x3f1263a6u, 0x3f23e6f7u, 0x3f376241u, 0x3f4d0e99u, 0x3f652b91u, 0x3f800000u};
        return paf_lut_curve(lut, t);
    }
    // paf curve 0x1d (libpaf FUN_8104aa94, table 81298c9c).
    static float paf_curve_1d(float t) {
        static constexpr std::uint32_t lut[33]{0x0u, 0x3b0f648cu, 0x3b9a2403u, 0x3bf8c650u, 0x3c329e4du,
            0x3c709d8cu, 0x3c9bb491u, 0x3cc41355u, 0x3cf212d7u, 0x3d1338f8u, 0x3d31055cu, 0x3d52e947u,
            0x3d797460u, 0x3d92a1f9u, 0x3dab88cau, 0x3dc7d673u, 0x3de80171u, 0x3e064884u, 0x3e1b0faeu,
            0x3e32ad3fu, 0x3e4d859du, 0x3e6c0a07u, 0x3e875dffu, 0x3e9b176au, 0x3eb18527u, 0x3ecb06c4u,
            0x3ee808eau, 0x3f0483dcu, 0x3f1747fau, 0x3f2ca149u, 0x3f44eb25u, 0x3f608de3u, 0x3f800000u};
        return paf_lut_curve(lut, t);
    }
    // Alpha and downward offset of the whole quick menu now; false when it is not shown.
    bool qm_visual(float& alpha, float& dy) const {
        using emucorev::paf::AnimationCurve;
        if (qm.open) {
            alpha = emucorev::paf::evaluate_curve(AnimationCurve::quadratic_out, std::min(qm.anim_t / 0.32f, 1.f));
            dy = 544.f * (1.f - paf_curve_1d(std::min(qm.anim_t / 0.4f, 1.f)));
            return true;
        }
        if (!qm.closing) return false;
        alpha = 1.f - emucorev::paf::evaluate_curve(AnimationCurve::quadratic_in, std::min(qm.anim_t / 0.15f, 1.f));
        dy = 544.f * emucorev::paf::evaluate_curve(AnimationCurve::quadratic_in, std::min(qm.anim_t / 0.25f, 1.f));
        return true;
    }

    void open_quick_menu() {
        if (qm.open) return;
        qm.open = true;
        qm.closing = false;
        qm.anim_t = 0.f;
        qm.scroll = 0.f;
        qm.press = qm.slide = -1;
        callout_open = false;
        {
            const std::lock_guard lock_guard(status_mutex);
            qm.brightness = host_quick_menu_brightness;
            qm.music = host_quick_menu_music;
            qm.mic_off = host_quick_menu_mic_off;
        }
    }
    void close_quick_menu() {
        if (!qm.open) return;
        qm.open = false;
        qm.closing = true;
        qm.anim_t = 0.f;
        qm.press = qm.slide = -1;
        emit_ui_sound(sound_cancel);
    }

    void step_quick_menu(float elapsed) {
        qm.anim_t += elapsed;
        if (qm.closing && qm.anim_t >= 0.25f) qm.closing = false;
        if (!qm.dragging && qm.velocity != 0.f) {
            qm.scroll = std::clamp(qm.scroll + qm.velocity * elapsed, 0.f, qm_max_scroll());
            qm.velocity *= std::pow(0.02f, elapsed);
            if (std::abs(qm.velocity) < 5.f) qm.velocity = 0.f;
        }
        if (ps_hold_active) {
            ps_hold_elapsed += elapsed;
            if (ps_hold_elapsed >= kPsHoldSeconds) {
                ps_hold_active = false;
                ps_hold_fired = true;
                topbar_drag = false;
                open_quick_menu();
            }
        }
    }

    void draw_quick_menu() {
        float b = 0.f, dy = 0.f;
        if (!qm_visual(b, dy) || b <= 0.003f) return;
        sprites_begin();
        sprites->draw(0, -cx0, -cy0 + dy, cw, ch, {0.16f, 0.16f, 0.16f, b});
        // shell.elf FUN_8114c460 (after TemplateOpen eadff4f2) finds the band (id 0xc5b83462) and calls
        // SetColor (0.5, 0.5, 0.5, 1) and SetRot (pi, 0, 0): the band is grey and turned upside down,
        // so the texture's alpha 238 row is at the bottom of the screen and fades up to the centre.
        sprites->draw_patch(0x8c2e658du, -cx0, 272.f + dy, cw, 288.f + cy0, 0.f, 1.f, 1.f, -1.f,
            {0.5f, 0.5f, 0.5f, b});
        glEnable(GL_SCISSOR_TEST);
        // scrolled rows run up to the top edge of the screen (user check on the device: no cut line below the top)
        const GLint qm_clip_bottom = GLint(std::floor(ch - (kQmViewTop + kQmViewHeight + cy0 + dy)));
        scissor_rect(0, qm_clip_bottom, GLsizei(cw), std::max<GLsizei>(0, GLsizei(ch) - qm_clip_bottom));
        const auto items = qm_items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& it = items[i];
            const float y = kQmTop + it.y - qm.scroll + dy;
            if (y > 560.f || y + std::max(it.h, 40.f) < 0.f) continue;
            const bool pressed = qm.press == static_cast<int>(i);
            switch (it.kind) {
            case QmKind::separator:
                draw_plane_div(it.tex, it.x + it.w * .5f, y + it.h * .5f, it.w, it.h, 2, 4,
                    emucorev::paf::PlaneDivMode::Grid3x3, 0, 0, {kDiv049, kDiv049}, {kDiv049, kDiv049}, {1.f, 1.f, 1.f, b});
                break;
            case QmKind::icon:
                sprites->draw(it.tex, it.x, y, it.w, it.h, {1.f, 1.f, 1.f, b});
                break;
            case QmKind::disabled_icon:  // plane_button with enable 0: disabled ButtonBase alpha 0.3
                sprites->draw(it.tex, it.x, y, it.w, it.h, {1.f, 1.f, 1.f, b * .3f});
                break;
            case QmKind::label:
                draw_host_label_left(it.image, it.x, y, b);
                break;
            case QmKind::button_green:
            case QmKind::button_red: {
                const std::array<float, 4> colour = it.kind == QmKind::button_green
                    ? std::array<float, 4>{0.f, 0.6f, 0.1f, b} : std::array<float, 4>{0.78f, 0.f, 0.12f, b};
                draw_plane_div(0x3d132ed4u, it.x + it.w * .5f, y + it.h * .5f, it.w, it.h, 100, 60,
                    emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049}, colour);
                if (pressed) {
                    sprites->set_additive_blend(true);
                    draw_plane_div(dialog_button_glow_id, it.x + it.w * .5f, y + it.h * .5f, it.w, it.h, 100, 60,
                        emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049}, {1.f, 1.f, 1.f, b});
                    sprites->set_additive_blend(false);
                }
                draw_host_image_centered(it.image, it.x, y, it.w, it.h, {1.f, 1.f, 1.f, b});
                break;
            }
            case QmKind::slider: {
                draw_plane_div(progress_base_id, it.x + it.w * .5f, y + it.h * .5f, it.w, it.h,
                    static_cast<std::uint16_t>(shell_transfers::kBarTexWidth), static_cast<std::uint16_t>(shell_transfers::kBarTexHeight),
                    emucorev::paf::PlaneDivMode::Grid3x1, 1, 1, {.5f, .5f}, {0.f, 0.f}, {0.8f, 0.8f, 0.8f, 0.3f * b});
                const float knob_x = it.x + it.w * qm_value(it.action);
                sprites->draw(0x375407d1u, knob_x - 32.f, y + it.h * .5f - 32.f, 64.f, 64.f, {1.f, 1.f, 1.f, b});
                break;
            }
            case QmKind::checkbox: {
                const float v = qm_checked(it.action) ? .5f : 0.f;
                sprites->draw_patch(it.tex, it.x, y, it.w, it.h, 0.f, v, 1.f, .5f, {1.f, 1.f, 1.f, b});
                if (pressed) {
                    sprites->set_additive_blend(true);
                    sprites->draw(0xad721c77u, it.x, y, it.w, it.h, {1.f, 1.f, 1.f, b});
                    sprites->set_additive_blend(false);
                }
                break;
            }
            case QmKind::composite: {
                // Style 65e10055 parts: bg 74319925 at the button size, the 80x80 image 90 above the
                // centre, the label (16 px bold, 160 wide) centred; the on-lamp dc08d24d is not lit.
                // The radios cannot be switched from here: drawn as a disabled PAF ButtonBase
                // (libpaf 0x810e203a: colour (1, 1, 1, 0.3), text objects at 2/3 of that alpha and
                // 0xe6/0x100 brightness).
                const float a = b * .3f;
                const float cx = it.x + it.w * .5f, cy = y + it.h * .5f;
                draw_plane_div(dialog_button_bg_id, cx, cy, it.w, it.h, 100, 60,
                    emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049}, {1.f, 1.f, 1.f, a});
                sprites->draw(it.tex, cx - 40.f, cy - 90.f - 40.f, 80.f, 80.f, {1.f, 1.f, 1.f, a});
                draw_host_image_centered(it.image, it.x, y, it.w, it.h, {0.898f, 0.898f, 0.898f, a * 2.f / 3.f});
                break;
            }
            }
        }
        glDisable(GL_SCISSOR_TEST);
        // Close button (fixed, outside the scroll view).
        const float bx = 480.f - 449.f - 23.f, by = 272.f - 209.f - 23.f + dy;
        sprites->draw(0x11c027f5u, bx, by, 46.f, 46.f, {1.f, 1.f, 1.f, b});
        if (qm.close_press) {
            sprites->set_additive_blend(true);
            sprites->draw(0xf5b88e4au, bx, by, 46.f, 46.f, {1.f, 1.f, 1.f, b});
            sprites->set_additive_blend(false);
        }
    }

    // A host label raster with its left edge at x, vertically centred on cy (start side mirrored
    // by the host for right-to-left text).
    void draw_host_label_left(std::uint32_t id, float x, float cy, float alpha) {
        float w = 0.f, h = 0.f;
        {
            const std::lock_guard lock_guard(status_mutex);
            const auto it = host_images.find(id);
            if (it == host_images.end()) return;
            w = float(it->second.width);
            h = float(it->second.height);
        }
        sprites->draw(id, std::round(x), std::round(cy - h * .5f), w, h, {1.f, 1.f, 1.f, alpha});
    }

    void qm_apply(const QmItem& it, float px) {
        if (it.kind == QmKind::slider) {
            const float v = std::clamp((px - it.x) / it.w, 0.f, 1.f);
            (it.action == QmAction::brightness ? qm.brightness : qm.music) = v;
            const std::string value = std::to_string(v);
            emit_activity_strings(&home_action_callback,
                it.action == QmAction::brightness ? "qm_brightness" : "qm_music", &value);
        }
    }

    int32_t handle_quick_menu_touch(int action, float px, float py) {
        const auto items = qm_items();
        const float bx = 480.f - 449.f, by = 272.f - 209.f;
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            qm.press = qm.slide = -1;
            qm.close_press = std::hypot(px - bx, py - by) <= 30.f;
            qm.down_y = qm.drag_y = py;
            qm.dragging = false;
            qm.velocity = 0.f;
            if (qm.close_press || py < kQmViewTop) return 1;
            for (std::size_t i = 0; i < items.size(); ++i) {
                const auto& it = items[i];
                const float y = kQmTop + it.y - qm.scroll;
                const bool hit = it.kind == QmKind::slider
                    ? (px >= it.x - 32.f && px <= it.x + it.w + 32.f && std::abs(py - (y + it.h * .5f)) <= 32.f)
                    : (px >= it.x && px < it.x + it.w && py >= y && py < y + it.h);
                if (!hit) continue;
                if (it.kind == QmKind::slider) { qm.slide = static_cast<int>(i); qm_apply(it, px); return 1; }
                if (it.kind == QmKind::button_green || it.kind == QmKind::button_red || it.kind == QmKind::checkbox) {
                    qm.press = static_cast<int>(i);
                    return 1;
                }
            }
            return 1;
        }
        if (action == AMOTION_EVENT_ACTION_MOVE) {
            if (qm.slide >= 0) { qm_apply(items[static_cast<std::size_t>(qm.slide)], px); return 1; }
            if (!qm.dragging && std::abs(py - qm.down_y) > 12.f) { qm.dragging = true; qm.press = -1; }
            if (qm.dragging) {
                qm.velocity = (qm.drag_y - py) * 60.f;
                qm.scroll = std::clamp(qm.scroll + (qm.drag_y - py), 0.f, qm_max_scroll());
                qm.drag_y = py;
            }
            return 1;
        }
        if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            const bool up = action == AMOTION_EVENT_ACTION_UP;
            if (qm.close_press) {
                qm.close_press = false;
                if (up && std::hypot(px - bx, py - by) <= 30.f) close_quick_menu();
                return 1;
            }
            const int pressed = std::exchange(qm.press, -1);
            qm.slide = -1;
            qm.dragging = false;
            if (!up || pressed < 0) return 1;
            const auto& it = items[static_cast<std::size_t>(pressed)];
            const float y = kQmTop + it.y - qm.scroll;
            if (!(px >= it.x && px < it.x + it.w && py >= y && py < y + it.h)) return 1;
            emit_ui_sound(it.kind != QmKind::checkbox || !qm_checked(it.action) ? sound_decide : sound_cancel);
            switch (it.action) {
            case QmAction::standby:
                qm.open = false;
                relock_shell();
                break;
            case QmAction::power_off: {
                qm.open = false;
                const std::string none;
                emit_activity_strings(&home_action_callback, "qm_power_off", &none);
                break;
            }
            case QmAction::mic: {
                qm.mic_off = !qm.mic_off;
                const std::string value = qm.mic_off ? "1" : "0";
                emit_activity_strings(&home_action_callback, "qm_mic", &value);
                break;
            }
            case QmAction::party: qm.party = !qm.party; break;
            default: break;
            }
        }
        return 1;
    }

    // Standby: the shell goes back to its lock screen (the folded page at rest).
    void relock_shell() {
        lock_anim_state = LockAnimState::idle;
        home_visible = false;
        lock_page_alpha = 1.f;
        lock_exit_z = 0.f;
        update_lock_fold(lock_fold_point(lock_layout.rest));
    }

    // PS button: a short press goes Home (the LiveArea deck slides to Home), holding it opens the
    // quick menu. Gamepads: KEYCODE_BUTTON_MODE (the Home/Guide/Mode key); touch screens: holding
    // the information bar, whose Home chip is the touch way to Home.
    static constexpr float kPsHoldSeconds = 0.55f;  // PROVISIONAL: the firmware hold time is not traced
    bool ps_hold_active = false, ps_hold_fired = false;
    float ps_hold_elapsed = 0.f;
    void ps_down() { ps_hold_active = true; ps_hold_fired = false; ps_hold_elapsed = 0.f; }
    // Returns whether the release was a short press (the caller does the Home action).
    bool ps_up() {
        const bool short_press = ps_hold_active && !ps_hold_fired;
        ps_hold_active = false;
        return short_press;
    }

    void draw_notification_overlay() {
        if (notif_blend <= 0.003f) return;
        const float b = notif_blend;
        sprites_begin();
        // Home below the status bar dims while the balloon is shown.
        sprites->draw(0, -cx0, -cy0, cw, ch, {0.f, 0.f, 0.f, 0.32f * b});
        if (!transfers.empty()) {
            draw_transfer_list(b);
            return;
        }
        float text_w = 0.f, text_h = 0.f;
        {
            const std::lock_guard lock_guard(status_mutex);
            if (const auto it = host_images.find(notification_text_image_id); it != host_images.end()) {
                text_w = float(it->second.width);
                text_h = float(it->second.height);
            }
        }
        const float body_w = std::max(text_w - 8.f + 58.f, 120.f);
        const std::array<float, 4> tint{1.f, 1.f, 1.f, b};
        const float left = draw_notification_balloon(body_w, 99.5f, tint);
        if (text_w > 0.f) {
            const float body_left = left + 7.f;
            sprites->draw(notification_text_image_id, body_left + (body_w - (text_w - 8.f)) * .5f - 4.f,
                canvas_top() + 110.f - 32.f, text_w, text_h, tint);
        }
    }

    void open_livearea_tab(const std::string& title_id, int catalog_index, float x, float y) {
        emit_request_livearea(title_id);
        livearea_deck.open_or_focus(title_id, catalog_index, x, y);
    }

    void sync_transfers() {
        {
            const std::lock_guard lock_guard(status_mutex);
            if (host_transfers_revision == applied_transfers_revision) return;
            transfers = host_transfers;
            applied_transfers_revision = host_transfers_revision;
        }
        std::erase_if(finished_transfer_keys, [&](const std::string& key) {
            return std::none_of(transfers.begin(), transfers.end(), [&](const auto& t) { return t.key == key; }); });
        std::erase_if(transfers, [&](const auto& t) { return finished_transfer_keys.contains(t.key); });
        transfer_bubble_fraction.clear();
        for (const auto& t : transfers)
            if (!t.title_id.empty() && shell_transfers::is_active(t.phase))
                transfer_bubble_fraction.try_emplace(t.title_id, t.fraction);
        notif_scroll = std::clamp(notif_scroll, 0.f, shell_transfers::max_scroll(transfers.size()));
        if (!notif_confirm_key.empty() && std::none_of(transfers.begin(), transfers.end(), [&](const auto& t) {
                return t.key == notif_confirm_key && shell_transfers::can_cancel(t.phase); }))
            notif_confirm_key.clear();
        if (notif_press_entry >= static_cast<int>(transfers.size())) notif_press_entry = -1;
        // What changes while the list is open is seen.
        if (notif_open) shell_transfers::mark_seen(transfers, transfers_seen);
    }

    void open_notifications() {
        notif_open = true;
        notif_confirm_key.clear();
        notif_scroll = 0.f;
        notif_touch = false;
        notif_press_entry = notif_press_button = -1;
        shell_transfers::mark_seen(transfers, transfers_seen);
        emit_ui_sound(sound_decide);
    }

    void close_notifications() {
        while (!notif_removals.empty()) {   // the cards that were leaving leave now
            const std::string key = notif_removals.back().key;
            notif_removals.pop_back();
            finish_transfer(key, "dismiss");
        }
        notif_swipe_idx = notif_swipe_cand = -1;
        notif_swipe_dx = 0.f;
        notif_press_clear = false;
        notif_open = false;
        notif_confirm_key.clear();
        notif_touch = false;
        notif_press_entry = notif_press_button = -1;
        emit_ui_sound(sound_cancel);
    }

    // The host acts on it (GuestDownloads); the entry leaves the list right away.
    void finish_transfer(const std::string& key, const char* action) {
        const std::string what = action;
        emit_activity_strings(&transfer_action_callback, key, &what);
        finished_transfer_keys.insert(key);
        transfers.erase(std::remove_if(transfers.begin(), transfers.end(),
            [&](const auto& t) { return t.key == key; }), transfers.end());
        notif_scroll = std::clamp(notif_scroll, 0.f, shell_transfers::max_scroll(transfers.size()));
    }

    // Selecting an entry: downloads ask to cancel, a failed install with its package kept installs
    // again (firmware: install "by selecting the notification"), an installed title opens its
    // LiveArea, other finished or failed entries leave the list. An install in progress has no action.
    void activate_transfer(std::size_t index) {
        using shell_transfers::Action;
        using shell_transfers::Phase;
        const auto t = transfers[index];
        const auto action = shell_transfers::select_action(t);
        if (action == Action::confirm_cancel) {
            notif_confirm_key = t.key;
            emit_ui_sound(sound_decide);
            return;
        }
        if (action == Action::retry) {
            emit_ui_sound(sound_decide);
            const std::string what = "retry";
            emit_activity_strings(&transfer_action_callback, t.key, &what);
            return;
        }
        if (action != Action::dismiss) return;
        emit_ui_sound(sound_decide);
        finish_transfer(t.key, "dismiss");
        if (t.phase != Phase::installed) return;
        const auto found = std::find(home_catalog_ids.begin(), home_catalog_ids.end(), t.title_id);
        if (found == home_catalog_ids.end()) return;
        notif_open = false;
        notif_confirm_key.clear();
        open_livearea_tab(t.title_id, static_cast<int>(found - home_catalog_ids.begin()), 480.f, 272.f);
    }

    void handle_transfer_touch(int action, float px, float py) {
        using namespace shell_transfers;
        const auto g = notif_list_geometry();
        const float lx = px - g.list_x, ly = py - g.list_y;
        const bool clear_visible = notif_clearable();
        const float body_h = g.content_h + (clear_visible ? kClearAreaHeight : 0.f);
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            notif_touch = true;
            notif_touch_moved = false;
            notif_touch_x = px;
            notif_touch_y = notif_touch_last_y = py;
            notif_swipe_idx = notif_swipe_cand = -1;
            notif_swipe_dx = 0.f;
            notif_press_clear = clear_visible && clear_button(g.list_x, g.list_y, g.content_h).contains(px, py);
            // The cards stay still while others leave.
            notif_press_entry = notif_confirm_key.empty() && notif_removals.empty() && !notif_press_clear
                ? entry_at(lx, ly, notif_scroll, transfers.size()) : -1;
            notif_press_button = notif_confirm_key.empty() ? -1 : confirm_button_at(lx, ly);
            // A finished or failed card can be swiped away.
            if (notif_press_entry >= 0 && can_dismiss(transfers[static_cast<std::size_t>(notif_press_entry)].phase))
                notif_swipe_cand = notif_press_entry;
            return;
        }
        if (!notif_touch) return;
        if (action == AMOTION_EVENT_ACTION_MOVE) {
            // PROVISIONAL 12 px slop before the list scrolls under the finger or a card is dragged sideways.
            if (!notif_touch_moved && std::hypot(px - notif_touch_x, py - notif_touch_y) > 12.f) {
                notif_touch_moved = true;
                notif_press_clear = false;
                if (notif_swipe_cand >= 0 && std::abs(px - notif_touch_x) > std::abs(py - notif_touch_y))
                    notif_swipe_idx = notif_swipe_cand;
                notif_press_entry = notif_press_button = -1;
            }
            if (notif_swipe_idx >= 0)
                notif_swipe_dx = px - notif_touch_x;
            else if (notif_touch_moved && notif_confirm_key.empty())
                notif_scroll = std::clamp(notif_scroll - (py - notif_touch_last_y), 0.f, max_scroll(transfers.size()));
            notif_touch_last_y = py;
            return;
        }
        if (action != AMOTION_EVENT_ACTION_UP && action != AMOTION_EVENT_ACTION_CANCEL) return;
        notif_touch = false;
        const int entry = notif_press_entry, button = notif_press_button;
        const bool clear_pressed = std::exchange(notif_press_clear, false);
        notif_press_entry = notif_press_button = -1;
        if (notif_swipe_idx >= 0) {
            // A card dragged far enough sideways leaves, else it springs back (step_notif).
            if (action == AMOTION_EVENT_ACTION_UP && std::abs(notif_swipe_dx) >= kSwipeDistance
                && static_cast<std::size_t>(notif_swipe_idx) < transfers.size()) {
                emit_ui_sound(sound_decide);
                start_notif_removal(transfers[static_cast<std::size_t>(notif_swipe_idx)].key,
                    notif_swipe_dx < 0.f ? -1.f : 1.f, notif_swipe_dx, 0.f);
                notif_swipe_idx = -1;
                notif_swipe_dx = 0.f;
            }
            return;
        }
        if (action == AMOTION_EVENT_ACTION_CANCEL || notif_touch_moved) return;
        if (clear_pressed && clear_visible && clear_button(g.list_x, g.list_y, g.content_h).contains(px, py)) {
            clear_all_notifications();
            return;
        }
        const bool in_body = lx >= -kListPadding && lx < kListWidth + kListPadding
            && ly >= -kListPadding && ly < body_h + kListPadding;
        if (!notif_confirm_key.empty()) {
            if (button >= 0 && confirm_button_at(lx, ly) == button) {
                if (button == 0) {
                    emit_ui_sound(sound_decide);
                    finish_transfer(notif_confirm_key, "cancel");
                } else {
                    emit_ui_sound(sound_cancel);
                }
                notif_confirm_key.clear();
            } else if (!in_body) {
                close_notifications();
            }
            return;
        }
        if (entry >= 0 && entry == entry_at(lx, ly, notif_scroll, transfers.size())) {
            activate_transfer(static_cast<std::size_t>(entry));
            return;
        }
        if (!in_body) close_notifications();
    }

    // Returns whether Back was consumed by an open shell surface.
    bool close_livearea() {
        if (launching()) return true;
        if (qm.open) {
            close_quick_menu();
            return true;
        }
        if (home_dialog.open) {
            // Back is the negative button (Cancel of a confirmation, the only button otherwise).
            activate_home_dialog_button(0);
            return true;
        }
        if (app_screen.active()) {
            app_screen.key(0, 0, 0, AKEYCODE_BACK, AKEYCODE_BACK);
            return true;
        }
        if (callout_open) {
            callout_open = false;
            emit_ui_sound(sound_cancel);
            return true;
        }
        if (notif_open) {
            if (!notif_confirm_key.empty()) {
                notif_confirm_key.clear();
                emit_ui_sound(sound_cancel);
            } else {
                close_notifications();
            }
            return true;
        }
        if (!livearea_deck.is_home_active()) {
            if (livearea_deck.trigger_peel_close()) {
                emit_ui_sound(sound_page_turn);
            }
        } else if (edit_visual.folder_open) {
            edit_visual.close_folder();
            emit_ui_sound(sound_cancel);
        } else if (edit_visual.edit_mode) {
            edit_visual.set_edit_mode(false);
            callout_open = false;
            desktop.prune_trailing_empty_pages();
            home_scroll.set_page_count(desktop.page_count());
            persist_home_layout();
            emit_ui_sound(sound_cancel);
        } else {
            return false;
        }
        return true;
    }

    bool livearea_target_at(float x, float y, std::string& target) {
        const int active_tab = livearea_deck.active_tab_index();
        if (active_tab < 0 || active_tab >= livearea_deck.tab_count()) return false;
        const auto* snap = ensure_livearea_snapshot(
            livearea_deck.tabs()[static_cast<std::size_t>(active_tab)].title_id);
        if (!snap) return false;
        const float ox = livearea_deck.tab_offset_x(active_tab) * pager_scale();
        const float lx = x - ox;
        y -= livearea_shift_y();
        for (const auto& hit : snap->targets) {
            const auto& r = hit.rect;
            if (lx >= r[0] && y >= r[1] && lx < r[0] + r[2] && y < r[1] + r[3]) {
                target = hit.id;
                return true;
            }
        }
        return false;
    }

    void open_entry_at(int page, int slot, float screen_x, float screen_y) {
        const auto* entry = desktop.entry_at(page, slot);
        if (!entry) return;
        home_touch_page = -1;
        home_touch_slot = -1;
        home_touch_down = false;
        home_drag_moved = false;
        if (entry->kind == emucorev::paf::HomeEntryKind::folder) {
            folder_focus_idx = 0;
            folder_touch_idx = -1;
            edit_visual.open_folder(page, slot, screen_x, screen_y);
            emit_ui_sound(sound_decide);
            return;
        }
        if (entry->catalog_index < 0
            || static_cast<std::size_t>(entry->catalog_index) >= home_catalog_items.size()) return;
        // PROVISIONAL: a title still being downloaded/installed opens the notification list (its
        // progress) instead of a LiveArea; the firmware's downloading LiveArea is not reconstructed.
        if (transfer_bubble_fraction.contains(entry->id)) {
            open_notifications();
            return;
        }
        emit_ui_sound(sound_decide);
        open_livearea_tab(entry->id, entry->catalog_index, screen_x, screen_y);
    }

    void tick_home(float elapsed) {
        constexpr float kTwoPi = 6.28318530717958647692f;
        home_motion_phase = emucorev::paf::advance_bubble_phase(home_motion_phase, elapsed, 1.f);
        home_focus_pulse += elapsed * 4.71238898f;
        if (focus_slide_t < 0.20f) focus_slide_t += elapsed;
        if (home_focus_pulse > kTwoPi) home_focus_pulse -= kTwoPi;
        status_orb_phase += elapsed * 2.2f;
        if (status_orb_phase > kTwoPi) status_orb_phase -= kTwoPi;
        if (home_enter_elapsed < 1.f) home_enter_elapsed += elapsed;
        if (edit_edge_scroll_cooldown > 0.f) edit_edge_scroll_cooldown = std::max(0.f, edit_edge_scroll_cooldown - elapsed);
        // A dragged bubble held within 50 px of the top / bottom edge for 0.7 s turns the page (shell.elf
        // FUN_810d0ab0: edge zones y < -h/2 + 50 and y > h/2 - 50, dwell > 0.7 with the frame time added each
        // frame, restarted when the zone changes and after each page turn). The sound is PROVISIONAL.
        if (edit_drag_active) {
            const int dir = edit_drag_y > 544.f - 50.f ? 1 : edit_drag_y < 50.f ? -1 : 0;
            if (dir != edit_edge_dir) {
                edit_edge_dir = dir;
                edit_edge_dwell = 0.f;
            } else if (dir != 0) {
                edit_edge_dwell += elapsed;
                if (edit_edge_dwell > 0.7f) {
                    edit_edge_dwell = 0.f;
                    const int target = home_page + dir;
                    if (target >= 0 && target < desktop.page_count()) {
                        home_scroll.snap_to_page(target);
                        home_page = target;
                        emit_ui_sound(sound_page_scroll);
                    }
                }
            }
        } else {
            edit_edge_dir = 0;
            edit_edge_dwell = 0.f;
        }

        step_pad_repeat(elapsed);
        step_notif(elapsed);
        livearea_deck.step(elapsed);
        edit_visual.step(elapsed);
        step_home_dialog(elapsed);
        step_quick_menu(elapsed);
        apply_pending_app_pages();
        app_screen.step(elapsed);
        step_launch(elapsed);
        // Provisional 200 ms linear fade: the emulated reference confirms the
        // end states (dimmed Home, opaque balloon) but not the exact curve.
        notif_blend = std::clamp(notif_blend + (notif_open ? elapsed : -elapsed) / 0.2f, 0.f, 1.f);
        sync_transfers();
        // A multiple of shell_transfers::kSignalPeriod: the signal sweep wraps seamlessly.
        transfer_clock = std::fmod(transfer_clock + elapsed, 60.f);
        publish_session_if_changed();

        if (home_touch_down && !home_drag_moved && !edit_visual.edit_mode
            && !edit_visual.folder_open && livearea_deck.is_home_active()) {
            home_hold_elapsed += elapsed;
            if (home_hold_elapsed >= 0.55f) {
                edit_visual.set_edit_mode(true);
                home_touch_down = false;
                home_touch_page = -1;
                home_touch_slot = -1;
                emit_ui_sound(sound_decide);
            }
        }

        if (callout_member >= 0 && !edit_visual.is_folder_visible()) {
            callout_open = false;
            callout_member = -1;
        }
        if (folder_hold_active && edit_visual.folder_open && !edit_visual.edit_mode && !folder_drag_active) {
            folder_hold_elapsed += elapsed;
            if (folder_hold_elapsed >= 0.55f) {
                folder_hold_active = false;
                folder_hold_fired = true;
                edit_visual.set_edit_mode(true);
                emit_ui_sound(sound_decide);
            }
        } else if (!folder_hold_active) {
            folder_hold_elapsed = 0.f;
        }

        home_scroll.step(elapsed);
        home_page = home_scroll.current_page();
        const float sy = home_scroll.scroll_y();
        for (auto& [id, vis] : bubble_slots) {
            const auto* cur_touch = (home_touch_page >= 0 && home_touch_slot >= 0)
                ? desktop.entry_at(home_touch_page, home_touch_slot) : nullptr;
            const bool pressed = cur_touch && cur_touch->id == id;
            emucorev::paf::step_bubble_float(vis.float_state, elapsed, sy, pressed);
        }
    }

    std::pair<int, int> hit_test_home_slot(float px, float py, float max_dist) const {
        const float scroll_y = home_scroll.scroll_y();
        const int pages = desktop.page_count();
        const int p_min = std::clamp(
            static_cast<int>(std::floor(scroll_y / emucorev::paf::kHomePageHeight)), 0, pages - 1);
        const int p_max = std::clamp(
            static_cast<int>(std::ceil(scroll_y / emucorev::paf::kHomePageHeight)), 0, pages - 1);
        float best = max_dist * max_dist;
        int bp = -1, bs = -1;
        for (int p = p_min; p <= p_max; ++p) {
            for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                const auto sp = emucorev::paf::home_slot_screen_position(p, s, scroll_y);
                const float dx = px - sp.x, dy = py - sp.y;
                const float d2 = dx * dx + dy * dy;
                if (d2 <= best) {
                    best = d2;
                    bp = p;
                    bs = s;
                }
            }
        }
        return {bp, bs};
    }

    int32_t handle_app_input(AInputEvent* event) {
        if (app_popup.open) return handle_app_popup_input(event);
        if (input_type(event) == AINPUT_EVENT_TYPE_KEY) {
            if (key_action(event) != AKEY_EVENT_ACTION_DOWN) return 1;
            int key = key_code(event);
            if (app_screen.extra_key(key == AKEYCODE_DPAD_LEFT, key == AKEYCODE_DPAD_RIGHT, key == AKEYCODE_BUTTON_Y))
                return 1;
            if (key == AKEYCODE_ENTER || key == AKEYCODE_DPAD_CENTER) key = AKEYCODE_BUTTON_A;
            if (key == AKEYCODE_ESCAPE || key == AKEYCODE_BACK) key = AKEYCODE_BUTTON_B;
            app_screen.key(AKEYCODE_DPAD_UP, AKEYCODE_DPAD_DOWN, AKEYCODE_BUTTON_A, AKEYCODE_BUTTON_B, key);
            return 1;
        }
        if (input_type(event) != AINPUT_EVENT_TYPE_MOTION || surface_w <= 0) return 0;
        const int action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        const auto [px, py] = to_content(AMotionEvent_getX(event, 0), AMotionEvent_getY(event, 0));
        const std::int64_t t = AMotionEvent_getEventTime(event);
        if (action == AMOTION_EVENT_ACTION_DOWN) { app_last_event_ns = t; app_screen.touch_down(px, py); }
        else if (action == AMOTION_EVENT_ACTION_MOVE) {
            const float dt = std::clamp(float(t - app_last_event_ns) * 1e-9f, 0.001f, 0.1f);
            app_last_event_ns = t;
            app_screen.touch_move(px, py, dt);
        } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL)
            app_screen.touch_up(px, py, action == AMOTION_EVENT_ACTION_CANCEL);
        return 1;
    }
    std::int64_t app_last_event_ns = 0;

    int32_t handle_shell_input(AInputEvent* event) {
        if (!ensure_home_initialized()) return 0;
        if (launching()) return 1;  // a title is starting: the shell takes no more input
        // A shell dialog or the quick menu over an application page is modal: no touch or key reaches the page
        // below while it is open (the dialog's own handling follows).
        if (app_screen.active() && !home_dialog.open && !qm.open && !qm.closing) return handle_app_input(event);

        if (input_type(event) == AINPUT_EVENT_TYPE_KEY) {
            const int key = key_code(event);
            // PS button (gamepad Home/Guide/Mode key): short press Home, hold for the quick menu.
            if (key == AKEYCODE_BUTTON_MODE) {
                if (key_action(event) == AKEY_EVENT_ACTION_DOWN) {
                    if (key_repeat(event) == 0) ps_down();
                } else if (key_action(event) == AKEY_EVENT_ACTION_UP && ps_up()) {
                    if (qm.open) close_quick_menu();
                    else if (!livearea_deck.is_home_active() && livearea_deck.slide_to_home()) emit_ui_sound(sound_page_scroll);
                }
                return 1;
            }
            if (key_action(event) != AKEY_EVENT_ACTION_DOWN || key_repeat(event) != 0)
                return 0;
            if (qm.open) {
                if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) close_quick_menu();
                return 1;
            }
            if (home_dialog.open) {
                if (home_info_page()) {
                    // Circle / back leaves the page (the back button's direct key), up / down scroll.
                    if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) close_home_info_page();
                    else if (key == AKEYCODE_DPAD_UP || key == AKEYCODE_DPAD_DOWN)
                        home_dialog.scroll = std::clamp(home_dialog.scroll + (key == AKEYCODE_DPAD_UP ? -40.f : 40.f),
                            0.f, home_dialog_max_scroll());
                    return 1;
                }
                if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) {
                    activate_home_dialog_button(0);
                } else if (key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER) {
                    if (home_dialog.key_focus) activate_home_dialog_button(home_dialog.focus);
                    else home_dialog.key_focus = true;
                } else if ((key == AKEYCODE_DPAD_LEFT || key == AKEYCODE_DPAD_RIGHT) && home_dialog.buttons > 1) {
                    home_dialog.key_focus = true;
                    const int next = std::clamp(home_dialog.focus + (key == AKEYCODE_DPAD_LEFT ? -1 : 1),
                        0, home_dialog.buttons - 1);
                    if (next != home_dialog.focus) emit_ui_sound(sound_focus);
                    home_dialog.focus = next;
                } else if (key == AKEYCODE_DPAD_UP || key == AKEYCODE_DPAD_DOWN) {
                    home_dialog.scroll = std::clamp(home_dialog.scroll + (key == AKEYCODE_DPAD_UP ? -40.f : 40.f),
                        0.f, home_dialog_max_scroll());
                }
                return 1;
            }
            if (notif_open) {
                if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE
                    || key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER) {
                    // A key never confirms a cancel: it leaves the question (then the balloon).
                    if (!notif_confirm_key.empty()) {
                        notif_confirm_key.clear();
                        emit_ui_sound(sound_cancel);
                    } else {
                        close_notifications();
                    }
                }
                return 1;
            }
            if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) {
                if (!livearea_deck.is_home_active() || edit_visual.folder_open || edit_visual.edit_mode) {
                    close_livearea();
                    return 1;
                }
                return 0;
            }
            if (edit_visual.folder_open) {
                const auto* f = desktop.entry_at(edit_visual.open_folder_page, edit_visual.open_folder_slot);
                const int n = f ? static_cast<int>(f->members.size()) : 0;
                if (n > 0) {
                    if (key == AKEYCODE_DPAD_RIGHT && folder_focus_idx + 1 < n) {
                        ++folder_focus_idx; emit_ui_sound(sound_focus); return 1;
                    }
                    if (key == AKEYCODE_DPAD_LEFT && folder_focus_idx > 0) {
                        --folder_focus_idx; emit_ui_sound(sound_focus); return 1;
                    }
                    if ((key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER)
                        && folder_focus_idx >= 0 && folder_focus_idx < n) {
                        const int cat_idx = f->members[static_cast<std::size_t>(folder_focus_idx)];
                        const auto sp = emucorev::paf::home_slot_screen_position(
                            0, folder_focus_idx, 0.f, emucorev::paf::HomeGridLayout::folder);
                        edit_visual.close_folder();
                        emit_ui_sound(sound_decide);
                        open_livearea_tab(
                            home_catalog_items[static_cast<std::size_t>(cat_idx)].id, cat_idx, sp.x, sp.y + 18.f);
                        return 1;
                    }
                }
                return 1;
            }
            if (!livearea_deck.is_home_active()) {
                if (key == AKEYCODE_BUTTON_L1 || key == AKEYCODE_DPAD_LEFT) {
                    if (livearea_deck.slide_left()) { emit_ui_sound(sound_page_scroll); return 1; }
                } else if (key == AKEYCODE_BUTTON_R1 || key == AKEYCODE_DPAD_RIGHT) {
                    if (livearea_deck.slide_right()) { emit_ui_sound(sound_page_scroll); return 1; }
                } else if (key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER) {
                    const int idx = livearea_deck.active_tab_index();
                    if (idx >= 0 && idx < livearea_deck.tab_count()) {
                        const auto* snap = ensure_livearea_snapshot(
                            livearea_deck.tabs()[static_cast<std::size_t>(idx)].title_id);
                        if (snap && !snap->targets.empty()) {
                            emit_ui_sound(sound_decide);
                            emit_livearea_target_request(
                                livearea_deck.tabs()[static_cast<std::size_t>(idx)].title_id,
                                snap->targets.front().id);
                        }
                    }
                    return 1;
                }
                return 0;
            }
            // Home DPAD navigation
            emucorev::paf::HomeDpadDirection dir{};
            bool is_dir = true;
            if (key == AKEYCODE_DPAD_LEFT) dir = emucorev::paf::HomeDpadDirection::left;
            else if (key == AKEYCODE_DPAD_RIGHT) dir = emucorev::paf::HomeDpadDirection::right;
            else if (key == AKEYCODE_DPAD_UP) dir = emucorev::paf::HomeDpadDirection::up;
            else if (key == AKEYCODE_DPAD_DOWN) dir = emucorev::paf::HomeDpadDirection::down;
            else is_dir = false;
            if (is_dir) {
                const auto [np, ns] = desktop.dpad_neighbor(home_focus_page, home_focus_slot, dir);
                if (np != home_focus_page || ns != home_focus_slot) {
                    const int prev_page = home_page;
                    home_focus_page = np;
                    home_focus_slot = ns;
                    if (np != prev_page) {
                        home_scroll.snap_to_page(np);
                        home_page = np;
                        emit_ui_sound(sound_page_scroll);
                    } else {
                        emit_ui_sound(sound_focus);
                    }
                }
                return 1;
            }
            if (key == AKEYCODE_BUTTON_R1 && livearea_deck.tab_count() > 0) {
                if (livearea_deck.slide_right()) { emit_ui_sound(sound_page_scroll); return 1; }
            }
            if (key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER) {
                const auto sp = emucorev::paf::home_slot_screen_position(
                    home_focus_page, home_focus_slot, home_scroll.scroll_y());
                open_entry_at(home_focus_page, home_focus_slot, sp.x, sp.y);
                return 1;
            }
            return 0;
        }

        if (input_type(event) != AINPUT_EVENT_TYPE_MOTION) return 0;
        const int action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        if (surface_w <= 0 || surface_h <= 0) return 0;
        const auto [px, py] = to_content(AMotionEvent_getX(event, 0), AMotionEvent_getY(event, 0));
        const std::int64_t event_ns = AMotionEvent_getEventTime(event);

        // Quick menu: modal while shown.
        if (qm.open) return handle_quick_menu_touch(action, px, py);
        if (qm.closing) return 1;
        // Holding the information bar opens the quick menu (the touch PS button, see ps_down).
        if (action == AMOTION_EVENT_ACTION_DOWN && py - canvas_top() < 36.f && !edit_visual.edit_mode) ps_down();
        else if (action == AMOTION_EVENT_ACTION_MOVE && ps_hold_active
            && std::hypot(px - home_touch_start.x, py - home_touch_start.y) > 28.f) ps_hold_active = false;
        else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            ps_up();
            if (ps_hold_fired) { ps_hold_fired = false; topbar_drag = false; return 1; }
        }
        // Home dialog: modal while shown.
        if (home_dialog.open) return handle_home_dialog_touch(action, px, py);
        // A pressed option item: chosen when the touch ends on it.
        if (callout_open && callout_press >= 0 && action != AMOTION_EVENT_ACTION_DOWN) {
            if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
                const auto options = callout_options();
                const int pressed = std::exchange(callout_press, -1);
                if (action == AMOTION_EVENT_ACTION_UP && callout_option_at(px, py, options) == pressed
                    && pressed < static_cast<int>(options.size()))
                    handle_home_option(options[static_cast<std::size_t>(pressed)]);
            }
            return 1;
        }

        // Folder overlay modal input
        if (edit_visual.folder_open) {
            const auto* folder = desktop.entry_at(
                edit_visual.open_folder_page, edit_visual.open_folder_slot);
            if (action == AMOTION_EVENT_ACTION_MOVE) {
                if (folder_hold_active && std::hypot(px - home_touch_start.x, py - home_touch_start.y) > 14.f)
                    folder_hold_active = false;
                if (edit_visual.edit_mode && folder_touch_idx >= 0
                    && (folder_drag_active || std::hypot(px - home_touch_start.x, py - home_touch_start.y) > 14.f)) {
                    if (!folder_drag_active) emit_ui_sound(sound_focus);
                    folder_drag_active = true;
                    folder_drag_x = px;
                    folder_drag_y = py;
                }
                return 1;
            }
            if (action == AMOTION_EVENT_ACTION_DOWN) {
                home_touch_start = {px, py};
                folder_touch_idx = -1;
                folder_drag_active = false;
                folder_hold_active = false;
                folder_hold_fired = false;
                folder_hold_elapsed = 0.f;
                if (callout_open && callout_member >= 0) {
                    const auto options = callout_options();
                    const int hit = callout_option_at(px, py, options);
                    if (hit >= 0) {
                        callout_press = hit;
                        return 1;
                    }
                    callout_open = false;
                    callout_member = -1;
                    return 1;
                }
                if (edit_visual.edit_mode && folder && edit_visual.folder_blend > 0.9f) {
                    // The '...' badge of a member opens its option list.
                    const int count = std::min(static_cast<int>(folder->members.size()), emucorev::paf::kHomeSlotsPerPage);
                    for (int m = 0; m < count; ++m) {
                        const auto sp = emucorev::paf::home_slot_screen_position(
                            0, m, 0.f, emucorev::paf::HomeGridLayout::folder);
                        if (std::hypot(px - (sp.x + 46.f), py - (sp.y + 18.f - 36.f)) <= 24.f) {
                            callout_open = true;
                            callout_member = m;
                            callout_x = sp.x;
                            callout_y = sp.y + 18.f;
                            emit_ui_sound(sound_focus);
                            return 1;
                        }
                    }
                }
                if (folder) {
                    const int n = std::min(static_cast<int>(folder->members.size()),
                        emucorev::paf::kHomeSlotsPerPage);
                    for (int m = 0; m < n; ++m) {
                        const auto sp = emucorev::paf::home_slot_screen_position(
                            0, m, 0.f, emucorev::paf::HomeGridLayout::folder);
                        if (std::hypot(px - sp.x, py - (sp.y + 18.f)) <= 66.f) {
                            folder_touch_idx = m;
                            break;
                        }
                    }
                }
                // A hold on a member or on the name enters edit mode (shell.elf: the Home page widget events
                // 0x2000d/e/f feed the same drag/hold handler; the 0.55 s hold is the Home value).
                const bool on_name = std::abs(px - 480.f) < 250.f && py > 60.f && py < 135.f;
                folder_hold_active = !edit_visual.edit_mode && (folder_touch_idx >= 0 || on_name);
                return 1;
            }
            if (action == AMOTION_EVENT_ACTION_CANCEL) {
                folder_drag_active = false;
                folder_touch_idx = -1;
                folder_hold_active = false;
                folder_hold_fired = false;
                return 1;
            }
            if (action == AMOTION_EVENT_ACTION_UP) {
                folder_hold_active = false;
                if (std::exchange(folder_hold_fired, false)) {
                    // The hold already entered edit mode: this release is not a tap.
                    folder_touch_idx = -1;
                    return 1;
                }
                const bool outside = px < 62.f || px > 898.f || py < 56.f || py > 512.f;
                const bool was_dragging = std::exchange(folder_drag_active, false);
                if (was_dragging && !outside) {
                    // Released inside the panel: the application goes back to its place.
                    folder_touch_idx = -1;
                    emit_ui_sound(sound_cancel);
                    return 1;
                }
                if (edit_visual.edit_mode && outside && folder && folder_touch_idx >= 0
                    && folder_touch_idx < static_cast<int>(folder->members.size())) {
                    // Dragged off the folder in edit mode: the application goes back onto a Home
                    // page; a folder left empty is removed (HomeDesktopState::remove_from_folder).
                    const int member = std::exchange(folder_touch_idx, -1);
                    const int cat_idx = folder->members[static_cast<std::size_t>(member)];
                    const int folder_page = edit_visual.open_folder_page, folder_slot = edit_visual.open_folder_slot;
                    // The slot under the finger when the finger is over an empty Home slot.
                    const auto [tp, ts] = hit_test_home_slot(px, py, 76.f);
                    if (desktop.remove_from_folder(folder_page, folder_slot, member, tp, ts)) {
                        name_extracted_app(cat_idx);
                        edit_visual.close_folder();
                        home_scroll.set_page_count(desktop.page_count());
                        sync_visual_slots_with_desktop();
                        persist_home_layout();
                        emit_ui_sound(sound_decide);
                    }
                    return 1;
                }
                if (folder && folder_touch_idx >= 0
                    && folder_touch_idx < static_cast<int>(folder->members.size())
                    && std::hypot(px - home_touch_start.x, py - home_touch_start.y) < 30.f) {
                    const int cat_idx = folder->members[static_cast<std::size_t>(folder_touch_idx)];
                    const auto sp = emucorev::paf::home_slot_screen_position(
                        0, folder_touch_idx, 0.f, emucorev::paf::HomeGridLayout::folder);
                    edit_visual.close_folder();
                    folder_touch_idx = -1;
                    emit_ui_sound(sound_decide);
                    open_livearea_tab(
                        home_catalog_items[static_cast<std::size_t>(cat_idx)].id, cat_idx,
                        sp.x, sp.y + 18.f);
                    return 1;
                }
                if (edit_visual.edit_mode && folder && folder_touch_idx < 0 && edit_visual.folder_blend > 0.9f
                    && std::hypot(px - home_touch_start.x, py - home_touch_start.y) < 20.f) {
                    // The name field (template eed0f97e text_box db885465): a tap on it gives it the keyboard
                    // (the host's hidden EditText, 51 characters), a tap elsewhere ends the edit
                    // (FUN_810c5eaa). PROVISIONAL: the field's touch area.
                    const bool on_field = std::abs(px - 480.f) < 250.f && py > 60.f && py < 135.f;
                    if (on_field && !folder_editing) {
                        folder_editing = true;
                        folder_caret_t = 0.f;
                        emit_ui_sound(sound_decide);
                        emit_activity_strings(&home_action_callback, "folder_edit_begin:" + folder->title, &folder->id);
                        return 1;
                    }
                    if (folder_editing) {
                        if (!on_field) {
                            folder_editing = false;
                            emit_activity_strings(&home_action_callback, "folder_edit_end", &kNoSecondArg);
                        }
                        return 1;
                    }
                }
                folder_touch_idx = -1;
                if (px < 62.f || px > 898.f || py < 56.f || py > 512.f) {
                    edit_visual.close_folder();
                    emit_ui_sound(sound_cancel);
                }
            }
            return 1;
        }

        // Notification balloon: modal while open. Without entries any touch dismisses it; the
        // transfer list takes taps and drags and closes on a tap outside it.
        if (notif_open) {
            if (!transfers.empty()) handle_transfer_touch(action, px, py);
            else if (action == AMOTION_EVENT_ACTION_DOWN) close_notifications();
            return 1;
        }
        if (action == AMOTION_EVENT_ACTION_DOWN && notification_orb_hit(px, py)) {
            open_notifications();
            return 1;
        }

        if (action == AMOTION_EVENT_ACTION_DOWN) {
            home_touch_start = {px, py};
            home_drag_last_x = px;
            home_drag_last_y = py;
            home_drag_last_event_ns = event_ns;
            home_drag_moved = false;
            home_horiz_drag = false;
            topbar_drag = false;
            peeker_peel_drag = false;
            home_touch_down = false;
            home_hold_elapsed = 0.f;
            home_touch_page = -1;
            home_touch_slot = -1;

            // Top bar Home/App chip strip tap (only when Edit Mode inactive).
            if (py - canvas_top() < 36.f && !edit_visual.edit_mode && livearea_deck.tab_count() > 0) {
                topbar_drag = true;
                return 1;
            }
            // Active LiveArea top-right peel corner hit-test.
            if (!livearea_deck.is_home_active() && livearea_deck.begin_peel_drag(px, py - livearea_shift_y())) {
                peeker_peel_drag = true;
                return 1;
            }
            // Edit mode pointer down: callout, '...', corners, or bubble pick-up.
            if (livearea_deck.is_home_active() && edit_visual.edit_mode) {
                if (callout_open) {
                    const auto options = callout_options();
                    // An item is pressed (its glow shows) and chosen when released on it.
                    const int hit = callout_option_at(px, py, options);
                    if (hit >= 0) {
                        callout_press = hit;
                        return 1;
                    }
                    callout_open = false;
                }
                // Bottom-left Done/Back button or bottom-right Wallpaper / '+' New Page.
                if (px < -cx0 + 90.f && py > 544.f + cy0 - 90.f) {
                    edit_visual.set_edit_mode(false);
                    desktop.prune_trailing_empty_pages();
                    home_scroll.set_page_count(desktop.page_count());
                    home_page = home_scroll.current_page();
                    persist_home_layout();
                    emit_ui_sound(sound_cancel);
                    return 1;
                }
                if (px >= edge_right() - 156.f && px <= edge_right() - 84.f && py > edge_bottom() - 68.f) {
                    // As on the Vita: the wallpaper tool chooses the background of this page.
                    emit_ui_sound(sound_decide);
                    emit_activity_strings(&exit_request_callback,
                        "wallpaper:" + std::to_string(home_scroll.current_page()), nullptr);
                    return 1;
                }
                if (px > edge_right() - 84.f && py > edge_bottom() - 68.f) {
                    const int new_p = desktop.add_page();
                    home_scroll.set_page_count(desktop.page_count());
                    home_scroll.snap_to_page(new_p);
                    home_page = new_p;
                    persist_home_layout();
                    emit_ui_sound(sound_page_scroll);
                    return 1;
                }
                // Hit-test '...' badge first, then occupied bubble to drag-reorder.
                const float sy = home_scroll.scroll_y();
                const int p_min = std::clamp(
                    static_cast<int>(std::floor(sy / emucorev::paf::kHomePageHeight)),
                    0, desktop.page_count() - 1);
                const int p_max = std::clamp(
                    static_cast<int>(std::ceil(sy / emucorev::paf::kHomePageHeight)),
                    0, desktop.page_count() - 1);
                for (int p = p_min; p <= p_max; ++p) {
                    for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                        const auto* entry = desktop.entry_at(p, s);
                        if (!entry || removing_bubbles.contains(entry->id)) continue;
                        const auto pos = entry_screen_position(p, s, entry->id);
                        if (entry->kind == emucorev::paf::HomeEntryKind::app
                            && std::hypot(px - (pos.x + 46.f), py - (pos.y - 36.f)) <= 24.f) {
                            callout_open = true;
                            callout_page = p;
                            callout_slot = s;
                            callout_x = pos.x;
                            callout_y = pos.y;
                            emit_ui_sound(sound_focus);
                            return 1;
                        }
                        if (std::hypot(px - pos.x, py - pos.y) <= emucorev::paf::kHomeBubbleSize * 0.5f) {
                            edit_drag_active = true;
                            edit_drag_src_page = p;
                            edit_drag_src_slot = s;
                            edit_drag_x = px;
                            edit_drag_y = py;
                            return 1;
                        }
                    }
                }
                return 1;
            }
            // Normal Home hit test
            if (livearea_deck.is_home_active()) {
                home_touch_down = true;
                const auto [hp, hs] = hit_test_home_slot(px, py, emucorev::paf::kHomeBubbleSize * 0.5f);
                if (hp >= 0 && desktop.entry_at(hp, hs)) {
                    home_touch_page = hp;
                    home_touch_slot = hs;
                }
            }
            return 1;
        }

        if (action == AMOTION_EVENT_ACTION_MOVE) {
            if (peeker_peel_drag) {
                livearea_deck.update_peel_drag(px, py - livearea_shift_y());
                return 1;
            }
            if (edit_drag_active) {
                edit_drag_x = px;
                edit_drag_y = py;
                return 1;
            }
            if (topbar_drag) return 1;

            const float dx_total = px - home_touch_start.x;
            const float dy_total = py - home_touch_start.y;
            const float dt = std::clamp(
                float(event_ns - home_drag_last_event_ns) * 1.0e-9f, 0.001f, 0.1f);
            if (!home_drag_moved && !home_horiz_drag && std::hypot(dx_total, dy_total) > 14.f) {
                home_touch_down = false;
                home_touch_page = -1;
                home_touch_slot = -1;
                if (livearea_deck.tab_count() > 0 && !edit_visual.edit_mode
                    && std::abs(dx_total) > std::abs(dy_total) * 1.15f) {
                    home_horiz_drag = true;
                    livearea_deck.begin_horizontal_drag(px / pager_scale());
                } else if (livearea_deck.is_home_active()) {
                    home_drag_moved = true;
                    home_scroll.begin_drag();
                }
            }
            if (home_horiz_drag) {
                livearea_deck.update_horizontal_drag(px / pager_scale(), dt);
            } else if (home_drag_moved) {
                home_scroll.drag_by(py - home_drag_last_y, dt);
            }
            home_drag_last_x = px;
            home_drag_last_y = py;
            home_drag_last_event_ns = event_ns;
            return 1;
        }

        if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            if (peeker_peel_drag) {
                peeker_peel_drag = false;
                const auto res = livearea_deck.end_peel_drag(action == AMOTION_EVENT_ACTION_CANCEL);
                if (res == emucorev::paf::LiveAreaPeelEndResult::started_close) {
                    emit_ui_sound(sound_page_turn);
                }
                return 1;
            }
            if (edit_drag_active) {
                edit_drag_active = false;
                if (action == AMOTION_EVENT_ACTION_UP) {
                    const auto [dp, ds] = hit_test_home_slot(px, py, 76.f);
                    const auto* tapped = desktop.entry_at(edit_drag_src_page, edit_drag_src_slot);
                    if (tapped && tapped->kind == emucorev::paf::HomeEntryKind::folder
                        && dp == edit_drag_src_page && ds == edit_drag_src_slot
                        && std::hypot(px - home_touch_start.x, py - home_touch_start.y) < 30.f) {
                        // A folder tapped in edit mode opens; its applications are taken out by
                        // dragging them off the folder (an emptied folder disappears).
                        const auto pos = entry_screen_position(dp, ds, tapped->id);
                        folder_focus_idx = 0;
                        folder_touch_idx = -1;
                        edit_visual.open_folder(dp, ds, pos.x, pos.y);
                        emit_ui_sound(sound_decide);
                    } else if (dp >= 0 && (dp != edit_drag_src_page || ds != edit_drag_src_slot)) {
                        const auto* src_e = desktop.entry_at(edit_drag_src_page, edit_drag_src_slot);
                        const bool allow_folder = src_e && src_e->kind == emucorev::paf::HomeEntryKind::app;
                        const auto* dst_before = desktop.entry_at(dp, ds);
                        const bool creates_folder = allow_folder && dst_before
                            && dst_before->kind == emucorev::paf::HomeEntryKind::app;
                        if (desktop.drop_onto_slot(edit_drag_src_page, edit_drag_src_slot,
                                dp, ds, allow_folder, current_default_folder_title())) {
                            if (creates_folder) {
                                const auto* created = desktop.entry_at(dp, ds);
                                if (created && created->kind == emucorev::paf::HomeEntryKind::folder)
                                    folder_pop[created->id] = 0.f;
                            }
                            sync_visual_slots_with_desktop();
                            home_scroll.set_page_count(desktop.page_count());
                            persist_home_layout();
                            emit_ui_sound(sound_decide);
                        }
                    }
                }
                edit_drag_src_page = -1;
                edit_drag_src_slot = -1;
                return 1;
            }
            if (topbar_drag) {
                topbar_drag = false;
                if (action == AMOTION_EVENT_ACTION_UP
                    && std::hypot(px - home_touch_start.x, py - home_touch_start.y) < 28.f) {
                    const int count = 1 + livearea_deck.tab_count();
                    const float pitch = 32.f;
                    const float start_x = 480.f - static_cast<float>(count) * pitch * 0.5f;
                    const int idx = static_cast<int>(std::floor((px - start_x) / pitch));
                    if (idx == 0) {
                        if (livearea_deck.slide_to_home()) emit_ui_sound(sound_page_scroll);
                    } else if (idx > 0 && idx - 1 < livearea_deck.tab_count()) {
                        if (livearea_deck.slide_to_tab(idx - 1)) emit_ui_sound(sound_page_scroll);
                    }
                }
                return 1;
            }
            if (home_horiz_drag) {
                home_horiz_drag = false;
                const int prev = livearea_deck.active_tab_index();
                const int next_page = livearea_deck.end_horizontal_drag();
                if (next_page - 1 != prev) emit_ui_sound(sound_page_scroll);
                return 1;
            }
            if (home_drag_moved) {
                const int old_page = home_page;
                const int next_page = home_scroll.end_drag();
                home_page = next_page;
                if (next_page != old_page) emit_ui_sound(sound_page_scroll);
                const auto first_occ = desktop.find_first_occupied(next_page);
                if (home_focus_page != next_page) {
                    home_focus_page = first_occ.first;
                    home_focus_slot = first_occ.second;
                }
            } else if (action == AMOTION_EVENT_ACTION_UP
                && std::hypot(px - home_touch_start.x, py - home_touch_start.y) < 30.f) {
                if (!edit_visual.edit_mode) {
                    if (livearea_deck.pager_position() > 0.25f && px < edge_left() + 64.f
                        && py >= 220.f + livearea_arrow_shift_y() && py <= 356.f + livearea_arrow_shift_y()) {
                        if (livearea_deck.slide_left()) emit_ui_sound(sound_page_scroll);
                        home_touch_down = false;
                        return 1;
                    }
                    if (livearea_deck.tab_count() > 0
                        && livearea_deck.pager_position() < static_cast<float>(livearea_deck.tab_count()) - 0.25f
                        && px > edge_right() - 64.f
                        && py >= 220.f + livearea_arrow_shift_y() && py <= 356.f + livearea_arrow_shift_y()) {
                        if (livearea_deck.slide_right()) emit_ui_sound(sound_page_scroll);
                        home_touch_down = false;
                        return 1;
                    }
                }
                if (!livearea_deck.is_home_active()) {
                    std::string target;
                    if (livearea_target_at(px, py, target)) {
                        emit_ui_sound(sound_decide);
                        emit_livearea_target_request(
                            livearea_deck.tabs()[static_cast<std::size_t>(livearea_deck.active_tab_index())].title_id,
                            target);
                    }
                } else if (home_touch_page >= 0 && home_touch_slot >= 0) {
                    home_focus_page = home_touch_page;
                    home_focus_slot = home_touch_slot;
                    open_entry_at(home_touch_page, home_touch_slot, px, py);
                }
            }
            home_touch_down = false;
            home_touch_page = -1;
            home_touch_slot = -1;
            home_drag_moved = false;
            return 1;
        }
        return 0;
    }

    void update_lock_fold(emucorev::paf::PagePoint point) {
        lock_point = point;
        const auto size = lock_render_size();
        const auto aspect = emucorev::paf::page_turn_normalized_aspect(size);
        const auto shape = emucorev::paf::page_turn_fold_shape(point, aspect);
        emucorev::paf::page_turn_mesh(shape, lock_mesh);
        if (lock) lock->upload_mesh(lock_mesh);

        const auto style = emucorev::paf::PageTurnShapeStyle{};
        const auto shape_mat = emucorev::paf::page_turn_shape_material(point, shape, style);
        const auto lights = emucorev::paf::page_turn_light_parameters({});
        const auto transforms = emucorev::paf::page_turn_transforms(
            size, lock_pose(), lock_projection(), emucorev::paf::page_turn_identity);
        const auto page_material = emucorev::paf::page_turn_material_pack(
            shape_mat.fresnel_multiplier, lock_material_style);
        // The original Graphics object is inset 32px on each side of the
        // 960x512 PageTurn root. The uploaded 960x544 image includes the
        // 32px status band, so map the surface to its recovered pixel rect.
        constexpr std::array<float, 4> page_uv_rect{
            896.f / 960.f, 448.f / 544.f, 32.f / 960.f, 64.f / 544.f};

        // 1. Bottom material (48 floats):
        std::copy(transforms.model_view_projection.begin(), transforms.model_view_projection.end(),
            lock_bottom_material.begin());
        lock_bottom_material[16] = lock_effect_style.shadow;
        lock_bottom_material[17] = lock_effect_style.shadow_level;
        lock_bottom_material[18] = 1.0f;
        lock_bottom_material[19] = 1.0f;
        std::copy(page_uv_rect.begin(), page_uv_rect.end(), lock_bottom_material.begin() + 20);
        lock_bottom_material[24] = 1.f;
        lock_bottom_material[25] = 1.f;
        lock_bottom_material[26] = 1.f;
        lock_bottom_material[27] = 1.f;
        lock_bottom_material[28] = 5.f;
        lock_bottom_material[29] = 0.2f;
        lock_bottom_material[30] = shape_mat.deepest[0];
        lock_bottom_material[31] = shape_mat.deepest[1];
        lock_bottom_material[32] = shape_mat.deepest[2];
        lock_bottom_material[33] = shape_mat.deepest[3];
        lock_bottom_material[34] = shape_mat.grep.x;
        lock_bottom_material[35] = shape_mat.grep.y;
        std::copy(shape_mat.params.begin(), shape_mat.params.end(), lock_bottom_material.begin() + 36);
        std::copy(shape_mat.fold_plane.begin(), shape_mat.fold_plane.end(), lock_bottom_material.begin() + 40);
        std::copy(shape_mat.aspect.begin(), shape_mat.aspect.end(), lock_bottom_material.begin() + 44);

        // 2. Top material (112 floats):
        std::copy(transforms.model_view_projection.begin(), transforms.model_view_projection.end(),
            lock_top_material.begin());
        std::copy(transforms.model.begin(), transforms.model.end(), lock_top_material.begin() + 16);
        std::copy(page_material.begin(), page_material.end(), lock_top_material.begin() + 32);
        std::copy(page_uv_rect.begin(), page_uv_rect.end(), lock_top_material.begin() + 48);
        lock_top_material[52] = 1.f;
        lock_top_material[53] = 1.f;
        lock_top_material[54] = 1.f;
        lock_top_material[55] = 1.f;
        std::copy(shape_mat.deepest.begin(), shape_mat.deepest.end(), lock_top_material.begin() + 56);
        lock_top_material[60] = shape_mat.grep.x;
        lock_top_material[61] = shape_mat.grep.y;
        lock_top_material[62] = shape_mat.normal_scale_z;
        lock_top_material[63] = 0.f;
        std::copy(shape_mat.params.begin(), shape_mat.params.end(), lock_top_material.begin() + 64);
        std::copy(shape_mat.fold_plane.begin(), shape_mat.fold_plane.end(), lock_top_material.begin() + 68);
        std::copy(shape_mat.aspect.begin(), shape_mat.aspect.end(), lock_top_material.begin() + 72);
        std::copy(lights.color.begin(), lights.color.end(), lock_top_material.begin() + 76);
        std::copy(lights.position.begin(), lights.position.end(), lock_top_material.begin() + 92);
        lock_top_material[108] = 0.f;
        lock_top_material[109] = 0.f;
        lock_top_material[110] = 0.f;
        lock_top_material[111] = 1.f;

        // 3. Empty back material (36 floats): p[4].zw hold shadow & shadow_level (page_turn_empty_back_vertex_shader).
        std::copy(transforms.model_view_projection.begin(), transforms.model_view_projection.end(),
            lock_empty_material.begin());
        lock_empty_material[16] = 0.f;
        lock_empty_material[17] = 0.f;
        lock_empty_material[18] = lock_effect_style.empty_shadow;
        lock_empty_material[19] = lock_effect_style.empty_shadow_level;
        constexpr std::array<float, 4> empty_uv_rect{1.f, 1.f, 0.f, 0.f};
        std::copy(empty_uv_rect.begin(), empty_uv_rect.end(), lock_empty_material.begin() + 20);
        lock_empty_material[24] = 1.f;
        lock_empty_material[25] = 1.f;
        lock_empty_material[26] = 1.f;
        lock_empty_material[27] = 1.f;
        std::copy(shape_mat.fold_plane.begin(), shape_mat.fold_plane.end(), lock_empty_material.begin() + 28);
        std::copy(shape_mat.aspect.begin(), shape_mat.aspect.end(), lock_empty_material.begin() + 32);
    }

    void tick_lock(float elapsed) {
        if (lock_anim_state == LockAnimState::unlocked) {
            tick_home(elapsed);
            return;
        }
        if (lock_anim_state == LockAnimState::idle)
            return;
        if (lock_anim_state == LockAnimState::peeling) tick_home(elapsed);
        anim_elapsed += elapsed;
        const float t = anim_duration > 0.f ? std::clamp(anim_elapsed / anim_duration, 0.f, 1.f) : 1.f;
        if (lock_anim_state == LockAnimState::peeling) {
            const float alpha_t = std::clamp(anim_elapsed / 0.300f, 0.f, 1.f);
            const float alpha_eased = 1.f - (1.f - alpha_t) * (1.f - alpha_t);
            lock_page_alpha = 1.f - alpha_eased;
            lock_exit_z = 200.f * alpha_eased;
        } else {
            lock_exit_z = 0.f;
        }
        // PAF curve 0x19 is sine-in for the exit peel. Curve 0x15 is
        // quadratic-out for a return to the resting fold point.
        const float factor = lock_anim_state == LockAnimState::peeling
            ? std::sin(t * 1.5707963267948966f)
            : 1.f - (1.f - t) * (1.f - t);
        const emucorev::paf::PagePoint next_point{
            anim_start_point.x + (anim_target_point.x - anim_start_point.x) * factor,
            anim_start_point.y + (anim_target_point.y - anim_start_point.y) * factor
        };
        update_lock_fold(next_point);
        if (t >= 1.f) {
            if (lock_anim_state == LockAnimState::peeling) {
                lock_anim_state = LockAnimState::unlocked;
                lock_exit_z = 0.f;
                home_visible = true;
            } else {
                lock_anim_state = LockAnimState::idle;
            }
        }
    }

    bool lock_needs_background() const noexcept {
        return home_visible || lock_anim_state == LockAnimState::peeling;
    }

    bool is_livearea_visible() const noexcept { return livearea_deck.is_livearea_visible(); }

    void ensure_wave() {
        // Called every frame (tick and draw): the theme name is only copied when the theme changed.
        std::uint64_t rev = 0;
        {
            const std::lock_guard lock_guard(status_mutex);
            rev = wave_theme_revision;
        }
        if (wave && rev == applied_wave_theme_revision) return;
        std::string theme_name;
        {
            const std::lock_guard lock_guard(status_mutex);
            theme_name = requested_wave_theme;
        }
        auto sync_index = [&](const emucorev::paf::WaveThemePreset& active) {
            const auto presets = emucorev::paf::wave_theme_presets();
            for (std::size_t i = 0; i < presets.size(); ++i) {
                if (presets[i].name == active.name) {
                    wave_theme_index = i;
                    break;
                }
            }
        };
        if (!wave) {
            wave = std::make_unique<emucorev::paf::WaveRenderer>(theme_name);
            sync_index(wave->theme());
            applied_wave_theme_revision = rev;
        } else if (rev != applied_wave_theme_revision) {
            wave->set_theme(theme_name);
            sync_index(wave->theme());
            applied_wave_theme_revision = rev;
        }
    }

    void tick_wave(float elapsed) {
        {
            // Photo/theme backgrounds on every page replace the wave: do not build or simulate what is never drawn.
            const std::lock_guard lock_guard(status_mutex);
            if (!home_wallpaper_ids.empty()
                && std::find(home_wallpaper_ids.begin(), home_wallpaper_ids.end(), 0u) == home_wallpaper_ids.end())
                return;
        }
        ensure_wave();
        wave->step(elapsed);
    }

    // Home background: theme/photo page images when set (cover-scaled,
    // cross-faded while scrolling between pages), otherwise the wave.
    void draw_wave() {
        std::vector<std::uint32_t> wallpapers;
        {
            const std::lock_guard lock_guard(status_mutex);
            wallpapers = home_wallpaper_ids;
        }
        if (!wallpapers.empty()) {
            glBindFramebuffer(GL_FRAMEBUFFER, target);
            glViewport(0, 0, target_w, target_h);
            glDepthMask(GL_TRUE);
            glClear(GL_DEPTH_BUFFER_BIT);
            glDepthMask(GL_FALSE);
            sprites_begin();
            const float page_f = std::max(0.f, home_scroll.scroll_y() / emucorev::paf::kHomePageHeight);
            const int p0 = int(std::floor(page_f));
            const float t = page_f - float(p0);
            auto image_for = [&](int page) {
                return wallpapers[std::size_t(std::clamp(page, 0, int(wallpapers.size()) - 1))];
            };
            auto draw_cover = [&](std::uint32_t id, float alpha) {
                float iw = 960.f, ih = 544.f;
                {
                    const std::lock_guard lock_guard(status_mutex);
                    if (const auto it = host_images.find(id); it != host_images.end()) {
                        iw = float(it->second.width);
                        ih = float(it->second.height);
                    }
                }
                const float scale = std::max(cw / iw, ch / ih);
                const float w = iw * scale, h = ih * scale;
                sprites->draw(id, 480.f - w * .5f, 272.f - h * .5f, w, h, {1.f, 1.f, 1.f, alpha});
            };
            const std::uint32_t a = image_for(p0);
            const std::uint32_t b = t > 0.001f ? image_for(p0 + 1) : a;
            if (a && b) {
                draw_cover(a, 1.f);
                if (b != a) draw_cover(b, t);
                return;
            }
            // A page without its own image shows the wave: drawn first, the image page fades over it.
            ensure_wave();
            wave->draw(target, std::uint32_t(target_w), std::uint32_t(target_h));
            glBindFramebuffer(GL_FRAMEBUFFER, target);
            glViewport(0, 0, target_w, target_h);
            glDepthMask(GL_TRUE);
            glClear(GL_DEPTH_BUFFER_BIT);
            glDepthMask(GL_FALSE);
            sprites_begin();
            if (a) draw_cover(a, 1.f - t);
            if (b) draw_cover(b, t);
            return;
        }
        ensure_wave();
        wave->draw(target, std::uint32_t(target_w), std::uint32_t(target_h));
        // Clear wave depth so 2D sprites, Home bubbles, and Lock PageTurn compose cleanly on top.
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glViewport(0, 0, target_w, target_h);
        glDepthMask(GL_TRUE);
        glClear(GL_DEPTH_BUFFER_BIT);
        glDepthMask(GL_FALSE);
    }

    int32_t handle_wave_input(AInputEvent* event) {
        const auto presets = emucorev::paf::wave_theme_presets();
        if (presets.empty()) return 0;
        auto advance_theme = [&](int delta) {
            ensure_wave();
            const std::size_t n = presets.size();
            wave_theme_index = (wave_theme_index + n + static_cast<std::size_t>(delta % static_cast<int>(n))) % n;
            wave->set_theme(presets[wave_theme_index]);
        };
        if (input_type(event) == AINPUT_EVENT_TYPE_KEY) {
            if (key_action(event) != AKEY_EVENT_ACTION_DOWN || key_repeat(event) != 0)
                return 0;
            const int key = key_code(event);
            if (key == AKEYCODE_DPAD_RIGHT || key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER) {
                advance_theme(1);
                return 1;
            }
            if (key == AKEYCODE_DPAD_LEFT) {
                advance_theme(-1);
                return 1;
            }
            return 0;
        }
        if (input_type(event) == AINPUT_EVENT_TYPE_MOTION) {
            const int action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
            if (action == AMOTION_EVENT_ACTION_UP) advance_theme(1);
            return 1;
        }
        return 0;
    }

    // Gamepad hat and left stick: a direction becomes a D-pad key press (repeating while held), the other axes
    // are not touches. Hat first, then the stick past 0.6 of its travel on the dominant axis.
    static constexpr int kPadKeys[4] = {AKEYCODE_DPAD_UP, AKEYCODE_DPAD_DOWN, AKEYCODE_DPAD_LEFT, AKEYCODE_DPAD_RIGHT};
    int pad_held = -1;
    float pad_hold_t = 0.f;
    bool pad_repeating = false;
    int32_t inject_pad_key(AInputEvent* event, int key) {
        injected_key = {true, key};
        const int32_t handled = handle_input(event);
        injected_key = {};
        return handled;
    }
    int32_t handle_pad_axes(AInputEvent* event) {
        const float hx = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_HAT_X, 0);
        const float hy = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_HAT_Y, 0);
        const float sx = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_X, 0);
        const float sy = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Y, 0);
        int dir = -1;
        if (hy < -0.5f) dir = 0;
        else if (hy > 0.5f) dir = 1;
        else if (hx < -0.5f) dir = 2;
        else if (hx > 0.5f) dir = 3;
        else if (std::abs(sx) > std::abs(sy)) {
            if (sx < -0.6f) dir = 2; else if (sx > 0.6f) dir = 3;
        } else {
            if (sy < -0.6f) dir = 0; else if (sy > 0.6f) dir = 1;
        }
        if (dir != pad_held) {
            pad_held = dir;
            pad_hold_t = 0.f;
            pad_repeating = false;
            if (dir >= 0) inject_pad_key(event, kPadKeys[dir]);
        }
        return 1;
    }
    // Auto-repeat of a held direction: 0.45 s, then every 0.12 s (PROVISIONAL, the firmware's repeat is not decoded).
    void step_pad_repeat(float elapsed) {
        if (pad_held < 0) return;
        pad_hold_t += elapsed;
        if (pad_hold_t < (pad_repeating ? 0.12f : 0.45f)) return;
        pad_hold_t = 0.f;
        pad_repeating = true;
        inject_pad_key(nullptr, kPadKeys[pad_held]);
    }

    int32_t handle_input(AInputEvent* event) {
        if (!injected_key.active && AInputEvent_getType(event) == AINPUT_EVENT_TYPE_MOTION
            && (AInputEvent_getSource(event) & AINPUT_SOURCE_CLASS_JOYSTICK) == AINPUT_SOURCE_CLASS_JOYSTICK
            && (AInputEvent_getSource(event) & AINPUT_SOURCE_CLASS_POINTER) == 0)
            return handle_pad_axes(event);
        if (preview_scene.load() == 4) return handle_wave_input(event);
        if (home_visible) return handle_shell_input(event);
        if (lock_anim_state == LockAnimState::peeling) return 1;
        if (input_type(event) != AINPUT_EVENT_TYPE_MOTION) return 0;
        const int action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        if (surface_w <= 0 || surface_h <= 0) return 0;
        const auto [px, py] = to_content(AMotionEvent_getX(event, 0), AMotionEvent_getY(event, 0));

        // Convert to the PageTurn widget's centered, Y-up local coordinates.
        const emucorev::paf::PagePoint widget_point{
            px - preview_width * .5f - lock_page_config.position.x,
            preview_height * .5f - py - lock_page_config.position.y};
        const auto rest_point = lock_fold_point(lock_layout.rest);

        if (action == AMOTION_EVENT_ACTION_DOWN) {
            if (lock_anim_state == LockAnimState::unlocked) {
                lock_anim_state = LockAnimState::idle;
                update_lock_fold(rest_point);
                return 1;
            }
            if (emucorev::paf::page_turn_hit_test(lock_page_config.size, lock_layout, widget_point)) {
                is_dragging = true;
                drag_initial = widget_point;
                drag_offset = { lock_layout.rest.x - widget_point.x, lock_layout.rest.y - widget_point.y };
                lock_anim_state = LockAnimState::idle;
                return 1;
            }
        } else if (action == AMOTION_EVENT_ACTION_MOVE) {
            if (is_dragging) {
                const auto target = emucorev::paf::page_turn_drag_target(widget_point, drag_initial, drag_offset);
                update_lock_fold(lock_fold_point(target));
                return 1;
            }
        } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            if (is_dragging) {
                is_dragging = false;
                const auto render_size = lock_render_size();
                const float dx = (rest_point.x - lock_point.x) * render_size.y;
                const float dy = (rest_point.y - lock_point.y) * render_size.y;
                const auto release = action == AMOTION_EVENT_ACTION_CANCEL
                    ? emucorev::paf::PageTurnRelease::within_threshold
                    : emucorev::paf::page_turn_release({dx, dy}, 280.f, false, false);
                if (release == emucorev::paf::PageTurnRelease::beyond_threshold) {
                    lock_anim_state = LockAnimState::peeling;
                    home_enter_elapsed = 0.f;
                    lock_page_alpha = 1.f;
                    lock_exit_z = 0.f;
                    anim_elapsed = 0.f;
                    anim_duration = 0.500f;
                    anim_start_point = lock_point;
                    anim_target_point = lock_fold_point({
                        -2.f * lock_page_config.size.y, -2.f * lock_page_config.size.x});
                    emit_ui_sound(sound_page_turn);
                } else {
                    const float d_corner_x = (rest_point.x - lock_point.x) * render_size.y;
                    const float d_corner_y = (rest_point.y - lock_point.y) * render_size.y;
                    const float dist = std::sqrt(d_corner_x * d_corner_x + d_corner_y * d_corner_y);
                    const float duration_ms = ((((dist / render_size.y - lock_page_config.fold_fraction)
                        * 1.5f + 0.5f) / 1.5f) * 400.0f);
                    lock_anim_state = LockAnimState::returning;
                    anim_elapsed = 0.f;
                    anim_duration = std::max(duration_ms, 0.f) * 0.001f;
                    anim_start_point = lock_point;
                    anim_target_point = rest_point;
                }
                return 1;
            }
        }
        return 0;
    }

    // Uploads host images the GPU does not have yet. A burst (a LiveArea with a 960x544 background plus
    // dozens of layers, an application page of many rows) used to be uploaded inside one frame while
    // holding status_mutex, a visible hitch on weak GPUs. After the first frames of a window the work is
    // capped per frame (at least one image always), the rest follows on the next frames.
    void upload_images() {
        ECV_RENDER_TIMER("upload_images");
        const std::lock_guard lock(status_mutex);
        if (uploaded_revision == image_revision) { upload_backlog = 0; return; }
        constexpr auto budget = std::chrono::microseconds(3000);
        const bool unlimited = frames_drawn < 3;
        const auto started = std::chrono::steady_clock::now();
        unsigned uploaded = 0, pending = 0;
        for (const auto& [id, image] : host_images) {
            // BubbleRenderer owns icon textures on demand for the active
            // 10-item page; never mirror the full catalog into sprites.
            if (id >= home_icon_image_min && id < home_icon_image_limit) continue;
            if (uploaded_images[id] == image.revision) continue;
            if (!unlimited && uploaded > 0 && std::chrono::steady_clock::now() - started > budget) { ++pending; continue; }
            sprites->upload(id, image.width, image.height, image.rgba);
            uploaded_images[id] = image.revision;
            ++uploaded;
        }
        upload_backlog = pending;
        if (!pending) uploaded_revision = image_revision;
    }

    void draw_status(std::uint32_t charging_texture) {
        const std::lock_guard lock(status_mutex);
        const int scene = preview_scene.load();
        const float bar_y = (scene == 3 || home_visible)
            ? (-32.f * edit_visual.edit_blend) : 0.f;
        if (bar_y <= -31.5f) return;

        // Canvas coordinates: the bar spans the whole display width.
        sprites->begin(cw, ch);
        if (theme_bar_color) {
            const auto c = theme_bar_color;
            sprites->draw(0, 0, bar_y, cw, 32, {float((c >> 16) & 0xff) / 255.f, float((c >> 8) & 0xff) / 255.f,
                float(c & 0xff) / 255.f, float(c >> 24) / 255.f});
        } else if (!sprites->draw(status_bar_bg_id, 0, bar_y, cw, 32)) {
            sprites->draw(0, 0, bar_y, cw, 32, {0, 0, 0, 0.5f});
        }
        const float right_edge = cw - safe_r;
        const bool show_home_chrome = (scene == 3)
            || (scene == 2 && (home_visible || lock_anim_state == LockAnimState::peeling));

        if (show_home_chrome) {
            const int open_tabs = livearea_deck.tab_count();
            const int total_items = 1 + open_tabs;
            constexpr float strip_pitch = 32.f;
            const float strip_start = cw * .5f - static_cast<float>(total_items) * strip_pitch * 0.5f;
            const float home_alpha = livearea_deck.is_home_active() ? 1.f : 0.45f;
            sprites->draw(status_home_icon_id, strip_start + 2.f, bar_y + 3.f, 28.f, 26.f,
                {1.f, 1.f, 1.f, home_alpha});
            for (int i = 0; i < open_tabs; ++i) {
                const auto& tab = livearea_deck.tabs()[static_cast<std::size_t>(i)];
                if (tab.catalog_index < 0) continue;
                const float chip_alpha = (livearea_deck.active_tab_index() == i) ? 1.f : 0.55f;
                const float cx = strip_start + static_cast<float>(1 + i) * strip_pitch + 3.f;
                const std::uint32_t chip_id = home_chip_image_base
                    + static_cast<std::uint32_t>(tab.catalog_index);
                if (!sprites->draw(chip_id, cx, bar_y + 3.f, 26.f, 26.f,
                        {1.f, 1.f, 1.f, chip_alpha})) {
                    const auto snap_it = livearea_catalog.find(tab.title_id);
                    if (snap_it != livearea_catalog.end() && snap_it->second.gate_id) {
                        sprites->draw(snap_it->second.gate_id, cx, bar_y + 4.f, 24.f, 24.f,
                            {1.f, 1.f, 1.f, chip_alpha});
                    }
                }
            }
            // The orb is a corner element: it stays flush with the physical
            // corner (a rounded panel corner trims it like the Vita bezel).
            // Lit orb (e062c41f) while a transfer entry has news the list has not shown yet.
            sprites->draw(notification_alerts.load() && shell_transfers::needs_attention(transfers, transfers_seen)
                    ? notif_orb_lit_id : status_notif_orb_idle_id,
                cw - 72.f * orb_scale, bar_y, 72.f * orb_scale, 70.f * orb_scale);
            const float glow_alpha = 0.03f + 0.08f * (0.5f + 0.5f * std::sin(status_orb_phase));
            sprites->set_additive_blend(true);
            sprites->draw(status_notif_orb_glow_id, cw - 72.f * orb_scale, bar_y, 72.f * orb_scale, 70.f * orb_scale,
                {1.f, 1.f, 1.f, glow_alpha});
            sprites->set_additive_blend(false);
        }

        // The five images fill ~15% (red), 25%, 50%, 75% and 100% of the body (measured on the textures);
        // the level picks the nearest one. The thresholds are PROVISIONAL (the shell's own are not recovered).
        constexpr std::array<std::uint32_t, 5> battery{
            0x78600544, 0x4a8ae255, 0x9e9cfcab, 0xf85f0b80, 0x56e72f16};
        const auto& status = device_status;
        const int level = std::clamp(status.battery_percent, 0, 100);
        const int battery_step = level < 13 ? 0 : level < 38 ? 1 : level < 63 ? 2 : level < 88 ? 3 : 4;
        auto battery_id = status.battery_percent < 0 ? 0xa5aafd9bu : battery[battery_step];
        const float bat_x = show_home_chrome ? cw - 62.f - 72.f * orb_scale : right_edge - 56.f;
        const std::array<float, 4> bat_tint = status.charging
            ? std::array<float, 4>{0.72f, 1.f, 0.72f, 1.f}
            : std::array<float, 4>{1.f, 1.f, 1.f, 1.f};
        sprites->draw(battery_id, bat_x, bar_y + 2.f, 48, 28, bat_tint);
        if (charging_texture && status.charging && status.battery_percent >= 0 && status.battery_percent < 100)
            sprites->draw(charging_texture, bat_x, bar_y + 2.f, 48, 28, bat_tint);
        float clock_right = show_home_chrome ? cw - 64.f - 72.f * orb_scale : right_edge - 58.f;
        // Show battery percentage (PROVISIONAL option): the level text sits between the clock and the icon.
        if (show_battery_percent.load() && status.battery_percent >= 0) {
            if (const auto text = host_images.find(2); text != host_images.end() && text->second.width > 1) {
                sprites->draw(2, clock_right - float(text->second.width), bar_y,
                    float(text->second.width), float(text->second.height));
                clock_right -= float(text->second.width) + 2.f;
            }
        }
        if (const auto clock = host_images.find(1); clock != host_images.end()) {
            sprites->draw(1, clock_right - float(clock->second.width), bar_y,
                float(clock->second.width), float(clock->second.height));
        }
        float left = 8 + safe_l;
        if (status.wifi_enabled == emucorev::paf::RadioState::on && status.wifi_connected) {
            constexpr std::array<std::uint32_t, 4> wifi{0x89dc8410, 0x2278fb2a, 0xee958f99, 0xa13376bc};
            const int level = status.wifi_rssi == INT32_MIN ? 0
                : std::clamp((std::clamp(status.wifi_rssi, -100, -55) + 100) * 3 / 45, 0, 3);
            sprites->draw(wifi[level], left, bar_y + 4.f, 23, 24);
            left += 31;
        }
        if (status.bluetooth_enabled == emucorev::paf::RadioState::on)
            sprites->draw(0xca76be07, left, bar_y + 4.f, 19, 24);
    }

    void upload_lock_texture_slot(std::uint32_t id, std::size_t slot, GLuint& texture) {
        const auto image = host_images.find(id);
        if (image == host_images.end()) return;
        const auto& source = image->second;
        if (texture && lock_texture_revisions[slot] == source.revision) return;
        if (!texture) glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        const bool same_size = lock_texture_widths[slot] == source.width
            && lock_texture_heights[slot] == source.height;
        if (same_size && lock_texture_revisions[slot] != 0) {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, source.width, source.height,
                GL_RGBA, GL_UNSIGNED_BYTE, source.rgba.data());
        } else {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, source.width, source.height, 0,
                GL_RGBA, GL_UNSIGNED_BYTE, source.rgba.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        lock_texture_widths[slot] = source.width;
        lock_texture_heights[slot] = source.height;
        lock_texture_revisions[slot] = source.revision;
    }

    void ensure_exp_texture() {
        const std::lock_guard lock_guard(status_mutex);
        upload_lock_texture_slot(102, 2, lock_exp);
    }

    void ensure_lock_textures() {
        ECV_RENDER_TIMER("ensure_lock_textures");
        const std::lock_guard lock_guard(status_mutex);
        upload_lock_texture_slot(100, 0, lock_page);
        upload_lock_texture_slot(101, 1, lock_corner);
        upload_lock_texture_slot(102, 2, lock_exp);
        upload_lock_texture_slot(lock_empty_bg_image_id, 3, lock_empty_bg);
        lock_ready = lock_page && lock_corner && lock_exp && lock_empty_bg;
    }

    // Extends the lock bezel image to the adaptive canvas edges by repeating
    // its outermost texel row/column (a uniform dark bezel), never scaling it.
    void draw_keylock_bleed(float alpha) {
        const std::array<float, 4> tint{1.f, 1.f, 1.f, alpha};
        const float eu = 0.5f / preview_width, ev = 0.5f / preview_height;
        if (cx0 > 0.f) {
            sprites->draw_patch(raw_keylock_image_id, -cx0, 0.f, cx0, preview_height, 0.f, 0.f, eu, 1.f, tint);
            // The right bezel edge carries the PS symbol watermark near the
            // bottom; continue that band with the plain left-edge column.
            constexpr float split = 440.f;
            sprites->draw_patch(raw_keylock_image_id, preview_width, 0.f, cx0, split,
                1.f - eu, 0.f, eu, split / preview_height, tint);
            sprites->draw_patch(raw_keylock_image_id, preview_width, split, cx0, preview_height - split,
                0.f, split / preview_height, eu, 1.f - split / preview_height, tint);
        }
        if (cy0 > 0.f) {
            sprites->draw_patch(raw_keylock_image_id, -cx0, -cy0, cw, cy0, 0.f, 0.f, 1.f, ev, tint);
            // The bottom bezel row carries the PS symbol watermark: continue it
            // with the plain dark bottom-left texel instead of streaking it.
            sprites->draw_patch(raw_keylock_image_id, -cx0, preview_height, cw, cy0, 0.f, 1.f - ev, eu, ev, tint);
        }
    }

    void draw_lock() {
        ensure_lock_textures();
        if (!lock || !lock_ready || !lock_mesh.vertex_count) return;
        if (lock_anim_state == LockAnimState::unlocked) return;

        sprites_begin();
        if (!lock_needs_background()) {
            // Draw full pristine bezel wallpaper behind PageTurn at rest so rounded corners show cleanly.
            sprites->draw(raw_keylock_image_id, 0.f, 0.f, preview_width, preview_height,
                {1.f, 1.f, 1.f, lock_page_alpha});
            draw_keylock_bleed(lock_page_alpha);
        } else {
            // Draw the 4 non-overlapping outer border strips around [32..928, 64..512] during peel.
            const float zoom = 1.f / std::max(0.25f, 1.f - lock_exit_z / 960.f);
            auto sx = [&](float x) { return preview_width * .5f + (x - preview_width * .5f) * zoom; };
            auto sy = [&](float y) { return preview_height * .5f + (y - preview_height * .5f) * zoom; };
            auto draw_border = [&](float x0, float y0, float x1, float y1) {
                const float dx0 = sx(x0), dy0 = sy(y0), dx1 = sx(x1), dy1 = sy(y1);
                sprites->draw_patch(raw_keylock_image_id, dx0, dy0, dx1 - dx0, dy1 - dy0,
                    x0 / preview_width, y0 / preview_height,
                    (x1 - x0) / preview_width, (y1 - y0) / preview_height,
                    {1.f, 1.f, 1.f, lock_page_alpha});
            };
            draw_border(0.f, 0.f, 960.f, 64.f);
            draw_border(0.f, 512.f, 960.f, 544.f);
            draw_border(0.f, 64.f, 32.f, 512.f);
            draw_border(928.f, 64.f, 960.f, 512.f);
            draw_keylock_bleed(lock_page_alpha);
        }

        // PAF's 0.08 corner inset is scaled by the inverse frame aspect before
        // the rounded-page shader receives {1-q, 1-q, 1/q}.
        constexpr float corner_size_x = std::bit_cast<float>(0x3f75c28fu);
        constexpr float corner_size_y = std::bit_cast<float>(0x3f6b851fu);
        constexpr float corner_inv_x = std::bit_cast<float>(0x41c80000u);
        constexpr float corner_inv_y = std::bit_cast<float>(0x41480000u);

        // Common fragment state with iterator_written_mask = 112 (0x70) to enable
        // TexCoord0 (16), TexCoord1/Corner (32), TexCoord2/Lighting (64)
        const std::array<float, 12> round_frag_state{
            0.f, 0.f, 1.f, 0.f,
            1.f, 0.f, 0.f,
            1.f / cw, 1.f / ch,
            0.f, 112.f, 0.f
        };

        // 1. Folded curled surface (Top round) - Event 127 in libpaf proto
        std::array<float, 40> top_round_fragment_material{};
        top_round_fragment_material[0] = corner_size_x;
        top_round_fragment_material[1] = corner_size_y;
        top_round_fragment_material[2] = corner_inv_x;
        top_round_fragment_material[3] = corner_inv_y;
        top_round_fragment_material[4] = lock_material_style.back_side_opacity;
        top_round_fragment_material[5] = 0.0f;
        std::copy_n(lock_top_material.begin() + 32, 4, top_round_fragment_material.begin() + 6);
        std::copy_n(lock_top_material.begin() + 76, 16, top_round_fragment_material.begin() + 22);

        emucorev::paf::PageSurfaceDraw folded_draw{};
        folded_draw.viewport = {1.f, 1.f, 1.f, 1.f,  1.f, cw, ch, .5f,  .5f, 0.f, 0.f, 0.f};
        folded_draw.fragment_state = round_frag_state;
        folded_draw.textures = {lock_page, lock_corner, 0, 0, lock_exp};
        folded_draw.blend = true;
        folded_draw.vertex_parameters = lock_top_material;
        folded_draw.fragment_parameters = top_round_fragment_material;
        folded_draw.meta_alpha = lock_page_alpha;

        // 2. Front surface (Bottom round) - Event 132 in libpaf proto
        std::array<float, 8> bottom_round_fragment_material{};
        bottom_round_fragment_material[0] = corner_size_x;
        bottom_round_fragment_material[1] = corner_size_y;
        bottom_round_fragment_material[2] = corner_inv_x;
        bottom_round_fragment_material[3] = corner_inv_y;

        emucorev::paf::PageSurfaceDraw front_draw{};
        front_draw.viewport = {1.f, 1.f, 1.f, 1.f,  1.f, cw, ch, .5f,  .5f, 0.f, 0.f, 0.f};
        front_draw.fragment_state = round_frag_state;
        front_draw.textures = {lock_page, lock_corner, 0, 0, lock_exp};
        front_draw.blend = true;
        front_draw.vertex_parameters = lock_bottom_material;
        front_draw.fragment_parameters = bottom_round_fragment_material;
        front_draw.meta_alpha = lock_page_alpha;

        // 3. Empty back folded surface - Event 138 in libpaf proto
        std::array<float, 16> empty_back_fragment_material{};
        empty_back_fragment_material[0] = corner_size_x;
        empty_back_fragment_material[1] = corner_size_y;
        empty_back_fragment_material[2] = corner_inv_x;
        empty_back_fragment_material[3] = corner_inv_y;
        empty_back_fragment_material[4] = lock_effect_style.empty_corner_shadow;
        empty_back_fragment_material[5] = 0.0f;
        empty_back_fragment_material[6] = lock_effect_style.empty_color[0];
        empty_back_fragment_material[7] = lock_effect_style.empty_color[1];
        empty_back_fragment_material[8] = lock_effect_style.empty_color[2];
        empty_back_fragment_material[9] = 1.0f;
        empty_back_fragment_material[10] = lock_effect_style.empty_shadow_color[0];
        empty_back_fragment_material[11] = lock_effect_style.empty_shadow_color[1];
        empty_back_fragment_material[12] = lock_effect_style.empty_shadow_color[2];
        empty_back_fragment_material[13] = 0.0f;
        empty_back_fragment_material[14] = 1.0f;
        empty_back_fragment_material[15] = 1.0f;

        emucorev::paf::PageSurfaceDraw empty_draw{};
        empty_draw.viewport = {1.f, 1.f, 1.f, 1.f,  1.f, cw, ch, .5f,  .5f, 0.f, 0.f, 0.f};
        empty_draw.fragment_state = round_frag_state;
        empty_draw.textures = {lock_corner, lock_empty_bg, 0, 0, 0};
        empty_draw.blend = true;
        empty_draw.vertex_parameters = lock_empty_material;
        empty_draw.fragment_parameters = empty_back_fragment_material;
        empty_draw.meta_alpha = lock_page_alpha;
        // Painter order follows the original surface relationship: the page
        // body is laid down first, its underside next, and the curled page
        // face last so it remains visible where the meshes overlap.
        lock->draw(emucorev::paf::PageSurface::front, front_draw);
        lock->draw(emucorev::paf::PageSurface::empty_back, empty_draw);
        lock->draw(emucorev::paf::PageSurface::folded, folded_draw);
    }

    void draw(const emucorev::paf::BusySnapshot* busy, std::uint32_t charging_texture) {
        perf.begin(preview_scene.load());
        EGLint width, height;
        if (!eglQuerySurface(display, surface, EGL_WIDTH, &width)
            || !eglQuerySurface(display, surface, EGL_HEIGHT, &height) || width <= 0 || height <= 0) return;
        ensure_canvas(width, height);
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glViewport(0, 0, target_w, target_h);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        upload_images();
        if (preview_scene.load() == 2) {
            if (lock_needs_background()) {
                // An opened application owns the display: the LiveArea it was started from
                // (and the wave behind it) is only drawn while the application opens/closes (B159).
                if (!app_screen.covers_display()) {
                    draw_wave();
                    if (!info_page_covers_home()) draw_livearea_and_home_composition();
                }
                app_screen.draw(*sprites, app_canvas());
                draw_app_popup();
                draw_home_dialog();
                draw_notification_overlay();
                draw_quick_menu();
            }
            draw_lock();
            draw_status(charging_texture);
            draw_launch_overlay();
        } else if (preview_scene.load() == 3) {
            if (!app_screen.covers_display()) {
                draw_wave();
                if (!info_page_covers_home()) draw_livearea_and_home_composition();
            }
            app_screen.draw(*sprites, app_canvas());
            draw_app_popup();
            draw_home_dialog();
            draw_notification_overlay();
            draw_quick_menu();
            draw_status(charging_texture);
            draw_launch_overlay();
        } else if (preview_scene.load() == 4) {
            draw_wave();
        }
        else if (busy) {
            sprites_begin();
            if (busy->state != emucorev::paf::BusyState::idle)
                for (const auto& dot : busy->dots)
                    if (dot.size > 0 && dot.alpha)
                        sprites->draw(busy_ball_image_id, 480 + dot.x - dot.size * .5f,
                            272 - dot.y - dot.size * .5f, dot.size, dot.size,
                            {busy_ball_tint[0], busy_ball_tint[1], busy_ball_tint[2],
                                float(dot.alpha) * (1.f / 255.f)});
        } else {
            bubble->draw(vertex, material);
            draw_status(charging_texture);
        }

        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        // The canvas already matches the display aspect: fill the surface.
        const int w = static_cast<int>(std::lround(cw * surf_scale));
        const int h = static_cast<int>(std::lround(ch * surf_scale));
        const int x = (width - w) / 2, y = (height - h) / 2;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
        glBlitFramebuffer(0, 0, target_w, target_h, x, y, x + w, y + h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        perf.submitted();
        if (!eglSwapBuffers(display, surface)) throw std::runtime_error("Preview presentation failed");
        ++frames_drawn;
        perf.end(upload_backlog);
    }
};

struct Preview {
    emucorev::paf::BusyIndicator busy{72, 16};
    emucorev::paf::ChargingIndicator charging;
    std::unique_ptr<Window> window;
    android_app* app = nullptr;
    AChoreographer* choreographer = nullptr;
    bool resumed = false, focused = false, callback_pending = false;
    bool phase_initialized = false;
    float phase = 0;
    int64_t last_draw = 0, next_draw = 0;

    Preview() { busy.start(); }
    void render() { window->draw(preview_scene.load() == 1 ? &busy.snapshot() : nullptr, charging.texture()); }

    bool active() const { return window && resumed && focused; }
    void schedule() {
        if (!active() || callback_pending) return;
        if (preview_scene.load() == 1 && busy.snapshot().state == emucorev::paf::BusyState::idle
            && native_ready_scene.load() < 0 && !native_preview_failed.load()) return;
        if (!choreographer) choreographer = AChoreographer_getInstance();
        if (!choreographer) throw std::runtime_error("No native frame scheduler");
        callback_pending = true;
        AChoreographer_postFrameCallback64(choreographer, [](int64_t time, void* data) {
            auto& preview = *static_cast<Preview*>(data);
            preview.callback_pending = false;
            if (!preview.active()) return;
            try {
                    // JNI can run on Android's UI thread. It only sets this
                    // atomic request; native scene state is changed here on
                    // the render/looper thread.
                    if (native_back_requested.exchange(false) && preview.window
                        && !preview.window->close_livearea())
                        emit_exit_request();
                    if (native_preview_failed.exchange(false)) {
                        preview.busy.stop();
                    }
                    int ready_scene = native_ready_scene.load();
                    if (ready_scene >= 0 && preview.app && preview.app->window
                        && native_ready_scene.compare_exchange_strong(ready_scene, -1)) {
                        // The old Window owns the EGL surface of the one ANativeWindow, so it
                        // must be released before the new one can connect: the swap cannot be
                        // built beside it. If the new scene fails to initialize, rebuild the
                        // previous scene's Window; only when that fails too, finish the
                        // activity instead of leaving a black screen without Back.
                        const int previous_scene = preview_scene.load();
                        preview.window.reset();
                        bool swapped = false;
                        try {
                            preview_scene.store(ready_scene);
                            auto next = std::make_unique<Window>();
                            next->initialize(preview.app);
                            preview.window = std::move(next);
                            swapped = true;
                        } catch (const std::exception& error) {
                            __android_log_print(ANDROID_LOG_ERROR, "NativeUiPreview",
                                "Scene %d failed to initialize: %s", ready_scene, error.what());
                            preview_scene.store(previous_scene);
                            try {
                                auto previous = std::make_unique<Window>();
                                previous->initialize(preview.app);
                                preview.window = std::move(previous);
                            } catch (const std::exception& restore_error) {
                                __android_log_print(ANDROID_LOG_ERROR, "NativeUiPreview",
                                    "Previous scene %d could not be restored: %s", previous_scene, restore_error.what());
                            }
                        }
                        native_preview_loading.store(false);
                        if (!preview.window) {
                            ANativeActivity_finish(preview.app->activity);
                            return;
                        }
                        if (swapped) {
                            if (!preview.phase_initialized) {
                                preview.phase = preview.window->initial_phase;
                                preview.phase_initialized = true;
                            } else if (ready_scene == 0) {
                                preview.window->set_phase(preview.phase);
                            }
                        }
                        preview.last_draw = preview.next_draw = 0;
                    }
                // Vsync timestamps round fractional refresh periods to ns.
                // Do not skip a 60 Hz frame merely because it is a few ns
                // earlier than the accumulated 16,666,667 ns deadline.
                if (time + 500000 >= preview.next_draw) {
                    if (preview_scene.load() == 0 || preview_scene.load() == 2 || preview_scene.load() == 3) {
                        const std::lock_guard lock(status_mutex);
                        preview.charging.advance(device_status.charging, device_status.battery_percent);
                    }
                    const float elapsed = preview.last_draw ? float(time - preview.last_draw) * 1e-9f : 0;
                    if (elapsed > 0 && elapsed <= 1) {
                        if (preview_scene.load() == 1) preview.busy.tick(elapsed);
                        else if (preview_scene.load() == 0) {
                            preview.phase = emucorev::paf::advance_bubble_phase(preview.phase, elapsed, 1);
                            preview.window->set_phase(preview.phase);
                        } else if (preview_scene.load() == 2 && preview.window) {
                            preview.window->tick_lock(elapsed);
                            if (preview.window->lock_needs_background())
                                preview.window->tick_wave(elapsed);
                        } else if (preview_scene.load() == 3 && preview.window) {
                            preview.window->tick_home(elapsed);
                            preview.window->tick_wave(elapsed);
                        } else if (preview_scene.load() == 4 && preview.window) {
                            preview.window->tick_wave(elapsed);
                        }
                    }
                    preview.last_draw = time;
                    if (!preview.next_draw) preview.next_draw = time;
                    constexpr int64_t interval = 16666667;
                    preview.next_draw += (std::max<int64_t>(time - preview.next_draw, 0) / interval + 1) * interval;
                    preview.render();
                }
                preview.schedule();
            } catch (const std::exception& error) {
                __android_log_print(ANDROID_LOG_ERROR, "NativeUiPreview", "%s", error.what());
                preview.focused = false;
            }
        }, this);
    }

    void command(android_app* app, int32_t command) {
        try {
            this->app = app;
            if (command == APP_CMD_TERM_WINDOW) {
                window.reset();
                last_draw = next_draw = 0;
            }
            else if (command == APP_CMD_INIT_WINDOW && app->window) {
                auto next = std::make_unique<Window>();
                next->initialize(app);
                window = std::move(next);
                if (!phase_initialized) {
                    phase = window->initial_phase;
                    phase_initialized = true;
                } else window->set_phase(phase);
                render();
            } else if ((command == APP_CMD_WINDOW_REDRAW_NEEDED || command == APP_CMD_WINDOW_RESIZED
                        || command == APP_CMD_GAINED_FOCUS) && window) render();
            if (command == APP_CMD_RESUME) resumed = true;
            if (command == APP_CMD_GAINED_FOCUS) focused = true;
            if (command == APP_CMD_LOST_FOCUS) focused = false;
            if (command == APP_CMD_PAUSE || command == APP_CMD_STOP) resumed = false;
            if (!active()) last_draw = next_draw = 0;
            schedule();
        } catch (const std::exception& error) {
            __android_log_print(ANDROID_LOG_ERROR, "NativeUiPreview", "%s", error.what());
            window.reset();
            ANativeActivity_finish(app->activity);
        }
    }
};
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeResourceRoot(JNIEnv* env, jobject, jstring path) {
    const char* text = env->GetStringUTFChars(path, nullptr);
    if (!text) return;
    {
        const std::lock_guard lock(status_mutex);
        resource_root = text;
    }
    env->ReleaseStringUTFChars(path, text);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativePreviewScene(JNIEnv*, jobject, jint scene) {
    native_ready_scene.store(-1);
    native_preview_failed.store(false);
    native_back_requested.store(false);
    preview_scene.store(scene);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeSetWaveTheme(JNIEnv* env, jobject, jstring theme) {
    if (!theme) return;
    const char* text = env->GetStringUTFChars(theme, nullptr);
    if (!text) return;
    {
        const std::lock_guard lock(status_mutex);
        if (*text != '\0') requested_wave_theme = text;
        ++wave_theme_revision;
    }
    env->ReleaseStringUTFChars(theme, text);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeSetDefaultFolderTitle(JNIEnv* env, jobject, jstring title) {
    if (!title) return;
    const char* text = env->GetStringUTFChars(title, nullptr);
    if (!text) return;
    {
        const std::lock_guard lock(status_mutex);
        if (*text != '\0') default_folder_title = text;
    }
    env->ReleaseStringUTFChars(title, text);
}

// Shows a Home dialog. The host uploaded its content (home_dialog_content_id) and button labels
// (home_dialog_button_ids) first; buttons: 0 (a waiting dialog with the busy indicator), 1, or 2
// (Cancel, OK).
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeHomeDialog(JNIEnv* env, jobject,
    jstring action, jstring title_id, jint content_w, jint content_h, jint buttons) {
    if (!action || !title_id || content_w < 0 || content_h < 0 || buttons < 0 || buttons > 2) return;
    auto read = [&](jstring value) {
        const char* chars = env->GetStringUTFChars(value, nullptr);
        std::string result = chars ? chars : "";
        if (chars) env->ReleaseStringUTFChars(value, chars);
        return result;
    };
    PendingHomeDialog request{read(action), read(title_id), static_cast<float>(content_w),
        static_cast<float>(content_h), buttons};
    const std::lock_guard lock(status_mutex);
    pending_home_dialog = std::move(request);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeHomeDialogClose(JNIEnv*, jobject) {
    const std::lock_guard lock(status_mutex);
    pending_home_dialog.reset();
    pending_home_dialog_close = true;
}

// Window brightness and shell music volume (0..1) shown by the quick menu sliders.
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeQuickMenuValues(JNIEnv*, jobject,
    jfloat brightness, jfloat music, jboolean mic_off) {
    const std::lock_guard lock(status_mutex);
    host_quick_menu_brightness = std::clamp(static_cast<float>(brightness), 0.f, 1.f);
    host_quick_menu_music = std::clamp(static_cast<float>(music), 0.f, 1.f);
    host_quick_menu_mic_off = mic_off == JNI_TRUE;
}

// The host deleted the title: its dialog closes and its bubble leaves Home.
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeHomeTitleDeleted(JNIEnv* env, jobject, jstring title_id) {
    if (!title_id) return;
    const char* chars = env->GetStringUTFChars(title_id, nullptr);
    if (!chars) return;
    std::string id(chars);
    env->ReleaseStringUTFChars(title_id, chars);
    const std::lock_guard lock(status_mutex);
    pending_deleted_titles.push_back(std::move(id));
}

// The host's keyboard edit of the folder name ended (Enter / Done).
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeFolderEditEnded(JNIEnv*, jobject) {
    const std::lock_guard lock(status_mutex);
    pending_folder_edit_end = true;
}

// The host's folder name edit finished (the open folder's text box).
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeFolderRenamed(JNIEnv* env, jobject,
    jstring folder_id, jstring name) {
    if (!folder_id || !name) return;
    auto read = [env](jstring value) {
        const char* chars = env->GetStringUTFChars(value, nullptr);
        std::string text = chars ? chars : "";
        if (chars) env->ReleaseStringUTFChars(value, chars);
        return text;
    };
    std::string id = read(folder_id), text = read(name);
    const std::lock_guard lock(status_mutex);
    pending_folder_renames.emplace_back(std::move(id), std::move(text));
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativePreviewReady(JNIEnv*, jobject, jint scene) {
    if (scene < 0 || scene > 4) return;
    native_preview_failed.store(false);
    native_ready_scene.store(scene);
    {
        const std::lock_guard lock(status_mutex);
        if (native_preview_looper) ALooper_wake(native_preview_looper);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativePreviewFailed(JNIEnv*, jobject) {
    native_ready_scene.store(-1);
    native_preview_loading.store(false);
    native_preview_failed.store(true);
    {
        const std::lock_guard lock(status_mutex);
        if (native_preview_looper) ALooper_wake(native_preview_looper);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativePreviewLoading(JNIEnv*, jobject, jboolean loading) {
    native_preview_loading.store(loading == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeAppPage(JNIEnv* env, jobject,
    jstring app, jint key, jint transition, jint background, jint header, jfloatArray header_rect,
    jfloatArray list_rect, jintArray row_images, jintArray row_plates, jintArray row_glows,
    jfloatArray row_geometry, jbooleanArray row_selectable, jint focus, jboolean options) {
    if (!app || !header_rect || !list_rect || !row_images || !row_plates || !row_glows || !row_geometry
        || !row_selectable || env->GetArrayLength(header_rect) != 4 || env->GetArrayLength(list_rect) != 4) return;
    const jsize n = env->GetArrayLength(row_images);
    if (n > 4096 || env->GetArrayLength(row_plates) != n || env->GetArrayLength(row_glows) != n
        || env->GetArrayLength(row_selectable) != n || env->GetArrayLength(row_geometry) != n * 6) return;
    shell_app::Page page;
    const char* app_text = env->GetStringUTFChars(app, nullptr);
    if (!app_text) return;
    page.app = app_text;
    env->ReleaseStringUTFChars(app, app_text);
    page.key = key;
    page.background = std::uint32_t(background);
    page.header = std::uint32_t(header);
    env->GetFloatArrayRegion(header_rect, 0, 4, page.header_rect.data());
    env->GetFloatArrayRegion(list_rect, 0, 4, page.list_rect.data());
    const auto count = static_cast<std::size_t>(n);
    std::vector<jint> images(count), plates(count), glows(count);
    std::vector<jfloat> geometry(count * 6);
    std::vector<jboolean> selectable(count);
    if (n) {
        env->GetIntArrayRegion(row_images, 0, n, images.data());
        env->GetIntArrayRegion(row_plates, 0, n, plates.data());
        env->GetIntArrayRegion(row_glows, 0, n, glows.data());
        env->GetFloatArrayRegion(row_geometry, 0, n * 6, geometry.data());
        env->GetBooleanArrayRegion(row_selectable, 0, n, selectable.data());
    }
    page.rows.reserve(std::size_t(n));
    for (jsize i = 0; i < n; ++i) {
        const auto g = geometry.data() + std::size_t(i) * 6;
        shell_app::Row row;
        row.image = std::uint32_t(images[std::size_t(i)]);
        row.plate = std::uint32_t(plates[std::size_t(i)]);
        row.glow = std::uint32_t(glows[std::size_t(i)]);
        row.x = g[0]; row.width = g[1]; row.height = std::max(1.f, g[2]);
        row.image_width = g[3]; row.image_height = g[4];
        row.selectable = selectable[std::size_t(i)] == JNI_TRUE;
        row.slider = g[5];
        page.rows.push_back(row);
    }
    page.focus = (focus >= 0 && focus < n) ? focus : -1;
    page.options = options == JNI_TRUE;
    const std::lock_guard lock(status_mutex);
    pending_app_pages.push_back({std::move(page), transition});
    if (native_preview_looper) ALooper_wake(native_preview_looper);
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeWaveThemes(JNIEnv* env, jobject) {
    const auto presets = emucorev::paf::wave_theme_presets();
    jclass string_class = env->FindClass("java/lang/String");
    if (!string_class) return nullptr;
    jobjectArray result = env->NewObjectArray(jsize(presets.size()), string_class, nullptr);
    for (std::size_t i = 0; result && i < presets.size(); ++i) {
        const std::string name(presets[i].name);
        jstring value = env->NewStringUTF(name.c_str());
        env->SetObjectArrayElement(result, jsize(i), value);
        env->DeleteLocalRef(value);
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeSetHomeTheme(JNIEnv* env, jobject,
    jintArray wallpapers, jint bar_color) {
    std::vector<std::uint32_t> ids;
    if (wallpapers) {
        const jsize n = std::min<jsize>(env->GetArrayLength(wallpapers), 10);
        std::vector<jint> values(static_cast<std::size_t>(n));
        if (n) env->GetIntArrayRegion(wallpapers, 0, n, values.data());
        for (const auto v : values) ids.push_back(std::uint32_t(v));
        // No page with an image: the wave everywhere.
        if (std::find_if(ids.begin(), ids.end(), [](std::uint32_t id) { return id != 0; }) == ids.end()) ids.clear();
    }
    const std::lock_guard lock(status_mutex);
    home_wallpaper_ids = std::move(ids);
    theme_bar_color = std::uint32_t(bar_color);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeSetDisplayArea(JNIEnv*, jobject, jint mode) {
    display_area_mode.store(mode == 1 ? 1 : 0);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeAppClose(JNIEnv*, jobject) {
    const std::lock_guard lock(status_mutex);
    pending_app_close = true;
    if (native_preview_looper) ALooper_wake(native_preview_looper);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeAppPopup(JNIEnv* env, jobject,
    jintArray labels, jint row, jfloat min_width, jint focus) {
    if (!labels) return;
    const jsize n = std::min<jsize>(env->GetArrayLength(labels), 64);
    std::vector<jint> values(static_cast<std::size_t>(n));
    if (n) env->GetIntArrayRegion(labels, 0, n, values.data());
    PendingAppPopup popup;
    for (const auto v : values) popup.labels.push_back(std::uint32_t(v));
    popup.row = row;
    popup.min_width = min_width;
    popup.focus = focus;
    const std::lock_guard lock(status_mutex);
    pending_app_popups.push_back(std::move(popup));
    if (native_preview_looper) ALooper_wake(native_preview_looper);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeEnterHomeEditMode(JNIEnv*, jobject) {
    const std::lock_guard lock(status_mutex);
    pending_enter_home_edit = true;
    if (native_preview_looper) ALooper_wake(native_preview_looper);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeSetNotificationAlerts(JNIEnv*, jobject, jboolean on) {
    notification_alerts.store(on);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeSetBatteryPercent(JNIEnv*, jobject, jboolean on) {
    show_battery_percent.store(on);
}

extern "C" JNIEXPORT jlong JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeLastInputUptime(JNIEnv*, jobject) {
    return jlong(last_input_uptime_ms.load());
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeSafeArea(JNIEnv* env, jobject, jfloatArray area) {
    if (!area || env->GetArrayLength(area) != 8) return;
    std::array<float, 8> values{};
    env->GetFloatArrayRegion(area, 0, 8, values.data());
    for (auto& v : values) v = std::clamp(std::isfinite(v) ? v : 0.f, 0.f, 4096.f);
    const std::lock_guard lock(status_mutex);
    safe_area_px = values;
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeLaunchTransition(JNIEnv*, jobject, jboolean active) {
    native_launch_request.store(active == JNI_TRUE ? 1 : 2);
    const std::lock_guard lock(status_mutex);
    if (native_preview_looper) ALooper_wake(native_preview_looper);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeBackRequested(JNIEnv*, jobject) {
    native_back_requested.store(true);
}

// Text the host stores to bring the session back after its process was killed ("" = nothing yet).
extern "C" JNIEXPORT jstring JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeSessionState(JNIEnv* env, jobject) {
    std::string text;
    { const std::lock_guard lock(status_mutex); text = published_session_text; }
    return env->NewStringUTF(text.c_str());
}

// Hands a stored session to the next Home window (unlocked, focus, open LiveAreas).
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeRestoreSession(JNIEnv* env, jobject, jstring text) {
    if (!text) return;
    const char* chars = env->GetStringUTFChars(text, nullptr);
    if (!chars) return;
    auto state = shell_session::parse(chars);
    env->ReleaseStringUTFChars(text, chars);
    if (!state) return;
    const std::lock_guard lock(status_mutex);
    pending_session_restore = std::move(state);
}

// The user left the shell on purpose: the next entry starts on the lock screen again.
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeResetSession(JNIEnv*, jobject) {
    const std::lock_guard lock(status_mutex);
    published_session_text.clear();
    pending_session_restore.reset();
    session_reset_requested.store(true);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeImage(JNIEnv* env, jobject,
    jint id, jint width, jint height, jbyteArray rgba) {
    if (!rgba || width <= 0 || height <= 0 || width > 4096 || height > 4096
        || env->GetArrayLength(rgba) != static_cast<jlong>(width) * height * 4) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "Invalid native UI image");
        return;
    }
    HostImage image;
    image.width = width;
    image.height = height;
    image.rgba.resize(std::size_t(width) * height * 4);
    env->GetByteArrayRegion(rgba, 0, static_cast<jsize>(image.rgba.size()),
        reinterpret_cast<jbyte*>(image.rgba.data()));
    if (env->ExceptionCheck()) return;
    const std::lock_guard lock(status_mutex);
    image.revision = ++image_revision;
    host_images[static_cast<std::uint32_t>(id)] = std::move(image);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeStatus(JNIEnv* env, jobject,
    jint battery, jboolean charging, jint power, jint wifi, jboolean connected, jint rssi,
    jint bluetooth, jlong minute, jstring zone, jboolean clock24) {
    const char* text = zone ? env->GetStringUTFChars(zone, nullptr) : nullptr;
    if (zone && !text) return;
    {
        const std::lock_guard lock(status_mutex);
        device_status.battery_percent = battery;
        device_status.charging = charging;
        device_status.power_source = power;
        device_status.wifi_enabled = static_cast<emucorev::paf::RadioState>(wifi);
        device_status.wifi_connected = connected;
        device_status.wifi_rssi = rssi;
        device_status.bluetooth_enabled = static_cast<emucorev::paf::RadioState>(bluetooth);
        device_status.epoch_minute = minute;
        device_status.time_zone = text ? text : "";
        device_status.use_24_hour_clock = clock24;
    }
    if (text) env->ReleaseStringUTFChars(zone, text);
}

void android_main(android_app* app) {
    Preview preview;
    {
        const std::lock_guard lock(status_mutex);
        native_preview_looper = app->looper;
    }
    app->userData = &preview;
    app->onAppCmd = [](android_app* state, int32_t command) {
        static_cast<Preview*>(state->userData)->command(state, command);
    };
    app->onInputEvent = [](android_app* state, AInputEvent* event) -> int32_t {
        last_input_uptime_ms.store(std::int64_t(input_type(event) == AINPUT_EVENT_TYPE_MOTION
            ? AMotionEvent_getEventTime(event) : AKeyEvent_getEventTime(event)) / 1000000);
        auto& preview = *static_cast<Preview*>(state->userData);
        if (!preview.active()) return 0;
        const int scene = preview_scene.load();
        if (scene == 1) {
            if (native_preview_loading.load()) return 1;
            const bool tap = input_type(event) == AINPUT_EVENT_TYPE_MOTION
                && (AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK) == AMOTION_EVENT_ACTION_UP;
            const bool confirm = input_type(event) == AINPUT_EVENT_TYPE_KEY
                && key_action(event) == AKEY_EVENT_ACTION_DOWN
                && key_code(event) == AKEYCODE_BUTTON_A && key_repeat(event) == 0;
            if (!tap && !confirm) return 0;
            const auto phase = preview.busy.snapshot().state;
            if (phase == emucorev::paf::BusyState::idle || phase == emucorev::paf::BusyState::stopping)
                preview.busy.start();
            else preview.busy.stop();
            if (phase == emucorev::paf::BusyState::idle) preview.last_draw = preview.next_draw = 0;
            preview.schedule();
            return 1;
        } else if ((scene == 2 || scene == 3 || scene == 4) && preview.window) {
            const int handled = preview.window->handle_input(event);
            if (handled) {
                // Draw the response on the next vsync, but keep the clock:
                // resetting last_draw made every frame during a touch tick
                // with elapsed = 0, freezing animations while a finger moved.
                preview.next_draw = 0;
                preview.schedule();
            }
            return handled;
        }
        return 0;
    };
    // Native frame callbacks wake this looper only while visible/focused.
    // Background work blocks on events, with no render loop or polling timer.
    while (!app->destroyRequested) {
        android_poll_source* source = nullptr;
        if (ALooper_pollOnce(-1, nullptr, nullptr, reinterpret_cast<void**>(&source)) >= 0 && source)
            source->process(app, source);
        if ((native_ready_scene.load() >= 0 || native_preview_failed.load()) && preview.active())
            preview.schedule();
    }
    {
        const std::lock_guard lock(status_mutex);
        native_preview_looper = nullptr;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeHomeCatalog(JNIEnv* env, jobject activity,
    jobjectArray ids, jobjectArray titles, jobjectArray content_ids,
    jintArray icon_image_ids, jintArray label_image_ids, jintArray flag_values) {
    if (!ids || !titles || !content_ids || !icon_image_ids || !label_image_ids || !flag_values) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "Missing Home catalog array");
        return;
    }
    const jsize count = env->GetArrayLength(ids);
    if (count > 512 || env->GetArrayLength(titles) != count
        || env->GetArrayLength(content_ids) != count || env->GetArrayLength(icon_image_ids) != count
        || env->GetArrayLength(label_image_ids) != count || env->GetArrayLength(flag_values) != count) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "Invalid Home catalog lengths");
        return;
    }
    std::vector<jint> icons(static_cast<std::size_t>(count)), labels(static_cast<std::size_t>(count)),
        flags(static_cast<std::size_t>(count));
    if (count) {
        env->GetIntArrayRegion(icon_image_ids, 0, count, icons.data());
        env->GetIntArrayRegion(label_image_ids, 0, count, labels.data());
        env->GetIntArrayRegion(flag_values, 0, count, flags.data());
    }
    if (env->ExceptionCheck()) return;
    auto read_string = [&](jobjectArray array, jsize index, bool required) {
        auto value = static_cast<jstring>(env->GetObjectArrayElement(array, index));
        if (!value) throw std::invalid_argument("Null Home catalog string");
        const char* chars = env->GetStringUTFChars(value, nullptr);
        if (!chars) { env->DeleteLocalRef(value); throw std::runtime_error("Cannot read Home catalog string"); }
        std::string result(chars);
        env->ReleaseStringUTFChars(value, chars);
        env->DeleteLocalRef(value);
        if ((required && result.empty()) || result.size() > 256)
            throw std::invalid_argument("Invalid Home catalog string");
        return result;
    };
    try {
        std::vector<HomeCatalogItem> next;
        next.reserve(static_cast<std::size_t>(count));
        for (jsize i = 0; i < count; ++i) {
            next.push_back({read_string(ids, i, true), read_string(titles, i, true), read_string(content_ids, i, false),
                static_cast<std::uint32_t>(icons[static_cast<std::size_t>(i)]),
                static_cast<std::uint32_t>(labels[static_cast<std::size_t>(i)]),
                static_cast<std::uint32_t>(flags[static_cast<std::size_t>(i)])});
        }
        {
            const std::lock_guard lock_guard(status_mutex);
            home_catalog = std::move(next);
            ++home_catalog_revision;
        }
        JavaVM* vm = nullptr;
        env->GetJavaVM(&vm);
        jclass activity_class = env->GetObjectClass(activity);
        const auto callback = activity_class
            ? env->GetMethodID(activity_class, "onNativeLiveAreaTarget", "(Ljava/lang/String;Ljava/lang/String;)V") : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear();
        const auto request_cb = activity_class
            ? env->GetMethodID(activity_class, "onNativeRequestLiveArea", "(Ljava/lang/String;)V") : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear();
        const auto exit_cb = activity_class
            ? env->GetMethodID(activity_class, "onNativeExitRequested", "(Ljava/lang/String;)V") : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear();
        const auto app_row_cb = activity_class
            ? env->GetMethodID(activity_class, "onNativeAppRow", "(Ljava/lang/String;II)V") : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear();
        const auto app_back_cb = activity_class
            ? env->GetMethodID(activity_class, "onNativeAppBack", "(Ljava/lang/String;I)V") : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear();
        const auto sound_cb = activity_class
            ? env->GetMethodID(activity_class, "onNativeUiSound", "(I)V") : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear();
        const auto save_cb = activity_class
            ? env->GetMethodID(activity_class, "onNativeSaveHomeLayout", "(Ljava/lang/String;)V") : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear();
        const auto transfer_cb = activity_class
            ? env->GetMethodID(activity_class, "onNativeTransferAction", "(Ljava/lang/String;Ljava/lang/String;)V") : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear();
        const auto home_action_cb = activity_class
            ? env->GetMethodID(activity_class, "onNativeHomeAction", "(Ljava/lang/String;Ljava/lang/String;)V") : nullptr;
        if (env->ExceptionCheck()) env->ExceptionClear();
        jobject activity_global = (callback || sound_cb || save_cb) ? env->NewGlobalRef(activity) : nullptr;
        if (activity_class) env->DeleteLocalRef(activity_class);
        if (activity_global && vm) {
            const std::lock_guard lock_guard(status_mutex);
            if (preview_activity_ref) env->DeleteGlobalRef(preview_activity_ref);
            preview_java_vm = vm;
            preview_activity_ref = activity_global;
            livearea_target_callback = callback;
            request_livearea_callback = request_cb;
            exit_request_callback = exit_cb;
            app_row_callback = app_row_cb;
            app_back_callback = app_back_cb;
            ui_sound_callback = sound_cb;
            save_home_layout_callback = save_cb;
            transfer_action_callback = transfer_cb;
            home_action_callback = home_action_cb;
        } else if (activity_global) env->DeleteGlobalRef(activity_global);
    } catch (const std::exception& error) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), error.what());
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeHomeLiveArea(JNIEnv* env, jobject,
    jstring title_id, jint background_id, jfloatArray background_rect, jint gate_id, jfloatArray gate_rect,
    jint gate_start_label_id, jint gate_control_id,
    jintArray frame_image_ids, jfloatArray frame_rects, jintArray text_image_ids, jfloatArray text_rects,
    jintArray text_colors, jobjectArray target_ids, jfloatArray target_rects) {
    if (!title_id || !background_rect || !gate_rect || !frame_image_ids || !frame_rects
        || !text_image_ids || !text_rects || !text_colors || !target_ids || !target_rects) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "Missing LiveArea snapshot array");
        return;
    }
    auto read_string = [&](jobjectArray array, jsize index) {
        auto value = static_cast<jstring>(env->GetObjectArrayElement(array, index));
        if (!value) throw std::invalid_argument("Null LiveArea string");
        const char* chars = env->GetStringUTFChars(value, nullptr);
        if (!chars) { env->DeleteLocalRef(value); throw std::runtime_error("Cannot read LiveArea string"); }
        std::string result(chars);
        env->ReleaseStringUTFChars(value, chars);
        env->DeleteLocalRef(value);
        if (result.size() > 1024) throw std::invalid_argument("Oversized LiveArea string");
        return result;
    };
    auto read_rect = [&](jfloatArray values) {
        if (env->GetArrayLength(values) != 4) throw std::invalid_argument("LiveArea rect must contain four values");
        ScreenRect rect{};
        env->GetFloatArrayRegion(values, 0, 4, rect.data());
        if (env->ExceptionCheck()) throw std::runtime_error("Cannot read LiveArea rect");
        for (const auto value : rect)
            if (!std::isfinite(value)) throw std::invalid_argument("Non-finite LiveArea rect");
        if (rect[2] < 0.f || rect[3] < 0.f) throw std::invalid_argument("Negative LiveArea rect size");
        return rect;
    };
    try {
        LiveAreaSnapshot page{};
        const char* title_chars = env->GetStringUTFChars(title_id, nullptr);
        if (!title_chars) throw std::runtime_error("Cannot read LiveArea title ID");
        page.title_id = title_chars;
        env->ReleaseStringUTFChars(title_id, title_chars);
        if (page.title_id.empty() || page.title_id.size() > 256)
            throw std::invalid_argument("Invalid LiveArea title ID");
        page.background_id = static_cast<std::uint32_t>(background_id);
        page.gate_id = static_cast<std::uint32_t>(gate_id);
        page.gate_start_label_id = static_cast<std::uint32_t>(gate_start_label_id);
        page.gate_control_id = static_cast<std::uint32_t>(gate_control_id);
        page.background_rect = read_rect(background_rect);
        page.gate_rect = read_rect(gate_rect);

        const jsize frame_count = env->GetArrayLength(frame_image_ids);
        const jsize text_count = env->GetArrayLength(text_image_ids);
        const jsize target_count = env->GetArrayLength(target_ids);
        if (frame_count > 64 || text_count > 128 || target_count > 64
            || env->GetArrayLength(frame_rects) != frame_count * 4
            || env->GetArrayLength(text_rects) != text_count * 4
            || env->GetArrayLength(text_colors) != text_count
            || env->GetArrayLength(target_rects) != target_count * 4)
            throw std::invalid_argument("Invalid LiveArea layer counts");

        std::vector<jint> frame_ids(static_cast<std::size_t>(frame_count));
        std::vector<jint> text_ids(static_cast<std::size_t>(text_count));
        std::vector<jint> colors(static_cast<std::size_t>(text_count));
        std::vector<jfloat> frame_bounds(static_cast<std::size_t>(frame_count) * 4);
        std::vector<jfloat> text_bounds(static_cast<std::size_t>(text_count) * 4);
        std::vector<jfloat> target_bounds(static_cast<std::size_t>(target_count) * 4);
        if (frame_count) {
            env->GetIntArrayRegion(frame_image_ids, 0, frame_count, frame_ids.data());
            env->GetFloatArrayRegion(frame_rects, 0, frame_count * 4, frame_bounds.data());
        }
        if (text_count) {
            env->GetIntArrayRegion(text_image_ids, 0, text_count, text_ids.data());
            env->GetFloatArrayRegion(text_rects, 0, text_count * 4, text_bounds.data());
            env->GetIntArrayRegion(text_colors, 0, text_count, colors.data());
        }
        if (target_count) env->GetFloatArrayRegion(target_rects, 0, target_count * 4, target_bounds.data());
        if (env->ExceptionCheck()) throw std::runtime_error("Cannot read LiveArea arrays");

        auto rect_at = [](const std::vector<jfloat>& values, std::size_t index) {
            ScreenRect rect{values[index * 4], values[index * 4 + 1],
                values[index * 4 + 2], values[index * 4 + 3]};
            for (const auto value : rect)
                if (!std::isfinite(value)) throw std::invalid_argument("Non-finite LiveArea rect");
            if (rect[2] < 0.f || rect[3] < 0.f) throw std::invalid_argument("Negative LiveArea rect size");
            return rect;
        };
        for (jsize i = 0; i < frame_count; ++i)
            page.frames.push_back({static_cast<std::uint32_t>(frame_ids[static_cast<std::size_t>(i)]),
                rect_at(frame_bounds, static_cast<std::size_t>(i)), 0xffffffffu});
        for (jsize i = 0; i < text_count; ++i)
            page.texts.push_back({static_cast<std::uint32_t>(text_ids[static_cast<std::size_t>(i)]),
                rect_at(text_bounds, static_cast<std::size_t>(i)),
                static_cast<std::uint32_t>(colors[static_cast<std::size_t>(i)])});
        for (jsize i = 0; i < target_count; ++i) {
            auto target = read_string(target_ids, i);
            if (target.empty()) throw std::invalid_argument("Empty LiveArea target");
            page.targets.push_back({std::move(target), rect_at(target_bounds, static_cast<std::size_t>(i))});
        }
        const std::lock_guard lock_guard(status_mutex);
        page.serial = ++livearea_catalog_revision;
        livearea_catalog[page.title_id] = std::move(page);
    } catch (const std::exception& error) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), error.what());
    }
}

// Guest transfers, newest first (NativeShellActivity.setTransfers). The text image of each entry
// (title and status line, 314 x 64) is uploaded by the host before this call.
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeTransfers(JNIEnv* env, jobject,
    jobjectArray keys, jobjectArray title_ids, jintArray phases, jlongArray bytes_done, jlongArray bytes_total,
    jintArray install_percent, jintArray text_image_ids, jintArray icon_image_ids, jbooleanArray retryable) {
    if (!keys || !title_ids || !phases || !bytes_done || !bytes_total || !install_percent || !text_image_ids
        || !icon_image_ids || !retryable) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "Missing transfer array");
        return;
    }
    const jsize count = env->GetArrayLength(keys);
    if (static_cast<std::size_t>(count) > shell_transfers::kMaxEntries || env->GetArrayLength(title_ids) != count
        || env->GetArrayLength(phases) != count || env->GetArrayLength(bytes_done) != count
        || env->GetArrayLength(bytes_total) != count || env->GetArrayLength(install_percent) != count
        || env->GetArrayLength(text_image_ids) != count || env->GetArrayLength(icon_image_ids) != count
        || env->GetArrayLength(retryable) != count) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "Invalid transfer array lengths");
        return;
    }
    const auto n = static_cast<std::size_t>(count);
    std::vector<jint> phase(n), percent(n), text(n), icon(n);
    std::vector<jboolean> retry(n);
    std::vector<jlong> done(n), total(n);
    if (count) {
        env->GetIntArrayRegion(phases, 0, count, phase.data());
        env->GetIntArrayRegion(install_percent, 0, count, percent.data());
        env->GetIntArrayRegion(text_image_ids, 0, count, text.data());
        env->GetIntArrayRegion(icon_image_ids, 0, count, icon.data());
        env->GetBooleanArrayRegion(retryable, 0, count, retry.data());
        env->GetLongArrayRegion(bytes_done, 0, count, done.data());
        env->GetLongArrayRegion(bytes_total, 0, count, total.data());
    }
    if (env->ExceptionCheck()) return;
    auto read_string = [&](jobjectArray array, jsize index) {
        auto value = static_cast<jstring>(env->GetObjectArrayElement(array, index));
        if (!value) throw std::invalid_argument("Null transfer string");
        const char* chars = env->GetStringUTFChars(value, nullptr);
        if (!chars) { env->DeleteLocalRef(value); throw std::runtime_error("Cannot read transfer string"); }
        std::string result(chars);
        env->ReleaseStringUTFChars(value, chars);
        env->DeleteLocalRef(value);
        if (result.size() > 256) throw std::invalid_argument("Invalid transfer string");
        return result;
    };
    try {
        std::vector<shell_transfers::Entry> next;
        next.reserve(n);
        for (jsize i = 0; i < count; ++i) {
            const auto k = static_cast<std::size_t>(i);
            const auto p = shell_transfers::phase_from_int(phase[k]);
            if (!p) throw std::invalid_argument("Invalid transfer phase");
            auto key = read_string(keys, i);
            if (key.empty()) throw std::invalid_argument("Empty transfer key");
            next.push_back({std::move(key), read_string(title_ids, i), *p,
                shell_transfers::bar_fraction(*p, done[k], total[k], percent[k]),
                static_cast<std::uint32_t>(text[k]), static_cast<std::uint32_t>(icon[k]), retry[k] == JNI_TRUE});
        }
        const std::lock_guard lock_guard(status_mutex);
        host_transfers = std::move(next);
        ++host_transfers_revision;
    } catch (const std::exception& error) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), error.what());
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeLoadHomeLayout(JNIEnv* env, jobject, jstring layout) {
    if (!layout) return;
    const char* text = env->GetStringUTFChars(layout, nullptr);
    if (!text) return;
    {
        const std::lock_guard lock_guard(status_mutex);
        persisted_home_layout = text;
        ++persisted_home_layout_revision;
    }
    env->ReleaseStringUTFChars(layout, text);
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeReleaseHomeCallback(JNIEnv* env, jobject activity) {
    const std::lock_guard lock_guard(status_mutex);
    // A newer Activity instance may already have registered itself; only drop our own callbacks.
    if (preview_activity_ref && !env->IsSameObject(preview_activity_ref, activity)) return;
    if (preview_activity_ref) env->DeleteGlobalRef(preview_activity_ref);
    preview_activity_ref = nullptr;
    livearea_target_callback = nullptr;
    request_livearea_callback = nullptr;
    exit_request_callback = nullptr;
    app_row_callback = nullptr;
    app_back_callback = nullptr;
    ui_sound_callback = nullptr;
    save_home_layout_callback = nullptr;
    transfer_action_callback = nullptr;
    home_action_callback = nullptr;
    preview_java_vm = nullptr;
}
