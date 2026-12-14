"""Ciphers and key derivation for the explorer, via PyCryptodome.

Python's standard library ships hashes (hashlib), HMAC and PBKDF2, but no
ciphers, and the explorer needs AES, ChaCha20 and RC4 to open the payloads
that formats actually embed.  Re-implementing block ciphers invites exactly
the kind of silent wrong-ciphertext bug that is hardest to spot, so this
module is a thin adapter over pycryptodome instead: it maps the explorer's
algorithm strings onto library primitives and keeps the padding, counter,
tag and key-spelling conventions in one place.  Throughput is native, so
large payloads are fine.  RC4 is still offered because several legacy
formats use it; it is broken cryptographically and the GUI says so.

Coverage follows what PyCryptodome provides, so the explorer can open
whatever a template points at:

- block ciphers: AES, Blowfish, CAST, DES, 3DES (ARC2 too, for the odd
  legacy formats that use it), in ECB, CBC, CFB, OFB and CTR;
- AES only, additionally, in the AEAD modes GCM, EAX, OCB and SIV: the
  authentication tag travels with the payload (appended for GCM/EAX/OCB,
  prefixed for SIV, which is how the mode defines its wire format), and a
  tampered payload raises instead of decrypting to garbage;
- stream ciphers: ChaCha20, Salsa20, RC4, repeating-key XOR;
- key derivation: PBKDF2 (hashlib), scrypt and HKDF (PyCryptodome).

Algorithm strings are "<family>[-<bits>]-<mode>", e.g. "aes-256-gcm" or
"blowfish-cbc"; the bit count is spelled only where it is part of the name
the user thinks in (AES).  PyYAML remains the project's other dependency;
`pip install -e .` brings pycryptodome in with it.

The explorer's story is: a format gives you a payload plus the algorithm,
parameters, key and data as fields (or the user supplies them), and
`transform()` turns that into plaintext.  Key material arrives through
load_secret(), which spells out how it is decoded, so a hex key is never
accidentally read as text.
"""

from __future__ import annotations

import base64
import hashlib
import re

try:
    from Crypto.Cipher import (AES, ARC2, ARC4, Blowfish, CAST, ChaCha20,
                               DES, DES3, Salsa20)
    from Crypto.Protocol.KDF import HKDF, scrypt
    from Crypto.Util.Padding import pad, unpad
except ImportError as _e:  # pragma: no cover
    raise ImportError("hfb.crypto needs pycryptodome: "
                      "python3 -m pip install pycryptodome") from _e

ALG_RE = re.compile(r"^(?P<fam>[a-z0-9]+?)(?:-(?P<bits>\d+))?"
                    r"-(?P<mode>ecb|cbc|cfb|ofb|ctr|gcm|eax|ocb|siv)$")

# family -> (cipher module, block size, allowed key lengths, has AEAD modes)
FAMILIES = {
    "aes": (AES, 16, (16, 24, 32), True),
    "blowfish": (Blowfish, 8, tuple(range(4, 57)), False),
    "cast": (CAST, 8, tuple(range(5, 17)), False),
    "des": (DES, 8, (8,), False),
    "des3": (DES3, 8, (16, 24), False),
    "arc2": (ARC2, 8, tuple(range(1, 129)), False),
}
BLOCK_MODES = ("ecb", "cbc", "cfb", "ofb", "ctr")
AEAD_MODES = ("gcm", "eax", "ocb", "siv")
TAG_LEN = 16  # every AEAD mode here authenticates with 16-byte tags

STREAM_ALGOS = ("chacha20", "salsa20", "rc4", "xor")

# Every supported algorithm string: AES spells its key size in bits (and
# offers the AEAD modes), the other families take plain "<family>-<mode>".
ALGORITHMS = sorted(
    [f"aes-{k * 8}-{mode}" for k in FAMILIES["aes"][2]
     for mode in BLOCK_MODES + AEAD_MODES]
    + [f"{fam}-{mode}" for fam, (_, _, _, aead) in FAMILIES.items()
       if fam != "aes" for mode in BLOCK_MODES]
    + list(STREAM_ALGOS))


def parse_algorithm(algorithm: str):
    """Split an algorithm string into (family, bits, mode).  `bits` is None
    for families whose key length is not part of the name, and defaults to
    256 when an AES string omits it ("aes-gcm" == "aes-256-gcm").  Stream
    ciphers return (name, None, None)."""
    a = str(algorithm).lower().strip()
    if a in STREAM_ALGOS:
        return a, None, None
    m = ALG_RE.match(a)
    if not m:
        raise ValueError(f"unknown algorithm {algorithm!r}; "
                         f"choose from {', '.join(ALGORITHMS)}")
    fam, bits, mode = m.group("fam"), m.group("bits"), m.group("mode")
    if fam not in FAMILIES:
        raise ValueError(f"unknown cipher family {fam!r}; "
                         f"choose from {', '.join(sorted(FAMILIES))}")
    if mode in AEAD_MODES and not FAMILIES[fam][3]:
        raise ValueError(f"{fam} does not support {mode} "
                         f"(AEAD modes are AES-only in pycryptodome)")
    if fam == "aes" and bits is None:
        bits = "256"
    return fam, int(bits) if bits else None, mode


