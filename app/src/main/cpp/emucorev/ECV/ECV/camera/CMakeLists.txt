add_library(
	camera
	STATIC
	src/camera.cpp
	src/capture_android.cpp
)

target_include_directories(camera PUBLIC include)
target_link_libraries(camera PRIVATE config rtc stb util)
if(ANDROID)
	# Camera2 NDK + image reader for the host camera, ANativeWindow for the image dataspace.
	target_link_libraries(camera PRIVATE camera2ndk mediandk nativewindow android log)
endif()
