cmake_minimum_required(VERSION 3.16)
project(openrgb_gw_session_watch LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(gw_session_watch WIN32
    gw_session_watch.cpp
    ../gw_sdk_client.cpp
)
target_link_libraries(gw_session_watch PRIVATE ws2_32 user32)
set_target_properties(gw_session_watch PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
