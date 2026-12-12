add_library(UniversalThumbnailHandler SHARED
    UniversalThumbnailProvider.hpp
    UniversalThumbnailProvider.cpp
    dllmain.cpp
    UniversalThumbnailHandler.def
)

target_include_directories(UniversalThumbnailHandler PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/UniversalImageCodec
    ${FFMPEG_INCLUDE_DIRS}
)

target_link_libraries(UniversalThumbnailHandler PRIVATE
    PkgConfig::VIPS
    ${FFMPEG_LIBRARIES}
    ZLIB::ZLIB
    shell32
    shlwapi
    gdi32
    ole32
    uuid
)

if(USE_GRAPHICSMAGICK)
    target_link_libraries(UniversalThumbnailHandler PRIVATE PkgConfig::GRAPHICSMAGICK)
else()
    target_include_directories(UniversalThumbnailHandler PRIVATE ${ImageMagick_INCLUDE_DIRS})
    target_link_libraries(UniversalThumbnailHandler PRIVATE ${ImageMagick_LIBRARIES})
    target_compile_definitions(UniversalThumbnailHandler PRIVATE MAGICKCORE_HDRI_ENABLE=0 MAGICKCORE_QUANTUM_DEPTH=16)
endif()
