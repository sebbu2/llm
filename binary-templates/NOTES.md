# Hex Format Bridge, v7 deliverable

This folder holds the complete v7 work: new modules, their tests, and the
patches to apply to existing files. It complements the existing repository
(sebbu2/llm, binary-templates): files marked "new" are dropped in as is;
`PATCHES-engine-cli.md` lists the three small edits to `hfb/engine.py` and
the subcommand block to append to `hfb/cli.py`.

## Contents

| Path | Status |
| --- | --- |
| `hfb/datatypes.py` | new |
| `hfb/digest.py` | new: full RevEng CRC catalogue (113 models, widths 3-82), lenient name lookup, PyCryptodome-only hashes |
| `hfb/crypto.py` | new: AES/Blowfish/CAST/DES/3DES/ARC2 block ciphers, AES AEAD modes, ChaCha20, Salsa20, RC4, XOR, PBKDF2/scrypt/HKDF |
| `hfb/builtin.py` | new |
| `hfb/explore.py` | new |
| `hfb/guiapp.py` | new |
| `hfb/__init__.py` | replaces the existing one (version 0.6.0) |
| `tests/test_explore.py` | new |
| `PATCHES-engine-cli.md` | edits to existing `engine.py` / `cli.py` |
| `README-v7-section.md` | append to README.md |
| `REPORT-v7-section.md` | append to REPORT.md |

## Install

```sh
python3 -m pip install -e .   # pulls in PyYAML and pycryptodome
python3 -m pytest tests/test_explore.py -q
```

The CRC table in `hfb/digest.py` is validated by the test-suite against the
published check value of every one of the 113 catalogue models.
