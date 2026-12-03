#!/usr/bin/env bash
# MSYS2 (MINGW64 shell) or Linux: builds the plugin (build/saves.dll or build/saves.so) and runs the tests.
# The 7-Zip SDK is found via SEVENZIP_SDK_DIR / LZMA_SDK_DIR, or downloaded automatically.
set -e
export SEVENZIP_SDK_DIR=G:/Share/lzma2606
rm -rf build
cmake -B build ${SEVENZIP_SDK_DIR:+-DSEVENZIP_SDK_DIR="$SEVENZIP_SDK_DIR"} -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
[ -f build/saves.dll ] && ldd build/saves.dll 2>&1 | grep -vi /c/Windows/System32/ || true
ls -l build/saves.dll build/saves.so 2>/dev/null || true
