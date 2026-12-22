cmake_minimum_required(VERSION 3.16)
project(openrgb_ambx_tests LANGUAGES CXX)

# Tests for the amBX wrapper, its game kits, LightFX and the shared sender. No game, no OpenRGB, no lights:
#   cmake -S . -B build -A Win32 && cmake --build build --config Release
#   ctest --test-dir build -C Release --output-on-failure
# host_game is not a test: put a built winmm.dll beside it and run it by hand.
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
enable_testing()

# As users get it: no log code
add_executable(lightfx_test ../../lightfx/tests/lightfx_test.cpp ../../lightfx/lightfx_shim/lightfx_shim.cpp
               ../../common/gw_source_name.cpp)
add_test(NAME lightfx COMMAND lightfx_test)
add_executable(sender_test ../../common/tests/sender_test.cpp ../../common/gw_udp_emit.cpp
               ../../common/gw_sdk_client.cpp)
target_compile_definitions(sender_test PRIVATE GW_TEST_SDK_PORT=6799)
add_test(NAME sender COMMAND sender_test)

add_executable(player_test player_test.cpp ../player/ambx_player.cpp)
add_test(NAME scripts COMMAND player_test)
add_executable(picture_test picture_test.cpp)
add_test(NAME picture COMMAND picture_test)
add_executable(haptics_test haptics_test.cpp)
add_test(NAME haptics COMMAND haptics_test)
add_executable(metamorphabet_test metamorphabet_test.cpp ../mods/metamorphabet/shim/meta_engine.cpp)
add_test(NAME metamorphabet COMMAND metamorphabet_test "${CMAKE_CURRENT_SOURCE_DIR}/../mods/metamorphabet/amBX")
add_executable(host_game host_game.cpp)
target_link_libraries(host_game PRIVATE winmm d3d11 user32 dxguid)

if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    set(GW_DEV_LOG ON) # the MOHA tests read what the dev copy logs
    add_subdirectory(../kits kits)
    add_executable(oblivion_test oblivion_test.cpp)
    add_test(NAME oblivion COMMAND oblivion_test)
    foreach(t moha_test moha_trace)
        add_executable(${t} ${t}.cpp ../ambx_com/ambx_gamehooks.cpp ../ambx_com/ambx_feel.cpp)
        target_include_directories(${t} PRIVATE ../ambx_com)
        target_compile_definitions(${t} PRIVATE AMBX_KIT_TEST GW_DEV_LOG)
        target_compile_options(${t} PRIVATE "/FI${CMAKE_CURRENT_SOURCE_DIR}/fake_clock.h")
        target_link_options(${t} PRIVATE /SAFESEH:NO) # the make-believe game has inline assembly
        add_dependencies(${t} moha)
    endforeach()
    add_test(NAME moha COMMAND moha_test "$<TARGET_FILE_DIR:moha>")
    add_test(NAME moha_other_build COMMAND moha_test "$<TARGET_FILE_DIR:moha>" other-build)
endif()
