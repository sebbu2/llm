#pragma once
#include "RpgCrypto.h"
#include <array>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace RpgMakerPlugin {

enum class RgssVersion {
    Rgss1 = 1,
    Rgss2 = 2,
    Rgss3 = 3
};

enum class PairKind {
    PlainAsset,      // Single file (e.g. Graphics/Titles1/Book.png)
    MarshalData,     // Raw Ruby Marshal (.rxdata/.rvdata/.rvdata2) + sibling .json
    UnderscoreAsset  // Raw _-suffixed entry (e.g. foo.png_) + sibling clean entry (foo.png)
};

struct DualArchivePair {
    PairKind kind = PairKind::PlainAsset;
    std::string rawPath;                // Path in archive (e.g. "Data/Actors.rvdata2" or "img/foo.png_")
    std::string altPath;                // Sibling path (e.g. "Data/Actors.json" or "img/foo.png")
    std::vector<uint8_t> rawBytes;      // RGSS-decrypted raw payload
    std::vector<uint8_t> altBytes;      // UTF-8 JSON bytes or clean asset bytes
    uint64_t fileTime = 0;
};

struct VirtualListingItem {
    std::wstring displayPath;
    std::string canonicalPath;
    bool isDecryptedView = false;
    uint64_t size = 0;
    uint64_t packSize = 0;
    uint64_t fileTime = 0;
    const std::vector<uint8_t>* payloadPtr = nullptr;
};

class RgssContainer {
public:
    RgssContainer() = default;

    RgssVersion version() const noexcept { return _version; }
    void setVersion(RgssVersion v) noexcept { _version = v; }

    void setMvMzKey(const uint8_t key[16]) noexcept {
        std::copy(key, key + 16, _mvMzKey.begin());
        _hasMvMzKey = true;
    }

    static bool DetectVersionFromHeader(const uint8_t* header8, RgssVersion& outVersion);
    static std::string NormalizeCanonicalPath(const std::string& inputPath,
                                              bool& outWasDecryptedView,
                                              bool& outWasRawView);
    static uint8_t Rgss3ByteKey(uint32_t baseKey, size_t byteIndex);

    bool ParseFromBytes(const uint8_t* data, size_t size, RgssVersion forcedVersion, uint64_t archiveFileTime);
    std::vector<uint8_t> SerializeToBytes(RgssVersion version, uint32_t customSeed = 0) const;

    // Bidirectional upserts: updating either raw (.rvdata*/.rxdata or foo.png_) or alt (.json or foo.png) updates both
    void UpsertFromRaw(const std::string& path, const std::vector<uint8_t>& rawBytes, uint64_t fileTime);
    // Returns false (and fills errorOut) if the bytes cannot be converted back, e.g. invalid JSON.
    // The container is left unchanged in that case.
    bool UpsertFromDecrypted(const std::string& path, const std::vector<uint8_t>& decryptedBytes, uint64_t fileTime, std::string* errorOut = nullptr);

    // Archive path (rawPath) of the pair that owns `path` (either its raw or its sibling name).
    std::string OwningRawPath(const std::string& path) const;
    // Drop every pair whose rawPath is not in `keep` (used by UpdateItems to apply deletions).
    void RetainOnly(const std::set<std::string>& keep);

    bool HasUnderscoreTwinForCleanPath(const std::string& path) const;
    std::vector<VirtualListingItem> BuildVirtualListing() const;
    const std::vector<DualArchivePair>& pairs() const noexcept { return _pairs; }

private:
    // false if the Marshal data cannot be represented as JSON (no .json sibling is created then)
    bool ComputeDecryptedForEntry(const std::string& canonicalPath,
                                  const std::vector<uint8_t>& rawBytes,
                                  std::vector<uint8_t>& outJson) const;
    // false (+ message) if the JSON is malformed or cannot be turned back into Marshal bytes
    bool ComputeRawForEntry(const std::string& canonicalPath,
                            const std::vector<uint8_t>& decryptedBytes,
                            std::vector<uint8_t>& outRaw,
                            std::string* errorOut) const;
    std::vector<uint8_t> ComputeCleanUnderscoreAsset(const std::vector<uint8_t>& rawBytes) const;
    std::vector<uint8_t> ComputeRawUnderscoreAsset(const std::vector<uint8_t>& cleanBytes,
                                                   const std::vector<uint8_t>& existingRaw) const;
    void TryExtractKeyFromSystemJson(const std::vector<uint8_t>& jsonBytes);

    RgssVersion _version = RgssVersion::Rgss1;
    std::vector<DualArchivePair> _pairs;
    std::array<uint8_t, 16> _mvMzKey{};
    bool _hasMvMzKey = false;
};

} // namespace RpgMakerPlugin
