#pragma once
#include "RpgCrypto.h"
#include <cstdint>
#include <string>
#include <vector>

namespace RpgMakerPlugin {

struct DualArchivePair {
    std::string canonicalPath;         // e.g., "Data/Scripts.rvdata2" or "Graphics/Pictures/Hero.png"
    std::vector<uint8_t> rawBytes;       // Actual compressed/encrypted bytes stored in container
    std::vector<uint8_t> decryptedBytes; // Decrypted / unpacked representation
    uint64_t fileTime = 0;               // Shared Windows FILETIME for both raw and decrypted entries
};

struct VirtualListingItem {
    std::wstring displayPath;            // "raw/<path>" or "decrypted/<path>"
    std::string canonicalPath;
    bool isDecryptedView = false;
    uint64_t size = 0;
    uint64_t packSize = 0;
    uint64_t fileTime = 0;
    const std::vector<uint8_t>* payloadPtr = nullptr;
};

class RgssContainer {
public:
    static bool DetectVersionFromHeader(const uint8_t* header8, RgssVersion& outVersion);

    // Parse RGSS1 (.rgssad), RGSS2 (.rgss2a), or RGSS3 (.rgss3a) from memory buffer
    bool ParseFromBytes(const uint8_t* data, size_t size, RgssVersion forcedVersion, uint64_t archiveFileTime);

    // Serialize into RGSS1, RGSS2, or RGSS3 binary container format
    std::vector<uint8_t> SerializeToBytes(RgssVersion version, uint32_t customSeed = 0) const;

    // Add or update a file using EITHER raw/encrypted bytes OR decrypted/unpacked bytes.
    // Always maintains both sides with the same timestamp so both appear in archive listing.
    void UpsertFromRaw(const std::string& path, const std::vector<uint8_t>& rawBytes, uint64_t fileTime);
    void UpsertFromDecrypted(const std::string& path, const std::vector<uint8_t>& decryptedBytes, uint64_t fileTime);

    // Build virtual listing containing both raw/<path> and decrypted/<path> with identical timestamps
    std::vector<VirtualListingItem> BuildVirtualListing() const;

    RgssVersion version() const { return _version; }
    void setVersion(RgssVersion v) { _version = v; }
    const std::vector<DualArchivePair>& pairs() const { return _pairs; }

private:
    RgssVersion _version = RgssVersion::Rgss3;
    std::vector<DualArchivePair> _pairs;

    static std::string NormalizeCanonicalPath(const std::string& inputPath, bool& outWasDecryptedView, bool& outWasRawView);
    static std::vector<uint8_t> ComputeDecryptedForEntry(const std::string& canonicalPath, const std::vector<uint8_t>& rawBytes);
    static std::vector<uint8_t> ComputeRawForEntry(const std::string& canonicalPath, const std::vector<uint8_t>& decryptedBytes, RgssVersion ver);
    static uint8_t Rgss3ByteKey(uint32_t entryKey, size_t byteIndex);
};

} // namespace RpgMakerPlugin
