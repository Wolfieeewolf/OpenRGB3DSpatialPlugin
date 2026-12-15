cmake_minimum_required(VERSION 3.16)
project(openrgb_ambx_bridge LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(ambx_bridge_watch WIN32 ambx_bridge_watch.cpp)
target_link_libraries(ambx_bridge_watch PRIVATE user32)
set_target_properties(ambx_bridge_watch PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
