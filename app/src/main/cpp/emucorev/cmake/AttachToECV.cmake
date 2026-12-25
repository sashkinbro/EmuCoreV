if(DEFINED EMUCOREV_VITA3K_LAYER_ATTACHED)
    return()
endif()
set(EMUCOREV_VITA3K_LAYER_ATTACHED TRUE)

if(NOT TARGET ECV)
    message(FATAL_ERROR "EmuCoreV bridge must attach after the Vita3K target is created")
endif()

get_filename_component(EMUCOREV_BRIDGE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
get_filename_component(VITA3K_VENDOR_DIR "${EMUCOREV_BRIDGE_DIR}/ECV" ABSOLUTE)
set(VITA3K_CORE_DIR "${VITA3K_VENDOR_DIR}/ECV")

include("${EMUCOREV_BRIDGE_DIR}/cmake/CoreTargetFilter.cmake")

target_include_directories(ECV PRIVATE
    "${EMUCOREV_BRIDGE_DIR}/include"
    "${VITA3K_CORE_DIR}"
    "${VITA3K_CORE_DIR}/android/jni"
    "${VITA3K_CORE_DIR}/camera/include"
    "${VITA3K_CORE_DIR}/dialog/include"
    "${VITA3K_CORE_DIR}/ngs/include"
    "${VITA3K_VENDOR_DIR}/external/vita-toolchain/src"
    "${VITA3K_VENDOR_DIR}/external/concurrentqueue"
)

target_compile_definitions(ECV PRIVATE EMUCOREV_ANDROID_BRIDGE=1)

# Private research oracles (tools/ is git-ignored). Enabled only when the debug variant
# passes -DECV_ORACLE=ON AND the directory exists, so a fresh clone builds without it.
get_filename_component(ECV_ORACLE_HOOKS_DIR "${EMUCOREV_BRIDGE_DIR}/../../../../../tools/oracles/core-hooks" ABSOLUTE)
if(ECV_ORACLE AND EXISTS "${ECV_ORACLE_HOOKS_DIR}/ecv_oracle.h")
    file(GLOB ECV_ORACLE_SOURCES CONFIGURE_DEPENDS "${ECV_ORACLE_HOOKS_DIR}/*.cpp")
    target_sources(ECV PRIVATE ${ECV_ORACLE_SOURCES})
    foreach(oracle_target ECV kernel renderer mem audio ctrl touch app modules cpu display io)
        target_include_directories(${oracle_target} PRIVATE "${ECV_ORACLE_HOOKS_DIR}")
        target_compile_definitions(${oracle_target} PRIVATE ECV_ORACLE=1)
        # lab recorder (tools/oracles/core-hooks/ecv_prof.h): flicker provenance + wasted-work profiling, same debug-only condition
        target_compile_definitions(${oracle_target} PRIVATE ECV_LAB_PROF=1)
    endforeach()
    target_compile_definitions(dynarmic PRIVATE ECV_ORACLE=1)
    target_compile_definitions(mcl PRIVATE ECV_ORACLE=1)
    target_link_libraries(mcl PRIVATE log)
endif()

# Core static libraries that merge the EmuCoreV keyboard/mouse source state.
if(TARGET ctrl)
    target_include_directories(ctrl PRIVATE "${EMUCOREV_BRIDGE_DIR}/include")
endif()
if(TARGET app)
    target_include_directories(app PRIVATE "${EMUCOREV_BRIDGE_DIR}/include")
endif()
if(TARGET util)
    target_include_directories(util PRIVATE "${EMUCOREV_BRIDGE_DIR}/include")
endif()
if(TARGET renderer)
    target_include_directories(renderer PRIVATE "${EMUCOREV_BRIDGE_DIR}/include")
endif()

emucorev_filter_vita3k_target(ECV "${VITA3K_VENDOR_DIR}" "${VITA3K_CORE_DIR}")

# Drop the upstream file-dialog JNI from vita3k's shared library: it exports
# ECV_NativeBridge_Emulator_filedialogReturn, which our Kotlin
# Emulator (com.sbro.emucorev.core.vita) never calls. The replacement in
# host_dialog below owns both the host::dialog::filesystem implementation and
# our package's JNI symbol.
get_target_property(_emucorev_vita3k_sources ECV SOURCES)
if(_emucorev_vita3k_sources)
    list(FILTER _emucorev_vita3k_sources EXCLUDE REGEX "android/jni/filesystem_android\\.cpp$")
    set_target_properties(ECV PROPERTIES SOURCES "${_emucorev_vita3k_sources}")
endif()

# Replace host_dialog's Android source (the upstream copy was removed from the
# ECV tree to keep it vanilla). host_dialog still publishes
# host::dialog::filesystem to the rest of vita3k.
if(TARGET host_dialog)
    set_target_properties(host_dialog PROPERTIES
        SOURCES "${EMUCOREV_BRIDGE_DIR}/src/file_dialog_bridge.cpp"
    )
endif()

set(EMUCOREV_BRIDGE_SOURCES
    "${EMUCOREV_BRIDGE_DIR}/src/native_library_runtime.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/layer_contract.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/vita_install_bridge.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/guest_transfer_bridge.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/firmware_installer.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/runtime_bridge.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/live_resolution.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/stats_bridge.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/cheat_bridge.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/input_overlay_bridge.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/input_state.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/keyboard_mouse_bridge.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/native_lib_bridge.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate_bridge.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/archive.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/gpu_buffer_stream.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/memory_image.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/gpu_state_io.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/gxm_state_io.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/sysmem_state_io.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/display_state_io.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/kernel_base_io.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/kernel_module_validation.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/ngs_state_io.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/ngs_state_validation.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/services_state_io.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/services_state_host.cpp"
    "${EMUCOREV_BRIDGE_DIR}/src/savestate/savestate.cpp"
)

target_sources(ECV PRIVATE ${EMUCOREV_BRIDGE_SOURCES})
target_sources(ECV PRIVATE $<$<CONFIG:Debug>:${EMUCOREV_BRIDGE_DIR}/src/shell_firmware_research.cpp>)
target_include_directories(modules PRIVATE "${EMUCOREV_BRIDGE_DIR}/include")
target_link_libraries(ECV PRIVATE regmgr)
# guest_transfer_bridge.cpp: host network state (net), SceHttp download host (http)
target_link_libraries(ECV PRIVATE net http)
# firmware_installer.cpp decrypts PUP segments with OpenSSL.
target_link_libraries(ECV PRIVATE crypto)

# These private diagnostic archives expose no JNI API. Hide their symbols so
# section GC can discard unused logging/debug-server implementations in release.
target_link_options(ECV PRIVATE
    "$<$<NOT:$<CONFIG:Debug>>:-Wl,--exclude-libs,libspdlog.a:libgdbstub.a>"
)

# Built only on explicit request; exercise real guest APIs against the same
# shared core as the APK, without adding test entry points to the application.
# Debug only: the release core exports nothing but its JNI functions, and Gradle would build these there too.
if(ANDROID AND CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_executable(emucorev-core-tests EXCLUDE_FROM_ALL
        "${EMUCOREV_BRIDGE_DIR}/../../../test/core-api/core_api_tests.cpp")
    target_include_directories(emucorev-core-tests PRIVATE
        "$<TARGET_PROPERTY:ECV,INCLUDE_DIRECTORIES>"
        "${VITA3K_CORE_DIR}/modules"
        "${VITA3K_VENDOR_DIR}/external/LibAtrac9/C/src")
    target_link_libraries(emucorev-core-tests PRIVATE ECV googletest)
    target_compile_definitions(emucorev-core-tests PRIVATE
        "$<TARGET_PROPERTY:ECV,COMPILE_DEFINITIONS>")

    # The NGS reverb and PCM decoder against what they replaced (statically linked here, no emulator involved).
    add_executable(emucorev-ngs-parity EXCLUDE_FROM_ALL
        "${EMUCOREV_BRIDGE_DIR}/../../../test/core-api/ngs_parity_tests.cpp")
    target_include_directories(emucorev-ngs-parity PRIVATE "${VITA3K_CORE_DIR}/ngs/include")
    target_link_libraries(emucorev-ngs-parity PRIVATE ffmpeg googletest)
endif()

# Last: every target exists now.
include("${EMUCOREV_BRIDGE_DIR}/cmake/ReleaseOptimization.cmake")
