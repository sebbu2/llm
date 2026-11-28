# Godot PCK plugin for 7-Zip (7zFM)

Read-only format handler: lets 7-Zip File Manager list, test and extract Godot `.pck` files,
including **encrypted** ones. Supports PCK format versions 1, 2 and 3 (Godot 3.x and 4.x).

## Build (MSYS2 / MinGW + CMake)

Needs the 7-Zip source or SDK (only its headers are used: `CPP/7zip/Archive/IArchive.h` etc.).

```
./build.sh          # edit SEVENZIP_SDK_DIR inside if your SDK is elsewhere
./copy.sh           # copies the DLL into the 7-Zip "Formats" folders
```

`build-debug.sh` / `copy-debug.sh` do the same for a debug build.
`build.sh` ends with an `ldd` check: the DLL should only depend on Windows system DLLs
(no `libwinpthread-1.dll`, `libstdc++-6.dll` or `libgcc_s_*.dll`).

Source files: `DllMain.cpp` (exports), `PckHandler.cpp/.h` (archive handler),
`PckCrypto.cpp/.h` (AES-256-CFB + MD5, no external library).

## Encrypted packs

Godot encrypts with AES-256 (CFB) using the *script encryption key* from the export dialog:
64 hexadecimal characters. 7-Zip asks for it through its normal **password prompt**:
type those 64 hex characters as the password.

- **Encrypted directory** (Godot: "Encrypt Index (File Names and Info)"): the prompt appears
  when opening the `.pck`.
- **Encrypted files only**: the pack opens normally; the prompt appears on the first
  extract / test / open of an encrypted file. The "Encrypted" column shows which ones are.
- Wrong key:
  - on an encrypted directory, 7-Zip reports that the file can't be opened as an archive;
  - on encrypted files, those files fail with a "wrong password" error and the other files are
    still extracted. The next attempt asks for the key again.
- The decrypted data is verified against the MD5 stored by Godot, so a wrong key is always
  detected rather than producing garbage.

`tools/make_test_pck.py` (needs `pip install cryptography`) writes three small test packs
(`test_plain.pck`, `test_enc_files.pck`, `test_enc_all.pck`) and prints the key to type.

## Notes

- Archives are detected by the `GDPC` signature at offset 0.
- `res://` and `user://` prefixes are stripped from displayed paths.
- Not supported: PCK embedded at the end of an executable.
- Godot 3 PCKs have no encryption flags; encrypted `.gde` scripts inside them are listed as
  plain (still-encrypted) files.
- Patch-pack "removal" entries are hidden.
- Handler ID `0xF7` is arbitrary; change `kPckHandlerId` in `src/PckHandler.h` if it collides
  with another plugin.
- Decryption of one file streams in 64 KiB chunks; the (small) encrypted directory is decrypted
  in memory.
