// savetool: builds fixture bundles for the 7z-level test, using the same core as the plugin.
//   savetool make-bundle <out> <zip|jsonmap> <lz|plain|b64|b64zlib|gzip> name=<json> ...
#include "savefmt.h"
#include <cstdio>
#include <cstring>
#include <fstream>
using namespace savefmt;
int main(int argc, char **argv) {
  if (argc < 5 || strcmp(argv[1], "make-bundle")) { fprintf(stderr, "usage: savetool make-bundle <out> <zip|jsonmap> <enc> name=json...\n"); return 2; }
  Archive a; a.kind = Kind::SavesBundle;
  a.container = !strcmp(argv[3], "jsonmap") ? Container::JsonMap : Container::Zip;
  a.namesHaveExt = a.container == Container::Zip;
  Encoding enc = Encoding::LzBase64;
  if (!strcmp(argv[4], "plain")) enc = Encoding::PlainJson; else if (!strcmp(argv[4], "b64")) enc = Encoding::Base64;
  else if (!strcmp(argv[4], "b64zlib")) enc = Encoding::Base64Zlib; else if (!strcmp(argv[4], "gzip")) enc = Encoding::Gzip;
  a.defaultEnc = enc;
  for (int i = 5; i < argc; i++) {
    const char *eq = strchr(argv[i], '='); if (!eq) return 2;
    Entry e; e.base = std::string(argv[i], size_t(eq - argv[i])); e.enc = enc; e.decodable = true;
    std::string j(eq + 1);
    if (!encodeSave(Bytes(j.begin(), j.end()), enc, "", e.raw)) return 1;
    a.entries.push_back(e);
  }
  Bytes out; if (!a.serialize(out)) return 1;
  std::ofstream(argv[2], std::ios::binary).write((const char *)out.data(), out.size());
  return 0;
}
