#include "MarshalJson.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
using namespace RpgMakerPlugin;
int main(int argc, char** argv) {
    if (argc < 4) return 2;
    std::ifstream f(argv[2], std::ios::binary);
    std::string in((std::istreambuf_iterator<char>(f)), {});
    std::string err;
    if (std::string(argv[1]) == "tojson") {
        std::vector<uint8_t> m(in.begin(), in.end());
        std::string j;
        if (!MarshalJson::MarshalToJson(m, j, &err)) { std::fprintf(stderr, "ERR: %s\n", err.c_str()); return 1; }
        std::ofstream(argv[3], std::ios::binary) << j;
    } else {
        std::vector<uint8_t> m;
        if (!MarshalJson::JsonToMarshal(in, m, &err)) { std::fprintf(stderr, "ERR: %s\n", err.c_str()); return 1; }
        std::ofstream(argv[3], std::ios::binary).write((const char*)m.data(), m.size());
    }
    return 0;
}
