#!/usr/bin/env bash
cmake -S . -B build-debug \
  -DCUBISM_ROOT="D:/CubismSdkForNative-5-r.5" \
  -DSPINE_CPP_DIR="G:/dev/spine-runtimes/spine-cpp" \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS_DEBUG="-g3 -O0" \
  -DCMAKE_CXX_FLAGS_DEBUG="-g3 -O0"
cmake --build build-debug --config Debug
