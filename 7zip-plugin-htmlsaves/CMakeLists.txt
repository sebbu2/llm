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
option(SAVES_BUILD_PLUGIN "Build the 7-Zip plugin (saves.dll / saves.so)" ON)
option(SAVES_FETCH_7ZIP_SDK "Download the LZMA SDK when no SDK is found (needs network access)" ON)
set(SEVENZIP_SDK_VERSION "2501" CACHE STRING "LZMA SDK version to download: 2501 = 25.01 (needs >= 23.01)")
set(SEVENZIP_SDK_DIR "" CACHE PATH "Path to 7-Zip / LZMA SDK root directory")
set(LZMA_SDK_DIR "" CACHE PATH "Alias for 7-Zip / LZMA SDK root directory")
set(SEVENZIP_PLUGIN_DIR "" CACHE PATH "Where the install-plugin target copies the plugin (default: <7-Zip>/Formats on Windows)")

if(SAVES_BUILD_PLUGIN)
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

    # Nothing found: download the LZMA SDK (it ships the CPP/ headers the plugin needs).
    if((NOT SEVENZIP_SDK_DIR OR NOT EXISTS "${SEVENZIP_SDK_DIR}/CPP/7zip/Archive/IArchive.h")
       AND SAVES_FETCH_7ZIP_SDK)
        message(STATUS "No 7-Zip SDK found; downloading LZMA SDK ${SEVENZIP_SDK_VERSION}")
        include(FetchContent)
        FetchContent_Declare(lzmasdk
            URL https://www.7-zip.org/a/lzma${SEVENZIP_SDK_VERSION}.7z
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        FetchContent_MakeAvailable(lzmasdk)   # the SDK has no CMakeLists: this only downloads/extracts
        set(SEVENZIP_SDK_DIR "${lzmasdk_SOURCE_DIR}")
    endif()

    if(NOT SEVENZIP_SDK_DIR OR NOT EXISTS "${SEVENZIP_SDK_DIR}/CPP/7zip/Archive/IArchive.h")
        message(FATAL_ERROR
            "The 7-Zip plugin needs the 7-Zip/LZMA SDK (>= 23.01) but none was found.\n"
            "  - pass -DSEVENZIP_SDK_DIR=<dir containing CPP/7zip/Archive/IArchive.h>, or\n"
            "  - keep -DSAVES_FETCH_7ZIP_SDK=ON (default) with network access, or\n"
            "  - configure with -DSAVES_BUILD_PLUGIN=OFF to build only the core library and tests.")
    endif()
    message(STATUS "Using 7-Zip SDK at: ${SEVENZIP_SDK_DIR}")

    # ---- the plugin: saves.dll (Windows) / saves.so (Linux, macOS) -------------------------
    set(_plugin_sources src/DllMain.cpp src/SaveHandler.h src/SaveHandler.cpp)
    if(WIN32)
        add_library(saves7z SHARED ${_plugin_sources} src/plugin.def)
    else()
        # BSTR helpers (SysAllocString & co) come from oleaut32 on Windows, from the SDK elsewhere
        add_library(saves7z MODULE ${_plugin_sources} "${SEVENZIP_SDK_DIR}/CPP/Common/MyWindows.cpp")
    endif()
    target_include_directories(saves7z PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        "${SEVENZIP_SDK_DIR}/CPP"
        "${SEVENZIP_SDK_DIR}/CPP/7zip"
    )
    target_link_libraries(saves7z PRIVATE savefmt)
    saves_warnings(saves7z)
    set_target_properties(saves7z PROPERTIES
        OUTPUT_NAME "saves"   # => saves.dll / saves.so
        PREFIX ""
    )
    if(WIN32)
        target_link_libraries(saves7z PRIVATE oleaut32 ole32 uuid)
        target_compile_definitions(saves7z PRIVATE UNICODE _UNICODE NOMINMAX)
    else()
        set_target_properties(saves7z PROPERTIES SUFFIX ".so")
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            target_link_options(saves7z PRIVATE -static-libgcc -static-libstdc++)
        endif()
    endif()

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

    # ---- install-plugin: copy into the folder 7-Zip scans for format plugins -------------------
    if(NOT SEVENZIP_PLUGIN_DIR)
        if(WIN32)
            if(DEFINED ENV{ProgramW6432})
                set(_pf "$ENV{ProgramW6432}")
            else()
                set(_pf "$ENV{ProgramFiles}")
            endif()
            file(TO_CMAKE_PATH "${_pf}/7-Zip/Formats" SEVENZIP_PLUGIN_DIR)
        endif()
    endif()
    if(SEVENZIP_PLUGIN_DIR)
        add_custom_target(install-plugin
            COMMAND ${CMAKE_COMMAND} -E make_directory "${SEVENZIP_PLUGIN_DIR}"
            COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:saves7z>" "${SEVENZIP_PLUGIN_DIR}"
            DEPENDS saves7z
            COMMENT "Installing $<TARGET_FILE_NAME:saves7z> into ${SEVENZIP_PLUGIN_DIR}")
    else()
        message(STATUS "Set -DSEVENZIP_PLUGIN_DIR=<dir> to enable the install-plugin target")
    endif()
    install(TARGETS saves7z RUNTIME DESTINATION Formats LIBRARY DESTINATION Formats)
endif()
