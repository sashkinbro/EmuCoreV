# EmuCoreV project
# Copyright (C) 2026 EmuCoreV team
# SPDX-License-Identifier: GPL-2.0-or-later
#
# How the optimised core is compiled and linked. Included after every target exists.
# - ThinLTO for every target (USE_LTO sets it for the core; the targets made before that are added here).
# - The parts that run while a game is played are compiled with -O3; parsers, installers and the like stay at -O2.
# - The link step optimises at the same level, and calls through a vtable with one possible target become direct calls.
# - Instructions are ordered for a big Cortex core. The minimum stays ARMv8.0: no -march or -mcpu here.
if(NOT ANDROID OR NOT CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo)$" OR USE_LTO STREQUAL "NEVER")
    return()
endif()

function(emucorev_collect_targets directory result)
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(child IN LISTS children)
        emucorev_collect_targets("${child}" child_targets)
        list(APPEND targets ${child_targets})
    endforeach()
    set(${result} "${targets}" PARENT_SCOPE)
endfunction()

emucorev_collect_targets("${CMAKE_SOURCE_DIR}" emucorev_all_targets)
foreach(target IN LISTS emucorev_all_targets)
    get_target_property(type ${target} TYPE)
    if(NOT type MATCHES "^(STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY|EXECUTABLE)$")
        continue()
    endif()
    set_property(TARGET ${target} PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
    # Every object must agree on this one, or the linker refuses to mix them.
    target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:-fwhole-program-vtables>")
    if(NOT type MATCHES "^(STATIC_LIBRARY|OBJECT_LIBRARY)$")
        target_link_options(${target} PRIVATE -fwhole-program-vtables "LINKER:--lto-O3")
    endif()
endforeach()

set(emucorev_hot_targets
    ECV app audio codec cpu ctrl display dynarmic emuenv fmt gxm hostio io kernel libatrac9 mcl mem modules motion ngs
    overlay renderer rtc shader touch util vkutil xxhash)
foreach(target IN LISTS emucorev_hot_targets)
    if(NOT TARGET ${target})
        message(FATAL_ERROR "ReleaseOptimization: there is no target ${target}")
    endif()
    target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:-O3;-mtune=cortex-a76>")
endforeach()
target_link_options(ECV PRIVATE -mtune=cortex-a76)

# Profile-guided optimisation: the compiler learns from played games which ways of the code are hot.
# "use" takes the profile kept beside this file; "generate" (lab only) makes the build that writes it.
# A profile fits only the code it was taken from: functions changed since then are compiled as without it.
set(ECV_PGO "use" CACHE STRING "Profile-guided optimisation: OFF, generate or use")
set(emucorev_profile "${CMAKE_CURRENT_LIST_DIR}/profile/ecv.profdata")
if(ECV_PGO STREQUAL "generate")
    set(emucorev_profile_writer "${CMAKE_CURRENT_LIST_DIR}/../../../../../../tools/oracles/pgo/pgo_profile.cpp")
    target_sources(ECV PRIVATE "${emucorev_profile_writer}")
    # Atomic: the threads of the emulator run the same functions at the same time.
    set(emucorev_profile_flags -fprofile-generate -fprofile-update=atomic)
    target_link_options(ECV PRIVATE -fprofile-generate)
elseif(ECV_PGO STREQUAL "use" AND EXISTS "${emucorev_profile}")
    # The compiler does not tell CMake that it read the profile. A copy named after its contents makes a new
    # profile a new command line, which compiles the objects again.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${emucorev_profile}")
    file(SHA256 "${emucorev_profile}" emucorev_profile_hash)
    set(emucorev_profile_copy "${CMAKE_BINARY_DIR}/pgo/${emucorev_profile_hash}.profdata")
    configure_file("${emucorev_profile}" "${emucorev_profile_copy}" COPYONLY)
    set(emucorev_profile_flags "-fprofile-use=${emucorev_profile_copy}"
        -Wno-profile-instr-out-of-date -Wno-profile-instr-unprofiled -Wno-backend-plugin)
endif()
if(emucorev_profile_flags)
    foreach(target IN LISTS emucorev_hot_targets)
        foreach(flag IN LISTS emucorev_profile_flags)
            target_compile_options(${target} PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:${flag}>")
        endforeach()
    endforeach()
endif()
