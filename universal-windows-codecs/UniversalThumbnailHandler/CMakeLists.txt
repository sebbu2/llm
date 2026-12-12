add_library(UniversalThumbnailHandler SHARED
    UniversalThumbnailProvider.hpp
    UniversalThumbnailProvider.cpp
    dllmain.cpp
    UniversalThumbnailHandler.def
)

target_include_directories(UniversalThumbnailHandler PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/UniversalImageCodec
    ${ImageMagick_INCLUDE_DIRS}
    ${FFMPEG_INCLUDE_DIRS}
)

target_link_libraries(UniversalThumbnailHandler PRIVATE
    PkgConfig::VIPS
    ${ImageMagick_LIBRARIES}
    ${FFMPEG_LIBRARIES}
    ZLIB::ZLIB
    shell32
    shlwapi
    gdi32
    ole32
    uuid
)
