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

bool EndsWithIgnoreCase(const std::string& s, const char* suffix) {
    size_t n = std::strlen(suffix);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
        char a = static_cast<char>(std::tolower(static_cast<unsigned char>(s[s.size() - n + i])));
        char b = static_cast<char>(std::tolower(static_cast<unsigned char>(suffix[i])));
        if (a != b) return false;
    }
    return true;
}

bool IsDataExtension(const std::string& path) {
    return EndsWithIgnoreCase(path, ".rvdata2") ||
           EndsWithIgnoreCase(path, ".rvdata") ||
           EndsWithIgnoreCase(path, ".rxdata");
}

bool IsJsonExtension(const std::string& path) {
    return EndsWithIgnoreCase(path, ".json");
}

std::string SwapExtension(const std::string& path, const std::string& newExt) {
    size_t slash = path.find_last_of('/');
    size_t dot = path.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
        return path.substr(0, dot) + newExt;
    }
    return path + newExt;
}

const char* DefaultDataExtForVersion(RgssVersion ver) {
    switch (ver) {
        case RgssVersion::Rgss1: return ".rxdata";
        case RgssVersion::Rgss2: return ".rvdata";
        case RgssVersion::Rgss3: return ".rvdata2";
    }
    return ".rvdata2";
}

} // namespace

bool RgssContainer::DetectVersionFromHeader(const uint8_t* header8, RgssVersion& outVersion) {
    if (!header8) return false;
    if (std::memcmp(header8, "RGSSAD\0\x01", 8) == 0) {
        outVersion = RgssVersion::Rgss1;
        return true;
    }
    if (std::memcmp(header8, "RGSSAD\0\x02", 8) == 0) {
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

    // Strip legacy virtual prefixes if a caller passes them
    const std::string decPrefix = "decrypted/";
    const std::string rawPrefix = "raw/";
    if (p.rfind(decPrefix, 0) == 0) {
        outWasDecryptedView = true;
        p.erase(0, decPrefix.size());
    } else if (p.rfind(rawPrefix, 0) == 0) {
        outWasRawView = true;
        p.erase(0, rawPrefix.size());
    }
    return p;
}

uint8_t RgssContainer::Rgss3ByteKey(uint32_t baseKey, size_t byteIndex) {
    return static_cast<uint8_t>((baseKey >> ((byteIndex & 3u) * 8u)) & 0xFFu);
}

void RgssContainer::TryExtractKeyFromSystemJson(const std::vector<uint8_t>& jsonBytes) {
    if (_hasMvMzKey || jsonBytes.empty()) return;
    std::string text(reinterpret_cast<const char*>(jsonBytes.data()), jsonBytes.size());
    size_t kPos = text.find("\"encryptionKey\"");
    if (kPos == std::string::npos) return;
    size_t colon = text.find(':', kPos + 15);
    if (colon == std::string::npos) return;
    size_t q1 = text.find('"', colon + 1);
    if (q1 == std::string::npos) return;
    size_t q2 = text.find('"', q1 + 1);
    if (q2 == std::string::npos || q2 - q1 - 1 != 32) return;
    uint8_t parsed[16]{};
    if (RpgCrypto::ParseHexKey16(text.substr(q1 + 1, 32), parsed)) {
        setMvMzKey(parsed);
    }
}

std::vector<uint8_t> RgssContainer::ComputeCleanUnderscoreAsset(const std::vector<uint8_t>& rawBytes) const {
    if (RpgCrypto::HasMvMzHeader(rawBytes)) {
        std::vector<uint8_t> plain;
        const uint8_t* keyPtr = _hasMvMzKey ? _mvMzKey.data() : nullptr;
        if (RpgCrypto::DecryptMvMzAsset(rawBytes, keyPtr, plain)) {
            return plain;
        }
    }
    return rawBytes;
}

std::vector<uint8_t> RgssContainer::ComputeRawUnderscoreAsset(const std::vector<uint8_t>& cleanBytes,
                                                              const std::vector<uint8_t>& existingRaw) const {
    if (RpgCrypto::HasMvMzHeader(existingRaw)) {
        const uint8_t* keyPtr = _hasMvMzKey ? _mvMzKey.data() : nullptr;
        return RpgCrypto::EncryptMvMzAsset(cleanBytes, keyPtr, existingRaw.data());
    }
    return cleanBytes;
}

bool RgssContainer::ComputeDecryptedForEntry(const std::string& /*canonicalPath*/,
                                             const std::vector<uint8_t>& rawBytes,
                                             std::vector<uint8_t>& outJson) const {
    if (!RpgCrypto::IsRubyMarshal(rawBytes)) return false;
    std::string json;
    if (!MarshalJson::MarshalToJson(rawBytes, json)) return false;
    outJson.assign(json.begin(), json.end());
    return true;
}

bool RgssContainer::ComputeRawForEntry(const std::string& canonicalPath,
                                       const std::vector<uint8_t>& decryptedBytes,
                                       std::vector<uint8_t>& outRaw,
                                       std::string* errorOut) const {
    if (RpgCrypto::IsRubyMarshal(decryptedBytes)) { // caller supplied Marshal bytes directly
        outRaw = decryptedBytes;
        return true;
    }
    std::string jsonText(reinterpret_cast<const char*>(decryptedBytes.data()), decryptedBytes.size());
    std::string err;
    if (!MarshalJson::JsonToMarshal(jsonText, outRaw, &err, 6)) {
        if (errorOut) *errorOut = canonicalPath + ": " + err;
        return false;
    }
    return true;
}

bool RgssContainer::HasUnderscoreTwinForCleanPath(const std::string& path) const {
    bool d = false, r = false;
    std::string canon = NormalizeCanonicalPath(path, d, r);
    for (const auto& p : _pairs) {
        if (p.kind == PairKind::UnderscoreAsset && p.altPath == canon) {
            return true;
        }
    }
    return false;
}

bool RgssContainer::ParseFromBytes(const uint8_t* data, size_t size, RgssVersion forcedVersion, uint64_t archiveFileTime) {
    _pairs.clear();
    if (!data || size < 8) return false;

    RgssVersion detected = forcedVersion;
    if (!DetectVersionFromHeader(data, detected)) {
        return false;
    }
    if (detected != RgssVersion::Rgss3 && (forcedVersion == RgssVersion::Rgss1 || forcedVersion == RgssVersion::Rgss2)) {
        detected = forcedVersion;
    }
    _version = detected;

    auto appendDecodedEntry = [&](const std::string& rawName, std::vector<uint8_t>&& entryBytes) {
        bool dFlag = false, rFlag = false;
        std::string canon = NormalizeCanonicalPath(rawName, dFlag, rFlag);
        UpsertFromRaw(canon, entryBytes, archiveFileTime);
    };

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
            appendDecodedEntry(name, std::move(entryBytes));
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
                break;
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
                appendDecodedEntry(name, std::move(entryBytes));
            }
        }
        return true;
    }

    return false;
}

