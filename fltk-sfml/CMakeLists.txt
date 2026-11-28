cmake_minimum_required(VERSION 3.24)

project(FLTK_SFML VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(FLTK 1.4 REQUIRED)
find_package(SFML 3.1.0 EXACT COMPONENTS Graphics Window System CONFIG REQUIRED)

add_executable(fltk-sfml
    src/main.cpp
    src/MainWindow.cpp
    src/SFMLView.cpp
)

# FLTK's package exports differ slightly between distributions. Prefer its
# imported target when present, otherwise use the variables from FindFLTK.
if(TARGET fltk::fltk)
    target_link_libraries(fltk-sfml PRIVATE fltk::fltk)
elseif(TARGET FLTK::FLTK)
    target_link_libraries(fltk-sfml PRIVATE FLTK::FLTK)
else()
    target_include_directories(fltk-sfml PRIVATE ${FLTK_INCLUDE_DIR} ${FLTK_INCLUDE_DIRS})
    target_link_libraries(fltk-sfml PRIVATE ${FLTK_LIBRARIES})
endif()

target_link_libraries(fltk-sfml PRIVATE
    SFML::Graphics
    SFML::Window
    SFML::System
)

target_include_directories(fltk-sfml PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

# Keep the sample asset available in the build tree on all platforms.
file(COPY ${CMAKE_CURRENT_SOURCE_DIR}/assets DESTINATION ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(fltk-sfml PRIVATE
    "ASSET_DIR=\"${CMAKE_CURRENT_BINARY_DIR}/assets\""
)

if(MSVC)
    target_compile_options(fltk-sfml PRIVATE /W4 /permissive-)
else()
    target_compile_options(fltk-sfml PRIVATE -Wall -Wextra -Wpedantic)
endif()
