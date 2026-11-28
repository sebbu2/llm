#!/usr/bin/env python3
"""Generate small Godot-style PCK files (plain / encrypted files / encrypted directory + files)
to try the 7-Zip plugin. Needs:  pip install cryptography

The 7-Zip password prompt expects the 256-bit key as 64 hex characters.
These packs follow Godot 4's layout as implemented by the plugin; for a real-world check,
also try a pack exported by Godot itself (Project > Export > Encryption).
"""
import hashlib, os, struct, sys, warnings
warnings.filterwarnings("ignore")
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

KEY = bytes(range(32))  # 000102...1f -> hex below
KEY_HEX = KEY.hex()


def enc_block(data, with_magic):
    iv = os.urandom(16)
    padded = data + b"\0" * ((-len(data)) % 16)
    e = Cipher(algorithms.AES(KEY), modes.CFB(iv)).encryptor()  # CFB128, like mbedtls_aes_crypt_cfb128
    return (b"GDEC" if with_magic else b"") + hashlib.md5(data).digest() + struct.pack("<Q", len(data)) + iv + e.update(padded) + e.finalize()


def pstr(s):
    b = s.encode() + b"\0"
    b += b"\0" * ((-len(b)) % 4)
    return struct.pack("<I", len(b)) + b


def build(path, files, enc_dir=False, enc_names=()):
    blobs = [(enc_block(d, True) if n in enc_names else d, n in enc_names, len(d)) for n, d in files]

    def directory(offsets):
        out = b""
        for (n, _), (blob, e, plen), off in zip(files, blobs, offsets):
            out += pstr(n) + struct.pack("<QQ", off, plen) + hashlib.md5(blob).digest() + struct.pack("<I", 1 if e else 0)
        return out

    dir_len = len(enc_block(directory([0] * len(files)), False)) if enc_dir else len(directory([0] * len(files)))
    head = b"GDPC" + struct.pack("<IIII", 2, 4, 3, 0) + struct.pack("<I", 1 if enc_dir else 0)
    file_base_pos = len(head)
    head += b"\0" * 8 + b"\0" * 64 + struct.pack("<I", len(files))
    file_base = len(head) + dir_len
    head = head[:file_base_pos] + struct.pack("<Q", file_base) + head[file_base_pos + 8:]
    offsets, cur = [], 0
    for blob, _, _ in blobs:
        offsets.append(cur)
        cur += len(blob)
    d = directory(offsets)
    if enc_dir:
        d = enc_block(d, False)
    with open(path, "wb") as f:
        f.write(head + d + b"".join(b for b, _, _ in blobs))


files = [
    ("res://project.godot", b"config_version=5\n"),
    ("res://scenes/main.tscn", b"[gd_scene format=3]\n[node name=\"Main\" type=\"Node\"]\n"),
    ("res://scripts/secret.gd", b"extends Node\nfunc _ready():\n\tprint('top secret')\n" * 20),
    ("res://data/blob.bin", bytes(range(256)) * 400),
]
secret = {"res://scripts/secret.gd", "res://data/blob.bin"}
out = sys.argv[1] if len(sys.argv) > 1 else "."
os.makedirs(out, exist_ok=True)
build(os.path.join(out, "test_plain.pck"), files)
build(os.path.join(out, "test_enc_files.pck"), files, enc_names=secret)
build(os.path.join(out, "test_enc_all.pck"), files, enc_dir=True, enc_names=secret)
print("Wrote test_plain.pck, test_enc_files.pck, test_enc_all.pck")
print("Password / key for the encrypted ones:", KEY_HEX)
