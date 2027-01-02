cmake_minimum_required(VERSION 3.20)
project(emucorev_core_host_tests C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Self-contained: only header-only pieces of the vendored core and the vendored googletest
# are compiled, never the emulator. Host toolchain: llvm-mingw (see run-core-host-tests.ps1).
get_filename_component(ECV_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../main/cpp/emucorev/ECV" ABSOLUTE)
set(CORE_ROOT "${ECV_ROOT}/ECV")
set(GTEST_ROOT "${ECV_ROOT}/external/googletest/googletest")

add_library(gtest_host STATIC
    "${GTEST_ROOT}/src/gtest-all.cc"
    "${GTEST_ROOT}/src/gtest_main.cc")
target_include_directories(gtest_host PUBLIC "${GTEST_ROOT}/include" PRIVATE "${GTEST_ROOT}")
find_package(Threads REQUIRED)
target_link_libraries(gtest_host PUBLIC Threads::Threads)

add_executable(core_host_tests
    object_store_tests.cpp
    video_snapshot_tests.cpp
    player_snapshot_tests.cpp
    stream_history_tests.cpp
    avc_picture_tests.cpp
    guest_atomics_tests.cpp
    evf_setter_history_tests.cpp
    clib_chk_tests.cpp guest_format_tests.cpp
    rwlock_policy_tests.cpp
    async_io_tests.cpp
    storage_pace_tests.cpp import_code_tests.cpp
    versioned_monitor_tests.cpp
    stub_dialog_tests.cpp
    shader_variant_key_tests.cpp
    fetch_add_tests.cpp "${CORE_ROOT}/shader/src/fetch_add.cpp" fetch_slope_tests.cpp
    fetch_lift_tests.cpp "${CORE_ROOT}/shader/src/fetch_lift.cpp" "${CORE_ROOT}/shader/src/fetch_blend.cpp"
    spirv_simplify_tests.cpp "${CORE_ROOT}/shader/src/spirv_simplify.cpp"
    draw_constants_tests.cpp "${CORE_ROOT}/shader/src/draw_constants.cpp" "${CORE_ROOT}/shader/src/gxp_parser.cpp"
    "${CORE_ROOT}/shader/src/usse_dynamic_uniform.cpp" "${CORE_ROOT}/shader/src/usse_decode_helpers.cpp" "${CORE_ROOT}/gxm/src/gxp.cpp"
    compile_gate_tests.cpp
    compile_stats_tests.cpp
    priority_lend_tests.cpp fast_cores_tests.cpp copy_pace_tests.cpp
    transfer_copy_tests.cpp repeated_copy_tests.cpp repeat_pace_tests.cpp
    transfer_fill_tests.cpp
    own_memory_file_tests.cpp
    rtc_text_tests.cpp
    ngs_dsp_tests.cpp
    ngs_effects_tests.cpp
    ngs_scheduler_tests.cpp
    rate_converter_tests.cpp
    ngs_firmware_presets_tests.cpp "${CORE_ROOT}/ngs/src/firmware_presets.cpp"
    gpu_event_tests.cpp
    hle_stub_batch3_tests.cpp
    hle_stub_batch4_tests.cpp
    hle_stub_wave1_tests.cpp
    rear_touch_tests.cpp
    front_touch_tests.cpp
    host_pieces_tests.cpp
    save_data_write_tests.cpp
    fragment_output_tests.cpp
    surface_policy_tests.cpp
    surface_writeback_split_tests.cpp
    texture_policy_tests.cpp
    texture_memory_tests.cpp
    shared_images_tests.cpp
    memory_stock_tests.cpp
    render_target_memory_tests.cpp
    shared_memory_read_tests.cpp
    first_frame_settle_tests.cpp
    camera_mic_tests.cpp
    camera_pipeline_tests.cpp
    shader_cache_file_tests.cpp
    pair_guess_tests.cpp
    pipeline_prewarm_tests.cpp
    program_store_tests.cpp
    texture_answers_tests.cpp
    session_lifecycle_tests.cpp
    hostio_quit_scope_tests.cpp "${CORE_ROOT}/hostio/src/hostio.cpp"
    pacing_tests.cpp
    profile_overrides_tests.cpp
    title_defaults_tests.cpp
    black_screen_tests.cpp
    title_fixes_tests.cpp
    license_text_tests.cpp
    thread_attr_tests.cpp wake_order_tests.cpp
    overlay_invisible_tests.cpp
    guest_scheduler_tests.cpp import_bridge_tests.cpp
    texture_rules_tests.cpp
    adpf_thread_scan_tests.cpp
    flip_pace_tests.cpp
    free_picture_tests.cpp present_rows_tests.cpp
    release_slots_tests.cpp
    translator_inputs_tests.cpp
    netctl_model_tests.cpp
    http_protocol_tests.cpp
    ring_reuse_tests.cpp unread_frames_tests.cpp serial_worker_tests.cpp program_sources_tests.cpp location_map_tests.cpp code_table_tests.cpp render_thread_tools_tests.cpp
    default_uniform_reservation_tests.cpp
    uniform_write_tests.cpp
    sensor_history_tests.cpp compass_tests.cpp
    vertex_pull_tests.cpp
    pkg_staging_tests.cpp
    arena_pins_tests.cpp
    command_alloc_tests.cpp
    screen_area_tests.cpp
    gxm_texture_size_tests.cpp "${CORE_ROOT}/gxm/src/textures.cpp")
# xxhash.c is compiled in; shader_cache_file.h only needs its declarations
target_sources(core_host_tests PRIVATE "${ECV_ROOT}/external/xxHash/xxhash.c" "${CORE_ROOT}/ngs/src/rate_converter.cpp")
target_include_directories(core_host_tests PRIVATE "${ECV_ROOT}/external/xxHash")
# shader/src/fetch_lift.cpp reads the SPIR-V enums of the vendored glslang
target_include_directories(core_host_tests PRIVATE "${ECV_ROOT}/external/glslang")
# profile_overrides.h (per-game profile field table) needs pugixml
target_sources(core_host_tests PRIVATE "${ECV_ROOT}/external/pugixml/src/pugixml.cpp")
target_include_directories(core_host_tests PRIVATE "${ECV_ROOT}/external/pugixml/src" "${CORE_ROOT}/config/include")
target_include_directories(core_host_tests PRIVATE
    "${ECV_ROOT}/external/dynarmic/src"
    "${CORE_ROOT}/kernel/include"
    "${CORE_ROOT}/cpu/include"
    "${CORE_ROOT}/ngs/include"
    "${CORE_ROOT}/io/include"
    "${CORE_ROOT}/dialog/include"
    "${CORE_ROOT}/display/include"
    "${CORE_ROOT}/renderer/include"
    "${CORE_ROOT}/shader/include"
    "${CORE_ROOT}/gxm/include" "${CORE_ROOT}/motion/include" "${CORE_ROOT}/threads/include" "${CORE_ROOT}/vkutil/include"
    "${CORE_ROOT}/util/include"
    "${CORE_ROOT}/mem/include"
    "${CORE_ROOT}/rtc/include"
    "${CORE_ROOT}/audio/include"
    "${CORE_ROOT}/camera/include"
    "${CORE_ROOT}/touch/include"
    "${CORE_ROOT}/hostio/include"
    "${CORE_ROOT}/patch/include"
    "${CORE_ROOT}/overlay/include"
    "${CORE_ROOT}/net/include"
    "${CORE_ROOT}/http/include"
    "${CORE_ROOT}/packages/include"
    "${CORE_ROOT}/np/include"
    "${CORE_ROOT}/modules/include"
    "${CORE_ROOT}/modules/SceAppUtil"
    "${CORE_ROOT}/modules/SceCodecEngine"
    "${CORE_ROOT}/modules/SceKernelModulemgr"
    "${CORE_ROOT}/modules/ScePower"
    "${CORE_ROOT}/modules/SceVideodec"
    "${CORE_ROOT}/modules/SceAvPlayer"
    "${CORE_ROOT}/codec/include"
    "${CORE_ROOT}/modules/SceLibKernel")
target_compile_definitions(core_host_tests PRIVATE ECV_CORE_ROOT="${CORE_ROOT}")
# the program analysis includes the log header: the stub one is enough
set_source_files_properties("${CORE_ROOT}/shader/src/draw_constants.cpp" "${CORE_ROOT}/shader/src/gxp_parser.cpp"
    "${CORE_ROOT}/shader/src/usse_dynamic_uniform.cpp" "${CORE_ROOT}/shader/src/usse_decode_helpers.cpp" "${CORE_ROOT}/gxm/src/gxp.cpp"
    PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/shader_shim;${ECV_ROOT}/external/fmt/include" COMPILE_DEFINITIONS FMT_HEADER_ONLY COMPILE_OPTIONS -w)
target_link_libraries(core_host_tests PRIVATE gtest_host)
target_compile_options(core_host_tests PRIVATE -Wall -Wextra)

# The translator of the guest's instructions as far as the backends (host_vector_tests.cpp): no code of the host comes out of it
set(DYNARMIC_ROOT "${ECV_ROOT}/external/dynarmic")
file(GLOB DYNARMIC_FRONTEND "${DYNARMIC_ROOT}/src/dynarmic/frontend/A32/*.cpp" "${DYNARMIC_ROOT}/src/dynarmic/frontend/A32/translate/*.cpp"
    "${DYNARMIC_ROOT}/src/dynarmic/frontend/A32/translate/impl/*.cpp" "${DYNARMIC_ROOT}/src/dynarmic/ir/*.cpp")
file(GLOB BOOST_LIB_INCLUDES_EARLY "${ECV_ROOT}/external/boost/libs/*/include")
add_library(dynarmic_frontend_host STATIC ${DYNARMIC_FRONTEND} "${DYNARMIC_ROOT}/src/dynarmic/frontend/A64/a64_types.cpp" "${DYNARMIC_ROOT}/src/dynarmic/frontend/imm.cpp"
    "${DYNARMIC_ROOT}/src/dynarmic/common/memory_pool.cpp" "${DYNARMIC_ROOT}/externals/mcl/src/assert.cpp"
    "${DYNARMIC_ROOT}/src/dynarmic/backend/arm64/guest_flag_use.cpp" "${DYNARMIC_ROOT}/src/dynarmic/ir/opt/a32_get_set_elimination_pass.cpp"
    "${DYNARMIC_ROOT}/src/dynarmic/ir/opt/constant_propagation_pass.cpp" "${DYNARMIC_ROOT}/src/dynarmic/ir/opt/dead_code_elimination_pass.cpp"
    "${DYNARMIC_ROOT}/src/dynarmic/ir/opt/known_branch_pass.cpp"
    "${DYNARMIC_ROOT}/src/dynarmic/ir/opt/a32_global_stores_pass.cpp")
target_include_directories(dynarmic_frontend_host PUBLIC "${DYNARMIC_ROOT}/src" "${DYNARMIC_ROOT}/externals/mcl/include" "${ECV_ROOT}/external/fmt/include" "${ECV_ROOT}/external/boost")
target_include_directories(dynarmic_frontend_host SYSTEM PUBLIC ${BOOST_LIB_INCLUDES_EARLY})
target_compile_definitions(dynarmic_frontend_host PUBLIC FMT_HEADER_ONLY)
target_compile_options(dynarmic_frontend_host PRIVATE -w)
target_sources(core_host_tests PRIVATE host_vector_tests.cpp known_branch_tests.cpp global_stores_tests.cpp)
target_link_libraries(core_host_tests PRIVATE dynarmic_frontend_host)

# ATRAC9: the vendored LibAtrac9 and the real decoder wrapper (codec/src/atrac9.cpp) with a stub log header,
# plus the header-only NGS voice input validation. Run with run-core-host-tests.ps1 -Target atrac9_host_tests.
set(LIBATRAC9_SRC "${ECV_ROOT}/external/LibAtrac9/C/src")
file(GLOB LIBATRAC9_SOURCES "${LIBATRAC9_SRC}/*.c")
add_executable(atrac9_host_tests
    atrac9_decoder_tests.cpp
    "${CORE_ROOT}/codec/src/atrac9.cpp"
    ${LIBATRAC9_SOURCES})
target_include_directories(atrac9_host_tests BEFORE PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/atrac9_shim"
    "${CORE_ROOT}/codec/include"
    "${CORE_ROOT}/ngs/include"
    "${LIBATRAC9_SRC}")
target_link_libraries(atrac9_host_tests PRIVATE gtest_host)
target_compile_options(atrac9_host_tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra>)
add_test(NAME atrac9_host_tests COMMAND atrac9_host_tests)

enable_testing()
add_test(NAME core_host_tests COMMAND core_host_tests)

# Save-state tests: compile the adapter's real save-state code (validators, IO restore) and the
# ECV pieces it needs against real .ecvs files. Everything the code reaches but the tests never
# execute (renderer, kernel, guest memory) stays unresolved, so this target is linked with
# /force:unresolved. Build and run it with run-core-host-tests.ps1 -Target savestate_host_tests.
# Not part of "all": it needs the lab artifacts (EMUCOREV_LAB) for most of its tests.
set(ADAPTER_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../main/cpp/emucorev")
set(VK_HEADERS "${ECV_ROOT}/external/VulkanMemoryAllocator-Hpp/Vulkan-Headers/include")
file(GLOB BOOST_LIB_INCLUDES "${ECV_ROOT}/external/boost/libs/*/include")
file(GLOB BOOST_FS_SOURCES "${ECV_ROOT}/external/boost/libs/filesystem/src/*.cpp")
set(SS_SRC "${ADAPTER_ROOT}/src/savestate")
set(RENDERER_SRC "${CORE_ROOT}/renderer/src")
add_library(boost_fs_host STATIC ${BOOST_FS_SOURCES})
target_include_directories(boost_fs_host PRIVATE "${ECV_ROOT}/external/boost" ${BOOST_LIB_INCLUDES})
target_compile_definitions(boost_fs_host PRIVATE BOOST_FILESYSTEM_SOURCE BOOST_FILESYSTEM_STATIC_LINK=1 _WIN32_WINNT=0x0A00)
add_library(ss_third_party_host STATIC
    "${ECV_ROOT}/external/miniz/miniz.c"
    "${ECV_ROOT}/external/fmt/src/format.cc"
    "${ECV_ROOT}/external/spdlog/src/spdlog.cpp"
    "${ECV_ROOT}/external/spdlog/src/async.cpp"
    "${ECV_ROOT}/external/spdlog/src/color_sinks.cpp"
    "${ECV_ROOT}/external/spdlog/src/file_sinks.cpp"
    "${ECV_ROOT}/external/spdlog/src/stdout_sinks.cpp"
    "${ECV_ROOT}/external/spdlog/src/cfg.cpp")
set(SS_INCLUDES
    "${ADAPTER_ROOT}/include"
    "${CORE_ROOT}" "${CORE_ROOT}/android/jni" "${CORE_ROOT}/modules" "${CORE_ROOT}/modules/SceGxm"
    "${ECV_ROOT}/external/boost" ${BOOST_LIB_INCLUDES}
    "${ECV_ROOT}/external/fmt/include" "${ECV_ROOT}/external/spdlog/include"
    "${ECV_ROOT}/external/miniz" "${ECV_ROOT}/external/xxHash/cmake_unofficial/.."
    "${ECV_ROOT}/external/vita-toolchain/src" "${ECV_ROOT}/external/concurrentqueue"
    "${ECV_ROOT}/external/pugixml/src"
    "${ECV_ROOT}/external/CppCommon" "${ECV_ROOT}/external/stb"
    "${VK_HEADERS}"
    "${ECV_ROOT}/external/VulkanMemoryAllocator-Hpp/include"
    "${ECV_ROOT}/external/VulkanMemoryAllocator-Hpp/VulkanMemoryAllocator/include"
    "${ECV_ROOT}/external/psvpfstools/psvpfsparser/cmake/.." "${ECV_ROOT}/external/psvpfstools/zlib"
    "${ECV_ROOT}/external/psvpfstools/libb64/include" "${ECV_ROOT}/external/psvpfstools/libzrif/include")
file(GLOB SS_CORE_INCLUDES "${CORE_ROOT}/*/include")
list(APPEND SS_INCLUDES ${SS_CORE_INCLUDES})
set(SS_DEFINES BOOST_FILESYSTEM_NO_LIB BOOST_FILESYSTEM_STATIC_LINK=1 SPDLOG_COMPILED_LIB SPDLOG_FMT_EXTERNAL
    SPDLOG_NO_THREAD_ID EMUCOREV_ANDROID_BRIDGE=1)
target_include_directories(ss_third_party_host PRIVATE ${SS_INCLUDES})
target_compile_definitions(ss_third_party_host PRIVATE ${SS_DEFINES})
add_executable(savestate_host_tests EXCLUDE_FROM_ALL
    savestate_tests.cpp
    "${SS_SRC}/memory_image.cpp" "${SS_SRC}/gxm_state_io.cpp" "${SS_SRC}/gpu_state_io.cpp" "${SS_SRC}/gpu_buffer_stream.cpp" "${SS_SRC}/services_state_io.cpp"
    "${RENDERER_SRC}/command_snapshot.cpp" "${RENDERER_SRC}/finish.cpp"
    "${RENDERER_SRC}/vulkan/context_snapshot.cpp" "${RENDERER_SRC}/vulkan/surface_cache_snapshot.cpp"
    "${RENDERER_SRC}/vulkan/surface_cache_snapshot_codec.cpp" "${CORE_ROOT}/vkutil/src/image_snapshot.cpp"
    "${CORE_ROOT}/gxm/src/color.cpp" "${CORE_ROOT}/gxm/src/transfer.cpp" "${CORE_ROOT}/modules/SceGxm/SceGxm.cpp"
    "${CORE_ROOT}/io/src/device.cpp" "${CORE_ROOT}/io/src/file.cpp" "${CORE_ROOT}/io/src/filesystem.cpp"
    "${CORE_ROOT}/io/src/io.cpp" "${CORE_ROOT}/io/src/state_functions.cpp" "${CORE_ROOT}/rtc/src/rtc.cpp"
    "${CORE_ROOT}/util/src/string_utils.cpp" "${CORE_ROOT}/util/src/fs_utils.cpp")
target_sources(savestate_host_tests PRIVATE archive_host_shim.cpp good_moment_tests.cpp kernel_sync_decoder_tests.cpp mapped_buffers_tests.cpp staged_install_tests.cpp game_overlay_tests.cpp)
target_include_directories(savestate_host_tests PRIVATE ${SS_INCLUDES})
target_compile_definitions(savestate_host_tests PRIVATE ${SS_DEFINES})
set_target_properties(savestate_host_tests PROPERTIES CXX_STANDARD 23) # kernel headers use std::expected
target_link_libraries(savestate_host_tests PRIVATE gtest_host boost_fs_host ss_third_party_host)
target_link_options(savestate_host_tests PRIVATE -static -Wl,/force:unresolved)

# Surface-cache snapshot layout compatibility (B130: 20 -> 64 slots). Only the codec is compiled.
# Build and run with run-core-host-tests.ps1 -Target surface_codec_host_tests.
add_executable(surface_codec_host_tests EXCLUDE_FROM_ALL
    surface_codec_compat_tests.cpp
    ring_buffer_tests.cpp post_surface_sync_tests.cpp # B165: queued surface write-backs do not reference the surface slot
    "${RENDERER_SRC}/vulkan/surface_cache_snapshot_codec.cpp" "${CORE_ROOT}/vkutil/src/image_snapshot.cpp"
    "${CORE_ROOT}/vkutil/src/objects.cpp")
target_include_directories(surface_codec_host_tests PRIVATE ${SS_INCLUDES})
target_compile_definitions(surface_codec_host_tests PRIVATE ${SS_DEFINES})
set_target_properties(surface_codec_host_tests PROPERTIES CXX_STANDARD 23)
target_link_libraries(surface_codec_host_tests PRIVATE gtest_host boost_fs_host ss_third_party_host)
target_link_options(surface_codec_host_tests PRIVATE -static -Wl,/force:unresolved)

# B132 render-pass / layout-table sync masks (vulkan.hpp structs only, no device).
# Build and run with run-core-host-tests.ps1 -Target render_sync_host_tests.
add_executable(render_sync_host_tests EXCLUDE_FROM_ALL
    render_pass_sync_tests.cpp sync_tracker_tests.cpp scene_writes_tests.cpp texture_sets_tests.cpp gpu_caps_tests.cpp render_pass_policy_tests.cpp pipeline_cache_file_tests.cpp gpu_policy_golden_tests.cpp
    "${CORE_ROOT}/vkutil/src/vkutil.cpp" "${CORE_ROOT}/vkutil/src/sync_tracker.cpp")
target_include_directories(render_sync_host_tests PRIVATE ${SS_INCLUDES})
target_compile_definitions(render_sync_host_tests PRIVATE ${SS_DEFINES})
set_target_properties(render_sync_host_tests PROPERTIES CXX_STANDARD 23)
target_link_libraries(render_sync_host_tests PRIVATE gtest_host boost_fs_host ss_third_party_host)
target_link_options(render_sync_host_tests PRIVATE -static -Wl,/force:unresolved)

# Buildout host tests: P7 colour format model, P8 visibility, P12 transfers, P15 rasteriser odds (header-only models).
# Build and run with run-core-host-tests.ps1 -Target buildout_host_tests.
add_executable(buildout_host_tests EXCLUDE_FROM_ALL
    pixel_order_tests.cpp "${CORE_ROOT}/renderer/src/texture/format.cpp"
    colour_format_tests.cpp visibility_model_tests.cpp word_split_tests.cpp swizzled_part_tests.cpp bit_copies_tests.cpp finish_wait_tests.cpp raster_model_tests.cpp scene_depth_tests.cpp frame_gen_tests.cpp uniform_block_tests.cpp piece_copies_tests.cpp parked_images_tests.cpp transfer_model_tests.cpp mip_downscales_tests.cpp depth_samples_tests.cpp save_list_tests.cpp buffer_store_model_tests.cpp pipeline_fast_key_tests.cpp mem_protect_tests.cpp guest_layout_tests.cpp guest_forward_tests.cpp gxm_memory_callback_tests.cpp mapped_tail_tests.cpp np_requests_tests.cpp np_store_tests.cpp
    ngs_saved_converter_tests.cpp "${CORE_ROOT}/ngs/src/rate_converter.cpp"
    "${CORE_ROOT}/vkutil/src/vkutil.cpp" "${CORE_ROOT}/mem/src/mem.cpp" "${CORE_ROOT}/mem/src/allocator.cpp")
target_include_directories(buildout_host_tests PRIVATE ${SS_INCLUDES})
target_compile_definitions(buildout_host_tests PRIVATE ${SS_DEFINES} ECV_MODULES_DIR="${CORE_ROOT}/modules")
set_target_properties(buildout_host_tests PROPERTIES CXX_STANDARD 23)
target_link_libraries(buildout_host_tests PRIVATE gtest_host boost_fs_host ss_third_party_host)
target_link_options(buildout_host_tests PRIVATE -static -Wl,/force:unresolved)

# CPU vs GPU parity of the texture decode compute shaders (PVRTC, ...) on a software Vulkan driver (skips without one, ECV_LVP_DIR).
# Build and run with run-core-host-tests.ps1 -Target tex_decode_host_tests.
add_executable(tex_decode_host_tests EXCLUDE_FROM_ALL
    tex_decode_parity_tests.cpp tex_decode_reference/pvrt-dec.cpp "${CORE_ROOT}/renderer/src/texture/bc_decode.cpp")
target_include_directories(tex_decode_host_tests PRIVATE "${VK_HEADERS}" "${CORE_ROOT}/renderer/include"
    "${CORE_ROOT}/renderer/src/vulkan/tex_decode_shaders" tex_decode_reference)
set_target_properties(tex_decode_host_tests PROPERTIES CXX_STANDARD 23)
target_compile_definitions(tex_decode_host_tests PRIVATE TEX_DECODE_CALLS="${CMAKE_CURRENT_SOURCE_DIR}/data/tex_decode_recorded_calls.txt")
target_link_libraries(tex_decode_host_tests PRIVATE gtest_host)
target_link_options(tex_decode_host_tests PRIVATE -static)

# NGS processing-path benchmark: the real scheduler, modules and PCM/ADPCM decoder on the host, with a stand-in for
# libswresample (S16 -> float only). Compares the mixed output with a recorded reference (--record / --check) and times the update.
# Build and run with run-core-host-tests.ps1 -Target ngs_bench_host (not part of "all").
set(NGS_SRC "${CORE_ROOT}/ngs/src")
file(GLOB NGS_SOURCES "${NGS_SRC}/*.cpp" "${NGS_SRC}/modules/*.cpp")
add_executable(ngs_bench_host EXCLUDE_FROM_ALL
    ngs_bench/ngs_bench.cpp ngs_bench/swr_stand_in.cpp ngs_bench/mem_stand_in.cpp ngs_bench/decoder_stand_in.cpp
    ${NGS_SOURCES}
    "${CORE_ROOT}/codec/src/pcm.cpp" "${CORE_ROOT}/codec/src/atrac9.cpp" ${LIBATRAC9_SOURCES})
target_include_directories(ngs_bench_host PRIVATE ${SS_INCLUDES} "${ECV_ROOT}/external/ffmpeg/include" "${LIBATRAC9_SRC}")
target_compile_definitions(ngs_bench_host PRIVATE ${SS_DEFINES})
target_compile_options(ngs_bench_host PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-include iterator>) # cpu/common.h relies on a transitive include the device build has
set_target_properties(ngs_bench_host PROPERTIES CXX_STANDARD 23)
target_link_libraries(ngs_bench_host PRIVATE ss_third_party_host boost_fs_host)
target_link_options(ngs_bench_host PRIVATE -static -Wl,/force:unresolved)

# Chains of buffers on the real scheduler and modules, against the answers of the console.
# Build and run with run-core-host-tests.ps1 -Target ngs_chain_host_tests.
add_executable(ngs_chain_host_tests EXCLUDE_FROM_ALL
    ngs_chain_tests.cpp ngs_bench/swr_stand_in.cpp ngs_bench/mem_stand_in.cpp ngs_bench/decoder_stand_in.cpp
    ${NGS_SOURCES}
    "${CORE_ROOT}/codec/src/pcm.cpp" "${CORE_ROOT}/codec/src/atrac9.cpp" ${LIBATRAC9_SOURCES})
target_include_directories(ngs_chain_host_tests PRIVATE ${SS_INCLUDES} "${ECV_ROOT}/external/ffmpeg/include" "${LIBATRAC9_SRC}")
target_compile_definitions(ngs_chain_host_tests PRIVATE ${SS_DEFINES})
target_compile_options(ngs_chain_host_tests PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-include iterator>)
set_target_properties(ngs_chain_host_tests PROPERTIES CXX_STANDARD 23)
target_link_libraries(ngs_chain_host_tests PRIVATE gtest_host ss_third_party_host boost_fs_host)
target_link_options(ngs_chain_host_tests PRIVATE -static -Wl,/force:unresolved)

# NGS player PCM / HE-ADPCM decoder (codec/src/pcm.cpp) against a per-sample reference; libswresample is the benchmark's stand-in.
# Build and run with run-core-host-tests.ps1 -Target ngs_pcm_host_tests.
add_executable(ngs_pcm_host_tests EXCLUDE_FROM_ALL
    ngs_pcm_decoder_tests.cpp ngs_bench/swr_stand_in.cpp ngs_bench/decoder_stand_in.cpp "${CORE_ROOT}/codec/src/pcm.cpp"
    ngs_atrac9_state_tests.cpp "${CORE_ROOT}/codec/src/atrac9.cpp" "${CORE_ROOT}/ngs/src/rate_converter.cpp" ${LIBATRAC9_SOURCES})
target_include_directories(ngs_pcm_host_tests PRIVATE ${SS_INCLUDES} "${ECV_ROOT}/external/ffmpeg/include" "${LIBATRAC9_SRC}")
target_compile_definitions(ngs_pcm_host_tests PRIVATE ${SS_DEFINES})
set_target_properties(ngs_pcm_host_tests PROPERTIES CXX_STANDARD 23)
target_link_libraries(ngs_pcm_host_tests PRIVATE gtest_host ss_third_party_host boost_fs_host)
target_link_options(ngs_pcm_host_tests PRIVATE -static)

# The general settings on their way from config.yml to a game: the real config.cpp and settings.cpp with real files.
# Build and run with run-core-host-tests.ps1 -Target config_host_tests.
file(GLOB YAML_SOURCES "${ECV_ROOT}/external/yaml-cpp/src/*.cpp")
add_library(yaml_host STATIC ${YAML_SOURCES} "${ECV_ROOT}/external/pugixml/src/pugixml.cpp")
target_include_directories(yaml_host PUBLIC "${ECV_ROOT}/external/yaml-cpp/include" "${ECV_ROOT}/external/pugixml/src")
target_compile_definitions(yaml_host PUBLIC YAML_CPP_STATIC_DEFINE)
target_compile_options(yaml_host PRIVATE -w)
add_executable(config_host_tests EXCLUDE_FROM_ALL
    config_reload_tests.cpp "${CORE_ROOT}/config/src/config.cpp" "${CORE_ROOT}/config/src/settings.cpp"
    "${CORE_ROOT}/input/src/physical_key.cpp" "${CORE_ROOT}/util/src/string_utils.cpp" "${CORE_ROOT}/util/src/fs_utils.cpp")
target_include_directories(config_host_tests PRIVATE ${SS_INCLUDES} "${ECV_ROOT}/external/cli11")
target_compile_definitions(config_host_tests PRIVATE ${SS_DEFINES})
set_target_properties(config_host_tests PROPERTIES CXX_STANDARD 23)
target_link_libraries(config_host_tests PRIVATE gtest_host yaml_host boost_fs_host ss_third_party_host)
target_link_options(config_host_tests PRIVATE -static -Wl,/force:unresolved)
