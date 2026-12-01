set(VITA3K_ORG_NAME "Vita3K")
set(VITA3K_APP_NAME "Vita3K")
set(VITA3K_APP_VER_HI 0)
set(VITA3K_APP_VER_MID 2)
set(VITA3K_APP_VER_LO 1)
set(VITA3K_APP_VERSION "v${VITA3K_APP_VER_HI}.${VITA3K_APP_VER_MID}.${VITA3K_APP_VER_LO}")
set(EMUCOREV_APP_NAME "EmuCoreV")
set(EMUCOREV_APP_VERSION "${EMUCOREV_VERSION_MAJOR}.${EMUCOREV_VERSION_MINOR}")
set(EMUCOREV_CORE_VERSION "ECV ${EMUCOREV_APP_VERSION}")
set(EMUCOREV_UPSTREAM_VERSION "Vita3K ${VITA3K_APP_VERSION}")
if(ANDROID)
	# Android has no consumer of the upstream version string and uses its own storage paths;
	# keep the origin out of the shipped library (it stays credited in README.md and licence headers).
	set(EMUCOREV_UPSTREAM_VERSION "")
	set(VITA3K_ORG_NAME "EmuCoreV")
	set(VITA3K_APP_NAME "ECV")
endif()

# The version stamp (ecv.log "initialize_session", window title) comes from git at configure time. Re-run configure whenever
# HEAD moves (commit, checkout, reset, worktree switch) so an IDE build that reuses an old configure never ships a stale hash.
execute_process(
	COMMAND git rev-parse --path-format=absolute --git-path logs/HEAD
	WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
	OUTPUT_VARIABLE GIT_HEAD_LOG
	OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(
	COMMAND git rev-parse --path-format=absolute --git-path HEAD
	WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
	OUTPUT_VARIABLE GIT_HEAD_FILE
	OUTPUT_STRIP_TRAILING_WHITESPACE)
foreach(git_file IN ITEMS "${GIT_HEAD_LOG}" "${GIT_HEAD_FILE}")
	if(NOT git_file STREQUAL "" AND EXISTS "${git_file}")
		set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${git_file}")
	endif()
endforeach()

execute_process(
	COMMAND git rev-list HEAD --count
	WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
	OUTPUT_VARIABLE GIT_COUNT
	OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(
	COMMAND git rev-parse --short HEAD
	WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
	OUTPUT_VARIABLE GIT_HASH
	OUTPUT_STRIP_TRAILING_WHITESPACE)

# Value is different when is PR
if("$ENV{GITHUB_EVENT_NAME}" STREQUAL "pull_request")
	set(GIT_BRANCH "$ENV{GITHUB_HEAD_REF}")
	if(WIN32)
		set(CMD powershell "(Get-Content $ENV{GITHUB_EVENT_PATH} | ConvertFrom-Json).pull_request.head.repo.html_url")
	else()
		set(CMD bash -c "jq .pull_request.head.repo.html_url $ENV{GITHUB_EVENT_PATH} | tr -d \\\" ")
	endif()
else()
	execute_process(
		COMMAND git rev-parse --abbrev-ref HEAD
		WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
		OUTPUT_VARIABLE GIT_BRANCH
		OUTPUT_STRIP_TRAILING_WHITESPACE)
	set(CMD git config --get remote.origin.url)
endif()

execute_process(COMMAND ${CMD}
	WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
	OUTPUT_VARIABLE GIT_REPO
	OUTPUT_STRIP_TRAILING_WHITESPACE)

set(VITA3K_OFFICIAL_UPDATE_BUILD 0)

if (NOT GIT_REPO STREQUAL "")
	string(FIND ${GIT_REPO} "git@github.com:" IS_GIT_SSH)
	if (IS_GIT_SSH EQUAL 0)
		string(REPLACE "git@github.com:" "" GIT_REPO ${GIT_REPO})
	else()
		string(REPLACE "https://github.com/" "" GIT_REPO ${GIT_REPO})
	endif()
	string(REPLACE "/" ";" GIT_REPO ${GIT_REPO})
	list(POP_BACK GIT_REPO)
endif()

if(GIT_HASH STREQUAL "")
	set(VITA3K_GIT_REV "Development version")
	set(GIT_COUNT 0)
elseif((GIT_REPO STREQUAL "Vita3K") AND ((GIT_BRANCH STREQUAL "master") OR (GIT_BRANCH STREQUAL "HEAD")))
	set(VITA3K_GIT_REV "${GIT_HASH}")
	set(VITA3K_OFFICIAL_UPDATE_BUILD 1)
else()
	set(VITA3K_GIT_REV "${GIT_HASH}-${GIT_REPO}/${GIT_BRANCH}")
endif()

file(WRITE ${CMAKE_BINARY_DIR}/ECV/config/gitver.h
	"#define ECV_VER_HI ${EMUCOREV_VERSION_MAJOR}\n"
	"#define ECV_VER_MID ${EMUCOREV_VERSION_MINOR}\n"
	"#define ECV_VER_LO ${EMUCOREV_VERSION_PATCH}\n"
	"#define APP_VER_HI ${VITA3K_APP_VER_HI}\n"
	"#define APP_VER_MID ${VITA3K_APP_VER_MID}\n"
	"#define APP_VER_LO ${VITA3K_APP_VER_LO}\n"
	"#define APP_NUMBER ${GIT_COUNT}\n"
)

include_directories(${CMAKE_BINARY_DIR}/ECV/config)

get_boost()

include_directories(${Boost_INCLUDE_DIRS})

set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT MSVC)
	add_compile_options(-Wformat -Werror=format-security -Werror=return-type)
endif()

add_subdirectory(app)
add_subdirectory(audio)
add_subdirectory(camera)
add_subdirectory(cheat)
add_subdirectory(input)
add_subdirectory(config)
add_subdirectory(cpu)
add_subdirectory(ctrl)
add_subdirectory(codec)
add_subdirectory(compat)
add_subdirectory(dialog)
add_subdirectory(display)
add_subdirectory(features)
add_subdirectory(gxm)
add_subdirectory(hostio)
add_subdirectory(ime)
add_subdirectory(net)
add_subdirectory(ngs)
add_subdirectory(np)
add_subdirectory(emuenv)
add_subdirectory(http)
add_subdirectory(io)
add_subdirectory(kernel)
add_subdirectory(lang)
add_subdirectory(mem)
add_subdirectory(patch)
add_subdirectory(module)
add_subdirectory(modules)
add_subdirectory(motion)
add_subdirectory(nids)
add_subdirectory(overlay)
add_subdirectory(regmgr)
add_subdirectory(renderer)
add_subdirectory(rtc)
add_subdirectory(shader)
add_subdirectory(threads)
add_subdirectory(touch)
add_subdirectory(util)
add_subdirectory(gdbstub)
add_subdirectory(packages)
add_subdirectory(vkutil)

if(ANDROID)
	add_library(ECV SHARED
		android/jni/jni_util.cpp
		android/jni/filesystem_android.cpp
		android/jni/main_android.cpp
		android/jni/native_host.cpp
		android/jni/native_bootstrap.cpp
		android/jni/native_config.cpp
		android/jni/native_drivers.cpp
		android/jni/native_users.cpp
		android/jni/native_apps.cpp
		android/jni/native_trophies.cpp
		android/jni/native_install.cpp
		android/jni/native_session.cpp
		android/jni/input_overlay.cpp
		android/jni/ime.cpp
		interface.cpp
		session/app_actions.cpp
		session/ime_control.cpp
		session/launch.cpp
		session/session.cpp
		session/touch_commands.cpp
		session/virtual_pad.cpp
		performance.cpp
	)
	target_include_directories(ECV PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
	target_link_libraries(ECV PRIVATE pugixml::pugixml android)

	if(CMAKE_BUILD_TYPE STREQUAL "Release")
		# the static libraries below must not export their symbols
		set(LIBS_TO_EXCLUDE
			"libboost_atomic.a"
			"libboost_container.a"
			"libboost_date_time.a"
			"libboost_exception.a"
			"libboost_filesystem.a"
			"libboost_program_options.a"
			"libboost_regex.a"
			"libboost_system.a"
			"libssl.a"
			"libfmt.a"
			"libcrypto.a"
			"libavcodec.a"
			"libavdevice.a"
			"libavfilter.a"
			"libavformat.a"
			"libavutil.a"
			"libswresample.a"
			"libswscale.a"
			)
		set(LIBS_TO_EXCLUDE_FLAG "")
		foreach(lib IN LISTS LIBS_TO_EXCLUDE)
			string(APPEND LIBS_TO_EXCLUDE_FLAG " -Wl,--exclude-libs,${lib}")
		endforeach()
		set_target_properties(ECV PROPERTIES LINK_FLAGS "${LIBS_TO_EXCLUDE_FLAG}")
	endif()
endif()

target_link_libraries(ECV PRIVATE app hostio audio cheat codec compat config cppcommon ctrl dialog display ime lang gdbstub gxm io miniz modules motion packages patch renderer shader touch util psvpfsparser)
set_target_properties(ECV PROPERTIES OUTPUT_NAME ECV)

add_custom_command(
	TARGET ECV
	POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/../data" "${CMAKE_CURRENT_SOURCE_DIR}/../android/app/assets/data"
	COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/shaders-builtin" "${CMAKE_CURRENT_SOURCE_DIR}/../android/app/assets/shaders-builtin"
	COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/icons" "${CMAKE_CURRENT_SOURCE_DIR}/../android/app/assets/icons"
)

if(TRACY_ENABLE_ON_CORE_COMPONENTS)
	# Enable Tracy profiling on the main compilation target
	target_link_libraries(ECV PRIVATE tracy)
endif()
