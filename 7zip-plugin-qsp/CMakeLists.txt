cmake_minimum_required(VERSION 3.16)
project(Qsp7zPlugin VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(QspFormat SHARED
    src/QspHandler.cpp
    src/DllExports.cpp
)

target_include_directories(QspFormat PRIVATE include src)

if(WIN32)
    # 7-Zip attend une DLL sans préfixe "lib" dans le dossier Formats/
    set_target_properties(QspFormat PROPERTIES
        PREFIX ""
        OUTPUT_NAME "Qsp"
        SUFFIX ".dll"
    )
    target_compile_definitions(QspFormat PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
    target_link_libraries(QspFormat PRIVATE oleaut32 uuid)
else()
    # Pour 7zz sous Linux / macOS
    set_target_properties(QspFormat PROPERTIES
        PREFIX ""
        OUTPUT_NAME "Qsp"
    )
endif()
