add_library(
    audio
    STATIC
    src/audio.cpp
    src/audio_output.cpp
    src/capture.cpp
    src/impl/aaudio_audio.cpp)

target_include_directories(audio PUBLIC include)
target_link_libraries(audio PRIVATE kernel util aaudio)
