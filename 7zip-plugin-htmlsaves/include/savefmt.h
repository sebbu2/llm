// savefmt: format-agnostic core of the 7-Zip "saves" plugin.
// No 7-Zip dependency, so it can be unit-tested on its own.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace savefmt {

using Bytes = std::vector<uint8_t>;

// ---- LZString (the codec SugarCube uses for exported saves) ----------------
bool lzDecompressBase64(const Bytes &in, Bytes &outUtf8);
bool lzCompressBase64(const Bytes &inUtf8, Bytes &out);

// ---- Encodings a single save payload can use -------------------------------
enum class Encoding {
  PlainJson,   // the file *is* the JSON
  LzBase64,    // LZString.compressToBase64(JSON)        (SugarCube default)
  Base64,      // base64(JSON)
  Base64Zlib,  // base64(zlib(JSON))                     (RPG-Maker style)
  Gzip,        // gzip(JSON)
  ZipJson,     // zip archive holding exactly one .json
  PotatoWrapper, // Potato VN Engine export: JSON wrapper whose fields hold python literals
};

// raw .save bytes -> JSON bytes.  Fills enc (and innerName for ZipJson).
bool decodeSave(const Bytes &raw, Bytes &json, Encoding &enc, std::string &innerName);
// JSON bytes -> raw .save bytes.
// hint = the original .save when re-encoding an edited .json: layout details (CRLF/LF,
// gzip/zlib header & level, ...) are copied from it so an unedited round trip is byte-exact.
bool encodeSave(const Bytes &json, Encoding enc, const std::string &innerName, Bytes &raw,
                const Bytes *hint = nullptr);

// Potato VN Engine wrapper (src/potato.cpp)
bool potatoDecode(const Bytes &raw, Bytes &json);
bool potatoEncode(const Bytes &json, const Bytes *hint, Bytes &raw);

// ---- Containers for .savesbundle --------------------------------------------
enum class Container {
  Zip,      // zip, one member per save
  JsonMap,  // {"slot0":"<serialized save>", ...}  (SugarCube serializeAll style)
};

// ---- Archive model -----------------------------------------------------------
struct Entry {
  std::string base;       // name without ".save"
  Bytes raw;              // exact bytes of the .save, never altered unless replaced
  Encoding enc = Encoding::LzBase64;
  std::string innerName;  // ZipJson only
  bool decodable = false; // raw could be decoded to JSON
};

enum class Kind { Save, SavesBundle };

// One row shown by 7-Zip.
struct Item {
  std::string path;   // e.g. "slot0.save" / "slot0.json"
  bool isJson;
  size_t entry;       // index into Archive::entries
};

struct Archive {
  Kind kind = Kind::SavesBundle;
  Container container = Container::Zip;
  bool namesHaveExt = true;  // zip member names end in ".save"
  Encoding defaultEnc = Encoding::LzBase64;
  std::vector<Entry> entries;

  static bool open(const Bytes &file, Kind kind, Archive &out);
  std::vector<Item> items() const;
  bool itemData(size_t itemIndex, Bytes &out) const;  // raw for .save, decoded for .json
  // Canonical serialization: entries sorted by name, no timestamps.
  bool serialize(Bytes &out) const;
};

// One row of a 7-Zip update request.
struct UpdateOp {
  std::string path;
  long oldItem = -1;  // index into old.items(), or -1 for new data
  Bytes data;         // new data (when oldItem < 0)
};

// Rules: an entry survives while either its .save or .json is present.
// Winner: modified/new item beats untouched one; ties go to .save.
// Untouched winners keep the original bytes (lossless); a new .json is re-encoded.
bool applyUpdate(const Archive &old, const std::vector<UpdateOp> &ops, Archive &out);

uint32_t crc32(const Bytes &b);

}  // namespace savefmt
