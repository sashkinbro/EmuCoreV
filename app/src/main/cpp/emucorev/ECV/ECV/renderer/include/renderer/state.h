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

#include <features/state.h>
#include <renderer/android_adpf.h>
#include <renderer/commands.h>
#include <renderer/frame_host.h>
#include <renderer/performance_stats.h>
#include <renderer/repeat_pace.h>
#include <renderer/screen_area.h>
#include <renderer/free_picture.h>
#include <renderer/snapshot_gate.h>
#include <renderer/finish.h>
#include <renderer/first_present.h>
#include <renderer/types.h>
#include <threads/queue.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <map>
#include <optional>
#include <string>
#if ECV_LAB_PROF && defined(__ANDROID__)
#include <string_view>
#include <sys/system_properties.h>
#endif
#include <string_view>
#include <thread>
#include <vector>

struct DialogState;
struct DisplayState;
struct GxmState;
struct Config;
struct KernelState;

namespace overlay {
class display_manager;
}

enum struct MappingMethod : int {
    Disabled,
    DoubleBuffer,
    ExernalHost,
    PageTable,
    NativeBuffer // Only available in android
};

namespace renderer {

class TextureCache;

enum struct Filter : int {
    NEAREST = 1 << 0,
    BILINEAR = 1 << 1,
    BICUBIC = 1 << 2,
    FXAA = 1 << 3,
    FSR = 1 << 4
};

struct State {
    fs::path cache_path;
    fs::path log_path;
    fs::path shared_path;
    fs::path static_assets;
    fs::path vita_fs_path;
    fs::path shaders_path;
    fs::path shaders_log_path;

    FrameHost *frame = nullptr;
    KernelState *kernel = nullptr;

    FeatureState features;
    float res_multiplier;
    // see CurrentConfig::msaa_samples_override
    int msaa_samples_override = 1;
    // the proportions of the picture on the screen (screen_area.h); the settings change it in the middle of a game
    std::atomic<float> picture_ratio{ screen_area::VITA };
    bool fullscreen = false;

    Context *context = nullptr;

    GXPPtrMap gxp_ptr_map;
    Queue<CommandList> command_buffer_queue;
    // Renderer-owned remainder, including a blocked mid-batch sync wait.
    // Snapshot gate protects these from capture/restore observers.
    std::optional<CommandList> active_batch;
    std::vector<CommandList> snapshot_pending_batches;
    std::condition_variable command_finish_one;
    std::mutex command_finish_one_mutex;
    // The work given to the renderer up to the last finish() that had nothing else come in between: as long as there is no more of it, the
    // renderer is still finished (guarded by finished_mutex)
    std::mutex finished_mutex;
    uint64_t finished_commands = ~uint64_t(0);
    uint64_t finished_requests = ~uint64_t(0);
    std::mutex finish_operations_mutex;
    std::map<uint64_t, std::shared_ptr<FinishOperation>> finish_operations;
    uint64_t next_finish_id = 1;
    // A backend barrier runs after the Nop fence and owns no guest stack state.
    virtual void enqueue_finish_drain(std::function<void()> completion);

    std::vector<std::weak_ptr<ThreadState>> notification_waiters; // guest threads in sceGxmNotificationWait, under notification_mutex
    std::mutex notification_mutex;

    std::vector<ShadersHash> shaders_cache_hashs;
    std::string shader_version;
    std::string current_title_id;

    int last_scene_id = 0;

    // on Vulkan, this is actually the number of pipelines compiled
    // (counted by the compile threads too)
    std::atomic<uint32_t> shaders_count_compiled{ 0 };
    uint32_t programs_count_pre_compiled = 0;

    std::atomic<uint64_t> progress_counter{ 0 };
    // Commands that neither draw nor set a state: any of them may change what a texture is bound to (texture_answers.h). Render thread only
    uint64_t other_commands = 0;
    std::atomic<int64_t> last_mem_transition_epoch_ms{ 0 };
    // Identical-remap deferral (creation.cpp): the last unmap of this renderer's
    // mapped memory, applied lazily. Per renderer so a new session never flushes
    // an address of the previous session's device (B151). Render thread only,
    // except the flag, which guest threads read.
    Address deferred_unmap_addr = 0;
    std::atomic<bool> pending_deferred_unmap{ false };
    // Distinct for every renderer this process creates; a later session's device and
    // objects can reuse the previous session's handle values and addresses, so a
    // process-lifetime cache keyed by this never outlives its session (B151).
    inline static std::atomic<uint64_t> next_identity{ 1 };
    const uint64_t identity = next_identity.fetch_add(1, std::memory_order_relaxed);

    std::atomic<bool> should_display{ false }; // a picture of the game waits to be shown
    // From threads other than the render thread: also ends its wait for the next batch.
    void request_display() {
        should_display = true;
        command_buffer_queue.wake();
    }
    // render thread only: a transfer command was processed and its sync object signal (if any) has not come yet; such a signal means "the transfer is done"
    // and is always sent from GPU completion, whatever the high accuracy option says (scene syncs are the fast ones)
    bool transfer_signal_pending = false;

