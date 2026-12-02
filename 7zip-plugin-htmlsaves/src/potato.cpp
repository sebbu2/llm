// Potato VN Engine ("shark-in-a-hat") save wrapper.
//
// Observed layout (see README): a JSON-like text file whose top-level object has scalar
// metadata (info, protocol, date, ...) and several *string* fields (save, inventory, quests,
// rollback_*, ...) that each hold a Python literal (dicts, lists, sets, ints, strs ...).
// The file may use CRLF or LF, and some exports lack the opening '{'.
//
// decode: wrapper -> one real JSON document (python literals expanded).  Sets become
//         {"__set__":[...]}, tuples {"__tuple__":[...]}, dicts with non-string keys
//         {"__dict__":[[k,v],...]}.
// encode: JSON -> wrapper, regenerating the python literals and re-using the layout of the
//         original file when one is supplied (hint).
//
// Losslessness is enforced, not assumed: a field is only expanded if re-printing the expanded
// value reproduces the original text exactly; otherwise it stays an opaque string.  And the
// whole file is only treated as a Potato save if encode(decode(file)) == file.
#include "savefmt.h"
#include <cctype>
#include <cstring>

namespace savefmt {
namespace {

// ============================================================ JSON value model
struct J {
  enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
  bool b = false;
  std::string s;  // Num token / Str (UTF-8)
  std::vector<J> a;
  std::vector<std::pair<std::string, J>> o;
};

void appendUtf8(std::string &out, uint32_t c) {
  if (c < 0x80) out.push_back(char(c));
  else if (c < 0x800) { out.push_back(char(0xC0 | (c >> 6))); out.push_back(char(0x80 | (c & 63))); }
  else if (c < 0x10000) { out.push_back(char(0xE0 | (c >> 12))); out.push_back(char(0x80 | ((c >> 6) & 63))); out.push_back(char(0x80 | (c & 63))); }
  else { out.push_back(char(0xF0 | (c >> 18))); out.push_back(char(0x80 | ((c >> 12) & 63))); out.push_back(char(0x80 | ((c >> 6) & 63))); out.push_back(char(0x80 | (c & 63))); }
}

// Decodes one UTF-8 code point; returns false on malformed input.
bool nextUtf8(const std::string &s, size_t &i, uint32_t &cp) {
  uint8_t c = uint8_t(s[i]);
  int extra;
  if (c < 0x80) { cp = c; i++; return true; }
  else if ((c >> 5) == 6) { cp = c & 0x1F; extra = 1; }
  else if ((c >> 4) == 14) { cp = c & 0x0F; extra = 2; }
  else if ((c >> 3) == 30) { cp = c & 0x07; extra = 3; }
  else return false;
  if (i + extra >= s.size()) return false;
  for (int k = 1; k <= extra; k++) {
    uint8_t d = uint8_t(s[i + k]);
    if ((d & 0xC0) != 0x80) return false;
    cp = (cp << 6) | (d & 0x3F);
  }
  i += extra + 1;
  return cp <= 0x10FFFF && !(cp >= 0xD800 && cp < 0xE000);
}

struct JsonParser {
  const std::string &s;
  size_t i = 0;
  explicit JsonParser(const std::string &str) : s(str) {}
  void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++; }
  bool hex4(uint32_t &v) {
    if (i + 4 > s.size()) return false;
    v = 0;
    for (int k = 0; k < 4; k++) {
      char h = s[i + k]; v <<= 4;
      if (h >= '0' && h <= '9') v |= h - '0'; else if (h >= 'a' && h <= 'f') v |= h - 'a' + 10;
      else if (h >= 'A' && h <= 'F') v |= h - 'A' + 10; else return false;
    }
    i += 4; return true;
  }
  bool str(std::string &out) {
    out.clear();
    if (i >= s.size() || s[i] != '"') return false;
    i++;
    while (i < s.size()) {
      uint8_t c = uint8_t(s[i++]);
      if (c == '"') return true;
      if (c < 0x20) return false;
      if (c != '\\') { out.push_back(char(c)); continue; }
      if (i >= s.size()) return false;
      char e = s[i++];
      switch (e) {
        case '"': case '\\': case '/': out.push_back(e); break;
        case 'b': out.push_back('\b'); break; case 'f': out.push_back('\f'); break;
        case 'n': out.push_back('\n'); break; case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'u': {
          uint32_t v;
          if (!hex4(v)) return false;
          if (v >= 0xD800 && v < 0xDC00) {
            uint32_t lo;
            if (i + 2 > s.size() || s[i] != '\\' || s[i + 1] != 'u') return false;
            i += 2;
            if (!hex4(lo) || lo < 0xDC00 || lo >= 0xE000) return false;
            v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00);
          } else if (v >= 0xDC00 && v < 0xE000) return false;
          appendUtf8(out, v);
          break;
        }
        default: return false;
      }
    }
    return false;
  }
  bool num(J &v) {
    size_t st = i;
    if (i < s.size() && s[i] == '-') i++;
    size_t d = i;
    while (i < s.size() && isdigit(uint8_t(s[i]))) i++;
    if (i == d) return false;
    if (i < s.size() && s[i] == '.') { i++; size_t f = i; while (i < s.size() && isdigit(uint8_t(s[i]))) i++; if (i == f) return false; }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
      i++; if (i < s.size() && (s[i] == '+' || s[i] == '-')) i++;
      size_t f = i; while (i < s.size() && isdigit(uint8_t(s[i]))) i++; if (i == f) return false;
    }
    v.t = J::Num; v.s = s.substr(st, i - st);
    return true;
  }
  bool lit(const char *w) { size_t n = strlen(w); if (s.compare(i, n, w) == 0) { i += n; return true; } return false; }
  bool value(J &v, int depth = 0) {
    if (depth > 200) return false;
    ws();
    if (i >= s.size()) return false;
    char c = s[i];
    if (c == '{') {
      i++; v.t = J::Obj; ws();
      if (i < s.size() && s[i] == '}') { i++; return true; }
      for (;;) {
        ws(); std::string k; J x;
        if (!str(k)) return false;
        ws(); if (i >= s.size() || s[i++] != ':') return false;
        if (!value(x, depth + 1)) return false;
        v.o.emplace_back(std::move(k), std::move(x));
        ws(); if (i >= s.size()) return false;
        if (s[i] == ',') { i++; continue; }
        if (s[i] == '}') { i++; return true; }
        return false;
      }
    }
    if (c == '[') {
      i++; v.t = J::Arr; ws();
      if (i < s.size() && s[i] == ']') { i++; return true; }
      for (;;) {
        J x; if (!value(x, depth + 1)) return false;
        v.a.push_back(std::move(x));
        ws(); if (i >= s.size()) return false;
        if (s[i] == ',') { i++; continue; }
        if (s[i] == ']') { i++; return true; }
        return false;
      }
    }
    if (c == '"') { v.t = J::Str; return str(v.s); }
    if (c == 't') { v.t = J::Bool; v.b = true; return lit("true"); }
    if (c == 'f') { v.t = J::Bool; v.b = false; return lit("false"); }
    if (c == 'n') { v.t = J::Null; return lit("null"); }
    return num(v);
  }
};

