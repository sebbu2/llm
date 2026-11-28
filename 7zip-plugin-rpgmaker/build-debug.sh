#!/usr/bin/env bash
rm -rf build-debug
cmake -B build-debug -DSEVENZIP_SDK_DIR=G:/Share/lzma2606 \
	-DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS_DEBUG="-g3 -O0" \
  -DCMAKE_CXX_FLAGS_DEBUG="-g3 -O0"
cmake --build build-debug
ldd build-debug/rpgmaker.dll 2>&1 | grep -vi /c/Windows/System32/
