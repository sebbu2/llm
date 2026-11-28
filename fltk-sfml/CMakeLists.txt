
cmake_minimum_required(VERSION 3.24)

project(FLTK_SFML VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(FLTK 1.4 REQUIRED)
find_package(SFML 3.1 COMPONENTS Graphics Window System CONFIG REQUIRED)

add_executable(fltk-sfml
    src/main.cpp
    src/MainWindow.cpp
    src/SFMLView.cpp
)

target_include_directories(fltk-sfml PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${FLTK_INCLUDE_DIR}
)

target_link_libraries(fltk-sfml PRIVATE
    ${FLTK_LIBRARIES}
    SFML::Graphics
    SFML::Window
    SFML::System
)

target_compile_definitions(fltk-sfml PRIVATE
    ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
)

if(WIN32)
    target_compile_definitions(fltk-sfml PRIVATE NOMINMAX)
endif()

