cmake_minimum_required(VERSION 3.16)
project(SfmlLive2DProject LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 1. Find Dependencies (SFML 3.1)
find_package(SFML 3.1 COMPONENTS Graphics Window System REQUIRED)
find_package(OpenGL REQUIRED)
find_package(GLEW REQUIRED)

# 2. Live2D Cubism SDK Paths
set(CUBISM_ROOT "d:/CubismSdkForNative-5-r.5")
set(CUBISM_CORE_INC "${CUBISM_ROOT}/Core/include")
set(CUBISM_FRAMEWORK_DIR "${CUBISM_ROOT}/Framework/src")

file(GLOB_RECURSE CUBISM_FRAMEWORK_SOURCES "${CUBISM_FRAMEWORK_DIR}/*.cpp")
list(FILTER CUBISM_FRAMEWORK_SOURCES EXCLUDE REGEX ".*/Rendering/(D3D9|D3D11|Metal|Vulkan)/.*")

if(MINGW)
    set_source_files_properties(${CUBISM_FRAMEWORK_SOURCES} PROPERTIES
        COMPILE_OPTIONS "-fpermissive"
    )
endif()

add_executable(${PROJECT_NAME}
    src/main.cpp
    src/L2DModel.cpp
    ${CUBISM_FRAMEWORK_SOURCES}
)

if(WIN32)
    set(CUBISM_CORE_LIB "${CUBISM_ROOT}/Core/dll/windows/x86_64/Live2DCubismCore.lib")
    set(CUBISM_CORE_DLL "${CUBISM_ROOT}/Core/dll/windows/x86_64/Live2DCubismCore.dll")

    target_compile_definitions(${PROJECT_NAME} PRIVATE
        CSM_TARGET_WIN_GL
        GLEW_STATIC
    )

    # Copy Live2DCubismCore.dll next to the built .exe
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
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    SFML::Graphics
    SFML::Window
    SFML::System
    OpenGL::GL
    GLEW::GLEW
    ${CUBISM_CORE_LIB}
)
