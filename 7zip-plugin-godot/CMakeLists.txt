cmake_minimum_required(VERSION 3.16)
project(7zip_godot_plugin VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SEVENZIP_SDK_DIR "" CACHE PATH "Path to 7-Zip source / SDK root directory")

if(NOT SEVENZIP_SDK_DIR AND DEFINED ENV{SEVENZIP_SDK_DIR})
    set(SEVENZIP_SDK_DIR "$ENV{SEVENZIP_SDK_DIR}")
endif()

if(NOT SEVENZIP_SDK_DIR OR NOT EXISTS "${SEVENZIP_SDK_DIR}/CPP/7zip/Archive/IArchive.h")
    message(FATAL_ERROR "7-Zip SDK not found. Pass -DSEVENZIP_SDK_DIR=<dir containing CPP/7zip/Archive/IArchive.h>")
endif()
message(STATUS "Found 7-Zip SDK at: ${SEVENZIP_SDK_DIR}")

add_library(godot7z SHARED
    src/DllMain.cpp
    src/PckHandler.h
    src/PckHandler.cpp
    src/PckCrypto.h
    src/PckCrypto.cpp
    src/KeyFinder.h
    src/KeyFinder.cpp
    src/plugin.def
)

# Only the SDK headers are used: no 7-Zip .cpp is compiled or linked.
target_include_directories(godot7z PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    "${SEVENZIP_SDK_DIR}/CPP"
    "${SEVENZIP_SDK_DIR}/CPP/7zip"
)

set_target_properties(godot7z PROPERTIES
    OUTPUT_NAME "godot"
    PREFIX ""
)

if(WIN32)
    target_compile_definitions(godot7z PRIVATE UNICODE _UNICODE NOMINMAX)
    target_link_libraries(godot7z PRIVATE ole32 oleaut32 uuid)
endif()

if(MINGW)
	list(REMOVE_ITEM CMAKE_CXX_IMPLICIT_LINK_LIBRARIES "winpthread")
	find_library(WINPTHREAD_STATIC_LIB NAMES libwinpthread.a winpthread)
    target_link_options(godot7z PRIVATE
        -static-libgcc
        -static-libstdc++
		-no-pthread
    )
	target_link_libraries(godot7z PRIVATE
        -Wl,--whole-archive
        "${WINPTHREAD_STATIC_LIB}"
        -Wl,--no-whole-archive
    )
endif()