bool parseJson(const std::string &text, J &out) {
  JsonParser p(text);
  if (!p.value(out)) return false;
  p.ws();
  return p.i == text.size();
}

// JavaScript JSON.stringify string escaping.
void jsonStr(const std::string &s, std::string &out) {
  static const char *hex = "0123456789abcdef";
  out.push_back('"');
  for (uint8_t c : s) {
    switch (c) {
      case '"': out += "\\\""; break; case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break; case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break; case '\r': out += "\\r"; break; case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) { out += "\\u00"; out.push_back(hex[c >> 4]); out.push_back(hex[c & 15]); }
        else out.push_back(char(c));
    }
  }
  out.push_back('"');
}

bool scalar(const J &v) { return v.t != J::Arr && v.t != J::Obj; }

void pretty(const J &v, int ind, std::string &out) {
  auto pad = [&](int n) { out.append(size_t(n), ' '); };
  switch (v.t) {
    case J::Null: out += "null"; break;
    case J::Bool: out += v.b ? "true" : "false"; break;
    case J::Num: out += v.s; break;
    case J::Str: jsonStr(v.s, out); break;
    case J::Arr: {
      if (v.a.empty()) { out += "[]"; break; }
      bool allScalar = true; size_t len = 0;
      for (auto &x : v.a) { if (!scalar(x)) allScalar = false; len += x.s.size() + 4; }
      if (allScalar && len <= 100) {
        out += "[";
        for (size_t k = 0; k < v.a.size(); k++) { if (k) out += ", "; pretty(v.a[k], ind, out); }
        out += "]"; break;
      }
      out += "[\n";
      for (size_t k = 0; k < v.a.size(); k++) { pad(ind + 2); pretty(v.a[k], ind + 2, out); out += k + 1 < v.a.size() ? ",\n" : "\n"; }
      pad(ind); out += "]"; break;
    }
    case J::Obj: {
      if (v.o.empty()) { out += "{}"; break; }
      out += "{\n";
      for (size_t k = 0; k < v.o.size(); k++) {
        pad(ind + 2); jsonStr(v.o[k].first, out); out += ": "; pretty(v.o[k].second, ind + 2, out);
        out += k + 1 < v.o.size() ? ",\n" : "\n";
      }
      pad(ind); out += "}"; break;
    }
  }
}

