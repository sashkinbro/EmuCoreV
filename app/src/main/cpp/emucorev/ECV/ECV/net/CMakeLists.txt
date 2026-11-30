add_library(
    net
    STATIC
    include/net/epoll.h
    include/net/functions.h
    include/net/host_network.h
    include/net/state.h
    include/net/types.h
    include/net/socket.h
    src/net.cpp
    src/host_network.cpp
    src/epoll.cpp
    src/posixsocket.cpp
    src/p2psocket.cpp
)

target_include_directories(net PUBLIC include)
target_link_libraries(net PUBLIC emuenv mem np)
if (WIN32)
    target_link_libraries(net PRIVATE winsock)
endif()
