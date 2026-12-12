cmake_minimum_required(VERSION 3.21)
project(UniversalWindowsCodecs VERSION 1.1.0 LANGUAGES CXX CSharp)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
    message(FATAL_ERROR "UniversalWindowsCodecs targets Windows (WIC, Media Foundation, Windows Shell).")
endif()

option(USE_GRAPHICSMAGICK "Use GraphicsMagick++ instead of ImageMagick++" OFF)
option(ENABLE_OPTICAL_DISC_STACK "Enable libdvdcss, libaacs, libbluray, libdvdnav, libdvdread, libdvbpsi, libdvbcsa, libbdplus & CD-Video/DVD/Blu-ray/HD-DVD menus" ON)

# Reproducible / Deterministic Build Flags
if(MSVC)
    add_compile_options(/Brepro /ZH:SHA_256 /experimental:deterministic)
    add_link_options(/Brepro /NOCOFFGRPINFO)
endif()

add_definitions(-DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX)

find_package(PkgConfig REQUIRED)
pkg_check_modules(VIPS REQUIRED IMPORTED_TARGET vips-cpp)
find_package(ZLIB REQUIRED)
find_package(FFMPEG REQUIRED COMPONENTS avcodec avformat avutil swscale swresample)

if(USE_GRAPHICSMAGICK)
    message(STATUS "Backend Engine: libvips + GraphicsMagick++ + FFmpeg")
    pkg_check_modules(GRAPHICSMAGICK REQUIRED IMPORTED_TARGET GraphicsMagick++)
    add_compile_definitions(USE_GRAPHICSMAGICK=1)
else()
    message(STATUS "Backend Engine: libvips + ImageMagick++ + FFmpeg")
    find_package(ImageMagick COMPONENTS Magick++ MagickCore REQUIRED)
    add_compile_definitions(USE_GRAPHICSMAGICK=0)
endif()

if(ENABLE_OPTICAL_DISC_STACK)
    message(STATUS "Optical & Broadcast Stack: libdvdcss, libaacs, libbluray, libdvdnav, libdvdread, libdvbpsi, libdvbcsa, libbdplus")
    add_compile_definitions(ENABLE_OPTICAL_DISC_STACK=1)

    pkg_check_modules(LIBDVDCSS REQUIRED IMPORTED_TARGET libdvdcss)
    pkg_check_modules(LIBDVDREAD REQUIRED IMPORTED_TARGET libdvdread)
    pkg_check_modules(LIBDVDNAV REQUIRED IMPORTED_TARGET libdvdnav)
    pkg_check_modules(LIBBLURAY REQUIRED IMPORTED_TARGET libbluray)
    pkg_check_modules(LIBAACS REQUIRED IMPORTED_TARGET libaacs)
    pkg_check_modules(LIBBDPLUS REQUIRED IMPORTED_TARGET libbdplus)
    pkg_check_modules(LIBDVBPSI REQUIRED IMPORTED_TARGET libdvbpsi)
    pkg_check_modules(LIBDVBCSA REQUIRED IMPORTED_TARGET libdvbcsa)
else()
    add_compile_definitions(ENABLE_OPTICAL_DISC_STACK=0)
endif()

add_subdirectory(UniversalImageCodec)
add_subdirectory(UniversalMediaMFT)
add_subdirectory(UniversalThumbnailHandler)
add_subdirectory(FormatInfoApp)

# Stage deterministic MSIX layout
set(MSIX_STAGE_DIR "${CMAKE_BINARY_DIR}/msix_stage")
add_custom_target(StageMSIX ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${MSIX_STAGE_DIR}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${MSIX_STAGE_DIR}/Assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:UniversalImageCodec>" "${MSIX_STAGE_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:UniversalMediaMFT>" "${MSIX_STAGE_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:UniversalThumbnailHandler>" "${MSIX_STAGE_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:FormatInfoApp>" "${MSIX_STAGE_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/Packaging/Package.appxmanifest" "${MSIX_STAGE_DIR}/AppxManifest.xml"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/Packaging/Assets" "${MSIX_STAGE_DIR}/Assets"
    DEPENDS UniversalImageCodec UniversalMediaMFT UniversalThumbnailHandler FormatInfoApp
    COMMENT "Staging deterministic MSIX package layout"
)
