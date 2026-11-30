cmake_minimum_required(VERSION 3.16)
project(7zip_rpgmaker_plugin VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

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

add_library(rpgmaker7z SHARED
    src/DllMain.cpp
    src/Guid.h
    src/RpgCrypto.h
    src/RpgCrypto.cpp
    src/MarshalJson.h
    src/MarshalJson.cpp
    src/LzString.h
    src/LzString.cpp
    src/SaveCodec.h
    src/SaveCodec.cpp
    src/SaveHandler.h
    src/SaveHandler.cpp
    src/RgssContainer.h
    src/RgssContainer.cpp
    src/ArchiveHandler.h
    src/ArchiveHandler.cpp
    src/plugin.def
)

target_include_directories(rpgmaker7z PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(SEVENZIP_SDK_DIR AND EXISTS "${SEVENZIP_SDK_DIR}/CPP/7zip/Archive/IArchive.h")
    message(STATUS "Found 7-Zip SDK at: ${SEVENZIP_SDK_DIR}")
    target_compile_definitions(rpgmaker7z PRIVATE HAS_SEVENZIP_SDK=1)
    target_include_directories(rpgmaker7z PRIVATE
        "${SEVENZIP_SDK_DIR}/CPP"
        "${SEVENZIP_SDK_DIR}/CPP/7zip"
    )
else()
    message(STATUS "7-Zip SDK not found; using built-in standalone compatibility headers (compat/7zip_compat.h)")
    target_compile_definitions(rpgmaker7z PRIVATE HAS_SEVENZIP_SDK=0)
    target_include_directories(rpgmaker7z PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/compat
    )
endif()

set_target_properties(rpgmaker7z PROPERTIES
    OUTPUT_NAME "rpgmaker"
    PREFIX ""
)

if(WIN32)
    target_compile_definitions(rpgmaker7z PRIVATE UNICODE _UNICODE NOMINMAX)
endif()

if(MINGW)
	list(REMOVE_ITEM CMAKE_CXX_IMPLICIT_LINK_LIBRARIES "winpthread")
	find_library(WINPTHREAD_STATIC_LIB NAMES libwinpthread.a winpthread)
    target_link_options(rpgmaker7z PRIVATE
        -static-libgcc
        -static-libstdc++
		-no-pthread
    )
	target_link_libraries(rpgmaker7z PRIVATE
        -Wl,--whole-archive
        "${WINPTHREAD_STATIC_LIB}"
        -Wl,--no-whole-archive
    )
    #if(WINPTHREAD_STATIC_LIB)
    #    target_link_libraries(rpgmaker7z PRIVATE "${WINPTHREAD_STATIC_LIB}")
    #else()
    #    target_link_libraries(rpgmaker7z PRIVATE -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
    #endif()
endif()
