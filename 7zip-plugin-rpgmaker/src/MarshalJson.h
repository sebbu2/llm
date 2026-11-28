#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace RpgMakerPlugin {

// Lossless Ruby Marshal 4.8 <-> JSON conversion for RPG Maker data files
// (.rxdata / .rvdata / .rvdata2).
//
// JSON conventions (see README):
//   null/true/false/integers   -> JSON null/true/false/integers
//   Float                      -> JSON number with '.'/exponent  (or {"$float": "text"})
//   String                     -> JSON string (when it has the file's default encoding),
//                                 else {"$s": "...", "$enc": "plain|utf8|ascii"} / {"$b64": "..."}
//   Symbol                     -> {"$sym": "name"}
//   Array                      -> JSON array
//   Hash                       -> JSON object (all keys plain strings) or {"$hash": [[k, v], ...]}
//   Object (RPG::Actor, ...)   -> {"$class": "RPG::Actor", "@id": 1, ...}
//   Table/Color/Tone/Rect      -> {"$user": "Table", "dim": 2, ...}  (decoded)
//   shared references          -> {"$id": n, ...} on first use, {"$ref": n} afterwards
// The document is wrapped as {"$marshal": "4.8", "$strings": "utf8|plain", "$root": ...}.
class MarshalJson {
public:
    // Returns false (and fills err) if the data uses something unsupported.
    static bool MarshalToJson(const std::vector<uint8_t>& marshal, std::string& jsonOut, std::string* err = nullptr);
    // Returns false (and fills err) on malformed JSON or unresolvable references.
    static bool JsonToMarshal(const std::string& json, std::vector<uint8_t>& marshalOut, std::string* err = nullptr);
};

} // namespace RpgMakerPlugin
