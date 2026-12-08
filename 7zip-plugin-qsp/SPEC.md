# QSP 7-Zip Plugin — Summary Specification

## Scope

`QspFormat` (`qsp.dll`) is a read-only 7-Zip format plugin (`IInArchive`) for Quest Soft Player (QSP) ecosystem files:

1. **`.qsp` (`QSPGAME`) and legacy `.gam`:** Produces two virtual items:
   * `<stem>.qsps` — `txt2gam`-compatible script with `# <Location>`, `! BASE` / `! END BASE`, and `--` delimiters.
   * `<stem>.txt` — Human-readable structured text dump of metadata, descriptions, actions, and code.
2. **`.qsps` (and `.qsp-txt`, `.txt-qsp`, `.tqsp`):** Produces `<stem>.txt` normalized for inspection.
3. **`.sav` (`QSPSAVEDGAME`):** Produces `<stem>.txt` with decoded lines (`QSP_CODREMOV = 5` reversed).

## Password Behavior

* The plugin **never** requests or requires a password (`ICryptoGetTextPassword` is not invoked, and `kpidEncrypted` reports `VARIANT_FALSE`).
* Files containing a password field in their header are opened and extracted directly.

## Build & Runtime Constraints

* Built with CMake (`C++17`) targeting MSYS2 UCRT64 (`x86_64-w64-mingw32` / `ucrt64`), but should be cross-platform.
* Output filename in 7-Zip `Formats/`: `qsp.dll` (`OUTPUT_NAME "qsp"`, `PREFIX ""`, `SUFFIX ".dll"`).
* Avoids runtime dependencies on `libgcc_s_seh-1.dll`, `libstdc++-6.dll` and `libwinpthread-1.dll` where static linking and Win32 synchronization primitives are used.
