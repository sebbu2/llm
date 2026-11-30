// savetool decode <rgss|mv|mz> <in> <out>
// savetool encode <rgss|mv|mz> <json> <out> [original]
// savetool update <rgss|mv|mz> <out> <original|-> <path:new|keep:file> ...
// savetool open   <rgss|mv|mz> <in> <stem> <ext>        (prints the archive listing)
#include "SaveCodec.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
using namespace RpgMakerPlugin;
static std::vector<uint8_t> rd(const std::string& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static SaveKind kindOf(const std::string& k) { return k == "mv" ? SaveKind::MvLzString : k == "mz" ? SaveKind::MzZlib : SaveKind::RgssMarshal; }
int main(int argc, char** argv) {
    std::string mode = argv[1], err;
    SaveKind kind = kindOf(argv[2]);
    if (mode == "decode") {
        std::string json;
        if (!SaveCodec::Decode(kind, rd(argv[3]), json, &err)) { std::fprintf(stderr, "ERR: %s\n", err.c_str()); return 1; }
        std::ofstream(argv[4], std::ios::binary) << json;
    } else if (mode == "encode") {
        auto j = rd(argv[3]); std::vector<uint8_t> orig, out;
        if (argc > 5) orig = rd(argv[5]);
        if (!SaveCodec::Encode(kind, std::string(j.begin(), j.end()), argc > 5 ? &orig : nullptr, out, &err)) { std::fprintf(stderr, "ERR: %s\n", err.c_str()); return 1; }
        std::ofstream(argv[4], std::ios::binary).write((const char*)out.data(), out.size());
    } else if (mode == "update") {
        std::vector<uint8_t> orig, out; bool hasOrig = std::string(argv[4]) != "-";
        if (hasOrig) orig = rd(argv[4]);
        std::vector<SaveUpdateEntry> es;
        for (int i = 5; i < argc; ++i) {
            std::string a = argv[i]; size_t c1 = a.find(':'), c2 = a.find(':', c1 + 1);
            SaveUpdateEntry e; e.path = a.substr(0, c1); e.newData = a.substr(c1 + 1, c2 - c1 - 1) == "new";
            if (c2 != std::string::npos) e.bytes = rd(a.substr(c2 + 1));
            es.push_back(std::move(e));
        }
        if (!SaveCodec::ApplyUpdate(kind, hasOrig ? &orig : nullptr, es, out, &err)) { std::fprintf(stderr, "ERR: %s\n", err.c_str()); return 1; }
        std::ofstream(argv[3], std::ios::binary).write((const char*)out.data(), out.size());
    } else if (mode == "open") {
        SaveArchive a;
        if (!a.Open(kind, rd(argv[3]), argv[4], argv[5], &err)) { std::printf("NOTOPEN %s\n", err.c_str()); return 0; }
        std::printf("ITEM %s %zu\n", a.directName.c_str(), a.raw.size());
        if (a.hasJson) std::printf("ITEM %s %zu\n", a.jsonName.c_str(), a.json.size());
    }
    return 0;
}
