#pragma once
#include <string>

namespace RpgMakerPlugin {

// Port of lz-string (pieroxy) compressToBase64 / decompressFromBase64.
// Strings are sequences of UTF-16 code units, exactly like JavaScript strings; this is what
// RPG Maker MV's StorageManager (LZString.compressToBase64(json)) stores in .rpgsave files.
class LzString {
public:
    static std::string CompressToBase64(const std::u16string& input);
    // Returns false for malformed input.
    static bool DecompressFromBase64(const std::string& input, std::u16string& output);

    // UTF-8 <-> UTF-16 (lone surrogates are carried through as 3-byte sequences, so any JS string round-trips)
    static std::u16string Utf8ToUtf16(const std::string& s);
    static std::string Utf16ToUtf8(const std::u16string& s);
};

} // namespace RpgMakerPlugin
