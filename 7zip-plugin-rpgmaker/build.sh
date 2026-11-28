#!/usr/bin/env bash
rm -rf build
cmake -B build -DSEVENZIP_SDK_DIR=G:/Share/lzma2606
cmake --build build
ldd build/rpgmaker.dll 2>&1 | grep -vi /c/Windows/System32/
