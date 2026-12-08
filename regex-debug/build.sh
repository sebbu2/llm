#!/usr/bin/env bash
rm -rf build
cmake -B build -G Ninja -DENABLE_NATIVE_PCRE2=ON
cmake --build build