// ======================================================== python literal <-> J
bool isPrintable(uint32_t c) {  // approximation of Python's str.isprintable()
  if (c < 0x20 || (c >= 0x7F && c <= 0xA0) || c == 0xAD) return false;
  if (c >= 0x600 && c <= 0x605) return false;
  if (c == 0x61C || c == 0x6DD || c == 0x70F || c == 0x1680 || c == 0x180E) return false;
  if (c >= 0x2000 && c <= 0x200F) return false;
  if (c >= 0x2028 && c <= 0x202F) return false;
  if (c >= 0x205F && c <= 0x206F) return false;
  if (c == 0x3000 || c == 0xFEFF) return false;
  if (c >= 0xD800 && c <= 0xF8FF) return false;
  if (c >= 0xFFF0 && c <= 0xFFFF) return false;
  if (c >= 0xF0000) return false;
  if (c == 0xE0001 || (c >= 0xE0020 && c <= 0xE007F)) return false;
  return true;
}

bool pyRepr(const std::string &s, std::string &out) {
  static const char *hex = "0123456789abcdef";
  bool hasS = s.find('\'') != std::string::npos, hasD = s.find('"') != std::string::npos;
  char q = (hasS && !hasD) ? '"' : '\'';
  out.push_back(q);
  for (size_t i = 0; i < s.size();) {
    uint32_t c;
    if (!nextUtf8(s, i, c)) return false;
    if (c == uint32_t(uint8_t(q)) || c == '\\') { out.push_back('\\'); out.push_back(char(c)); }
    else if (c == '\t') out += "\\t";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c < 0x7F && c >= 0x20) out.push_back(char(c));
    else if (c >= 0x80 && isPrintable(c)) appendUtf8(out, c);
    else {
      int digits = c <= 0xFF ? 2 : c <= 0xFFFF ? 4 : 8;
      out.push_back('\\'); out.push_back(digits == 2 ? 'x' : digits == 4 ? 'u' : 'U');
      for (int k = digits - 1; k >= 0; k--) out.push_back(hex[(c >> (4 * k)) & 15]);
    }
  }
  out.push_back(q);
  return true;
}

