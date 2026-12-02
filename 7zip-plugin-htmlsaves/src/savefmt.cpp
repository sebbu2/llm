#include "savefmt.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <zlib.h>

namespace savefmt {
namespace {

// ---------------------------------------------------------------- helpers ---
uint16_t rd16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t *p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
void wr16(Bytes &b, uint32_t v) { b.push_back(v & 255); b.push_back((v >> 8) & 255); }
void wr32(Bytes &b, uint32_t v) { for (int i = 0; i < 4; i++) b.push_back((v >> (8 * i)) & 255); }

bool endsWith(const std::string &s, const char *suf) {
  size_t n = strlen(suf);
  return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

// ----------------------------------------------------------------- base64 ---
const char *kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

bool looksBase64(const Bytes &in) {
  if (in.empty()) return false;
  for (uint8_t c : in) {
    if (c == '\r' || c == '\n') continue;
    if (!(isalnum(c) || c == '+' || c == '/' || c == '=')) return false;
  }
  return true;
}
bool b64decode(const Bytes &in, Bytes &out) {
  out.clear();
  int rev[256];
  std::fill(rev, rev + 256, -1);
  for (int i = 0; i < 64; i++) rev[(uint8_t)kB64[i]] = i;
  uint32_t acc = 0; int bits = 0;
  for (uint8_t c : in) {
    if (c == '=' || c == '\r' || c == '\n') continue;
    if (rev[c] < 0) return false;
    acc = (acc << 6) | rev[c]; bits += 6;
    if (bits >= 8) { bits -= 8; out.push_back((acc >> bits) & 255); }
  }
  return true;
}
void b64encode(const Bytes &in, Bytes &out) {
  out.clear();
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    uint32_t v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
    for (int k = 3; k >= 0; k--) out.push_back(kB64[(v >> (6 * k)) & 63]);
  }
  if (i + 1 == in.size()) {
    uint32_t v = in[i] << 16;
    out.push_back(kB64[(v >> 18) & 63]); out.push_back(kB64[(v >> 12) & 63]); out.push_back('='); out.push_back('=');
  } else if (i + 2 == in.size()) {
    uint32_t v = (in[i] << 16) | (in[i + 1] << 8);
    out.push_back(kB64[(v >> 18) & 63]); out.push_back(kB64[(v >> 12) & 63]); out.push_back(kB64[(v >> 6) & 63]); out.push_back('=');
  }
}

// ------------------------------------------------------------------- JSON ---
bool looksJson(const Bytes &b) {
  size_t i = 0;
  if (b.size() >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) i = 3;
  while (i < b.size() && (b[i] == ' ' || b[i] == '\t' || b[i] == '\r' || b[i] == '\n')) i++;
  return i < b.size() && (b[i] == '{' || b[i] == '[');
}

// ------------------------------------------------------------------- zlib ---
// Deterministic raw deflate (level 9) / inflate.
bool rawDeflate(const Bytes &in, Bytes &out) {
  z_stream s{};
  if (deflateInit2(&s, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return false;
  out.resize(deflateBound(&s, uLong(in.size())) + 16);
  s.next_in = const_cast<Bytef *>(in.data()); s.avail_in = uInt(in.size());
  s.next_out = out.data(); s.avail_out = uInt(out.size());
  int r = deflate(&s, Z_FINISH);
  out.resize(s.total_out);
  deflateEnd(&s);
  return r == Z_STREAM_END;
}
bool inflateAny(const uint8_t *p, size_t n, int windowBits, Bytes &out, size_t sizeHint = 0) {
  z_stream s{};
  if (inflateInit2(&s, windowBits) != Z_OK) return false;
  out.clear();
  s.next_in = const_cast<Bytef *>(p); s.avail_in = uInt(n);
  Bytes buf(std::max<size_t>(sizeHint, 1 << 16));
  int r;
  do {
    s.next_out = buf.data(); s.avail_out = uInt(buf.size());
    r = inflate(&s, Z_NO_FLUSH);
    if (r != Z_OK && r != Z_STREAM_END) { inflateEnd(&s); return false; }
    out.insert(out.end(), buf.begin(), buf.begin() + (buf.size() - s.avail_out));
  } while (r != Z_STREAM_END);
  inflateEnd(&s);
  return true;
}

// -------------------------------------------------------------------- zip ---
struct ZipMember { std::string name; Bytes data; };

bool zipRead(const Bytes &f, std::vector<ZipMember> &out) {
  out.clear();
  if (f.size() < 22) return false;
  size_t eocd = std::string::npos;
  for (size_t i = f.size() - 22 + 1; i-- > 0 && f.size() - i <= 22 + 65535;)
    if (rd32(&f[i]) == 0x06054b50) { eocd = i; break; }
  if (eocd == std::string::npos) return false;
  uint32_t count = rd16(&f[eocd + 10]), cdOff = rd32(&f[eocd + 16]);
  if (count == 0xFFFF || cdOff == 0xFFFFFFFFu) return false;  // zip64 unsupported
  size_t p = cdOff;
  for (uint32_t k = 0; k < count; k++) {
    if (p + 46 > f.size() || rd32(&f[p]) != 0x02014b50) return false;
    uint16_t flags = rd16(&f[p + 8]), method = rd16(&f[p + 10]);
    uint32_t csize = rd32(&f[p + 20]), usize = rd32(&f[p + 24]), lho = rd32(&f[p + 42]);
    uint16_t nl = rd16(&f[p + 28]), el = rd16(&f[p + 30]), cl = rd16(&f[p + 32]);
    if (p + 46 + nl > f.size() || (flags & 1)) return false;
    std::string name(reinterpret_cast<const char *>(&f[p + 46]), nl);
    p += 46 + nl + el + cl;
    if (lho + 30 > f.size() || rd32(&f[lho]) != 0x04034b50) return false;
    size_t ds = lho + 30 + rd16(&f[lho + 26]) + rd16(&f[lho + 28]);
    if (ds + csize > f.size()) return false;
    if (!name.empty() && name.back() == '/') continue;  // directory
    ZipMember m; m.name = name;
    if (method == 0) m.data.assign(f.begin() + ds, f.begin() + ds + csize);
    else if (method == 8) { if (!inflateAny(&f[ds], csize, -15, m.data, usize)) return false; }
    else return false;
    out.push_back(std::move(m));
  }
  return true;
}

// Canonical zip: caller supplies members already sorted.  Fixed DOS date 1980-01-01.
bool zipWrite(const std::vector<ZipMember> &ms, Bytes &out) {
  out.clear();
  struct Cd { uint32_t crc, csz, usz, off; uint16_t method; std::string name; };
  std::vector<Cd> cds;
  for (auto &m : ms) {
    Bytes comp;
    uint16_t method = 8;
    if (!rawDeflate(m.data, comp)) return false;
    if (comp.size() >= m.data.size()) { comp = m.data; method = 0; }
    Cd c{crc32(m.data), uint32_t(comp.size()), uint32_t(m.data.size()), uint32_t(out.size()), method, m.name};
    wr32(out, 0x04034b50); wr16(out, 20); wr16(out, 0x0800 /*utf-8 names*/); wr16(out, method);
    wr16(out, 0); wr16(out, 0x0021); wr32(out, c.crc); wr32(out, c.csz); wr32(out, c.usz);
    wr16(out, uint32_t(m.name.size())); wr16(out, 0);
    out.insert(out.end(), m.name.begin(), m.name.end());
    out.insert(out.end(), comp.begin(), comp.end());
    cds.push_back(c);
  }
  uint32_t cdStart = uint32_t(out.size());
  for (auto &c : cds) {
    wr32(out, 0x02014b50); wr16(out, 20); wr16(out, 20); wr16(out, 0x0800); wr16(out, c.method);
    wr16(out, 0); wr16(out, 0x0021); wr32(out, c.crc); wr32(out, c.csz); wr32(out, c.usz);
    wr16(out, uint32_t(c.name.size())); wr16(out, 0); wr16(out, 0); wr16(out, 0); wr16(out, 0);
    wr32(out, 0); wr32(out, c.off);
    out.insert(out.end(), c.name.begin(), c.name.end());
  }
  uint32_t cdSize = uint32_t(out.size()) - cdStart;
  wr32(out, 0x06054b50); wr16(out, 0); wr16(out, 0); wr16(out, uint32_t(cds.size())); wr16(out, uint32_t(cds.size()));
  wr32(out, cdSize); wr32(out, cdStart); wr16(out, 0);
  return true;
}

// --------------------------------------------------------------- JSON map ---
// Parses a top-level {"k":"v",...} object whose values are all strings.
bool jsonString(const Bytes &b, size_t &i, std::string &out) {
  out.clear();
  if (i >= b.size() || b[i] != '"') return false;
  i++;
  while (i < b.size()) {
    uint8_t c = b[i++];
    if (c == '"') return true;
    if (c != '\\') { out.push_back(char(c)); continue; }
    if (i >= b.size()) return false;
    uint8_t e = b[i++];
    switch (e) {
      case '"': case '\\': case '/': out.push_back(char(e)); break;
      case 'b': out.push_back('\b'); break; case 'f': out.push_back('\f'); break;
      case 'n': out.push_back('\n'); break; case 'r': out.push_back('\r'); break;
      case 't': out.push_back('\t'); break;
      case 'u': {
        auto hex4 = [&](uint32_t &v) {
          if (i + 4 > b.size()) return false;
          v = 0;
          for (int k = 0; k < 4; k++) {
            uint8_t h = b[i + k]; v <<= 4;
            if (h >= '0' && h <= '9') v |= h - '0'; else if (h >= 'a' && h <= 'f') v |= h - 'a' + 10;
            else if (h >= 'A' && h <= 'F') v |= h - 'A' + 10; else return false;
          }
          i += 4; return true;
        };
        uint32_t v;
        if (!hex4(v)) return false;
        if (v >= 0xD800 && v < 0xDC00 && i + 6 <= b.size() && b[i] == '\\' && b[i + 1] == 'u') {
          i += 2; uint32_t lo;
          if (!hex4(lo)) return false;
          v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00);
        }
        if (v < 0x80) out.push_back(char(v));
        else if (v < 0x800) { out.push_back(char(0xC0 | (v >> 6))); out.push_back(char(0x80 | (v & 63))); }
        else if (v < 0x10000) { out.push_back(char(0xE0 | (v >> 12))); out.push_back(char(0x80 | ((v >> 6) & 63))); out.push_back(char(0x80 | (v & 63))); }
        else { out.push_back(char(0xF0 | (v >> 18))); out.push_back(char(0x80 | ((v >> 12) & 63))); out.push_back(char(0x80 | ((v >> 6) & 63))); out.push_back(char(0x80 | (v & 63))); }
        break;
      }
      default: return false;
    }
  }
  return false;
}
void skipWs(const Bytes &b, size_t &i) { while (i < b.size() && (b[i] == ' ' || b[i] == '\t' || b[i] == '\r' || b[i] == '\n')) i++; }

bool jsonMapRead(const Bytes &b, std::vector<ZipMember> &out) {
  out.clear();
  size_t i = 0;
  if (b.size() >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) i = 3;
  skipWs(b, i);
  if (i >= b.size() || b[i] != '{') return false;
  i++; skipWs(b, i);
  if (i < b.size() && b[i] == '}') return true;
  while (true) {
    skipWs(b, i);
    std::string k, v;
    if (!jsonString(b, i, k)) return false;
    skipWs(b, i);
    if (i >= b.size() || b[i++] != ':') return false;
    skipWs(b, i);
    if (!jsonString(b, i, v)) return false;
    out.push_back({k, Bytes(v.begin(), v.end())});
    skipWs(b, i);
    if (i >= b.size()) return false;
    if (b[i] == ',') { i++; continue; }
    if (b[i] == '}') { i++; break; }
    return false;
  }
  skipWs(b, i);
  return i == b.size();
}

void jsonEscape(const Bytes &s, Bytes &out) {
  static const char *hex = "0123456789abcdef";
  out.push_back('"');
  for (uint8_t c : s) {
    switch (c) {
      case '"': out.push_back('\\'); out.push_back('"'); break;
      case '\\': out.push_back('\\'); out.push_back('\\'); break;
      case '\n': out.push_back('\\'); out.push_back('n'); break;
      case '\r': out.push_back('\\'); out.push_back('r'); break;
      case '\t': out.push_back('\\'); out.push_back('t'); break;
      default:
        if (c < 0x20) { for (char x : std::string("\\u00")) out.push_back(x); out.push_back(hex[c >> 4]); out.push_back(hex[c & 15]); }
        else out.push_back(c);
    }
  }
  out.push_back('"');
}

bool jsonMapWrite(const std::vector<ZipMember> &ms, Bytes &out) {
  out.clear();
  out.push_back('{');
  for (size_t k = 0; k < ms.size(); k++) {
    if (k) out.push_back(',');
    jsonEscape(Bytes(ms[k].name.begin(), ms[k].name.end()), out);
    out.push_back(':');
    jsonEscape(ms[k].data, out);
  }
  out.push_back('}');
  return true;
}

std::string stripSave(const std::string &n, bool &had) {
  had = endsWith(n, ".save");
  return had ? n.substr(0, n.size() - 5) : n;
}

void classify(Entry &e) {
  Bytes json; std::string inner;
  e.decodable = decodeSave(e.raw, json, e.enc, inner);
  if (e.decodable) e.innerName = inner;
}

}  // namespace

// ----------------------------------------------------------------- public ---
uint32_t crc32(const Bytes &b) { return uint32_t(::crc32(0, b.data(), uInt(b.size()))); }

bool decodeSave(const Bytes &raw, Bytes &json, Encoding &enc, std::string &innerName) {
  innerName.clear();
  if (raw.size() >= 4 && rd32(raw.data()) == 0x04034b50) {
    std::vector<ZipMember> ms;
    if (!zipRead(raw, ms)) return false;
    for (auto &m : ms) if (endsWith(m.name, ".json")) { json = m.data; innerName = m.name; enc = Encoding::ZipJson; return true; }
    return false;
  }
  if (raw.size() >= 2 && raw[0] == 0x1F && raw[1] == 0x8B) {
    if (inflateAny(raw.data(), raw.size(), 31, json) && looksJson(json)) { enc = Encoding::Gzip; return true; }
    return false;
  }
  if (potatoDecode(raw, json)) { enc = Encoding::PotatoWrapper; return true; }
  if (looksJson(raw)) { json = raw; enc = Encoding::PlainJson; return true; }
  if (!looksBase64(raw)) return false;
  Bytes tmp;
  if (lzDecompressBase64(raw, tmp) && looksJson(tmp)) { json = tmp; enc = Encoding::LzBase64; return true; }
  if (b64decode(raw, tmp)) {
    if (looksJson(tmp)) { json = tmp; enc = Encoding::Base64; return true; }
    Bytes z;
    if (tmp.size() > 2 && inflateAny(tmp.data(), tmp.size(), 15, z) && looksJson(z)) { json = z; enc = Encoding::Base64Zlib; return true; }
  }
  return false;
}

namespace {
// Map a zlib header / gzip XFL back to a compression level (best effort: the level is
// not stored exactly, only a 2-bit class).
int levelFromZlibHeader(uint8_t flg) { return flg == 0x01 ? 1 : flg == 0x5E ? 4 : flg == 0xDA ? 9 : 6; }
int levelFromGzipXfl(uint8_t xfl) { return xfl == 2 ? 9 : xfl == 4 ? 1 : 6; }
}  // namespace

bool encodeSave(const Bytes &json, Encoding enc, const std::string &innerName, Bytes &raw, const Bytes *hint) {
  switch (enc) {
    case Encoding::PlainJson: raw = json; return true;
    case Encoding::PotatoWrapper: return potatoEncode(json, hint, raw);
    case Encoding::LzBase64: return lzCompressBase64(json, raw);
    case Encoding::Base64: b64encode(json, raw); return true;
    case Encoding::Base64Zlib: {
      int level = Z_DEFAULT_COMPRESSION;
      Bytes old;
      if (hint && b64decode(*hint, old) && old.size() > 2 && (old[0] & 0x0F) == 8) level = levelFromZlibHeader(old[1]);
      uLongf n = compressBound(uLong(json.size()));
      Bytes z(n);
      if (compress2(z.data(), &n, json.data(), uLong(json.size()), level) != Z_OK) return false;
      z.resize(n); b64encode(z, raw); return true;
    }
    case Encoding::Gzip: {
      uint8_t header[10] = {0x1F, 0x8B, 8, 0, 0, 0, 0, 0, 0, 0xFF};  // mtime 0, OS unknown
      int level = Z_DEFAULT_COMPRESSION;
      if (hint && hint->size() >= 18 && (*hint)[0] == 0x1F && (*hint)[1] == 0x8B && (*hint)[2] == 8 && (*hint)[3] == 0) {
        memcpy(header, hint->data(), 10);
        level = levelFromGzipXfl(header[8]);
      } else if (level == Z_DEFAULT_COMPRESSION) header[8] = 0;
      z_stream s{};
      if (deflateInit2(&s, level, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return false;
      Bytes body(deflateBound(&s, uLong(json.size())) + 16);
      s.next_in = const_cast<Bytef *>(json.data()); s.avail_in = uInt(json.size());
      s.next_out = body.data(); s.avail_out = uInt(body.size());
      int r = deflate(&s, Z_FINISH); body.resize(s.total_out); deflateEnd(&s);
      if (r != Z_STREAM_END) return false;
      raw.assign(header, header + 10);
      raw.insert(raw.end(), body.begin(), body.end());
      wr32(raw, crc32(json)); wr32(raw, uint32_t(json.size()));
      return true;
    }
    case Encoding::ZipJson:
      return zipWrite({{innerName.empty() ? "save.json" : innerName, json}}, raw);
  }
  return false;
}

bool Archive::open(const Bytes &file, Kind k, Archive &out) {
  out = Archive();
  out.kind = k;
  if (k == Kind::Save) {
    Entry e; e.base = "save"; e.raw = file;
    classify(e);
    if (!e.decodable) return false;
    out.defaultEnc = e.enc;
    out.entries.push_back(std::move(e));
    return true;
  }
  std::vector<ZipMember> ms;
  if (file.size() >= 4 && (rd32(file.data()) == 0x04034b50 || rd32(file.data()) == 0x06054b50)) {
    if (!zipRead(file, ms)) return false;
    out.container = Container::Zip;
  } else if (jsonMapRead(file, ms)) {
    out.container = Container::JsonMap;
  } else return false;
  bool first = true;
  for (auto &m : ms) {
    Entry e; bool had;
    e.base = stripSave(m.name, had);
    if (first) { out.namesHaveExt = (out.container == Container::Zip) ? had : false; first = false; }
    e.raw = std::move(m.data);
    classify(e);
    if (e.decodable && out.entries.empty()) out.defaultEnc = e.enc;
    out.entries.push_back(std::move(e));
  }
  return true;
}

std::vector<Item> Archive::items() const {
  std::vector<Item> v;
  if (kind == Kind::Save) {
    if (!entries.empty()) v.push_back({entries[0].innerName.empty() ? "save.json" : entries[0].innerName, true, 0});
    return v;
  }
  for (size_t i = 0; i < entries.size(); i++) {
    v.push_back({entries[i].base + ".save", false, i});
    if (entries[i].decodable) v.push_back({entries[i].base + ".json", true, i});
  }
  return v;
}

bool Archive::itemData(size_t idx, Bytes &out) const {
  auto it = items();
  if (idx >= it.size()) return false;
  const Entry &e = entries[it[idx].entry];
  if (!it[idx].isJson) { out = e.raw; return true; }
  Encoding enc; std::string inner;
  return decodeSave(e.raw, out, enc, inner);
}

bool Archive::serialize(Bytes &out) const {
  if (kind == Kind::Save) return entries.size() == 1 && (out = entries[0].raw, true);
  std::vector<ZipMember> ms;
  for (auto &e : entries)
    ms.push_back({container == Container::Zip && namesHaveExt ? e.base + ".save" : e.base, e.raw});
  std::stable_sort(ms.begin(), ms.end(), [](const ZipMember &a, const ZipMember &b) { return a.name < b.name; });
  return container == Container::Zip ? zipWrite(ms, out) : jsonMapWrite(ms, out);
}

bool applyUpdate(const Archive &old, const std::vector<UpdateOp> &ops, Archive &out) {
  out = Archive();
  out.kind = old.kind; out.container = old.container;
  out.namesHaveExt = old.namesHaveExt; out.defaultEnc = old.defaultEnc;
  const auto oldItems = old.items();

  if (old.kind == Kind::Save) {  // single payload: the (only) .json item decides
    if (ops.size() != 1) return false;
    Entry e = old.entries.empty() ? Entry() : old.entries[0];
    if (ops[0].oldItem < 0) {
      const Bytes hint = e.raw;
      if (!encodeSave(ops[0].data, e.decodable ? e.enc : old.defaultEnc, e.innerName, e.raw, &hint)) return false;
      classify(e);
    }
    out.entries.push_back(std::move(e));
    return true;
  }

  struct Cand { bool have = false, modified = false; Bytes data; long oldEntry = -1; };
  struct Slot { Cand save, json; };
  std::map<std::string, Slot> slots;  // sorted => deterministic
  for (auto &op : ops) {
    bool isJson = endsWith(op.path, ".json");
    bool isSave = endsWith(op.path, ".save");
    if (!isJson && !isSave) return false;
    std::string base = op.path.substr(0, op.path.size() - (isJson ? 5 : 5));
    size_t slash = base.find_last_of("/\\");
    if (slash != std::string::npos) base = base.substr(slash + 1);
    Cand &c = isJson ? slots[base].json : slots[base].save;
    c.have = true;
    if (op.oldItem >= 0) { c.oldEntry = long(oldItems[op.oldItem].entry); }
    else { c.modified = true; c.data = op.data; }
  }
  for (auto &kv : slots) {
    Entry e; e.base = kv.first;
    const Cand &s = kv.second.save, &j = kv.second.json;
    bool useJson = j.have && (!s.have || (j.modified && !s.modified));
    if (!useJson && s.have) {
      if (s.modified) e.raw = s.data; else e.raw = old.entries[s.oldEntry].raw;
    } else if (useJson) {
      if (!j.modified) e.raw = old.entries[j.oldEntry].raw;  // untouched: lossless
      else {
        const Entry *prev = nullptr;
        for (auto &oe : old.entries) if (oe.base == kv.first) prev = &oe;
        Encoding use = (prev && prev->decodable) ? prev->enc : old.defaultEnc;
        if (!encodeSave(j.data, use, prev ? prev->innerName : "", e.raw, prev ? &prev->raw : nullptr)) return false;
      }
    }
    classify(e);
    out.entries.push_back(std::move(e));
  }
  return true;
}

}  // namespace savefmt
