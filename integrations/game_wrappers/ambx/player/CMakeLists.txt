cmake_minimum_required(VERSION 3.16)
project(openrgb_ambx_play LANGUAGES CXX)

# ambx_play.exe: plays amBX script files (.amBX_bn, markup) to the plugin over the
# OpenRGB SDK :6742 (--udp), for testing lights without a game. Build with -A Win32.
set(CMAKE_CXX_STANDARD 17)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/dev_log.cmake)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(ambx_play
    ambx_play.cpp
    ambx_player.cpp
    ambx_bn.cpp
    ambx_hh.cpp
    ambx_xor.cpp
    ../cube/ambx_cube.cpp
    ../../common/gw_udp_emit.cpp
    ../../common/gw_sdk_client.cpp
    ../../common/gw_capture_log.cpp
)
target_compile_definitions(ambx_play PRIVATE AMBX_PLAY_UDP)
target_link_libraries(ambx_play PRIVATE ws2_32)
set_target_properties(ambx_play PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
