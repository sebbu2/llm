#include "PckCrypto.h"

#include <cmath>
#include <cstring>

namespace PckCrypto {

// ---------------------------------------------------------------------------
// Key parsing
// ---------------------------------------------------------------------------

static int HexVal(wchar_t c)
{
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

bool ParseHexKey(const std::wstring &text, Byte key[32])
{
    size_t b = 0, e = text.size();
    while (b < e && (text[b] == L' ' || text[b] == L'\t' || text[b] == L'\r' || text[b] == L'\n')) b++;
    while (e > b && (text[e - 1] == L' ' || text[e - 1] == L'\t' || text[e - 1] == L'\r' || text[e - 1] == L'\n')) e--;
    if (e - b != 64)
        return false;
    for (int i = 0; i < 32; i++)
    {
        int hi = HexVal(text[b + 2 * i]);
        int lo = HexVal(text[b + 2 * i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        key[i] = (Byte)((hi << 4) | lo);
    }
    return true;
}

// ---------------------------------------------------------------------------
// MD5
// ---------------------------------------------------------------------------

static uint32_t Rotl32(uint32_t x, unsigned n) { return (x << n) | (x >> (32 - n)); }

static const unsigned kMd5Shift[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21 };

static uint32_t Md5K(unsigned i)
{
    // floor(2^32 * abs(sin(i + 1))), as defined by RFC 1321
    return (uint32_t)(long long)(std::fabs(std::sin((double)(i + 1))) * 4294967296.0);
}

void Md5::Init()
{
    _s[0] = 0x67452301; _s[1] = 0xefcdab89; _s[2] = 0x98badcfe; _s[3] = 0x10325476;
    _len = 0;
    _n = 0;
}

void Md5::Block(const Byte *p)
{
    uint32_t m[16];
    for (int i = 0; i < 16; i++)
        m[i] = (uint32_t)p[4 * i] | ((uint32_t)p[4 * i + 1] << 8) | ((uint32_t)p[4 * i + 2] << 16) | ((uint32_t)p[4 * i + 3] << 24);

    uint32_t a = _s[0], b = _s[1], c = _s[2], d = _s[3];
    for (unsigned i = 0; i < 64; i++)
    {
        uint32_t f;
        unsigned g;
        if (i < 16)      { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d;          g = (3 * i + 5) & 15; }
        else             { f = c ^ (b | ~d);       g = (7 * i) & 15; }
        uint32_t t = d;
        d = c;
        c = b;
        b = b + Rotl32(a + f + Md5K(i) + m[g], kMd5Shift[i]);
        a = t;
    }
    _s[0] += a; _s[1] += b; _s[2] += c; _s[3] += d;
}

void Md5::Update(const void *data, size_t size)
{
    const Byte *p = (const Byte *)data;
    _len += size;
    while (size != 0)
    {
        size_t cur = 64 - _n;
        if (cur > size) cur = size;
        std::memcpy(_buf + _n, p, cur);
        _n += cur;
        p += cur;
        size -= cur;
        if (_n == 64)
        {
            Block(_buf);
            _n = 0;
        }
    }
}

void Md5::Final(Byte out[16])
{
    const uint64_t bits = _len * 8;
    const Byte pad80 = 0x80;
    const Byte zero = 0;
    Update(&pad80, 1);
    while (_n != 56)
        Update(&zero, 1);
    Byte lenBytes[8];
    for (int i = 0; i < 8; i++)
        lenBytes[i] = (Byte)(bits >> (8 * i));
    Update(lenBytes, 8);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            out[4 * i + j] = (Byte)(_s[i] >> (8 * j));
}

// ---------------------------------------------------------------------------
// AES-256 (encryption direction only: CFB uses the forward cipher to decrypt too)
// ---------------------------------------------------------------------------

static Byte g_sbox[256];
static bool g_sboxReady = false;

static Byte Xtime(Byte x) { return (Byte)((x << 1) ^ ((x & 0x80) ? 0x1B : 0)); }
static Byte Rotl8(Byte x, unsigned n) { return (Byte)((x << n) | (x >> (8 - n))); }

static void InitSbox()
{
    if (g_sboxReady)
        return;
    Byte p = 1, q = 1;
    do
    {
        p = (Byte)(p ^ (p << 1) ^ ((p & 0x80) ? 0x1B : 0)); // p *= 3
        q = (Byte)(q ^ (q << 1));                            // q /= 3
        q = (Byte)(q ^ (q << 2));
        q = (Byte)(q ^ (q << 4));
        if (q & 0x80)
            q ^= 0x09;
        Byte x = (Byte)(q ^ Rotl8(q, 1) ^ Rotl8(q, 2) ^ Rotl8(q, 3) ^ Rotl8(q, 4));
        g_sbox[p] = (Byte)(x ^ 0x63);
    } while (p != 1);
    g_sbox[0] = 0x63;
    g_sboxReady = true;
}

void Aes256::Init(const Byte key[32])
{
    InitSbox();

    std::memcpy(_rk, key, 32);
    Byte rcon = 1;
    for (int i = 32; i < 240; i += 4)
    {
        Byte t[4];
        std::memcpy(t, _rk + i - 4, 4);
        if ((i % 32) == 0)
        {
            Byte tmp = t[0];
            t[0] = (Byte)(g_sbox[t[1]] ^ rcon);
            t[1] = g_sbox[t[2]];
            t[2] = g_sbox[t[3]];
            t[3] = g_sbox[tmp];
            rcon = Xtime(rcon);
        }
        else if ((i % 32) == 16)
        {
            for (int k = 0; k < 4; k++)
                t[k] = g_sbox[t[k]];
        }
        for (int k = 0; k < 4; k++)
            _rk[i + k] = (Byte)(_rk[i - 32 + k] ^ t[k]);
    }
}

void Aes256::EncryptBlock(const Byte in[16], Byte out[16]) const
{
    Byte s[16];
    for (int i = 0; i < 16; i++)
        s[i] = (Byte)(in[i] ^ _rk[i]);

    for (int round = 1; round <= 14; round++)
    {
        Byte t[16];
        // SubBytes + ShiftRows (state is column-major: s[r + 4c])
        for (int c = 0; c < 4; c++)
            for (int r = 0; r < 4; r++)
                t[r + 4 * c] = g_sbox[s[r + 4 * ((c + r) & 3)]];

        if (round != 14)
        {
            // MixColumns
            for (int c = 0; c < 4; c++)
            {
                const Byte a0 = t[4 * c], a1 = t[4 * c + 1], a2 = t[4 * c + 2], a3 = t[4 * c + 3];
                const Byte all = (Byte)(a0 ^ a1 ^ a2 ^ a3);
                s[4 * c]     = (Byte)(a0 ^ all ^ Xtime((Byte)(a0 ^ a1)));
                s[4 * c + 1] = (Byte)(a1 ^ all ^ Xtime((Byte)(a1 ^ a2)));
                s[4 * c + 2] = (Byte)(a2 ^ all ^ Xtime((Byte)(a2 ^ a3)));
                s[4 * c + 3] = (Byte)(a3 ^ all ^ Xtime((Byte)(a3 ^ a0)));
            }
        }
        else
            std::memcpy(s, t, 16);

        for (int i = 0; i < 16; i++)
            s[i] = (Byte)(s[i] ^ _rk[16 * round + i]);
    }
    std::memcpy(out, s, 16);
}

void CfbDecryptor::Init(const Byte key[32], const Byte iv[16])
{
    _aes.Init(key);
    std::memcpy(_reg, iv, 16);
    _pos = 0;
}

void CfbDecryptor::Decrypt(Byte *data, size_t size)
{
    for (size_t i = 0; i < size; i++)
    {
        if (_pos == 0)
            _aes.EncryptBlock(_reg, _ks);
        const Byte c = data[i];
        data[i] = (Byte)(c ^ _ks[_pos]);
        _reg[_pos] = c; // feedback register becomes the ciphertext block
        _pos = (_pos + 1) & 15;
    }
}

void DecryptBlockWithPrev(const Aes256 &aes, const Byte prevCipherBlock[16],
                           const Byte curCipherBlock[16], Byte outPlain[16])
{
    Byte ks[16];
    aes.EncryptBlock(prevCipherBlock, ks);
    for (int i = 0; i < 16; i++)
        outPlain[i] = (Byte)(ks[i] ^ curCipherBlock[i]);
}

bool DecryptAndVerify(const Byte key[32], const Byte iv[16], const Byte md5[16],
                      std::vector<Byte> &data, uint64_t length)
{
    if (length > data.size())
        return false;
    CfbDecryptor dec;
    dec.Init(key, iv);
    if (!data.empty())
        dec.Decrypt(data.data(), data.size());
    data.resize((size_t)length);

    Md5 h;
    if (!data.empty())
        h.Update(data.data(), data.size());
    Byte out[16];
    h.Final(out);
    return std::memcmp(out, md5, 16) == 0;
}

} // namespace PckCrypto
