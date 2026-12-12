add_library(UniversalImageCodec SHARED
    CgBIFixer.hpp
    UniversalWicFrame.hpp
    UniversalWicFrame.cpp
    UniversalWicDecoder.hpp
    UniversalWicDecoder.cpp
    dllmain.cpp
    UniversalImageCodec.def
)

target_include_directories(UniversalImageCodec PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${ImageMagick_INCLUDE_DIRS}
)

target_link_libraries(UniversalImageCodec PRIVATE
    PkgConfig::VIPS
    ${ImageMagick_LIBRARIES}
    ZLIB::ZLIB
    windowscodecs
    ole32
    oleaut32
    uuid
    shlwapi
)

target_compile_definitions(UniversalImageCodec PRIVATE
    MAGICKCORE_HDRI_ENABLE=0
    MAGICKCORE_QUANTUM_DEPTH=16
)
