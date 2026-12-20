cmake_minimum_required(VERSION 3.16)
project(openrgb_ambx_link LANGUAGES CXX)

# Win32 only — Zinc/Flash games load 32-bit amBXLink.dll. Build with -A Win32.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(ambx_link SHARED
    ambx_link.cpp
    ../cube/ambx_cube.cpp
    ../cube/ambx_engine.cpp
    ../player/ambx_player.cpp
    ../player/ambx_bn.cpp
    ../player/ambx_hh.cpp
    ../../common/gw_udp_emit.cpp
    ../../common/gw_sdk_client.cpp
    ../../common/gw_capture_log.cpp
)
target_link_libraries(ambx_link PRIVATE ws2_32)

set_target_properties(ambx_link PROPERTIES
    OUTPUT_NAME "amBXLink"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    PREFIX ""
)

if(MSVC)
    set_target_properties(ambx_link PROPERTIES
        LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/ambx_link.def"
    )
endif()
