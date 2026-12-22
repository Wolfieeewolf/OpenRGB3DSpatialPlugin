cmake_minimum_required(VERSION 3.16)
project(openrgb_ambx_kits LANGUAGES CXX)

# Game kits: one small DLL + .fx file per game, for the "ambx_kit" folder beside winmm.dll.
# Same bits as the game (all kits so far: -A Win32).
set(CMAKE_CXX_STANDARD 17)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/dev_log.cmake)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Nothing to install: the Microsoft runtime is inside the file. A game that lacked it
# would not start at all with this DLL beside it.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "These games are 32-bit: configure with -A Win32")
endif()

foreach(kit moha assassins_creed oblivion)
    add_library(${kit} SHARED ${kit}/${kit}_kit.cpp)
    set_target_properties(${kit} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    add_custom_command(TARGET ${kit} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/${kit}/${kit}.fx" "$<TARGET_FILE_DIR:${kit}>")
endforeach()
