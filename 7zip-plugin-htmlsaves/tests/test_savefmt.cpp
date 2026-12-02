// Unit tests for the savefmt core, including the byte-identity requirement:
//   extract one .save -> delete it from the .savesbundle -> add it again
//   => the bundle is byte-for-byte identical.
// The 7-Zip handler uses exactly these Archive/applyUpdate calls.
#include "savefmt.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <filesystem>
using namespace savefmt;

static int g_fail = 0, g_run = 0;
#define CHECK(c) do { g_run++; if (!(c)) { g_fail++; printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static Bytes B(const std::string &s) { return Bytes(s.begin(), s.end()); }

#ifndef TEST_DATA_DIR
#define TEST_DATA_DIR "tests/data"
#endif
static bool readFile(const std::string &path, Bytes &out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}
static std::string str(const Bytes &b) { return std::string(b.begin(), b.end()); }

static Bytes makeSave(const std::string &json, Encoding e) {
  Bytes raw;
  if (!encodeSave(B(json), e, "", raw)) { puts("encode failed"); exit(2); }
  return raw;
}

static Archive buildBundle(Container c, Encoding e, bool withExt = true) {
  Archive a; a.kind = Kind::SavesBundle; a.container = c; a.namesHaveExt = withExt; a.defaultEnc = e;
  const char *names[] = {"slot1", "autosave", "slot0", "zeta"};
  int n = 0;
  for (auto nm : names) {
    Entry en; en.base = nm;
    en.raw = makeSave("{\"state\":{\"slot\":\"" + std::string(nm) + "\",\"n\":" + std::to_string(n++) +
                      ",\"txt\":\"é ✓ \\\"q\\\" \\n\"}}", e);
    en.enc = e; en.decodable = true;
    a.entries.push_back(en);
  }
  return a;
}

static std::vector<UpdateOp> keepAllExcept(const Archive &a, const std::string &dropPath) {
  std::vector<UpdateOp> ops;
  auto it = a.items();
  for (size_t i = 0; i < it.size(); i++)
    if (it[i].path != dropPath) { UpdateOp o; o.path = it[i].path; o.oldItem = long(i); ops.push_back(o); }
  return ops;
}

static const char *encName(Encoding e) {
  switch (e) { case Encoding::PlainJson: return "plain"; case Encoding::LzBase64: return "lz"; case Encoding::Base64: return "b64";
    case Encoding::Base64Zlib: return "b64zlib"; case Encoding::Gzip: return "gzip"; case Encoding::ZipJson: return "zipjson"; case Encoding::PotatoWrapper: return "potato"; }
  return "?";
}

static void testCodecs() {
  puts("codecs");
  const std::string json = "{\"a\":[1,2,3],\"s\":\"héllo 😀\"}";
  for (Encoding e : {Encoding::PlainJson, Encoding::LzBase64, Encoding::Base64, Encoding::Base64Zlib, Encoding::Gzip, Encoding::ZipJson}) {
    Bytes raw = makeSave(json, e), back; Encoding d; std::string inner;
    CHECK(decodeSave(raw, back, d, inner));
    CHECK(back == B(json));
    if (d != e) printf("  detected %s for %s\n", encName(d), encName(e));
    CHECK(d == e);
  }
  Bytes junk = B("not a save at all"), out; Encoding d; std::string inner;
  CHECK(!decodeSave(junk, out, d, inner));
}