struct PyParser {
  const std::string &s;
  size_t i = 0;
  explicit PyParser(const std::string &str) : s(str) {}
  void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++; }
  static J tagged(const char *tag, J arr) { J o; o.t = J::Obj; o.o.emplace_back(tag, std::move(arr)); return o; }
  bool strLit(std::string &out) {
    char q = s[i++];
    while (i < s.size()) {
      uint8_t c = uint8_t(s[i++]);
      if (c == uint8_t(q)) return true;
      if (c == '\n') return false;
      if (c != '\\') { out.push_back(char(c)); continue; }
      if (i >= s.size()) return false;
      char e = s[i++];
      auto hexn = [&](int n, uint32_t &v) {
        if (i + n > s.size()) return false;
        v = 0;
        for (int k = 0; k < n; k++) {
          char h = s[i + k]; v <<= 4;
          if (h >= '0' && h <= '9') v |= h - '0'; else if (h >= 'a' && h <= 'f') v |= h - 'a' + 10;
          else if (h >= 'A' && h <= 'F') v |= h - 'A' + 10; else return false;
        }
        i += n; return true;
      };
      uint32_t v;
      switch (e) {
        case '\\': case '\'': case '"': out.push_back(e); break;
        case 'n': out.push_back('\n'); break; case 'r': out.push_back('\r'); break; case 't': out.push_back('\t'); break;
        case 'a': out.push_back('\a'); break; case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break; case 'v': out.push_back('\v'); break;
        case '\n': break;
        case 'x': if (!hexn(2, v)) return false; appendUtf8(out, v); break;
        case 'u': if (!hexn(4, v) || (v >= 0xD800 && v < 0xE000)) return false; appendUtf8(out, v); break;
        case 'U': if (!hexn(8, v) || v > 0x10FFFF || (v >= 0xD800 && v < 0xE000)) return false; appendUtf8(out, v); break;
        default:
          if (e >= '0' && e <= '7') {
            v = uint32_t(e - '0');
            for (int k = 0; k < 2 && i < s.size() && s[i] >= '0' && s[i] <= '7'; k++) v = v * 8 + uint32_t(s[i++] - '0');
            appendUtf8(out, v);
          } else return false;  // keep it simple: unusual escapes => leave field opaque
      }
    }
    return false;
  }
  bool number(J &v) {
    size_t st = i;
    if (s[i] == '-') i++;
    size_t d = i;
    while (i < s.size() && isdigit(uint8_t(s[i]))) i++;
    if (i == d) return false;
    if (i < s.size() && s[i] == '.') { i++; while (i < s.size() && isdigit(uint8_t(s[i]))) i++; }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
      i++; if (i < s.size() && (s[i] == '+' || s[i] == '-')) i++;
      size_t f = i; while (i < s.size() && isdigit(uint8_t(s[i]))) i++; if (i == f) return false;
    }
    v.t = J::Num; v.s = s.substr(st, i - st);
    return true;
  }
  bool value(J &v, int depth = 0) {
    if (depth > 200) return false;
    ws();
    if (i >= s.size()) return false;
    char c = s[i];
    if (c == '\'' || c == '"') { v.t = J::Str; return strLit(v.s); }
    if (c == '-' || isdigit(uint8_t(c))) return number(v);
    if (c == '[') {
      i++; v.t = J::Arr; ws();
      if (i < s.size() && s[i] == ']') { i++; return true; }
      for (;;) {
        J x; if (!value(x, depth + 1)) return false;
        v.a.push_back(std::move(x)); ws();
        if (i >= s.size()) return false;
        if (s[i] == ',') { i++; continue; }
        if (s[i] == ']') { i++; return true; }
        return false;
      }
    }
    if (c == '(') {
      i++; ws();
      J arr; arr.t = J::Arr;
      if (i < s.size() && s[i] == ')') { i++; v = tagged("__tuple__", std::move(arr)); return true; }
      bool comma = false;
      for (;;) {
        J x; if (!value(x, depth + 1)) return false;
        arr.a.push_back(std::move(x)); ws();
        if (i >= s.size()) return false;
        if (s[i] == ',') { i++; comma = true; ws(); if (i < s.size() && s[i] == ')') { i++; break; } continue; }
        if (s[i] == ')') { i++; break; }
        return false;
      }
      if (!comma) return false;
      v = tagged("__tuple__", std::move(arr)); return true;
    }
    if (c == '{') {
      i++; ws();
      if (i < s.size() && s[i] == '}') { i++; v.t = J::Obj; return true; }
      std::vector<J> keys, vals, elems;
      bool isDict = false, first = true;
      for (;;) {
        J k; if (!value(k, depth + 1)) return false;
        ws();
        if (first) { isDict = (i < s.size() && s[i] == ':'); first = false; }
        if (isDict) {
          if (i >= s.size() || s[i++] != ':') return false;
          J x; if (!value(x, depth + 1)) return false;
          keys.push_back(std::move(k)); vals.push_back(std::move(x));
        } else elems.push_back(std::move(k));
        ws(); if (i >= s.size()) return false;
        if (s[i] == ',') { i++; continue; }
        if (s[i] == '}') { i++; break; }
        return false;
      }
      if (!isDict) { J arr; arr.t = J::Arr; arr.a = std::move(elems); v = tagged("__set__", std::move(arr)); return true; }
      bool allStr = true;
      for (auto &k : keys) if (k.t != J::Str) allStr = false;
      if (allStr) {
        v.t = J::Obj;
        for (size_t k = 0; k < keys.size(); k++) v.o.emplace_back(std::move(keys[k].s), std::move(vals[k]));
      } else {
        J arr; arr.t = J::Arr;
        for (size_t k = 0; k < keys.size(); k++) { J pr; pr.t = J::Arr; pr.a.push_back(std::move(keys[k])); pr.a.push_back(std::move(vals[k])); arr.a.push_back(std::move(pr)); }
        v = tagged("__dict__", std::move(arr));
      }
      return true;
    }
    if (s.compare(i, 4, "True") == 0) { i += 4; v.t = J::Bool; v.b = true; return true; }
    if (s.compare(i, 5, "False") == 0) { i += 5; v.t = J::Bool; v.b = false; return true; }
    if (s.compare(i, 4, "None") == 0) { i += 4; v.t = J::Null; return true; }
    if (s.compare(i, 5, "set()") == 0) { i += 5; J arr; arr.t = J::Arr; v = tagged("__set__", std::move(arr)); return true; }
    return false;
  }
};

