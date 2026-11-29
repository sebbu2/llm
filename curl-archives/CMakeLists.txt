cmake_minimum_required(VERSION 3.16)
project(curl_archive_range CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(CURL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(libzip CONFIG QUIET)
find_package(LibArchive QUIET)

set(SEVENZIP_SDK_DIR "" CACHE PATH "Path to extracted LZMA/7-Zip SDK (root or C/ directory)")
if(NOT SEVENZIP_SDK_DIR AND DEFINED ENV{SEVENZIP_SDK_DIR})
    set(SEVENZIP_SDK_DIR "$ENV{SEVENZIP_SDK_DIR}" CACHE PATH "" FORCE)
endif()
if(NOT SEVENZIP_SDK_DIR)
    foreach(cand
        "${CMAKE_SOURCE_DIR}/lzma2606"
        "${CMAKE_SOURCE_DIR}/7zip_sdk"
        "D:/Share/htdocs/llm/curl-archives/lzma2606"
    )
        if(EXISTS "${cand}/C/7z.h" OR EXISTS "${cand}/7z.h")
            set(SEVENZIP_SDK_DIR "${cand}" CACHE PATH "" FORCE)
            break()
        endif()
    endforeach()
endif()

set(SEVENZIP_C_DIR "")
if(SEVENZIP_SDK_DIR)
    if(EXISTS "${SEVENZIP_SDK_DIR}/C/7z.h")
        set(SEVENZIP_C_DIR "${SEVENZIP_SDK_DIR}/C")
    elseif(EXISTS "${SEVENZIP_SDK_DIR}/7z.h")
        set(SEVENZIP_C_DIR "${SEVENZIP_SDK_DIR}")
    endif()
endif()

set(7ZIP_SDK_SOURCES "")
if(SEVENZIP_C_DIR)
    foreach(src_name
        7zAlloc.c
        7zArcIn.c
        7zBuf.c
        7zBuf2.c
        7zCrc.c
        7zCrcOpt.c
        7zDec.c
        7zStream.c
        Bcj2.c
        Bra.c
        Bra86.c
        BraIA64.c
        CpuArch.c
        Delta.c
        LzmaDec.c
        Lzma2Dec.c
    )
        if(EXISTS "${SEVENZIP_C_DIR}/${src_name}")
            list(APPEND 7ZIP_SDK_SOURCES "${SEVENZIP_C_DIR}/${src_name}")
        endif()
    endforeach()
endif()

add_executable(curl_archive
    src/main.cpp
    src/curlrc.hpp
    src/curlrc.cpp
    src/http_range_reader.hpp
    src/http_range_reader.cpp
    src/seek_index.hpp
    src/seek_index.cpp
    src/archive_engine.hpp
    src/archive_engine.cpp
    ${7ZIP_SDK_SOURCES}
)

target_link_libraries(curl_archive PRIVATE CURL::libcurl ZLIB::ZLIB)

if(libzip_FOUND)
    target_compile_definitions(curl_archive PRIVATE HAVE_LIBZIP=1)
    target_link_libraries(curl_archive PRIVATE libzip::zip)
endif()

if(LibArchive_FOUND)
    target_compile_definitions(curl_archive PRIVATE HAVE_LIBARCHIVE=1)
    target_link_libraries(curl_archive PRIVATE LibArchive::LibArchive)
endif()

if(7ZIP_SDK_SOURCES)
    message(STATUS "Using 7-Zip/LZMA SDK from: ${SEVENZIP_C_DIR}")
    target_compile_definitions(curl_archive PRIVATE HAVE_7ZIP_SDK=1)
    target_include_directories(curl_archive PRIVATE "${SEVENZIP_C_DIR}")
endif()