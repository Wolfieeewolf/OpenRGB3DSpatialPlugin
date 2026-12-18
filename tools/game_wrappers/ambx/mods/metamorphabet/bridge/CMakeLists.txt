# SPDX-License-Identifier: GPL-2.0-only
# Metamorphabet amBX bridge. Build 32-bit (-A Win32): it loads the 32-bit ambxrt.dll.
cmake_minimum_required(VERSION 3.20)
project(meta_bridge CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
add_executable(meta_bridge meta_bridge.cpp)
target_link_libraries(meta_bridge PRIVATE ws2_32)
if(MSVC)
    target_compile_options(meta_bridge PRIVATE /W4 /utf-8)
    set_property(TARGET meta_bridge PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()
