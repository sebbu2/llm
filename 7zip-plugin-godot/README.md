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
`PckCrypto.cpp/.h` (AES-256-CFB + MD5, no external library), `KeyFinder.cpp/.h`
(automatic key recovery from a companion executable, see "Encrypted packs" below).

## Encrypted packs

Godot encrypts with AES-256 (CFB) using the *script encryption key* from the export dialog:
64 hex characters, compiled into the game's executable so the engine can decrypt at runtime.

**The plugin tries to find that key on its own first**, before ever asking you for it: when
the `.pck` sits next to the game's executable (the normal case — same folder, same base
name with a platform extension: `Game.pck` next to `Game.exe`, or no extension / `.x86_64`
on Linux), it reads that file and looks for the key in it, the same way these existing tools
do:

- A fast path for Windows (x64) executables, following the method documented by
  [Titoot/KeyDot](https://github.com/Titoot/KeyDot) (MIT licensed): find the error string
  Godot prints for a wrong key ("Can't open encrypted pack directory."), find the `lea`
  instruction that references it, then the `mov` nearby that loads a pointer to the key.
  This is normally instant.
- A brute-force fallback, in the spirit of
  [DmitriySalnikov/GodotPCKExplorer's Bruteforcer](https://github.com/DmitriySalnikov/GodotPCKExplorer/tree/master/Bruteforcer):
  scan the executable's data sections (or the whole file, for a format the fast path doesn't
  recognize — an ELF, a Mach-O binary, a `.wasm` export) for any 32-byte run that turns out
  to be the right key. Bounded to 64 MiB of candidate offsets by default
  (`KeyFinder::Options::bruteForceByteBudget`), which is normally enough and keeps a worst
  case to well under a minute.

Whatever the source, a candidate key is only ever accepted once it has been checked against
Godot's own MD5 of the decrypted content — a wrong guess cannot be mistaken for the real key.
If no companion file is found, or none of it yields a verified key, 7-Zip falls back to its
normal **password prompt**: type the 64 hex characters as the password.

- **Encrypted directory** (Godot: "Encrypt Index (File Names and Info)"): resolved
  automatically when possible; otherwise the prompt appears when opening the `.pck`.
- **Encrypted files only**: resolved automatically when possible; otherwise the pack opens
  normally and the prompt appears on the first extract / test / open of an encrypted file.
  The "Encrypted" column shows which files those are.
- Wrong key (typed manually; an auto-detected key is always pre-verified):
  - on an encrypted directory, 7-Zip reports that the file can't be opened as an archive;
  - on encrypted files, those files fail with a "wrong password" error and the other files are
    still extracted. The next attempt asks for the key again.

This companion-file lookup relies on 7-Zip's volume-callback mechanism (the same one used for
multi-volume archives) to ask the host for the sibling file by name; a host that doesn't
support it (uncommon) just always falls back to the password prompt, exactly as before.

`tools/make_test_pck.py` (needs `pip install cryptography`) writes three small test packs
(`test_plain.pck`, `test_enc_files.pck`, `test_enc_all.pck`) and prints the key to type, for
testing the manual-password path. I haven't included a way to generate a matching companion
executable to test the automatic path — that needs a real Godot export template.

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
