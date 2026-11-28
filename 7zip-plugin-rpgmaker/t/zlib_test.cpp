// usage: zlib_test <in> <out_deflated> <level>  -> also self-checks with the plugin's inflater
#include "RpgCrypto.h"
#include <cstdio>
#include <fstream>
#include <iterator>
using namespace RpgMakerPlugin;
int main(int, char** argv) {
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> in((std::istreambuf_iterator<char>(f)), {});
    std::vector<uint8_t> z, back;
    if (!RpgCrypto::ZlibDeflate(in.data(), in.size(), std::atoi(argv[3]), z)) return 1;
    if (!RpgCrypto::ZlibInflate(z.data(), z.size(), back) || back != in) { std::fprintf(stderr, "own inflate mismatch\n"); return 2; }
    std::ofstream(argv[2], std::ios::binary).write((const char*)z.data(), z.size());
    return 0;
}
