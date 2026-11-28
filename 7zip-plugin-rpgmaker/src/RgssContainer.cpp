#include "RgssContainer.h"
#include "MarshalJson.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif

namespace RpgMakerPlugin {

namespace {

uint32_t ReadU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void WriteU32LE(std::vector<uint8_t>& out, uint32_t val) {
    out.push_back(static_cast<uint8_t>(val & 0xFFu));
    out.push_back(static_cast<uint8_t>((val >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((val >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((val >> 24) & 0xFFu));
}

bool DecodeUtf8Strict(const std::string& s, std::wstring& out) {
    out.clear();
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp; int extra;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else return false;
        for (int k = 1; k <= extra; ++k) {
            if (i + k >= s.size()) return false;
            unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3F);
        }
        i += extra + 1;
        if (sizeof(wchar_t) == 2 && cp > 0xFFFF) {
            cp -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
        } else {
            out.push_back(static_cast<wchar_t>(cp));
        }
    }
    return true;
}

// Archive names are UTF-8 in RGSS3 and usually ASCII/Shift-JIS in RGSS1/2.
std::wstring ToWide(const std::string& s) {
    std::wstring w;
    if (DecodeUtf8Strict(s, w)) return w;
#ifdef _WIN32
    int n = MultiByteToWideChar(932, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n > 0) {
        w.assign(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(932, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
        return w;
    }
#endif
    w.clear();
    for (unsigned char c : s) w.push_back(static_cast<wchar_t>(c));
    return w;
}

std::string ToLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

bool RgssContainer::DetectVersionFromHeader(const uint8_t* header8, RgssVersion& outVersion) {
    if (!header8) return false;
    if (std::memcmp(header8, "RGSSAD\0\x01", 8) == 0) {
        outVersion = RgssVersion::Rgss1;
        return true;
    }
    if (std::memcmp(header8, "RGSSAD\0\x02", 8) == 0) { // not seen in the wild; accepted leniently
        outVersion = RgssVersion::Rgss2;
        return true;
    }
    if (std::memcmp(header8, "RGSSAD\0\x03", 8) == 0) {
        outVersion = RgssVersion::Rgss3;
        return true;
    }
    return false;
}

std::string RgssContainer::NormalizeCanonicalPath(const std::string& inputPath,
                                                bool& outWasDecryptedView,
                                                bool& outWasRawView) {
    outWasDecryptedView = false;
    outWasRawView = false;
    std::string p = inputPath;
    for (char& c : p) {
        if (c == '\\') c = '/';
    }
    while (!p.empty() && p.front() == '/') p.erase(p.begin());

    const std::string decPrefix = "decrypted/";
    const std::string rawPrefix = "raw/";
    if (p.rfind(decPrefix, 0) == 0) {
        outWasDecryptedView = true;
        p.erase(0, decPrefix.size());
    } else if (p.rfind(rawPrefix, 0) == 0) {
        outWasRawView = true;
        p.erase(0, rawPrefix.size());
    }

    if (!p.empty() && p.back() == '_') {
        p.pop_back();
    }
    // "Data/Actors.rvdata2.json" (the decrypted view) maps back to "Data/Actors.rvdata2"
    if (p.size() > 5 && ToLowerAscii(p.substr(p.size() - 5)) == ".json" && IsMarshalDataPath(p.substr(0, p.size() - 5))) {
        p.erase(p.size() - 5);
    }
    return p;
}

bool RgssContainer::IsMarshalDataPath(const std::string& canonicalPath) {
    std::string l = ToLowerAscii(canonicalPath);
    auto ends = [&](const char* ext) {
        size_t n = std::strlen(ext);
        return l.size() >= n && l.compare(l.size() - n, n, ext) == 0;
    };
    return ends(".rxdata") || ends(".rvdata") || ends(".rvdata2");
}

// RGSS3 file names are XORed with the *constant* base key, cycling through its
// 4 little-endian bytes (the key does NOT advance with 7x+3 here).
uint8_t RgssContainer::Rgss3ByteKey(uint32_t baseKey, size_t byteIndex) {
    return static_cast<uint8_t>((baseKey >> ((byteIndex & 3u) * 8u)) & 0xFFu);
}

std::vector<uint8_t> RgssContainer::ComputeDecryptedForEntry(const std::string& canonicalPath,
                                                             const std::vector<uint8_t>& rawBytes,
                                                             bool& outIsJson) {
    outIsJson = false;
    if (!RpgCrypto::IsRubyMarshal(rawBytes)) return rawBytes;

    // Scripts.* keeps its dedicated "=== SCRIPT #n: title ===" text view (zlib-inflated sources).
    if (ToLowerAscii(canonicalPath).find("scripts") != std::string::npos) {
        std::string summary = RpgCrypto::RenderHumanSummary(canonicalPath, rawBytes);
        return std::vector<uint8_t>(summary.begin(), summary.end());
    }
    // Everything else (.rxdata/.rvdata/.rvdata2): lossless JSON.
    if (IsMarshalDataPath(canonicalPath)) {
        std::string json;
        if (MarshalJson::MarshalToJson(rawBytes, json)) {
            outIsJson = true;
            return std::vector<uint8_t>(json.begin(), json.end());
        }
    }
    return rawBytes; // unsupported content: show the real bytes rather than a lossy summary
}

void RgssContainer::FillDecrypted(DualArchivePair& pair) {
    bool isJson = false;
    pair.decryptedBytes = ComputeDecryptedForEntry(pair.canonicalPath, pair.rawBytes, isJson);
    pair.decryptedName = isJson ? pair.canonicalPath + ".json" : pair.canonicalPath;
}

bool RgssContainer::ComputeRawForEntry(const std::string& canonicalPath,
                                       const std::vector<uint8_t>& decryptedBytes,
                                       RgssVersion /*ver*/,
                                       std::vector<uint8_t>& outRaw,
                                       std::string* errorOut) {
    std::string lower = ToLowerAscii(canonicalPath);
    if (lower.find("scripts") != std::string::npos) {
        std::string text(reinterpret_cast<const char*>(decryptedBytes.data()), decryptedBytes.size());
        if (text.find("=== SCRIPT #") != std::string::npos) {
            outRaw = RpgCrypto::RebuildScriptsMarshalFromText(text, 6);
            return true;
        }
    }
    if (IsMarshalDataPath(canonicalPath) && !RpgCrypto::IsRubyMarshal(decryptedBytes)) {
        // Not already Marshal bytes: expect the JSON view
        std::string json(reinterpret_cast<const char*>(decryptedBytes.data()), decryptedBytes.size());
        std::string err;
        if (!MarshalJson::JsonToMarshal(json, outRaw, &err)) {
            if (errorOut) *errorOut = canonicalPath + ": " + err;
            return false;
        }
        return true;
    }
    outRaw = decryptedBytes;
    return true;
}

bool RgssContainer::ParseFromBytes(const uint8_t* data, size_t size, RgssVersion forcedVersion, uint64_t archiveFileTime) {
    _pairs.clear();
    if (!data || size < 8) return false;

    RgssVersion detected = forcedVersion;
    if (!DetectVersionFromHeader(data, detected)) {
        return false; // not an RGSS archive: never parse garbage
    }
    // RGSS1 (XP) and RGSS2 (VX) share the same header and layout; keep the
    // handler's choice (by extension) for those two.
    if (detected != RgssVersion::Rgss3 && (forcedVersion == RgssVersion::Rgss1 || forcedVersion == RgssVersion::Rgss2)) {
        detected = forcedVersion;
    }
    _version = detected;

    size_t pos = 8;
    if (_version == RgssVersion::Rgss1 || _version == RgssVersion::Rgss2) {
        uint32_t key = RpgCrypto::kRgss12MagicKey;
        while (pos < size) {
            if (pos + 4 > size) break;
            uint32_t nameLen = ReadU32LE(data + pos) ^ RpgCrypto::NextRgss12Key(key);
            pos += 4;
            if (nameLen == 0 || nameLen > 4096 || pos + nameLen > size) break;

            std::string name(nameLen, '\0');
            for (uint32_t i = 0; i < nameLen; ++i) {
                uint8_t kByte = static_cast<uint8_t>(RpgCrypto::NextRgss12Key(key) & 0xFFu);
                name[i] = static_cast<char>(data[pos + i] ^ kByte);
            }
            pos += nameLen;

            if (pos + 4 > size) break;
            uint32_t entrySize = ReadU32LE(data + pos) ^ RpgCrypto::NextRgss12Key(key);
            pos += 4;
            if (pos + entrySize > size) break;

            std::vector<uint8_t> entryBytes(data + pos, data + pos + entrySize);
            pos += entrySize;

            uint32_t entryKey = key;
            RpgCrypto::XorRgss12(entryBytes, entryKey);

            bool dFlag = false, rFlag = false;
            std::string canon = NormalizeCanonicalPath(name, dFlag, rFlag);

            DualArchivePair pair;
            pair.canonicalPath = std::move(canon);
            pair.rawBytes = std::move(entryBytes);
            FillDecrypted(pair);
            pair.fileTime = archiveFileTime;
            _pairs.push_back(std::move(pair));
        }
        return true;
    }

    if (_version == RgssVersion::Rgss3) {
        if (pos + 4 > size) return false;
        uint32_t rawKey = ReadU32LE(data + pos);
        pos += 4;
        uint32_t baseKey = RpgCrypto::DeriveRgss3BaseKey(rawKey);

        while (pos + 4 <= size) {
            uint32_t offset = ReadU32LE(data + pos) ^ baseKey;
            if (offset == 0) {
                break; // terminator: only the offset field is present
            }
            if (pos + 16 > size) break;
            uint32_t entrySize = ReadU32LE(data + pos + 4) ^ baseKey;
            uint32_t entryKey = ReadU32LE(data + pos + 8) ^ baseKey;
            uint32_t nameLen = ReadU32LE(data + pos + 12) ^ baseKey;
            pos += 16;

            if (nameLen == 0 || nameLen > 4096 || pos + nameLen > size) break;

            std::string name(nameLen, '\0');
            for (uint32_t i = 0; i < nameLen; ++i) {
                name[i] = static_cast<char>(static_cast<uint8_t>(data[pos + i]) ^ Rgss3ByteKey(baseKey, i));
            }
            pos += nameLen;

            if (static_cast<size_t>(offset) + entrySize <= size) {
                std::vector<uint8_t> entryBytes(data + offset, data + offset + entrySize);
                RpgCrypto::XorRgss3(entryBytes, entryKey);

                bool dFlag = false, rFlag = false;
                std::string canon = NormalizeCanonicalPath(name, dFlag, rFlag);

                DualArchivePair pair;
                pair.canonicalPath = std::move(canon);
                pair.rawBytes = std::move(entryBytes);
                FillDecrypted(pair);
                pair.fileTime = archiveFileTime;
                _pairs.push_back(std::move(pair));
            }
        }
        return true;
    }

    return false;
}

std::vector<uint8_t> RgssContainer::SerializeToBytes(RgssVersion version, uint32_t customSeed) const {
    std::vector<uint8_t> out;
    if (version == RgssVersion::Rgss1 || version == RgssVersion::Rgss2) {
        // RGSS1 and RGSS2 use the identical header; the game engines only accept version byte 1.
        static const char magic[8] = {'R','G','S','S','A','D','\0','\x01'};
        out.insert(out.end(), magic, magic + 8);
        uint32_t key = RpgCrypto::kRgss12MagicKey;

        for (const auto& p : _pairs) {
            uint32_t nameLen = static_cast<uint32_t>(p.canonicalPath.size());
            WriteU32LE(out, nameLen ^ RpgCrypto::NextRgss12Key(key));
            for (uint32_t i = 0; i < nameLen; ++i) {
                uint8_t kByte = static_cast<uint8_t>(RpgCrypto::NextRgss12Key(key) & 0xFFu);
                out.push_back(static_cast<uint8_t>(p.canonicalPath[i]) ^ kByte);
            }
            uint32_t sz = static_cast<uint32_t>(p.rawBytes.size());
            WriteU32LE(out, sz ^ RpgCrypto::NextRgss12Key(key));

            std::vector<uint8_t> enc = p.rawBytes;
            uint32_t eKey = key;
            RpgCrypto::XorRgss12(enc, eKey);
            out.insert(out.end(), enc.begin(), enc.end());
        }
        return out;
    }

    static const char magic3[8] = {'R','G','S','S','A','D','\0','\x03'};
    out.insert(out.end(), magic3, magic3 + 8);
    uint32_t rawKey = (customSeed != 0) ? customSeed : 0x12345678u;
    WriteU32LE(out, rawKey);
    uint32_t baseKey = RpgCrypto::DeriveRgss3BaseKey(rawKey);

    struct Pending {
        std::string name;
        uint32_t entryKey;
        std::vector<uint8_t> encData;
    };
    std::vector<Pending> items;
    items.reserve(_pairs.size());

    // 12 (magic + key) + per-entry (16 + name) + 4 (terminator offset field)
    size_t tableBytes = 12 + 4;
    for (size_t idx = 0; idx < _pairs.size(); ++idx) {
        const auto& p = _pairs[idx];
        uint32_t eKey = RpgCrypto::DeriveRgss3EntryKey(baseKey, static_cast<uint32_t>(p.rawBytes.size())) ^ static_cast<uint32_t>(idx + 1);
        std::vector<uint8_t> enc = p.rawBytes;
        RpgCrypto::XorRgss3(enc, eKey);
        tableBytes += 16 + p.canonicalPath.size();
        items.push_back({p.canonicalPath, eKey, std::move(enc)});
    }

    uint32_t curDataOffset = static_cast<uint32_t>(tableBytes);
    for (const auto& it : items) {
        uint32_t sz = static_cast<uint32_t>(it.encData.size());
        WriteU32LE(out, curDataOffset ^ baseKey);
        WriteU32LE(out, sz ^ baseKey);
        WriteU32LE(out, it.entryKey ^ baseKey);
        WriteU32LE(out, static_cast<uint32_t>(it.name.size()) ^ baseKey);
        for (size_t i = 0; i < it.name.size(); ++i) {
            out.push_back(static_cast<uint8_t>(it.name[i]) ^ Rgss3ByteKey(baseKey, i));
        }
        curDataOffset += sz;
    }

    // Terminator: offset == 0 (stored XORed with baseKey)
    WriteU32LE(out, 0u ^ baseKey);

    for (const auto& it : items) {
        out.insert(out.end(), it.encData.begin(), it.encData.end());
    }
    return out;
}

void RgssContainer::UpsertFromRaw(const std::string& path, const std::vector<uint8_t>& rawBytes, uint64_t fileTime) {
    bool dFlag = false, rFlag = false;
    std::string canon = NormalizeCanonicalPath(path, dFlag, rFlag);

    for (auto& existing : _pairs) {
        if (existing.canonicalPath == canon) {
            existing.rawBytes = rawBytes;
            FillDecrypted(existing);
            if (fileTime != 0) existing.fileTime = fileTime;
            return;
        }
    }
    DualArchivePair pair;
    pair.canonicalPath = std::move(canon);
    pair.rawBytes = rawBytes;
    FillDecrypted(pair);
    pair.fileTime = fileTime;
    _pairs.push_back(std::move(pair));
}

bool RgssContainer::UpsertFromDecrypted(const std::string& path, const std::vector<uint8_t>& decryptedBytes, uint64_t fileTime, std::string* errorOut) {
    bool dFlag = false, rFlag = false;
    std::string canon = NormalizeCanonicalPath(path, dFlag, rFlag);
    std::vector<uint8_t> raw;
    if (!ComputeRawForEntry(canon, decryptedBytes, _version, raw, errorOut)) return false;

    for (auto& existing : _pairs) {
        if (existing.canonicalPath == canon) {
            existing.rawBytes = std::move(raw);
            FillDecrypted(existing); // normalise the shown view from the stored bytes
            if (fileTime != 0) existing.fileTime = fileTime;
            return true;
        }
    }
    DualArchivePair pair;
    pair.canonicalPath = std::move(canon);
    pair.rawBytes = std::move(raw);
    FillDecrypted(pair);
    pair.fileTime = fileTime;
    _pairs.push_back(std::move(pair));
    return true;
}

std::vector<VirtualListingItem> RgssContainer::BuildVirtualListing() const {
    std::vector<VirtualListingItem> list;
    list.reserve(_pairs.size() * 2);

    for (const auto& p : _pairs) {
        std::wstring wCanon = ToWide(p.canonicalPath);
        std::wstring wDec = ToWide(p.decryptedName.empty() ? p.canonicalPath : p.decryptedName);

        VirtualListingItem rawItem;
        rawItem.displayPath = L"raw/" + wCanon;
        rawItem.canonicalPath = p.canonicalPath;
        rawItem.isDecryptedView = false;
        rawItem.size = p.rawBytes.size();
        rawItem.packSize = p.rawBytes.size();
        rawItem.fileTime = p.fileTime;
        rawItem.payloadPtr = &p.rawBytes;
        list.push_back(rawItem);

        VirtualListingItem decItem;
        decItem.displayPath = L"decrypted/" + wDec;
        decItem.canonicalPath = p.canonicalPath;
        decItem.isDecryptedView = true;
        decItem.size = p.decryptedBytes.size();
        decItem.packSize = p.rawBytes.size();
        decItem.fileTime = p.fileTime;
        decItem.payloadPtr = &p.decryptedBytes;
        list.push_back(decItem);
    }

    return list;
}

} // namespace RpgMakerPlugin
