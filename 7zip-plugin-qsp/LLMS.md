# LLMS.md — Context for AI Assistants on `QspFormat`

## Project Overview

\* \*\*Goal:\*\* 7-Zip format plugin (`qsp.dll`) built via CMake that opens QSP files in 7-Zip.
\* \*\*Key Mappings:\*\*
\* `.qsp` / `.gam` -> `<name>.qsps` (`txt2gam` format) and `<name>.txt` (readable normal text).
\* `.qsps` -> `<name>.txt` (normalized text).
\* `.sav` (`QSPSAVEDGAME`) -> `<name>.txt` (decoded lines).
\* \*\*No Password Prompt:\*\* Never prompt for a password or fail extraction due to a header password; always open and extract.

## Critical Implementation Details

\* \*\*QSP Obfuscation:\*\* `QSP\\\_CODREMOV = 5`. Decoded lines add `+5` to character codes / CP1251 bytes after shift; headers `QSPGAME` and `QSPSAVEDGAME` are unshifted.
\* \*\*Windows `PROPVARIANT`:\*\* Use `uhVal.QuadPart` on `\\\_WIN32` (`ULARGE\\\_INTEGER`) and `bstrVal` via `SysAllocStringLen`.
\* \*\*CMake Output:\*\* Keep `qsp.dll` naming (`OUTPUT\\\_NAME "qsp"`, `PREFIX ""`, `SUFFIX ".dll"`) and target MSYS2 UCRT64 without relying on external runtime DLLs placed beside `qsp.dll`.



