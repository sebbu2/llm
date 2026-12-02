cmake_minimum_required(VERSION 3.13)
project(fslocate VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(fslocate
  src/main.c src/util.c src/io.c src/scan.c
  src/match.c src/re.c src/ntfs.c src/fat.c src/ext.c src/btrfs.c src/xfs.c src/hfs.c src/walk.c
  src/db.c src/mounts.c)

target_compile_definitions(fslocate PRIVATE FSL_VERSION="${PROJECT_VERSION}")

if(WIN32)
  target_compile_definitions(fslocate PRIVATE _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)
else()
  target_compile_definitions(fslocate PRIVATE _FILE_OFFSET_BITS=64 _DEFAULT_SOURCE)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(fslocate PRIVATE _GNU_SOURCE)
  endif()
endif()

if(MSVC)
  target_compile_options(fslocate PRIVATE /W3 /utf-8)
else()
  target_compile_options(fslocate PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

include(GNUInstallDirs)
install(TARGETS fslocate RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

# macOS universal binary:  cmake -B build -DCMAKE_OSX_ARCHITECTURES="x86_64;arm64"
