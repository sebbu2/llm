@echo off
setlocal

echo Configuring and rebuilding Visual Studio 18 2026 (x64)...
cmake -G "Visual Studio 18 2026" -A x64 -B build-x64
if errorlevel 1 exit /b 1
cmake --build build-x64 --config Release --clean-first
if errorlevel 1 exit /b 1

echo Configuring and rebuilding Visual Studio 18 2026 (Win32)...
cmake -G "Visual Studio 18 2026" -A Win32 -B build-win32
if errorlevel 1 exit /b 1
cmake --build build-win32 --config Release --clean-first
if errorlevel 1 exit /b 1

echo.
echo Build succeeded:
echo   x64 DLL:   build-x64\Release\version.dll
echo   Win32 DLL: build-win32\Release\version.dll
endlocal
