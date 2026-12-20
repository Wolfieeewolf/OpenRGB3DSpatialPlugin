cmake_minimum_required(VERSION 3.16)
project(fxgen_probe LANGUAGES CXX)

# Test-pattern window for Philips' Gaming FXGen. Build both -A x64 (FXGen's
# x64 hooks, FxMeanColor) and -A Win32 (its win32 hooks and per-game Fx dlls).
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(fxgen_patterns fxgen_patterns.cpp)
set_target_properties(fxgen_patterns PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
if(MSVC)
    target_compile_options(fxgen_patterns PRIVATE /W4 /utf-8)
    target_compile_definitions(fxgen_patterns PRIVATE _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
endif()
