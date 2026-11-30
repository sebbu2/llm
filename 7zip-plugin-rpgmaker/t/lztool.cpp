#include "LzString.h"
#include <cstdio>
#include <fstream>
#include <iterator>
using namespace RpgMakerPlugin;
int main(int argc, char** argv) { // lztool c|d <in> <out>
    std::ifstream f(argv[2], std::ios::binary);
    std::string in((std::istreambuf_iterator<char>(f)), {});
    std::string out;
    if (argv[1][0] == 'c') out = LzString::CompressToBase64(LzString::Utf8ToUtf16(in));
    else { std::u16string u; if (!LzString::DecompressFromBase64(in, u)) { std::fprintf(stderr, "decompress failed\n"); return 1; } out = LzString::Utf16ToUtf8(u); }
    std::ofstream(argv[3], std::ios::binary) << out;
    return 0;
}
