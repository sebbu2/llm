cmake_minimum_required(VERSION 3.24)
project(RegexCoachImGui LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

find_package(SDL2 REQUIRED)

# Dear ImGui (docking branch with SDL2 + SDL_Renderer backends)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG docking
)
FetchContent_MakeAvailable(imgui)

# Optional PCRE2 native backend if installed on system/MSYS2/vcpkg
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(PCRE2 QUIET IMPORTED_TARGET libpcre2-8)
endif()

add_executable(RegexCoachImGui
    src/main.cpp
    src/RegexEngineCatalog.hpp
    src/RegexPolicyGuard.hpp
    src/InstrumentedNfaTracer.hpp
    src/ColorTheme.hpp

    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp
)

enable_testing()

add_executable(RegexCoachTests
    tests/test_regex_features.cpp
    src/RegexEngineCatalog.hpp
    src/RegexPolicyGuard.hpp
    src/InstrumentedNfaTracer.hpp
)

target_include_directories(RegexCoachTests PRIVATE src)

if(MSVC)
    target_compile_options(RegexCoachTests PRIVATE /W4 /permissive-)
else()
    target_compile_options(RegexCoachTests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME RegexCoachFeatureSuite COMMAND RegexCoachTests)

target_include_directories(RegexCoachImGui PRIVATE
    src
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)

target_link_libraries(RegexCoachImGui PRIVATE
    SDL2::SDL2
)

if(PCRE2_FOUND)
    target_compile_definitions(RegexCoachImGui PRIVATE HAS_LIBPCRE2=1)
    target_link_libraries(RegexCoachImGui PRIVATE PkgConfig::PCRE2)
endif()

if(MSVC)
    target_compile_options(RegexCoachImGui PRIVATE /W4 /permissive-)
else()
    target_compile_options(RegexCoachImGui PRIVATE -Wall -Wextra -Wpedantic)
endif()