bool validNumberToken(const std::string &t) {
  J v; JsonParser p(t);
  return p.num(v) && p.i == t.size();
}

bool jToPy(const J &v, std::string &out, int depth = 0) {
  if (depth > 200) return false;
  switch (v.t) {
    case J::Null: out += "None"; return true;
    case J::Bool: out += v.b ? "True" : "False"; return true;
    case J::Num: if (!validNumberToken(v.s)) return false; out += v.s; return true;
    case J::Str: return pyRepr(v.s, out);
    case J::Arr: {
      out += "[";
      for (size_t k = 0; k < v.a.size(); k++) { if (k) out += ", "; if (!jToPy(v.a[k], out, depth + 1)) return false; }
      out += "]"; return true;
    }
    case J::Obj: {
      if (v.o.size() == 1 && v.o[0].second.t == J::Arr) {
        const std::string &tag = v.o[0].first; const auto &el = v.o[0].second.a;
        if (tag == "__set__") {
          if (el.empty()) { out += "set()"; return true; }
          out += "{";
          for (size_t k = 0; k < el.size(); k++) { if (k) out += ", "; if (!jToPy(el[k], out, depth + 1)) return false; }
          out += "}"; return true;
        }
        if (tag == "__tuple__") {
          out += "(";
          for (size_t k = 0; k < el.size(); k++) { if (k) out += ", "; if (!jToPy(el[k], out, depth + 1)) return false; }
          if (el.size() == 1) out += ",";
          out += ")"; return true;
        }
        if (tag == "__dict__") {
          out += "{";
          for (size_t k = 0; k < el.size(); k++) {
            if (el[k].t != J::Arr || el[k].a.size() != 2) return false;
            if (k) out += ", ";
            if (!jToPy(el[k].a[0], out, depth + 1)) return false;
            out += ": ";
            if (!jToPy(el[k].a[1], out, depth + 1)) return false;
          }
          out += "}"; return true;
        }
      }
      out += "{";
      for (size_t k = 0; k < v.o.size(); k++) {
        if (k) out += ", ";
        if (!pyRepr(v.o[k].first, out)) return false;
        out += ": ";
        if (!jToPy(v.o[k].second, out, depth + 1)) return false;
      }
      out += "}"; return true;
    }
  }
  return false;
}

// Expand a string field iff it is a python literal that re-prints identically.
bool expandField(const std::string &text, J &out) {
  size_t k = 0;
  while (k < text.size() && (text[k] == ' ' || text[k] == '\n' || text[k] == '\t')) k++;
  if (k >= text.size() || (text[k] != '{' && text[k] != '[' && text[k] != '(')) return false;
  PyParser p(text);
  J v;
  if (!p.value(v)) return false;
  p.ws();
  if (p.i != text.size()) return false;
  std::string back;
  if (!jToPy(v, back) || back != text) return false;
  out = std::move(v);
  return true;
}

