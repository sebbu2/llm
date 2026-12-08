\# Contributing to QspFormat



\## Development Environment



\* \*\*Compiler / Toolchain:\*\* MSYS2 UCRT64 (`cmake`, `ninja`, `c++`, `objdump`, `ldd`).

\* \*\*C++ Standard:\*\* C++17.



\## Building \& Testing



```bash

rm -rf build

cmake -S . -B build -G Ninja -DCMAKE\_BUILD\_TYPE=Release

cmake --build build --config Release

objdump -p build/Qsp.dll | grep -i "DLL Name:"

```



\## Guidelines



* Keep `OUTPUT\_NAME` as `"qsp"` with `PREFIX ""` and `SUFFIX ".dll"` on Windows so 7-Zip loads `qsp.dll` from `Formats\\`.
* Do not add password prompts or mark `kpidEncrypted` as `VARIANT\_TRUE`; files must open directly in all cases.
* Test changes against `.qsp`, `.qsps`, `.gam`, and `.sav` samples across UTF-16LE, UTF-8, and CP1251 encodings.



