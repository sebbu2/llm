add_library(UniversalMediaMFT SHARED
    OpticalDiscMenuEngine.hpp
    OpticalDiscMenuEngine.cpp
    FFmpegMFT.hpp
    FFmpegMFT.cpp
    FFmpegByteStreamHandler.hpp
    FFmpegByteStreamHandler.cpp
    dllmain.cpp
    UniversalMediaMFT.def
)

target_include_directories(UniversalMediaMFT PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${FFMPEG_INCLUDE_DIRS}
)

target_link_libraries(UniversalMediaMFT PRIVATE
    ${FFMPEG_LIBRARIES}
    mf
    mfplat
    mfuuid
    mfreadwrite
    ole32
    oleaut32
    uuid
    shlwapi
)

if(ENABLE_OPTICAL_DISC_STACK)
    target_link_libraries(UniversalMediaMFT PRIVATE
        PkgConfig::LIBDVDCSS
        PkgConfig::LIBDVDREAD
        PkgConfig::LIBDVDNAV
        PkgConfig::LIBBLURAY
        PkgConfig::LIBAACS
        PkgConfig::LIBBDPLUS
        PkgConfig::LIBDVBPSI
        PkgConfig::LIBDVBCSA
    )
endif()
