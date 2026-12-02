#!/usr/bin/env bash
# MSYS2 (MINGW64 shell): g++ build + tests.  Optional: export SEVENZIP_SDK_DIR=C:/path/to/7zip-sdk
set -e
rm -rf build
cmake -B build ${SEVENZIP_SDK_DIR:+-DSEVENZIP_SDK_DIR="$SEVENZIP_SDK_DIR"} -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
[ -f build/saves.dll ] && ldd build/saves.dll 2>&1 | grep -vi /c/Windows/System32/ || true
