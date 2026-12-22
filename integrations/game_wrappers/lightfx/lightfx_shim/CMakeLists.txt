cmake_minimum_required(VERSION 3.16)
project(openrgb_lightfx_shim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/dev_log.cmake)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: games run this DLL without a matching VC++ redistributable installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

# Games LoadLibrary LightFX.dll (often Win32 for older AlienFX titles).
add_library(lightfx_shim SHARED
    lightfx_shim.cpp
    ../../common/gw_udp_emit.cpp
    ../../common/gw_sdk_client.cpp
    ../../common/gw_capture_log.cpp
    ../../common/gw_source_name.cpp
)
target_link_libraries(lightfx_shim PRIVATE ws2_32 ole32)
target_include_directories(lightfx_shim PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

set_target_properties(lightfx_shim PROPERTIES
    OUTPUT_NAME "LightFX"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if(MSVC)
    set_target_properties(lightfx_shim PROPERTIES
        LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/lightfx_shim.def"
    )
endif()
