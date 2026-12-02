#!/usr/bin/env bash
set -e
rm -rf build-debug
cmake -B build-debug ${SEVENZIP_SDK_DIR:+-DSEVENZIP_SDK_DIR="$SEVENZIP_SDK_DIR"} \
	-DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_C_FLAGS_DEBUG="-g3 -O0" \
  -DCMAKE_CXX_FLAGS_DEBUG="-g3 -O0"
cmake --build build-debug
ctest --test-dir build-debug --output-on-failure
[ -f build-debug/saves.dll ] && ldd build-debug/saves.dll 2>&1 | grep -vi /c/Windows/System32/ || true
