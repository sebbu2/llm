## The explorer GUI

`hfb gui` opens an interactive window (tkinter, ships with Python) that parses
a real file with one or several templates and lets you work on it:

```sh
hfb gui out/samples/zip            # any file; built-in templates load automatically
hfb gui dump.bin --template kaitai:png.ksy
```

| Panel | What it does |
| --- | --- |
| Tree | every parsed region and its fields: offset, size, type, value (enums resolved) |
| Hex | the bytes, with the selected field highlighted; jump to any offset |
| Inspect | decode any selection as an integer (any width/signedness/endianness), an IEEE-754 float (binary16, bfloat16, binary32/64/128, x87 80-bit), a posit (any n up to 64, es up to 4), one of twelve timestamp formats (Unix in s/ms/us/ns, FILETIME, Chrome, HFS, Cocoa, NTP, OLE, DOS, ISO 8601) or any character set; type a new value and patch it back, with undo |
| Transform | decrypt/encrypt a region (AES-128/192/256 plus Blowfish, CAST, DES, 3DES, ARC2 in ECB/CBC/CFB/OFB/CTR; AES additionally in GCM/EAX/OCB/SIV; ChaCha20, Salsa20, RC4, XOR; ciphers via pycryptodome) with the key taken from `hex:`/`text:`/`b64:`/`pass:` (PBKDF2) spellings, then re-parse the plaintext with another template; also zlib/gzip/deflate/bz2/lzma |
| Verify | check a field's checksum or signature: every CRC model of the RevEng catalogue (113 models, widths 3 to 82, from `CRC-3/GSM` to `CRC-82/DARC`), Adler, Fletcher, byte sums, the tar header checksum, every `hashlib` hash plus MD2/MD4/RIPEMD-160/Keccak (via pycryptodome), HMAC, and RSA PKCS#1 v1.5 |

Nested exploration is the point: parse a TAR, pick a member's payload, apply
the GZIP template to those bytes, pick its payload, apply the JPEG template.
Every template the converter understands can be loaded (`--template
kaitai:file.ksy`), and the GUI suggests built-ins from the file's magic
number. The same work is scriptable without the GUI:

```sh
hfb dt 116444736000000000 --from filetime --to unix_s
hfb dt 3.14 --from f64be --to x87
hfb hash FILE --algo crc32c
hfb hash FILE --algo CRC-64/XZ
hfb crypt FILE --alg aes-128-gcm --key hex:0011... --iv hex:0011... --decrypt -o plain.bin
```

New modules: `hfb/datatypes.py` (value conversions), `hfb/crypto.py`
(ciphers, a thin adapter over pycryptodome -- the project's one new
dependency), `hfb/digest.py` (checksums, hashes, signatures), `hfb/explore.py`
(the headless Session the GUI drives), `hfb/builtin.py` (shipped templates,
magic number guessing). The reference interpreter gained two recording fixes
(byte order and scope on nodes) and one correctness fix: `repeat-until`
conditions now evaluate against the element's own fields instead of only the
enclosing scope's.
