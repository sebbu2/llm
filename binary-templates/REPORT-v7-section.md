## 9. The explorer GUI (v7)

The converter proves that schemas survive translation; the explorer proves
they are *useful*: the same IR that fed 32640 conversions now drives an
interactive parser over real files.

**Design.** All logic lives in `hfb/explore.py` (`Session`: bytes, templates,
regions, undo stack) so the tkinter layer is a thin adapter and everything is
unit-testable headlessly. Parsing a byte range is a slice plus the existing
`hfb.engine.parse`; nested templates are therefore just regions over regions
(TAR member -> GZIP stream -> JPEG), with no new parsing machinery.

**Value conversions** (`hfb/datatypes.py`). Integers of any width up to 64
bits with signedness and byte order; the IEEE-754 family (binary16, bfloat16,
binary32/64/128 and the x87 80-bit extended format, including its
pseudo-denormals) with exact rational rounding on encode; posits of any
n up to 64 and es up to 4, decoded and encoded with round-to-nearest-even,
NaR preserved; twelve timestamp formats; every charset Python has a codec
for. Decoding beyond binary64 precision rounds to the nearest binary64 and is
documented as such. Known-answer tests pin the posit8 table, the IEEE
specials and each epoch.

**Crypto** (`hfb/crypto.py`). The stdlib has hashes, HMAC and PBKDF2 but no
ciphers, and the first draft hand-rolled AES, ChaCha20 and RC4. That is now
replaced by a thin adapter over PyCryptodome: re-implementing block ciphers
invites exactly the silent wrong-ciphertext bugs that are hardest to spot,
and native throughput removes the few-MB/s ceiling of a Python AES. Coverage
follows the library: AES, Blowfish, CAST, DES, 3DES and ARC2 in the classic
block modes, AES alone additionally in the AEAD modes GCM/EAX/OCB/SIV, the
stream ciphers ChaCha20, Salsa20 and RC4, and the KDFs PBKDF2 (hashlib),
scrypt and HKDF. The adapter owns the conventions (PKCS#7 padding, the full
128-bit CTR counter block also for the 8-byte block ciphers, the ChaCha20
keystream position, the AEAD wire format: tag appended for GCM/EAX/OCB,
prefixed for SIV as the mode defines it), so a tampered AEAD payload raises
an authentication error instead of decrypting to garbage. Every call site
and every known-answer vector from the earlier draft kept working unchanged.

**Digests and signatures** (`hfb/digest.py`). The CRC family stays
hand-rolled on purpose: one generic engine, about sixty lines of bit
arithmetic, parameterised by (width, poly, init, refin, refout, xorout).
CRC_MODELS now carries every model of the RevEng "Catalogue of parametrised
CRC algorithms" (reveng.sourceforge.io/crc-catalogue): 113 models, widths 3
to 82, from CRC-3/GSM to CRC-82/DARC, each stored with its published check
value for b"123456789". The test-suite sweeps the whole table against those
check values, which is what makes a transcription typo in the table
impossible to miss, and the engine itself was validated model by model
during development. Models of 8 bits and wider go through a cached 256-entry
table; the sub-byte widths (3 to 7 bits) use a bit-serial path. Two
catalogue subtleties the engine had to get right: for refin models the
catalogue's init is written in the polynomial's bit order, so a reflected
implementation must load the reflected init (visible on CRC-16/RIELLO,
CRC-16/TMS37157, CRC-16/ISO-IEC-14443-3-A and CRC-24/BLE, whose inits are
not palindromes), and refout=true means the register already holds the
transmitted value. Names resolve leniently: canonical catalogue names, the
legacy spellings people type ("crc32", "x25", "ccitt-false"), and a
normalised form that ignores case, punctuation and the "crc" prefix. Next to
the CRCs: Adler, Fletcher, sums, the tar header checksum (sum with the field
blanked), every `hashlib` hash plus the PyCryptodome-only digests MD2, MD4,
RIPEMD-160 and Keccak (Keccak proper, with its own padding, not SHA-3), HMAC,
and RSA PKCS#1 v1.5 verification -- pure big-integer work, no key material
beyond the public numbers.

**Interpreter fixes.** Two recording gaps (nodes did not carry byte order or
their scope) and one real bug: a `repeat-until` that named an element field
evaluated against the enclosing scope, so the loop never saw the element's
values and only ended at end-of-data. The APNG sample masked this because its
last chunk ends exactly at EOF; the JPEG template added for the GUI would
have mis-parsed any file with a trailer. The fix evaluates `until` in the
element's own scope, which is also what Kaitai semantics say.

**Limits.** The GUI was exercised by hand in a desktop session, not by an
automated display test; the tkinter layer is deliberately thin and all logic
is covered by `tests/test_explore.py`. The ciphers run at native speed
through pycryptodome; the GUI's Transform drop-down now lists about sixty
algorithm strings, which tkinter handles without changes; RC4 remains only
because legacy formats still use it, and the GUI labels it as broken. The
CRC table mirrors the RevEng catalogue as published; a model absent from the
catalogue can still be computed by passing a tuple straight to
`digest.crc()`. RSA verification is PKCS#1 v1.5 only (no PSS/OAEP), and
signature *creation* is out of scope. Editing is byte-exact: writing a value
must fit the field's existing size, so variable-width edits (e.g. a longer
ZIP file name) are not attempted.
