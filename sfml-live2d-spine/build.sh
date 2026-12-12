#!/usr/bin/env bash
cmake -S . -B build \
  -DCUBISM_ROOT="D:/CubismSdkForNative-5-r.5" \
  -DSPINE_CPP_DIR="G:/dev/spine-runtimes/spine-cpp"
cmake --build build --config Release