def _check_key(fam: str, bits, key: bytes) -> bytes:
    if fam == "des3":
        # 3DES keys carry parity bits; normalise so user keys just work.
        return DES3.adjust_key_parity(key)
    _, _, allowed, _ = FAMILIES[fam]
    if bits is not None:
        if len(key) != bits // 8:
            raise ValueError(f"{fam}-{bits} needs a {bits // 8}-byte key, "
                             f"got {len(key)}")
        return key
    if len(key) not in allowed:
        raise ValueError(f"{fam} key must be one of {allowed} bytes, "
                         f"got {len(key)}")
    return key


def _block(data: bytes, fam: str, bits, mode: str, key: bytes, iv,
           decrypt: bool, padding: str, aad) -> bytes:
    mod, bs, _, _ = FAMILIES[fam]
    if mode == "siv":
        # SIV takes two concatenated AES keys; the length is checked below,
        # outside the single-key rules of _check_key.
        pass
    else:
        key = _check_key(fam, bits, key)
    if mode == "ecb":
        # without padding the caller owns the block size
        if not padding and len(data) % bs:
            raise ValueError("ECB input must be a multiple of %d bytes" % bs)
        cipher = mod.new(key, mod.MODE_ECB)
        if decrypt:
            out = cipher.decrypt(data)
            return unpad(out, bs) if padding else out
        return cipher.encrypt(pad(data, bs) if padding else data)
    if mode in ("cbc", "cfb", "ofb"):
        if iv is None or len(iv) != bs:
            raise ValueError(f"{mode} needs a {bs}-byte IV")
        cipher = mod.new(key, getattr(mod, "MODE_" + mode.upper()), iv=iv)
        return _cipher_finish(cipher, data, decrypt, bs, padding)
    if mode == "ctr":
        # the whole counter block goes into initial_value, so the increment
        # runs over all its bits, big-endian, as NIST SP 800-38A says
        if iv is None or len(iv) != bs:
            raise ValueError(f"CTR needs a {bs}-byte counter block")
        cipher = mod.new(key, mod.MODE_CTR, nonce=b"", initial_value=iv)
        return cipher.decrypt(data) if decrypt else cipher.encrypt(data)
    if mode in ("gcm", "eax", "ocb"):
        if iv is None or not 1 <= len(iv) <= 64:
            raise ValueError(f"{mode} needs a nonce (8 to 16 bytes is typical)")
        cipher = mod.new(key, getattr(mod, "MODE_" + mode.upper()), nonce=iv)
        if aad:
            cipher.update(aad)
        if decrypt:
            if len(data) < TAG_LEN:
                raise ValueError("AEAD payload is missing its 16-byte tag")
            ct, tag = data[:-TAG_LEN], data[-TAG_LEN:]
            try:
                return cipher.decrypt_and_verify(ct, tag)
            except ValueError as e:
                raise ValueError("authentication failed: the payload, tag, "
                                 "key or nonce does not match") from e
        return cipher.encrypt(data) + cipher.digest()
    if mode == "siv":
        # SIV authenticates before decrypting and its wire format is tag
        # followed by ciphertext; PyCryptodome does the splitting itself.
        # The SIV key is two ordinary AES keys (16, 24 or 32 bytes each),
        # so 32, 48 or 64 bytes in total.
        if len(key) not in (32, 48, 64):
            raise ValueError("aes-siv needs a 32-, 48- or 64-byte key "
                             f"(two AES-128/192/256 keys), got {len(key)}")
        cipher = mod.new(key, mod.MODE_SIV, nonce=iv) if iv else \
            mod.new(key, mod.MODE_SIV)
        if aad:
            cipher.update(aad)
        if decrypt:
            if len(data) < TAG_LEN:
                raise ValueError("SIV payload is missing its 16-byte tag")
            tag, ct = data[:TAG_LEN], data[TAG_LEN:]
            try:
                return cipher.decrypt_and_verify(ct, tag)
            except ValueError as e:
                raise ValueError("authentication failed: the payload, tag, "
                                 "key or nonce does not match") from e
        # SivMode.encrypt() is refused by design: the tag authenticates the
        # plaintext, so both come out of encrypt_and_digest together
        ct, tag = cipher.encrypt_and_digest(data)
        return tag + ct
    raise ValueError(mode)


def _cipher_finish(cipher, data: bytes, decrypt: bool, bs: int, padding: str) -> bytes:
    if decrypt:
        out = cipher.decrypt(data)
        return unpad(out, bs) if padding else out
    return cipher.encrypt(pad(data, bs) if padding else data)