    adpf::GpuBusyTime gpu_busy; // for the hints to the system
    // the picture once more, for what lies on top of it; from any thread
    RepeatPace repeat_pace;
    FreePicture free_picture;
    // render thread: may a scene draw into this picture although the display queue still holds it? Set while the render thread runs.
    std::function<bool(Address)> picture_is_free;
    void request_repeat() {
        repeat_pace.request();
        command_buffer_queue.wake();
    }
    std::atomic<int> pending_vsync{ -1 };
    enum class RenderTaskPhase { Idle, Pending, Running, Finished };
    std::mutex render_task_mutex;
    std::condition_variable render_task_cv;
    std::function<bool()> render_task;
    RenderTaskPhase render_task_phase = RenderTaskPhase::Idle;
    bool render_task_result = false;
    std::atomic<int> frame_limit{ 0 };
    // frame_gen::Mode, from any thread; the render thread takes it at its next picture
    std::atomic<int> frame_generation{ 0 };
    // Frames actually presented (the limiter skips the rest); read and reset by the FPS counter.
    std::atomic<uint32_t> presented_frames{ 0 };
    // Frames the frame generator put on the screen between them; the same reader.
    std::atomic<uint32_t> generated_frames{ 0 };

    // Run `task` on the render thread at its next boundary between batches and wait for the
    // result. The task may touch every renderer-owned object (surface cache, render targets,
    // contexts) without further locking. Returns false if the task did not run (no render
    // thread, shutdown, timeout) or returned false itself. One task at a time.
    bool run_on_render_thread(std::function<bool()> task, std::chrono::milliseconds timeout);
    // Render thread only: execute a task posted with run_on_render_thread, if any.
    void service_render_thread_task();

    std::unique_ptr<std::thread> render_thread;
    std::atomic<bool> render_abort{ false };
    // Set once a backend thread hit an unrecoverable error (for example
    // VK_ERROR_DEVICE_LOST). The session is then wound down like a shutdown.
    std::atomic<bool> fatal_error_raised{ false };
    std::atomic<bool> device_lost{ false };
    std::mutex fatal_error_mutex;
    std::string fatal_error_message;
    // Wakes the GXM/display side (sync objects, display queue); set by start_render_thread.
    std::function<void()> fatal_abort_hook;
    // render thread: every command before a NewFrame has been gone through
    std::function<void()> frame_read_hook;
    // Record the error once, abort the render thread and wake every waiter. Callable from any thread.
    void signal_fatal_error(const std::string &message, bool is_device_lost = false);
    // A notification value was written (notification_mutex not held): its waiters look again.
    void notification_written();
    // Wake every waiter of a notification / command_finish_one without losing a wakeup.
    void wake_all_waiters();
    // Backend hook: abort backend request queues (Vulkan wait-thread queue).
    virtual void abort_backend_queues() {}
    SnapshotGate snapshot_gate;
    FirstPresentReadiness restore_presentation;
    FirstPresentReadiness::Callback restore_presentation_callback;
    // The shell looks at the screen while a game starts; when it stays black it asks for a new surface.
    std::atomic<bool> new_surface_wanted{ false };

    std::vector<ShadersHash> precompile_queue;
    bool precompile_requested = false;
    int precompile_pipelines = 0; // pipelines the prewarm threads make before the game starts
    std::atomic<bool> precompile_complete{ false };
    std::atomic<int> precompile_progress{ 0 }; // written by the render thread, read by a save-state load waiting for the launch precompile
    int precompile_total = 0;
    std::string precompile_bg_path;

    // only support disabled by default
    int supported_mapping_methods_mask = 1;
    MappingMethod mapping_method = MappingMethod::Disabled;

    // driver workarounds, set from the driver facts of the GPU capability layer (vulkan/gpu_caps.h driver_facts)
    bool present_gui_in_own_pass = false; // stock Adreno blob drops a heavily loaded render pass that also draws ImGui
    bool swapchain_storage_unsupported = false; // Turnip: swapchain images are never created with storage usage

    // Non-owning pointer to the overlay display manager
    overlay::display_manager *overlay_manager = nullptr;
    bool persist_shader_cache = true;
    bool show_compile_shaders = false;

    uint32_t m_shaders_compiled_count = 0;
    std::chrono::steady_clock::time_point m_shaders_compiled_time{};

    std::atomic<bool> paused{ false };
    // Android presents its own pause menu; keep the game frame unobscured.
    std::atomic<bool> android_menu_paused{ false };
    std::atomic<bool> shell_suspended{ false };
    std::mutex shell_suspend_mutex;
    std::condition_variable shell_suspend_changed;
    void set_shell_suspended(bool suspended) {
        const std::lock_guard lock(shell_suspend_mutex);
        shell_suspended.store(suspended, std::memory_order_relaxed);
        shell_suspend_changed.notify_all();
    }
    // Diagnostic: last phase reached by the render loop (0 idle, 1 batches, 2 frame, 3 swap).

