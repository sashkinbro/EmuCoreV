add_library(
	hostio
	STATIC
	include/hostio/hostio.h
	src/hostio.cpp
	src/sensors.cpp
	src/window.cpp
)

target_include_directories(hostio PUBLIC include)
target_link_libraries(hostio PRIVATE util)
if(ANDROID)
	target_link_libraries(hostio PRIVATE android)
endif()
