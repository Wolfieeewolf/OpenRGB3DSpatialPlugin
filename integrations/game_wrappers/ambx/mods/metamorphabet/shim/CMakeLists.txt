# SPDX-License-Identifier: GPL-2.0-or-later
# Metamorphabet amBX mod shim: dinput8.dll beside Metamorphabet.exe (32-bit game: build -A Win32).
# Sends lights, fans and rumble straight to the OpenRGB plugin through the SDK server.
cmake_minimum_required(VERSION 3.20)
project(metamorphabet_ambx_shim CXX)
set(CMAKE_CXX_STANDARD 17)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../../common/dev_log.cmake)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(AMBX ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
add_library(metamorphabet_shim SHARED
    meta_shim.cpp
    meta_engine.cpp
    ${AMBX}/cube/ambx_cube.cpp
    ${AMBX}/player/ambx_player.cpp
    ${AMBX}/../common/gw_udp_emit.cpp
    ${AMBX}/../common/gw_sdk_client.cpp
    ${AMBX}/../common/gw_capture_log.cpp
)
target_link_libraries(metamorphabet_shim PRIVATE ws2_32)
set_target_properties(metamorphabet_shim PROPERTIES
    OUTPUT_NAME "dinput8"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
if(MSVC)
    target_compile_options(metamorphabet_shim PRIVATE /utf-8)
    set_property(TARGET metamorphabet_shim PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    set_target_properties(metamorphabet_shim PROPERTIES LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/dinput8.def")
endif()
