cmake_minimum_required(VERSION 3.16)
project(openrgb_ambx_soft LANGUAGES CXX)

# Win32 — GDI grab + GW01 emit for Illuminate/FXGen-style software plane.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(ambx_soft_capture
    ambx_soft.cpp
    ../cube/ambx_cube.cpp
    ../cube/ambx_mean.cpp
    ../player/ambx_player.cpp
    ../../common/gw_udp_emit.cpp
    ../../common/gw_sdk_client.cpp
    ../../common/gw_capture_log.cpp
)
target_link_libraries(ambx_soft_capture PRIVATE ws2_32 user32 gdi32 ole32)
set_target_properties(ambx_soft_capture PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
