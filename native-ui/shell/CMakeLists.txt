# SPDX-FileCopyrightText: 2026 EmuCore Team
# SPDX-License-Identifier: GPL-2.0-or-later

cmake_minimum_required(VERSION 3.22)
project(EmuCoreVNativeShell LANGUAGES C CXX)

# LTO for the release build types (the Android release ships as RelWithDebInfo), as the core does; debug builds stay fast to link.
# CMake's Android IPO link options name the gold linker, which the NDK no longer ships (https://gitlab.kitware.com/cmake/cmake/-/issues/21772).
string(REPLACE "-fuse-ld=gold" "" CMAKE_CXX_LINK_OPTIONS_IPO "${CMAKE_CXX_LINK_OPTIONS_IPO}")
string(REPLACE "-fuse-ld=gold" "" CMAKE_C_LINK_OPTIONS_IPO "${CMAKE_C_LINK_OPTIONS_IPO}")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)

add_subdirectory(.. native-ui)
add_library(native_app_glue STATIC "${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c")
target_include_directories(native_app_glue PUBLIC "${ANDROID_NDK}/sources/android/native_app_glue")
# Theme BGM decoder: LibAtrac9 (MIT), vendored with the Vita3K tree; only the
# codec sources are compiled, no emulator code.
set(LIBATRAC9_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../app/src/main/cpp/emucorev/ECV/external/LibAtrac9/C/src")
file(GLOB LIBATRAC9_SOURCES "${LIBATRAC9_DIR}/*.c")
add_library(shell_atrac9 STATIC ${LIBATRAC9_SOURCES})
target_include_directories(shell_atrac9 PUBLIC "${LIBATRAC9_DIR}")
add_library(emucorev_shell SHARED src/main/cpp/shell.cpp src/main/cpp/at9_decode.cpp)
target_compile_features(emucorev_shell PRIVATE cxx_std_20)
target_compile_options(emucorev_shell PRIVATE -Wall -Wextra -Werror -fno-fast-math -ffp-contract=off)
target_link_options(emucorev_shell PRIVATE "-uANativeActivity_onCreate")
target_link_libraries(emucorev_shell PRIVATE shell_atrac9 native_app_glue emucorev_paf emucorev_paf_gles android log EGL)
# Firmware asset extractor entry (FirmwarePack.kt): builds the resource pack on the device.
add_library(emucorev_packjni SHARED src/main/cpp/pack_jni.cpp)
target_compile_features(emucorev_packjni PRIVATE cxx_std_20)
target_compile_options(emucorev_packjni PRIVATE -Wall -Wextra -Werror -fno-fast-math -ffp-contract=off)
target_link_libraries(emucorev_packjni PRIVATE emucorev_extract log)
