
cmake_minimum_required(VERSION 3.20)

project(FLTK_SFML LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(FLTK REQUIRED)
find_package(SFML 2.6 COMPONENTS graphics window system REQUIRED)

add_executable(fltk-sfml
    src/main.cpp
    src/MainWindow.cpp
    src/SFMLView.cpp
)

target_include_directories(fltk-sfml PRIVATE
    ${FLTK_INCLUDE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(fltk-sfml PRIVATE
    ${FLTK_LIBRARIES}
    sfml-graphics
    sfml-window
    sfml-system
)

file(COPY assets DESTINATION ${CMAKE_BINARY_DIR})