    // Non-owning pointer to dialog state for native common dialog overlays.
    DialogState *common_dialog = nullptr;
    // the render thread is stopped: the picture of a dialog of the previous game goes, a restored dialog is built anew
    void drop_dialog_overlay();
    int sys_date_format = 0;
    int sys_lang = 0;
    int sys_button = 0;

    PerformanceStatsTelemetry performance_stats;

    void update_overlays();
    void init_overlay_font_dirs();

    virtual bool init() = 0;
    virtual void cleanup() {};
    virtual void late_init(const Config &cfg, const std::string_view game_id, MemState &mem) = 0;

    virtual TextureCache *get_texture_cache() = 0;

    virtual void render_frame(DisplayState &display, const GxmState &gxm, MemState &mem) = 0;
    virtual void swap_window() = 0;
    virtual bool is_present_blocking() const { return false; }
    virtual bool set_current() { return true; }
    virtual void done_current() {}
    // perform a screenshot of the (upscaled) frame to be rendered and return it in a vector in its rgba8 format
    virtual std::vector<uint32_t> dump_frame(DisplayState &display, uint32_t &width, uint32_t &height) = 0;
    // return a mask of the features which can influence the compiled shaders
    virtual uint32_t get_features_mask() {
        return 0;
    }
    // return a bitmask with the Filter enum values of the supported enum filters
    virtual int get_supported_filters() = 0;
    virtual void set_screen_filter(const std::string_view &filter) = 0;
    virtual int get_max_anisotropic_filtering() = 0;
    virtual void set_anisotropic_filtering(int anisotropic_filtering) = 0;
    virtual int get_max_2d_texture_width() = 0;
    virtual void set_async_compilation(bool enable) {}
    void set_vsync_state(bool enable) {
        pending_vsync.store(enable ? 1 : 0, std::memory_order_relaxed);
    }
    void set_fullscreen(bool enable) {
        fullscreen = enable;
    }
    virtual bool map_memory(MemState &mem, Ptr<void> address, uint32_t size) {
        return true;
    }
    virtual void unmap_memory(MemState &mem, Ptr<void> address) {}
    // Block until the GPU is idle and all host-side wait callbacks are drained.
    // Used before guest memory is overwritten by a save-state load.
    virtual void wait_gpu_idle() {}
    // Drop all cached GPU resources whose contents were derived from guest RAM.
    virtual void reset_caches() {}
    // Write back GPU-written surface content into guest RAM so a save state
    // captures the latest pixels.
    virtual void flush_surfaces(MemState &mem) {}
    // On the render thread, between two commands: the guest waits for pictures that only the GPU has
    virtual void fetch_asked_pictures() {}
    virtual uint32_t get_gpu_version() {
        return 0;
    }

    virtual std::string_view get_gpu_name() = 0;

    virtual void precompile_shader(const ShadersHash &hash) = 0;
    virtual void preclose_action() = 0;
    // Render thread, while the game stands: its caches can be written. false: not yet, ask again.
    virtual bool game_paused() { return true; }

    virtual ~State() = default;

    fs::path texture_folder() const {
        return shared_path / "textures";
    }

    void init_paths(const Root &root_paths) {
        cache_path = root_paths.get_cache_path();
        log_path = root_paths.get_log_path();
        shared_path = root_paths.get_shared_path();
        static_assets = root_paths.get_static_assets_path();
        vita_fs_path = root_paths.get_vita_fs_path();
    }

    void set_app(const char *title_id, const char *self_name) {
        current_title_id = title_id ? title_id : "";
        shaders_path = cache_path / "shaders" / title_id / self_name;
#if ECV_LAB_PROF && defined(__ANDROID__)
        // lab: `setprop debug.ecv.cold NAME` plays with an empty cache of its own; the one of the user stays as it is
        char cold[PROP_VALUE_MAX]{};
        if (__system_property_get("debug.ecv.cold", cold) > 0 && std::string_view(cold).find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789") == std::string_view::npos)
            shaders_path = cache_path / "shaders-lab" / cold / title_id / self_name;
#endif
        shaders_log_path = log_path / "shaderlog" / title_id / self_name;
    }
};

// Presentation caps, kept outside any session so a renderer created later starts with them.
// The app's frame limit (0 = none) and the cap of the game's frame-rate mode (0 = none); the
// renderer's frame_limit is the lower of the two.
inline std::atomic<int> &app_frame_limit() {
    static std::atomic<int> value{ 0 };
    return value;
}

inline std::atomic<int> &mode_frame_limit() {
    static std::atomic<int> value{ 0 };
    return value;
}

inline int combined_frame_limit() {
    const int app = app_frame_limit().load(std::memory_order_relaxed);
    const int mode = mode_frame_limit().load(std::memory_order_relaxed);
    if (app <= 0)
        return mode > 0 ? mode : 0;
    if (mode <= 0)
        return app;
    return app < mode ? app : mode;
}
} // namespace renderer
