#include "RgssContainer.h"
#include <algorithm>
#include <cstring>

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

std::wstring ToWide(const std::string& s) {
    std::wstring w;
    w.reserve(s.size());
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
    // RGSS1: "RGSSAD\0\x01"
    if (std::memcmp(header8, "RGSSAD\0\x01", 8) == 0) {
        outVersion = RgssVersion::Rgss1;
        return true;
    }
    // RGSS2: "RGSSAD\0\x02"
    if (std::memcmp(header8, "RGSSAD\0\x02", 8) == 0) {
        outVersion = RgssVersion::Rgss2;
        return true;
    }
    // RGSS3: "RGSS3A\0\x00"
    if (std::memcmp(header8, "RGSS3A\0\x00", 8) == 0) {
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

    // If user adds a "*.*_" encrypted asset file, canonicalize trailing '_' if desired while keeping raw preserved
    if (!p.empty() && p.back() == '_') {
        p.pop_back();
    }
    return p;
}

uint8_t RgssContainer::Rgss3ByteKey(uint32_t entryKey, size_t byteIndex) {
    uint32_t key = entryKey;
    size_t blocks = byteIndex / 4u;
    for (size_t b = 1; b <= blocks; ++b) {
        key = key * 7u + 3u;
    }
    return static_cast<uint8_t>((key >> ((byteIndex & 3u) * 8u)) & 0xFFu);
}

std::vector<uint8_t> RgssContainer::ComputeDecryptedForEntry(const std::string& canonicalPath,
                                                             const std::vector<uint8_t>& rawBytes) {
    // If the entry is a Ruby Marshal data file (Scripts, System, States, Maps, etc.),
    // produce a readable/unpacked representation so Scripts/System/States are never skipped.
    if (RpgCrypto::IsRubyMarshal(rawBytes)) {
        std::string summary = RpgCrypto::RenderHumanSummary(canonicalPath, rawBytes);
        return std::vector<uint8_t>(summary.begin(), summary.end());
    }
    return rawBytes;
}

std::vector<uint8_t> RgssContainer::ComputeRawForEntry(const std::string& canonicalPath,
                                                       const std::vector<uint8_t>& decryptedBytes,
                                                       RgssVersion /*ver*/) {
    std::string lower = ToLowerAscii(canonicalPath);
    if (lower.find("scripts") != std::string::npos) {
        std::string text(reinterpret_cast<const char*>(decryptedBytes.data()), decryptedBytes.size());
        if (text.find("=== SCRIPT #") != std::string::npos) {
            return RpgCrypto::RebuildScriptsMarshalFromText(text, 6);
        }
    }
    if (RpgCrypto::IsRubyMarshal(decryptedBytes)) {
        return decryptedBytes;
    }
    return decryptedBytes;
}

bool RgssContainer::ParseFromBytes(const uint8_t* data, size_t size, RgssVersion forcedVersion, uint64_t archiveFileTime) {
    _pairs.clear();
    if (!data || size < 8) return false;

    RgssVersion detected = forcedVersion;
    if (!DetectVersionFromHeader(data, detected)) {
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
            std::vector<uint8_t> dec = ComputeDecryptedForEntry(canon, entryBytes);

            DualArchivePair pair;
            pair.canonicalPath = std::move(canon);
            pair.rawBytes = std::move(entryBytes);
            pair.decryptedBytes = std::move(dec);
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

        while (pos + 16 <= size) {
            uint32_t offset = ReadU32LE(data + pos) ^ baseKey;
            uint32_t entrySize = ReadU32LE(data + pos + 4) ^ baseKey;
            uint32_t entryKey = ReadU32LE(data + pos + 8) ^ baseKey;
            uint32_t nameLen = ReadU32LE(data + pos + 12) ^ baseKey;
            pos += 16;

            if (nameLen == 0) {
                // End-of-table sentinel entry in RGSS3
                break;
            }
            if (nameLen > 4096 || pos + nameLen > size) break;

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
                std::vector<uint8_t> dec = ComputeDecryptedForEntry(canon, entryBytes);

                DualArchivePair pair;
                pair.canonicalPath = std::move(canon);
                pair.rawBytes = std::move(entryBytes);
                pair.decryptedBytes = std::move(dec);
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
        const char* magic = (version == RgssVersion::Rgss1) ? "RGSSAD\0\x01" : "RGSSAD\0\x02";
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

    // RGSS3 container format
    out.insert(out.end(), "RGSS3A\0\x00", "RGSS3A\0\x00" + 8);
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

    size_t tableBytes = 16; // Sentinel entry at end of TOC
    for (size_t idx = 0; idx < _pairs.size(); ++idx) {
        const auto& p = _pairs[idx];
        uint32_t eKey = RpgCrypto::DeriveRgss3EntryKey(baseKey, static_cast<uint32_t>(p.rawBytes.size())) ^ static_cast<uint32_t>(idx + 1);
        std::vector<uint8_t> enc = p.rawBytes;
        RpgCrypto::XorRgss3(enc, eKey);
        tableBytes += 16 + p.canonicalPath.size();
        items.push_back({p.canonicalPath, eKey, std::move(enc)});
    }

    uint32_t curDataOffset = static_cast<uint32_t>(12 + tableBytes);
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

    // Sentinel terminator
    WriteU32LE(out, 0);
    WriteU32LE(out, 0);
    WriteU32LE(out, 0);
    WriteU32LE(out, 0);

    for (const auto& it : items) {
        out.insert(out.end(), it.encData.begin(), it.encData.end());
    }
    return out;
}

void RgssContainer::UpsertFromRaw(const std::string& path, const std::vector<uint8_t>& rawBytes, uint64_t fileTime) {
    bool dFlag = false, rFlag = false;
    std::string canon = NormalizeCanonicalPath(path, dFlag, rFlag);
    std::vector<uint8_t> dec = ComputeDecryptedForEntry(canon, rawBytes);

    for (auto& existing : _pairs) {
        if (existing.canonicalPath == canon) {
            existing.rawBytes = rawBytes;
            existing.decryptedBytes = std::move(dec);
            if (fileTime != 0) existing.fileTime = fileTime;
            return;
        }
    }
    DualArchivePair pair;
    pair.canonicalPath = std::move(canon);
    pair.rawBytes = rawBytes;
    pair.decryptedBytes = std::move(dec);
    pair.fileTime = fileTime;
    _pairs.push_back(std::move(pair));
}

void RgssContainer::UpsertFromDecrypted(const std::string& path, const std::vector<uint8_t>& decryptedBytes, uint64_t fileTime) {
    bool dFlag = false, rFlag = false;
    std::string canon = NormalizeCanonicalPath(path, dFlag, rFlag);
    std::vector<uint8_t> raw = ComputeRawForEntry(canon, decryptedBytes, _version);

    for (auto& existing : _pairs) {
        if (existing.canonicalPath == canon) {
            existing.decryptedBytes = decryptedBytes;
            existing.rawBytes = std::move(raw);
            if (fileTime != 0) existing.fileTime = fileTime;
            return;
        }
    }
    DualArchivePair pair;
    pair.canonicalPath = std::move(canon);
    pair.rawBytes = std::move(raw);
    pair.decryptedBytes = decryptedBytes;
    pair.fileTime = fileTime;
    _pairs.push_back(std::move(pair));
}

std::vector<VirtualListingItem> RgssContainer::BuildVirtualListing() const {
    std::vector<VirtualListingItem> list;
    list.reserve(_pairs.size() * 2);

    for (const auto& p : _pairs) {
        std::wstring wCanon = ToWide(p.canonicalPath);

        // 1. Real / raw compressed/encrypted entry
        VirtualListingItem rawItem;
        rawItem.displayPath = L"raw/" + wCanon;
        rawItem.canonicalPath = p.canonicalPath;
        rawItem.isDecryptedView = false;
        rawItem.size = p.rawBytes.size();
        rawItem.packSize = p.rawBytes.size();
        rawItem.fileTime = p.fileTime;
        rawItem.payloadPtr = &p.rawBytes;
        list.push_back(rawItem);

        // 2. Decrypted / unpacked entry with IDENTICAL timestamp
        VirtualListingItem decItem;
        decItem.displayPath = L"decrypted/" + wCanon;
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