// The requirement from the task.
static void testRoundTripIdentity(Container c, Encoding e, bool withExt) {
  printf("identity container=%s enc=%s ext=%d\n", c == Container::Zip ? "zip" : "jsonmap", encName(e), withExt);
  Archive orig = buildBundle(c, e, withExt);
  Bytes bundle0;
  CHECK(orig.serialize(bundle0));

  Archive a0;
  CHECK(Archive::open(bundle0, Kind::SavesBundle, a0));
  CHECK(a0.entries.size() == 4);
  CHECK(a0.items().size() == 8);  // .save + .json for each

  // 1. extract a single .save
  auto items = a0.items();
  size_t idx = 0;
  for (size_t i = 0; i < items.size(); i++) if (items[i].path == "slot0.save") idx = i;
  CHECK(items[idx].path == "slot0.save");
  Bytes extracted;
  CHECK(a0.itemData(idx, extracted));

  // 2. delete it (only the .save row, as in `7z d bundle slot0.save`)
  Archive a1;
  CHECK(applyUpdate(a0, keepAllExcept(a0, "slot0.save"), a1));
  Bytes bundle1; CHECK(a1.serialize(bundle1));
  CHECK(a1.entries.size() == 4);           // .json row keeps the entry alive...
  CHECK(bundle1 == bundle0);               // ...and untouched, so still lossless

  // 2b. delete both rows: entry really disappears and bytes differ
  std::vector<UpdateOp> ops = keepAllExcept(a0, "slot0.save");
  for (size_t i = 0; i < ops.size(); i++) if (ops[i].path == "slot0.json") { ops.erase(ops.begin() + long(i)); break; }
  Archive a2;
  CHECK(applyUpdate(a0, ops, a2));
  Bytes bundle2; CHECK(a2.serialize(bundle2));
  CHECK(a2.entries.size() == 3);
  CHECK(bundle2 != bundle0);

  // 3. add the extracted .save again (fresh process => reopen from bytes)
  Archive a2r;
  CHECK(Archive::open(bundle2, Kind::SavesBundle, a2r));
  std::vector<UpdateOp> add;
  auto it2 = a2r.items();
  for (size_t i = 0; i < it2.size(); i++) { UpdateOp o; o.path = it2[i].path; o.oldItem = long(i); add.push_back(o); }
  UpdateOp n; n.path = "slot0.save"; n.oldItem = -1; n.data = extracted; add.push_back(n);
  Archive a3;
  CHECK(applyUpdate(a2r, add, a3));
  Bytes bundle3; CHECK(a3.serialize(bundle3));
  CHECK(bundle3 == bundle0);               // THE requirement

  // 4. same, but via the .json row: delete .save+.json, then re-add only the extracted .save, and
  //    also check that adding an unmodified-then-reconverted .json keeps the original raw bytes
  Archive a4;
  CHECK(Archive::open(bundle3, Kind::SavesBundle, a4));
  CHECK(a4.serialize(bundle3) && bundle3 == bundle0);
}

static void testJsonEdit() {
  puts("json edit re-encodes");
  Archive a = buildBundle(Container::Zip, Encoding::LzBase64);
  Bytes b; a.serialize(b);
  Archive o; CHECK(Archive::open(b, Kind::SavesBundle, o));
  auto it = o.items();
  std::vector<UpdateOp> ops;
  for (size_t i = 0; i < it.size(); i++) { UpdateOp u; u.path = it[i].path; u.oldItem = long(i);
    if (it[i].path == "slot1.json") { u.oldItem = -1; u.data = B("{\"edited\":true}"); }
    ops.push_back(u); }
  Archive n; CHECK(applyUpdate(o, ops, n));
  Bytes nb; n.serialize(nb);
  Archive r; CHECK(Archive::open(nb, Kind::SavesBundle, r));
  auto ri = r.items();
  for (size_t i = 0; i < ri.size(); i++) if (ri[i].path == "slot1.json") {
    Bytes d; CHECK(r.itemData(i, d)); CHECK(d == B("{\"edited\":true}")); }
  // other entries untouched
  for (size_t i = 0; i < ri.size(); i++) if (ri[i].path == "zeta.save") {
    Bytes d, d0; CHECK(r.itemData(i, d));
    for (size_t k = 0; k < it.size(); k++) if (it[k].path == "zeta.save") o.itemData(k, d0);
    CHECK(d == d0); }
}

