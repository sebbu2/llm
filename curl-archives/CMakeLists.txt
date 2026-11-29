cmake_minimum_required(VERSION 3.16)
project(curl_archive_range CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(CURL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(libzip CONFIG QUIET)
find_package(LibArchive QUIET)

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

# Optional: link 7-Zip / LZMA SDK C/C++ library if present
find_path(LZMA_SDK_INCLUDE_DIR NAMES 7z.h 7zAlloc.h 7zBuf.h 7zCrc.h 7zFile.h 7zPpmd8.h)
find_library(LZMA_SDK_LIB NAMES 7z lzma)
if(LZMA_SDK_INCLUDE_DIR AND LZMA_SDK_LIB)
    target_compile_definitions(curl_archive PRIVATE HAVE_7ZIP_SDK=1)
    target_include_directories(curl_archive PRIVATE ${LZMA_SDK_INCLUDE_DIR})
    target_link_libraries(curl_archive PRIVATE ${LZMA_SDK_LIB})
endif()