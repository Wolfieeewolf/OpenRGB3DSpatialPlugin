cmake_minimum_required(VERSION 3.16)
project(openrgb_ambx_shim LANGUAGES CXX)

# Philips amBX redistributable is Win32-only. Build with -A Win32.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(ambx_shim SHARED
    ambx_shim.cpp
    ../player/ambx_player.cpp
    ../../common/gw_udp_emit.cpp
    ../../common/gw_capture_log.cpp
)
target_link_libraries(ambx_shim PRIVATE ws2_32)

set_target_properties(ambx_shim PROPERTIES
    OUTPUT_NAME "ambxrt"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if(MSVC)
    set_target_properties(ambx_shim PROPERTIES
        LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/ambx_shim.def"
    )
endif()

# Command-line player: plays decoded amBX markup files, prints frames,
# --udp streams them to the Game wrapper capture effect.
add_executable(ambx_play
    ../player/ambx_play.cpp
    ../player/ambx_player.cpp
    ../../common/gw_udp_emit.cpp
)
target_compile_definitions(ambx_play PRIVATE AMBX_PLAY_UDP)
target_link_libraries(ambx_play PRIVATE ws2_32)
set_target_properties(ambx_play PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