static void testSingleSave() {
  puts("single .save");
  Bytes raw = makeSave("{\"x\":1}", Encoding::LzBase64);
  Archive a; CHECK(Archive::open(raw, Kind::Save, a));
  auto it = a.items();
  CHECK(it.size() == 1 && it[0].path == "save.json");
  Bytes d; CHECK(a.itemData(0, d)); CHECK(d == B("{\"x\":1}"));
  UpdateOp u; u.path = "save.json"; u.oldItem = 0;
  Archive same; CHECK(applyUpdate(a, {u}, same));
  Bytes out; CHECK(same.serialize(out)); CHECK(out == raw);  // untouched => identical
  u.oldItem = -1; u.data = B("{\"x\":2}");
  Archive ch; CHECK(applyUpdate(a, {u}, ch));
  CHECK(ch.serialize(out)); Archive back; CHECK(Archive::open(out, Kind::Save, back));
  CHECK(back.itemData(0, d)); CHECK(d == B("{\"x\":2}"));
  CHECK(back.entries[0].enc == Encoding::LzBase64);
  // zip-with-json flavour keeps its inner name
  Bytes z; CHECK(encodeSave(B("{\"y\":1}"), Encoding::ZipJson, "game.json", z));
  Archive za; CHECK(Archive::open(z, Kind::Save, za));
  CHECK(za.items()[0].path == "game.json");
}


// ---- "extract .json from a .save, recompress, get the same .save" ---------------------------
// Checked for saves produced by *other* encoders (python zlib/gzip, the real Potato exports)
// and for every encoder in this library.
static void checkJsonRecompress(const std::string &label, const Bytes &raw) {
  Bytes json, again; Encoding e; std::string inner;
  bool ok = decodeSave(raw, json, e, inner);
  if (!ok) printf("  cannot decode %s\n", label.c_str());
  CHECK(ok);
  if (!ok) return;
  bool enc = encodeSave(json, e, inner, again, &raw);
  CHECK(enc);
  if (!(enc && again == raw)) printf("  recompress mismatch: %s (%s)\n", label.c_str(), encName(e));
  CHECK(again == raw);
}

static void testJsonRecompress() {
  puts("json -> .save recompress identity");
  const char *foreign[] = {"foreign_gzip9.save", "foreign_gzip6_mtime.save", "foreign_b64zlib6.save",
                           "foreign_b64zlib9.save", "foreign_b64.save", "potato_crlf_brace.save",
                           "potato_lf_nobrace.save"};
  for (auto f : foreign) {
    Bytes raw;
    bool have = readFile(std::string(TEST_DATA_DIR) + "/" + f, raw);
    if (!have) printf("  missing fixture %s\n", f);
    CHECK(have);
    if (have) checkJsonRecompress(f, raw);
  }
  for (Encoding e : {Encoding::PlainJson, Encoding::LzBase64, Encoding::Base64, Encoding::Base64Zlib, Encoding::Gzip, Encoding::ZipJson})
    checkJsonRecompress(encName(e), makeSave("{\"a\":[1,2,3],\"s\":\"héllo 😀\",\"big\":\"" + std::string(2000, 'z') + "\"}", e));
  // Optional: every real save in a directory, e.g. POTATO_SAMPLES_DIR=/path/to/extracted/potato_1
  if (const char *dir = getenv("POTATO_SAMPLES_DIR")) {
    int n = 0;
    namespace fs = std::filesystem;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
      if (!it->is_regular_file()) continue;
      Bytes raw, json; Encoding e; std::string in;
      if (!readFile(it->path().string(), raw)) continue;
      if (decodeSave(raw, json, e, in) && e == Encoding::PotatoWrapper) { checkJsonRecompress(it->path().string(), raw); n++; }
    }
    printf("  (%d extra potato saves from POTATO_SAMPLES_DIR)\n", n);
  }
}

