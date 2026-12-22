cmake_minimum_required(VERSION 3.16)
project(openrgb_chroma_shim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../common/dev_log.cmake)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: games run this DLL without a matching VC++ redistributable installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

# Colore (Corale.Colore) loads RzChromaSDK64.dll / RzChromaSDK.dll.
# Native Razer SDK games load RazerChromaSDK64.dll — copy/rename at install time if needed.
add_library(chroma_shim SHARED
    chroma_shim.cpp
    ../../common/gw_udp_emit.cpp
    ../../common/gw_sdk_client.cpp
    ../../common/gw_capture_log.cpp
    ../../common/gw_source_name.cpp
)
target_link_libraries(chroma_shim PRIVATE ws2_32 ole32)

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(_shim_out RzChromaSDK64)
else()
    set(_shim_out RzChromaSDK)
endif()

set_target_properties(chroma_shim PROPERTIES
    OUTPUT_NAME "${_shim_out}"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if(MSVC)
    set_target_properties(chroma_shim PROPERTIES
        LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/chroma_shim.def"
    )
endif()

# Modern CChromaEditor / Unity loads RzChromatic*.dll (same exports).
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(_chromatic_out RzChromatic64.dll)
else()
    set(_chromatic_out RzChromatic.dll)
endif()
add_custom_command(TARGET chroma_shim POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:chroma_shim>
        $<TARGET_FILE_DIR:chroma_shim>/${_chromatic_out}
    COMMENT "Also emit ${_chromatic_out} for post-2024 Chroma loaders"
)
