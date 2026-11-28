#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace RpgMakerPlugin {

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
    std::string kind;
    bool parsedOk = false;
    bool isScriptsArray = false;
    MarshalValue root;
    std::vector<ScriptEntry> scripts;
    std::vector<std::string> extractedStrings;
};

class RpgCrypto {
public:
    static constexpr uint32_t kRgss12MagicKey = 0xDEADCAFEu;

    // RGSS1 & RGSS2 (XP / VX)
    static uint32_t NextRgss12Key(uint32_t& key);
    static void XorRgss12(std::vector<uint8_t>& data, uint32_t& key);

    // RGSS3 (VX Ace)
    static uint32_t DeriveRgss3BaseKey(uint32_t rawHeaderKey);
    static uint32_t DeriveRgss3EntryKey(uint32_t baseKey, uint32_t entrySize);
    static void XorRgss3(std::vector<uint8_t>& data, uint32_t entryKey);

    // RPG Maker MV / MZ asset crypto (16-byte header + first 16 bytes XORed)
    static bool ParseHexKey16(const std::string& hex32, uint8_t outKey[16]);
    static bool HasMvMzHeader(const std::vector<uint8_t>& data);
    static bool DecryptMvMzAsset(const std::vector<uint8_t>& encrypted,
                                 const uint8_t key[16],
                                 std::vector<uint8_t>& outPlain);
    static std::vector<uint8_t> EncryptMvMzAsset(const std::vector<uint8_t>& plain,
                                                 const uint8_t key[16],
                                                 const uint8_t headerMagic[16]);

    // Pure C++ Zlib (RFC 1950 / RFC 1951)
    static bool ZlibInflate(const uint8_t* src, size_t srcLen, std::vector<uint8_t>& dst);
    static bool ZlibDeflate(const uint8_t* src, size_t srcLen, int level, std::vector<uint8_t>& dst);

    // Ruby Marshal 4.8 Parser & Serializer
    static bool IsRubyMarshal(const std::vector<uint8_t>& data);
    static bool ParseMarshal(const std::vector<uint8_t>& data, MarshalValue& outRoot);
    static std::vector<uint8_t> SerializeMarshal(const MarshalValue& root);

    // JSON <-> Ruby Marshal 4.8 Conversion
    static std::string MarshalToJson(const std::string& virtualPath,
                                     const std::vector<uint8_t>& marshalBytes,
                                     bool pretty = true);
    static bool JsonToMarshal(const std::string& virtualPath,
                              const std::string& jsonText,
                              int zlibLevel,
                              std::vector<uint8_t>& outMarshalBytes);

    // Legacy human-readable inspection helpers
    static DataFileSummary InspectDataFile(const std::string& virtualPath, const std::vector<uint8_t>& bytes);
    static std::string RenderHumanSummary(const std::string& virtualPath, const std::vector<uint8_t>& bytes);
    static std::vector<uint8_t> RebuildScriptsMarshalFromText(const std::string& packedScriptText, int zlibLevel);
};

} // namespace RpgMakerPlugin