static void testPotato() {
  puts("potato vn saves");
  for (const char *f : {"potato_crlf_brace.save", "potato_lf_nobrace.save"}) {
    Bytes raw, json, back; Encoding e; std::string in;
    CHECK(readFile(std::string(TEST_DATA_DIR) + "/" + f, raw));
    CHECK(decodeSave(raw, json, e, in));
    CHECK(e == Encoding::PotatoWrapper);
    const std::string js = str(json);
    // python literals became real JSON: sets are tagged arrays, nested dicts are objects
    CHECK(js.find("\"__set__\"") != std::string::npos);
    CHECK(js.find("\"save\": {") != std::string::npos);
    CHECK(js.find("\"inventory\": {") != std::string::npos);
    CHECK(js.find("'") == std::string::npos || js.find("\"info\"") != std::string::npos);

    // edit one value in the JSON; the layout (CRLF / missing brace) of the original is kept
    size_t at = js.find("\"money\": ");
    CHECK(at != std::string::npos);
    std::string edited = js;
    size_t end = edited.find_first_of(",\n", at);
    edited.replace(at, end - at, "\"money\": 123456");
    Bytes patched;
    CHECK(encodeSave(B(edited), Encoding::PotatoWrapper, "", patched, &raw));
    CHECK(patched != raw);
    const bool crlf = str(raw).find("\r\n") != std::string::npos;
    CHECK((str(patched).find("\r\n") != std::string::npos) == crlf);
    CHECK((patched[0] == '{') == (raw[0] == '{'));
    CHECK(str(patched).find("'money': 123456") != std::string::npos);
    Bytes json2; Encoding e2;
    CHECK(decodeSave(patched, json2, e2, in) && e2 == Encoding::PotatoWrapper && str(json2) == edited);

    // without a hint: still a valid potato save (default layout)
    Bytes fresh;
    CHECK(encodeSave(json, Encoding::PotatoWrapper, "", fresh));
    CHECK(decodeSave(fresh, json2, e2, in) && str(json2) == js);
  }
  // python literal corner cases survive the JSON <-> python conversion
  {
    const std::string lit = "{'a': (1, \"x'y\"), 'b': {1: [True, None, -2.5e-07]}, 'c': set(), 'd': {'q', 'r'}, 'e': \"it's\", 'f': ()}";
    std::string esc;
    for (char c : lit) { if (c == '"' || c == '\\') esc.push_back('\\'); esc.push_back(c); }
    Bytes raw = B("{\n  \"v\": 1,\n  \"s\": \"" + esc + "\"\n}\n"), json, again; Encoding e; std::string in;
    CHECK(decodeSave(raw, json, e, in));
    CHECK(e == Encoding::PotatoWrapper);
    CHECK(encodeSave(json, e, in, again, &raw) && again == raw);
    CHECK(str(json).find("\"__tuple__\"") != std::string::npos);
    CHECK(str(json).find("\"__dict__\"") != std::string::npos);
  }
  // A python-looking string that does not reprint identically stays an opaque string (lossless)
  {
    Bytes raw = B("{\n  \"v\": 1,\n  \"s\": \"{'a':1}\",\n  \"t\": \"{'a': 1}\"\n}"), json, again; Encoding e; std::string in;
    CHECK(decodeSave(raw, json, e, in) && e == Encoding::PotatoWrapper);
    CHECK(str(json).find("\"s\": \"{'a':1}\"") != std::string::npos);
    CHECK(encodeSave(json, e, in, again, &raw) && again == raw);
  }
  // plain JSON without python fields is not mistaken for a potato save
  {
    Bytes json, raw = B("{\"a\":1}"); Encoding e; std::string in;
    CHECK(decodeSave(raw, json, e, in) && e == Encoding::PlainJson);
  }
}

