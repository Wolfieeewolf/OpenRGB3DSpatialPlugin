cmake_minimum_required(VERSION 3.16)
project(openrgb_logitech_led_shim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/dev_log.cmake)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: games run this DLL without a matching VC++ redistributable installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

# Games LoadLibrary LogitechLed.dll / LogitechLedEnginesWrapper.dll (same exports).
add_library(led_shim SHARED
    led_shim.cpp
    ../../common/gw_udp_emit.cpp
    ../../common/gw_sdk_client.cpp
    ../../common/gw_capture_log.cpp
    ../../common/gw_source_name.cpp
)
target_link_libraries(led_shim PRIVATE ws2_32 ole32)
target_include_directories(led_shim PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# Keep a single output name; install script also copies as EnginesWrapper when needed.
set_target_properties(led_shim PROPERTIES
    OUTPUT_NAME "LogitechLed"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if(MSVC)
    set_target_properties(led_shim PROPERTIES
        LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/led_shim.def"
    )
endif()
