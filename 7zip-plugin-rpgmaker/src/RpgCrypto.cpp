#include "RpgCrypto.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace RpgMakerPlugin {

uint32_t RpgCrypto::NextRgss12Key(uint32_t& key) {
    key = key * 7u + 3u;
    return key;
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

bool RpgCrypto::ZlibDeflate(const uint8_t* src, size_t srcLen, int /*level*/, std::vector<uint8_t>& dst) {
    dst.clear();
    if (!src && srcLen > 0) return false;

    uint8_t cmf = 0x78;
    uint8_t flg = 0x01;
    while (((static_cast<uint16_t>(cmf) << 8) + flg) % 31 != 0) flg++;
    dst.push_back(cmf);
    dst.push_back(flg);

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

void WriteMarshalInt(std::vector<uint8_t>& out, int64_t val) {
    if (val == 0) {
        out.push_back(0);
        return;
    }
    if (val > 0 && val < 123) {
        out.push_back(static_cast<uint8_t>(val + 5));
        return;
    }
    if (val < 0 && val > -124) {
        out.push_back(static_cast<uint8_t>(static_cast<int8_t>(val - 5)));
        return;
    }
    uint8_t buf[8]{};
    int len = 0;
    if (val > 0) {
        uint64_t u = static_cast<uint64_t>(val);
        while (u > 0 && len < 8) {
            buf[len++] = static_cast<uint8_t>(u & 0xFFu);
            u >>= 8;
        }
        out.push_back(static_cast<uint8_t>(len));
        out.insert(out.end(), buf, buf + len);
    } else {
        uint64_t u = static_cast<uint64_t>(val);
        while (len < 8) {
            buf[len] = static_cast<uint8_t>(u & 0xFFu);
            u >>= 8;
            len++;
            if (u == ~0ULL && (buf[len - 1] & 0x80u)) break;
        }
        out.push_back(static_cast<uint8_t>(static_cast<int8_t>(-len)));
        out.insert(out.end(), buf, buf + len);
    }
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
void JsonEscapeString(const std::string& s, std::ostringstream& oss) {
    oss << '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"':  oss << "\\\""; break;
            case '\\': oss << "\\\\"; break;
            case '\b': oss << "\\b";  break;
            case '\f': oss << "\\f";  break;
            case '\n': oss << "\\n";  break;
            case '\r': oss << "\\r";  break;
            case '\t': oss << "\\t";  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    oss << buf;
                } else {
                    oss << static_cast<char>(c);
                }
                break;
        }
    }
    oss << '"';
}

std::string BytesToHex(const std::vector<uint8_t>& bytes) {
    static const char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (uint8_t b : bytes) {
        out.push_back(kHex[(b >> 4) & 0xF]);
        out.push_back(kHex[b & 0xF]);
    }
    return out;
}