// ================================================================ wrapper layout
struct Layout { bool brace = true; std::string nl = "\n"; std::string indent = "  "; bool trailNl = false; };

bool detectLayout(const Bytes &raw, Layout &L) {
  std::string s(raw.begin(), raw.end());
  size_t k = 0;
  L.brace = !s.empty() && s[0] == '{';
  if (L.brace) k = 1;
  if (s.compare(k, 2, "\r\n") == 0) { L.nl = "\r\n"; k += 2; }
  else if (k < s.size() && s[k] == '\n') { L.nl = "\n"; k += 1; }
  else return false;
  size_t e = k;
  while (e < s.size() && (s[e] == ' ' || s[e] == '\t')) e++;
  if (e >= s.size() || s[e] != '"') return false;
  L.indent = s.substr(k, e - k);
  L.trailNl = s.size() >= L.nl.size() && s.compare(s.size() - L.nl.size(), L.nl.size(), L.nl) == 0;
  return true;
}

bool emitWrapper(const J &root, const Layout &L, std::string &out) {
  if (root.t != J::Obj || root.o.empty()) return false;
  out.clear();
  if (L.brace) out += "{";
  out += L.nl;
  for (size_t k = 0; k < root.o.size(); k++) {
    const J &v = root.o[k].second;
    out += L.indent; jsonStr(root.o[k].first, out); out += ": ";
    switch (v.t) {
      case J::Str: jsonStr(v.s, out); break;
      case J::Num: out += v.s; break;
      case J::Bool: out += v.b ? "true" : "false"; break;
      case J::Null: out += "null"; break;
      default: return false;
    }
    if (k + 1 < root.o.size()) out += ",";
    out += L.nl;
  }
  out += "}";
  if (L.trailNl) out += L.nl;
  return true;
}

// J (with expanded fields) -> wrapper J (python text in strings) -> bytes
bool encodeWrapper(const J &expanded, const Layout &L, Bytes &raw) {
  if (expanded.t != J::Obj) return false;
  J w; w.t = J::Obj;
  for (auto &kv : expanded.o) {
    J v;
    if (kv.second.t == J::Arr || kv.second.t == J::Obj) {
      std::string py;
      if (!jToPy(kv.second, py)) return false;
      v.t = J::Str; v.s = std::move(py);
    } else v = kv.second;
    w.o.emplace_back(kv.first, std::move(v));
  }
  std::string out;
  if (!emitWrapper(w, L, out)) return false;
  raw.assign(out.begin(), out.end());
  return true;
}

}  // namespace

bool potatoDecode(const Bytes &raw, Bytes &json) {
  Layout L;
  if (!detectLayout(raw, L)) return false;
  std::string txt(raw.begin(), raw.end());
  if (!L.brace) txt = "{" + txt;
  J root;
  if (!parseJson(txt, root) || root.t != J::Obj) return false;
  int expanded = 0;
  for (auto &kv : root.o) {
    if (kv.second.t == J::Arr || kv.second.t == J::Obj) return false;
    if (kv.second.t == J::Str) { J e; if (expandField(kv.second.s, e)) { kv.second = std::move(e); expanded++; } }
  }
  if (!expanded) return false;
  Bytes check;
  if (!encodeWrapper(root, L, check) || check != raw) return false;  // must be lossless
  std::string out;
  pretty(root, 0, out);
  out += "\n";
  json.assign(out.begin(), out.end());
  return true;
}

bool potatoEncode(const Bytes &json, const Bytes *hint, Bytes &raw) {
  std::string txt(json.begin(), json.end());
  size_t k = (txt.size() >= 3 && uint8_t(txt[0]) == 0xEF && uint8_t(txt[1]) == 0xBB && uint8_t(txt[2]) == 0xBF) ? 3 : 0;
  J root;
  if (!parseJson(txt.substr(k), root)) return false;
  Layout L;
  if (hint) detectLayout(*hint, L);
  return encodeWrapper(root, L, raw);
}

}  // namespace savefmt
