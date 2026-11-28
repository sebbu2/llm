#include "RpgCrypto.h"
#include "MarshalJson.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace RpgMakerPlugin {

// Returns the CURRENT key, then advances it (key = key*7+3).
// RGSS1/2 XOR every field with the key as it is *before* advancing.
uint32_t RpgCrypto::NextRgss12Key(uint32_t& key) {
    const uint32_t cur = key;
    key = key * 7u + 3u;
    return cur;
}

void RpgCrypto::XorRgss12(std::vector<uint8_t>& data, uint32_t& key) {
    uint32_t curKey = key;
    size_t bytePos = 0;
    for (size_t i = 0; i < data.size(); ++i) {
        if (bytePos == 0) {
            curKey = NextRgss12Key(key);
        }
        uint8_t kByte = static_cast<uint8_t>((curKey >> (bytePos * 8u)) & 0xFFu);
        data[i] ^= kByte;
        bytePos = (bytePos + 1u) & 3u;
    }
}

uint32_t RpgCrypto::DeriveRgss3BaseKey(uint32_t rawHeaderKey) {
    return rawHeaderKey * 9u + 3u;
}

uint32_t RpgCrypto::DeriveRgss3EntryKey(uint32_t baseKey, uint32_t entrySize) {
    return (entrySize ^ baseKey) & 0xFFFFFFFFu;
}

void RpgCrypto::XorRgss3(std::vector<uint8_t>& data, uint32_t entryKey) {
    uint32_t key = entryKey;
    size_t bytePos = 0;
    for (size_t i = 0; i < data.size(); ++i) {
        if (bytePos == 0 && i >= 4) {
            key = key * 7u + 3u;
        }
        uint8_t kByte = static_cast<uint8_t>((key >> (bytePos * 8u)) & 0xFFu);
        data[i] ^= kByte;
        bytePos = (bytePos + 1u) & 3u;
    }
}

