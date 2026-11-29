cmake_minimum_required(VERSION 3.16)
project(curlrc_range_client CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(CURL REQUIRED)

add_executable(curl_client
    src/main.cpp
    src/curlrc.hpp
    src/curlrc.cpp
)

target_link_libraries(curl_client PRIVATE CURL::libcurl)