add_library(UniversalMediaMFT SHARED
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
