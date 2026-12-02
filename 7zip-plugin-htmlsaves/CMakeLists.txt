# 7-Zip plugin for .save / .savesbundle (Twine/SugarCube, Potato VN Engine, ...)
#
# Toolchains: MSVC (generator "Visual Studio 18 2026", needs CMake >= 4.2) and MSYS2 g++ (MinGW).
# The format core + tests build without the 7-Zip SDK; the plugin DLL needs it:
#   -DSEVENZIP_SDK_DIR=<7-Zip or LZMA SDK root containing CPP/7zip/Archive/IArchive.h>
# (or set the SEVENZIP_SDK_DIR / LZMA_SDK_DIR environment variable)
cmake_minimum_required(VERSION 3.24)
project(saves7z VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(SAVES_BUILD_TESTS "Build the unit tests and fixture tool" ON)
option(SAVES_E2E_7Z "Register the end-to-end test that drives a real 7z with the plugin installed" OFF)
set(POTATO_SAMPLES_DIR "" CACHE PATH "Optional: directory of real Potato saves to round-trip in the unit tests")

# ---- static runtime so the DLL has no extra dependencies (MSVC) ---------------------------
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

function(saves_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /W3)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

# ---- zlib: prefer an installed static zlib, otherwise download one --------------------------
set(ZLIB_USE_STATIC_LIBS ON)
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
    message(STATUS "Using zlib: ${ZLIB_LIBRARIES}")
else()
    message(STATUS "zlib not found; fetching zlib 1.3.1 (needs network access)")
    include(FetchContent)
    set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_STATIC ON CACHE BOOL "" FORCE)
    FetchContent_Declare(zlib
        URL https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(zlib)
    target_include_directories(zlibstatic PUBLIC
        $<BUILD_INTERFACE:${zlib_SOURCE_DIR}> $<BUILD_INTERFACE:${zlib_BINARY_DIR}>)
    add_library(ZLIB::ZLIB ALIAS zlibstatic)
endif()

# ---- format core (no 7-Zip dependency) -------------------------------------------------------
add_library(savefmt STATIC
    src/savefmt.cpp
    src/lzstring.cpp
    src/potato.cpp
    include/savefmt.h
)
target_include_directories(savefmt PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(savefmt PUBLIC ZLIB::ZLIB)
saves_warnings(savefmt)
set_target_properties(savefmt PROPERTIES POSITION_INDEPENDENT_CODE ON)

# ---- tests -----------------------------------------------------------------------------------
if(SAVES_BUILD_TESTS)
    enable_testing()

    add_executable(test_savefmt tests/test_savefmt.cpp)
    target_link_libraries(test_savefmt PRIVATE savefmt)
    target_compile_definitions(test_savefmt PRIVATE
        TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
    saves_warnings(test_savefmt)
    add_test(NAME savefmt COMMAND test_savefmt)
    if(POTATO_SAMPLES_DIR)
        set_tests_properties(savefmt PROPERTIES ENVIRONMENT "POTATO_SAMPLES_DIR=${POTATO_SAMPLES_DIR}")
    endif()

    # builds fixture bundles with the same core the plugin uses
    add_executable(savetool tools/savetool.cpp)
    target_link_libraries(savetool PRIVATE savefmt)

    if(SAVES_E2E_7Z)
        find_program(BASH_EXE bash)
        find_program(SEVENZIP_EXE NAMES 7z 7zz)
        if(BASH_EXE AND SEVENZIP_EXE)
            add_test(NAME roundtrip_7z
                COMMAND ${CMAKE_COMMAND} -E env
                        "SEVENZIP=${SEVENZIP_EXE}" "SAVETOOL=$<TARGET_FILE:savetool>"
                        ${BASH_EXE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/roundtrip_7z.sh)
        else()
            message(WARNING "SAVES_E2E_7Z: need bash and 7z on PATH; end-to-end test not registered")
        endif()
    endif()
endif()

# ---- 7-Zip SDK discovery (same scheme as the other 7-Zip plugin) -------------------------------
set(SEVENZIP_SDK_DIR "" CACHE PATH "Path to 7-Zip / LZMA SDK root directory")
set(LZMA_SDK_DIR "" CACHE PATH "Alias for 7-Zip / LZMA SDK root directory")

if(NOT SEVENZIP_SDK_DIR AND LZMA_SDK_DIR)
    set(SEVENZIP_SDK_DIR "${LZMA_SDK_DIR}")
endif()

if(NOT SEVENZIP_SDK_DIR)
    if(DEFINED ENV{SEVENZIP_SDK_DIR} AND EXISTS "$ENV{SEVENZIP_SDK_DIR}")
        set(SEVENZIP_SDK_DIR "$ENV{SEVENZIP_SDK_DIR}")
    elseif(DEFINED ENV{LZMA_SDK_DIR} AND EXISTS "$ENV{LZMA_SDK_DIR}")
        set(SEVENZIP_SDK_DIR "$ENV{LZMA_SDK_DIR}")
    else()
        set(_candidate_dirs
            "C:/7zip-sdk"
            "C:/lzma-sdk"
            "C:/Program Files/7-Zip-SDK"
            "/usr/local/include/7zip"
            "/opt/7zip-sdk"
        )
        foreach(_dir IN LISTS _candidate_dirs)
            if(EXISTS "${_dir}/CPP/7zip/Archive/IArchive.h")
                set(SEVENZIP_SDK_DIR "${_dir}")
                break()
            endif()
        endforeach()
    endif()
endif()

# ---- the plugin DLL ----------------------------------------------------------------------------
if(WIN32 AND SEVENZIP_SDK_DIR AND EXISTS "${SEVENZIP_SDK_DIR}/CPP/7zip/Archive/IArchive.h")
    message(STATUS "Found 7-Zip SDK at: ${SEVENZIP_SDK_DIR}")

    add_library(saves7z SHARED
        src/DllMain.cpp
        src/SaveHandler.h
        src/SaveHandler.cpp
        src/plugin.def
    )
    target_include_directories(saves7z PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        "${SEVENZIP_SDK_DIR}/CPP"
        "${SEVENZIP_SDK_DIR}/CPP/7zip"
    )
    target_link_libraries(saves7z PRIVATE savefmt oleaut32 ole32 uuid)
    target_compile_definitions(saves7z PRIVATE UNICODE _UNICODE NOMINMAX)
    saves_warnings(saves7z)
    set_target_properties(saves7z PROPERTIES
        OUTPUT_NAME "saves"   # => Formats/saves.dll
        PREFIX ""
    )

    if(MINGW)
        # Same recipe as the other plugin: no libstdc++/libgcc/winpthread DLL dependencies.
        list(REMOVE_ITEM CMAKE_CXX_IMPLICIT_LINK_LIBRARIES "winpthread")
        find_library(WINPTHREAD_STATIC_LIB NAMES libwinpthread.a winpthread)
        target_link_options(saves7z PRIVATE
            -static-libgcc
            -static-libstdc++
            -no-pthread
        )
        if(WINPTHREAD_STATIC_LIB)
            target_link_libraries(saves7z PRIVATE
                -Wl,--whole-archive
                "${WINPTHREAD_STATIC_LIB}"
                -Wl,--no-whole-archive
            )
        endif()
    endif()
else()
    message(STATUS "Plugin DLL not configured: needs Windows and a 7-Zip SDK "
                   "(-DSEVENZIP_SDK_DIR=...). Core library and tests are still built.")
endif()
