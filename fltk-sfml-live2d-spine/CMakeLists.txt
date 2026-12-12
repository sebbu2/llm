cmake_minimum_required(VERSION 3.24)
project(FLTK_SFML_Live2D_Spine VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
find_package(FLTK 1.4 REQUIRED)
find_package(SFML 3 COMPONENTS Graphics Window System REQUIRED)
find_package(OpenGL REQUIRED)
find_package(GLEW REQUIRED)

# Live2D Cubism SDK
set(CUBISM_ROOT "d:/CubismSdkForNative-5-r.5" CACHE PATH "Path to Cubism SDK for Native")
set(CUBISM_CORE_INC "${CUBISM_ROOT}/Core/include")
set(CUBISM_FRAMEWORK_DIR "${CUBISM_ROOT}/Framework/src")

file(GLOB_RECURSE CUBISM_FRAMEWORK_SOURCES "${CUBISM_FRAMEWORK_DIR}/*.cpp")
list(FILTER CUBISM_FRAMEWORK_SOURCES EXCLUDE REGEX ".*/Rendering/(D3D9|D3D11|Metal|Vulkan)/.*")

if(MINGW OR CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # Silence known benign warnings inside Cubism Framework sources only
    set_source_files_properties(${CUBISM_FRAMEWORK_SOURCES} PROPERTIES
        COMPILE_OPTIONS "-fpermissive;-Wno-conversion-null;-Wno-invalid-offsetof"
    )
endif()

# spine-cpp
set(SPINE_CPP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../spine-cpp" CACHE PATH "Path to spine-cpp directory")
if(NOT EXISTS "${SPINE_CPP_DIR}/include/spine/spine.h")
    message(WARNING "spine-cpp not found at ${SPINE_CPP_DIR}. Set -DSPINE_CPP_DIR=...")
endif()

file(GLOB_RECURSE SPINE_CPP_SOURCES "${SPINE_CPP_DIR}/src/spine/*.cpp")

# ---------------------------------------------------------------------------
# Target
# ---------------------------------------------------------------------------
add_executable(${PROJECT_NAME}
    src/main.cpp
    src/MainWindow.cpp
    src/SFMLView.cpp
    src/L2DModel.cpp
    src/spine-sfml.cpp
    ${CUBISM_FRAMEWORK_SOURCES}
    ${SPINE_CPP_SOURCES}
)

# FLTK linking (different distributions export different targets)
if(TARGET fltk::fltk)
    target_link_libraries(${PROJECT_NAME} PRIVATE fltk::fltk)
elseif(TARGET FLTK::FLTK)
    target_link_libraries(${PROJECT_NAME} PRIVATE FLTK::FLTK)
else()
    target_include_directories(${PROJECT_NAME} PRIVATE ${FLTK_INCLUDE_DIR} ${FLTK_INCLUDE_DIRS})
    target_link_libraries(${PROJECT_NAME} PRIVATE ${FLTK_LIBRARIES})
endif()

if(WIN32)
    set(CUBISM_CORE_LIB "${CUBISM_ROOT}/Core/dll/windows/x86_64/Live2DCubismCore.lib")
    set(CUBISM_CORE_DLL "${CUBISM_ROOT}/Core/dll/windows/x86_64/Live2DCubismCore.dll")

    target_compile_definitions(${PROJECT_NAME} PRIVATE
        CSM_TARGET_WIN_GL
        GLEW_STATIC
    )

    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CUBISM_CORE_DLL}"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
    )
else()
    set(CUBISM_CORE_LIB "${CUBISM_ROOT}/Core/lib/linux/x86_64/libLive2DCubismCore.a")
    target_compile_definitions(${PROJECT_NAME} PRIVATE
        CSM_TARGET_LINUX_GL
        GLEW_STATIC
    )
endif()

target_include_directories(${PROJECT_NAME} PRIVATE
    src
    ${CUBISM_CORE_INC}
    ${CUBISM_FRAMEWORK_DIR}
    ${SPINE_CPP_DIR}/include
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    SFML::Graphics
    SFML::Window
    SFML::System
    OpenGL::GL
    GLEW::GLEW
    ${CUBISM_CORE_LIB}
)

# Copy runtime assets next to the executable
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/resources"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/data"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/data"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/assets"
)

if(MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE /W4 /permissive-)
else()
    target_compile_options(${PROJECT_NAME} PRIVATE -Wall -Wextra)
endif()
