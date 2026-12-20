cmake_minimum_required(VERSION 3.16)
project(openrgb_ambx_hooks LANGUAGES CXX)

# Win32 only — Gaming FXGen / Audio FXGen / System are 32-bit. Build with -A Win32.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(AMBX_HOOK_COMMON
    soft_emit.cpp
    ../cube/ambx_cube.cpp
    ../cube/ambx_mean.cpp
    ../../common/gw_udp_emit.cpp
    ../../common/gw_sdk_client.cpp
    ../../common/gw_capture_log.cpp
)

function(ambx_hook_dll name)
    add_library(${name} SHARED ${ARGN} ${AMBX_HOOK_COMMON})
    target_link_libraries(${name} PRIVATE ws2_32 gdi32 user32)
    # Only amBXEngineWMP builds the player; the capture-only hooks leave its call out.
    if(NOT name STREQUAL "amBXEngineWMP")
        target_compile_definitions(${name} PRIVATE AMBX_CUBE_NO_PLAYER)
    endif()
    set_target_properties(${name} PROPERTIES
        OUTPUT_NAME "${name}"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        PREFIX ""
    )
endfunction()

ambx_hook_dll(FxMeanColor FxMeanColor.cpp)

function(ambx_forward_dll name desktop)
    ambx_hook_dll(${name} forward_interceptor.cpp)
    target_compile_definitions(${name} PRIVATE
        AMBX_HOOK_DLL_NAME=L"${name}.dll"
        AMBX_HOOK_DESKTOP=${desktop}
    )
endfunction()

ambx_forward_dll(Dx9Interceptor 0)
ambx_forward_dll(Dx8Interceptor 0)
ambx_forward_dll(Dx10Interceptor 0)
ambx_forward_dll(OpenGLInterceptor 0)

ambx_hook_dll(amBXEngineWMP
    amBXEngineWMP.cpp
    ../cube/ambx_engine.cpp
    ../player/ambx_player.cpp
    ../player/ambx_bn.cpp
    ../player/ambx_hh.cpp
)
target_link_libraries(amBXEngineWMP PRIVATE ole32)
if(MSVC)
    set_target_properties(amBXEngineWMP PROPERTIES
        LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/amBXEngineWMP.def"
    )
endif()

ambx_hook_dll(amBX_IPCClient amBX_IPCClient.cpp)
if(MSVC)
    set_target_properties(amBX_IPCClient PROPERTIES
        LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/amBX_IPCClient.def"
    )
endif()
