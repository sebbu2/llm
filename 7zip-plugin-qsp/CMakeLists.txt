cmake_minimum_required(VERSION 3.16)
project(Qsp7zPlugin VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(QspFormat SHARED
    src/QspHandler.cpp
    src/DllExports.cpp
)

target_include_directories(QspFormat PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

set_target_properties(QspFormat PROPERTIES
    OUTPUT_NAME "Qsp"
    PREFIX ""
)

if(WIN32)
    target_compile_definitions(QspFormat PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0601)
    set_target_properties(QspFormat PROPERTIES SUFFIX ".dll")
    target_link_libraries(QspFormat PRIVATE oleaut32 uuid)
endif()

if(MINGW)
    list(REMOVE_ITEM CMAKE_CXX_IMPLICIT_LINK_LIBRARIES "winpthread")
    list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES "winpthread")

    set(CMAKE_SHARED_LINKER_FLAGS
        "${CMAKE_SHARED_LINKER_FLAGS} -static -static-libgcc -static-libstdc++ -Wl,-Bstatic -l:libwinpthread.a"
    )
    set(CMAKE_EXE_LINKER_FLAGS
        "${CMAKE_EXE_LINKER_FLAGS} -static -static-libgcc -static-libstdc++ -Wl,-Bstatic -l:libwinpthread.a"
    )
endif()
