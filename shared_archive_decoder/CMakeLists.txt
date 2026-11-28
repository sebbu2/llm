cmake_minimum_required(VERSION 3.20)
project(arcidx_shared_core VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(LibArchive REQUIRED)

add_library(arcidx
    src/archive_fingerprint.cpp
    src/checkpoint_store.cpp
    src/checkpoint_manager.cpp
    src/seekable_decoder.cpp
    src/archive_reader.cpp
)
target_include_directories(arcidx PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arcidx PUBLIC OpenSSL::Crypto LibArchive::LibArchive)
target_compile_features(arcidx PUBLIC cxx_std_20)

if(MSVC)
  target_compile_options(arcidx PRIVATE /W4 /permissive-)
else()
  target_compile_options(arcidx PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
endif()

enable_testing()
add_executable(arcidx_tests tests/test_main.cpp)
target_link_libraries(arcidx_tests PRIVATE arcidx)
if(MSVC)
  target_compile_options(arcidx_tests PRIVATE /UNDEBUG)
else()
  target_compile_options(arcidx_tests PRIVATE -UNDEBUG)
endif()
add_test(NAME arcidx_tests COMMAND arcidx_tests)
