#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace RpgMakerPlugin {

enum class RgssVersion {
    Rgss1 = 1, // .rgssad  ("RGSSAD\0\x01", RPG Maker XP)
    Rgss2 = 2, // .rgss2a  ("RGSSAD\0\x01", RPG Maker VX; same layout as RGSS1)
    Rgss3 = 3  // .rgss3a  ("RGSSAD\0\x03", RPG Maker VX Ace)
};

enum class MarshalValueType {
    Nil,
    TrueVal,
    FalseVal,
    Fixnum,
    FloatVal,
    StringVal,
    SymbolVal,
    ArrayVal,
    HashVal,
    ObjectVal,
    UserDefinedVal,
    RawBlob
};

struct MarshalValue {
    MarshalValueType type = MarshalValueType::Nil;
    int64_t intVal = 0;
    std::string strVal;
    std::string className;
    std::vector<uint8_t> rawBytes;
    std::vector<MarshalValue> elements;
    std::vector<std::pair<MarshalValue, MarshalValue>> mapEntries;
};

struct ScriptEntry {
    int64_t id = 0;
    std::string title;
    std::vector<uint8_t> rawOrZlibBytes;
    std::string scriptText;
};

struct DataFileSummary {
    std::string kind; // "Scripts", "System", "States", or "MarshalData"
    bool isScriptsArray = false;
    std::vector<ScriptEntry> scripts;
    std::vector<std::string> extractedStrings;
    MarshalValue root;
    bool parsedOk = false;
};

class RpgCrypto {
public:
    // RGSS1 / RGSS2 rolling key step & stream cipher
    static constexpr uint32_t kRgss12MagicKey = 0xDEADCAFEu;
    static uint32_t NextRgss12Key(uint32_t& key); // returns current key, then advances
    static void XorRgss12(std::vector<uint8_t>& data, uint32_t& key);

    // RGSS3 key derivation & entry cipher
    static uint32_t DeriveRgss3BaseKey(uint32_t rawHeaderKey);
    static uint32_t DeriveRgss3EntryKey(uint32_t baseKey, uint32_t entrySize);
    static void XorRgss3(std::vector<uint8_t>& data, uint32_t entryKey);

    // MV / MZ (*.*_, .rpgmvp, .rpgmvo, .rpgmvm) 16-byte header + 16-byte prefix XOR
    static bool ParseHexKey16(const std::string& hex32, uint8_t outKey[16]);
    static bool DecryptMvMzAsset(const std::vector<uint8_t>& encrypted,
                                 const uint8_t key[16],
                                 std::vector<uint8_t>& outPlain);
    static std::vector<uint8_t> EncryptMvMzAsset(const std::vector<uint8_t>& plain,
                                                 const uint8_t key[16],
                                                 const uint8_t headerMagic[16]);

    // Pure C++ zlib (RFC 1950 wrapped deflate) inflate & deflate
    static bool ZlibInflate(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& dst);
    static bool ZlibDeflate(const uint8_t* src, size_t srcLen, int level, std::vector<uint8_t>& dst);

    // Ruby Marshal 4.8 parser & serializer (handles Scripts, System, States, and any rxdata/rvdata/rvdata2)
    static bool IsRubyMarshal(const std::vector<uint8_t>& data);
    static bool ParseMarshal(const std::vector<uint8_t>& data, MarshalValue& outRoot);
    static std::vector<uint8_t> SerializeMarshal(const MarshalValue& root);

    // High-level Scripts / System / States inspection & round-trip helpers
    static DataFileSummary InspectDataFile(const std::string& virtualPath, const std::vector<uint8_t>& bytes);
    static std::string RenderHumanSummary(const std::string& virtualPath, const std::vector<uint8_t>& bytes);
    static std::vector<uint8_t> RebuildScriptsMarshalFromText(const std::string& packedScriptText, int zlibLevel = 6);
};

} // namespace RpgMakerPlugin
