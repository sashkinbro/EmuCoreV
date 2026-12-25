#include <emucorev/paf/animation_curve.h>
#include <emucorev/paf/bubble_reference.h>
#include <emucorev/paf/bubble_renderer.h>
#include <emucorev/paf/bubble_env_renderer.h>
#include <emucorev/paf/bubble_shaders.h>
#include <emucorev/paf/bubble_motion.h>
#include <emucorev/paf/device_status.h>
#include <emucorev/paf/focus_cursor_renderer.h>
#include <emucorev/paf/wave_tiles.h>
#include <emucorev/paf/folder_icon.h>
#include <emucorev/paf/home_edit.h>
#include <emucorev/paf/home_layout.h>
#include <emucorev/paf/livearea_sheet.h>
#include <emucorev/paf/page_index.h>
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
#include "manual_viewer.h"
#include "passcode_pad.h"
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
    std::vector<emucorev::paf::PlaneDivScreenQuad> gate_control_quads, continue_control_quads;
    float gate_label_width = 136.f, continue_label_width = 136.f;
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
// The side panel of a list: the pressed / focused row (240x70) and the tick (56x56).
// The volume bar: plate (80x64), speaker (64x64), a filled step (16x32) and a free one (16x16).
constexpr std::uint32_t volume_plate_id = 0xa662cfbbu, volume_speaker_id = 0xedd9d029u, volume_step_id = 0x1d5fa3cbu,
    volume_dot_id = 0x7f0fbc22u;
