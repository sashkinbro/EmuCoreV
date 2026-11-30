add_library(
    http
    STATIC
    include/http/client.h
    include/http/protocol.h
    include/http/state.h
    src/client.cpp
    src/http.cpp
)

target_include_directories(http PUBLIC include)
target_link_libraries(http PUBLIC util)
target_link_libraries(http PRIVATE ssl)
if (WIN32)
    target_link_libraries(http PRIVATE winsock)
endif()
