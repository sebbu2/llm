@echo off
rem Visual Studio 18 2026 (needs CMake >= 4.2).  Optional: set SEVENZIP_SDK_DIR=C:\path\to\7zip-sdk
if exist build-msvc rmdir /s /q build-msvc
set SDKARG=
if defined SEVENZIP_SDK_DIR set SDKARG=-DSEVENZIP_SDK_DIR=%SEVENZIP_SDK_DIR%
cmake -S . -B build-msvc -G "Visual Studio 18 2026" -A x64 %SDKARG% || exit /b 1
cmake --build build-msvc --config Release || exit /b 1
ctest --test-dir build-msvc -C Release --output-on-failure || exit /b 1
rem plugin: build-msvc\Release\saves.dll   (install: cmake --build build-msvc --config Release --target install-plugin, run as admin)
