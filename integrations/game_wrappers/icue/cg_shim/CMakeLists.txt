cmake_minimum_required(VERSION 3.16)
project(openrgb_cgsdk_shim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/dev_log.cmake)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

# One source; two output names — games ship 2015 and/or 2017 DLL filenames.
function(add_cgsdk_target target_name output_name)
    add_library(${target_name} SHARED
        cg_shim.cpp
        ../../common/gw_udp_emit.cpp
        ../../common/gw_sdk_client.cpp
        ../../common/gw_capture_log.cpp
        ../../common/gw_source_name.cpp
    )
    target_link_libraries(${target_name} PRIVATE ws2_32)
    target_include_directories(${target_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(${target_name} PROPERTIES
        OUTPUT_NAME "${output_name}"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        PREFIX ""
    )
    if(MSVC)
        set_target_properties(${target_name} PROPERTIES
            LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/cg_shim.def"
        )
    endif()
endfunction()

add_cgsdk_target(cgsdk_shim_2015 "CgSDK.x64_2015")
add_cgsdk_target(cgsdk_shim_2017 "CgSDK.x64_2017")