def transform(data: bytes, algorithm: str, key: bytes, iv=None,
              decrypt: bool = True, padding: str = "pkcs7", counter: int = 1,
              aad: bytes = None) -> bytes:
    """Encrypt or decrypt `data`.  Block ciphers need a key of the family's
    size and an IV of the block size (CBC/CFB/OFB), a counter block of the
    block size (CTR) or a nonce (AEAD).  ChaCha20 needs a 32-byte key and a
    12-byte nonce; `counter` is the RFC 8439 block counter, measured from the
    start of the stream.  Salsa20 needs a 16- or 32-byte key and an 8-byte
    nonce.  RC4 and XOR take the key as is and are their own inverse.
    `aad` is the additional authenticated data for the AEAD modes."""
    fam, bits, mode = parse_algorithm(algorithm)
    if fam in FAMILIES:
        return _block(data, fam, bits, mode, key, iv, decrypt, padding, aad)
    if fam == "chacha20":
        if len(key) != 32:
            raise ValueError("chacha20 needs a 32-byte key")
        if iv is None or len(iv) not in (8, 12):
            raise ValueError("chacha20 needs an 8- or 12-byte nonce")
        # the cipher always starts at block counter 0, and not every
        # pycryptodome build takes initial_value; burning the leading
        # keystream blocks makes `counter` the RFC 8439 block counter.  The
        # stream is one-directional (encrypting locks out decrypt), so the
        # burn goes through the same operation as the payload.
        cipher = ChaCha20.new(key=key, nonce=iv)
        op = cipher.decrypt if decrypt else cipher.encrypt
        if counter:
            op(b"\x00" * (64 * counter))
        return op(data)
    if fam == "salsa20":
        if len(key) not in (16, 32):
            raise ValueError("salsa20 needs a 16- or 32-byte key")
        if iv is None or len(iv) != 8:
            raise ValueError("salsa20 needs an 8-byte nonce")
        cipher = Salsa20.new(key=key, nonce=iv)
        return cipher.decrypt(data) if decrypt else cipher.encrypt(data)
    if fam == "rc4":
        if not key:
            raise ValueError("rc4 needs a non-empty key")
        return ARC4.new(key).encrypt(data)
    if fam == "xor":
        if not key:
            raise ValueError("xor needs a non-empty key")
        return bytes(b ^ key[i % len(key)] for i, b in enumerate(data))
    raise ValueError(algorithm)


def derive_key(passphrase: bytes, salt: bytes = b"hfb", key_len: int = 32,
               iterations: int = 100000, hash_name: str = "sha256") -> bytes:
    return hashlib.pbkdf2_hmac(hash_name, passphrase, salt, iterations, dklen=key_len)


def kdf(name: str, password: bytes, salt: bytes = b"hfb", key_len: int = 32,
        iterations: int = 100000, hash_name: str = "sha256") -> bytes:
    """Key derivation by name: "pbkdf2", "scrypt" or "hkdf" (any hashlib
    hash name may follow, e.g. "hkdf-sha512").  scrypt's cost scales with
    `iterations` (N = iterations, r = 8, p = 1)."""
    n = name.lower().strip()
    if n == "pbkdf2":
        return derive_key(password, salt, key_len, iterations, hash_name)
    if n == "scrypt":
        return scrypt(password, salt, key_len, N=iterations, r=8, p=1)
    if n.startswith("hkdf"):
        hname = n.split("-", 1)[1] if "-" in n else "sha256"
        # HKDF wants a hash module, not a string name; the hash modules are
        # submodules of Crypto.Hash, so plain getattr on the package fails
        # until they are imported by name
        hmod_name = hname.replace("-", "")
        if hmod_name.startswith("sha3") and "_" not in hmod_name:
            hmod_name = "sha3_" + hmod_name[4:]  # sha3-256 -> sha3_256
        import importlib
        try:
            hmod = importlib.import_module("Crypto.Hash." + hmod_name.upper())
        except ImportError:
            raise ValueError(f"hkdf: unknown hash {hname!r}") from None
        return HKDF(password, key_len, salt, hmod)
    raise ValueError("kdf must be pbkdf2, scrypt or hkdf")


def load_secret(spec: str, key_len: int = 32, salt: bytes = b"hfb",
                iterations: int = 100000) -> bytes:
    """Decode key material from the spelling the user chose:
    hex:ABCD, text:words, b64:... or pass:phrase (PBKDF2)."""
    spec = spec.strip()
    for prefix, fn in (("hex:", lambda s: bytes.fromhex(s)),
                       ("b64:", lambda s: base64.b64decode(s)),
                       ("text:", lambda s: s.encode("utf-8"))):
        if spec.startswith(prefix):
            return fn(spec[len(prefix):])
    if spec.startswith("pass:"):
        return derive_key(spec[5:].encode("utf-8"), salt, key_len, iterations)
    return bytes.fromhex(spec)  # bare hex