bool HexToBytes(const std::string& hex, std::vector<uint8_t>& out) {
    if (hex.size() % 2 != 0) return false;
    out.clear();
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        int hi = HexVal(hex[i]);
        int lo = HexVal(hex[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return true;
}

void EmitIndent(std::ostringstream& oss, bool pretty, int depth) {
    if (!pretty) return;
    oss << '\n';
    for (int i = 0; i < depth; ++i) oss << "  ";
}

void EmitMarshalNodeAsJson(const MarshalValue& v, std::ostringstream& oss, bool pretty, int depth) {
    switch (v.type) {
        case MarshalValueType::Nil:
            oss << "null";
            break;
        case MarshalValueType::TrueVal:
            oss << "true";
            break;
        case MarshalValueType::FalseVal:
            oss << "false";
            break;
        case MarshalValueType::Fixnum:
            oss << v.intVal;
            break;
        case MarshalValueType::FloatVal:
            oss << (v.strVal.empty() ? "0.0" : v.strVal);
            break;
        case MarshalValueType::StringVal:
            JsonEscapeString(v.strVal, oss);
            break;
        case MarshalValueType::SymbolVal:
            oss << "{\"$sym\":";
            JsonEscapeString(v.strVal, oss);
            oss << "}";
            break;
        case MarshalValueType::ArrayVal: {
            oss << '[';
            for (size_t i = 0; i < v.elements.size(); ++i) {
                if (i > 0) oss << ',';
                EmitIndent(oss, pretty, depth + 1);
                EmitMarshalNodeAsJson(v.elements[i], oss, pretty, depth + 1);
            }
            if (!v.elements.empty()) EmitIndent(oss, pretty, depth);
            oss << ']';
            break;
        }
        case MarshalValueType::HashVal: {
            oss << "{\"$hash\":[";
            for (size_t i = 0; i < v.mapEntries.size(); ++i) {
                if (i > 0) oss << ',';
                EmitIndent(oss, pretty, depth + 1);
                oss << '[';
                EmitMarshalNodeAsJson(v.mapEntries[i].first, oss, pretty, depth + 1);
                oss << ',';
                EmitMarshalNodeAsJson(v.mapEntries[i].second, oss, pretty, depth + 1);
                oss << ']';
            }
            if (!v.mapEntries.empty()) EmitIndent(oss, pretty, depth);
            oss << "]}";
            break;
        }
        case MarshalValueType::ObjectVal: {
            oss << '{';
            EmitIndent(oss, pretty, depth + 1);
            oss << "\"$ruby_class\":";
            JsonEscapeString(v.className, oss);
            for (const auto& kv : v.mapEntries) {
                oss << ',';
                EmitIndent(oss, pretty, depth + 1);
                JsonEscapeString(kv.first.strVal, oss);
                oss << (pretty ? ": " : ":");
                EmitMarshalNodeAsJson(kv.second, oss, pretty, depth + 1);
            }
            EmitIndent(oss, pretty, depth);
            oss << '}';
            break;
        }
        case MarshalValueType::UserDefinedVal: {
            oss << '{';
            EmitIndent(oss, pretty, depth + 1);
            oss << "\"$user_class\":";
            JsonEscapeString(v.className, oss);
            oss << ',';
            EmitIndent(oss, pretty, depth + 1);
            oss << "\"$hex\":";
            JsonEscapeString(BytesToHex(v.rawBytes), oss);
            EmitIndent(oss, pretty, depth);
            oss << '}';
            break;
        }
        case MarshalValueType::RawBlob:
            oss << "{\"$raw_hex\":";
            JsonEscapeString(BytesToHex(v.rawBytes), oss);
            oss << '}';
            break;
    }
}

struct JsonParser {
    const std::string& s;
    size_t pos = 0;

    void skipWs() {
        while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r')) {
            ++pos;
        }
    }

    bool match(char c) {
        skipWs();
        if (pos < s.size() && s[pos] == c) { ++pos; return true; }
        return false;
    }

    bool parseString(std::string& out) {
        skipWs();
        if (pos >= s.size() || s[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < s.size()) {
            char c = s[pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos >= s.size()) return false;
                char esc = s[pos++];
                switch (esc) {
                    case '"':  out.push_back('"');  break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/');  break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        if (pos + 4 > s.size()) return false;
                        uint32_t cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            int hv = HexVal(s[pos++]);
                            if (hv < 0) return false;
                            cp = (cp << 4) | static_cast<uint32_t>(hv);
                        }
                        if (cp < 0x80) out.push_back(static_cast<char>(cp));
                        else if (cp < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parseValue(MarshalValue& out) {
        skipWs();
        if (pos >= s.size()) return false;
        char c = s[pos];
        if (c == '"') {
            std::string str;
            if (!parseString(str)) return false;
            out.type = MarshalValueType::StringVal;
            out.strVal = str;
            out.rawBytes.assign(str.begin(), str.end());
            return true;
        }
        if (c == '[') {
            ++pos;
            out.type = MarshalValueType::ArrayVal;
            out.elements.clear();
            if (match(']')) return true;
            while (true) {
                MarshalValue item;
                if (!parseValue(item)) return false;
                out.elements.push_back(std::move(item));
                if (match(']')) return true;
                if (!match(',')) return false;
            }
        }
        if (c == '{') {
            ++pos;
            std::vector<std::pair<std::string, MarshalValue>> fields;
            if (!match('}')) {
                while (true) {
                    std::string key;
                    if (!parseString(key) || !match(':')) return false;
                    MarshalValue val;
                    if (!parseValue(val)) return false;
                    fields.push_back({std::move(key), std::move(val)});
                    if (match('}')) break;
                    if (!match(',')) return false;
                }
            }
            if (fields.size() == 1 && fields[0].first == "$sym") {
                out.type = MarshalValueType::SymbolVal;
                out.strVal = fields[0].second.strVal;
                return true;
            }
            if (fields.size() == 1 && fields[0].first == "$raw_hex") {
                out.type = MarshalValueType::RawBlob;
                return HexToBytes(fields[0].second.strVal, out.rawBytes);
            }
            if (fields.size() == 1 && fields[0].first == "$hash" &&
                fields[0].second.type == MarshalValueType::ArrayVal) {
                out.type = MarshalValueType::HashVal;
                for (auto& pairNode : fields[0].second.elements) {
                    if (pairNode.type != MarshalValueType::ArrayVal || pairNode.elements.size() != 2) return false;
                    out.mapEntries.push_back({std::move(pairNode.elements[0]), std::move(pairNode.elements[1])});
                }
                return true;
            }
            if (fields.size() == 2 && fields[0].first == "$user_class" && fields[1].first == "$hex") {
                out.type = MarshalValueType::UserDefinedVal;
                out.className = fields[0].second.strVal;
                return HexToBytes(fields[1].second.strVal, out.rawBytes);
            }
            if (!fields.empty() && fields[0].first == "$ruby_class") {
                out.type = MarshalValueType::ObjectVal;
                out.className = fields[0].second.strVal;
                for (size_t i = 1; i < fields.size(); ++i) {
                    MarshalValue symKey;
                    symKey.type = MarshalValueType::SymbolVal;
                    symKey.strVal = fields[i].first;
                    out.mapEntries.push_back({std::move(symKey), std::move(fields[i].second)});
                }
                return true;
            }
            out.type = MarshalValueType::HashVal;
            for (auto& kv : fields) {
                MarshalValue k;
                k.type = MarshalValueType::StringVal;
                k.strVal = kv.first;
                k.rawBytes.assign(kv.first.begin(), kv.first.end());
                out.mapEntries.push_back({std::move(k), std::move(kv.second)});
            }
            return true;
        }
        if (s.compare(pos, 4, "null") == 0) { pos += 4; out.type = MarshalValueType::Nil; return true; }
        if (s.compare(pos, 4, "true") == 0) { pos += 4; out.type = MarshalValueType::TrueVal; out.intVal = 1; return true; }
        if (s.compare(pos, 5, "false") == 0) { pos += 5; out.type = MarshalValueType::FalseVal; out.intVal = 0; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = pos;
            bool isFloat = false;
            if (s[pos] == '-') ++pos;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
            if (pos < s.size() && s[pos] == '.') {
                isFloat = true;
                ++pos;
                while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
            }
            if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
                isFloat = true;
                ++pos;
                if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
                while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') ++pos;
            }
            std::string numStr = s.substr(start, pos - start);
            if (isFloat) {
                out.type = MarshalValueType::FloatVal;
                out.strVal = numStr;
            } else {
                out.type = MarshalValueType::Fixnum;
                out.intVal = std::stoll(numStr);
            }
            return true;
        }
        return false;
    }
};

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

std::string RpgCrypto::MarshalToJson(const std::string& virtualPath, const std::vector<uint8_t>& marshalBytes, bool pretty) {
    DataFileSummary info = InspectDataFile(virtualPath, marshalBytes);
    std::ostringstream oss;
    if (!info.parsedOk) {
        oss << "{\"$raw_hex\":";
        JsonEscapeString(BytesToHex(marshalBytes), oss);
        oss << "}\n";
        return oss.str();
    }

    if (info.isScriptsArray && !info.scripts.empty()) {
        oss << "{\n  \"$scripts\": [";
        for (size_t i = 0; i < info.scripts.size(); ++i) {
            if (i > 0) oss << ',';
            oss << "\n    {\"id\": " << info.scripts[i].id << ", \"title\": ";
            JsonEscapeString(info.scripts[i].title, oss);
            oss << ", \"code\": ";
            JsonEscapeString(info.scripts[i].scriptText, oss);
            oss << '}';
        }
        oss << "\n  ]\n}\n";
        return oss.str();
    }

    EmitMarshalNodeAsJson(info.root, oss, pretty, 0);
    oss << '\n';
    return oss.str();
}

bool RpgCrypto::JsonToMarshal(const std::string& /*virtualPath*/, const std::string& jsonText, int zlibLevel, std::vector<uint8_t>& outMarshalBytes) {
    JsonParser parser{jsonText, 0};
    MarshalValue root;
    if (!parser.parseValue(root)) return false;

    if (root.type == MarshalValueType::HashVal && root.mapEntries.size() == 1 &&
        root.mapEntries[0].first.strVal == "$scripts" &&
        root.mapEntries[0].second.type == MarshalValueType::ArrayVal) {
        MarshalValue scriptsArr;
        scriptsArr.type = MarshalValueType::ArrayVal;
        for (const auto& item : root.mapEntries[0].second.elements) {
            if (item.type != MarshalValueType::HashVal) return false;
            int64_t id = 0;
            std::string title, code;
            for (const auto& kv : item.mapEntries) {
                if (kv.first.strVal == "id") id = kv.second.intVal;
                else if (kv.first.strVal == "title") title = kv.second.strVal;
                else if (kv.first.strVal == "code") code = kv.second.strVal;
            }
            MarshalValue row;
            row.type = MarshalValueType::ArrayVal;

            MarshalValue idVal; idVal.type = MarshalValueType::Fixnum; idVal.intVal = id;
            MarshalValue titleVal; titleVal.type = MarshalValueType::StringVal;
            titleVal.strVal = title; titleVal.rawBytes.assign(title.begin(), title.end());

            std::vector<uint8_t> compressed;
            ZlibDeflate(reinterpret_cast<const uint8_t*>(code.data()), code.size(), zlibLevel, compressed);
            MarshalValue codeVal; codeVal.type = MarshalValueType::StringVal;
            codeVal.rawBytes = std::move(compressed);
            codeVal.strVal.assign(reinterpret_cast<const char*>(codeVal.rawBytes.data()), codeVal.rawBytes.size());

            row.elements.push_back(std::move(idVal));
            row.elements.push_back(std::move(titleVal));
            row.elements.push_back(std::move(codeVal));
            scriptsArr.elements.push_back(std::move(row));
        }
        outMarshalBytes = SerializeMarshal(scriptsArr);
        return true;
    }

    outMarshalBytes = SerializeMarshal(root);
    return true;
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