std::vector<uint8_t> RgssContainer::SerializeToBytes(RgssVersion version, uint32_t customSeed) const {
    std::vector<uint8_t> out;
    if (version == RgssVersion::Rgss1 || version == RgssVersion::Rgss2) {
        static const char magic[8] = {'R','G','S','S','A','D','\0','\x01'};
        out.insert(out.end(), magic, magic + 8);
        uint32_t key = RpgCrypto::kRgss12MagicKey;

        for (const auto& p : _pairs) {
            uint32_t nameLen = static_cast<uint32_t>(p.rawPath.size());
            WriteU32LE(out, nameLen ^ RpgCrypto::NextRgss12Key(key));
            for (uint32_t i = 0; i < nameLen; ++i) {
                uint8_t kByte = static_cast<uint8_t>(RpgCrypto::NextRgss12Key(key) & 0xFFu);
                out.push_back(static_cast<uint8_t>(p.rawPath[i]) ^ kByte);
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

    size_t tableBytes = 12 + 4;
    for (size_t idx = 0; idx < _pairs.size(); ++idx) {
        const auto& p = _pairs[idx];
        uint32_t eKey = RpgCrypto::DeriveRgss3EntryKey(baseKey, static_cast<uint32_t>(p.rawBytes.size())) ^ static_cast<uint32_t>(idx + 1);
        std::vector<uint8_t> enc = p.rawBytes;
        RpgCrypto::XorRgss3(enc, eKey);
        tableBytes += 16 + p.rawPath.size();
        items.push_back({p.rawPath, eKey, std::move(enc)});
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

    WriteU32LE(out, 0u ^ baseKey);

    for (const auto& it : items) {
        out.insert(out.end(), it.encData.begin(), it.encData.end());
    }
    return out;
}

void RgssContainer::UpsertFromRaw(const std::string& path, const std::vector<uint8_t>& rawBytes, uint64_t fileTime) {
    bool dFlag = false, rFlag = false;
    std::string canon = NormalizeCanonicalPath(path, dFlag, rFlag);

    if (EndsWithIgnoreCase(canon, "system.json")) {
        TryExtractKeyFromSystemJson(rawBytes);
    }

    PairKind kind = PairKind::PlainAsset;
    std::string altPath;
    std::vector<uint8_t> altBytes;

    if (IsDataExtension(canon) && ComputeDecryptedForEntry(canon, rawBytes, altBytes)) {
        kind = PairKind::MarshalData;
        altPath = SwapExtension(canon, ".json");
        if (EndsWithIgnoreCase(altPath, "system.json")) {
            TryExtractKeyFromSystemJson(altBytes);
        }
    } else if (!canon.empty() && canon.back() == '_') {
        kind = PairKind::UnderscoreAsset;
        altPath = canon.substr(0, canon.size() - 1);
        altBytes = ComputeCleanUnderscoreAsset(rawBytes);
    }

    for (auto& existing : _pairs) {
        if (existing.rawPath == canon || (!altPath.empty() && existing.altPath == altPath)) {
            existing.kind = kind;
            existing.rawPath = canon;
            existing.altPath = std::move(altPath);
            existing.rawBytes = rawBytes;
            existing.altBytes = std::move(altBytes);
            if (fileTime != 0) existing.fileTime = fileTime;
            return;
        }
    }

    DualArchivePair pair;
    pair.kind = kind;
    pair.rawPath = std::move(canon);
    pair.altPath = std::move(altPath);
    pair.rawBytes = rawBytes;
    pair.altBytes = std::move(altBytes);
    pair.fileTime = fileTime;
    _pairs.push_back(std::move(pair));
}

bool RgssContainer::UpsertFromDecrypted(const std::string& path, const std::vector<uint8_t>& decryptedBytes, uint64_t fileTime, std::string* errorOut) {
    bool dFlag = false, rFlag = false;
    std::string canon = NormalizeCanonicalPath(path, dFlag, rFlag);

    if (EndsWithIgnoreCase(canon, "system.json")) {
        TryExtractKeyFromSystemJson(decryptedBytes);
    }

    // 1. Clean sibling of an existing UnderscoreAsset (e.g. img/battlebacks1/Castle1.png)
    for (auto& existing : _pairs) {
        if (existing.kind == PairKind::UnderscoreAsset && existing.altPath == canon) {
            existing.altBytes = decryptedBytes;
            existing.rawBytes = ComputeRawUnderscoreAsset(decryptedBytes, existing.rawBytes);
            if (fileTime != 0) existing.fileTime = fileTime;
            return true;
        }
    }

    // 2. JSON sibling of a Ruby Marshal data file (.rvdata2 / .rvdata / .rxdata)
    if (IsJsonExtension(canon)) {
        for (auto& existing : _pairs) {
            if (existing.kind == PairKind::MarshalData && existing.altPath == canon) {
                std::vector<uint8_t> rawMarshal;
                if (!ComputeRawForEntry(canon, decryptedBytes, rawMarshal, errorOut)) return false;
                existing.rawBytes = std::move(rawMarshal);
                // Show the normalised JSON derived from what is now stored.
                std::vector<uint8_t> normalised;
                existing.altBytes = ComputeDecryptedForEntry(existing.rawPath, existing.rawBytes, normalised) ? std::move(normalised) : decryptedBytes;
                if (fileTime != 0) existing.fileTime = fileTime;
                return true;
            }
        }

        // New .json: only treat it as Marshal data if it is a document produced by this plugin.
        std::string text(reinterpret_cast<const char*>(decryptedBytes.data()), decryptedBytes.size());
        if (MarshalJson::IsMarshalJsonDocument(text)) {
            std::vector<uint8_t> rawMarshal;
            if (!ComputeRawForEntry(canon, decryptedBytes, rawMarshal, errorOut)) return false;
            std::string rawPath = SwapExtension(canon, DefaultDataExtForVersion(_version));
            UpsertFromRaw(rawPath, rawMarshal, fileTime);
            return true;
        }
    }

    // 3. Anything else is an ordinary file
    UpsertFromRaw(canon, decryptedBytes, fileTime);
    return true;
}

std::string RgssContainer::OwningRawPath(const std::string& path) const {
    bool d = false, r = false;
    std::string canon = NormalizeCanonicalPath(path, d, r);
    for (const auto& p : _pairs) {
        if (p.rawPath == canon || (!p.altPath.empty() && p.altPath == canon)) return p.rawPath;
    }
    return canon;
}

void RgssContainer::RetainOnly(const std::set<std::string>& keep) {
    std::vector<DualArchivePair> kept;
    kept.reserve(_pairs.size());
    for (auto& p : _pairs) {
        if (keep.count(p.rawPath)) kept.push_back(std::move(p));
    }
    _pairs = std::move(kept);
}

std::vector<VirtualListingItem> RgssContainer::BuildVirtualListing() const {
    std::vector<VirtualListingItem> list;
    list.reserve(_pairs.size() * 2);

    for (const auto& p : _pairs) {
        VirtualListingItem rawItem;
        rawItem.displayPath = ToWide(p.rawPath);
        rawItem.canonicalPath = p.rawPath;
        rawItem.isDecryptedView = false;
        rawItem.size = p.rawBytes.size();
        rawItem.packSize = p.rawBytes.size();
        rawItem.fileTime = p.fileTime;
        rawItem.payloadPtr = &p.rawBytes;
        list.push_back(rawItem);

        if ((p.kind == PairKind::MarshalData || p.kind == PairKind::UnderscoreAsset) && !p.altPath.empty()) {
            VirtualListingItem altItem;
            altItem.displayPath = ToWide(p.altPath);
            altItem.canonicalPath = p.rawPath;
            altItem.isDecryptedView = true;
            altItem.size = p.altBytes.size();
            altItem.packSize = p.rawBytes.size();
            altItem.fileTime = p.fileTime;
            altItem.payloadPtr = &p.altBytes;
            list.push_back(altItem);
        }
    }

    return list;
}

} // namespace RpgMakerPlugin
