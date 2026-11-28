cmake_minimum_required(VERSION 3.20)
project(RpgMakerBridge LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(version SHARED
    version.def
    src/dllmain.cpp
    src/version_proxy.cpp
    src/ipc_server.cpp
    src/engines/nwjs_bridge.cpp
    src/engines/rgss_bridge.cpp
    src/engines/rm2k_bridge.cpp
)

target_include_directories(version PRIVATE src)
target_link_libraries(version PRIVATE winhttp psapi ws2_32)

if(MSVC)
    target_compile_options(version PRIVATE /EHa)
endif()

set_target_properties(version PROPERTIES
    PREFIX ""
    OUTPUT_NAME "version"
)
