#include <util/tracy.h>
#include <io/types.h>
#include <io/state.h>
#include <app/functions.h>
#include <app/state.h>
#include <util/fs.h>
#include <emuenv/app_util.h>
#include <emuenv/state.h>
#include <SceAppUtil/SceAppUtil.h>
#include <touch/functions.h>
#include <touch/state.h>
#include <kernel/state.h>
#include <kernel/sync_primitives.h>
#include <renderer/gxm_types.h>
#include <io/functions.h>
#include <io/io.h>
#include <mem/state.h>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <future>
#include <iterator>
#include <thread>

namespace {
class IoTestRoot {
public:
    IoTestRoot() {
        path = fs::temp_directory_path() /
            ("emucorev-io-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(path);
    }
    ~IoTestRoot() {
        boost::system::error_code error;
        fs::remove_all(path, error);
    }

    fs::path path;
};

void init_test_io(IOState &io) {
    io.user_id = "00";
    io.savedata = "PCSE54321";
    init_device_paths(io);
}

std::string read_text_file(const fs::path &path) {
    std::ifstream input(path.generic_string(), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

template <typename Predicate>
bool await_waiter(Predicate ready) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    do {
        if (ready())
            return true;
        std::this_thread::yield();
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}
}

TEST(GuestIo, writable_truncate_replaces_existing_file_and_append_truncate_keeps_append_semantics) {
    IoTestRoot root;
    IOState io{};
    init_test_io(io);
    const auto savedata = root.path / "ux0/user/00/savedata/PCSE54321";
    fs::create_directories(savedata);
    const auto save = savedata / "slot.bin";

    std::ofstream(save.generic_string(), std::ios::binary) << "long previous save";
    auto fd = open_file(io, "savedata0:slot.bin", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC,
        root.path, "io_truncate_test");
    ASSERT_GE(fd, 0);
    constexpr char short_save[] = "short";
    ASSERT_EQ(write_file(fd, short_save, sizeof(short_save) - 1, io, "io_truncate_test"), sizeof(short_save) - 1);
    ASSERT_EQ(close_file(io, fd, "io_truncate_test"), 0);
    EXPECT_EQ(read_text_file(save), "short");

    std::ofstream(save.generic_string(), std::ios::binary | std::ios::trunc) << "old append target";
    fd = open_file(io, "savedata0:slot.bin", SCE_O_WRONLY | SCE_O_APPEND | SCE_O_TRUNC,
        root.path, "io_append_truncate_test");
    ASSERT_GE(fd, 0);
    constexpr char appended[] = "new";
    ASSERT_EQ(write_file(fd, appended, sizeof(appended) - 1, io, "io_append_truncate_test"), sizeof(appended) - 1);
    ASSERT_EQ(close_file(io, fd, "io_append_truncate_test"), 0);
    EXPECT_EQ(read_text_file(save), "new");
}

TEST(GuestIo, create_without_truncate_preserves_unwritten_suffix) {
    IoTestRoot root;
    IOState io{};
    init_test_io(io);
    const auto savedata = root.path / "ux0/user/00/savedata/PCSE54321";
    fs::create_directories(savedata);
    const auto save = savedata / "slot.bin";
    std::ofstream(save.generic_string(), std::ios::binary) << "old-save-data";

    const auto fd = open_file(io, "savedata0:slot.bin", SCE_O_WRONLY | SCE_O_CREAT,
        root.path, "io_create_test");
    ASSERT_GE(fd, 0);
    constexpr char prefix[] = "new";
    ASSERT_EQ(write_file(fd, prefix, sizeof(prefix) - 1, io, "io_create_test"), sizeof(prefix) - 1);
    ASSERT_EQ(close_file(io, fd, "io_create_test"), 0);
    EXPECT_EQ(read_text_file(save), "new-save-data");

    const auto exclusive_fd = open_file(io, "savedata0:slot.bin",
        SCE_O_WRONLY | SCE_O_CREAT | SCE_O_EXCL | SCE_O_TRUNC, root.path, "io_exclusive_test");
    EXPECT_EQ(exclusive_fd, SCE_ERROR_ERRNO_EEXIST);
    EXPECT_EQ(read_text_file(save), "new-save-data");
}

TEST(GuestIo, failed_host_open_is_not_registered_and_null_stream_operations_return_bad_descriptor) {
    IoTestRoot root;
    IOState io{};
    init_test_io(io);
    const auto savedata = root.path / "ux0/user/00/savedata/PCSE54321";
    fs::create_directories(savedata);
    const auto broken_link = savedata / "unopenable.bin";
    fs::create_symlink(root.path / "missing-parent" / "target.bin", broken_link);

    const auto fd = open_file(io, "savedata0:unopenable.bin", SCE_O_WRONLY | SCE_O_CREAT,
        root.path, "io_failed_open_test");
    EXPECT_EQ(fd, SCE_ERROR_ERRNO_EACCES);
    EXPECT_TRUE(io.std_files.empty());

    FileStats missing_stream("savedata0:missing.bin", "savedata0/missing.bin", savedata / "missing.bin", SCE_O_WRONLY);
    constexpr char byte = 'x';
    EXPECT_EQ(missing_stream.write(&byte, 1, 1), SCE_ERROR_ERRNO_EBADF);
    EXPECT_EQ(missing_stream.truncate(0), SCE_ERROR_ERRNO_EBADF);
}

TEST(GuestDiagnosticMemory, null_page_and_protected_pages_fail_without_a_host_fault) {
    MemState memory;
    ASSERT_TRUE(init(memory, false));
    uint32_t result = 0x12345678;
    EXPECT_FALSE(debug_safe_copy_guest(memory, 0x180, &result, sizeof(result)));
    EXPECT_EQ(result, 0x12345678u);

    const auto address = alloc(memory, memory.host_page_size, "diagnostic-read-test");
    ASSERT_NE(address, 0u);
    const uint32_t expected = 0xaabbccdd;
    std::memcpy(&memory.memory[address], &expected, sizeof(expected));
    ASSERT_TRUE(debug_safe_copy_guest(memory, address, &result, sizeof(result)));
    EXPECT_EQ(result, expected);

    protect_inner(memory, address, memory.host_page_size, MemPerm::None);
    EXPECT_FALSE(debug_safe_copy_guest(memory, address, &result, sizeof(result)));
    protect_inner(memory, address, memory.host_page_size, MemPerm::ReadWrite);
    EXPECT_TRUE(debug_safe_copy_guest(memory, address, &result, sizeof(result)));
    EXPECT_FALSE(debug_safe_copy_guest(memory, 0xfffffffe, &result, sizeof(result)));
    EXPECT_FALSE(debug_safe_copy_guest(memory, address, nullptr, sizeof(result)));
    deinit_mem(memory);
}

DECL_EXPORT(int, sceGxmColorSurfaceInit, SceGxmColorSurface *surface, SceGxmColorFormat colorFormat, SceGxmColorSurfaceType surfaceType, SceGxmColorSurfaceScaleMode scaleMode, SceGxmOutputRegisterSize outputRegisterSize, uint32_t width, uint32_t height, uint32_t strideInPixels, Ptr<void> data);
DECL_EXPORT(void, sceGxmColorSurfaceGetClip, const SceGxmColorSurface *surface, uint32_t *xMin, uint32_t *yMin, uint32_t *xMax, uint32_t *yMax);
DECL_EXPORT(void, sceGxmColorSurfaceSetClip, SceGxmColorSurface *surface, uint32_t xMin, uint32_t yMin, uint32_t xMax, uint32_t yMax);

// The console takes no buffer shorter than the longest user name (17 bytes, probe twin25).
TEST(GuestUserName, buffer_shorter_than_the_longest_name_is_rejected_without_writes) {
    EmuEnvState env;
    env.io.user_name = "Player";
    for (const SceSize size : { 1u, 3u, static_cast<unsigned>(SCE_SYSTEM_PARAM_USERNAME_MAXSIZE - 1) }) {
        SCOPED_TRACE(size);
        std::array<SceChar8, 64> buffer;
        buffer.fill(static_cast<SceChar8>(0x5A));
        EXPECT_EQ(export_sceAppUtilSystemParamGetString(env, 0, "test", SCE_SYSTEM_PARAM_ID_USER_NAME, buffer.data(), size),
            static_cast<int>(SCE_APPUTIL_ERROR_PARAMETER));
        for (size_t index = 0; index < buffer.size(); ++index)
            EXPECT_EQ(buffer[index], 0x5A) << index;
    }
}

TEST(GuestUserName, bounded_buffer_uses_the_configured_name_and_preserves_canaries) {
    EmuEnvState env;
    env.io.user_name = "Player";
    std::array<SceChar8, 64> buffer;
    buffer.fill(static_cast<SceChar8>(0x5A));
    EXPECT_EQ(export_sceAppUtilSystemParamGetString(env, 0, "test", SCE_SYSTEM_PARAM_ID_USER_NAME, buffer.data(), SCE_SYSTEM_PARAM_USERNAME_MAXSIZE), 0);
    EXPECT_STREQ(reinterpret_cast<char *>(buffer.data()), "Player");
    for (size_t index = SCE_SYSTEM_PARAM_USERNAME_MAXSIZE; index < buffer.size(); ++index)
        EXPECT_EQ(buffer[index], 0x5A) << index;
}

TEST(GuestUserName, long_name_is_truncated_and_terminated_inside_the_longest_name) {
    EmuEnvState env;
    env.io.user_name = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::array<SceChar8, 64> buffer;
    buffer.fill(static_cast<SceChar8>(0x5A));
    EXPECT_EQ(export_sceAppUtilSystemParamGetString(env, 0, "test", SCE_SYSTEM_PARAM_ID_USER_NAME, buffer.data(), static_cast<SceSize>(buffer.size())), 0);
    EXPECT_STREQ(reinterpret_cast<char *>(buffer.data()), "ABCDEFGHIJKLMNOP");
    for (size_t index = SCE_SYSTEM_PARAM_USERNAME_MAXSIZE; index < buffer.size(); ++index)
        EXPECT_EQ(buffer[index], 0x5A) << index;
}

TEST(GuestUserName, empty_or_null_buffer_is_rejected_without_writes) {
    EmuEnvState env;
    SceChar8 sentinel = 0x5A;
    EXPECT_NE(export_sceAppUtilSystemParamGetString(env, 0, "test", SCE_SYSTEM_PARAM_ID_USER_NAME, &sentinel, 0), 0);
    EXPECT_EQ(sentinel, 0x5A);
    EXPECT_NE(export_sceAppUtilSystemParamGetString(env, 0, "test", SCE_SYSTEM_PARAM_ID_USER_NAME, nullptr, 1), 0);
}

TEST(GuestTouch, paused_sampling_peek_still_returns_one_sample) {
    EmuEnvState env;
    env.touch.touch_mode[SCE_TOUCH_PORT_FRONT] = SCE_TOUCH_SAMPLING_STATE_STOP;
    std::array<SceTouchData, 2> samples{};
    samples[1].reportNum = 0x5A;
    EXPECT_EQ(touch_get(0, env, SCE_TOUCH_PORT_FRONT, samples.data(), 1, true), 1);
    EXPECT_EQ(samples[1].reportNum, 0x5A);
}

TEST(GuestTouch, intercepted_input_returns_one_empty_sample_and_zero_count_is_safe) {
    EmuEnvState env;
    env.drop_inputs = true;
    SceTouchData sample;
    std::memset(&sample, 0x5A, sizeof(sample));
    EXPECT_EQ(touch_get(0, env, SCE_TOUCH_PORT_FRONT, &sample, 1, true), 1);
    EXPECT_EQ(sample.reportNum, 0);
    sample.reportNum = 0x5A;
    EXPECT_EQ(touch_get(0, env, SCE_TOUCH_PORT_FRONT, &sample, 0, false), 0);
    EXPECT_EQ(sample.reportNum, 0x5A);
}

TEST(GuestTouch, canceled_pointer_releases_only_its_contact_and_ignores_duplicate_cancel) {
    EmuEnvState env;
    hostio::TouchFingerEvent finger{};
    finger.type = hostio::FINGER_DOWN;
    finger.fingerID = 11;
    handle_touch_event(env.touch, finger);
    finger.fingerID = 22;
    handle_touch_event(env.touch, finger);
    ASSERT_EQ(env.touch.front.count, 2);
    // contacts the game has seen for long enough end as soon as they are released
    for (int i = 0; i < touch_front::MIN_SAMPLES; ++i)
        touch_front::end_sampling(env.touch.front);
    const auto remaining_touch_id = env.touch.front.finger[1].touchID;

    finger.type = hostio::FINGER_CANCELED;
    finger.fingerID = 11;
    handle_touch_event(env.touch, finger);
    ASSERT_EQ(env.touch.front.count, 1);
    EXPECT_EQ(env.touch.front.finger[0].fingerID, 22);
    EXPECT_EQ(env.touch.front.finger[0].touchID, remaining_touch_id);
    handle_touch_event(env.touch, finger);
    EXPECT_EQ(env.touch.front.count, 1);

    finger.fingerID = 22;
    handle_touch_event(env.touch, finger);
    EXPECT_EQ(env.touch.front.count, 0);

    // one canceled before the game could see it stays for MIN_SAMPLES samplings
    finger.type = hostio::FINGER_DOWN;
    finger.fingerID = 33;
    handle_touch_event(env.touch, finger);
    finger.type = hostio::FINGER_CANCELED;
    handle_touch_event(env.touch, finger);
    for (int i = 0; i < touch_front::MIN_SAMPLES; ++i) {
        ASSERT_EQ(env.touch.front.count, 1) << i;
        touch_front::end_sampling(env.touch.front);
    }
    EXPECT_EQ(env.touch.front.count, 0);
}

TEST(GuestSimpleEvent, named_open_and_delete_leave_unrelated_event_flags_intact) {
    EmuEnvState env;
    // only an object created to be opened (attribute 0x80) is found by its name
    const auto unopenable = simple_event_create(env.kernel, env.mem, "test", "private-event", 0, 0, 0);
    ASSERT_GT(unopenable, 0);
    EXPECT_LT(simple_event_find(env.kernel, "test", "private-event"), 0);
    const auto event = simple_event_create(env.kernel, env.mem, "test", "named-event", 0, 0x80, 0x1000000);
    ASSERT_GT(event, 0);
    const auto flag = std::make_shared<EventFlag>(0);
    env.kernel.eventflags.emplace(event, flag);
    EXPECT_EQ(simple_event_find(env.kernel, "test", "named-event"), event);
    EXPECT_EQ(simple_event_delete(env.kernel, "test", 0, event), 0);
    EXPECT_EQ(env.kernel.simple_events.count(event), 0u);
    EXPECT_EQ(env.kernel.eventflags.at(event), flag);
    EXPECT_LT(simple_event_find(env.kernel, "test", "named-event"), 0);
}

TEST(GuestSimpleEvent, invalid_names_fail_without_creating_objects) {
    EmuEnvState env;
    EXPECT_LT(simple_event_create(env.kernel, env.mem, "test", nullptr, 0, 0, 0), 0);
    EXPECT_LT(simple_event_find(env.kernel, "test", nullptr), 0);
    EXPECT_LT(simple_event_find(env.kernel, "test", "a-name-longer-than-thirty-one-characters"), 0);
    EXPECT_TRUE(env.kernel.simple_events.empty());
}

TEST(GuestSemaphore, cancel_validates_the_requested_count_and_preserves_state_on_failure) {
    EmuEnvState env;
    const auto id = semaphore_create(env.kernel, "test", "semaphore", 0, 0, 2, 4);
    ASSERT_GT(id, 0);
    const auto semaphore = env.kernel.semaphores.at(id);
    SceUInt32 waiters = 0x5A;
    EXPECT_EQ(semaphore_cancel(env.kernel, "test", 0, id, 5, &waiters), SCE_KERNEL_ERROR_ILLEGAL_COUNT);
    EXPECT_EQ(semaphore->val, 2);
    EXPECT_EQ(waiters, 0x5Au);
    EXPECT_EQ(semaphore_cancel(env.kernel, "test", 0, id, 4, &waiters), 0);
    EXPECT_EQ(semaphore->val, 4);
    EXPECT_EQ(waiters, 0u);
    EXPECT_EQ(semaphore_cancel(env.kernel, "test", 0, id, -1, nullptr), 0);
    EXPECT_EQ(semaphore->val, 2);
}

TEST(GuestSemaphore, real_wait_queue_hands_over_counts_and_delivers_cancellation) {
    EmuEnvState env;
    const auto thread = std::make_shared<ThreadState>(10001, env.kernel, env.mem);
    thread->priority = 100;
    env.kernel.threads.emplace(thread->id, thread);
    const auto id = semaphore_create(env.kernel, "test", "blocked-semaphore", 0, 0, 0, 4);
    ASSERT_GT(id, 0);
    const auto semaphore = env.kernel.semaphores.at(id);
    const auto queued = [&] {
        const std::lock_guard lock(semaphore->mutex);
        return semaphore->waiters.size() == 1;
    };

    SceUInt32 timeout = 1000000;
    auto waiting = std::async(std::launch::async, [&] {
        return semaphore_wait(env.kernel, "test", thread->id, id, 2, &timeout, false);
    });
    const bool entered = await_waiter(queued);
    EXPECT_EQ(semaphore_signal(env.kernel, "test", 0, id, 2), 0);
    EXPECT_TRUE(entered);
    EXPECT_EQ(waiting.get(), 0);
    EXPECT_EQ(semaphore->val, 0);
    EXPECT_GT(timeout, 0u);

    timeout = 1000000;
    waiting = std::async(std::launch::async, [&] {
        return semaphore_wait(env.kernel, "test", thread->id, id, 3, &timeout, false);
    });
    const bool queued_for_cancel = await_waiter(queued);
    SceUInt32 count = 0;
    EXPECT_EQ(semaphore_cancel(env.kernel, "test", 0, id, 1, &count), 0);
    EXPECT_TRUE(queued_for_cancel);
    EXPECT_EQ(waiting.get(), SCE_KERNEL_ERROR_WAIT_CANCEL);
    EXPECT_EQ(count, 1u);
    EXPECT_EQ(semaphore->val, 1);
}

TEST(GuestThreadEnd, actual_thread_wait_delivers_the_target_exit_status) {
    EmuEnvState env;
    const auto target = std::make_shared<ThreadState>(10001, env.kernel, env.mem);
    const auto waiter = std::make_shared<ThreadState>(10002, env.kernel, env.mem);
    waiter->priority = 100;
    target->status = ThreadStatus::running;
    SceInt32 exit_status = -77;
    auto waiting = std::async(std::launch::async, [&] {
        return target->wait_for_thread_end(waiter, &exit_status, false);
    });
    const bool entered = await_waiter([&] {
        const std::lock_guard lock(waiter->mutex);
        return waiter->status == ThreadStatus::waiting;
    });
    target->exit(73);
    {
        const std::lock_guard lock(target->mutex);
        target->update_status(ThreadStatus::dormant);
    }
    EXPECT_TRUE(entered);
    const auto result = waiting.get();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(*result, 0);
    EXPECT_EQ(exit_status, 73);
}

TEST(GuestColorSurface, initial_clip_covers_the_surface_and_changes_preserve_geometry) {
    EmuEnvState env;
    SceGxmColorSurface surface{};
    ASSERT_EQ(export_sceGxmColorSurfaceInit(env, 0, "test", &surface,
        SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
        SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,
        960, 544, 960, Ptr<void>(0x10000)), 0);
    uint32_t xMin = 99, yMin = 99, xMax = 0, yMax = 0;
    export_sceGxmColorSurfaceGetClip(env, 0, "test", &surface, &xMin, &yMin, &xMax, &yMax);
    EXPECT_EQ(xMin, 0u);
    EXPECT_EQ(yMin, 0u);
    EXPECT_EQ(xMax, 959u);
    EXPECT_EQ(yMax, 543u);
    export_sceGxmColorSurfaceSetClip(env, 0, "test", &surface, 13, 17, 800, 500);
    export_sceGxmColorSurfaceGetClip(env, 0, "test", &surface, &xMin, &yMin, &xMax, &yMax);
    EXPECT_EQ(xMin, 13u);
    EXPECT_EQ(yMin, 17u);
    EXPECT_EQ(xMax, 800u);
    EXPECT_EQ(yMax, 500u);
    EXPECT_EQ(surface.width, 960u);
    EXPECT_EQ(surface.height, 544u);
    EXPECT_EQ(surface.data.address(), 0x10000u);
    export_sceGxmColorSurfaceGetClip(env, 0, "test", &surface, nullptr, nullptr, nullptr, nullptr);
}

TEST(GuestColorSurface, maximum_surface_has_representable_inclusive_clip_bounds) {
    EmuEnvState env;
    SceGxmColorSurface surface{};
    ASSERT_EQ(export_sceGxmColorSurfaceInit(env, 0, "test", &surface,
        SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
        SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,
        4096, 4096, 4096, Ptr<void>(0x10000)), 0);
    EXPECT_EQ(surface.clip_x_max, 4095u);
    EXPECT_EQ(surface.clip_y_max, 4095u);
}

using KernelLifecycleEnv = EmuEnvState;
#include "kernel_lifecycle_tests.inc"

using KernelShutdownEnv = EmuEnvState;
#include "kernel_shutdown_tests.inc"

DECL_EXPORT(int, _sceKernelWaitThreadEnd, SceUID thid, int *stat, SceUInt *timeout);
DECL_EXPORT(int, _sceKernelWaitThreadEndCB, SceUID thid, int *stat, SceUInt *timeout);
using KernelThreadEndEnv = EmuEnvState;
SceInt32 thread_end_wait(KernelThreadEndEnv &env, const ThreadStatePtr &waiter, const ThreadStatePtr &target, SceInt32 *status, SceUInt32 *timeout, bool callbacks) {
    return callbacks ? export__sceKernelWaitThreadEndCB(env, waiter->id, "test", target->id, status, timeout)
                     : export__sceKernelWaitThreadEnd(env, waiter->id, "test", target->id, status, timeout);
}
#include "kernel_thread_end_tests.inc"

DECL_EXPORT(SceInt32, sceKernelGetThreadmgrUIDClass, SceUID uid);
DECL_EXPORT(SceInt32, ksceKernelGetThreadmgrUIDClass, SceUID uid);
using KernelUidClassEnv = EmuEnvState;
SceInt32 uid_class_query(KernelUidClassEnv &env, SceUID uid, bool driver) {
    return driver ? export_ksceKernelGetThreadmgrUIDClass(env, 0, "test", uid)
                  : export_sceKernelGetThreadmgrUIDClass(env, 0, "test", uid);
}
#include "kernel_uid_class_tests.inc"

#include "audiodec_state_tests.inc"

using KernelHostLifetimeEnv = EmuEnvState;
#include "kernel_host_lifetime_tests.inc"

#include "kernel_mutex_cache_tests.inc"

#include "kernel_capture_admission_tests.inc"
#include "kernel_continuation_tests.inc"
#include "kernel_state_preflight_tests.inc"
#include "ngs_logical_codec_tests.inc"
#include "ngs_logical_state_tests.inc"
#include "ngs_resampler_tests.inc"
#include "ngs_atrac9_decoder_tests.inc"
#include "ngs_preflight_tests.inc"
#include "ngs_update_admission_tests.inc"
#include "audio_continuation_tests.inc"
#include "kernel_timer_clock_tests.inc"
#include "display_continuation_tests.inc"
#include "kernel_import_preflight_tests.inc"
#include "gxm_context_snapshot_tests.inc"
#include "renderer_batch_snapshot_tests.inc"
#include "gxm_display_queue_continuation_tests.inc"
#include "gpu_state_tests.inc"
#include "gpu_gxm_preflight_tests.inc"
#include "gxm_sysmem_preflight_tests.inc"
#include "gxm_finish_preflight_tests.inc"
#include "memory_external_mapping_tests.inc"
#include "gxm_alpha_surface_tests.inc"
#include "gxm_deferred_ownership_tests.inc"
#include "audio_restore_topology_tests.inc"
#include "np_snapshot_tests.inc"
#include "queue_abort_tests.inc"
#include "input_read_continuation_tests.inc"
#include "usse_control_flow_tests.inc"
#include "motion_snapshot_tests.inc"
#include "gxm_raw_f16_tests.inc"
#include "cheat_lifecycle_tests.inc"
#include "startup_gpu_config_tests.inc"
#include "app_user_tests.inc"
#include "peripherals_tests.inc"
#include "trophy_stream_copy_tests.inc"
#include "trophy_context_lifecycle_tests.inc"
#include "trophy_stream_lifetime_tests.inc"
#include "kernel_mutex_validation_tests.inc"
#include "kernel_console_answers_tests.inc"

// every pair of a priority and a set of cores was tried on a console (lab programs twin7 and twin31)
TEST(KernelConsoleAnswers, a_game_gets_every_priority_with_every_set_of_cores) {
    KernelState kernel;
    for (const uint32_t sdk : { 0x01800000u, 0x02500000u, 0x03150000u, 0x03570000u }) {
        for (const int priority : { 64, 65, 100, 127, 128, 160, 191 }) {
            for (int cores = 0; cores < 8; cores++)
                EXPECT_TRUE(kernel.cores_go_with_priority(priority, cores << 16, sdk)) << priority << " " << cores;
        }
    }
}

// a program of SDK 1.50 and before, or one that states no version, is held to stricter rules
TEST(KernelConsoleAnswers, priorities_that_go_with_the_cores) {
    KernelState kernel;
    const int all = SCE_KERNEL_CPU_MASK_USER_ALL;
    for (const uint32_t sdk : { 0u, 0x01000000u, 0x01500000u }) {
        for (const int one : { 0x10000, 0x20000, 0x40000 }) {
            EXPECT_TRUE(kernel.cores_go_with_priority(64, one, sdk));
            EXPECT_TRUE(kernel.cores_go_with_priority(127, one, sdk));
            EXPECT_FALSE(kernel.cores_go_with_priority(128, one, sdk));
        }
        for (const int two : { 0x30000, 0x50000, 0x60000 }) {
            EXPECT_FALSE(kernel.cores_go_with_priority(100, two, sdk));
            EXPECT_FALSE(kernel.cores_go_with_priority(160, two, sdk));
        }
        EXPECT_FALSE(kernel.cores_go_with_priority(127, all, sdk));
        EXPECT_TRUE(kernel.cores_go_with_priority(128, all, sdk));
        EXPECT_TRUE(kernel.cores_go_with_priority(191, 0, sdk));
    }
}
#include "kernel_condition_signal_tests.inc"
#include "cheat_execution_failure_tests.inc"
#include "kernel_wake_order_tests.inc"
#include "kernel_helper_tests.inc"
