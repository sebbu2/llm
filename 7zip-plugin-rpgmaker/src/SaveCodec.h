#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace RpgMakerPlugin {

enum class SaveKind {
    RgssMarshal, // .rxdata / .rvdata / .rvdata2 : one or more consecutive Ruby Marshal documents
    MvLzString,  // .rpgsave  : LZString.compressToBase64(JSON)
    MzZlib       // .rmmzsave : pako/zlib-deflated JSON (raw zlib bytes or base64 text, both accepted)
};

// One entry given to ApplyUpdate (mirrors what 7-Zip passes to IOutArchive::UpdateItems).
struct SaveUpdateEntry {
    std::string path;            // decides the role: ".json" = converted view, anything else = the save file itself
    bool newData = false;        // false: unchanged item of the existing archive
    std::vector<uint8_t> bytes;  // new content (when newData)
};

class SaveCodec {
public:
    // Save file bytes -> readable JSON text (pretty-printed for MV/MZ).
    static bool Decode(SaveKind kind, const std::vector<uint8_t>& raw, std::string& json, std::string* err = nullptr);

    // JSON text -> save file bytes. When `original` is given and the JSON still means the same thing as the
    // original save, the original bytes are returned untouched (so extract + re-add keeps the file identical).
    static bool Encode(SaveKind kind, const std::string& json, const std::vector<uint8_t>* original,
                       std::vector<uint8_t>& raw, std::string* err = nullptr);

    // Decides the content of the (single-file) save archive after an update.
    //   - a changed save entry wins, otherwise a changed .json entry is converted back,
    //   - if nothing changed the original is kept; no entries at all gives an empty file.
    static bool ApplyUpdate(SaveKind kind, const std::vector<uint8_t>* original,
                            const std::vector<SaveUpdateEntry>& entries,
                            std::vector<uint8_t>& out, std::string* err = nullptr);

    // Token-preserving JSON reformatting (numbers and strings are copied verbatim).
    static std::string PrettyJson(const std::string& compactOrPretty);
    static std::string MinifyJson(const std::string& json);
};

// What 7-Zip lists for one opened save file: the file itself plus (if convertible) "<stem>.json".
struct SaveArchive {
    SaveKind kind = SaveKind::RgssMarshal;
    std::vector<uint8_t> raw;
    std::vector<uint8_t> json;
    bool hasJson = false;
    std::string directName;
    std::string jsonName;

    // false if the bytes are not a valid save of this kind
    bool Open(SaveKind k, std::vector<uint8_t> bytes, const std::string& stem, const std::string& ext, std::string* err = nullptr);
};

} // namespace RpgMakerPlugin