constexpr std::uint32_t panel_glow_id = 0x7c11e410u, panel_tick_id = 0x3e7e52e9u;
constexpr std::uint32_t status_notif_orb_glow_id = 0x94de0b89u;
constexpr std::uint32_t topmenu_arrow_left_id = 0x8ca9d181u;
constexpr std::uint32_t topmenu_arrow_right_id = 0x168e9e6bu;
constexpr std::uint32_t livearea_gate_frame_id = 0xca6a6db1u;
constexpr std::uint32_t livearea_gate_glow_id = 0xd5dd35e7u;
constexpr std::uint32_t livearea_start_control_id = 0x1e6a33deu;
constexpr std::uint32_t edit_new_page_icon_id = 0x23ab06c5u;
constexpr std::uint32_t edit_wallpaper_icon_id = 0x02024c2cu;
constexpr std::uint32_t edit_dots_badge_id = 0xfede49bfu;
constexpr std::uint32_t edit_badge_base_id = 0xb86fdfd9u;
constexpr std::uint32_t edit_empty_slot_id = 0xa952ef1eu;
constexpr std::uint32_t edit_back_icon_id = 0x352ffde1u;   // paf-common corner back arrow
constexpr std::uint32_t edit_back_bg_id = 0xfb2979d5u;     // paf-common corner button quarter plane
constexpr std::uint32_t corner_button_gloss_id = 0xc903feecu;  // its glass highlight, always shown
constexpr std::uint32_t corner_button_press_id = 0x60a6dc16u;  // its glow while pressed
constexpr std::uint32_t folder_panel_bg_id = 0xd8cdfae1u;
constexpr std::uint32_t folder_ring_id = 0xf9b2f483u;
constexpr std::uint32_t home_chip_image_base = 40000u;
// Index of open pages (BundledImages INDEX_*): icon and title of each title, the title of Home, the pale sheet.
constexpr std::uint32_t index_image_base = 50000u, index_home_title_id = 45040u, index_sheet_image_id = 45041u,
    index_ring_shade_id = 45042u, index_ring_light_id = 45043u;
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
constexpr std::uint32_t home_dialog_button_ids[3]{45031u, 45032u, 45034u};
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
constexpr std::uint32_t qm_image_music = 46009u, qm_image_disable_mic = 46011u;
constexpr std::uint32_t qm_image_party_audio = 46012u;
// The gate of a running application: its "Continue" label and the picture of its screen.
constexpr std::uint32_t gate_continue_label_id = 46013u, running_picture_id = 46014u;
constexpr std::uint32_t busy_ball_image_id = 0x754463d1u;
constexpr std::uint32_t notification_balloon_id = 0xfec9dfd8u; // indicator_plugin balloon with tail
constexpr std::uint32_t notification_text_image_id = 45010u;
// Guest transfers in the notification list and on Home bubbles (resource hashes and their sources:
// shell_transfers.h). Host rasters: the cancel question, Yes, No, then one title/status text per entry.
constexpr std::uint32_t notif_orb_lit_id = 0xe062c41fu;
constexpr std::uint32_t notif_entry_bg_id = 0xe1e2f764u;
constexpr std::uint32_t notif_entry_glow_id = 0xa753c6d6u;
// Entry plates [new][it does something when tapped] and the frame over the list.
constexpr std::uint32_t notif_row_ids[2][2]{{0x21e6334fu, 0x0d60dc18u}, {0xfc9e90f4u, 0xb0b3f4adu}};
constexpr std::uint32_t notif_list_frame_id = 0x5a6ce783u;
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
constexpr int sound_page_open = 6;  // a LiveArea opens (d74a54e5)
constexpr int sound_back = 7;       // the corner button that leads back (style 7d112423)
std::unordered_map<std::uint32_t, HostImage> host_images;
std::vector<HomeCatalogItem> home_catalog;
std::uint64_t home_catalog_revision = 0;
std::unordered_map<std::string, LiveAreaSnapshot> livearea_catalog;
std::uint64_t livearea_catalog_revision = 0;
std::string persisted_home_layout;
std::uint64_t persisted_home_layout_revision = 0;
std::atomic<bool> native_back_requested{false};
// Android 16 reports one press of Back twice: as a key and through the activity's callback. What the shell already did
// with the key must not happen again.
struct BackKey {
    bool handled = false;
    std::chrono::steady_clock::time_point time{};
    bool repeats_the_key() {
        return std::exchange(handled, false) && std::chrono::steady_clock::now() - time < std::chrono::milliseconds(500);
    }
};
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
struct PendingAppPage {
    shell_app::Page page;
    int transition = 0;
    bool refresh = false;  // the way back has begun with the pictures the page had, these replace them
    int waited = 0;        // frames
};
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
// What the host says to the passcode dialog: a question, a message, or that it is over.
struct PasscodeEvent {
    enum Kind { ask, message, accepted, canceled } kind = ask;
    float width = 0.f, height = 0.f;
};
std::vector<PasscodeEvent> pending_passcode;
std::atomic<bool> passcode_locks{false};  // the lock screen asks for the passcode
std::atomic<bool> relock_requested{false};  // the phone slept: back to the lock screen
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
// The own background of each Home page: a wave effect, kPagePhoto, or empty = the theme's.
std::vector<std::string> home_page_waves;
// The theme's own page images (0: none), shown as a tile of the page background list.
std::vector<std::uint32_t> home_theme_image_ids;
constexpr std::string_view kPagePhoto = "photo";
// Settings > Notifications: Enable Notification Alerts with Download Status > Show on Screen.
// Off: the notification orb is never lit.
std::atomic<bool> notification_alerts{true};
std::atomic<bool> show_battery_percent{false};
// On a TV the shell is used with a remote: a cross, OK and Back, without a PS button, a triangle or touches.
std::atomic<bool> remote_mode{false};
// The media volume (0..1) a volume key has just set; negative: nothing new.
std::atomic<float> pending_volume{-1.f};
// Answers of the host to the manual viewer, in the order they were given (status_mutex).
struct ManualEvent { enum Kind { opened, page_ready, label_ready } kind; int page; float width, height; };
std::vector<ManualEvent> pending_manual;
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
    int applied_wave_page = -1;
    std::size_t wave_theme_index = 0;
    GLuint livearea_fbo = 0, livearea_tex = 0;

    // Adaptive canvas. The original 960x544 layout stays intact and centred
    // (content origin cx0/cy0); the canvas grows along the longer axis so the
    // background, status bar and edge-anchored chrome fill the whole display
    // instead of letterboxing. safe_* keep edge chrome clear of rounded
    // corners and cutouts (logical units).
    float cw = 960.f, ch = 544.f, cx0 = 0.f, cy0 = 0.f, surf_scale = 1.f;
    float safe_l = 0.f, safe_r = 0.f, safe_t = 0.f, safe_b = 0.f;
    float lock_bar_r = 0.f; // extra room right of the battery on the lock screen (rounded panel corner)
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
    // The lock screen's picture ends at the bottom of the panel (its symbols are cut there), so on a taller canvas
    // all the extra room is above it.
    float lock_shift_y() const noexcept { return std::max(cy0, 0.f); }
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
    };
    std::vector<HomeCatalogItem> home_catalog_items;
    std::vector<std::string> home_catalog_ids;
    std::shared_ptr<const emucorev::paf::BubbleShared> bubble_shared; // before the renderers: destroyed after them
    std::vector<std::unique_ptr<emucorev::paf::BubbleRenderer>> catalog_bubble_renderers;
    // Folder bubbles (clear glass) by folder id; `icons` are the images on it, to see when they change.
    struct FolderBubble {
        std::vector<std::pair<std::uint32_t, std::uint64_t>> icons;  // image id, its revision (0: not there yet)
        std::unique_ptr<emucorev::paf::BubbleRenderer> renderer;
    };
    std::shared_ptr<const emucorev::paf::BubbleShared> glass_bubble_shared;
    std::unordered_map<std::string, FolderBubble> folder_bubbles;
    std::unordered_map<std::string, BubbleVisualSlot> bubble_slots;
    emucorev::paf::HomeDesktopState desktop;
    emucorev::paf::HomeEditVisualState edit_visual;
    std::uint64_t applied_home_layout_revision = 0;

    emucorev::paf::LiveAreaDeck livearea_deck;
    emucorev::paf::PageIndex page_index;
    emucorev::paf::PageTurnMesh livearea_mesh;
    std::unordered_map<std::string, LiveAreaSnapshot> cached_livearea_snapshots;

    bool home_visible = false;
    int home_page = 0, home_focus_page = 0, home_focus_slot = 0;
    shell_session::State published_state; // last state handed to the host (see publish_session_if_changed)
    int home_touch_page = -1, home_touch_slot = -1;
    bool home_touch_down = false;
    float home_hold_elapsed = 0.f;
    float home_enter_elapsed = 1.f;
    std::uint64_t prepared_home_catalog_revision = 0;  // prepare_home
    emucorev::paf::PagePoint home_touch_start{};
    emucorev::paf::HomeVerticalScroll home_scroll;
    float home_motion_phase = 0.f;
    // The focus ring is shown while Home is driven by buttons; a touch hides it.
    bool home_key_focus = false;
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
    static constexpr float kDraggedGrow = 0.12f;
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
    // Titles whose bubble is arriving after an install (seconds since they appeared, home_arrival).
    std::unordered_map<std::string, float> arriving_bubbles;
    // Bubbles on their way to a new place in edit mode: how far from it they started and how much larger.
    struct BubbleMove { float dx = 0.f, dy = 0.f, grow = 0.f, t = 0.f, seconds = 0.f; };
    std::unordered_map<std::string, BubbleMove> moving_bubbles;
    void start_bubble_move(const std::string& id, float dx, float dy, float grow) {
        const float seconds = emucorev::paf::home_move_seconds(std::hypot(dx, dy) / edit_view_scale());
        moving_bubbles.insert_or_assign(id, BubbleMove{dx, dy, grow, 0.f, seconds});
    }
    // What is left of the way: x, y, and the growth.
    std::array<float, 3> bubble_move_left(const std::string& id) const {
        const auto it = moving_bubbles.find(id);
        if (it == moving_bubbles.end()) return {0.f, 0.f, 0.f};
        const auto& m = it->second;
        const float way = emucorev::paf::home_move_left(m.t, m.seconds);
        const float grow = 1.f - emucorev::paf::evaluate_curve(emucorev::paf::AnimationCurve::quadratic_out,
            std::min(m.t / m.seconds, 1.f));
        return {m.dx * way, m.dy * way, m.grow * grow};
    }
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
    static constexpr float kOptionMinWidth = 200.f, kOptionMaxWidth = 678.f, kOptionMargin = 20.f;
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
    static constexpr float kPopupReach = 473.f;  // the list's sides stay on the screen with the balloon's 7 px border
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
        left = std::clamp(left, -kPopupReach, std::max(-kPopupReach, kPopupReach - w));
        top = std::clamp(top, std::min(240.f, -240.f + h), 240.f);
        return {480.f + left + w * .5f + offset_x, 272.f - top, h, w};
    }
    // A w x h popup list placed against the anchor point (content coordinates) as FUN_813451da does.
    CalloutBox popup_box_at(float anchor_x, float anchor_y, float w, float h) const {
        const auto row = popup_row_at(anchor_x, anchor_y);
        const float px = anchor_x - 480.f + row.off_x, py = 272.f - anchor_y + row.off_y;  // PAF, +Y up
        float left = row.align_x == 1 ? px : row.align_x == 2 ? px - w : px - w * .5f;
        float top = row.align_y == 1 ? py + h : row.align_y == 2 ? py : py + h * .5f;
        left = std::clamp(left, -kPopupReach, std::max(-kPopupReach, kPopupReach - w));
        top = std::clamp(top, std::min(240.f, -240.f + h), 240.f);
        return {480.f + left + w * .5f, 272.f - top, h, w};
    }
    // The balloon plane under the items, with its pointer (paf common texture divisions).
    void draw_popup_balloon(const CalloutBox& box, float alpha) { draw_popup_balloon(box, alpha, popup_row()); }
    void draw_popup_balloon(const CalloutBox& box, float alpha, const PopupRow& row) {
        // The balloon's light border stands 7 px out of the list on every side (real Vita).
        constexpr float kBorder = 7.f;
        emucorev::paf::PlaneDivSpec spec{};
        spec.size_x = box.w + 2.f * kBorder;
        spec.size_y = box.h + 2.f * kBorder;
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

    // A popup list over an open application. A page's options (options corner button / triangle) are the PAF popup
    // list (type 3) anchored at the options button (PROVISIONAL anchor). The choices of a Settings list are the side
    // panel of a real Vita (measured on its screenshots): dark, in from the right edge, 70 px rows around the middle of
    // the screen, a tick at the current choice, the other rows of the page dimmed.
    struct AppPopup {
        bool open = false;
        std::vector<std::uint32_t> labels;
        float anchor_x = 0.f, anchor_y = 0.f, width = 0.f;
        int press = -1, focus = -1;
        // A list taller than kAppPopupMaxHeight scrolls: drag with inertia, a thin scroll bar while it moves.
        float scroll = 0.f, velocity = 0.f, down_y = 0.f, last_y = 0.f;
        bool dragging = false;
        std::int64_t last_ns = 0;
        bool side = false, leaving = false;
        int row = -1, selected = -1;
        float time = 0.f;  // since the panel began to come or to leave
    } app_popup;
    static constexpr float kPanelRowHeight = 70.f, kPanelLabelX = 70.f, kPanelMargins = 144.f;
    static constexpr float kPanelComeSeconds = .27f, kPanelLeaveSeconds = .23f, kPanelDimSeconds = .2f;
    bool app_panel_visible() const { return app_popup.side && (app_popup.open || app_popup.leaving); }
    // Left edge of the panel at rest; it reaches to the edge of the display.
    float app_panel_left() const { return 960.f + cx0 - safe_r - app_popup.width; }
    float app_panel_top() const { return 32.f - cy0; }
    float app_panel_view_h() const { return 480.f + 2.f * cy0; }
    float app_popup_row_h() const { return app_popup.side ? kPanelRowHeight : kOptionItemHeight; }
    // Top of the first row of the panel without scrolling.
    float app_panel_rows_top() const {
        return app_panel_top() + std::max(0.f, (app_panel_view_h() - app_popup_total()) * .5f);
    }
    // How far the panel is out of its place, its alpha and how much the page behind is dimmed.
    struct PanelMotion { float shift, alpha, dim; };
    PanelMotion app_panel_motion() const {
        const float t = app_popup.time;
        if (app_popup.leaving) {
            const float u = std::min(1.f, t / kPanelLeaveSeconds);
            return {app_popup.width * u * (.298f + .504f * u), 1.f - u, 1.f - std::min(1.f, t / kPanelDimSeconds)};
        }
        return {t < .38f ? app_popup.width * std::exp(-14.5f * t) : 0.f, std::min(1.f, t / kPanelComeSeconds),
            std::min(1.f, t / kPanelDimSeconds)};
    }
    void close_app_popup() {
        if (!app_popup.open) return;
        app_popup.leaving = app_popup.side && app_popup.open;
        app_popup.open = false;
        app_popup.time = 0.f;
    }
    // PROVISIONAL: the visible height of a long popup list (the firmware list is a scroll_view in the popup).
    static constexpr float kAppPopupMaxHeight = 420.f;
    float app_popup_total() const { return app_popup_row_h() * static_cast<float>(app_popup.labels.size()); }
    float app_popup_view_h() const { return std::min(app_popup_total(), app_popup.side ? app_panel_view_h() : kAppPopupMaxHeight); }
    float app_popup_max_scroll() const { return std::max(0.f, app_popup_total() - app_popup_view_h()); }
    void app_popup_reveal(int index) {
        const float row = app_popup_row_h(), top = row * static_cast<float>(index);
        const float view = app_popup_view_h();
        if (top < app_popup.scroll) app_popup.scroll = top;
        else if (top + row > app_popup.scroll + view) app_popup.scroll = top + row - view;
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
        app_popup.side = popup.row >= 0;
        app_popup.leaving = false;
        app_popup.time = 0.f;
        app_popup.row = popup.row;
        app_popup.selected = popup.focus;
        if (app_popup.side) {
            // The first key press only shows the focus, on the current choice.
            app_popup.focus = -1;
            app_popup.width = std::clamp(std::max(label + kPanelMargins, popup.min_width), 420.f, 820.f);
            app_popup.scroll = std::clamp(kPanelRowHeight * (static_cast<float>(std::max(0, popup.focus)) + .5f)
                - app_popup_view_h() * .5f, 0.f, app_popup_max_scroll());
        } else if (app_popup.focus >= 0) app_popup_reveal(app_popup.focus);
    }
    CalloutBox app_popup_box() const {
        return popup_box_at(app_popup.anchor_x, app_popup.anchor_y, app_popup.width, app_popup_view_h());
    }
    int app_popup_item_at(float px, float py) const {
        if (app_popup.side) {
            if (px < app_panel_left() || py < app_panel_top() || py >= app_panel_top() + app_panel_view_h()) return -1;
            const int i = static_cast<int>(std::floor((py - app_panel_rows_top() + app_popup.scroll) / kPanelRowHeight));
            return i >= 0 && i < static_cast<int>(app_popup.labels.size()) ? i : -1;
        }
        const auto box = app_popup_box();
        if (std::abs(px - box.cx) > box.w * .5f || py < box.top || py >= box.top + box.h) return -1;
        return std::min(static_cast<int>((py - box.top + app_popup.scroll) / kOptionItemHeight),
            static_cast<int>(app_popup.labels.size()) - 1);
    }
    // The volume bar of a real Vita (its place and pictures are measured on a screenshot): 30 steps, a dot for each
    // free one. PROVISIONAL: the times, no remote control presses the volume buttons of the console.
    static constexpr float kVolumeSeconds = 2.f, kVolumeFadeSeconds = .2f;
    float volume_level = 0.f;
    float volume_left = 0.f;   // seconds the bar still shows
    float volume_alpha = 0.f;
    void step_volume(float elapsed) {
        if (const float next = pending_volume.exchange(-1.f); next >= 0.f) {
            volume_level = std::min(next, 1.f);
            volume_left = kVolumeSeconds;
        }
        const float step = elapsed / kVolumeFadeSeconds;
        volume_alpha = std::clamp(volume_alpha + (volume_left > 0.f ? step : -step), 0.f, 1.f);
        volume_left = std::max(0.f, volume_left - elapsed);
    }
    void draw_volume() {
        if (volume_alpha <= 0.f) return;
        sprites_begin();
        const std::array<float, 4> tint{1.f, 1.f, 1.f, volume_alpha};
        const float y = 471.f + cy0 - safe_b;
        sprites->draw_patch(volume_plate_id, 128.f, y, 40.f, 64.f, 0.f, 0.f, .5f, 1.f, tint);
        sprites->draw_patch(volume_plate_id, 168.f, y, 560.f, 64.f, .5f, 0.f, 0.f, 1.f, tint);
        sprites->draw_patch(volume_plate_id, 728.f, y, 40.f, 64.f, .5f, 0.f, .5f, 1.f, tint);
        sprites->draw(volume_speaker_id, 150.f, y, 64.f, 64.f, tint);
        const int filled = static_cast<int>(std::lround(volume_level * 30.f));
        for (int i = 0; i < 30; ++i) {
            const float x = 213.f + 18.f * static_cast<float>(i);
            if (i < filled) sprites->draw(volume_step_id, x, y + 16.f, 16.f, 32.f, tint);
            else sprites->draw(volume_dot_id, x, y + 25.f, 16.f, 16.f, tint);
        }
    }
    void draw_app_panel() {
        sprites_begin();
        const auto m = app_panel_motion();
        const float left = std::round(app_panel_left() + m.shift), top = app_panel_top(), right = 960.f + cx0;
        const float a = m.alpha, width = app_popup.width, view = app_panel_view_h();
        sprites->draw(0, left, top, right - left, 544.f + cy0 - top, {37.f / 255.f, 40.f / 255.f, 45.f / 255.f, a});
        sprites->draw(0, left - 1.f, top, 1.f, 544.f + cy0 - top, {1.f, 1.f, 1.f, .09f * a});
        glEnable(GL_SCISSOR_TEST);
        scissor_rect(GLint(std::floor(cx0 + left)), GLint(std::floor(ch - (cy0 + top + view))),
            GLsizei(std::ceil(std::max(0.f, right - left))), GLsizei(std::ceil(view)));
        for (int i = 0; i < static_cast<int>(app_popup.labels.size()); ++i) {
            const float y = std::round(app_panel_rows_top() - app_popup.scroll + kPanelRowHeight * static_cast<float>(i));
            if (y + kPanelRowHeight < top || y > top + view) continue;
            const auto glow = [&](std::array<float, 4> tint) { sprites->draw(panel_glow_id, left, y, width, kPanelRowHeight, tint); };
            if (app_popup.press == i) {
                sprites->set_additive_blend(true);
                glow({1.f, 1.f, 1.f, .8f * a});
                sprites->set_additive_blend(false);
            } else if (app_popup.focus == i) {
                const float k = a * shell_focus::pulse(home_focus_pulse / 4.71238898f);
                glow({0.f, 0.f, 0.f, .8f * k});
                sprites->set_additive_blend(true);
                glow({0.f, .53f, 1.f, k});
                glow({0.f, .53f, 1.f, k});
                sprites->set_additive_blend(false);
            }
            if (app_popup.selected == i) sprites->draw(panel_tick_id, left + 8.f, y + 7.f, 56.f, 56.f, {1.f, 1.f, 1.f, a});
            float lw = 0.f, lh = 0.f;
            {
                const std::lock_guard lock_guard(status_mutex);
                if (const auto it = host_images.find(app_popup.labels[std::size_t(i)]); it != host_images.end()) {
                    lw = float(it->second.width);
                    lh = float(it->second.height);
                }
            }
            sprites->draw(app_popup.labels[std::size_t(i)], left + kPanelLabelX,
                std::round(y + (kPanelRowHeight - lh) * .5f), lw, lh, {1.f, 1.f, 1.f, a});
        }
        glDisable(GL_SCISSOR_TEST);
        draw_scroll_bar(left + width - 16.f, top + 1.f, view - 2.f, view, app_popup_total(), app_popup.scroll, a);
    }
    void draw_app_popup() {
        if (app_panel_visible() && app_screen.active()) return draw_app_panel();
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
        app_popup.time += elapsed;
        if (app_popup.leaving && app_popup.time >= std::max(kPanelLeaveSeconds, kPanelDimSeconds)) app_popup.leaving = false;
        app_screen.set_dim(app_popup.row, app_panel_visible() ? app_panel_motion().dim : 0.f);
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
        close_app_popup();
        emit_ui_sound(index >= 0 ? sound_decide : sound_cancel);
        if (index >= 0) emit_app_event(&app_row_callback, app_screen.app(), app_screen.page_key(), kAppPopupRowBase - index, true);
    }
    // Input while the popup is open: it takes every event (a tap outside closes it).
    int32_t handle_app_popup_input(AInputEvent* event) {
        const int n = static_cast<int>(app_popup.labels.size());
        if (input_type(event) == AINPUT_EVENT_TYPE_KEY) {
            if (key_action(event) != AKEY_EVENT_ACTION_DOWN) return 1;
            const int key = key_code(event);
            if (app_popup.side && app_popup.focus < 0 && n && (key == AKEYCODE_DPAD_UP || key == AKEYCODE_DPAD_DOWN)) {
                app_popup.focus = std::max(0, app_popup.selected);
                app_popup_reveal(app_popup.focus);
                emit_ui_sound(sound_focus);
            } else if (key == AKEYCODE_DPAD_UP && n) {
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
            if (app_popup.side) app_popup.focus = -1;
            app_popup.down_y = app_popup.last_y = py;
            app_popup.last_ns = now;
            app_popup.velocity = 0.f;
            app_popup.dragging = false;
            // Beside the rows but still on the panel: nothing.
            if (app_popup.press < 0 && !(app_popup.side && px >= app_panel_left())) choose_app_popup(-1);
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
        float down_x = 0.f, down_y = 0.f, velocity = 0.f;  // of a scrolling list (px/s)
        float bar_t = 0.f;    // seconds the scroll bar still shows
        std::int64_t last_ns = 0;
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
    // The explanation behind the "?" of a Settings row, a light window (real Vita: 760 wide, 130 + 40 per line high): the
    // title with its line and the X belong to the window, the text comes after it like the content of the others.
    bool help_window() const noexcept { return home_dialog.action == "help"; }
    // A line of text asked for in the dialog (Cancel, Paste, OK): the field of the folder name in the lower part of the
    // content, the window at the top edge since the system keyboard takes the lower half of the screen.
    bool text_entry() const noexcept { return home_dialog.action == "text_entry"; }
    static constexpr float kEntryTop = 40.f, kEntryFieldW = 640.f, kEntryFieldH = 52.f, kEntryFieldEnd = 12.f;
    shell_transfers::Rect text_entry_field() const {
        const auto box = home_dialog_box();
        return {480.f - kEntryFieldW * .5f, box.content_y + box.content_h - kEntryFieldEnd - kEntryFieldH, kEntryFieldW, kEntryFieldH};
    }
    static constexpr float kHelpTitleH = 76.f, kHelpW = 760.f;
    bool home_info_page() const noexcept { return home_dialog.action == "information"; }
    // The page covers the whole display: FUN_810d8fc8 resizes the template's plane (960x480 in the RCO)
    // to its parent's size, so nothing of Home (bubbles, icons) shows through; only the background
    // behind it (the wave / wallpaper) is dimmed by the plane's black 0.8. PROVISIONAL: the Home
    // layers go away when the page opens, not in the page's own open motion.
    static constexpr float kInfoIconCentreY = 272.f - 188.f;
    static constexpr float kInfoListX = 60.f, kInfoListY = 170.f, kInfoListW = 840.f, kInfoListH = 346.f;
    static constexpr float kInfoBackX = 39.f - 23.f, kInfoBackY = 39.f - 23.f, kInfoBackSize = 46.f;
    static constexpr float kInfoFadeSeconds = 0.25f;
    shell_transfers::Rect home_info_back() const noexcept {
        if (help_window()) {
            const auto box = home_dialog_box();
            return {box.x + kInfoBackX, box.y + kInfoBackY, kInfoBackSize, kInfoBackSize};
        }
        // The background list has it 1 px left and 3 px up (real Vita).
        const bool background = home_background_page();
        return {kInfoBackX - (background ? 1.f : 0.f), kInfoBackY - (background ? 3.f : 0.f), kInfoBackSize, kInfoBackSize};
    }
    // The page background list, a whole page as well (real Vita): black 0.7 over Home, the prompt, a line, tiles
    // 160x90 in four columns 188x112 apart, a scroll bar. The first tile picks an image; a theme with images of
    // its own adds a tile for them (EmuCoreV). A choice applies at once and the page stays open.
    bool home_background_page() const noexcept { return home_dialog.action == "page_background"; }
    bool home_full_page() const noexcept { return home_info_page() || home_background_page(); }
    static constexpr float kTileX = 118.f, kTileY = 139.f, kTileW = 160.f, kTileH = 90.f, kTileStepX = 188.f,
        kTileStepY = 112.f, kTileListTop = 128.f, kTileListH = 384.f, kTileListEnd = 35.f;
    static constexpr int kTileColumns = 4;
    int background_home_page() const { return std::max(0, std::atoi(home_dialog.title_id.c_str())); }
    std::uint32_t background_theme_image() const {  // under status_mutex
        if (home_theme_image_ids.empty()) return 0u;
        return home_theme_image_ids[std::min(static_cast<std::size_t>(background_home_page()), home_theme_image_ids.size() - 1)];
    }
    int background_extra_tiles() const {
        const std::lock_guard lock_guard(status_mutex);
        return background_theme_image() ? 2 : 1;
    }
    int background_tile_count() const { return background_extra_tiles() + static_cast<int>(emucorev::paf::kWaveTiles.size()); }
    int background_selected_tile() const {
        const std::lock_guard lock_guard(status_mutex);
        const auto page = static_cast<std::size_t>(background_home_page());
        const std::string own = page < home_page_waves.size() ? home_page_waves[page] : std::string{};
        if (own == kPagePhoto) return 0;
        const bool theme_image = background_theme_image() != 0u;
        if (own.empty() && theme_image) return 1;
        const int tile = emucorev::paf::find_wave_tile(own.empty() ? requested_wave_theme : own);
        return tile < 0 ? -1 : tile + (theme_image ? 2 : 1);
    }
    shell_transfers::Rect background_tile_rect(int index) const {
        return {kTileX + kTileStepX * static_cast<float>(index % kTileColumns),
            kTileY + kTileStepY * static_cast<float>(index / kTileColumns) - home_dialog.scroll, kTileW, kTileH};
    }
    int background_tile_at(float px, float py) const {
        if (py < kTileListTop || py >= kTileListTop + kTileListH) return -1;
        for (int i = 0, n = background_tile_count(); i < n; ++i)
            if (background_tile_rect(i).contains(px, py)) return i;
        return -1;
    }
    DialogBox home_dialog_box() const {
        if (home_background_page())
            return {kTileX, kTileListTop, kTileX * -2.f + 960.f, kTileListH, kTileListTop, kTileListH};
        if (home_info_page())
            return {kInfoListX, kInfoListY, kInfoListW, kInfoListH, kInfoListY, kInfoListH};
        if (help_window()) {
            const float h = std::min(kHelpTitleH + home_dialog.content_h, 544.f - 32.f), y = 272.f - h * .5f;
            return {480.f - kHelpW * .5f, y, kHelpW, h, y + kHelpTitleH, h - kHelpTitleH};
        }
        // No buttons: the waiting dialog's busy indicator (applauncher template d804efa3: box
        // margins 12, busyindicator 32x32).
        const float buttons_h = home_dialog.buttons > 0 ? kDialogButtonTop + kDialogButtonHeight : 12.f + 32.f + 12.f;
        const float max_content = 544.f - 32.f - 2.f * kDialogMargin - buttons_h;
        const float content_h = std::min(home_dialog.content_h, max_content);
        const float w = std::max(kDialogWidth, home_dialog.content_w);
        // Information / Update History sit in applauncher dialog template e3650494 (min 760x440).
        const bool info = home_dialog.action == "information" || home_dialog.action == "update_history";
        const float h = std::max(info ? 440.f : 0.f, 2.f * kDialogMargin + content_h + buttons_h);
        const float x = 480.f - w * .5f, y = text_entry() ? kEntryTop : 272.f - h * .5f;
        return {x, y, w, h, y + kDialogMargin + std::max(0.f, (h - 2.f * kDialogMargin - content_h - buttons_h) * .5f), content_h};
    }
    shell_transfers::Rect home_dialog_button(int index) const {
        const auto box = home_dialog_box();
        const float n = static_cast<float>(home_dialog.buttons);
        // Three buttons (text_entry) are narrower to fit the window.
        const float w = home_dialog.buttons > 2 ? 200.f : kDialogButtonWidth, gap = home_dialog.buttons > 2 ? 20.f : kDialogButtonGap;
        const float total = w * n + gap * (n - 1.f);
        return {480.f - total * .5f + static_cast<float>(index) * (w + gap),
            box.content_y + box.content_h + kDialogButtonTop, w, kDialogButtonHeight};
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
    shell_manual::Viewer manual;
    void wire_manual() {
        const auto ask = [](const char* action) {
            return [action](int page) {
                const std::string text = std::to_string(page);
                emit_activity_strings(&home_action_callback, action, &text);
            };
        };
        manual.on_page = ask("manual_page");
        manual.on_label = ask("manual_label");
        manual.on_sound = [](int id) { emit_ui_sound(id); };
        manual.on_closed = [] { emit_activity_strings(&home_action_callback, "manual_closed", &kNoSecondArg); };
    }
    shell_passcode::Pad passcode;
    void step_passcode(float elapsed) {
        std::vector<PasscodeEvent> events;
        {
            const std::lock_guard lock_guard(status_mutex);
            events.swap(pending_passcode);
        }
        if (relock_requested.exchange(false) && preview_scene.load() == 2 && home_visible) {
            passcode.close();
            relock_shell();
        }
        const bool asking = lock_anim_state == LockAnimState::asking;
        for (const auto& e : events) {
            if (!passcode.on_action) {
                passcode.on_action = [](const char* action, const std::string& digits) {
                    emit_activity_strings(&home_action_callback, action, &digits);
                };
                passcode.on_sound = [](int id) { emit_ui_sound(id); };
                passcode.button_bg = dialog_button_bg_id;
                passcode.button_glow = dialog_button_glow_id;
            }
            if (e.kind == PasscodeEvent::ask) passcode.ask(e.width, e.height, asking);
            else if (e.kind == PasscodeEvent::message) passcode.message(e.width, e.height, asking);
            else {
                passcode.close();
                if (asking && e.kind == PasscodeEvent::accepted) unlock_home();
                else if (asking) relock_shell();
            }
        }
        passcode.step(elapsed);
    }
    void draw_passcode() {
        if (!passcode.active()) return;
        const auto visual = dialog_visual(passcode.opening(), passcode.time());
        if (!visual) return;
        const float div = std::bit_cast<float>(0x3efae148u);  // 0.49000001
        passcode.draw(*sprites, app_canvas(), {visual->dim, visual->alpha, visual->content, visual->scale},
            [&](float x, float y, float w, float h, float a) {
                draw_nine_slice(dialog_frame_id, x + w * .5f, y + h * .5f, w, h, 64, 64, 12, 12, {div, div}, {div, div},
                    {1.f, 1.f, 1.f, a});
                draw_nine_slice(dialog_fill_id, x + w * .5f, y + h * .5f, w, h, 64, 64, 12, 12, {div, div}, {div, div},
                    {dialog_fill_color[0], dialog_fill_color[1], dialog_fill_color[2], a});
            },
            [&](std::uint32_t id, float x, float y, float w, float h, float a) {
                draw_host_image_centered(id, x, y, w, h, {1.f, 1.f, 1.f, a});
            });
    }
    int32_t handle_passcode_input(AInputEvent* event) {
        if (input_type(event) == AINPUT_EVENT_TYPE_KEY) {
            const int key = key_code(event);
            if (key == AKEYCODE_BUTTON_MODE) {
                if (key_action(event) == AKEY_EVENT_ACTION_DOWN) { if (key_repeat(event) == 0) ps_down(); }
                else if (key_action(event) == AKEY_EVENT_ACTION_UP && ps_up()) passcode.cancel();
            } else if (key_action(event) == AKEY_EVENT_ACTION_DOWN && (key_repeat(event) == 0 || key == AKEYCODE_DEL)) {
                passcode.key(key);
            }
            return 1;
        }
        if (input_type(event) != AINPUT_EVENT_TYPE_MOTION || surface_w <= 0) return 0;
        const int action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        const auto [px, py] = to_content(AMotionEvent_getX(event, 0), AMotionEvent_getY(event, 0));
        if (action == AMOTION_EVENT_ACTION_DOWN) passcode.touch_down(px, py, app_canvas());
        else if (action == AMOTION_EVENT_ACTION_MOVE) passcode.touch_move(px, py, app_canvas());
        else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL)
            passcode.touch_up(action == AMOTION_EVENT_ACTION_CANCEL);
        return 1;
    }
    void step_manual(float elapsed) {
        std::vector<ManualEvent> events;
        {
            const std::lock_guard lock_guard(status_mutex);
            events.swap(pending_manual);
        }
        for (const auto& e : events) {
            if (e.kind == ManualEvent::opened) { if (!manual.on_page) wire_manual(); manual.open(e.page); }
            else if (e.kind == ManualEvent::page_ready) manual.page_ready(e.page, e.width, e.height);
            else manual.label_ready(e.width, e.height);
        }
        manual.step(elapsed);
    }
    int32_t handle_manual_input(AInputEvent* event) {
        if (input_type(event) == AINPUT_EVENT_TYPE_KEY) {
            const int key = key_code(event);
            if (key == AKEYCODE_BUTTON_MODE) {
                if (key_action(event) == AKEY_EVENT_ACTION_DOWN) { if (key_repeat(event) == 0) ps_down(); }
                else if (key_action(event) == AKEY_EVENT_ACTION_UP && ps_up()) manual.close();
                return 1;
            }
            if (key_action(event) != AKEY_EVENT_ACTION_DOWN) return 1;
            // The Vita's viewer takes touches only; the buttons are ours.
            if (key == AKEYCODE_DPAD_RIGHT || key == AKEYCODE_BUTTON_R1) manual.turn(1);
            else if (key == AKEYCODE_DPAD_LEFT || key == AKEYCODE_BUTTON_L1) manual.turn(-1);
            else if (key_repeat(event) != 0) return 1;
            else if (key == AKEYCODE_BUTTON_Y) manual.toggle_two_pages();
            else if (key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER || key == AKEYCODE_DPAD_CENTER) manual.toggle_bars();
            else if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) {
                emit_ui_sound(sound_cancel);
                manual.close();
            }
            return 1;
        }
        if (input_type(event) != AINPUT_EVENT_TYPE_MOTION || surface_w <= 0) return 0;
        const int action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        const auto [px, py] = to_content(AMotionEvent_getX(event, 0), AMotionEvent_getY(event, 0));
        const std::int64_t t = AMotionEvent_getEventTime(event);
        const float dt = std::clamp(float(t - app_last_event_ns) * 1e-9f, 0.001f, 0.1f);
        app_last_event_ns = t;
        if (action != AMOTION_EVENT_ACTION_UP && action != AMOTION_EVENT_ACTION_CANCEL
            && action != AMOTION_EVENT_ACTION_POINTER_UP && AMotionEvent_getPointerCount(event) >= 2) {
            const auto [qx, qy] = to_content(AMotionEvent_getX(event, 1), AMotionEvent_getY(event, 1));
            manual.pinch((px + qx) * .5f, (py + qy) * .5f, std::hypot(px - qx, py - qy),
                action == AMOTION_EVENT_ACTION_POINTER_DOWN);
        } else if (action == AMOTION_EVENT_ACTION_DOWN) manual.touch_down(px, py);
        else if (action == AMOTION_EVENT_ACTION_MOVE) manual.touch_move(px, py, dt);
        else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL)
            manual.touch_up(px, py, action == AMOTION_EVENT_ACTION_CANCEL);
        return 1;
    }
    bool manual_takes_input() const noexcept { return manual.active() && !home_dialog.open && !qm.open && !qm.closing; }

    void wire_app_screen() {
        app_screen.on_row = [](const std::string& app, int key, int row) {
            emit_app_event(&app_row_callback, app, key, row, true);
        };
        app_screen.on_back = [](const std::string& app, int key) {
            emit_app_event(&app_back_callback, app, key, 0, false);
        };
        app_screen.on_sound = [](int id) { emit_ui_sound(id); };
        app_screen.draw_scroll_bar = [this](float x, float top, float height, float view, float total, float scroll, float a) {
            draw_scroll_bar(x, top, height, view, total, scroll, a);
        };
        app_screen.back_icon = 0x352ffde1u;
        app_screen.back_bg = 0xfb2979d5u;
        app_screen.back_gloss = corner_button_gloss_id;
        app_screen.back_highlight = corner_button_press_id;
        app_screen.options_icon = 0x4fdb2f08u;
        app_screen.help_glow = 0xe4c0127du;
        app_screen.slider_base = progress_base_id;
    }
    // Application pages wait here until the GPU has their pictures, so none of their rows appears late.
    std::deque<PendingAppPage> waiting_app_pages;
    std::vector<PendingAppPopup> waiting_app_popups;
    static constexpr int kPageWaitFrames = 12;
    template <class F>
    static void each_page_image(const shell_app::Page& page, F&& visit) {
        visit(page.background);
        visit(page.header);
        for (const auto& row : page.rows) {
            visit(row.image);
            visit(row.plate);
            visit(row.glow);
        }
    }
    bool page_images_ready(const shell_app::Page& page) {
        const std::lock_guard lock_guard(status_mutex);
        bool ready = true;
        each_page_image(page, [&](std::uint32_t id) {
            const auto image = id ? host_images.find(id) : host_images.end();
            if (image == host_images.end()) return;
            const auto uploaded = uploaded_images.find(id);
            if (uploaded == uploaded_images.end() || uploaded->second != image->second.revision) ready = false;
        });
        return ready;
    }
    void apply_pending_app_pages(bool at_once = false) {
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
        std::move(pages.begin(), pages.end(), std::back_inserter(waiting_app_pages));
        std::move(popups.begin(), popups.end(), std::back_inserter(waiting_app_popups));
        while (!waiting_app_pages.empty()) {
            auto& next = waiting_app_pages.front();
            if (!next.refresh && next.transition == int(shell_app::Transition::pop)
                && app_screen.return_to_previous(next.page.key)) {
                next.refresh = true;
                close_app_popup();
            }
            if (!at_once && !close && next.waited++ < kPageWaitFrames && !page_images_ready(next.page)) break;
            app_screen.show(std::move(next.page), next.refresh ? shell_app::Transition::replace
                : static_cast<shell_app::Transition>(next.transition));
            close_app_popup();
            waiting_app_pages.pop_front();
        }
        if (close) { app_leave_request = true; close_app_popup(); }
        if (waiting_app_pages.empty()) {
            for (auto& popup : waiting_app_popups) open_app_popup(std::move(popup));
            waiting_app_popups.clear();
        }
        if (enter_edit) {
            // The application leaves, Home comes forward (open LiveAreas stay) in edit mode.
            app_screen.close();
            livearea_deck.slide_to_home();
            edit_visual.set_edit_mode(true);
        }
    }

    // The PS button (or back on the first page) leaves an application running behind its LiveArea: the frame on the
    // screen becomes the picture of its gate. Taking the LiveArea away ends it.
    bool app_leave_request = false;
    void leave_application() {
        if (!std::exchange(app_leave_request, false) || !app_screen.active() || app_screen.suspended()) return;
        close_app_popup();
        const std::string app = app_screen.app();
        const auto& tabs = livearea_deck.tabs();
        if (std::none_of(tabs.begin(), tabs.end(), [&](const auto& tab) { return tab.title_id == app; })) {
            app_screen.close();
        } else {
            constexpr int w = 560, h = 316;
            GLuint picture = 0, buffer = 0;
            glGenTextures(1, &picture);
            glBindTexture(GL_TEXTURE_2D, picture);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glGenFramebuffers(1, &buffer);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, buffer);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, picture, 0);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
            const float ss = float(target_w) / cw;
            const GLint left = GLint(std::lround(cx0 * ss)), bottom = GLint(std::lround((ch - cy0 - 544.f) * ss));
            glBlitFramebuffer(left, bottom, left + GLint(std::lround(960.f * ss)), bottom + GLint(std::lround(544.f * ss)),
                0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_LINEAR);
            std::vector<std::uint8_t> pixels(std::size_t(w) * h * 4);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, buffer);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            for (std::size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
            glDeleteFramebuffers(1, &buffer);
            glDeleteTextures(1, &picture);
            glBindFramebuffer(GL_FRAMEBUFFER, target);
            sprites->upload(running_picture_id, w, h, pixels);
            app_screen.suspend();
        }
        emit_activity_strings(&home_action_callback, "app_left", &app);
    }
    void step_running_application() {
        if (!app_screen.suspended()) return;
        const auto& tabs = livearea_deck.tabs();
        if (std::none_of(tabs.begin(), tabs.end(), [&](const auto& tab) { return tab.title_id == app_screen.app(); }))
            app_screen.close();
    }
    // The gate (or another target) of a LiveArea: a running application comes back as it was left.
    void start_livearea_target(const std::string& title, const std::string& id) {
        if (id == title && app_screen.suspended() && app_screen.app() == title) {
            app_screen.resume();
            emit_activity_strings(&home_action_callback, "app_resumed", &title);
            return;
        }
        emit_livearea_target_request(title, id);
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
    std::unordered_set<std::string> transfers_seen, transfers_fresh;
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

    enum class LockAnimState { idle, returning, peeling, asking, unlocked };
    LockAnimState lock_anim_state = LockAnimState::idle;
    float anim_elapsed = 0.f;
    float anim_duration = 0.f;
    emucorev::paf::PagePoint anim_start_point{0.f, 0.f};
    emucorev::paf::PagePoint anim_target_point{0.f, 0.f};
    float lock_page_alpha = 1.f;
    float lock_exit_z = 0.f;
    float lock_light = 1.f;  // the lock screen goes black after the page was turned (lock_exit)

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
            apply_pending_app_pages(true);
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
        folder_bubbles.clear();
        glass_bubble_shared.reset();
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
        index_sheet_ready = index_ring_ready = false;
        app_screen.upload_focus(*sprites);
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
            if (shell_session->unlocked && !(relock_requested.exchange(false) && preview_scene.load() == 2)) {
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
            auto corner = [&](float radius_px, float line = 16.f) {
                const float d = line * scale;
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
            // Without the orb the battery ends the bar: its upper edge (6 px down) meets the arc earlier than the centre line.
            // 11: the gap the battery already has to safe_r, 12: air between it and the arc.
            lock_bar_r = original_area || r <= 0.f ? 0.f : std::max(0.f, corner(area[5], 6.f) + 12.f - 11.f - r);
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
        pose.position = {lock_page_config.position.x, lock_page_config.position.y - lock_shift_y(), 0.f};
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

    // Edit mode shows the pages smaller, the neighbours peeking in. Measured on a real Vita (960x544 frames):
    // slots, titles, tools and the page pitch (429 px) are all 0.8377 of the normal view, and the centre of
    // the page (y 288 under the information bar) moves to the centre of the screen (y 272).
    static constexpr float kEditViewScale = 0.8377f;
    float edit_view_amount() const {
        return emucorev::paf::evaluate_curve(emucorev::paf::AnimationCurve::quadratic_out, edit_visual.edit_blend);
    }
    float edit_view_scale() const { return 1.f - (1.f - kEditViewScale) * edit_view_amount(); }
    emucorev::paf::HomeScreenPoint edit_view(float x, float y) const {
        const float scale = edit_view_scale();
        return {480.f + (x - 480.f) * scale, 288.f - 16.f * edit_view_amount() + (y - 288.f) * scale};
    }
    // A point given from the centre of [page] (+x right, +y down), on the screen.
    emucorev::paf::HomeScreenPoint page_point(int page, float dx, float dy) const {
        return edit_view(480.f + dx, 288.f + dy + static_cast<float>(page) * emucorev::paf::kHomePageHeight
            - home_scroll.scroll_y());
    }
    emucorev::paf::HomeScreenPoint slot_view_position(int page, int slot) const {
        const auto p = emucorev::paf::home_slot_screen_position(page, slot, home_scroll.scroll_y());
        return edit_view(p.x, p.y);
    }
    // The open folder (real Vita): its applications stand still on the folder grid around (480, 288); in edit mode the
    // whole view shrinks like a Home page. The name is at y 67, the edit field at the height of y 44.
    static constexpr float kFolderBubbleScale = 0.885f, kFolderNameY = 67.f, kFolderFieldY = 44.f, kFolderRadius = 409.f,
        kFolderNamePad = 5.f;  // BundledImages.kt FOLDER_NAME_PAD
    emucorev::paf::HomeScreenPoint folder_member_point(int member) const {
        const auto p = emucorev::paf::home_slot_screen_position(0, member, 0.f, emucorev::paf::HomeGridLayout::folder);
        return edit_view(p.x, p.y);
    }
    bool outside_folder(float px, float py) const {
        const auto c = edit_view(480.f, 288.f);
        return std::hypot(px - c.x, py - c.y) > kFolderRadius * edit_view_scale();
    }
    bool on_folder_name(float px, float py) const {
        const auto c = edit_view(480.f, edit_visual.edit_mode ? kFolderFieldY : kFolderNameY);
        return std::abs(px - 480.f) < 250.f * edit_view_scale() && std::abs(py - c.y) < 28.f;
    }
    // Where an option list points for the bubble on this slot (real Vita: three Home bubbles).
    static emucorev::paf::HomeScreenPoint callout_anchor(const emucorev::paf::HomeScreenPoint& slot) {
        return {480.f + (slot.x - 480.f) * .812f, 272.f + (slot.y - 288.f) * .79f};
    }
    // First and last page with any part on the screen.
    std::pair<int, int> visible_home_pages() const {
        constexpr float h = emucorev::paf::kHomePageHeight;
        const float reach = std::max(h, (272.f + std::max(cy0, 0.f)) / edit_view_scale() + h * .5f);
        const float view = edit_view_amount() > 0.f ? reach : h;
        const float scroll_y = home_scroll.scroll_y();
        const int last = desktop.page_count() - 1;
        return {std::clamp(static_cast<int>(std::floor((scroll_y - view) / h)) + 1, 0, last),
            std::clamp(static_cast<int>(std::ceil((scroll_y + view) / h)) - 1, 0, last)};
    }
    // The page tools of edit mode, from the page's centre: the background tool inside the page's frame, the
    // "new page" pointer between this page and the next.
    static constexpr float kPageBackgroundToolX = 410.f, kPageBackgroundToolY = 200.f;
    static constexpr float kNewPageToolX = 506.f, kNewPageToolY = 256.f;
    // The "..." button, from the centre of its bubble (least-squares fit to real Vita frames).
    static constexpr float kEditBadgeX = 58.9f, kEditBadgeY = 4.f;
    void draw_edit_badge(float cx, float cy, float scale, float alpha) {
        const auto plane = [&](std::uint32_t id, float dx, float dy, float size, std::array<float, 4> tint) {
            sprites->draw(id, cx + (dx - size * .5f) * scale, cy + (dy - size * .5f) * scale,
                size * scale, size * scale, tint);
        };
        plane(edit_badge_base_id, 58.9f, 8.1f, 80.9f, {1.f, 1.f, 1.f, alpha});
        plane(edit_dots_badge_id, 58.7f, -2.8f, 58.3f, {1.f, 1.f, 1.f, alpha});
    }

    emucorev::paf::HomeTiltedPoint entry_screen_position(
        int page, int slot, const std::string& entry_id, float offset_x = 0.f) const {
        const auto base = emucorev::paf::home_slot_screen_position(
            page, slot, home_scroll.scroll_y());
        const auto it = bubble_slots.find(entry_id);
        emucorev::paf::HomeScreenPoint float_off{};
        if (it != bubble_slots.end()) {
            float_off = emucorev::paf::bubble_float_offset(it->second.float_state);
        }
        // The page turns with all its bubbles; in edit mode it stands still (Vita: no motion in frames 7 s apart).
        const auto turned = emucorev::paf::tilt_home_point({base.x + float_off.x, base.y + float_off.y},
            emucorev::paf::kHomeScrollCenterY + static_cast<float>(page) * emucorev::paf::kHomePageHeight
                - home_scroll.scroll_y(),
            emucorev::paf::bubble_wobble_basis(std::cos(home_motion_phase), std::sin(home_motion_phase),
                1.f - edit_view_amount()),
            std::max(-1000.f, emucorev::paf::home_enter_depth(slot, home_enter_elapsed)));
        const auto view = edit_view(turned.x, turned.y);
        const auto way = bubble_move_left(entry_id);
        return {view.x + offset_x + way[0], view.y + way[1], turned.scale};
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
            // A title the running shell did not list before was just installed: its bubble arrives. The first catalog
            // is the list the shell starts with.
            if (applied_home_catalog_revision) {
                for (const auto& item : catalog)
                    if (std::find(home_catalog_ids.begin(), home_catalog_ids.end(), item.id) == home_catalog_ids.end())
                        arriving_bubbles.insert_or_assign(item.id, 0.f);
            }
            home_catalog_items = std::move(catalog);
            home_catalog_ids.clear();
            home_catalog_ids.reserve(home_catalog_items.size());
            for (const auto& item : home_catalog_items) home_catalog_ids.push_back(item.id);
            folder_bubbles.clear();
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

    // The glass bubble of a folder with its applications on it.
    emucorev::paf::BubbleRenderer& ensure_folder_bubble_renderer(const emucorev::paf::HomeSlotEntry& folder) {
        if (!glass_bubble_shared)
            glass_bubble_shared = emucorev::paf::make_bubble_shared(
                emucorev::paf::opaque_bubble_vertex_shader(), emucorev::paf::glass_bubble_fragment_shader(),
                bubble_vertices, bubble_indices, emucorev::paf::BubbleImage{64, 64, bubble_environment}, true);
        const std::size_t count = std::min<std::size_t>(folder.members.size(), emucorev::paf::kHomeSlotsPerPage);
        const std::lock_guard lock_guard(status_mutex);
        std::vector<std::pair<std::uint32_t, std::uint64_t>> icons;
        std::array<emucorev::paf::FolderIconImage, emucorev::paf::kHomeSlotsPerPage> images{};
        for (std::size_t i = 0; i < count; ++i) {
            const auto member = static_cast<std::size_t>(folder.members[i]);
            const std::uint32_t id = member < home_catalog_items.size() ? home_catalog_items[member].icon_image_id : 0;
            const auto image = host_images.find(id);
            if (image != host_images.end()) images[i] = {image->second.width, image->second.height, image->second.rgba};
            icons.emplace_back(id, image != host_images.end() ? image->second.revision + 1 : 0);
        }
        auto& bubble = folder_bubbles[folder.id];
        if (!bubble.renderer || bubble.icons != icons) {
            const auto picture = emucorev::paf::compose_folder_icon({images.data(), count});
            bubble.renderer = std::make_unique<emucorev::paf::BubbleRenderer>(glass_bubble_shared,
                emucorev::paf::BubbleImage{emucorev::paf::kFolderIconSize, emucorev::paf::kFolderIconSize, picture});
            bubble.icons = std::move(icons);
        }
        return *bubble.renderer;
    }

    // The base transform was taken from a bubble on the far side of the turning page. At rest a real Vita shows
    // 115.5..116 px in edit mode, where that base gives 111.5.
    static constexpr float kBubbleSize = 1.037f;
    std::array<float, 96> home_bubble_transform(float phase, float phase_offset,
        float screen_x, float screen_y, float scale,
        float spin_y_rad = 0.f, float roll_z_rad = 0.f, bool upright = false) const {
        auto output = base_vertex;
        const float item_phase = phase + phase_offset;
        const auto basis = emucorev::paf::bubble_wobble_basis(std::cos(item_phase), std::sin(item_phase),
            upright ? 0.f : 1.f - edit_view_amount());  // upright and still in edit mode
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
                    output[column * 4 + row] = (first == 4u) ? (value * scale * kBubbleSize) : value;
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
        std::array<float, 4> tint = {1.f, 1.f, 1.f, 1.f}, float scale = 1.f) {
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
        const auto quads = emucorev::paf::build_plane_div_screen_quads(spec, 0.f, 0.f);
        for (const auto& q : quads) {
            sprites->draw_patch(tex_id, cx + q.x * scale, cy + q.y * scale, q.width * scale, q.height * scale,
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
        if (entry.title.empty()) return {0u, 0u};  // the firmware allows a folder without a name: no label, no pill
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

    void draw_home_bubbles(float home_offset_x = 0.f, float home_alpha = 1.f,
        int exclude_catalog_idx = -1) {
        if (!ensure_home_initialized()) return;
        // An open folder takes the place of the pages (bubbles, page dots and the edit tools).
        home_alpha *= 1.f - edit_visual.folder_blend;
        if (home_alpha <= 0.005f) return;
        const int pages = desktop.page_count();
        const float scroll_y = home_scroll.scroll_y();
        const auto [p_min, p_max] = visible_home_pages();
        const float view_scale = edit_view_scale();

        ensure_focus_ring_texture();
        if (bubble_env) bubble_env->capture(color);
        const std::uint32_t env_tex = bubble_env ? bubble_env->texture() : 0u;

        // 1. Edit mode frosted page frames and empty slot indicator dots.
        if (edit_visual.edit_blend > 0.01f) {
            sprites_begin();
            const float eb = edit_visual.edit_blend * home_alpha;
            for (int p = p_min; p <= p_max; ++p) {
                const auto center = page_point(p, 0.f, 0.f);
                draw_nine_slice(folder_panel_bg_id, center.x + home_offset_x, center.y,
                    928.f * view_scale, (emucorev::paf::kHomePageHeight - 32.f) * view_scale,
                    64, 64, 16, 16, {0.5f, 0.5f}, {0.5f, 0.5f}, {1.f, 1.f, 1.f, eb});
                for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                    if (desktop.entry_at(p, s)) continue;
                    const auto sp = slot_view_position(p, s);
                    const float d = 40.f * view_scale;
                    sprites->draw(edit_empty_slot_id, sp.x + home_offset_x - d * .5f, sp.y - d * .5f,
                        d, d, {1.f, 1.f, 1.f, eb});
                }
            }
        }

        // After the lock screen the bubbles fly in from the viewer (home_enter_depth); not seen before they start.
        const auto enter_alpha = [&](int slot) {
            return emucorev::paf::home_enter_depth(slot, home_enter_elapsed) < emucorev::paf::kHomeEnterHidden
                ? home_alpha : 0.f;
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

        const auto arrival = [&](const std::string& id) {
            const auto it = arriving_bubbles.find(id);
            return it == arriving_bubbles.end() ? emucorev::paf::HomeArrival{0.f, 1.f}
                : emucorev::paf::home_arrival(it->second);
        };

        // 2. Render opaque 3D app bubbles (excluding actively dragged or transitioning bubble).
        auto mat_copy = material;
        for (int p = p_min; p <= p_max; ++p) {
            for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                const auto* entry = desktop.entry_at(p, s);
                if (!entry) continue;
                const bool is_folder = entry->kind == emucorev::paf::HomeEntryKind::folder;
                if (!is_folder && entry->catalog_index == exclude_catalog_idx) continue;
                if (edit_drag_active && p == edit_drag_src_page && s == edit_drag_src_slot) continue;
                auto* renderer = is_folder ? &ensure_folder_bubble_renderer(*entry)
                    : ensure_catalog_bubble_renderer(entry->catalog_index);
                if (!renderer) continue;
                const auto arriving = arrival(entry->id);
                const auto pos = emucorev::paf::raise_home_point(
                    entry_screen_position(p, s, entry->id, home_offset_x), arriving.depth);
                float enter_s = 1.f, enter_a = enter_alpha(s);
                removal_params(entry->id, enter_s, enter_a);
                enter_a *= arriving.alpha;
                if (enter_a <= 0.01f) continue;
                const auto& slot_vis = bubble_slots[entry->id];
                const auto params = home_bubble_transform(home_motion_phase,
                    0.f, pos.x, pos.y,
                    slot_vis.float_state.press_scale * enter_s * view_scale * pos.scale
                        * (1.f + bubble_move_left(entry->id)[2])
                        * (is_folder ? pop_scale(entry->id) : 1.f));
                mat_copy[0] = enter_a;
                renderer->draw(params, mat_copy, env_tex);
            }
        }

        // 3a. Focus halo: the genuine shell draws title text above the cursor ring.
        if (home_key_focus && !edit_visual.edit_mode && !edit_visual.folder_open && home_alpha > 0.85f
            && home_enter_elapsed >= emucorev::paf::kHomeEnterSeconds) {
            const auto* focused = desktop.entry_at(home_focus_page, home_focus_slot);
            if (focused && !(focused->kind == emucorev::paf::HomeEntryKind::app
                    && focused->catalog_index == exclude_catalog_idx)
                && home_focus_page >= p_min && home_focus_page <= p_max) {
                const auto fpos = entry_screen_position(
                    home_focus_page, home_focus_slot, focused->id, home_offset_x);
                const float fscale = bubble_slots[focused->id].float_state.press_scale * fpos.scale;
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
                if (edit_drag_active && p == edit_drag_src_page && s == edit_drag_src_slot) continue;
                const auto pos = entry_screen_position(p, s, entry->id, home_offset_x);
                float enter_s = 1.f, enter_a = enter_alpha(s);
                removal_params(entry->id, enter_s, enter_a);
                enter_a *= arrival(entry->id).alpha;
                if (enter_a <= 0.01f) continue;
                const float bx = pos.x;
                const float by = pos.y;
                const std::uint32_t label_id = (entry->kind == emucorev::paf::HomeEntryKind::folder)
                    ? folder_label_images(*entry).first
                    : home_catalog_items[static_cast<std::size_t>(entry->catalog_index)].label_image_id;
                {
                    // Titles stay on the slot while only the bubble sways: two
                    // SceShell frames show the label bbox pixel-identical with
                    // the bubble displaced. Following the sub-pixel sway made
                    // the upscaled 1x text shimmer.
                    const auto slot = slot_view_position(p, s);
                    const auto near = emucorev::paf::raise_home_point({slot.x + home_offset_x, slot.y, 1.f},
                        emucorev::paf::home_enter_depth(s, home_enter_elapsed));
                    const float text_scale = view_scale * near.scale;
                    const auto way = bubble_move_left(entry->id);
                    const float lx = (text_scale == 1.f ? std::round(near.x) : near.x) + way[0];
                    const float ly = near.y + way[1];
                    const std::lock_guard lock_guard(status_mutex);
                    const auto label = host_images.find(label_id);
                    if (label_id && label != host_images.end()) {
                        const float lw = float(label->second.width) * text_scale;
                        sprites->draw(label_id, lx - lw * .5f,
                            ly + 40.f * text_scale, lw, float(label->second.height) * text_scale,
                            {1.f, 1.f, 1.f, enter_a});
                    }
                }
                // A title being downloaded/installed carries the indicator progress bar over its bubble
                // (PROVISIONAL placement, shell_transfers::bubble_bar_rect) until it is installed.
                if (entry->kind == emucorev::paf::HomeEntryKind::app && entry->catalog_index != exclude_catalog_idx) {
                    if (const auto it = transfer_bubble_fraction.find(entry->id); it != transfer_bubble_fraction.end())
                        draw_transfer_bar(shell_transfers::bubble_bar_rect(bx, by), it->second, enter_a);
                }
                // Applications only: a folder has no options on the Vita.
                if (edit_visual.edit_blend > 0.05f && entry->kind == emucorev::paf::HomeEntryKind::app) {
                    float removal_s = 1.f, removal_a = 1.f;
                    removal_params(entry->id, removal_s, removal_a);
                    draw_edit_badge(bx, by, view_scale, edit_visual.edit_blend * home_alpha * removal_a);
                }
            }
        }

        // 5. Render dragged entry on top of other bubbles at cursor position.
        if (edit_drag_active) {
            const auto* dragged = desktop.entry_at(edit_drag_src_page, edit_drag_src_slot);
            if (dragged) {
                auto* r = dragged->kind == emucorev::paf::HomeEntryKind::folder ? &ensure_folder_bubble_renderer(*dragged)
                    : ensure_catalog_bubble_renderer(dragged->catalog_index);
                if (r) {
                    const auto params = home_bubble_transform(home_motion_phase,
                        0.f, edit_drag_x, edit_drag_y, (1.f + kDraggedGrow) * view_scale);
                    mat_copy[0] = 0.92f;
                    r->draw(params, mat_copy, env_tex);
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
            // Back (Done): the same paf-common corner button as the other pages (app_screen.h): a 90x90
            // quarter plane flush with the bottom-left corner (tint 0.16, 0.15, 0.22, 0.8) and the
            // 64x64 arrow offset (-13, -11) from its centre.
            draw_corner_back(home_offset_x - cx0, eb);
            for (int p = p_min; p <= p_max; ++p) {
                const auto tool = [&](std::uint32_t id, float dx, float dy, float w, float h) {
                    const auto c = page_point(p, dx, dy);
                    sprites->draw(id, c.x + home_offset_x - w * .5f * view_scale, c.y - h * .5f * view_scale,
                        w * view_scale, h * view_scale, {1.f, 1.f, 1.f, eb});
                };
                tool(edit_wallpaper_icon_id, kPageBackgroundToolX, kPageBackgroundToolY, 80.f, 60.f);
                if (pages < emucorev::paf::kHomeMaxPages)
                    tool(edit_new_page_icon_id, kNewPageToolX, kNewPageToolY, 100.f, 80.f);
            }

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

    void draw_corner_back(float x, float alpha) {
        if (alpha <= 0.f) return;
        const float y = 544.f + cy0 - 90.f;
        sprites->draw(edit_back_bg_id, x, y, 90.f, 90.f, {0.16f, 0.15f, 0.22f, 0.8f * alpha});
        sprites->draw(corner_button_gloss_id, x, y, 90.f, 90.f, {1.f, 1.f, 1.f, alpha});
        sprites->draw(edit_back_icon_id, x + 45.f - 13.f - 32.f, y + 45.f + 11.f - 32.f, 64.f, 64.f, {1.f, 1.f, 1.f, alpha});
    }

    void draw_folder_overlay() {
        if (!edit_visual.is_folder_visible()) return;
        const auto* folder = desktop.entry_at(
            edit_visual.open_folder_page, edit_visual.open_folder_slot);
        if (!folder || folder->kind != emucorev::paf::HomeEntryKind::folder) return;

        const float t = edit_visual.folder_blend;
        const float scale = edit_view_scale();
        const auto middle = edit_view(480.f, 288.f);
        const auto from_origin = [&](const emucorev::paf::HomeScreenPoint& p) {
            return emucorev::paf::HomeScreenPoint{edit_visual.folder_origin_x + (p.x - edit_visual.folder_origin_x) * t,
                edit_visual.folder_origin_y + (p.y - edit_visual.folder_origin_y) * t};
        };

        sprites_begin();
        draw_folder_ring(middle.x, middle.y, (0.5f + 0.5f * t) * scale, t);

        if (t > 0.25f) {
            const float inner_a = std::clamp((t - 0.25f) / 0.75f, 0.f, 1.f);
            draw_corner_back(-cx0, inner_a);
            const std::uint32_t name_id = folder_editing ? folder_edit_text_image_id : folder_label_images(*folder).second;
            float tw = 0.f, th = 0.f;
            {
                const std::lock_guard lock_guard(status_mutex);
                if (const auto it = host_images.find(name_id); name_id && it != host_images.end()) {
                    tw = float(it->second.width);
                    th = float(it->second.height);
                }
            }
            if (edit_visual.edit_mode || folder_editing) {
                // The text_box (style 2b95f04f): plate 35e0295d, 500 x 52, caret 2 x 35 (real Vita). PROVISIONAL: the
                // caret blink (0.5 s).
                const auto field = edit_view(480.f, kFolderFieldY);
                const float field_a = inner_a * edit_visual.edit_blend;
                draw_nine_slice(0x35e0295du, field.x, field.y, 500.f, 52.f, 56, 56, 0, 0,
                    {0.5f, 0.5f}, {0.5f, 0.5f}, {1.f, 1.f, 1.f, field_a}, scale);
                if (tw > 0.f)
                    sprites->draw(name_id, field.x - tw * .5f * scale, field.y - th * .5f * scale, tw * scale, th * scale,
                        {1.f, 1.f, 1.f, field_a});
                if (folder_editing && std::fmod(folder_caret_t, 1.f) < 0.5f)
                    sprites->draw(0, std::round(field.x + std::max(0.f, tw * .5f - kFolderNamePad) * scale),
                        field.y - 17.5f * scale, 2.f, 35.f * scale, {140.f / 255.f, 247.f / 255.f, 0.f, field_a});
            } else if (tw > 0.f) {
                sprites->draw(name_id, std::round(480.f - tw * .5f), std::round(kFolderNameY - th * .5f), tw, th,
                    {1.f, 1.f, 1.f, inner_a});
            }
        }

        if (t > 0.18f) {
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
                const auto [mx, my] = from_origin(folder_member_point(m));
                const float press = (m == folder_touch_idx) ? 0.93f : 1.0f;
                const bool lifted = folder_drag_active && m == folder_touch_idx;
                const auto params = home_bubble_transform(home_motion_phase,
                    0.f, lifted ? folder_drag_x : mx, lifted ? folder_drag_y : my,
                    (lifted ? 1.12f : (0.4f + (kFolderBubbleScale - 0.4f) * t) * press) * scale, 0.f, 0.f, true);
                renderer->draw(params, mat_copy, env_tex);
            }
            if (home_key_focus && t > 0.55f && folder_focus_idx >= 0 && folder_focus_idx < n) {
                const auto sp = folder_member_point(folder_focus_idx);
                if (focus_cursor && focus_ring_tex) {
                    focus_cursor->draw(focus_ring_tex, sp.x + cx0, sp.y + cy0,
                        emucorev::paf::kHomeFocusRingSize * kFolderBubbleScale * scale, home_focus_pulse,
                        std::uint32_t(cw), std::uint32_t(ch));
                }
            }
            sprites_begin();
            for (int m = n; m < emucorev::paf::kHomeSlotsPerPage && edit_visual.edit_blend > 0.01f; ++m) {
                const auto sp = from_origin(folder_member_point(m));
                const float d = 40.f * scale;
                sprites->draw(edit_empty_slot_id, sp.x - d * .5f, sp.y - d * .5f, d, d,
                    {1.f, 1.f, 1.f, member_a * edit_visual.edit_blend});
            }
            for (int m = 0; m < n; ++m) {
                const int cat_idx = folder->members[static_cast<std::size_t>(m)];
                const std::uint32_t lid =
                    home_catalog_items[static_cast<std::size_t>(cat_idx)].label_image_id;
                const auto [mx, my] = from_origin(folder_member_point(m));
                const std::lock_guard lock_guard(status_mutex);
                const auto label = host_images.find(lid);
                if (lid && label != host_images.end()) {
                    const float lw = float(label->second.width) * scale;
                    sprites->draw(lid, mx - lw * .5f, my + 35.f * scale, lw, float(label->second.height) * scale,
                        {1.f, 1.f, 1.f, member_a});
                }
                if (edit_visual.edit_blend > 0.05f && !(folder_drag_active && m == folder_touch_idx)) {
                    // The '...' badge of an application in edit mode, as on Home.
                    draw_edit_badge(mx - 5.9f * scale, my, scale, edit_visual.edit_blend * member_a);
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
            const auto label_width = [&](std::uint32_t id) {
                const auto label = host_images.find(id);
                return label == host_images.end() ? 136.f : std::clamp(float(label->second.width), 136.f, 260.f);
            };
            copy.continue_label_width = label_width(gate_continue_label_id);
            copy.gate_label_width = control_spec.size_x = label_width(copy.gate_start_label_id);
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
            control_spec.size_x = copy.continue_label_width;
            copy.continue_control_quads = emucorev::paf::build_plane_div_screen_quads(
                control_spec, gcx, gcy + 54.f);

            auto& slot = cached_livearea_snapshots[title_id];
            slot = std::move(copy);
            return &slot;
        }
    }

    void render_livearea_sheet_to_fbo(const emucorev::paf::LiveAreaTab& tab,
        float gate_alpha, float glow_intro, float frames_alpha, float frames_scale) {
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
            // The buttons along the top come in with the gate, the other pictures after them, each growing on its place.
            for (const auto& frame : page->frames)
                if (is_top_button(frame.rect)) draw_layer(frame.image_id, frame.rect, {1.f, 1.f, 1.f, gate_alpha});
            if (frames_alpha > 0.005f) {
                const auto grown = [&](const ScreenRect& r, const ScreenRect& around) {
                    const float mx = around[0] + around[2] * .5f, my = around[1] + around[3] * .5f;
                    return ScreenRect{mx + (r[0] - mx) * frames_scale, my + (r[1] - my) * frames_scale,
                        r[2] * frames_scale, r[3] * frames_scale};
                };
                for (const auto& frame : page->frames) {
                    if (is_top_button(frame.rect)) continue;
                    draw_layer(frame.image_id, frames_scale == 1.f ? frame.rect : grown(frame.rect, frame.rect),
                        {1.f, 1.f, 1.f, frames_alpha});
                }
                for (const auto& text : page->texts) {
                    const float inv = 1.f / 255.f;
                    const std::array<float, 4> tint{
                        float((text.color >> 16) & 0xff) * inv,
                        float((text.color >> 8) & 0xff) * inv,
                        float(text.color & 0xff) * inv,
                        float((text.color >> 24) & 0xff) * inv * frames_alpha};
                    if (frames_scale == 1.f) { draw_layer(text.image_id, text.rect, tint); continue; }
                    // A text grows with the picture it lies on.
                    const float tx = text.rect[0] + text.rect[2] * .5f, ty = text.rect[1] + text.rect[3] * .5f;
                    const ScreenRect* around = &text.rect;
                    for (const auto& frame : page->frames)
                        if (const auto& r = frame.rect; tx >= r[0] && tx <= r[0] + r[2] && ty >= r[1] && ty <= r[1] + r[3])
                            around = &r;
                    draw_layer(text.image_id, grown(text.rect, *around), tint);
                }
            }
            if (gate_alpha > 0.005f) {
                // A running application shows its own screen on the gate, and "Continue" (real Vita).
                const bool running = app_screen.suspended() && app_screen.app() == tab.title_id;
                if (running) {
                    draw_layer(running_picture_id, page->gate_rect, {1.f, 1.f, 1.f, gate_alpha});
                } else if (page->gate_id) {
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
                for (const auto& quad : running ? page->continue_control_quads : page->gate_control_quads) {
                    sprites->draw_patch(ctrl_id, quad.x, quad.y, quad.width, quad.height,
                        quad.u, quad.v, quad.uv_width, quad.uv_height, {1.f, 1.f, 1.f, gate_alpha});
                }
                if (const auto label_id = running ? gate_continue_label_id : page->gate_start_label_id) {
                    const auto& g = page->gate_rect;
                    const float lw = running ? page->continue_label_width : page->gate_label_width;
                    const float lx = shift_x(g[0] + g[2] * 0.5f) - lw * .5f;
                    const float ly = shift_y(g[1] + g[3] * 0.5f) + 54.f - 18.f;
                    sprites->draw(label_id, lx, ly, lw, 36.f,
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
        // What the finger or the keys are on, other than the gate.
        if (page && frames_alpha > .99f) {
            if (const int i = livearea_marked(tab.title_id, *page); i > 0) {
                const auto& r = page->targets[std::size_t(i)].rect;
                const bool key = livearea_pressed != i;
                if (is_page_button(page->targets[std::size_t(i)])) {
                    sprites->set_additive_blend(true);
                    // PROVISIONAL: the colour of the key focus on a button.
                    draw_layer(livearea_button_glow_id, r, key ? std::array<float, 4>{0.f, .75f, 1.f, focus_alpha()}
                        : std::array<float, 4>{1.f, 1.f, 1.f, 1.f});
                    sprites->set_additive_blend(false);
                } else if (key) draw_tile_focus({shift_x(r[0]), shift_y(r[1]), r[2], r[3]}, focus_alpha());
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glViewport(0, 0, target_w, target_h);
    }

    // The targets of a page: 0 is the gate, the buttons at its upper edge (BundledImages TARGET_*) and the items follow.
    static constexpr std::uint32_t livearea_button_glow_id = 0x1ed8a12du;
    int livearea_pressed = 0, livearea_focus = 0;
    float livearea_focus_time = 0.f;
    std::string livearea_focus_title;
    static bool is_page_button(const LiveAreaTarget& t) { return t.id.starts_with("shell:"); }
    float focus_alpha() const noexcept { return shell_focus::pulse(livearea_focus_time); }
    // The target to mark on the page of a title, 0 for none (the gate has its own glow).
    int livearea_marked(const std::string& title, const LiveAreaSnapshot& page) const {
        const int active = livearea_deck.active_tab_index();
        if (active < 0 || livearea_deck.tabs()[std::size_t(active)].title_id != title) return 0;
        const int i = livearea_pressed > 0 ? livearea_pressed
            : home_key_focus && livearea_focus_title == title ? livearea_focus : 0;
        return i < int(page.targets.size()) ? i : 0;
    }
    // Moves the key focus to the nearest target in a direction; false when there is none.
    bool move_livearea_focus(const LiveAreaSnapshot& page, int dx, int dy) {
        if (std::exchange(livearea_focus_title, page.title_id) != page.title_id) livearea_focus = 0;
        if (livearea_focus >= int(page.targets.size())) livearea_focus = 0;
        const auto middle = [&](int i) {
            const auto& r = page.targets[std::size_t(i)].rect;
            return std::array<float, 2>{r[0] + r[2] * .5f, r[1] + r[3] * .5f};
        };
        const auto from = middle(livearea_focus);
        int best = -1;
        float best_cost = 0.f;
        for (int i = 0; i < int(page.targets.size()); ++i) {
            const auto to = middle(i);
            const float ahead = (to[0] - from[0]) * float(dx) + (to[1] - from[1]) * float(dy);
            const float aside = std::abs((to[0] - from[0]) * float(dy) + (to[1] - from[1]) * float(dx));
            if (i == livearea_focus || ahead < 20.f || (dx && aside > 60.f)) continue;
            const float cost = ahead + aside * 2.f;
            if (best < 0 || cost < best_cost) { best = i; best_cost = cost; }
        }
        if (best < 0) return false;
        livearea_focus = best;
        emit_ui_sound(sound_focus);
        return true;
    }
    // The buttons begin a little above the page they hang from.
    static bool is_top_button(const ScreenRect& r) { return r[1] >= 32.f && r[1] < emucorev::paf::kLiveAreaSheetTop; }
    void draw_page_button_tops(const LiveAreaSnapshot& page, float alpha, float page_scale) {
        sprites->begin(cw, ch);
        sprites->set_origin(cx0, cy0);
        for (std::size_t i = 0; i < page.frames.size(); ++i) {
            const auto& r = page.frames[i].rect;
            const float above = emucorev::paf::kLiveAreaSheetTop - r[1];
            if (!is_top_button(r) || above >= r[3]) continue;
            // With the page while it grows out of the middle (480, 294).
            sprites->draw_patch(page.frames[i].image_id, 480.f + (r[0] - 480.f) * page_scale,
                294.f + (r[1] - 294.f) * page_scale + livearea_shift_y(), r[2] * page_scale, above * page_scale,
                0.f, 0.f, 1.f, above / r[3], {1.f, 1.f, 1.f, alpha});
        }
    }

    // index: where the page stands in the index of open pages, null in the pager.
    void draw_livearea_tab(int tab_index, const emucorev::paf::PageIndexPose* index = nullptr) {
        if (!livearea_pageturn || (!index && !livearea_deck.is_tab_visible(tab_index))) return;
        const bool is_opening_tab = (tab_index == 0) && livearea_deck.is_open_anim_active();
        if (is_opening_tab && !livearea_deck.is_opening_sheet_visible()) return;
        ensure_exp_texture();
        if (!lock_exp) return;

        const auto& tab = livearea_deck.tabs()[static_cast<std::size_t>(tab_index)];
        const float content = index ? page_index.content_alpha() : 1.f;
        const float gate_a = is_opening_tab ? livearea_deck.sheet_gate_alpha() : content;
        const float glow_a = is_opening_tab ? livearea_deck.sheet_gate_glow_intro() : 1.f;
        const float frames_a = is_opening_tab ? livearea_deck.sheet_frames_alpha() : content;
        render_livearea_sheet_to_fbo(tab, gate_a, glow_a, frames_a, is_opening_tab ? livearea_deck.sheet_frames_scale() : 1.f);

        const auto fold_pt = (tab.peel_state == emucorev::paf::LiveAreaPeelState::rest && !tab.is_dragging)
            ? livearea_deck.effective_fold_point(tab_index) : tab.fold_point;
        const auto aspect = emucorev::paf::page_turn_normalized_aspect(emucorev::paf::kLiveAreaSheetSize);
        const auto shape = emucorev::paf::page_turn_fold_shape(fold_pt, aspect);
        emucorev::paf::page_turn_mesh(shape, livearea_mesh);
        livearea_pageturn->upload_mesh(livearea_mesh);

        const float offset_x = livearea_deck.tab_offset_x(tab_index) * pager_scale();
        const float yaw = index ? index->yaw : livearea_deck.tab_yaw_rad(tab_index);
        const float slide_frac = std::min(std::abs(offset_x) / preview_width, 1.f);
        const float depth_arc = -85.f * std::sin(slide_frac * 1.5707963f);

        emucorev::paf::PageTurnPose pose{};
        pose.position = {
            emucorev::paf::kLiveAreaSheetPosition.x + offset_x,
            emucorev::paf::kLiveAreaSheetPosition.y - livearea_shift_y(),
            tab.exit_z + depth_arc,
        };
        if (index) {
            // The left edge is where the index wants it; the page turns away from there.
            const float half = emucorev::paf::kLiveAreaSheetSize.x * .5f;
            pose.position[0] = (index->left - 480.f) / index->scale + half * std::cos(yaw);
            pose.position[2] = tab.exit_z + preview_width * (1.f - 1.f / index->scale) - half * std::sin(yaw);
        }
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
        if (!index && gate_a > .005f && std::abs(offset_x) < .5f && std::abs(yaw) < .001f && !tab.is_dragging
            && tab.peel_state == emucorev::paf::LiveAreaPeelState::rest)
            if (const auto* page = ensure_livearea_snapshot(tab.title_id)) draw_page_button_tops(*page, gate_a, s);
    }

    // The pale sheet of a free place: brightest at its left edge, with a light line along the left and the upper edge.
    void draw_index_sheet(const emucorev::paf::PageIndexPose& at) {
        if (!index_sheet_ready) {
            constexpr int w = 256;
            std::vector<std::uint8_t> pixels(w * 4, 255);
            for (int x = 0; x < w; ++x) {
                const float px = (float(x) + .5f) * emucorev::paf::kLiveAreaSheetSize.x / float(w);
                const float a = px < 47.f ? .60f - .25f * px / 47.f : .35f - .02f * (px - 47.f) / 100.f;
                pixels[std::size_t(x) * 4 + 3] = std::uint8_t(a * 255.f + .5f);
            }
            sprites->upload(index_sheet_image_id, w, 1, pixels);
            index_sheet_ready = true;
        }
        const float half = emucorev::paf::kLiveAreaSheetSize.y * .5f;
        const float middle = 272.f - emucorev::paf::kLiveAreaSheetPosition.y;
        const auto part = [&](std::uint32_t id, float x0, float y0, float x1, float y1, float alpha) {
            std::array<std::array<float, 2>, 4> position{};
            std::array<float, 4> distance{};
            const float corner[4][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
            for (std::size_t i = 0; i < 4; ++i) {
                const float z = preview_width * (1.f - 1.f / at.scale) - corner[i][0] * std::sin(at.yaw);
                const float seen = preview_width / (preview_width - z);
                const float x = (at.left - 480.f) / at.scale + corner[i][0] * std::cos(at.yaw);
                position[i] = {480.f + x * seen, 272.f + (middle - 272.f - half + corner[i][1]) * seen + livearea_shift_y()};
                distance[i] = 1.f / seen;
            }
            constexpr std::array<std::array<float, 2>, 4> uv{{{0.f, 0.f}, {1.f, 0.f}, {0.f, 1.f}, {1.f, 1.f}}};
            sprites->draw_quad(id, position, uv, {1.f, 1.f, 1.f, alpha}, distance);
        };
        const float w = emucorev::paf::kLiveAreaSheetSize.x, h = half * 2.f;
        part(index_sheet_image_id, 0.f, 0.f, w, h, 1.f);
        part(0, 0.f, 0.f, w, 1.2f, .27f);
        part(0, 0.f, 1.2f, 1.f, h, .27f);
    }
    bool index_sheet_ready = false;
    std::uint32_t index_image(int tab_index) const {
        const int item = livearea_deck.tabs()[std::size_t(tab_index)].catalog_index;
        if (item < 0 || std::size_t(item) >= home_catalog_items.size()) return 0;
        return index_image_base + 2u * (home_catalog_items[std::size_t(item)].icon_image_id - home_icon_image_min);
    }
    // Icon, vertical title and focus of a place; they stay flat and keep their size.
    void draw_index_label(int slot, float left, std::uint32_t icon, float icon_size, std::uint32_t title) {
        using emucorev::paf::PageIndex;
        const float a = page_index.label_alpha();
        const float x = left + PageIndex::kIconCentreX, y = PageIndex::kIconCentreY + livearea_shift_y();
        if (a <= .005f || x < -cx0 - 80.f || x > 960.f + cx0 + 80.f) return;
        sprites->draw(icon, x - icon_size * .5f, y - icon_size * .5f, icon_size, icon_size, {1.f, 1.f, 1.f, a});
        // A quarter turn to the right: the first line stands at the right, both run downwards.
        constexpr float w = 226.f, h = 84.f;
        const float top = PageIndex::kTitleTop - 2.f + livearea_shift_y(), right = x + h * .5f;
        sprites->draw_quad(title, {{{right, top}, {right, top + w}, {right - h, top}, {right - h, top + w}}},
            {{{0.f, 0.f}, {1.f, 0.f}, {0.f, 1.f}, {1.f, 1.f}}}, {1.f, 1.f, 1.f, a});
        if (page_index.is_open() && page_index.raised() == slot) {
            draw_index_focus(x, y, .8f + .2f * std::sin(home_focus_pulse));
        }
    }
    // Focus of a place: a cyan ring around the icon and a glow over it. The profile by the distance from the
    // middle was measured on a PS Vita over a green, a red and a white icon: out = background * (1 - shade) + light.
    void draw_index_focus(float x, float y, float strength) {
        constexpr float reach = 54.f;
        if (!index_ring_ready) {
            struct Step { float at, shade, green, blue; };
            constexpr Step steps[]{{0.f, 0.f, 40.f, 62.f}, {18.f, 0.f, 40.f, 62.f}, {20.f, 0.f, 41.f, 64.f}, {22.f, 0.f, 47.f, 70.f},
                {24.f, 0.f, 53.f, 76.f}, {26.f, 0.f, 58.f, 81.f}, {28.f, 0.f, 65.f, 87.f}, {30.f, .01f, 69.f, 94.f},
                {32.f, .02f, 78.f, 105.f}, {33.f, .04f, 84.f, 114.f}, {34.f, .08f, 95.f, 128.f}, {35.f, .14f, 113.f, 152.f},
                {36.f, .24f, 146.f, 206.f}, {37.f, .38f, 205.f, 245.f}, {38.f, .47f, 210.f, 250.f}, {39.f, .48f, 192.f, 243.f},
                {40.f, .49f, 184.f, 244.f}, {41.f, .49f, 201.f, 244.f}, {42.f, .47f, 205.f, 244.f}, {43.f, .35f, 150.f, 195.f},
                {44.f, .20f, 62.f, 81.f}, {45.f, .11f, 28.f, 36.f}, {46.f, .06f, 16.f, 20.f}, {47.f, .04f, 10.f, 12.f},
                {48.f, .02f, 6.f, 9.f}, {50.f, .01f, 2.f, 3.f}, {52.f, 0.f, 0.f, 0.f}, {90.f, 0.f, 0.f, 0.f}};
            constexpr int size = 216;
            std::vector<std::uint8_t> shade(size * size * 4, 0), light(size * size * 4, 255);
            for (int py = 0; py < size; ++py) for (int px = 0; px < size; ++px) {
                const float scale = 2.f * reach / float(size);
                const float d = std::hypot((float(px) + .5f) * scale - reach, (float(py) + .5f) * scale - reach);
                std::size_t i = 1;
                while (i + 1 < std::size(steps) && steps[i].at < d) ++i;
                const auto &a = steps[i - 1], &b = steps[i];
                const float t = std::clamp((d - a.at) / (b.at - a.at), 0.f, 1.f);
                const auto value = [t](float from, float to) { return std::uint8_t(from + (to - from) * t + .5f); };
                const std::size_t at = std::size_t(py * size + px) * 4;
                shade[at + 3] = value(a.shade * 255.f, b.shade * 255.f);
                light[at] = 0;
                light[at + 1] = value(a.green, b.green);
                light[at + 2] = value(a.blue, b.blue);
            }
            sprites->upload(index_ring_shade_id, size, size, shade);
            sprites->upload(index_ring_light_id, size, size, light);
            index_ring_ready = true;
        }
        const float a = page_index.label_alpha() * strength;
        sprites->draw(index_ring_shade_id, x - reach, y - reach, 2.f * reach, 2.f * reach, {1.f, 1.f, 1.f, a});
        sprites->set_additive_blend(true);
        sprites->draw(index_ring_light_id, x - reach, y - reach, 2.f * reach, 2.f * reach, {1.f, 1.f, 1.f, a});
        sprites->set_additive_blend(false);
    }
    bool index_ring_ready = false;
    void draw_page_index() {
        using emucorev::paf::PageIndex;
        const float pager = livearea_deck.pager_position();
        if (pager < .5f) draw_home_bubbles(0.f, page_index.content_alpha());
        sprites_begin();
        draw_index_label(0, page_index.pose(0, pager).left, status_home_icon_id, 80.f, index_home_title_id);
        for (int slot = 1; slot < PageIndex::kSlots; ++slot) {
            const auto at = page_index.pose(slot, pager);
            if (at.left > 960.f + cx0 || at.left < -cx0 - emucorev::paf::kLiveAreaSheetSize.x) continue;
            if (slot > livearea_deck.tab_count()) {
                sprites_begin();
                draw_index_sheet(at);
                continue;
            }
            draw_livearea_tab(slot - 1, &at);
            sprites_begin();
            const auto image = index_image(slot - 1);
            // The disc fills 73.5 of the 78 px of the mask.
            draw_index_label(slot, at.left, image, PageIndex::kIconSize * 78.f / 73.5f, image + 1u);
        }
    }
    void open_page_index() {
        page_index.open();
        emit_ui_sound(sound_page_scroll);
    }
    // Turns to a page: 0 Home, n the n-th LiveArea.
    void choose_index_page(int slot) {
        if (slot < 0 || slot > livearea_deck.tab_count()) return;
        page_index.raise(slot);
        livearea_deck.jump_to(slot);
        page_index.close();
        emit_ui_sound(sound_page_scroll);
    }
    int32_t handle_index_key(int key) {
        const int step = key == AKEYCODE_DPAD_RIGHT || key == AKEYCODE_BUTTON_R1 ? 1
            : key == AKEYCODE_DPAD_LEFT || key == AKEYCODE_BUTTON_L1 ? -1 : 0;
        if (step) {
            const int from = page_index.raised();
            const int to = from < 0 ? livearea_deck.active_tab_index() + 1
                : std::clamp(from + step, 0, livearea_deck.tab_count());
            if (to != from) { page_index.raise(to); emit_ui_sound(sound_focus); }
        } else if (key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER || key == AKEYCODE_DPAD_CENTER) {
            choose_index_page(page_index.raised());
        } else if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) {
            // Nothing happens here on a Vita; ours goes back to the page it came from.
            choose_index_page(livearea_deck.active_tab_index() + 1);
        }
        return 1;
    }
    int32_t handle_index_touch(int action, float px) {
        if (!page_index.is_open()) return 1;
        const int slot = page_index.slot_at(px, livearea_deck.tab_count() + 1);
        if (action == AMOTION_EVENT_ACTION_DOWN) { index_touch = slot; page_index.raise(slot); }
        else if (action == AMOTION_EVENT_ACTION_MOVE && index_touch >= 0 && slot != index_touch) {
            index_touch = -1;
            page_index.raise(-1);
        } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            const int chosen = std::exchange(index_touch, -1);
            if (action == AMOTION_EVENT_ACTION_UP) choose_index_page(chosen);
            else page_index.raise(-1);
        }
        return 1;
    }
    int index_touch = -1;

    void draw_livearea_and_home_composition() {
        if (page_index.active()) { draw_page_index(); return; }
        const bool opening_bubble = livearea_deck.is_open_anim_active();
        const int exclude_cat = opening_bubble ? livearea_deck.open_bubble_catalog_index() : -1;
        // The pressed bubble turns and comes nearer: behind the leaving Home at first, over the growing page later.
        const auto draw_opening_bubble = [&] {
            if (!livearea_deck.is_open_bubble_visible()) return;
            auto* renderer = ensure_catalog_bubble_renderer(livearea_deck.open_bubble_catalog_index());
            if (!renderer) return;
            if (bubble_env) bubble_env->capture(color);
            const std::uint32_t env_tex = bubble_env ? bubble_env->texture() : 0u;
            const auto bpos = livearea_deck.open_bubble_pos();
            const auto params = home_bubble_transform(home_motion_phase, 0.f, bpos.x, bpos.y,
                livearea_deck.open_bubble_scale(), livearea_deck.open_bubble_spin_y_rad(), 0.f);
            auto mat_copy = material;
            mat_copy[0] = livearea_deck.open_bubble_alpha();
            renderer->draw(params, mat_copy, env_tex);
        };
        const bool home_leaves = livearea_deck.is_home_visible();
        if (home_leaves) {
            draw_opening_bubble();
            draw_home_bubbles(livearea_deck.home_offset_x() * pager_scale(), 1.f, exclude_cat);
        }
        for (int i = livearea_deck.tab_count() - 1; i >= 0; --i) {
            if (i != livearea_deck.active_tab_index()) draw_livearea_tab(i);
        }
        if (livearea_deck.active_tab_index() >= 0) {
            draw_livearea_tab(livearea_deck.active_tab_index());
        }
        if (!home_leaves) draw_opening_bubble();
        draw_folder_overlay();
        if (!edit_visual.edit_mode && !edit_visual.is_folder_visible()) {
            sprites_begin();
            if (livearea_deck.pager_position() > 0.25f) {
                sprites->draw(topmenu_arrow_left_id, edge_left(), 258.f + livearea_arrow_shift_y(), 60.f, 60.f,
                    {1.f, 1.f, 1.f, livearea_deck.open_arrow_alpha()});
            }
            if (livearea_deck.tab_count() > 0
                && livearea_deck.pager_position() < static_cast<float>(livearea_deck.tab_count()) - 0.25f) {
                sprites->draw(topmenu_arrow_right_id, edge_right() - 60.f, 258.f + livearea_arrow_shift_y(), 60.f, 60.f,
                    {1.f, 1.f, 1.f, livearea_deck.open_arrow_alpha()});
            }
        }
    }

    bool notification_orb_hit(float px, float py) const {
        if (edit_visual.edit_mode || edit_visual.is_folder_visible()) return false;
        return py - canvas_top() < 64.f * orb_scale && px > 960.f + cx0 - 84.f * orb_scale;
    }

    // Geometry measured on a real Vita frame: balloon body 85.5 px tall from y=57, text centred with
    // 28 px padding, tail tip at (orb right edge - 55.7, 60). Texture fec9dfd8 is 90x94:
    // body columns 7..49, tail in columns 30..90 / rows 0..58.
    // Draws the balloon with its tail under the orb; returns its left edge. The body starts 7 px
    // right of it and 4 px below the top (57 on the canvas), tex_h includes the 10 px shadow.
    static constexpr float kNotifTipInset = 55.7f;
    float draw_notification_balloon(float body_w, float tex_h, const std::array<float, 4>& tint) {
        const float tex_w = body_w + 48.f;
        const float tip_x = 960.f + cx0 - kNotifTipInset * orb_scale;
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

    // Where the transfer list (or the cancel question) sits inside the balloon body.
    struct NotifListGeometry { float list_x = 0.f, list_y = 0.f, content_h = 0.f, width = 0.f; };
    float notif_reserved() const { return notif_clearable() ? shell_transfers::kClearAreaHeight : 0.f; }
    NotifListGeometry notif_list_geometry() const {
        using namespace shell_transfers;
        const bool list = notif_confirm_key.empty();
        const float content_h = list ? viewport_height(transfers.size(), notif_reserved()) : confirm_height();
        const float width = list ? kListWidth : kConfirmWidth;
        const float tex_w = width + 2.f * kListPadX + 48.f;
        const float left = 960.f + cx0 - kNotifTipInset * orb_scale + 6.f - tex_w;
        return {left + 7.f + kListPadX, canvas_top() + 57.f + kListPadY, content_h, width};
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

    // Button plate (Yes / No, Clear All): style a04d2130 (bg e1e2f764 3x3 div 0.48; glow a753c6d6 3x3 div 0.4,
    // additive, while pressed).
    void draw_notif_plate(const shell_transfers::Rect& r, bool pressed, float b) {
        const float div_bg = std::bit_cast<float>(0x3ef5c28fu);   // 0.479999989
        draw_nine_slice(notif_entry_bg_id, r.x + r.w * .5f, r.y + r.h * .5f, r.w, r.h, 32, 32, 0, 0,
            {div_bg, div_bg}, {div_bg, div_bg}, {1.f, 1.f, 1.f, b});
        if (pressed) draw_notif_glow(r, b);
    }
    void draw_notif_glow(const shell_transfers::Rect& r, float b) {
        const float div_glow = std::bit_cast<float>(0x3ecccccdu); // 0.400000006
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
        draw_notification_balloon(g.width + 2.f * kListPadX,
            g.content_h + 2.f * kListPadY + 18.f + (clear_visible ? kClearAreaHeight : 0.f), tint);
        if (!notif_confirm_key.empty()) {
            draw_host_image_centered(transfer_confirm_text_id, g.list_x, g.list_y, kConfirmWidth, kConfirmMessageHeight, tint);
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
        sprites->draw(0, g.list_x, g.list_y, kListWidth, g.content_h, {.639f, .639f, .639f, b});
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
            const bool fresh = transfers_fresh.contains(t.key);
            sprites->draw(notif_row_ids[fresh][select_action(t) != Action::none], x, y - 1.f, kListWidth, kEntryHeight + 2.f, card_tint);
            if (notif_press_entry == static_cast<int>(i)) draw_notif_glow({x, y, kListWidth, kEntryHeight}, b * alpha);
            const auto icon = icon_rect(x, y);
            sprites->draw(transfer_icon(t), icon.x, icon.y, icon.w, icon.h, card_tint);
            const auto text = text_rect(x, y);
            if (t.text_image_id) sprites->draw(t.text_image_id, text.x, text.y, text.w, text.h, card_tint);
            if (shows_bar(t.phase)) draw_transfer_bar(bar_rect(x, y), t.fraction, b * alpha);
        }
        glDisable(GL_SCISSOR_TEST);
        const float div_frame = std::bit_cast<float>(0x3ef5c28fu); // 0.479999989
        draw_nine_slice(notif_list_frame_id, g.list_x + kListWidth * .5f, g.list_y + g.content_h * .5f, kListWidth + 2.f, g.content_h + 2.f,
            30, 66, 0, 0, {div_frame, div_frame}, {div_frame, div_frame}, tint);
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
        const float t = home_dialog.anim_t;
        if (home_full_page()) {
            DialogVisual v;
            const float k = std::clamp(t / kInfoFadeSeconds, 0.f, 1.f);
            if (!home_dialog.open && t >= kInfoFadeSeconds) return std::nullopt;
            v.alpha = v.content = home_dialog.open ? k : 1.f - k;
            return v;
        }
        return dialog_visual(home_dialog.open, t);
    }
    static std::optional<DialogVisual> dialog_visual(bool open, float t) {
        using emucorev::paf::AnimationCurve;
        using emucorev::paf::evaluate_curve;
        DialogVisual v;
        if (open) {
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
        if (home_full_page()) {
            if (home_info_page()) draw_home_info_page(b * visual->content);
            else draw_home_background_page(b * visual->content);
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
            {div, div}, {div, div}, help_window() ? std::array<float, 4>{205.f / 255.f, 204.f / 255.f, 210.f / 255.f, b}
                : std::array<float, 4>{dialog_fill_color[0], dialog_fill_color[1], dialog_fill_color[2], b});
        if (help_window()) {
            draw_host_image_centered(home_dialog_icon_id, box.x, box.y, box.w, kHelpTitleH, tint);
            draw_home_page_back(b);
        }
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
        if (text_entry()) draw_text_entry(b * visual->content);
        if (home_dialog.buttons == 0 && !help_window()) {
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

    // The field of a text_entry dialog, drawn as the one of an open folder's name.
    void draw_text_entry(float a) {
        const auto field = text_entry_field();
        const float cx = field.x + field.w * .5f, cy = field.y + field.h * .5f;
        draw_nine_slice(0x35e0295du, cx, cy, field.w, field.h, 56, 56, 0, 0, {0.5f, 0.5f}, {0.5f, 0.5f}, {1.f, 1.f, 1.f, a});
        float tw = 0.f, th = 0.f;
        {
            const std::lock_guard lock_guard(status_mutex);
            if (const auto it = host_images.find(folder_edit_text_image_id); it != host_images.end()) {
                tw = float(it->second.width);
                th = float(it->second.height);
            }
        }
        if (tw > 0.f) sprites->draw(folder_edit_text_image_id, std::round(cx - tw * .5f), std::round(cy - th * .5f), tw, th, {1.f, 1.f, 1.f, a});
        if (std::fmod(folder_caret_t, 1.f) < 0.5f)
            sprites->draw(0, std::round(cx + std::max(0.f, tw * .5f - kFolderNamePad)), cy - 17.5f, 2.f, 35.f,
                {140.f / 255.f, 247.f / 255.f, 0.f, a});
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
        draw_home_page_back(a);
    }

    // The X of a whole page: texture 60x60 at its own size around the 46x46 widget (real Vita).
    void draw_home_page_back(float a) {
        const auto back = home_info_back();
        const float x = back.x + (back.w - 60.f) * .5f, y = back.y + (back.h - 60.f) * .5f;
        sprites->draw(0x11c027f5u, x, y, 60.f, 60.f, {1.f, 1.f, 1.f, a});
        if (home_dialog.press == 0 || (home_info_page() && home_dialog.key_focus && home_dialog.focus == 0)) {
            sprites->set_additive_blend(true);
            sprites->draw(0xf5b88e4au, x, y, 60.f, 60.f, {1.f, 1.f, 1.f, a});
            sprites->set_additive_blend(false);
        }
    }

    // paf vertical scroll bar: base 6ec95ce2 and knob 447350aa (8x14, round caps of 7 px).
    void draw_scroll_bar(float x, float top, float height, float view, float total, float scroll, float a) {
        if (a <= 0.f || total <= view) return;
        const auto part = [&](std::uint32_t id, float y, float h) {
            sprites->draw_patch(id, x, y, 8.f, 7.f, 0.f, 0.f, 1.f, .49f, {1.f, 1.f, 1.f, a});
            sprites->draw_patch(id, x, y + 7.f, 8.f, h - 14.f, 0.f, .49f, 1.f, .02f, {1.f, 1.f, 1.f, a});
            sprites->draw_patch(id, x, y + h - 7.f, 8.f, 7.f, 0.f, .51f, 1.f, .49f, {1.f, 1.f, 1.f, a});
        };
        part(0x6ec95ce2u, top, height);
        const float knob = std::max(28.f, std::round(height * view / total));
        part(0x447350aau, top + (height - knob) * std::clamp(scroll / (total - view), 0.f, 1.f), knob);
    }

    void draw_home_background_page(float a) {
        const auto rgb = [a](std::uint32_t c) {
            return std::array<float, 4>{float(c >> 16 & 255u) / 255.f, float(c >> 8 & 255u) / 255.f, float(c & 255u) / 255.f, a};
        };
        const std::array<float, 4> white{1.f, 1.f, 1.f, a};
        sprites->draw(0, -cx0, -cy0, cw, ch, {0.f, 0.f, 0.f, .7f * a});
        draw_host_image_centered(home_dialog_content_id, 110.f, 60.f, 740.f, 40.f, white);
        sprites->draw(0, 110.f, 111.f, 740.f, 1.f, {1.f, 1.f, 1.f, .36f * a});
        std::uint32_t theme_image = 0;
        {
            const std::lock_guard lock_guard(status_mutex);
            theme_image = background_theme_image();
        }
        const int extra = theme_image ? 2 : 1, count = background_tile_count(), selected = background_selected_tile();
        const float sy = cy0 + kTileListTop + kTileListH;
        glEnable(GL_SCISSOR_TEST);
        scissor_rect(GLint(std::floor(cx0 + kTileX - 12.f)), GLint(std::floor(ch - sy)),
            GLsizei(std::ceil(960.f - 2.f * kTileX + 24.f)), GLsizei(std::ceil(kTileListH)));
        for (int i = 0; i < count; ++i) {
            const auto r = background_tile_rect(i);
            if (r.y + r.h + 8.f < kTileListTop || r.y - 8.f > kTileListTop + kTileListH) continue;
            if (i == 0) {
                sprites->draw(0, r.x, r.y, r.w, r.h, rgb(0x999999u));
                draw_host_image_centered(0xbce44a5cu, r.x, r.y, r.w, r.h, white);
            } else if (i < extra) {
                sprites->draw(theme_image, r.x, r.y, r.w, r.h, white);
            } else {
                const auto& tile = emucorev::paf::kWaveTiles[static_cast<std::size_t>(i - extra)];
                sprites->draw(0, r.x, r.y, r.w, r.h, rgb(tile.top));
                sprites->draw(0xe3d268a9u, r.x, r.y, r.w, r.h, rgb(tile.wave));
            }
            if (i == selected) draw_host_image_centered(0x3e7e52e9u, r.x, r.y, r.w, r.h, white);
            const bool pressed = home_dialog.press == i + 1;
            if (pressed || (home_dialog.key_focus && home_dialog.focus == i)) draw_tile_focus(r, a);
        }
        glDisable(GL_SCISSOR_TEST);
        draw_scroll_bar(872.f, 133.f, 350.f, kTileListH, home_dialog.content_h, home_dialog.scroll,
            a * std::clamp(home_dialog.bar_t / kScrollBarFade, 0.f, 1.f));
        draw_home_page_back(a);
    }

    // The focus frame of a picture (paf dbc4fa78, cyan, additive) with the frame itself darkened first (real Vita).
    void draw_tile_focus(const shell_transfers::Rect& r, float a) {
        const std::array<float, 4> shade{0.f, 0.f, 0.f, .36f * a};
        constexpr float b = 5.f;
        sprites->draw(0, r.x, r.y, r.w, b, shade);
        sprites->draw(0, r.x, r.y + r.h - b, r.w, b, shade);
        sprites->draw(0, r.x, r.y + b, b, r.h - 2.f * b, shade);
        sprites->draw(0, r.x + r.w - b, r.y + b, b, r.h - 2.f * b, shade);
        const float div = std::bit_cast<float>(0x3efae148u);  // 0.49000001
        sprites->set_additive_blend(true);
        draw_nine_slice(0xdbc4fa78u, r.x + r.w * .5f, r.y + r.h * .5f, r.w + 12.f, r.h + 12.f, 36, 36, 0, 0,
            {div, div}, {div, div}, {0.f, .75f, 1.f, .56f * a});
        sprites->draw(0, r.x + b, r.y + b, r.w - 2.f * b, r.h - 2.f * b, {0.f, .75f, 1.f, .08f * a});
        sprites->set_additive_blend(false);
    }

    // PROVISIONAL: how long the scroll bar stays after the list came to rest, and its fade.
    static constexpr float kScrollBarSeconds = 2.f, kScrollBarFade = .3f;

    void choose_background_tile(int tile) {
        const int extra = background_extra_tiles();
        if (!home_dialog.open || tile < 0 || tile >= background_tile_count()) return;
        emit_ui_sound(sound_decide);
        std::string choice;
        if (tile == 0) choice = kPagePhoto;
        else if (tile >= extra) choice = emucorev::paf::kWaveTiles[static_cast<std::size_t>(tile - extra)].effect;
        if (tile != 0) {
            // Seen at once; the host stores it and publishes the same values.
            const std::lock_guard lock_guard(status_mutex);
            const auto page = static_cast<std::size_t>(background_home_page());
            if (home_page_waves.size() <= page) home_page_waves.resize(page + 1);
            home_page_waves[page] = choice;
            ++wave_theme_revision;
        }
        emit_activity_strings(&home_action_callback, "page_background:" + choice, &home_dialog.title_id);
    }

    void reveal_background_tile(int tile) {
        const float top = kTileStepY * static_cast<float>(tile / kTileColumns);
        const float before = home_dialog.scroll;
        home_dialog.scroll = std::clamp(std::clamp(home_dialog.scroll, top + kTileY + kTileH + 12.f - (kTileListTop + kTileListH), top),
            0.f, home_dialog_max_scroll());
        home_dialog.velocity = 0.f;
        if (home_dialog.scroll != before) home_dialog.bar_t = kScrollBarSeconds;
    }

    // D-pad, cross and circle on the background list.
    void handle_background_key(int key) {
        if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) {
            close_home_info_page();
            return;
        }
        const int count = background_tile_count();
        const bool enter = key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER;
        const int step = key == AKEYCODE_DPAD_LEFT ? -1 : key == AKEYCODE_DPAD_RIGHT ? 1
            : key == AKEYCODE_DPAD_UP ? -kTileColumns : key == AKEYCODE_DPAD_DOWN ? kTileColumns : 0;
        if (!enter && step == 0) return;
        if (!home_dialog.key_focus) {
            // The first key only shows the focus, on the first tile in view.
            home_dialog.key_focus = true;
            home_dialog.focus = std::min(count - 1, kTileColumns * static_cast<int>(std::ceil(home_dialog.scroll / kTileStepY)));
        } else if (enter) {
            choose_background_tile(home_dialog.focus);
            return;
        } else {
            const int column = home_dialog.focus % kTileColumns;
            if ((step == -1 && column == 0) || (step == 1 && column == kTileColumns - 1)) return;
            const int next = home_dialog.focus + step;
            if (next < 0 || (next >= count && (step == 1 || home_dialog.focus / kTileColumns == (count - 1) / kTileColumns))) return;
            home_dialog.focus = std::min(next, count - 1);
        }
        emit_ui_sound(sound_focus);
        reveal_background_tile(home_dialog.focus);
    }

    int32_t handle_background_touch(int action, float px, float py, std::int64_t now_ns) {
        auto& d = home_dialog;
        const auto target = [&] { return home_info_back().contains(px, py) ? 0 : background_tile_at(px, py) + 1; };
        const bool on_back = home_info_back().contains(px, py);
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            const bool was_moving = std::abs(d.velocity) > 30.f;
            const int hit = target();
            d.press = was_moving || (hit == 0 && !on_back) ? -1 : hit;
            d.dragging = false;
            d.down_x = px; d.down_y = d.drag_y = py;
            d.last_ns = now_ns;
            d.velocity = 0.f;
            d.key_focus = false;
        } else if (action == AMOTION_EVENT_ACTION_MOVE) {
            if (!d.dragging && std::abs(py - d.down_y) > 10.f) { d.dragging = true; d.press = -1; d.drag_y = py; }
            if (d.dragging) {
                const float dy = d.drag_y - py, dt = std::max(1e-3f, static_cast<float>(now_ns - d.last_ns) * 1e-9f);
                d.scroll = std::clamp(d.scroll + dy, 0.f, home_dialog_max_scroll());
                d.velocity = d.velocity * .4f + dy / dt * .6f;
                d.drag_y = py;
                d.bar_t = kScrollBarSeconds;
            }
            d.last_ns = now_ns;
        } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            const int pressed = std::exchange(d.press, -1);
            const bool dragged = std::exchange(d.dragging, false);
            // A finger that rested before it was lifted does not throw the list.
            if (!dragged || now_ns - d.last_ns > 80'000'000) d.velocity = 0.f;
            if (action == AMOTION_EVENT_ACTION_UP && !dragged && pressed >= 0 && target() == pressed) {
                if (pressed > 0) choose_background_tile(pressed - 1);
                else if (on_back) close_home_info_page();
            }
        }
        return 1;
    }

    void close_home_info_page() {
        if (!home_dialog.open) return;
        home_dialog.open = false;
        home_dialog.anim_t = 0.f;
        emit_ui_sound(sound_back);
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
            home_dialog.buttons = std::clamp(request->buttons, 0, 3);
            if (home_dialog.buttons == 0 && !help_window()) dialog_busy.start(); else dialog_busy.stop();
            home_dialog.press = -1;
            home_dialog.scroll = 0.f;
            home_dialog.velocity = 0.f;
            if (home_background_page()) {
                const int rows = (background_tile_count() + kTileColumns - 1) / kTileColumns;
                home_dialog.content_h = kTileY - kTileListTop + kTileStepY * static_cast<float>(rows - 1) + kTileH + kTileListEnd;
                home_dialog.bar_t = kScrollBarSeconds + 1.f;
            }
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
        home_dialog.bar_t = std::max(0.f, home_dialog.bar_t - elapsed);
        if (!home_dialog.dragging && std::abs(home_dialog.velocity) > 1.f) {
            const float max_scroll = home_dialog_max_scroll();
            home_dialog.scroll = std::clamp(home_dialog.scroll + home_dialog.velocity * elapsed, 0.f, max_scroll);
            home_dialog.velocity *= std::exp(-3.2f * elapsed);
            if (home_dialog.scroll <= 0.f || home_dialog.scroll >= max_scroll || std::abs(home_dialog.velocity) < 8.f)
                home_dialog.velocity = 0.f;
            home_dialog.bar_t = kScrollBarSeconds;
        }
        folder_caret_t += elapsed;
        if (!edit_visual.folder_open) folder_editing = false;
        for (auto it = moving_bubbles.begin(); it != moving_bubbles.end();) {
            it->second.t += elapsed;
            it = it->second.t >= it->second.seconds ? moving_bubbles.erase(it) : std::next(it);
        }
        for (auto it = folder_pop.begin(); it != folder_pop.end();) {
            it->second += elapsed;
            it = it->second >= kFolderPopDelay + kFolderPopSeconds ? folder_pop.erase(it) : std::next(it);
        }
        // The arrival waits until Home is on the screen: an install usually ends in another application or view.
        if (home_visible && livearea_deck.is_home_active() && !app_screen.active()) {
            for (auto it = arriving_bubbles.begin(); it != arriving_bubbles.end();) {
                it->second += elapsed;
                it = it->second >= emucorev::paf::kHomeArrivalSeconds ? arriving_bubbles.erase(it) : std::next(it);
            }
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
        if (text_entry()) {
            // The host owns the text: Paste changes it, the other two end the dialog.
            emit_activity_strings(&home_action_callback, index == 0 ? "text_entry_cancel" : index == 1 ? "text_entry_paste"
                : "text_entry_confirm", &home_dialog.title_id);
            emit_ui_sound(index == 0 ? sound_cancel : sound_decide);
            if (index != 1) {
                home_dialog.open = false;
                home_dialog.anim_t = 0.f;
            }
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

    int32_t handle_home_dialog_touch(int action, float px, float py, std::int64_t now_ns) {
        if (home_background_page()) return handle_background_touch(action, px, py, now_ns);
        const auto box = home_dialog_box();
        if (home_info_page() || help_window()) {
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
            else if (action == AMOTION_EVENT_ACTION_UP && home_dialog.open && text_entry() && text_entry_field().contains(px, py))
                emit_activity_strings(&home_action_callback, "text_entry_focus", &home_dialog.title_id);  // the keyboard again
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
    // shell.self).
    // Compared with a PS Vita: Network comes first there, the separator picture keeps its own 4 px of height, the close
    // button and the check boxes keep their pictures' size (60, 64), a lamp stands before a switch's name, the title
    // icons and the notification orb are gone, the keys reach everything, the disabled transport buttons too. The
    // console has no Power section; ours stays on top, a phone has no other way to put the shell to sleep. An
    // application cannot switch the phone's radios: the switches show their state and open the phone's own panel.
    enum class QmKind { label, icon, button_green, button_red, slider, checkbox, composite, separator, transport, help, close };
    enum class QmAction { none, standby, power_off, brightness, music, mic, party, flight, wifi, bluetooth, help, close };
    struct QmItem {
        QmKind kind; QmAction action; std::uint32_t tex; std::uint32_t image; float x, y, w, h;  // y: content
        std::uint32_t tex2 = 0, tex3 = 0;
        int row = -1;  // row of the key focus, -1: not reached by the keys
    };
    struct QuickMenu {
        bool open = false, closing = false, dragging = false;
        float anim_t = 0.f, scroll = 0.f, drag_y = 0.f, down_y = 0.f, velocity = 0.f;
        float brightness = 0.5f, music = 0.5f;
        bool mic_off = false, party = false;
        int press = -1, slide = -1, focus = -1;
        bool close_press = false;
        bool help = false;       // the help window was opened from here and lies over the menu
        float bar_t = 0.f;       // how long the scroll bar is still seen
        float scroll_to = -1.f;  // where the key focus takes the list, -1: nowhere
    } qm;
    // The list lies below the information bar (960 x 512, scrolled to its end the last row keeps the bottom margin of 30);
    // the box inside has a top margin of 18.
    static constexpr float kQmViewTop = 32.f, kQmViewHeight = 512.f, kQmTop = kQmViewTop + 18.f,
        kQmContent = 18.f + 830.f + 30.f;
    static constexpr float kQmTextDown = 2.f;  // the console's text stands this much below the middle of ours
    static constexpr float kQmCloseX = 480.f - 449.f, kQmCloseY = 272.f - 209.f;
    float host_image_width(std::uint32_t id) const {
        const std::lock_guard lock_guard(status_mutex);
        const auto it = host_images.find(id);
        return it == host_images.end() ? 0.f : float(it->second.width);
    }
    std::vector<QmItem> qm_items() const {
        std::vector<QmItem> items;
        const float gl = 480.f - 364.f, gr = 480.f + 364.f;  // 728 wide groups
        int row = 0;
        const auto key = [&](QmItem item, int at) { item.row = at; items.push_back(item); };
        auto row_label = [&](std::uint32_t image, std::uint32_t icon, float y) {
            items.push_back({QmKind::icon, QmAction::none, icon, 0, gl - 40.f, y + 35.f - 40.f, 80.f, 80.f});
            items.push_back({QmKind::label, QmAction::none, 0, image, gl + 44.f, y + 35.f, 0.f, 0.f});
        };
        auto separator = [&](float y) {
            items.push_back({QmKind::separator, QmAction::none, 0x0a829e02u, 0, 480.f - 417.5f, y + 8.f, 835.f, 4.f});
        };
        auto slider = [&](QmAction action, float y, std::uint32_t min_icon, std::uint32_t max_icon, float min_m, float max_m) {
            key({QmKind::slider, action, 0, 0, 660.f - 190.f, y + 35.f - 7.f, 380.f, 14.f, min_icon, max_icon}, row++);
            items.push_back({QmKind::icon, QmAction::none, min_icon, 0, 470.f - min_m - 50.f, y + 10.f, 50.f, 50.f});
            items.push_back({QmKind::icon, QmAction::none, max_icon, 0, 850.f + max_m, y + 10.f, 50.f, 50.f});
        };
        auto checkbox = [&](QmAction action, float y) {
            key({QmKind::checkbox, action, 0x23f741a2u, 0, gr + 7.f - 46.f, y + 12.f, 46.f, 46.f}, row++);
        };
        // The close button does not scroll with the list.
        key({QmKind::close, QmAction::close, 0x11c027f5u, 0, kQmCloseX - 23.f, 0.f, 46.f, 46.f}, row++);
        float y = 0.f;
        // Power: Standby, then Power Off on its own row.
        row_label(qm_image_power, 0x407d36feu, y);
        key({QmKind::button_green, QmAction::standby, 0, qm_image_standby, gr + 12.f - 300.f, y + 8.f, 300.f, 54.f}, row++);
        key({QmKind::button_red, QmAction::power_off, 0, qm_image_power_off, gr + 12.f - 300.f, y + 78.f, 300.f, 54.f}, row++);
        y += 140.f; separator(y); y += 20.f;
        // Network: a 240 tall group, title 85 above its centre, the switches 68 below.
        items.push_back({QmKind::icon, QmAction::none, 0x68744fc2u, 0, gl - 40.f, y + 120.f - 85.f - 40.f, 80.f, 80.f});
        items.push_back({QmKind::label, QmAction::none, 0, qm_image_network, gl + 44.f, y + 120.f - 85.f, 0.f, 0.f});
        // Flight Mode, Wi-Fi, Bluetooth (no mobile modem: Mobile Network removed, the rest 256 wide).
        const std::uint32_t net_icons[3]{0x84aeb193u, 0x5dd183bfu, 0x7937bed4u};
        const std::uint32_t net_labels[3]{qm_image_flight, qm_image_flight + 1u, qm_image_flight + 3u};
        const QmAction net_actions[3]{QmAction::flight, QmAction::wifi, QmAction::bluetooth};
        for (int i = 0; i < 3; ++i)
            key({QmKind::composite, net_actions[i], net_icons[i], net_labels[i],
                90.f + static_cast<float>(i) * 262.f, y + 120.f + 68.f - 40.f, 256.f, 80.f}, row);
        ++row;
        y += 240.f; separator(y); y += 20.f;
        row_label(qm_image_brightness, 0x48bebf9fu, y);
        slider(QmAction::brightness, y, 0x9684c4d6u, 0x54db00a6u, 20.f, 18.f);
        y += 70.f; separator(y); y += 20.f;
        row_label(qm_image_music, 0x3464cf21u, y);
        slider(QmAction::music, y, 0x1c76b622u, 0xffdd8dc3u, 16.f, 22.f);
        // Previous / play / next: disabled plane_buttons (enable 0) at the group centre + 43/180/317.
        const std::uint32_t transport[3]{0xcc20a8b7u, 0x5407d026u, 0xc6573aa8u};
        for (int i = 0; i < 3; ++i)
            key({QmKind::transport, QmAction::none, transport[i], 0,
                480.f + (i == 0 ? 43.f : i == 1 ? 180.f : 317.f) - 53.f, y + 70.f + 35.f - 8.f - 23.f, 106.f, 46.f}, row);
        ++row;
        y += 140.f; separator(y); y += 20.f;
        row_label(qm_image_disable_mic, 0x9aa5cd22u, y);
        checkbox(QmAction::mic, y);
        y += 70.f; separator(y); y += 20.f;
        row_label(qm_image_party_audio, 0x03e9e310u, y);
        key({QmKind::help, QmAction::help, 0x71933f72u, 0, gl + 44.f + host_image_width(qm_image_party_audio) + 6.f, y + 3.f,
            64.f, 64.f}, row);
        checkbox(QmAction::party, y);
        return items;
    }
    // Top edge of an item on the screen while the menu rests.
    float qm_item_top(const QmItem& it) const { return it.kind == QmKind::close ? kQmCloseY - 23.f : kQmTop + it.y - qm.scroll; }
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
        qm.press = qm.slide = qm.focus = -1;
        qm.help = false;
        qm.bar_t = 3.f;
        qm.scroll_to = -1.f;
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
        if (qm_help_open()) close_home_info_page();
        emit_ui_sound(sound_cancel);
    }
    // The help window over the menu has the input.
    bool qm_help_open() const noexcept { return qm.help && home_dialog.open; }

    void step_quick_menu(float elapsed) {
        qm.anim_t += elapsed;
        if (qm.closing && qm.anim_t >= 0.25f) qm.closing = false;
        const float before = qm.scroll;
        if (!qm.dragging && qm.velocity != 0.f) {
            qm.scroll = std::clamp(qm.scroll + qm.velocity * elapsed, 0.f, qm_max_scroll());
            qm.velocity *= std::pow(0.02f, elapsed);
            if (std::abs(qm.velocity) < 5.f) qm.velocity = 0.f;
        }
        if (qm.scroll_to >= 0.f) {
            qm.scroll += (qm.scroll_to - qm.scroll) * (1.f - std::exp(-12.f * elapsed));
            if (std::abs(qm.scroll_to - qm.scroll) < .5f) qm.scroll = std::exchange(qm.scroll_to, -1.f);
        }
        // Seen for a while after the menu opened, later only while the list moves (real Vita).
        if (qm.scroll != before || qm.dragging) qm.bar_t = std::max(qm.bar_t, kScrollBarFade);
        qm.bar_t = std::max(0.f, qm.bar_t - elapsed);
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
        emucorev::paf::RadioState wifi, bluetooth;
        bool flight;
        {
            const std::lock_guard lock_guard(status_mutex);
            wifi = device_status.wifi_enabled;
            bluetooth = device_status.bluetooth_enabled;
            flight = device_status.flight_mode;
        }
        const auto key_focus = [&](std::size_t i) { return home_key_focus && qm.focus == static_cast<int>(i) && !qm_help_open(); };
        const float focus = b * shell_focus::pulse(home_focus_pulse / 4.71238898f);
        // scrolled rows run up to the top edge of the screen (user check on the device: no cut line below the top)
        const GLint qm_clip_bottom = GLint(std::floor(ch - (kQmViewTop + kQmViewHeight + cy0 + dy)));
        scissor_rect(0, qm_clip_bottom, GLsizei(cw), std::max<GLsizei>(0, GLsizei(ch) - qm_clip_bottom));
        const auto items = qm_items();
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& it = items[i];
            if (it.kind == QmKind::close) continue;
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
            case QmKind::label:
                draw_host_label_left(it.image, it.x, y + kQmTextDown, b);
                break;
            case QmKind::button_green:
            case QmKind::button_red: {
                const std::array<float, 4> colour = it.kind == QmKind::button_green
                    ? std::array<float, 4>{0.f, 0.6f, 0.1f, b} : std::array<float, 4>{0.78f, 0.f, 0.12f, b};
                draw_plane_div(0x3d132ed4u, it.x + it.w * .5f, y + it.h * .5f, it.w, it.h, 100, 60,
                    emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049}, colour);
                // The style's highlight: the gloss of every button.
                draw_plane_div(dialog_button_bg_id, it.x + it.w * .5f, y + it.h * .5f, it.w, it.h, 100, 60,
                    emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049}, {1.f, 1.f, 1.f, b});
                if (pressed) {
                    sprites->set_additive_blend(true);
                    draw_plane_div(dialog_button_glow_id, it.x + it.w * .5f, y + it.h * .5f, it.w, it.h, 100, 60,
                        emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049}, {1.f, 1.f, 1.f, b});
                    sprites->set_additive_blend(false);
                }
                draw_host_image_centered(it.image, it.x, y + kQmTextDown, it.w, it.h, {1.f, 1.f, 1.f, b});
                if (key_focus(i)) shell_focus::draw_frame(*sprites, it.x, y, it.w, it.h, focus);
                break;
            }
            case QmKind::slider: {
                draw_plane_div(progress_base_id, it.x + it.w * .5f, y + it.h * .5f, it.w, it.h,
                    static_cast<std::uint16_t>(shell_transfers::kBarTexWidth), static_cast<std::uint16_t>(shell_transfers::kBarTexHeight),
                    emucorev::paf::PlaneDivMode::Grid3x1, 1, 1, {.5f, .5f}, {0.f, 0.f}, {1.f, 1.f, 1.f, b});
                const float knob_x = it.x + it.w * qm_value(it.action);
                sprites->draw(0x375407d1u, knob_x - 32.f, y + it.h * .5f - 32.f, 64.f, 64.f, {1.f, 1.f, 1.f, b});
                if (key_focus(i)) shell_focus::draw_ring(*sprites, knob_x, y + it.h * .5f, 64.f, focus);
                break;
            }
            case QmKind::checkbox: {
                // The 64 x 64 picture around a box of 46.
                const float v = qm_checked(it.action) ? .5f : 0.f;
                sprites->draw_patch(it.tex, it.x - 9.f, y - 9.f, 64.f, 64.f, 0.f, v, 1.f, .5f, {1.f, 1.f, 1.f, b});
                if (pressed) {
                    sprites->set_additive_blend(true);
                    sprites->draw(0xad721c77u, it.x - 9.f, y - 9.f, 64.f, 64.f, {1.f, 1.f, 1.f, b});
                    sprites->set_additive_blend(false);
                }
                if (key_focus(i)) shell_focus::draw_frame(*sprites, it.x, y, it.w, it.h, focus);
                break;
            }
            case QmKind::composite: {
                // Style 65e10055 parts: bg 74319925 at the button size, the 80x80 image 90 above the
                // centre, the 27 x 27 lamp (dc08d24d off, 932502a0 on) and the label (16 px bold) side by side.
                // A radio the phone does not have is a disabled PAF ButtonBase (libpaf 0x810e203a: alpha 0.3).
                using emucorev::paf::RadioState;
                const RadioState radio = it.action == QmAction::wifi ? wifi : it.action == QmAction::bluetooth ? bluetooth
                    : flight ? RadioState::on : RadioState::off;
                const bool on = radio == RadioState::on;
                const float a = radio == RadioState::unavailable ? b * .3f : b;
                const float cx = it.x + it.w * .5f, cy = y + it.h * .5f, shade = on ? 1.f : .5f;
                draw_plane_div(dialog_button_bg_id, cx, cy, it.w, it.h, 100, 60,
                    emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049}, {1.f, 1.f, 1.f, a});
                sprites->draw(it.tex, cx - 40.f, cy - 90.f - 40.f, 80.f, 80.f, {shade, shade, shade, a});
                draw_host_image_centered(it.image, it.x + 12.5f, y + kQmTextDown, it.w, it.h, {1.f, 1.f, 1.f, a});
                sprites->draw(on ? 0x932502a0u : 0xdc08d24du, cx + 12.5f - host_image_width(it.image) * .5f - 17.f - 13.5f,
                    cy - 13.5f, 27.f, 27.f, {1.f, 1.f, 1.f, a});
                if (pressed) {
                    sprites->set_additive_blend(true);
                    draw_plane_div(dialog_button_glow_id, cx, cy, it.w, it.h, 100, 60,
                        emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049}, {1.f, 1.f, 1.f, a});
                    sprites->set_additive_blend(false);
                }
                if (key_focus(i)) shell_focus::draw_frame(*sprites, it.x, y, it.w, it.h, focus);
                break;
            }
            case QmKind::transport:  // a disabled plane_button (alpha 0.3) under its picture
                draw_plane_div(dialog_button_bg_id, it.x + it.w * .5f, y + it.h * .5f, it.w, it.h, 100, 60,
                    emucorev::paf::PlaneDivMode::Grid3x3, 7, 7, {kDiv049, kDiv049}, {kDiv049, kDiv049}, {1.f, 1.f, 1.f, b * .3f});
                sprites->draw(it.tex, it.x + it.w * .5f - 32.f, y + it.h * .5f - 32.f, 64.f, 64.f, {1.f, 1.f, 1.f, b * .3f});
                if (key_focus(i)) shell_focus::draw_frame(*sprites, it.x, y, it.w, it.h, focus);
                break;
            case QmKind::help:
                sprites->draw(it.tex, it.x, y, it.w, it.h, {1.f, 1.f, 1.f, b});
                if (pressed) {
                    sprites->set_additive_blend(true);
                    sprites->draw(0x72eba1cbu, it.x, y, it.w, it.h, {1.f, 1.f, 1.f, b});
                    sprites->set_additive_blend(false);
                }
                if (key_focus(i)) shell_focus::draw_ring(*sprites, it.x + it.w * .5f, y + it.h * .5f, 57.f, focus);
                break;
            case QmKind::close: break;
            }
        }
        glDisable(GL_SCISSOR_TEST);
        // Close button (fixed, outside the scroll view).
        const float bx = kQmCloseX - 30.f, by = kQmCloseY - 30.f + dy;
        sprites->draw(0x11c027f5u, bx, by, 60.f, 60.f, {1.f, 1.f, 1.f, b});
        if (qm.close_press) {
            sprites->set_additive_blend(true);
            sprites->draw(0xf5b88e4au, bx, by, 60.f, 60.f, {1.f, 1.f, 1.f, b});
            sprites->set_additive_blend(false);
        }
        if (key_focus(0)) shell_focus::draw_frame(*sprites, bx + 7.f, by + 7.f, 46.f, 46.f, focus);
        draw_scroll_bar(944.f, 37.f + dy, 500.f, kQmViewHeight, kQmContent, qm.scroll,
            b * std::clamp(qm.bar_t / kScrollBarFade, 0.f, 1.f));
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

    void qm_apply(const QmItem& it, float px) { if (it.kind == QmKind::slider) qm_slide(it.action, (px - it.x) / it.w); }
    void qm_slide(QmAction action, float value) {
        value = std::clamp(value, 0.f, 1.f);
        (action == QmAction::brightness ? qm.brightness : qm.music) = value;
        const std::string text = std::to_string(value);
        emit_activity_strings(&home_action_callback, action == QmAction::brightness ? "qm_brightness" : "qm_music", &text);
    }

    void qm_activate(const QmItem& it) {
        if (it.action == QmAction::none || it.kind == QmKind::slider) return;
        if (it.action == QmAction::close) { close_quick_menu(); return; }
        emit_ui_sound(it.kind != QmKind::checkbox || !qm_checked(it.action) ? sound_decide : sound_cancel);
        const std::string none;
        switch (it.action) {
        case QmAction::standby:
            qm.open = false;
            relock_shell();
            break;
        case QmAction::power_off:
            qm.open = false;
            emit_activity_strings(&home_action_callback, "qm_power_off", &none);
            break;
        case QmAction::mic: {
            qm.mic_off = !qm.mic_off;
            const std::string value = qm.mic_off ? "1" : "0";
            emit_activity_strings(&home_action_callback, "qm_mic", &value);
            break;
        }
        case QmAction::party: qm.party = !qm.party; break;
        case QmAction::flight: emit_activity_strings(&home_action_callback, "qm_flight", &none); break;
        case QmAction::wifi: emit_activity_strings(&home_action_callback, "qm_wifi", &none); break;
        case QmAction::bluetooth: emit_activity_strings(&home_action_callback, "qm_bluetooth", &none); break;
        case QmAction::help:
            qm.help = true;
            emit_activity_strings(&home_action_callback, "qm_help", &none);
            break;
        default: break;
        }
    }

    // Where an item is for the next row of the key focus: a slider is where its knob is.
    float qm_focus_x(const QmItem& it) const {
        return it.kind == QmKind::slider ? it.x + it.w * qm_value(it.action) : it.x + it.w * .5f;
    }
    void handle_quick_menu_key(int key, bool focus_was_hidden) {
        if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) { close_quick_menu(); return; }
        const bool enter = key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER;
        const int across = key == AKEYCODE_DPAD_LEFT ? -1 : key == AKEYCODE_DPAD_RIGHT ? 1 : 0;
        const int down = key == AKEYCODE_DPAD_UP ? -1 : key == AKEYCODE_DPAD_DOWN ? 1 : 0;
        if (!enter && !across && !down) return;
        const auto items = qm_items();
        const auto show = [&](int next) {
            qm.focus = next;
            emit_ui_sound(sound_focus);
            const auto& it = items[static_cast<std::size_t>(next)];
            const float top = qm_item_top(it);
            // Only a row that is cut off moves the list, to its middle (real Vita).
            if (it.kind != QmKind::close && (top < kQmViewTop || top + it.h > kQmViewTop + kQmViewHeight)) {
                qm.velocity = 0.f;
                qm.scroll_to = std::clamp(kQmTop + it.y + it.h * .5f - (kQmViewTop + kQmViewHeight * .5f), 0.f, qm_max_scroll());
            }
        };
        if (qm.focus < 0 || qm.focus >= static_cast<int>(items.size())) {
            // The first key only shows the focus, on the first item in view below the close button.
            for (std::size_t i = 1; i < items.size(); ++i)
                if (items[i].row > 0 && qm_item_top(items[i]) >= kQmViewTop) { show(static_cast<int>(i)); return; }
            return;
        }
        if (focus_was_hidden) return;
        const auto& from = items[static_cast<std::size_t>(qm.focus)];
        if (enter) { qm_activate(from); return; }
        if (across && from.kind == QmKind::slider) {
            qm_slide(from.action, qm_value(from.action) + .1f * static_cast<float>(across));
            return;
        }
        const float x = qm_focus_x(from);
        int next = -1;
        float best = 0.f;
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto& it = items[i];
            if (it.row < 0 || it.row != from.row + down) continue;
            const float far = qm_focus_x(it) - x;
            if (across && far * static_cast<float>(across) <= 0.f) continue;
            if (next < 0 || std::abs(far) < best) { next = static_cast<int>(i); best = std::abs(far); }
        }
        if (next >= 0) show(next);
    }

    int32_t handle_quick_menu_touch(int action, float px, float py) {
        const auto items = qm_items();
        constexpr float bx = kQmCloseX, by = kQmCloseY;
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            qm.press = qm.slide = -1;
            qm.close_press = std::hypot(px - bx, py - by) <= 30.f;
            qm.down_y = qm.drag_y = py;
            qm.dragging = false;
            qm.velocity = 0.f;
            qm.scroll_to = -1.f;
            if (qm.close_press || py < kQmViewTop) return 1;
            for (std::size_t i = 0; i < items.size(); ++i) {
                const auto& it = items[i];
                const float y = kQmTop + it.y - qm.scroll;
                const bool hit = it.kind == QmKind::slider
                    ? (px >= it.x - 32.f && px <= it.x + it.w + 32.f && std::abs(py - (y + it.h * .5f)) <= 32.f)
                    : (px >= it.x && px < it.x + it.w && py >= y && py < y + it.h);
                if (!hit) continue;
                if (it.kind == QmKind::slider) { qm.slide = static_cast<int>(i); qm_apply(it, px); return 1; }
                if (it.action != QmAction::none && it.kind != QmKind::close) {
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
            qm_activate(it);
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
        const float body_w = std::max(text_w - 8.f + 56.f, 120.f);
        const std::array<float, 4> tint{1.f, 1.f, 1.f, b};
        const float left = draw_notification_balloon(body_w, 103.5f, tint);
        if (text_w > 0.f) {
            const float body_left = left + 7.f;
            sprites->draw(notification_text_image_id, body_left + (body_w - (text_w - 8.f)) * .5f - 3.f,
                canvas_top() + 111.f - 32.f, text_w, text_h, tint);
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
        notif_scroll = std::clamp(notif_scroll, 0.f, shell_transfers::max_scroll(transfers.size(), notif_reserved()));
        if (!notif_confirm_key.empty() && std::none_of(transfers.begin(), transfers.end(), [&](const auto& t) {
                return t.key == notif_confirm_key && shell_transfers::can_cancel(t.phase); }))
            notif_confirm_key.clear();
        if (notif_press_entry >= static_cast<int>(transfers.size())) notif_press_entry = -1;
        // What changes while the list is open is seen.
        if (notif_open) {
            shell_transfers::collect_new(transfers, transfers_seen, transfers_fresh);
            shell_transfers::mark_seen(transfers, transfers_seen);
        }
    }

    void open_notifications() {
        notif_open = true;
        notif_confirm_key.clear();
        notif_scroll = 0.f;
        notif_touch = false;
        notif_press_entry = notif_press_button = -1;
        transfers_fresh.clear();
        shell_transfers::collect_new(transfers, transfers_seen, transfers_fresh);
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
        notif_scroll = std::clamp(notif_scroll, 0.f, shell_transfers::max_scroll(transfers.size(), notif_reserved()));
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
                ? entry_at(lx, ly, notif_scroll, transfers.size(), notif_reserved()) : -1;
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
                notif_scroll = std::clamp(notif_scroll - (py - notif_touch_last_y), 0.f, max_scroll(transfers.size(), notif_reserved()));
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
        const bool in_body = lx >= -kListPadX && lx < g.width + kListPadX
            && ly >= -kListPadY && ly < body_h + kListPadY;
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
        if (entry >= 0 && entry == entry_at(lx, ly, notif_scroll, transfers.size(), notif_reserved())) {
            activate_transfer(static_cast<std::size_t>(entry));
            return;
        }
        if (!in_body) close_notifications();
    }

    // Returns whether Back was consumed by an open shell surface.
    bool close_livearea() {
        if (launching()) return true;
        if (passcode.active()) {
            passcode.cancel();
            return true;
        }
        if (qm.open && !qm_help_open()) {
            close_quick_menu();
            return true;
        }
        if (home_dialog.open) {
            // Back is the negative button (Cancel of a confirmation, the only button otherwise); a page has none.
            if (home_info_page() || help_window() || home_background_page()) close_home_info_page();
            else activate_home_dialog_button(0);
            return true;
        }
        if (manual.active()) {
            manual.close();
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
        if (page_index.active()) {
            if (page_index.is_open()) handle_index_key(AKEYCODE_BACK);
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
        emit_ui_sound(sound_page_open);
        open_livearea_tab(entry->id, entry->catalog_index, screen_x, screen_y);
    }

    void tick_home(float elapsed) {
        // Also while an application or a LiveArea covers Home: the open titles follow an install or a removal at once
        // (their icon in the status bar goes by the catalogue index).
        ensure_home_initialized();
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
        page_index.layout(edge_left(), cw - safe_l, cw);
        page_index.step(elapsed);
        edit_visual.step(elapsed);
        step_home_dialog(elapsed);
        step_quick_menu(elapsed);
        apply_pending_app_pages();
        app_screen.step(elapsed);
        step_running_application();
        step_manual(elapsed);
        livearea_focus_time = std::fmod(livearea_focus_time + elapsed, 4.f / 3.f);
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
        const auto [p_min, p_max] = visible_home_pages();
        float best = max_dist * max_dist;
        int bp = -1, bs = -1;
        for (int p = p_min; p <= p_max; ++p) {
            for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                const auto sp = slot_view_position(p, s);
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
        if (input_type(event) == AINPUT_EVENT_TYPE_KEY && key_code(event) == AKEYCODE_BUTTON_MODE) {
            // PS button: a short press leaves to the LiveArea, holding it opens the quick menu.
            if (key_action(event) == AKEY_EVENT_ACTION_DOWN) {
                if (key_repeat(event) == 0) ps_down();
            } else if (key_action(event) == AKEY_EVENT_ACTION_UP && ps_up()) app_leave_request = true;
            return 1;
        }
        if (app_popup.open) return handle_app_popup_input(event);
        if (input_type(event) == AINPUT_EVENT_TYPE_KEY) {
            if (key_action(event) != AKEY_EVENT_ACTION_DOWN) return 1;
            int key = key_code(event);
            const bool steers = key == AKEYCODE_DPAD_LEFT || key == AKEYCODE_DPAD_RIGHT || key == AKEYCODE_DPAD_UP
                || key == AKEYCODE_DPAD_DOWN || key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER || key == AKEYCODE_DPAD_CENTER;
            if (steers && app_screen.reveal_focus()) return 1;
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
        // Holding the information bar opens the quick menu here, too.
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            app_bar_touch = py - canvas_top() < 32.f;
            home_touch_start = {px, py};
            if (app_bar_touch) ps_down();
        }
        if (app_bar_touch) {
            if (std::hypot(px - home_touch_start.x, py - home_touch_start.y) > 28.f) ps_hold_active = false;
            if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) ps_up();
            return 1;
        }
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
    bool app_bar_touch = false;

    int32_t handle_shell_input(AInputEvent* event) {
        if (!ensure_home_initialized()) return 0;
        if (launching()) return 1;  // a title is starting: the shell takes no more input
        // A shell dialog or the quick menu over an application page is modal: no touch or key reaches the page
        // below while it is open (the dialog's own handling follows).
        if (manual_takes_input()) return handle_manual_input(event);
        if (app_screen.active() && !home_dialog.open && !qm.open && !qm.closing) return handle_app_input(event);

        if (input_type(event) == AINPUT_EVENT_TYPE_KEY) {
            const int key = key_code(event);
            // PS button (gamepad Home/Guide/Mode key): short press Home, hold for the quick menu.
            if (key == AKEYCODE_BUTTON_MODE) {
                if (key_action(event) == AKEY_EVENT_ACTION_DOWN) {
                    if (key_repeat(event) == 0) ps_down();
                } else if (key_action(event) == AKEY_EVENT_ACTION_UP && ps_up()) {
                    if (qm.open) close_quick_menu();
                    // A LiveArea: every open page side by side (real Vita). Once more: Home.
                    else if (page_index.is_open()) choose_index_page(0);
                    else if (!livearea_deck.is_home_active()) open_page_index();
                }
                return 1;
            }
            // While a folder name is edited the keys belong to the host's EditText (this window's input queue sees them
            // first, the keyboard's Backspace included); only back / circle ends the edit.
            if (folder_editing) {
                if (key != AKEYCODE_BACK && key != AKEYCODE_BUTTON_B && key != AKEYCODE_ESCAPE) return 0;
                if (key_action(event) == AKEY_EVENT_ACTION_DOWN && key_repeat(event) == 0) {
                    folder_editing = false;
                    emit_activity_strings(&home_action_callback, "folder_edit_end", &kNoSecondArg);
                }
                return 1;
            }
            if (key_action(event) != AKEY_EVENT_ACTION_DOWN) return 0;
            // A direction held on a remote goes on moving.
            if (key_repeat(event) != 0 && !(remote_mode.load() && key >= AKEYCODE_DPAD_UP && key <= AKEYCODE_DPAD_RIGHT))
                return 0;
            const bool steers = key == AKEYCODE_DPAD_LEFT || key == AKEYCODE_DPAD_RIGHT || key == AKEYCODE_DPAD_UP
                || key == AKEYCODE_DPAD_DOWN || key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER;
            // The first button after a touch only brings the focus ring back: nothing unseen is moved or opened.
            const bool focus_was_hidden = steers && !std::exchange(home_key_focus, home_key_focus || steers);
            if (qm.open && !qm_help_open()) {
                handle_quick_menu_key(key, focus_was_hidden);
                return 1;
            }
            if (home_dialog.open) {
                if (home_background_page()) {
                    handle_background_key(key);
                    return 1;
                }
                if (home_info_page() || help_window()) {
                    // Circle / back leaves the page (the back button's direct key), up / down scroll.
                    if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) close_home_info_page();
                    else if (key == AKEYCODE_DPAD_UP || key == AKEYCODE_DPAD_DOWN)
                        home_dialog.scroll = std::clamp(home_dialog.scroll + (key == AKEYCODE_DPAD_UP ? -40.f : 40.f),
                            0.f, home_dialog_max_scroll());
                    return 1;
                }
                if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) {
                    activate_home_dialog_button(0);
                } else if (text_entry() && key != AKEYCODE_BUTTON_A && key != AKEYCODE_DPAD_LEFT && key != AKEYCODE_DPAD_RIGHT) {
                    return 0;  // typed on a keyboard: for the text field (its Enter ends the entry)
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
                    || key == AKEYCODE_BUTTON_A || key == AKEYCODE_ENTER || (remote_mode.load() && key == AKEYCODE_DPAD_DOWN)) {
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
            if (page_index.active()) return handle_index_key(key);
            if (key == AKEYCODE_BACK || key == AKEYCODE_BUTTON_B || key == AKEYCODE_ESCAPE) {
                if (!livearea_deck.is_home_active() || edit_visual.folder_open || edit_visual.edit_mode) {
                    close_livearea();
                    return 1;
                }
                return 0;
            }
            if (focus_was_hidden && livearea_deck.is_home_active() && !edit_visual.edit_mode) {
                emit_ui_sound(sound_focus);
                return 1;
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
                        const auto sp = folder_member_point(folder_focus_idx);
                        edit_visual.close_folder();
                        emit_ui_sound(sound_page_open);
                        open_livearea_tab(
                            home_catalog_items[static_cast<std::size_t>(cat_idx)].id, cat_idx, sp.x, sp.y);
                        return 1;
                    }
                }
                return 1;
            }
            if (!livearea_deck.is_home_active()) {
                const int dx = key == AKEYCODE_DPAD_RIGHT ? 1 : key == AKEYCODE_DPAD_LEFT ? -1 : 0;
                const int dy = key == AKEYCODE_DPAD_DOWN ? 1 : key == AKEYCODE_DPAD_UP ? -1 : 0;
                if (dx || dy) {
                    const auto* page = ensure_livearea_snapshot(
                        livearea_deck.tabs()[std::size_t(livearea_deck.active_tab_index())].title_id);
                    if (page && !page->targets.empty() && move_livearea_focus(*page, dx, dy)) return 1;
                    if (dy) return 1;
                }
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
                            start_livearea_target(
                                livearea_deck.tabs()[static_cast<std::size_t>(idx)].title_id,
                                snap->targets[std::size_t(std::max(0, livearea_marked(snap->title_id, *snap)))].id);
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
                } else if (remote_mode.load() && key == AKEYCODE_DPAD_UP && key_repeat(event) == 0 && !edit_visual.edit_mode) {
                    // Above the first row are the notifications, on a TV as well.
                    open_notifications();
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
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            home_key_focus = false;
            // The quick menu took the end of the touch that opened it: a new touch starts clean, or its end would be
            // dropped (a tap lost, and the press left behind turned into the hold that starts the edit mode).
            ps_hold_fired = false;
        }

        // Quick menu: modal while shown.
        if (qm.open && !qm_help_open()) return handle_quick_menu_touch(action, px, py);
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
        if (home_dialog.open) return handle_home_dialog_touch(action, px, py, AMotionEvent_getEventTime(event));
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
                        const auto sp = folder_member_point(m);
                        if (std::hypot(px - (sp.x + 44.4f), py - sp.y) <= 26.f) {
                            callout_open = true;
                            callout_member = m;
                            const auto anchor = callout_anchor(emucorev::paf::home_slot_screen_position(
                                0, m, 0.f, emucorev::paf::HomeGridLayout::folder));
                            callout_x = anchor.x;
                            callout_y = anchor.y;
                            emit_ui_sound(sound_focus);
                            return 1;
                        }
                    }
                }
                if (folder) {
                    const int n = std::min(static_cast<int>(folder->members.size()),
                        emucorev::paf::kHomeSlotsPerPage);
                    for (int m = 0; m < n; ++m) {
                        const auto sp = folder_member_point(m);
                        if (std::hypot(px - sp.x, py - sp.y) <= 66.f * edit_view_scale()) {
                            folder_touch_idx = m;
                            break;
                        }
                    }
                }
                // A hold on a member or on the name enters edit mode (shell.elf: the Home page widget events
                // 0x2000d/e/f feed the same drag/hold handler; the 0.55 s hold is the Home value).
                const bool on_name = on_folder_name(px, py);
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
                const bool outside = outside_folder(px, py) || py < 40.f || py > 512.f;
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
                        for (int p = 0; p < desktop.page_count(); ++p) {
                            for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                                const auto* e = desktop.entry_at(p, s);
                                if (!e || e->kind != emucorev::paf::HomeEntryKind::app || e->catalog_index != cat_idx) continue;
                                const auto to = slot_view_position(p, s);
                                start_bubble_move(e->id, px - to.x, py - to.y, 0.f);
                            }
                        }
                        persist_home_layout();
                        emit_ui_sound(sound_decide);
                    }
                    return 1;
                }
                if (folder && folder_touch_idx >= 0
                    && folder_touch_idx < static_cast<int>(folder->members.size())
                    && std::hypot(px - home_touch_start.x, py - home_touch_start.y) < 30.f) {
                    const int cat_idx = folder->members[static_cast<std::size_t>(folder_touch_idx)];
                    const auto sp = folder_member_point(folder_touch_idx);
                    edit_visual.close_folder();
                    folder_touch_idx = -1;
                    emit_ui_sound(sound_page_open);
                    open_livearea_tab(
                        home_catalog_items[static_cast<std::size_t>(cat_idx)].id, cat_idx,
                        sp.x, sp.y);
                    return 1;
                }
                if (edit_visual.edit_mode && folder && folder_touch_idx < 0 && edit_visual.folder_blend > 0.9f
                    && std::hypot(px - home_touch_start.x, py - home_touch_start.y) < 20.f) {
                    // The name field (template eed0f97e text_box db885465): a tap on it gives it the keyboard
                    // (the host's hidden EditText, 51 characters), a tap elsewhere ends the edit
                    // (FUN_810c5eaa). PROVISIONAL: the field's touch area.
                    const bool on_field = on_folder_name(px, py);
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
                if (outside) {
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

        if (page_index.active()) return handle_index_touch(action, px);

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
            // Without open pages the bar still keeps the touch: holding it opens the quick menu, never the edit mode.
            if (py - canvas_top() < 36.f && !edit_visual.edit_mode) {
                topbar_drag = livearea_deck.tab_count() > 0;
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
                    emit_ui_sound(sound_back);
                    return 1;
                }
                const auto [tool_first, tool_last] = visible_home_pages();
                for (int p = tool_first; p <= tool_last; ++p) {
                    const auto over = [&](float dx, float dy, float half_w, float half_h) {
                        const auto c = page_point(p, dx, dy);
                        return std::abs(px - c.x) <= half_w && std::abs(py - c.y) <= half_h;
                    };
                    if (over(kPageBackgroundToolX, kPageBackgroundToolY, 38.f, 30.f)) {
                        // Every page has its own background tool.
                        emit_ui_sound(sound_decide);
                        emit_activity_strings(&exit_request_callback, "wallpaper:" + std::to_string(p), nullptr);
                        return 1;
                    }
                    if (desktop.page_count() < emucorev::paf::kHomeMaxPages
                        && over(kNewPageToolX, kNewPageToolY, 46.f, 34.f)) {
                        // The new page goes between this page and the next; what is on the screen stays put.
                        const int new_p = desktop.insert_page(p + 1);
                        emit_activity_strings(&exit_request_callback, "page_inserted:" + std::to_string(new_p), nullptr);
                        home_scroll.set_page_count(desktop.page_count());
                        if (new_p <= home_scroll.current_page()) home_scroll.jump_to_page(home_scroll.current_page() + 1);
                        if (home_focus_page >= new_p) ++home_focus_page;
                        home_scroll.snap_to_page(new_p);
                        home_page = new_p;
                        persist_home_layout();
                        emit_ui_sound(sound_page_scroll);
                        return 1;
                    }
                }
                // Hit-test '...' badge first, then occupied bubble to drag-reorder.
                const float view_scale = edit_view_scale();
                for (int p = tool_first; p <= tool_last; ++p) {
                    for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                        const auto* entry = desktop.entry_at(p, s);
                        if (!entry || removing_bubbles.contains(entry->id)) continue;
                        const auto pos = entry_screen_position(p, s, entry->id);
                        if (entry->kind == emucorev::paf::HomeEntryKind::app
                            && std::hypot(px - (pos.x + kEditBadgeX * view_scale),
                                py - (pos.y + kEditBadgeY * view_scale)) <= 26.f) {
                            callout_open = true;
                            callout_page = p;
                            callout_slot = s;
                            // The list points at the bubble (anchor measured on three real Vita frames).
                            const auto slot = emucorev::paf::home_slot_screen_position(p, s, home_scroll.scroll_y());
                            const auto anchor = callout_anchor(slot);
                            callout_x = anchor.x;
                            callout_y = anchor.y;
                            emit_ui_sound(sound_focus);
                            return 1;
                        }
                        if (std::hypot(px - pos.x, py - pos.y) <= emucorev::paf::kHomeBubbleSize * 0.5f * view_scale) {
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
            livearea_pressed = 0;
            if (!livearea_deck.is_home_active()) {
                std::string id;
                const auto* page = livearea_target_at(px, py, id) ? ensure_livearea_snapshot(
                    livearea_deck.tabs()[std::size_t(livearea_deck.active_tab_index())].title_id) : nullptr;
                if (page) livearea_pressed = int(std::find_if(page->targets.begin(), page->targets.end(),
                    [&](const auto& t) { return t.id == id; }) - page->targets.begin());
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
                livearea_pressed = 0;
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
                home_scroll.drag_by((py - home_drag_last_y) / edit_view_scale(), dt);
            }
            home_drag_last_x = px;
            home_drag_last_y = py;
            home_drag_last_event_ns = event_ns;
            return 1;
        }

        if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            livearea_pressed = 0;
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
                    const auto [dp, ds] = hit_test_home_slot(px, py, 76.f * edit_view_scale());
                    // Where every bubble stands before the change; the ones with a new place travel to it.
                    std::unordered_map<std::string, emucorev::paf::HomeScreenPoint> stood;
                    for (int p = 0; p < desktop.page_count(); ++p)
                        for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s)
                            if (const auto* e = desktop.entry_at(p, s)) stood[e->id] = slot_view_position(p, s);
                    const auto* carried = desktop.entry_at(edit_drag_src_page, edit_drag_src_slot);
                    const std::string carried_id = carried ? carried->id : std::string();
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
                    for (int p = 0; p < desktop.page_count(); ++p) {
                        for (int s = 0; s < emucorev::paf::kHomeSlotsPerPage; ++s) {
                            const auto* e = desktop.entry_at(p, s);
                            if (!e) continue;
                            const auto to = slot_view_position(p, s);
                            if (e->id == carried_id) {
                                start_bubble_move(e->id, edit_drag_x - to.x, edit_drag_y - to.y, kDraggedGrow);
                            } else if (const auto it = stood.find(e->id); it != stood.end()
                                    && (it->second.x != to.x || it->second.y != to.y)) {
                                start_bubble_move(e->id, it->second.x - to.x, it->second.y - to.y, 0.f);
                            }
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
                    } else if (idx > 0 && idx - 1 == livearea_deck.active_tab_index()) {
                        open_page_index();  // the page that is shown already: the touch way to the index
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
                        start_livearea_target(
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
        if (lock_anim_state == LockAnimState::idle || lock_anim_state == LockAnimState::asking)
            return;
        anim_elapsed += elapsed;
        const float t = anim_duration > 0.f ? std::clamp(anim_elapsed / anim_duration, 0.f, 1.f) : 1.f;
        if (lock_anim_state == LockAnimState::peeling) {
            const auto exit = emucorev::paf::lock_exit(anim_elapsed);
            lock_light = exit.light;
            lock_exit_z = 960.f * (1.f - 1.f / exit.scale);
        } else {
            lock_exit_z = 0.f;
        }
        // The page turns over on a sine (fitted to the fold of 5 frames of a real Vita, within 2 %). Curve 0x15 is
        // quadratic-out for a return to the resting fold point.
        const float factor = lock_anim_state == LockAnimState::peeling
            ? std::sin(t * 1.5707963267948966f)
            : 1.f - (1.f - t) * (1.f - t);
        const emucorev::paf::PagePoint next_point{
            anim_start_point.x + (anim_target_point.x - anim_start_point.x) * factor,
            anim_start_point.y + (anim_target_point.y - anim_start_point.y) * factor
        };
        update_lock_fold(next_point);
        if (lock_anim_state == LockAnimState::peeling ? anim_elapsed >= emucorev::paf::kLockExitSeconds : t >= 1.f) {
            if (lock_anim_state == LockAnimState::peeling) {
                lock_exit_z = 0.f;
                lock_light = 1.f;
                if (passcode_locks.load()) {
                    lock_anim_state = LockAnimState::asking;
                    emit_activity_strings(&home_action_callback, "passcode_unlock", &kNoSecondArg);
                } else unlock_home();
            } else {
                lock_anim_state = LockAnimState::idle;
            }
        }
    }

    // Home comes up out of black.
    void unlock_home() {
        lock_anim_state = LockAnimState::unlocked;
        home_visible = true;
        home_enter_elapsed = 0.f;
    }

    bool lock_needs_background() const noexcept {
        return home_visible;
    }

    bool is_livearea_visible() const noexcept { return livearea_deck.is_livearea_visible(); }

    // Real Vita: while the pages scroll the wave of the page left behind stays, then it flows into the new page's one.
    // PROVISIONAL: the length of that change (between 0.7 and 1.5 s on the console's frames).
    static constexpr float kWaveFadeSeconds = 1.f;
    int wave_page() const {
        if (applied_wave_page >= 0 && (home_scroll.is_dragging() || home_scroll.is_settling())) return applied_wave_page;
        return home_scroll.current_page();
    }

    void ensure_wave() {
        // Called every frame (tick and draw): the theme name is only copied when the theme or the page changed.
        std::uint64_t rev = 0;
        const int page = wave_page();
        std::string theme_name;
        {
            const std::lock_guard lock_guard(status_mutex);
            rev = wave_theme_revision;
            if (wave && rev == applied_wave_theme_revision && page == applied_wave_page) return;
            theme_name = requested_wave_theme;
            if (static_cast<std::size_t>(page) < home_page_waves.size()) {
                const auto& own = home_page_waves[static_cast<std::size_t>(page)];
                if (!own.empty() && own != kPagePhoto) theme_name = own;
            }
        }
        const auto& target = emucorev::paf::wave_theme_preset_or_default(theme_name);
        if (!wave) wave = std::make_unique<emucorev::paf::WaveRenderer>(target.name);
        else if (target.name != wave->theme().name) wave->fade_to_theme(target, kWaveFadeSeconds);
        const auto presets = emucorev::paf::wave_theme_presets();
        for (std::size_t i = 0; i < presets.size(); ++i)
            if (presets[i].name == target.name) wave_theme_index = i;
        applied_wave_theme_revision = rev;
        applied_wave_page = page;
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
    // Home comes up at once after the lock screen: its wave, bubbles and titles (shaders, meshes, textures) are made
    // while the lock screen rests, the wave before that screen is first shown. The lock screen covers what this draws.
    void prepare_home() {
        if (home_visible || lock_anim_state != LockAnimState::idle) return;
        if (!wave) {
            draw_wave();
        } else if (ensure_home_initialized() && prepared_home_catalog_revision != applied_home_catalog_revision) {
            draw_livearea_and_home_composition();
            prepared_home_catalog_revision = applied_home_catalog_revision;
        } else {
            return;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glViewport(0, 0, target_w, target_h);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    // Black over the whole canvas.
    void draw_shade(float alpha) {
        if (alpha <= 0.f) return;
        sprites_begin();
        sprites->draw(0, -cx0, -cy0, cw, ch, {0.f, 0.f, 0.f, alpha});
    }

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
    // Remote: OK acts when it is let go. Held it is what the PS button is when held, the quick menu, and in an
    // application the triangle, the options of the page.
    bool ok_held = false;
    float ok_hold_t = 0.f;
    void remote_options() {
        if (!home_visible || passcode.active() || launching() || app_popup.open) return;
        if (manual_takes_input()) { inject_pad_key(nullptr, AKEYCODE_BUTTON_Y); return; }
        if (qm.open || qm.closing || home_dialog.open || folder_editing || notif_open || page_index.active()) return;
        if (app_screen.active() && app_screen.has_options()) { inject_pad_key(nullptr, AKEYCODE_BUTTON_Y); return; }
        open_quick_menu();
    }
    bool handle_remote_key(AInputEvent* event) {
        const int code = AKeyEvent_getKeyCode(event);
        if (code != AKEYCODE_DPAD_CENTER && code != AKEYCODE_MENU) return false;
        const bool down = AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_DOWN;
        if (down && AKeyEvent_getRepeatCount(event) != 0) return true;
        if (code == AKEYCODE_MENU) {
            if (down) remote_options();
        } else if (down) {
            ok_held = true;
            ok_hold_t = 0.f;
        } else if (std::exchange(ok_held, false) && AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_UP
            && (AKeyEvent_getFlags(event) & AKEY_EVENT_FLAG_CANCELED) == 0) {
            inject_pad_key(event, AKEYCODE_BUTTON_A);
        }
        return true;
    }
    // The focus stays in sight all the time: there is no other way to see where OK leads.
    void step_remote(float elapsed) {
        home_key_focus = true;
        app_screen.show_focus();
        if (home_dialog.open && !home_background_page()) home_dialog.key_focus = true;
        if (qm.open && qm.focus < 0) handle_quick_menu_key(AKEYCODE_DPAD_DOWN, false);
        if (!ok_held) return;
        ok_hold_t += elapsed;
        if (ok_hold_t < kPsHoldSeconds) return;
        ok_held = false;
        remote_options();
    }

    float key_idle = 0.f;
    void step_key_idle(float elapsed) {
        if (remote_mode.load()) { step_remote(elapsed); return; }
        if (key_idle > shell_focus::kIdleSeconds) return;
        key_idle += elapsed;
        if (key_idle <= shell_focus::kIdleSeconds) return;
        home_key_focus = home_dialog.key_focus = false;
        app_screen.hide_focus();
        passcode.hide_focus();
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

    // The lock page turns over all the way and leaves.
    void peel_lock_page() {
        lock_anim_state = LockAnimState::peeling;
        lock_light = 1.f;
        lock_page_alpha = 1.f;
        lock_exit_z = 0.f;
        anim_elapsed = 0.f;
        anim_duration = emucorev::paf::kLockExitSeconds;
        anim_start_point = lock_point;
        anim_target_point = lock_fold_point({
            -2.f * lock_page_config.size.y, -2.f * lock_page_config.size.x});
        emit_ui_sound(sound_page_turn);
    }

    int32_t handle_input(AInputEvent* event) {
        if (input_type(event) == AINPUT_EVENT_TYPE_KEY) key_idle = 0.f;
        if (remote_mode.load() && !injected_key.active && AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY
            && handle_remote_key(event)) return 1;
        if (!injected_key.active && AInputEvent_getType(event) == AINPUT_EVENT_TYPE_MOTION
            && (AInputEvent_getSource(event) & AINPUT_SOURCE_CLASS_JOYSTICK) == AINPUT_SOURCE_CLASS_JOYSTICK
            && (AInputEvent_getSource(event) & AINPUT_SOURCE_CLASS_POINTER) == 0)
            return handle_pad_axes(event);
        if (input_type(event) == AINPUT_EVENT_TYPE_KEY
            && (key_code(event) == AKEYCODE_VOLUME_UP || key_code(event) == AKEYCODE_VOLUME_DOWN)) {
            // The shell shows its own volume bar in place of the system's.
            const std::string step = key_code(event) == AKEYCODE_VOLUME_UP ? "1" : "-1";
            if (key_action(event) == AKEY_EVENT_ACTION_DOWN) emit_activity_strings(&home_action_callback, "volume", &step);
            return 1;
        }
        if (preview_scene.load() == 4) return handle_wave_input(event);
        if (passcode.active()) return handle_passcode_input(event);
        if (home_visible) return handle_shell_input(event);
        if (lock_anim_state == LockAnimState::peeling || lock_anim_state == LockAnimState::asking) return 1;
        if (remote_mode.load() && input_type(event) == AINPUT_EVENT_TYPE_KEY && surface_w > 0
            && (key_code(event) == AKEYCODE_BUTTON_A || key_code(event) == AKEYCODE_ENTER)) {
            // The page cannot be pulled with a remote.
            if (key_action(event) == AKEY_EVENT_ACTION_DOWN && !is_dragging) peel_lock_page();
            return 1;
        }
        if (input_type(event) != AINPUT_EVENT_TYPE_MOTION) return 0;
        const int action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        if (surface_w <= 0 || surface_h <= 0) return 0;
        const auto [px, py] = to_content(AMotionEvent_getX(event, 0), AMotionEvent_getY(event, 0));

        // Convert to the PageTurn widget's centered, Y-up local coordinates.
        const emucorev::paf::PagePoint widget_point{
            px - preview_width * .5f - lock_page_config.position.x,
            preview_height * .5f - py - lock_page_config.position.y + lock_shift_y()};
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
                    peel_lock_page();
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
        // The pictures of the application page that is about to come first; nothing moves until they are there.
        if (!waiting_app_pages.empty()) {
            const auto& next = waiting_app_pages.front();
            each_page_image(next.page, [&](std::uint32_t id) {
                const auto image = id ? host_images.find(id) : host_images.end();
                if (image == host_images.end() || uploaded_images[id] == image->second.revision) return;
                if (next.refresh && uploaded > 0 && std::chrono::steady_clock::now() - started > budget) return;
                sprites->upload(id, image->second.width, image->second.height, image->second.rgba);
                uploaded_images[id] = image->second.revision;
                ++uploaded;
            });
        }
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
        float menu = 0.f, menu_dy = 0.f;
        if (!qm_visual(menu, menu_dy)) menu = 0.f;
        // Edit mode has no bar, the quick menu over it does.
        const float bar_y = (scene == 3 || home_visible)
            ? (-32.f * edit_visual.edit_blend * (1.f - menu)) : 0.f;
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
        // Home takes the lock screen's extra room back while its bar comes in.
        const float lock_room = scene == 3 ? 0.f
            : home_visible ? 1.f - emucorev::paf::home_enter_status(home_enter_elapsed) : 1.f;
        const float right_edge = cw - safe_r - lock_bar_r * lock_room;
        const bool show_home_chrome = (scene == 3)
            || (scene == 2 && home_visible);
        // Home just came up: the clock and the battery make room for the orb.
        // An application and the quick menu have the bar for themselves: no title icons and no orb (real Vita).
        const float uncovered = (1.f - app_screen.cover()) * (1.f - menu);
        const float chrome = show_home_chrome ? emucorev::paf::home_enter_status(home_enter_elapsed) * uncovered : 0.f;
        const auto beside_orb = [&](float plain, float home) { return plain + (home - plain) * chrome; };

        if (show_home_chrome && uncovered > 0.f) {
            const int open_tabs = livearea_deck.tab_count();
            constexpr float strip_pitch = 32.f;
            // The chip of a page that is being opened grows, that of a closed one shrinks; both move the others aside.
            const float newest = livearea_deck.open_chip_scale(), closed = livearea_deck.closed_chip_scale();
            float chips = float(open_tabs) + closed;
            if (open_tabs > 0) chips -= 1.f - newest;
            const float strip_start = cw * .5f - (1.f + chips) * strip_pitch * .5f;
            // The index of open pages counts as Home.
            const int current = page_index.progress() > .93f ? -1 : livearea_deck.active_tab_index();
            const float home_alpha = (current < 0 ? 1.f : 0.45f) * uncovered;
            sprites->draw(status_home_icon_id, strip_start + 2.f, bar_y + 3.f, 28.f, 26.f,
                {1.f, 1.f, 1.f, home_alpha});
            float chip_x = strip_start + strip_pitch;
            const auto draw_chip = [&](int catalog_index, const std::string* title, float grown, float alpha) {
                const float cx = chip_x + 3.f * grown;
                chip_x += strip_pitch * grown;
                if (catalog_index < 0 || grown <= .01f) return;
                const std::uint32_t chip_id = home_chip_image_base + static_cast<std::uint32_t>(catalog_index);
                if (sprites->draw(chip_id, cx, bar_y + 16.f - 13.f * grown, 26.f * grown, 26.f * grown,
                        {1.f, 1.f, 1.f, alpha}) || !title) return;
                const auto snap_it = livearea_catalog.find(*title);
                if (snap_it != livearea_catalog.end() && snap_it->second.gate_id)
                    sprites->draw(snap_it->second.gate_id, cx, bar_y + 16.f - 12.f * grown, 24.f * grown, 24.f * grown,
                        {1.f, 1.f, 1.f, alpha});
            };
            for (int i = 0; i <= open_tabs; ++i) {
                if (closed > 0.f && i == std::min(livearea_deck.closed_chip_index(), open_tabs))
                    draw_chip(livearea_deck.closed_chip_catalog_index(), nullptr, closed, uncovered);
                if (i == open_tabs) break;
                const auto& tab = livearea_deck.tabs()[static_cast<std::size_t>(i)];
                draw_chip(tab.catalog_index, &tab.title_id, i == 0 ? newest : 1.f, (current == i ? 1.f : 0.55f) * uncovered);
            }
            // The orb is a corner element: it stays flush with the physical
            // corner (a rounded panel corner trims it like the Vita bezel).
            // Lit orb (e062c41f) while a transfer entry has news the list has not shown yet.
            // The 120x110 images at 3/4 size, 1 px past the right edge and 2.3 px above the top (fitted to a Vita frame).
            const float orb_w = 90.f * orb_scale, orb_h = 82.5f * orb_scale;
            const float orb_x = cw + 1.f - orb_w, orb_y = bar_y - 2.3f * orb_scale;
            sprites->draw(notification_alerts.load() && shell_transfers::needs_attention(transfers, transfers_seen)
                    ? notif_orb_lit_id : status_notif_orb_idle_id,
                orb_x, orb_y, orb_w, orb_h, {1.f, 1.f, 1.f, uncovered});
            const float glow_alpha = (0.03f + 0.08f * (0.5f + 0.5f * std::sin(status_orb_phase))) * uncovered;
            sprites->set_additive_blend(true);
            sprites->draw(status_notif_orb_glow_id, orb_x, orb_y, orb_w, orb_h,
                {1.f, 1.f, 1.f, glow_alpha});
            sprites->set_additive_blend(false);
        }

        // The five images fill ~15% (red), 25%, 50%, 75% and 100% of the body (measured on the textures);
        // the level picks the nearest one, the full one from 70 (a real Vita shows it at 71 %). The other thresholds are
        // PROVISIONAL (the shell's own are not recovered).
        constexpr std::array<std::uint32_t, 5> battery{
            0x78600544, 0x4a8ae255, 0x9e9cfcab, 0xf85f0b80, 0x56e72f16};
        const auto& status = device_status;
        const int level = std::clamp(status.battery_percent, 0, 100);
        const int battery_step = level < 13 ? 0 : level < 38 ? 1 : level < 55 ? 2 : level < 70 ? 3 : 4;
        auto battery_id = status.battery_percent < 0 ? 0xa5aafd9bu : battery[battery_step];
        const float bat_x = beside_orb(right_edge - 56.f, cw - 62.f - 72.f * orb_scale);
        // A TV has no battery to show.
        const bool no_battery = remote_mode.load() && status.battery_percent < 0;
        if (!no_battery) sprites->draw(battery_id, bat_x, bar_y + 2.f, 48, 28);
        // Over the level: the glass, or the glass with the sparks while it charges (real Vita).
        if (charging_texture && status.charging && status.battery_percent >= 0 && status.battery_percent < 100)
            sprites->draw(charging_texture, bat_x, bar_y + 2.f, 48, 28);
        else if (status.battery_percent >= 0)
            sprites->draw(0xa5aafd9bu, bat_x, bar_y + 2.f, 48, 28);
        float clock_right = std::round(beside_orb(right_edge - 58.f, cw - 64.f - 72.f * orb_scale)) + (no_battery ? 46.f : 0.f);
        // Show battery percentage (PROVISIONAL option): the level text sits between the clock and the icon.
        if (show_battery_percent.load() && status.battery_percent >= 0) {
            if (const auto text = host_images.find(2); text != host_images.end() && text->second.width > 1) {
                sprites->draw(2, clock_right - float(text->second.width), bar_y,
                    float(text->second.width), float(text->second.height));
                clock_right -= float(text->second.width) + 2.f;
            }
        }
        if (const auto clock = host_images.find(1); clock != host_images.end()) {
            clock_right -= float(clock->second.width);
            sprites->draw(1, clock_right, bar_y, float(clock->second.width), float(clock->second.height));
        }
        if (status.muted) sprites->draw(0x4c4c733au, clock_right - 22.f, bar_y + 4.f, 22.f, 24.f);
        float left = 8 + safe_l;
        if (status.flight_mode) {
            sprites->draw(0xd9984a1cu, left, bar_y + 1.f, 28.f, 30.f);
            return;
        }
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
    void draw_keylock_bleed(float alpha, float zoom = 1.f) {
        const std::array<float, 4> tint{1.f, 1.f, 1.f, alpha};
        // On its way out the picture comes nearer; so do its edges.
        const auto patch = [&](std::uint32_t id, float x, float y, float w, float h, float u, float v, float uw, float vh,
                const std::array<float, 4>& color) {
            sprites->draw_patch(id, preview_width * .5f + (x - preview_width * .5f) * zoom,
                preview_height * .5f + (y + lock_shift_y() - preview_height * .5f) * zoom, w * zoom, h * zoom, u, v, uw, vh, color);
        };
        const float eu = 0.5f / preview_width, ev = 0.5f / preview_height;
        if (cx0 > 3.f) {
            patch(raw_keylock_image_id, -cx0, 0.f, cx0, preview_height, 0.f, 0.f, eu, 1.f, tint);
            // The right edge crosses the square of the PS symbol watermark: its bar is completed (3 px), then the plain
            // column between the cross and the square goes on, which has the brightness of this side.
            constexpr float split = 436.f, bar = 3.f, plain = 848.5f / preview_width;
            const float v = split / preview_height, h = preview_height - split;
            patch(raw_keylock_image_id, preview_width, 0.f, cx0, split, 1.f - eu, 0.f, eu, v, tint);
            patch(raw_keylock_image_id, preview_width, split, bar, h, 1.f - eu, v, eu, 1.f - v, tint);
            patch(raw_keylock_image_id, preview_width + bar, split, cx0 - bar, h, plain, v, 0.f, 1.f - v, tint);
        }
        if (cy0 > 0.f) {
            patch(raw_keylock_image_id, -cx0, -2.f * cy0, cw, 2.f * cy0, 0.f, 0.f, 1.f, ev, tint);
        }
    }

    void draw_lock() {
        ensure_lock_textures();
        if (!lock || !lock_ready || !lock_mesh.vertex_count) return;
        if (lock_anim_state == LockAnimState::unlocked || lock_anim_state == LockAnimState::asking) return;

        sprites_begin();
        if (lock_anim_state != LockAnimState::peeling) {
            // Draw full pristine bezel wallpaper behind PageTurn at rest so rounded corners show cleanly.
            sprites->draw(raw_keylock_image_id, 0.f, lock_shift_y(), preview_width, preview_height,
                {1.f, 1.f, 1.f, lock_page_alpha});
            draw_keylock_bleed(lock_page_alpha);
        } else {
            // Draw the 4 non-overlapping outer border strips around [32..928, 64..512] during peel.
            const float zoom = 1.f / std::max(0.25f, 1.f - lock_exit_z / 960.f);
            auto sx = [&](float x) { return preview_width * .5f + (x - preview_width * .5f) * zoom; };
            auto sy = [&](float y) { return preview_height * .5f + (y + lock_shift_y() - preview_height * .5f) * zoom; };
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
            draw_keylock_bleed(lock_page_alpha, zoom);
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
            prepare_home();
            if (lock_needs_background()) {
                // An opened application owns the display: the LiveArea it was started from
                // (and the wave behind it) is only drawn while the application opens/closes (B159).
                // Home comes up after the lock screen: only its wave rises out of black, the bubbles and the bars are
                // there in full (real Vita). A LiveArea or an application rises as a whole.
                const float dark = 1.f - emucorev::paf::home_enter_background(home_enter_elapsed);
                const bool home_in_front = livearea_deck.is_home_active() && !app_screen.active();
                if (!app_screen.covers_display() && !manual.covers_display()) {
                    draw_wave();
                    if (home_in_front) draw_shade(dark);
                    draw_livearea_and_home_composition();
                }
                app_screen.draw(*sprites, app_canvas());
                draw_app_popup();
                if (!home_in_front) draw_shade(dark);
                manual.draw(*sprites, app_canvas());
                if (!qm.help) draw_home_dialog();
                draw_notification_overlay();
                draw_quick_menu();
                if (qm.help) draw_home_dialog();
            }
            draw_lock();
            if (!home_visible) draw_shade(1.f - lock_light);
            draw_passcode();
            // The manual has the whole screen; the quick menu may still come over it.
            if (!manual.active() || qm.open || qm.closing) draw_status(charging_texture);
            leave_application();
            draw_volume();
            draw_launch_overlay();
        } else if (preview_scene.load() == 3) {
            if (!app_screen.covers_display() && !manual.covers_display()) {
                draw_wave();
                draw_livearea_and_home_composition();
            }
            app_screen.draw(*sprites, app_canvas());
            draw_app_popup();
            manual.draw(*sprites, app_canvas());
            if (!qm.help) draw_home_dialog();
            draw_notification_overlay();
            draw_quick_menu();
            if (qm.help) draw_home_dialog();
            draw_passcode();
            // The manual has the whole screen; the quick menu may still come over it.
            if (!manual.active() || qm.open || qm.closing) draw_status(charging_texture);
            leave_application();
            draw_volume();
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
            // The manual has the whole screen; the quick menu may still come over it.
            if (!manual.active() || qm.open || qm.closing) draw_status(charging_texture);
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

    BackKey back_key;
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
                    if (native_back_requested.exchange(false) && !preview.back_key.repeats_the_key() && preview.window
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
                        if (preview.window) preview.window->step_volume(elapsed);
                        if (preview.window) preview.window->step_passcode(elapsed);
                        if (preview.window) preview.window->step_key_idle(elapsed);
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
// (home_dialog_button_ids) first; buttons: 0 (a waiting dialog with the busy indicator), 1, 2
// (Cancel, OK) or 3 (text_entry: Cancel, Paste, OK).
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeHomeDialog(JNIEnv* env, jobject,
    jstring action, jstring title_id, jint content_w, jint content_h, jint buttons) {
    if (!action || !title_id || content_w < 0 || content_h < 0 || buttons < 0 || buttons > 3) return;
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
    jfloatArray row_geometry, jbooleanArray row_selectable, jint focus, jboolean options, jint corner_color) {
    if (!app || !header_rect || !list_rect || !row_images || !row_plates || !row_glows || !row_geometry
        || !row_selectable || env->GetArrayLength(header_rect) != 4 || env->GetArrayLength(list_rect) != 4) return;
    const jsize n = env->GetArrayLength(row_images);
    if (n > 4096 || env->GetArrayLength(row_plates) != n || env->GetArrayLength(row_glows) != n
        || env->GetArrayLength(row_selectable) != n || env->GetArrayLength(row_geometry) != n * 13) return;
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
    std::vector<jfloat> geometry(count * 13);
    std::vector<jboolean> selectable(count);
    if (n) {
        env->GetIntArrayRegion(row_images, 0, n, images.data());
        env->GetIntArrayRegion(row_plates, 0, n, plates.data());
        env->GetIntArrayRegion(row_glows, 0, n, glows.data());
        env->GetFloatArrayRegion(row_geometry, 0, n * 13, geometry.data());
        env->GetBooleanArrayRegion(row_selectable, 0, n, selectable.data());
    }
    page.rows.reserve(std::size_t(n));
    for (jsize i = 0; i < n; ++i) {
        const auto g = geometry.data() + std::size_t(i) * 13;
        shell_app::Row row;
        row.image = std::uint32_t(images[std::size_t(i)]);
        row.plate = std::uint32_t(plates[std::size_t(i)]);
        row.glow = std::uint32_t(glows[std::size_t(i)]);
        row.x = g[0]; row.width = g[1]; row.height = std::max(1.f, g[2]);
        row.image_width = g[3]; row.image_height = g[4];
        row.selectable = selectable[std::size_t(i)] == JNI_TRUE;
        row.slider = g[5];
        row.help = g[6];
        row.same_line = i > 0 && g[7] > 0.f;
        std::copy(g + 8, g + 12, row.focus.begin());
        row.checked = g[12] > 0.f;
        page.rows.push_back(row);
    }
    page.focus = (focus >= 0 && focus < n) ? focus : -1;
    page.options = options == JNI_TRUE;
    for (int i = 0; i < 4; ++i)  // ARGB -> RGBA
        page.corner_color[std::size_t(i)] = float(std::uint32_t(corner_color) >> (i == 3 ? 24 : 16 - 8 * i) & 255u) / 255.f;
    const std::lock_guard lock(status_mutex);
    pending_app_pages.push_back({std::move(page), transition});
    if (native_preview_looper) ALooper_wake(native_preview_looper);
}

// The two colours of a wave's tile (wave_tiles.h): (background << 32) | wave, -1 for an unknown effect.
extern "C" JNIEXPORT jlong JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeWaveTile(JNIEnv* env, jobject, jstring effect) {
    const char* text = effect ? env->GetStringUTFChars(effect, nullptr) : nullptr;
    if (!text) return -1;
    const int index = emucorev::paf::find_wave_tile(text);
    env->ReleaseStringUTFChars(effect, text);
    if (index < 0) return -1;
    const auto& tile = emucorev::paf::kWaveTiles[std::size_t(index)];
    return jlong(tile.top) << 32 | jlong(tile.wave);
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
    jintArray wallpapers, jobjectArray page_waves, jintArray theme_images, jint bar_color) {
    std::vector<std::uint32_t> ids, images;
    std::vector<std::string> waves;
    if (page_waves) {
        for (jsize i = 0, n = std::min<jsize>(env->GetArrayLength(page_waves), 10); i < n; ++i) {
            const auto value = static_cast<jstring>(env->GetObjectArrayElement(page_waves, i));
            const char* text = value ? env->GetStringUTFChars(value, nullptr) : nullptr;
            waves.emplace_back(text ? text : "");
            if (text) env->ReleaseStringUTFChars(value, text);
            if (value) env->DeleteLocalRef(value);
        }
    }
    if (theme_images) {
        std::vector<jint> values(static_cast<std::size_t>(std::min<jsize>(env->GetArrayLength(theme_images), 10)));
        if (!values.empty()) env->GetIntArrayRegion(theme_images, 0, static_cast<jsize>(values.size()), values.data());
        for (const auto v : values) images.push_back(std::uint32_t(v));
    }
    if (wallpapers) {
        const jsize n = std::min<jsize>(env->GetArrayLength(wallpapers), 10);
        std::vector<jint> values(static_cast<std::size_t>(n));
        if (n) env->GetIntArrayRegion(wallpapers, 0, n, values.data());
        for (const auto v : values) ids.push_back(std::uint32_t(v));
        // No page with an image: the wave everywhere.
        if (std::find_if(ids.begin(), ids.end(), [](std::uint32_t id) { return id != 0; }) == ids.end()) ids.clear();
    }
    const std::lock_guard lock(status_mutex);
    if (std::find_if(images.begin(), images.end(), [](std::uint32_t id) { return id != 0; }) == images.end()) images.clear();
    home_wallpaper_ids = std::move(ids);
    home_page_waves = std::move(waves);
    home_theme_image_ids = std::move(images);
    ++wave_theme_revision;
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
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeShowVolume(JNIEnv*, jobject, jfloat level) {
    pending_volume.store(std::max(0.f, level));
}

static void add_manual_event(ManualEvent event) {
    const std::lock_guard lock(status_mutex);
    pending_manual.push_back(event);
    if (native_preview_looper) ALooper_wake(native_preview_looper);
}
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativePasscode(JNIEnv*, jobject, jint kind, jint width, jint height) {
    if (kind < 0 || kind > PasscodeEvent::canceled) return;
    const std::lock_guard lock(status_mutex);
    pending_passcode.push_back({PasscodeEvent::Kind(kind), float(width), float(height)});
    if (native_preview_looper) ALooper_wake(native_preview_looper);
}
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeRelock(JNIEnv*, jobject) {
    relock_requested.store(true);
}
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativePasscodeLock(JNIEnv*, jobject, jboolean on) {
    passcode_locks.store(on);
}
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeManual(JNIEnv*, jobject, jint pages) {
    add_manual_event({ManualEvent::opened, pages, 0.f, 0.f});
}
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeManualPage(JNIEnv*, jobject, jint page, jint width, jint height) {
    add_manual_event({ManualEvent::page_ready, page, float(width), float(height)});
}
extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeManualLabel(JNIEnv*, jobject, jint width, jint bubble) {
    add_manual_event({ManualEvent::label_ready, 0, float(width), float(bubble)});
}

extern "C" JNIEXPORT void JNICALL
Java_com_sbro_emucorev_nativeui_shell_NativeShellActivity_nativeSetRemoteMode(JNIEnv*, jobject, jboolean on) {
    remote_mode.store(on);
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
    jint bluetooth, jlong minute, jstring zone, jboolean clock24, jboolean muted, jboolean flight_mode) {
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
        device_status.muted = muted;
        device_status.flight_mode = flight_mode;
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
            if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY && AKeyEvent_getKeyCode(event) == AKEYCODE_BACK) {
                if (AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_DOWN && AKeyEvent_getRepeatCount(event) == 0)
                    preview.back_key.handled = handled != 0;
                preview.back_key.time = std::chrono::steady_clock::now();
            }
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