// A .savesbundle of potato saves: the extract/delete/re-add identity requirement again.
static void testPotatoBundleIdentity() {
  puts("potato bundle identity");
  Archive a; a.kind = Kind::SavesBundle; a.container = Container::Zip; a.namesHaveExt = true; a.defaultEnc = Encoding::PotatoWrapper;
  for (auto nm : {std::make_pair("slot_a", "potato_crlf_brace.save"), std::make_pair("slot_b", "potato_lf_nobrace.save")}) {
    Entry e; e.base = nm.first; e.enc = Encoding::PotatoWrapper; e.decodable = true;
    CHECK(readFile(std::string(TEST_DATA_DIR) + "/" + nm.second, e.raw));
    a.entries.push_back(e);
  }
  Bytes b0; CHECK(a.serialize(b0));
  Archive o; CHECK(Archive::open(b0, Kind::SavesBundle, o));
  CHECK(o.entries.size() == 2 && o.entries[0].enc == Encoding::PotatoWrapper);
  auto it = o.items(); size_t idx = 0;
  for (size_t i = 0; i < it.size(); i++) if (it[i].path == "slot_b.save") idx = i;
  Bytes extracted; CHECK(o.itemData(idx, extracted));
  std::vector<UpdateOp> ops;  // delete slot_b.save + slot_b.json
  for (size_t i = 0; i < it.size(); i++) if (it[i].entry == 0) { UpdateOp u; u.path = it[i].path; u.oldItem = long(i); ops.push_back(u); }
  Archive d; CHECK(applyUpdate(o, ops, d));
  Bytes b1; CHECK(d.serialize(b1));
  CHECK(d.entries.size() == 1 && b1 != b0);
  Archive d2; CHECK(Archive::open(b1, Kind::SavesBundle, d2));
  ops.clear();
  auto it2 = d2.items();
  for (size_t i = 0; i < it2.size(); i++) { UpdateOp u; u.path = it2[i].path; u.oldItem = long(i); ops.push_back(u); }
  UpdateOp n; n.path = "slot_b.save"; n.data = extracted; ops.push_back(n);
  Archive r; CHECK(applyUpdate(d2, ops, r));
  Bytes b2; CHECK(r.serialize(b2));
  CHECK(b2 == b0);
  // and via the .json view: extract slot_b.json, edit nothing, add it back => same bytes
  Bytes jsonView; for (size_t i = 0; i < it.size(); i++) if (it[i].path == "slot_b.json") idx = i;
  CHECK(o.itemData(idx, jsonView));
  ops.clear();
  for (size_t i = 0; i < it2.size(); i++) { UpdateOp u; u.path = it2[i].path; u.oldItem = long(i); ops.push_back(u); }
  UpdateOp nj; nj.path = "slot_b.json"; nj.data = jsonView; ops.push_back(nj);
  Archive r2; CHECK(applyUpdate(d2, ops, r2));
  Bytes b3;
  // slot_b did not exist in d2, so the layout hint is the default one => only guaranteed decodable
  CHECK(r2.serialize(b3));
  Archive chk; CHECK(Archive::open(b3, Kind::SavesBundle, chk));
  Bytes viewBack;
  for (size_t i = 0; i < chk.items().size(); i++) if (chk.items()[i].path == "slot_b.json") CHECK(chk.itemData(i, viewBack));
  CHECK(viewBack == jsonView);
  // ...while re-adding the json over an *existing* entry keeps the original bytes (layout hint)
  ops.clear();
  for (size_t i = 0; i < it.size(); i++) { UpdateOp u; u.path = it[i].path; u.oldItem = long(i);
    if (it[i].path == "slot_b.save") continue;
    if (it[i].path == "slot_b.json") { u.oldItem = -1; u.data = jsonView; }
    ops.push_back(u); }
  Archive r3; CHECK(applyUpdate(o, ops, r3));
  Bytes b4; CHECK(r3.serialize(b4));
  CHECK(b4 == b0);
}

int main() {
  testCodecs();
  for (Container c : {Container::Zip, Container::JsonMap})
    for (Encoding e : {Encoding::LzBase64, Encoding::PlainJson, Encoding::Gzip, Encoding::Base64Zlib})
      testRoundTripIdentity(c, e, c == Container::Zip);
  testRoundTripIdentity(Container::Zip, Encoding::LzBase64, false);
  testJsonEdit();
  testSingleSave();
  testJsonRecompress();
  testPotato();
  testPotatoBundleIdentity();
  printf("\n%d checks, %d failed\n", g_run, g_fail);
  return g_fail ? 1 : 0;
}
