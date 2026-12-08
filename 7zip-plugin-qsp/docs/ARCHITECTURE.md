# Architecture — QSP 7-Zip Plugin

## Module Layout

```text
├── CMakeLists.txt
├── include/
│   └── 7z\_interfaces.h    # Standalone COM interfaces \& 7-Zip property/GUID constants
└── src/
    ├── QspParser.hpp      # Encoding detection, +5 de-obfuscation, parsers \& exporters
    ├── QspHandler.cpp     # CQspHandler implementing IInArchive \& virtual file table
    └── DllExports.cpp     # Plugin DLL exports for 7-Zip Formats/ discovery
```

## Data Flow

1. Stream Ingestion (`CQspHandler::Open`):

   * Queries stream length via `IInStream::Seek` and reads bytes into a `std::vector<uint8\_t>`.
   * Passes the buffer to `QspParser::Parse`.
2. Parsing \& Decoding (`QspParser`):

   * Normalizes `\\r\\n`, `\\r`, and `\\n` line endings.
   * Reverses `QSP\_CODREMOV` (`+5`) on encoded lines while leaving cleartext headers (`QSPGAME`, `QSPSAVEDGAME`) intact.
   * Extracts locations (`name`, `desc`, `code`) and actions (`image`, `name`, `code`).
3. Virtualization \& Extraction (`CQspHandler::GetProperty`, `CQspHandler::Extract`):

   * Exposes `kpidPath`, `kpidIsDir`, `kpidSize`, `kpidPackSize`, and `kpidEncrypted` (`VARIANT\_FALSE`).
   * Streams generated `.qsps` and `.txt` contents on demand during extraction.

## MSYS2 UCRT64 Build \& Runtime Notes

* Target properties enforce `OUTPUT\_NAME "qsp"`, `PREFIX ""`, and `SUFFIX ".dll"` so CMake emits `qsp.dll`.
* Linker flags and library selection target static linking in MinGW/UCRT64 to avoid external runtime DLLs (`libgcc\_s\_seh-1.dll`, `libstdc++-6.dll` and `libwinpthread-1.dll`) whenever the toolchain supports static resolution of runtime/pthread symbols.