static int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool RpgCrypto::ParseHexKey16(const std::string& hex32, uint8_t outKey[16]) {
    if (hex32.size() != 32) return false;
    for (size_t i = 0; i < 16; ++i) {
        int hi = HexVal(hex32[i * 2]);
        int lo = HexVal(hex32[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        outKey[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

bool RpgCrypto::HasMvMzHeader(const std::vector<uint8_t>& data) {
    if (data.size() < 16) return false;
    return std::memcmp(data.data(), "RPGMV\0", 6) == 0 ||
           std::memcmp(data.data(), "RPGMZ\0", 6) == 0;
}

bool RpgCrypto::DecryptMvMzAsset(const std::vector<uint8_t>& encrypted,
                                 const uint8_t key[16],
                                 std::vector<uint8_t>& outPlain) {
    constexpr size_t kHeaderSize = 16;
    if (encrypted.size() <= kHeaderSize) return false;
    outPlain.assign(encrypted.begin() + kHeaderSize, encrypted.end());
    if (key) {
        const size_t xorLen = std::min<size_t>(16, outPlain.size());
        for (size_t i = 0; i < xorLen; ++i) {
            outPlain[i] ^= key[i];
        }
    }
    return true;
}

std::vector<uint8_t> RpgCrypto::EncryptMvMzAsset(const std::vector<uint8_t>& plain,
                                                 const uint8_t key[16],
                                                 const uint8_t headerMagic[16]) {
    constexpr size_t kHeaderSize = 16;
    std::vector<uint8_t> out;
    out.reserve(kHeaderSize + plain.size());
    out.insert(out.end(), headerMagic, headerMagic + kHeaderSize);
    std::vector<uint8_t> body = plain;
    if (key) {
        const size_t xorLen = std::min<size_t>(16, body.size());
        for (size_t i = 0; i < xorLen; ++i) {
            body[i] ^= key[i];
        }
    }
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

// --- Pure C++ Deflate / Zlib (RFC 1951 + RFC 1950) ---
namespace {

struct BitReader {
    const uint8_t* data;
    size_t size;
    size_t pos = 0;
    uint32_t bitBuf = 0;
    int bitCount = 0;

    void ensure(int n) {
        while (bitCount < n && pos < size) {
            bitBuf |= static_cast<uint32_t>(data[pos++]) << bitCount;
            bitCount += 8;
        }
    }
    uint32_t readBits(int n) {
        if (n == 0) return 0;
        ensure(n);
        uint32_t val = bitBuf & ((1u << n) - 1u);
        bitBuf >>= n;
        bitCount -= n;
        return val;
    }
    void alignByte() {
        int rem = bitCount % 8;
        if (rem > 0) {
            bitBuf >>= rem;
            bitCount -= rem;
        }
    }
    uint16_t readU16LE() {
        alignByte();
        if (pos + 2 > size) return 0;
        uint16_t v = static_cast<uint16_t>(data[pos]) | (static_cast<uint16_t>(data[pos + 1]) << 8);
        pos += 2;
        return v;
    }
};

struct HuffmanTree {
    static constexpr int kMaxBits = 15;
    int counts[kMaxBits + 1]{};
    std::vector<int> symbols;
    int tableBits = 15;
    struct Entry { int sym; int len; };
    std::vector<Entry> table;

    bool build(const int* lengths, int numSymbols) {
        std::memset(counts, 0, sizeof(counts));
        for (int i = 0; i < numSymbols; ++i) {
            if (lengths[i] < 0 || lengths[i] > kMaxBits) return false;
            counts[lengths[i]]++;
        }
        counts[0] = 0;
        int left = 1;
        for (int len = 1; len <= kMaxBits; ++len) {
            left <<= 1;
            left -= counts[len];
            if (left < 0) return false;
        }
        int offsets[kMaxBits + 1]{};
        int code = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            code = (code + counts[len - 1]) << 1;
            offsets[len] = code;
        }
        symbols.assign(numSymbols, -1);
        std::vector<std::pair<uint32_t, int>> entries;
        std::vector<int> nextCode(kMaxBits + 1, 0);
        for (int len = 1; len <= kMaxBits; ++len) nextCode[len] = offsets[len];

        for (int sym = 0; sym < numSymbols; ++sym) {
            int len = lengths[sym];
            if (len > 0) {
                uint32_t c = static_cast<uint32_t>(nextCode[len]++);
                uint32_t rev = 0;
                for (int b = 0; b < len; ++b) {
                    rev = (rev << 1) | ((c >> b) & 1u);
                }
                entries.push_back({rev | (static_cast<uint32_t>(len) << 16), sym});
            }
        }
        std::sort(entries.begin(), entries.end());
        tableBits = kMaxBits;
        table.assign(1u << tableBits, {-1, 0});
        for (const auto& e : entries) {
            int len = static_cast<int>(e.first >> 16);
            uint32_t rev = e.first & 0xFFFFu;
            int sym = e.second;
            int fill = 1 << (tableBits - len);
            for (int f = 0; f < fill; ++f) {
                uint32_t idx = rev | (static_cast<uint32_t>(f) << len);
                table[idx] = {sym, len};
            }
        }
        return true;
    }

    int decode(BitReader& br) const {
        br.ensure(tableBits);
        uint32_t mask = (1u << tableBits) - 1u;
        Entry e = table[br.bitBuf & mask];
        if (e.sym < 0 || e.len <= 0) return -1;
        br.bitBuf >>= e.len;
        br.bitCount -= e.len;
        return e.sym;
    }
};

uint32_t Adler32(const uint8_t* data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

} // namespace

bool RpgCrypto::ZlibInflate(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& dst) {
    dst.clear();
    if (!src || srcLen < 2) return false;
    uint8_t cmf = src[0];
    uint8_t flg = src[1];
    if ((cmf & 0x0F) != 8) return false;
    if (((static_cast<uint16_t>(cmf) << 8) + flg) % 31 != 0) return false;
    bool hasDict = (flg & 0x20) != 0;
    size_t headerLen = hasDict ? 6 : 2;
    if (srcLen <= headerLen + 4) return false;

    BitReader br{src + headerLen, srcLen - headerLen - 4};
    static const int kLenBase[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static const int kLenExtra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static const int kDistBase[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
        1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static const int kDistExtra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };

    bool bfinal = false;
    while (!bfinal) {
        bfinal = br.readBits(1) != 0;
        uint32_t btype = br.readBits(2);
        if (btype == 0) {
            uint16_t len = br.readU16LE();
            uint16_t nlen = br.readU16LE();
            if ((len ^ 0xFFFFu) != nlen) return false;
            if (br.pos + len > br.size) return false;
            dst.insert(dst.end(), br.data + br.pos, br.data + br.pos + len);
            br.pos += len;
        } else if (btype == 1 || btype == 2) {
            HuffmanTree litLenTree, distTree;
            if (btype == 1) {
                int ll[288];
                for (int i = 0; i <= 143; ++i) ll[i] = 8;
                for (int i = 144; i <= 255; ++i) ll[i] = 9;
                for (int i = 256; i <= 279; ++i) ll[i] = 7;
                for (int i = 280; i <= 287; ++i) ll[i] = 8;
                int dl[32];
                for (int i = 0; i < 32; ++i) dl[i] = 5;
                if (!litLenTree.build(ll, 288) || !distTree.build(dl, 32)) return false;
            } else {
                int hlit = static_cast<int>(br.readBits(5)) + 257;
                int hdist = static_cast<int>(br.readBits(5)) + 1;
                int hclen = static_cast<int>(br.readBits(4)) + 4;
                static const int kOrder[19] = {
                    16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
                };
                int clLens[19]{};
                for (int i = 0; i < hclen; ++i) {
                    clLens[kOrder[i]] = static_cast<int>(br.readBits(3));
                }
                HuffmanTree clTree;
                if (!clTree.build(clLens, 19)) return false;
                int total = hlit + hdist;
                std::vector<int> combined(total, 0);
                int idx = 0;
                while (idx < total) {
                    int sym = clTree.decode(br);
                    if (sym < 0) return false;
                    if (sym <= 15) {
                        combined[idx++] = sym;
                    } else if (sym == 16) {
                        int rep = static_cast<int>(br.readBits(2)) + 3;
                        int prev = (idx > 0) ? combined[idx - 1] : 0;
                        for (int r = 0; r < rep && idx < total; ++r) combined[idx++] = prev;
                    } else if (sym == 17) {
                        int rep = static_cast<int>(br.readBits(3)) + 3;
                        for (int r = 0; r < rep && idx < total; ++r) combined[idx++] = 0;
                    } else if (sym == 18) {
                        int rep = static_cast<int>(br.readBits(7)) + 11;
                        for (int r = 0; r < rep && idx < total; ++r) combined[idx++] = 0;
                    } else {
                        return false;
                    }
                }
                if (!litLenTree.build(combined.data(), hlit) ||
                    !distTree.build(combined.data() + hlit, hdist)) {
                    return false;
                }
            }

            while (true) {
                int sym = litLenTree.decode(br);
                if (sym < 0) return false;
                if (sym < 256) {
                    dst.push_back(static_cast<uint8_t>(sym));
                } else if (sym == 256) {
                    break;
                } else {
                    int lenIdx = sym - 257;
                    if (lenIdx >= 29) return false;
                    int length = kLenBase[lenIdx] + static_cast<int>(br.readBits(kLenExtra[lenIdx]));
                    int distSym = distTree.decode(br);
                    if (distSym < 0 || distSym >= 30) return false;
                    int dist = kDistBase[distSym] + static_cast<int>(br.readBits(kDistExtra[distSym]));
                    if (dist <= 0 || static_cast<size_t>(dist) > dst.size()) return false;
                    for (int k = 0; k < length; ++k) {
                        uint8_t b = dst[dst.size() - static_cast<size_t>(dist)];
                        dst.push_back(b);
                    }
                }
            }
        } else {
            return false;
        }
    }

    size_t adlerPos = srcLen - 4;
    uint32_t expectedAdler = (static_cast<uint32_t>(src[adlerPos]) << 24) |
                           (static_cast<uint32_t>(src[adlerPos + 1]) << 16) |
                           (static_cast<uint32_t>(src[adlerPos + 2]) << 8) |
                           static_cast<uint32_t>(src[adlerPos + 3]);
    if (Adler32(dst.data(), dst.size()) != expectedAdler) {
        return false;
    }
    return true;
}

namespace {

struct BitWriter {
    std::vector<uint8_t>& out;
    uint32_t acc = 0;
    int n = 0;
    explicit BitWriter(std::vector<uint8_t>& o) : out(o) {}
    // LSB-first (header bits, extra bits)
    void bits(uint32_t v, int c) {
        acc |= v << n;
        n += c;
        while (n >= 8) { out.push_back(static_cast<uint8_t>(acc & 0xFFu)); acc >>= 8; n -= 8; }
    }
    // Huffman codes are packed MSB-first
    void code(uint32_t c, int len) {
        uint32_t r = 0;
        for (int i = 0; i < len; ++i) r = (r << 1) | ((c >> i) & 1u);
        bits(r, len);
    }
    void flush() { if (n > 0) { out.push_back(static_cast<uint8_t>(acc & 0xFFu)); acc = 0; n = 0; } }
};

void PutFixedLitLen(BitWriter& w, int sym) {
    if (sym < 144) w.code(0x30u + static_cast<uint32_t>(sym), 8);
    else if (sym < 256) w.code(0x190u + static_cast<uint32_t>(sym - 144), 9);
    else if (sym < 280) w.code(static_cast<uint32_t>(sym - 256), 7);
    else w.code(0xC0u + static_cast<uint32_t>(sym - 280), 8);
}

const uint16_t kLenBase[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
const uint8_t kLenExtra[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
const uint16_t kDistBase[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
const uint8_t kDistExtra[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

void PutMatch(BitWriter& w, int len, int dist) {
    int lc = 28;
    while (lc > 0 && kLenBase[lc] > len) --lc;
    PutFixedLitLen(w, 257 + lc);
    if (kLenExtra[lc]) w.bits(static_cast<uint32_t>(len - kLenBase[lc]), kLenExtra[lc]);
    int dc = 29;
    while (dc > 0 && kDistBase[dc] > dist) --dc;
    w.code(static_cast<uint32_t>(dc), 5);
    if (kDistExtra[dc]) w.bits(static_cast<uint32_t>(dist - kDistBase[dc]), kDistExtra[dc]);
}

} // namespace

// level <= 0: stored blocks. Otherwise one fixed-Huffman block with LZ77 (hash chains, 32 KiB window).
bool RpgCrypto::ZlibDeflate(const uint8_t* src, size_t srcLen, int level, std::vector<uint8_t>& dst) {
    dst.clear();
    if (!src && srcLen > 0) return false;

    const bool stored = (level <= 0);
    uint8_t cmf = 0x78;
    uint8_t flg = stored ? 0x01 : 0x80; // FLEVEL bits; FCHECK fixed below
    while (((static_cast<uint16_t>(cmf) << 8) + flg) % 31 != 0) flg++;
    dst.push_back(cmf);
    dst.push_back(flg);

    if (stored) {
        size_t offset = 0;
        while (offset < srcLen || dst.size() == 2) {
            uint16_t chunk = static_cast<uint16_t>(std::min<size_t>(srcLen - offset, 65535u));
            bool isLast = (offset + chunk >= srcLen);
            dst.push_back(isLast ? 0x01u : 0x00u);
            uint16_t nlen = static_cast<uint16_t>(~chunk);
            dst.push_back(static_cast<uint8_t>(chunk & 0xFFu));
            dst.push_back(static_cast<uint8_t>((chunk >> 8) & 0xFFu));
            dst.push_back(static_cast<uint8_t>(nlen & 0xFFu));
            dst.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFFu));
            if (chunk > 0) {
                dst.insert(dst.end(), src + offset, src + offset + chunk);
                offset += chunk;
            }
            if (isLast) break;
        }
    } else {
        BitWriter w(dst);
        w.bits(1, 1); // BFINAL
        w.bits(1, 2); // BTYPE = fixed Huffman
        const size_t kWindow = 32768, kHashSize = 1u << 15;
        const int maxChain = 8 + 8 * std::min(level, 9);
        std::vector<int32_t> head(kHashSize, -1);
        std::vector<int32_t> prev(srcLen ? srcLen : 1, -1);
        auto hashAt = [&](size_t i) {
            return ((static_cast<uint32_t>(src[i]) << 10) ^ (static_cast<uint32_t>(src[i + 1]) << 5) ^ src[i + 2]) & (kHashSize - 1);
        };
        auto insert = [&](size_t i) {
            if (i + 2 < srcLen) {
                uint32_t h = hashAt(i);
                prev[i] = head[h];
                head[h] = static_cast<int32_t>(i);
            }
        };
        size_t i = 0;
        while (i < srcLen) {
            int bestLen = 0, bestDist = 0;
            if (i + 2 < srcLen) {
                const size_t maxLen = std::min<size_t>(258, srcLen - i);
                int32_t cand = head[hashAt(i)];
                for (int chain = 0; cand >= 0 && chain < maxChain; ++chain) {
                    size_t dist = i - static_cast<size_t>(cand);
                    if (dist > kWindow) break;
                    size_t l = 0;
                    while (l < maxLen && src[static_cast<size_t>(cand) + l] == src[i + l]) ++l;
                    if (static_cast<int>(l) > bestLen) {
                        bestLen = static_cast<int>(l);
                        bestDist = static_cast<int>(dist);
                        if (l == maxLen) break;
                    }
                    cand = prev[static_cast<size_t>(cand)];
                }
            }
            if (bestLen >= 3) {
                PutMatch(w, bestLen, bestDist);
                for (int k = 0; k < bestLen; ++k) insert(i + static_cast<size_t>(k));
                i += static_cast<size_t>(bestLen);
            } else {
                PutFixedLitLen(w, src[i]);
                insert(i);
                ++i;
            }
        }
        PutFixedLitLen(w, 256); // end of block
        w.flush();
        // Incompressible data: stored blocks are smaller than fixed-Huffman literals.
        const size_t storedSize = 2 + srcLen + 5 * (srcLen / 65535 + 1) + 4;
        if (dst.size() > storedSize) return ZlibDeflate(src, srcLen, 0, dst);
    }

    uint32_t adler = Adler32(src, srcLen);
    dst.push_back(static_cast<uint8_t>((adler >> 24) & 0xFFu));
    dst.push_back(static_cast<uint8_t>((adler >> 16) & 0xFFu));
    dst.push_back(static_cast<uint8_t>((adler >> 8) & 0xFFu));
    dst.push_back(static_cast<uint8_t>(adler & 0xFFu));
    return true;
}

// --- Ruby Marshal 4.8 Parser & Serializer ---
namespace {

struct MarshalReader {
    const uint8_t* p;
    size_t n;
    size_t pos = 0;
    std::vector<std::string> symbols;
    std::vector<MarshalValue> objects;

    bool readByte(uint8_t& out) {
        if (pos >= n) return false;
        out = p[pos++];
        return true;
    }
    bool readBytes(size_t count, std::vector<uint8_t>& out) {
        if (pos + count > n) return false;
        out.assign(p + pos, p + pos + count);
        pos += count;
        return true;
    }
    bool readStr(size_t count, std::string& out) {
        if (pos + count > n) return false;
        out.assign(reinterpret_cast<const char*>(p + pos), count);
        pos += count;
        return true;
    }
    bool readInt(int64_t& out) {
        uint8_t c = 0;
        if (!readByte(c)) return false;
        int8_t sc = static_cast<int8_t>(c);
        if (sc == 0) { out = 0; return true; }
        if (sc > 0) {
            if (sc <= 4) {
                int len = sc;
                if (pos + static_cast<size_t>(len) > n) return false;
                int64_t val = 0;
                for (int i = 0; i < len; ++i) {
                    val |= static_cast<int64_t>(p[pos++]) << (i * 8);
                }
                out = val;
                return true;
            }
            out = sc - 5;
            return true;
        } else {
            if (sc >= -4) {
                int len = -sc;
                if (pos + static_cast<size_t>(len) > n) return false;
                int64_t val = -1;
                for (int i = 0; i < len; ++i) {
                    val &= ~(static_cast<int64_t>(0xFF) << (i * 8));
                    val |= static_cast<int64_t>(p[pos++]) << (i * 8);
                }
                out = val;
                return true;
            }
            out = sc + 5;
            return true;
        }
    }
    bool readSymbol(std::string& sym) {
        uint8_t t = 0;
        if (!readByte(t)) return false;
        if (t == ':') {
            int64_t len = 0;
            if (!readInt(len) || len < 0) return false;
            if (!readStr(static_cast<size_t>(len), sym)) return false;
            symbols.push_back(sym);
            return true;
        }
        if (t == ';') {
            int64_t idx = 0;
            if (!readInt(idx) || idx < 0 || static_cast<size_t>(idx) >= symbols.size()) return false;
            sym = symbols[static_cast<size_t>(idx)];
            return true;
        }
        return false;
    }
    size_t reserveObjectSlot() {
        size_t slot = objects.size();
        objects.emplace_back();
        return slot;
    }
};

// Same algorithm as MRI's w_long: canonical, at most 4 payload bytes for 32-bit values.
void WriteMarshalInt(std::vector<uint8_t>& out, int64_t val) {
    if (val == 0) { out.push_back(0); return; }
    if (val > 0 && val < 123) { out.push_back(static_cast<uint8_t>(val + 5)); return; }
    if (val < 0 && val > -124) { out.push_back(static_cast<uint8_t>((val - 5) & 0xFF)); return; }
    uint8_t buf[9];
    int i;
    for (i = 1; i < 9; ++i) {
        buf[i] = static_cast<uint8_t>(val & 0xFF);
        val >>= 8; // arithmetic shift
        if (val == 0) { buf[0] = static_cast<uint8_t>(i); break; }
        if (val == -1) { buf[0] = static_cast<uint8_t>(-i); break; }
    }
    out.insert(out.end(), buf, buf + i + 1);
}

bool ParseMarshalNode(MarshalReader& r, MarshalValue& out) {
    uint8_t t = 0;
    if (!r.readByte(t)) return false;
    switch (t) {
        case '0':
            out.type = MarshalValueType::Nil;
            return true;
        case 'T':
            out.type = MarshalValueType::TrueVal;
            out.intVal = 1;
            return true;
        case 'F':
            out.type = MarshalValueType::FalseVal;
            out.intVal = 0;
            return true;
        case 'i': {
            out.type = MarshalValueType::Fixnum;
            return r.readInt(out.intVal);
        }
        case 'f': {
            size_t slot = r.reserveObjectSlot();
            out.type = MarshalValueType::FloatVal;
            int64_t len = 0;
            if (!r.readInt(len) || len < 0) return false;
            if (!r.readStr(static_cast<size_t>(len), out.strVal)) return false;
            r.objects[slot] = out;
            return true;
        }
        case '"': {
            size_t slot = r.reserveObjectSlot();
            out.type = MarshalValueType::StringVal;
            int64_t len = 0;
            if (!r.readInt(len) || len < 0) return false;
            if (!r.readBytes(static_cast<size_t>(len), out.rawBytes)) return false;
            out.strVal.assign(reinterpret_cast<const char*>(out.rawBytes.data()), out.rawBytes.size());
            r.objects[slot] = out;
            return true;
        }
        case ':': {
            out.type = MarshalValueType::SymbolVal;
            int64_t len = 0;
            if (!r.readInt(len) || len < 0) return false;
            if (!r.readStr(static_cast<size_t>(len), out.strVal)) return false;
            r.symbols.push_back(out.strVal);
            return true;
        }
        case ';': {
            out.type = MarshalValueType::SymbolVal;
            int64_t idx = 0;
            if (!r.readInt(idx) || idx < 0 || static_cast<size_t>(idx) >= r.symbols.size()) return false;
            out.intVal = idx;
            out.strVal = r.symbols[static_cast<size_t>(idx)];
            return true;
        }
        case '@': {
            int64_t idx = 0;
            if (!r.readInt(idx) || idx < 0 || static_cast<size_t>(idx) >= r.objects.size()) return false;
            out = r.objects[static_cast<size_t>(idx)];
            return true;
        }
        case '[': {
            size_t slot = r.reserveObjectSlot();
            out.type = MarshalValueType::ArrayVal;
            int64_t count = 0;
            if (!r.readInt(count) || count < 0 || static_cast<size_t>(count) > 2000000u) return false;
            out.elements.resize(static_cast<size_t>(count));
            for (int64_t i = 0; i < count; ++i) {
                if (!ParseMarshalNode(r, out.elements[static_cast<size_t>(i)])) return false;
            }
            r.objects[slot] = out;
            return true;
        }
        case '{': {
            size_t slot = r.reserveObjectSlot();
            out.type = MarshalValueType::HashVal;
            int64_t count = 0;
            if (!r.readInt(count) || count < 0 || static_cast<size_t>(count) > 2000000u) return false;
            for (int64_t i = 0; i < count; ++i) {
                MarshalValue k, v;
                if (!ParseMarshalNode(r, k) || !ParseMarshalNode(r, v)) return false;
                out.mapEntries.push_back({std::move(k), std::move(v)});
            }
            r.objects[slot] = out;
            return true;
        }
        case 'o': {
            size_t slot = r.reserveObjectSlot();
            out.type = MarshalValueType::ObjectVal;
            if (!r.readSymbol(out.className)) return false;
            int64_t ivCount = 0;
            if (!r.readInt(ivCount) || ivCount < 0 || static_cast<size_t>(ivCount) > 100000u) return false;
            for (int64_t i = 0; i < ivCount; ++i) {
                MarshalValue k, v;
                if (!ParseMarshalNode(r, k) || !ParseMarshalNode(r, v)) return false;
                out.mapEntries.push_back({std::move(k), std::move(v)});
            }
            r.objects[slot] = out;
            return true;
        }
        case 'u': {
            size_t slot = r.reserveObjectSlot();
            out.type = MarshalValueType::UserDefinedVal;
            if (!r.readSymbol(out.className)) return false;
            int64_t len = 0;
            if (!r.readInt(len) || len < 0) return false;
            if (!r.readBytes(static_cast<size_t>(len), out.rawBytes)) return false;
            r.objects[slot] = out;
            return true;
        }
        case 'I': {
            size_t objCountBefore = r.objects.size();
            MarshalValue inner;
            if (!ParseMarshalNode(r, inner)) return false;
            int64_t ivCount = 0;
            if (!r.readInt(ivCount) || ivCount < 0) return false;
            for (int64_t i = 0; i < ivCount; ++i) {
                MarshalValue k, v;
                if (!ParseMarshalNode(r, k) || !ParseMarshalNode(r, v)) return false;
                inner.mapEntries.push_back({std::move(k), std::move(v)});
            }
            if (r.objects.size() > objCountBefore) {
                r.objects[objCountBefore] = inner;
            }
            out = std::move(inner);
            return true;
        }
        case 'e': {
            std::string modName;
            if (!r.readSymbol(modName)) return false;
            return ParseMarshalNode(r, out);
        }
        default: {
            out.type = MarshalValueType::RawBlob;
            out.rawBytes.push_back(t);
            if (r.pos < r.n) {
                out.rawBytes.insert(out.rawBytes.end(), r.p + r.pos, r.p + r.n);
                r.pos = r.n;
            }
            return true;
        }
    }
}

void SerializeMarshalNode(const MarshalValue& v, std::vector<uint8_t>& out) {
    switch (v.type) {
        case MarshalValueType::Nil:
            out.push_back('0');
            break;
        case MarshalValueType::TrueVal:
            out.push_back('T');
            break;
        case MarshalValueType::FalseVal:
            out.push_back('F');
            break;
        case MarshalValueType::Fixnum:
            out.push_back('i');
            WriteMarshalInt(out, v.intVal);
            break;
        case MarshalValueType::FloatVal:
            out.push_back('f');
            WriteMarshalInt(out, static_cast<int64_t>(v.strVal.size()));
            out.insert(out.end(), v.strVal.begin(), v.strVal.end());
            break;
        case MarshalValueType::StringVal:
            out.push_back('"');
            WriteMarshalInt(out, static_cast<int64_t>(v.rawBytes.size()));
            out.insert(out.end(), v.rawBytes.begin(), v.rawBytes.end());
            break;
        case MarshalValueType::SymbolVal:
            out.push_back(':');
            WriteMarshalInt(out, static_cast<int64_t>(v.strVal.size()));
            out.insert(out.end(), v.strVal.begin(), v.strVal.end());
            break;
        case MarshalValueType::ArrayVal:
            out.push_back('[');
            WriteMarshalInt(out, static_cast<int64_t>(v.elements.size()));
            for (const auto& el : v.elements) SerializeMarshalNode(el, out);
            break;
        case MarshalValueType::HashVal:
            out.push_back('{');
            WriteMarshalInt(out, static_cast<int64_t>(v.mapEntries.size()));
            for (const auto& kv : v.mapEntries) {
                SerializeMarshalNode(kv.first, out);
                SerializeMarshalNode(kv.second, out);
            }
            break;
        case MarshalValueType::ObjectVal:
            out.push_back('o');
            out.push_back(':');
            WriteMarshalInt(out, static_cast<int64_t>(v.className.size()));
            out.insert(out.end(), v.className.begin(), v.className.end());
            WriteMarshalInt(out, static_cast<int64_t>(v.mapEntries.size()));
            for (const auto& kv : v.mapEntries) {
                SerializeMarshalNode(kv.first, out);
                SerializeMarshalNode(kv.second, out);
            }
            break;
        case MarshalValueType::UserDefinedVal:
            out.push_back('u');
            out.push_back(':');
            WriteMarshalInt(out, static_cast<int64_t>(v.className.size()));
            out.insert(out.end(), v.className.begin(), v.className.end());
            WriteMarshalInt(out, static_cast<int64_t>(v.rawBytes.size()));
            out.insert(out.end(), v.rawBytes.begin(), v.rawBytes.end());
            break;
        case MarshalValueType::RawBlob:
            out.insert(out.end(), v.rawBytes.begin(), v.rawBytes.end());
            break;
    }
}

void CollectStringsFromMarshal(const MarshalValue& node, std::vector<std::string>& outStrings, size_t maxCount = 256) {
    if (outStrings.size() >= maxCount) return;
    if (node.type == MarshalValueType::StringVal && !node.strVal.empty()) {
        outStrings.push_back(node.strVal);
    }
    for (const auto& el : node.elements) {
        CollectStringsFromMarshal(el, outStrings, maxCount);
    }
    for (const auto& kv : node.mapEntries) {
        CollectStringsFromMarshal(kv.first, outStrings, maxCount);
        CollectStringsFromMarshal(kv.second, outStrings, maxCount);
    }
}

// --- JSON Serialization & Parsing ---
} // namespace

bool RpgCrypto::IsRubyMarshal(const std::vector<uint8_t>& data) {
    return data.size() >= 2 && data[0] == 0x04 && data[1] == 0x08;
}

bool RpgCrypto::ParseMarshal(const std::vector<uint8_t>& data, MarshalValue& outRoot) {
    if (!IsRubyMarshal(data)) return false;
    MarshalReader r{data.data() + 2, data.size() - 2, 0, {}, {}};
    return ParseMarshalNode(r, outRoot);
}

std::vector<uint8_t> RpgCrypto::SerializeMarshal(const MarshalValue& root) {
    std::vector<uint8_t> out;
    out.push_back(0x04);
    out.push_back(0x08);
    SerializeMarshalNode(root, out);
    return out;
}

std::string RpgCrypto::MarshalToJson(const std::string& /*virtualPath*/, const std::vector<uint8_t>& marshalBytes, bool /*pretty*/) {
    std::string json;
    if (!MarshalJson::MarshalToJson(marshalBytes, json)) return std::string(); // empty: unsupported content
    return json;
}

bool RpgCrypto::JsonToMarshal(const std::string& /*virtualPath*/, const std::string& jsonText, int zlibLevel, std::vector<uint8_t>& outMarshalBytes) {
    return MarshalJson::JsonToMarshal(jsonText, outMarshalBytes, nullptr, zlibLevel);
}

DataFileSummary RpgCrypto::InspectDataFile(const std::string& virtualPath, const std::vector<uint8_t>& bytes) {
    DataFileSummary summary;
    std::string lower = virtualPath;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (lower.find("scripts") != std::string::npos) {
        summary.kind = "Scripts";
    } else if (lower.find("system") != std::string::npos) {
        summary.kind = "System";
    } else if (lower.find("states") != std::string::npos) {
        summary.kind = "States";
    } else {
        summary.kind = "MarshalData";
    }

    if (!ParseMarshal(bytes, summary.root)) {
        summary.parsedOk = false;
        return summary;
    }
    summary.parsedOk = true;

    if (summary.root.type == MarshalValueType::ArrayVal &&
        (summary.kind == "Scripts" ||
         (!summary.root.elements.empty() && summary.root.elements[0].type == MarshalValueType::ArrayVal))) {
        summary.isScriptsArray = true;
        for (size_t i = 0; i < summary.root.elements.size(); ++i) {
            const auto& row = summary.root.elements[i];
            if (row.type == MarshalValueType::ArrayVal && row.elements.size() >= 3) {
                ScriptEntry se;
                se.id = row.elements[0].intVal;
                se.title = row.elements[1].strVal;
                se.rawOrZlibBytes = row.elements[2].rawBytes;
                std::vector<uint8_t> inflated;
                if (!se.rawOrZlibBytes.empty() &&
                    ZlibInflate(se.rawOrZlibBytes.data(), se.rawOrZlibBytes.size(), inflated)) {
                    se.scriptText.assign(reinterpret_cast<const char*>(inflated.data()), inflated.size());
                } else {
                    se.scriptText.assign(reinterpret_cast<const char*>(se.rawOrZlibBytes.data()), se.rawOrZlibBytes.size());
                }
                summary.scripts.push_back(std::move(se));
            }
        }
    }

    CollectStringsFromMarshal(summary.root, summary.extractedStrings);
    return summary;
}

std::string RpgCrypto::RenderHumanSummary(const std::string& virtualPath, const std::vector<uint8_t>& bytes) {
    DataFileSummary info = InspectDataFile(virtualPath, bytes);
    std::ostringstream oss;
    oss << "# RPG Maker Data Unpacked View: " << virtualPath << "\n";
    oss << "# Kind: " << info.kind << " | Ruby Marshal 4.8 Parsed: " << (info.parsedOk ? "yes" : "no") << "\n\n";

    if (info.isScriptsArray && !info.scripts.empty()) {
        for (const auto& s : info.scripts) {
            oss << "=== SCRIPT #" << s.id << ": " << s.title << " ===\n";
            oss << s.scriptText << "\n\n";
        }
        return oss.str();
    }

    if (!info.extractedStrings.empty()) {
        oss << "=== Extracted Strings / Fields (" << info.extractedStrings.size() << ") ===\n";
        for (const auto& str : info.extractedStrings) {
            oss << " - " << str << "\n";
        }
        oss << "\n";
    }

    oss << "=== Raw Payload Hex Preview ===\n";
    size_t previewLen = std::min<size_t>(bytes.size(), 256);
    static const char kHex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < previewLen; ++i) {
        uint8_t b = bytes[i];
        oss << kHex[(b >> 4) & 0xF] << kHex[b & 0xF] << (((i + 1) % 16 == 0) ? '\n' : ' ');
    }
    oss << "\n";
    return oss.str();
}

std::vector<uint8_t> RpgCrypto::RebuildScriptsMarshalFromText(const std::string& packedScriptText, int zlibLevel) {
    MarshalValue arr;
    arr.type = MarshalValueType::ArrayVal;

    const std::string kHeaderPrefix = "=== SCRIPT #";
    size_t pos = 0;
    int64_t autoId = 1;

    auto pushSection = [&](int64_t id, const std::string& title, const std::string& code) {
        MarshalValue row;
        row.type = MarshalValueType::ArrayVal;

        MarshalValue idVal;
        idVal.type = MarshalValueType::Fixnum;
        idVal.intVal = id;

        MarshalValue titleVal;
        titleVal.type = MarshalValueType::StringVal;
        titleVal.strVal = title;
        titleVal.rawBytes.assign(title.begin(), title.end());

        std::vector<uint8_t> compressed;
        ZlibDeflate(reinterpret_cast<const uint8_t*>(code.data()), code.size(), zlibLevel, compressed);

        MarshalValue codeVal;
        codeVal.type = MarshalValueType::StringVal;
        codeVal.rawBytes = std::move(compressed);
        codeVal.strVal.assign(reinterpret_cast<const char*>(codeVal.rawBytes.data()), codeVal.rawBytes.size());

        row.elements.push_back(std::move(idVal));
        row.elements.push_back(std::move(titleVal));
        row.elements.push_back(std::move(codeVal));
        arr.elements.push_back(std::move(row));
    };

    while (pos < packedScriptText.size()) {
        size_t start = packedScriptText.find(kHeaderPrefix, pos);
        if (start == std::string::npos) {
            if (arr.elements.empty()) {
                pushSection(autoId++, "Main", packedScriptText.substr(pos));
            }
            break;
        }
        size_t lineEnd = packedScriptText.find('\n', start);
        std::string headerLine = (lineEnd == std::string::npos)
            ? packedScriptText.substr(start)
            : packedScriptText.substr(start, lineEnd - start);

        int64_t id = autoId++;
        std::string title = "Section";
        size_t colonPos = headerLine.find(':');
        if (colonPos != std::string::npos) {
            std::string idPart = headerLine.substr(kHeaderPrefix.size(), colonPos - kHeaderPrefix.size());
            try { id = std::stoll(idPart); } catch (...) {}
            std::string rest = headerLine.substr(colonPos + 1);
            size_t endMarker = rest.find(" ===");
            title = (endMarker == std::string::npos) ? rest : rest.substr(0, endMarker);
            while (!title.empty() && title.front() == ' ') title.erase(title.begin());
        }

        size_t bodyStart = (lineEnd == std::string::npos) ? packedScriptText.size() : (lineEnd + 1);
        size_t nextStart = packedScriptText.find(kHeaderPrefix, bodyStart);
        std::string body = (nextStart == std::string::npos)
            ? packedScriptText.substr(bodyStart)
            : packedScriptText.substr(bodyStart, nextStart - bodyStart);

        while (!body.empty() && (body.back() == '\n' || body.back() == '\r')) {
            body.pop_back();
        }
        pushSection(id, title, body);
        if (nextStart == std::string::npos) break;
        pos = nextStart;
    }

    return SerializeMarshal(arr);
}

} // namespace RpgMakerPlugin
