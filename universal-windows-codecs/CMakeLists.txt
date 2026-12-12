cmake_minimum_required(VERSION 3.21)
project(UniversalWindowsCodecs VERSION 1.0.0 LANGUAGES CXX CSharp)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT WIN32)
    message(FATAL_ERROR "UniversalWindowsCodecs targets Windows (WIC, Media Foundation, Windows Shell).")
endif()

add_definitions(-DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX)

# Find vcpkg packages
find_package(PkgConfig REQUIRED)
pkg_check_modules(VIPS REQUIRED IMPORTED_TARGET vips-cpp)
find_package(ImageMagick COMPONENTS Magick++ MagickCore REQUIRED)
find_package(ZLIB REQUIRED)
find_package(FFMPEG REQUIRED COMPONENTS avcodec avformat avutil swscale swresample)

# Add subprojects
add_subdirectory(UniversalImageCodec)
add_subdirectory(UniversalMediaMFT)
add_subdirectory(UniversalThumbnailHandler)
add_subdirectory(FormatInfoApp)

# Custom target to stage MSIX layout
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
    COMMENT "Staging files for MakeAppx.exe MSIX packaging"
)
