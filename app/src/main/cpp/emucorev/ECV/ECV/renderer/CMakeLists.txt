add_library(
	renderer
	STATIC
	src/vulkan/allocator.cpp
	src/vulkan/context.cpp
	src/vulkan/context_snapshot.cpp
	src/vulkan/creation.cpp
	src/vulkan/gpu_caps.cpp
	src/vulkan/gxm_to_vulkan.cpp
	src/vulkan/msaa.cpp
	src/vulkan/native_buffer.cpp
	src/vulkan/pipeline_cache.cpp
	src/vulkan/renderer.cpp
	src/vulkan/scene.cpp
	src/vulkan/overlay_renderer.cpp
	src/vulkan/frame_gen.cpp
	src/vulkan/screen_filters.cpp
	src/vulkan/screen_renderer.cpp
	src/vulkan/surface_cache.cpp
	src/vulkan/surface_cache_snapshot.cpp
	src/vulkan/surface_cache_snapshot_codec.cpp
	src/vulkan/sync_state.cpp
	src/vulkan/sampler_support.cpp
	src/vulkan/texture.cpp
	src/vulkan/yuv_convert.cpp
	src/vulkan/tex_decode.cpp

	src/texture/cache.cpp
	src/texture/format.cpp
	src/texture/palette.cpp
	src/texture/bc_decode.cpp
	src/texture/replacement.cpp
	src/texture/yuv.cpp

	src/android_adpf.cpp
	src/command_snapshot.cpp
	src/finish.cpp
	src/batch.cpp
	src/creation.cpp
	src/renderer.cpp
	src/scene.cpp
	src/shaders.cpp
	src/state_set.cpp
	src/sync.cpp
	src/transfer.cpp
)

target_include_directories(renderer PUBLIC include)

# Identity of the recipes in the prewarm list (pipeline-list-*.dat): a hash of the sources that lay out the
# recorded draw state and give its values their meaning. The recipes outlive an app update that touches none of
# them; a change of how pipeline_cache.cpp reads a recipe is announced by prewarm_recipe_version there.
get_filename_component(ECV_CORE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(PIPELINE_RECIPE_INPUTS
	"${CMAKE_CURRENT_SOURCE_DIR}/include/renderer/types.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/include/renderer/gxm_types.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/include/renderer/pipeline_prewarm.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/include/renderer/vulkan/depth_stencil_model.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/include/renderer/vulkan/gxm_to_vulkan.h"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan/gxm_to_vulkan.cpp"
	"${ECV_CORE_DIR}/gxm/include/gxm/types.h")
set(PIPELINE_RECIPE_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/pipeline_recipe_generated.h")
string(REPLACE ";" "|" PIPELINE_RECIPE_INPUTS_ARG "${PIPELINE_RECIPE_INPUTS}")
add_custom_command(
	OUTPUT "${PIPELINE_RECIPE_HEADER}"
	COMMAND ${CMAKE_COMMAND} "-DINPUTS=${PIPELINE_RECIPE_INPUTS_ARG}" "-DROOT=${ECV_CORE_DIR}" "-DNAME=ECV_PIPELINE_RECIPE_HASH" "-DOUT=${PIPELINE_RECIPE_HEADER}" -P "${ECV_CORE_DIR}/shader/cmake/translator_hash.cmake"
	DEPENDS ${PIPELINE_RECIPE_INPUTS} "${ECV_CORE_DIR}/shader/cmake/translator_hash.cmake"
	COMMENT "Hashing pipeline recipe sources"
	VERBATIM)
target_sources(renderer PRIVATE "${PIPELINE_RECIPE_HEADER}")
set_source_files_properties(src/vulkan/pipeline_cache.cpp PROPERTIES OBJECT_DEPENDS "${PIPELINE_RECIPE_HEADER}")
target_include_directories(renderer PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(renderer PUBLIC display mem stb shader threads config util vkutil overlay)
target_link_libraries(renderer PRIVATE dialog ddspp hostio stb ffmpeg xxHash::xxhash concurrentqueue)

if(ANDROID)
	target_link_libraries(renderer PRIVATE android adrenotools)
endif()

if(APPLE)
	target_sources(renderer PRIVATE src/vulkan/metal_layer.mm)
	target_link_libraries(renderer PRIVATE "-framework QuartzCore" "-framework Cocoa")
endif()

if(X11_FOUND)
	target_link_libraries(renderer PRIVATE ${X11_LIBRARIES})
	target_include_directories(renderer PRIVATE ${X11_INCLUDE_DIR})
endif()

if(WAYLAND_FOUND)
	target_link_libraries(renderer PRIVATE ${WAYLAND_LIBRARIES})
	target_include_directories(renderer PRIVATE ${WAYLAND_INCLUDE_DIRS})
endif()

if ("${CMAKE_CXX_COMPILER_ID}" MATCHES "Clang")
	# silence all vma warnings
	target_compile_options(renderer PRIVATE "-Wno-nullability-completeness")
endif()

# Host test of the depth/stencil model (header only, no Vulkan calls)
if(NOT ANDROID)
	add_executable(renderer-ds-model-tests tests/depth_stencil_model_tests.cpp)
	target_link_libraries(renderer-ds-model-tests PRIVATE renderer googletest)
	add_test(NAME renderer_ds_model COMMAND renderer-ds-model-tests)
endif()

# Marshmallow Tracy linking
if(TRACY_ENABLE_ON_CORE_COMPONENTS)
	target_link_libraries(renderer PRIVATE tracy)
endif()

# EmuCoreV RetroArch Slang post-processing backend (Vulkan/librashader).
include("${CMAKE_CURRENT_LIST_DIR}/../../../src/shaders/RetroArchShaderCMakeHook.cmake")
