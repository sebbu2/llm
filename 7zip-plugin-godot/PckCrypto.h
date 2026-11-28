// PckCrypto.h -- AES-256-CFB128 + MD5, as used by Godot's FileAccessEncrypted.
// Self-contained (no 7-Zip, no OS dependency) so it can be unit-tested on its own.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace PckCrypto {

typedef unsigned char Byte;

// Godot's script_encryption_key: 64 hex characters = 32 bytes. Surrounding spaces are ignored.
bool ParseHexKey(const std::wstring &text, Byte key[32]);

class Md5
{
    uint32_t _s[4];
    uint64_t _len;
    Byte _buf[64];
    size_t _n;
    void Block(const Byte *p);
public:
    Md5() { Init(); }
    void Init();
    void Update(const void *data, size_t size);
    void Final(Byte out[16]);
};

// AES-256 block cipher, forward direction only (CFB decryption needs only AES-encrypt).
class Aes256
{
    Byte _rk[240];
public:
    void Init(const Byte key[32]);
    void EncryptBlock(const Byte in[16], Byte out[16]) const;
};

// Streaming AES-256 CFB-128 decryptor (any chunk size, in-place).
class CfbDecryptor
{
    Aes256 _aes;
    Byte _reg[16];  // feedback register (previous ciphertext block)
    Byte _ks[16];   // keystream block = AES(_reg)
    unsigned _pos;
public:
    void Init(const Byte key[32], const Byte iv[16]);
    void Decrypt(Byte *data, size_t size);
};

// CFB decrypts exactly one block out of sequence: out = AES(prevCipherBlock) ^ curCipherBlock.
// For block 0, prevCipherBlock is the IV. Useful to cheaply test a candidate key or peek at the
// last block (its padding) without decrypting everything that comes before it.
void DecryptBlockWithPrev(const Aes256 &aes, const Byte prevCipherBlock[16],
                           const Byte curCipherBlock[16], Byte outPlain[16]);

// Decrypts `data` (ciphertext, padded to 16) in place, truncates it to `length`
// and checks its MD5. Returns false when the MD5 does not match (wrong key / corrupt).
bool DecryptAndVerify(const Byte key[32], const Byte iv[16], const Byte md5[16],
                      std::vector<Byte> &data, uint64_t length);

} // namespace PckCrypto
