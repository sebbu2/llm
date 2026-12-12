add_library(UniversalImageCodec SHARED
    CgBIFixer.hpp
    MagickCompat.hpp
    UniversalWicFrame.hpp
    UniversalWicFrame.cpp
    UniversalWicDecoder.hpp
    UniversalWicDecoder.cpp
    dllmain.cpp
    UniversalImageCodec.def
)

target_include_directories(UniversalImageCodec PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(UniversalImageCodec PRIVATE
    PkgConfig::VIPS
    ZLIB::ZLIB
    windowscodecs
    ole32
    oleaut32
    uuid
    shlwapi
)

if(USE_GRAPHICSMAGICK)
    target_link_libraries(UniversalImageCodec PRIVATE PkgConfig::GRAPHICSMAGICK)
else()
    target_include_directories(UniversalImageCodec PRIVATE ${ImageMagick_INCLUDE_DIRS})
    target_link_libraries(UniversalImageCodec PRIVATE ${ImageMagick_LIBRARIES})
    target_compile_definitions(UniversalImageCodec PRIVATE MAGICKCORE_HDRI_ENABLE=0 MAGICKCORE_QUANTUM_DEPTH=16)
endif()
