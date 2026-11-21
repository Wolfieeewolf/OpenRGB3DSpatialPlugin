cmake_minimum_required(VERSION 3.16)
project(openrgb_ambx_shim LANGUAGES CXX)

# Philips amBX redistributable is Win32-only. Build with -A Win32.
add_library(ambx_shim SHARED
    ambx_shim.cpp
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
