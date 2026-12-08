# QSP 7-Zip Plugin (`qsp.dll`)

A 7-Zip archive handler plugin that exposes QSP game files, scripts, and savegames as virtual files inside 7-Zip (`7zFM.exe` / `7z.exe` / `7zz`) without prompting for a password.

## Supported Formats \& Virtual Views

|Input Extension / Format|Virtual Files Exposed in 7-Zip|Notes|
|-|-|-|
|`.qsp` (`QSPGAME`), `.gam` (legacy)|`<name>.qsps`, `<name>.txt`|Decodes `QSP\\\_CODREMOV = 5` shift and UTF-16LE / UTF-8 / CP1251 encodings; opens regardless of embedded password|
|`.qsps`, `.qsp-txt`, `.txt-qsp`, `.tqsp`|`<name>.txt`|Normalized plain-text view of `txt2gam` script syntax|
|`.sav` (`QSPSAVEDGAME`)|`<name>.txt`|Decoded line-by-line savegame dump (`+5` shift decoded)|
|`.qproj`, `.aqsp`|Handled / related QSP formats|Project XML or standalone/web archive wrappers|

## Building with CMake (MSYS2 UCRT64)

```bash
rm -rf build
cmake -S . -B build -G Ninja -DCMAKE\\\_BUILD\\\_TYPE=Release
cmake --build build --config Release
```

## Installing into 7-Zip

Create Formats\\ inside your 7-Zip installation directory (for example, C:\\Program Files\\7-Zip\\Formats).

Copy build/qsp.dll into Formats.

Open a .qsp, .qsps, .gam, or .sav file in 7-Zip to browse or extract its generated virtual files.

## Documentation

Specification (SPEC.md)
Detailed Specification (docs/SPECIFICATION.md)
Architecture (docs/ARCHITECTURE.MD)
Formats (docs/FORMATS.md)
Contributing (CONTRIBUTING.md)
LLM Context (LLMS.md)

