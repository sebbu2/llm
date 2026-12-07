cmake_minimum_required(VERSION 3.24)
project(RegexCoachPro LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PCRE2 REQUIRED IMPORTED_TARGET libpcre2-8)

add_executable(RegexCoachPro
    src/main.cpp
    src/RegexPolicyGuard.hpp
    src/Pcre2StepTracer.hpp
)

target_link_libraries(RegexCoachPro PRIVATE
    Qt6::Widgets
    PkgConfig::PCRE2
)
