#include "MarshalJson.h"
#include "RpgCrypto.h"
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>

namespace RpgMakerPlugin {

namespace {

struct Fail : std::runtime_error {
    using std::runtime_error::runtime_error;
};
[[noreturn]] void fail(const std::string& m) { throw Fail(m); }

// ---------------------------------------------------------------------------
// Marshal object model
// ---------------------------------------------------------------------------
enum class K {
    Nil, True, False, Fixnum, Bignum, Float, String, Regexp, Symbol,
    Array, Hash, Object, Struct, UserDef, UserMarshal, ClassRef, Link
};

struct Node;
using NP = std::unique_ptr<Node>;

struct Node {
    K k = K::Nil;
    int64_t i = 0;               // fixnum value / link target / regexp options / class-ref tag byte
    bool neg = false;            // bignum sign
    std::string s;               // symbol name, float text, string/regexp/userdef bytes, bignum magnitude (LE), class name
    std::string cls;             // class name (Object/Struct/UserDef/UserMarshal)
    std::vector<NP> a;           // array items; hash k0,v0,k1,v1,...; object/struct values; usermarshal data
    std::vector<std::string> names; // object ivar names / struct member names
    NP def;                      // hash default value ('}')
    std::vector<std::pair<std::string, NP>> ivars; // 'I' wrapper instance variables
    int symEnc = -1;             // symbol with 'I' wrapper: -1 none, 0 E=false, 1 E=true
    int id = -1;                 // object-table index (reader) or JSON $id (importer)
    bool referenced = false;
    int zlibMode = 0;            // exporter only: 1 = zlib stream inflating to UTF-8 text, 2 = to other bytes
    std::string inflated;
};

NP MakeNode(K k) {
    NP n(new Node());
    n->k = k;
    return n;
}

// ---------------------------------------------------------------------------
// Marshal reader (mirrors MRI's r_object registration order)
// ---------------------------------------------------------------------------
struct Reader {
    const uint8_t* p;
    size_t n;
    size_t pos = 0;
    int depth = 0;
    std::vector<std::string> syms;
    std::vector<Node*> table;

    uint8_t byte() {
        if (pos >= n) fail("unexpected end of data");
        return p[pos++];
    }
    int64_t rlong() {
        int c = static_cast<int8_t>(byte());
        if (c == 0) return 0;
        if (c > 0) {
            if (c > 4) return c - 5;
            int64_t x = 0;
            for (int i = 0; i < c; ++i) x |= static_cast<int64_t>(byte()) << (8 * i);
            return x;
        }
        if (c < -4) return c + 5;
        c = -c;
        int64_t x = -1;
        for (int i = 0; i < c; ++i) {
            x &= ~(static_cast<int64_t>(0xFF) << (8 * i));
            x |= static_cast<int64_t>(byte()) << (8 * i);
        }
        return x;
    }
    std::string bytes(int64_t len) {
        if (len < 0 || static_cast<uint64_t>(len) > n - pos) fail("bad length");
        std::string r(reinterpret_cast<const char*>(p + pos), static_cast<size_t>(len));
        pos += static_cast<size_t>(len);
        return r;
    }
    size_t count() {
        int64_t c = rlong();
        if (c < 0 || static_cast<uint64_t>(c) > n - pos) fail("bad element count");
        return static_cast<size_t>(c);
    }
    std::string sym() {
        uint8_t t = byte();
        if (t == ':') {
            std::string s = bytes(rlong());
            syms.push_back(s);
            return s;
        }
        if (t == ';') {
            int64_t idx = rlong();
            if (idx < 0 || static_cast<size_t>(idx) >= syms.size()) fail("bad symbol link");
            return syms[static_cast<size_t>(idx)];
        }
        fail("symbol expected");
    }
    void reg(Node* x) {
        x->id = static_cast<int>(table.size());
        table.push_back(x);
    }

    NP parse() {
        if (++depth > 1500) fail("nesting too deep");
        struct Guard { int& d; ~Guard() { --d; } } guard{depth};
        uint8_t t = byte();
        switch (t) {
            case '0': return MakeNode(K::Nil);
            case 'T': return MakeNode(K::True);
            case 'F': return MakeNode(K::False);
            case 'i': { NP x = MakeNode(K::Fixnum); x->i = rlong(); return x; }
            case 'l': {
                NP x = MakeNode(K::Bignum);
                uint8_t sg = byte();
                if (sg != '+' && sg != '-') fail("bad bignum sign");
                x->neg = (sg == '-');
                int64_t len = rlong();
                if (len < 0 || static_cast<uint64_t>(len) > (n - pos) / 2) fail("bad bignum length");
                x->s = bytes(len * 2);
                reg(x.get());
                return x;
            }
            case 'f': { NP x = MakeNode(K::Float); x->s = bytes(rlong()); reg(x.get()); return x; }
            case '"': { NP x = MakeNode(K::String); x->s = bytes(rlong()); reg(x.get()); return x; }
            case '/': {
                NP x = MakeNode(K::Regexp);
                x->s = bytes(rlong());
                x->i = byte();
                reg(x.get());
                return x;
            }
            case ':': {
                NP x = MakeNode(K::Symbol);
                x->s = bytes(rlong());
                syms.push_back(x->s);
                return x;
            }
            case ';': {
                NP x = MakeNode(K::Symbol);
                int64_t idx = rlong();
                if (idx < 0 || static_cast<size_t>(idx) >= syms.size()) fail("bad symbol link");
                x->s = syms[static_cast<size_t>(idx)];
                return x;
            }
            case '[': {
                NP x = MakeNode(K::Array);
                size_t c = count();
                reg(x.get());
                for (size_t k = 0; k < c; ++k) x->a.push_back(parse());
                return x;
            }
            case '{':
            case '}': {
                NP x = MakeNode(K::Hash);
                size_t c = count();
                reg(x.get());
                for (size_t k = 0; k < c; ++k) {
                    x->a.push_back(parse());
                    x->a.push_back(parse());
                }
                if (t == '}') x->def = parse();
                return x;
            }
            case 'o': {
                NP x = MakeNode(K::Object);
                x->cls = sym();
                size_t c = count();
                reg(x.get());
                for (size_t k = 0; k < c; ++k) {
                    x->names.push_back(sym());
                    x->a.push_back(parse());
                }
                return x;
            }
            case 'S': {
                NP x = MakeNode(K::Struct);
                x->cls = sym();
                size_t c = count();
                reg(x.get());
                for (size_t k = 0; k < c; ++k) {
                    x->names.push_back(sym());
                    x->a.push_back(parse());
                }
                return x;
            }
            case 'u': {
                NP x = MakeNode(K::UserDef);
                x->cls = sym();
                x->s = bytes(rlong());
                reg(x.get());
                return x;
            }
            case 'U': {
                NP x = MakeNode(K::UserMarshal);
                x->cls = sym();
                reg(x.get());
                x->a.push_back(parse());
                return x;
            }
            case 'c':
            case 'm':
            case 'M': {
                NP x = MakeNode(K::ClassRef);
                x->i = t;
                x->s = bytes(rlong());
                reg(x.get());
                return x;
            }
            case '@': {
                NP x = MakeNode(K::Link);
                x->i = rlong();
                if (x->i < 0 || static_cast<size_t>(x->i) >= table.size()) fail("bad object link");
                table[static_cast<size_t>(x->i)]->referenced = true;
                return x;
            }
            case 'I': {
                if (pos < n && p[pos] == ':') {
                    ++pos;
                    NP x = MakeNode(K::Symbol);
                    x->s = bytes(rlong());
                    syms.push_back(x->s);
                    if (count() != 1) fail("unsupported symbol ivars");
                    std::string nm = sym();
                    NP v = parse();
                    if (nm != "E" || (v->k != K::True && v->k != K::False)) fail("unsupported symbol ivars");
                    x->symEnc = (v->k == K::True) ? 1 : 0;
                    return x;
                }
                NP inner = parse();
                if (inner->k == K::Link) fail("ivars on a link");
                size_t c = count();
                for (size_t k = 0; k < c; ++k) {
                    std::string nm = sym();
                    NP v = parse();
                    inner->ivars.emplace_back(std::move(nm), std::move(v));
                }
                return inner;
            }
            default:
                fail(std::string("unsupported marshal type byte '") + static_cast<char>(t) + "'");
        }
    }
};

// ---------------------------------------------------------------------------
// Marshal writer (mirrors MRI's w_object)
// ---------------------------------------------------------------------------
struct Writer {
    std::string out;
    std::map<std::string, int> syms;
    std::map<int, int> idMap; // JSON $id -> object table index
    int objCount = 0;
    int depth = 0;

    void wbyte(uint8_t b) { out.push_back(static_cast<char>(b)); }
    void wlong(int64_t x) {
        if (x == 0) { wbyte(0); return; }
        if (x > 0 && x < 123) { wbyte(static_cast<uint8_t>(x + 5)); return; }
        if (x < 0 && x > -124) { wbyte(static_cast<uint8_t>((x - 5) & 0xFF)); return; }
        uint8_t buf[9];
        int i;
        for (i = 1; i < 9; ++i) {
            buf[i] = static_cast<uint8_t>(x & 0xFF);
            x >>= 8; // arithmetic shift
            if (x == 0) { buf[0] = static_cast<uint8_t>(i); break; }
            if (x == -1) { buf[0] = static_cast<uint8_t>(-i); break; }
        }
        for (int k = 0; k <= i && k < 9; ++k) wbyte(buf[k]);
    }
    void wbytes(const std::string& s) {
        wlong(static_cast<int64_t>(s.size()));
        out.append(s);
    }
    void wsym(const std::string& s) {
        auto it = syms.find(s);
        if (it != syms.end()) {
            wbyte(';');
            wlong(it->second);
            return;
        }
        int idx = static_cast<int>(syms.size());
        syms[s] = idx;
        wbyte(':');
        wbytes(s);
    }
    void reg(const Node& x) {
        if (x.id >= 0) idMap[x.id] = objCount;
        ++objCount;
    }

    void write(const Node& x) {
        if (++depth > 1500) fail("nesting too deep");
        struct Guard { int& d; ~Guard() { --d; } } guard{depth};

        if (x.k == K::Link) {
            auto it = idMap.find(static_cast<int>(x.i));
            if (it == idMap.end()) fail("$ref " + std::to_string(x.i) + " has no earlier matching $id");
            wbyte('@');
            wlong(it->second);
            return;
        }
        if (x.k == K::Symbol) {
            auto seen = syms.find(x.s);
            if (seen != syms.end()) {
                wbyte(';');
                wlong(seen->second);
                return;
            }
            if (x.symEnc >= 0) {
                wbyte('I');
                wbyte(':');
                syms[x.s] = static_cast<int>(syms.size()); // allocated before the ivar (as MRI does)
                wbytes(x.s);
                wlong(1);
                wsym("E");
                wbyte(x.symEnc ? 'T' : 'F');
            } else {
                wsym(x.s);
            }
            return;
        }
        const bool hasIv = !x.ivars.empty();
        if (hasIv) wbyte('I');
        switch (x.k) {
            case K::Nil: wbyte('0'); break;
            case K::True: wbyte('T'); break;
            case K::False: wbyte('F'); break;
            case K::Fixnum: wbyte('i'); wlong(x.i); break;
            case K::Bignum:
                reg(x);
                wbyte('l');
                wbyte(x.neg ? '-' : '+');
                wlong(static_cast<int64_t>(x.s.size() / 2));
                out.append(x.s);
                break;
            case K::Float: reg(x); wbyte('f'); wbytes(x.s); break;
            case K::String: reg(x); wbyte('"'); wbytes(x.s); break;
            case K::Regexp: reg(x); wbyte('/'); wbytes(x.s); wbyte(static_cast<uint8_t>(x.i)); break;
            case K::Array:
                reg(x);
                wbyte('[');
                wlong(static_cast<int64_t>(x.a.size()));
                for (const auto& e : x.a) write(*e);
                break;
            case K::Hash:
                reg(x);
                wbyte(x.def ? '}' : '{');
                wlong(static_cast<int64_t>(x.a.size() / 2));
                for (const auto& e : x.a) write(*e);
                if (x.def) write(*x.def);
                break;
            case K::Object:
            case K::Struct:
                wbyte(x.k == K::Object ? 'o' : 'S');
                wsym(x.cls);
                reg(x);
                wlong(static_cast<int64_t>(x.a.size()));
                for (size_t k = 0; k < x.a.size(); ++k) {
                    wsym(x.names[k]);
                    write(*x.a[k]);
                }
                break;
            case K::UserDef:
                wbyte('u');
                wsym(x.cls);
                wbytes(x.s);
                reg(x);
                break;
            case K::UserMarshal:
                wbyte('U');
                wsym(x.cls);
                reg(x);
                write(*x.a.at(0));
                break;
            case K::ClassRef:
                reg(x);
                wbyte(static_cast<uint8_t>(x.i));
                wbytes(x.s);
                break;
            default:
                fail("internal: unexpected node kind");
        }
        if (hasIv) {
            wlong(static_cast<int64_t>(x.ivars.size()));
            for (const auto& iv : x.ivars) {
                wsym(iv.first);
                write(*iv.second);
            }
        }
    }
};

// ---------------------------------------------------------------------------
// JSON model, parser, printer
// ---------------------------------------------------------------------------
struct JV {
    enum T { Null, Bool, Num, Str, Arr, Obj };
    T t = Null;
    bool b = false;
    std::string s; // string content, or number lexeme
    std::vector<JV> a;
    std::vector<std::pair<std::string, JV>> o;

    static JV null() { return JV(); }
    static JV boolean(bool v) { JV j; j.t = Bool; j.b = v; return j; }
    static JV num(std::string lex) { JV j; j.t = Num; j.s = std::move(lex); return j; }
    static JV str(std::string v) { JV j; j.t = Str; j.s = std::move(v); return j; }
    static JV arr() { JV j; j.t = Arr; return j; }
    static JV obj() { JV j; j.t = Obj; return j; }
    void put(std::string k, JV v) { o.emplace_back(std::move(k), std::move(v)); }
    const JV* find(const char* k) const {
        for (const auto& kv : o) if (kv.first == k) return &kv.second;
        return nullptr;
    }
};

bool ValidUtf8(const std::string& s) {
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        int extra;
        uint32_t cp;
        if (c < 0x80) { ++i; continue; }
        else if ((c & 0xE0) == 0xC0) { extra = 1; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { extra = 2; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { extra = 3; cp = c & 0x07; }
        else return false;
        if (i + extra >= n) return false;
        for (int k = 1; k <= extra; ++k) {
            unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3F);
        }
        if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000)) return false;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        i += extra + 1;
    }
    return true;
}

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out.push_back(static_cast<char>(cp));
    else if (cp < 0x800) { out.push_back(static_cast<char>(0xC0 | (cp >> 6))); out.push_back(static_cast<char>(0x80 | (cp & 0x3F))); }
    else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string B64Encode(const std::string& in) {
    std::string out;
    size_t i = 0;
    while (i + 2 < in.size()) {
        uint32_t v = (static_cast<uint8_t>(in[i]) << 16) | (static_cast<uint8_t>(in[i + 1]) << 8) | static_cast<uint8_t>(in[i + 2]);
        out += kB64[(v >> 18) & 63]; out += kB64[(v >> 12) & 63]; out += kB64[(v >> 6) & 63]; out += kB64[v & 63];
        i += 3;
    }
    if (i + 1 == in.size()) {
        uint32_t v = static_cast<uint8_t>(in[i]) << 16;
        out += kB64[(v >> 18) & 63]; out += kB64[(v >> 12) & 63]; out += "==";
    } else if (i + 2 == in.size()) {
        uint32_t v = (static_cast<uint8_t>(in[i]) << 16) | (static_cast<uint8_t>(in[i + 1]) << 8);
        out += kB64[(v >> 18) & 63]; out += kB64[(v >> 12) & 63]; out += kB64[(v >> 6) & 63]; out += '=';
    }
    return out;
}

std::string B64Decode(const std::string& in) {
    std::string out;
    uint32_t acc = 0;
    int bits = 0;
    for (char c : in) {
        if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        const char* q = std::strchr(kB64, c);
        if (!q || c == '\0') fail("invalid base64");
        acc = (acc << 6) | static_cast<uint32_t>(q - kB64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

void AppendJsonString(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

std::string ScalarText(const JV& v) {
    switch (v.t) {
        case JV::Null: return "null";
        case JV::Bool: return v.b ? "true" : "false";
        case JV::Num: return v.s;
        default: { std::string r; AppendJsonString(r, v.s); return r; }
    }
}

bool IsScalar(const JV& v) { return v.t != JV::Arr && v.t != JV::Obj; }

void Indent(std::string& out, int n) { out.append(static_cast<size_t>(n) * 2, ' '); }

void Dump(const JV& v, int ind, std::string& out) {
    if (IsScalar(v)) { out += ScalarText(v); return; }
    if (v.t == JV::Arr) {
        if (v.a.empty()) { out += "[]"; return; }
        bool allScalar = true;
        for (const auto& e : v.a) if (!IsScalar(e)) { allScalar = false; break; }
        if (allScalar) {
            std::vector<std::string> items;
            size_t total = 0;
            for (const auto& e : v.a) { items.push_back(ScalarText(e)); total += items.back().size() + 2; }
            if (total <= 80) {
                out += "[";
                for (size_t k = 0; k < items.size(); ++k) { if (k) out += ", "; out += items[k]; }
                out += "]";
                return;
            }
            out += "[\n";
            Indent(out, ind + 1);
            size_t col = static_cast<size_t>(ind + 1) * 2;
            for (size_t k = 0; k < items.size(); ++k) {
                if (k) {
                    if (col + items[k].size() + 2 > 110) { out += ",\n"; Indent(out, ind + 1); col = static_cast<size_t>(ind + 1) * 2; }
                    else { out += ", "; col += 2; }
                }
                out += items[k];
                col += items[k].size();
            }
            out += "\n";
            Indent(out, ind);
            out += "]";
            return;
        }
        out += "[\n";
        for (size_t k = 0; k < v.a.size(); ++k) {
            Indent(out, ind + 1);
            Dump(v.a[k], ind + 1, out);
            out += (k + 1 < v.a.size()) ? ",\n" : "\n";
        }
        Indent(out, ind);
        out += "]";
        return;
    }
    // object
    if (v.o.empty()) { out += "{}"; return; }
    bool allScalar = true;
    size_t total = 0;
    for (const auto& kv : v.o) {
        if (!IsScalar(kv.second)) { allScalar = false; break; }
        total += kv.first.size() + ScalarText(kv.second).size() + 6;
    }
    if (allScalar && total <= 80) {
        out += "{";
        for (size_t k = 0; k < v.o.size(); ++k) {
            if (k) out += ", ";
            AppendJsonString(out, v.o[k].first);
            out += ": ";
            out += ScalarText(v.o[k].second);
        }
        out += "}";
        return;
    }
    out += "{\n";
    for (size_t k = 0; k < v.o.size(); ++k) {
        Indent(out, ind + 1);
        AppendJsonString(out, v.o[k].first);
        out += ": ";
        Dump(v.o[k].second, ind + 1, out);
        out += (k + 1 < v.o.size()) ? ",\n" : "\n";
    }
    Indent(out, ind);
    out += "}";
}

struct JParser {
    const std::string& s;
    size_t i = 0;
    int depth = 0;
    explicit JParser(const std::string& str) : s(str) {}

    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
    [[noreturn]] void err(const std::string& m) { fail("JSON error at offset " + std::to_string(i) + ": " + m); }

    uint32_t hex4() {
        if (i + 4 > s.size()) err("bad \\u escape");
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else err("bad \\u escape");
        }
        return v;
    }
    std::string str() {
        ++i; // opening quote
        std::string out;
        while (true) {
            if (i >= s.size()) err("unterminated string");
            char c = s[i++];
            if (c == '"') break;
            if (c != '\\') { out.push_back(c); continue; }
            if (i >= s.size()) err("bad escape");
            char e = s[i++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = hex4();
                    if (cp >= 0xD800 && cp < 0xDC00) {
                        if (i + 2 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                            i += 2;
                            uint32_t lo = hex4();
                            if (lo < 0xDC00 || lo > 0xDFFF) err("bad surrogate pair");
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else err("lone surrogate");
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) err("lone surrogate");
                    AppendUtf8(out, cp);
                    break;
                }
                default: err("bad escape");
            }
        }
        return out;
    }
    JV number() {
        size_t st = i;
        if (i < s.size() && s[i] == '-') ++i;
        if (i >= s.size() || !(s[i] >= '0' && s[i] <= '9')) err("bad number");
        if (s[i] == '0') ++i;
        else while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
        if (i < s.size() && s[i] == '.') {
            ++i;
            if (i >= s.size() || !(s[i] >= '0' && s[i] <= '9')) err("bad number");
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
        }
        if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
            ++i;
            if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
            if (i >= s.size() || !(s[i] >= '0' && s[i] <= '9')) err("bad number");
            while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
        }
        return JV::num(s.substr(st, i - st));
    }
    JV value() {
        if (++depth > 1500) err("nesting too deep");
        struct Guard { int& d; ~Guard() { --d; } } guard{depth};
        ws();
        if (i >= s.size()) err("unexpected end");
        char c = s[i];
        if (c == '{') {
            ++i;
            JV o = JV::obj();
            ws();
            if (i < s.size() && s[i] == '}') { ++i; return o; }
            while (true) {
                ws();
                if (i >= s.size() || s[i] != '"') err("object key expected");
                std::string k = str();
                ws();
                if (i >= s.size() || s[i] != ':') err("':' expected");
                ++i;
                o.put(std::move(k), value());
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == '}') { ++i; break; }
                err("',' or '}' expected");
            }
            return o;
        }
        if (c == '[') {
            ++i;
            JV a = JV::arr();
            ws();
            if (i < s.size() && s[i] == ']') { ++i; return a; }
            while (true) {
                a.a.push_back(value());
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == ']') { ++i; break; }
                err("',' or ']' expected");
            }
            return a;
        }
        if (c == '"') return JV::str(str());
        if (s.compare(i, 4, "true") == 0) { i += 4; return JV::boolean(true); }
        if (s.compare(i, 5, "false") == 0) { i += 5; return JV::boolean(false); }
        if (s.compare(i, 4, "null") == 0) { i += 4; return JV::null(); }
        return number();
    }
};

// ---------------------------------------------------------------------------
// Decoded RGSS user-defined types (Table / Color / Tone / Rect)
// ---------------------------------------------------------------------------
int32_t LeI32(const std::string& b, size_t off) {
    uint32_t v = static_cast<uint8_t>(b[off]) | (static_cast<uint8_t>(b[off + 1]) << 8) |
                 (static_cast<uint8_t>(b[off + 2]) << 16) | (static_cast<uint32_t>(static_cast<uint8_t>(b[off + 3])) << 24);
    return static_cast<int32_t>(v);
}
void PutI32(std::string& b, int32_t x) {
    uint32_t v = static_cast<uint32_t>(x);
    for (int k = 0; k < 4; ++k) b.push_back(static_cast<char>((v >> (8 * k)) & 0xFF));
}
double LeF64(const std::string& b, size_t off) {
    uint64_t v = 0;
    for (int k = 0; k < 8; ++k) v |= static_cast<uint64_t>(static_cast<uint8_t>(b[off + k])) << (8 * k);
    double d;
    std::memcpy(&d, &v, 8);
    return d;
}
void PutF64(std::string& b, double d) {
    uint64_t v;
    std::memcpy(&v, &d, 8);
    for (int k = 0; k < 8; ++k) b.push_back(static_cast<char>((v >> (8 * k)) & 0xFF));
}
std::string DoubleText(double d) {
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof(buf), d);
    return std::string(buf, r.ptr);
}
double ParseDouble(const std::string& t) {
    double d = 0;
    auto r = std::from_chars(t.data(), t.data() + t.size(), d);
    if (r.ec != std::errc() || r.ptr != t.data() + t.size()) fail("bad number '" + t + "'");
    return d;
}

const char* const kColorKeys[4] = {"red", "green", "blue", "alpha"};
const char* const kToneKeys[4] = {"red", "green", "blue", "gray"};
const char* const kRectKeys[4] = {"x", "y", "width", "height"};

bool DecodeUser(const std::string& cls, const std::string& bytes, JV& o) {
    if (cls == "Table") {
        if (bytes.size() < 20) return false;
        int32_t dim = LeI32(bytes, 0), x = LeI32(bytes, 4), y = LeI32(bytes, 8), z = LeI32(bytes, 12), size = LeI32(bytes, 16);
        if (dim < 1 || dim > 3 || x < 0 || y < 0 || z < 0 || size < 0) return false;
        if (static_cast<int64_t>(x) * y * z != size) return false;
        if (bytes.size() != 20 + 2 * static_cast<size_t>(size)) return false;
        o.put("dim", JV::num(std::to_string(dim)));
        o.put("x", JV::num(std::to_string(x)));
        o.put("y", JV::num(std::to_string(y)));
        o.put("z", JV::num(std::to_string(z)));
        JV data = JV::arr();
        for (int32_t k = 0; k < size; ++k) {
            size_t off = 20 + 2 * static_cast<size_t>(k);
            int16_t v = static_cast<int16_t>(static_cast<uint16_t>(static_cast<uint8_t>(bytes[off]) | (static_cast<uint8_t>(bytes[off + 1]) << 8)));
            data.a.push_back(JV::num(std::to_string(v)));
        }
        o.put("data", std::move(data));
        return true;
    }
    if (cls == "Color" || cls == "Tone") {
        if (bytes.size() != 32) return false;
        double d[4];
        for (int k = 0; k < 4; ++k) {
            d[k] = LeF64(bytes, static_cast<size_t>(k) * 8);
            if (!std::isfinite(d[k])) return false;
        }
        const char* const* keys = (cls == "Color") ? kColorKeys : kToneKeys;
        for (int k = 0; k < 4; ++k) o.put(keys[k], JV::num(DoubleText(d[k])));
        return true;
    }
    if (cls == "Rect") {
        if (bytes.size() != 16) return false;
        for (int k = 0; k < 4; ++k) o.put(kRectKeys[k], JV::num(std::to_string(LeI32(bytes, static_cast<size_t>(k) * 4))));
        return true;
    }
    return false;
}

int64_t JInt(const JV* v, const char* what) {
    if (!v || v->t != JV::Num) fail(std::string("expected integer for ") + what);
    int64_t x = 0;
    auto r = std::from_chars(v->s.data(), v->s.data() + v->s.size(), x);
    if (r.ec != std::errc() || r.ptr != v->s.data() + v->s.size()) fail(std::string("expected integer for ") + what);
    return x;
}

bool EncodeUser(const std::string& cls, const JV& o, std::string& bytes) {
    bytes.clear();
    if (cls == "Table" && o.find("dim")) {
        int64_t dim = JInt(o.find("dim"), "dim"), x = JInt(o.find("x"), "x"), y = JInt(o.find("y"), "y"), z = JInt(o.find("z"), "z");
        const JV* data = o.find("data");
        if (!data || data->t != JV::Arr) fail("Table needs a \"data\" array");
        if (dim < 1 || dim > 3 || x < 0 || y < 0 || z < 0) fail("bad Table dimensions");
        if (static_cast<int64_t>(data->a.size()) != x * y * z) fail("Table \"data\" length must equal x*y*z");
        PutI32(bytes, static_cast<int32_t>(dim));
        PutI32(bytes, static_cast<int32_t>(x));
        PutI32(bytes, static_cast<int32_t>(y));
        PutI32(bytes, static_cast<int32_t>(z));
        PutI32(bytes, static_cast<int32_t>(data->a.size()));
        for (const auto& e : data->a) {
            int64_t v = JInt(&e, "Table data");
            if (v < -32768 || v > 32767) fail("Table value out of int16 range");
            uint16_t u = static_cast<uint16_t>(static_cast<int16_t>(v));
            bytes.push_back(static_cast<char>(u & 0xFF));
            bytes.push_back(static_cast<char>(u >> 8));
        }
        return true;
    }
    if ((cls == "Color" || cls == "Tone") && o.find("red")) {
        const char* const* keys = (cls == "Color") ? kColorKeys : kToneKeys;
        for (int k = 0; k < 4; ++k) {
            const JV* v = o.find(keys[k]);
            if (!v || v->t != JV::Num) fail(std::string(cls) + " needs numeric \"" + keys[k] + "\"");
            PutF64(bytes, ParseDouble(v->s));
        }
        return true;
    }
    if (cls == "Rect" && o.find("width")) {
        for (int k = 0; k < 4; ++k) PutI32(bytes, static_cast<int32_t>(JInt(o.find(kRectKeys[k]), kRectKeys[k])));
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Node -> JSON
// ---------------------------------------------------------------------------
bool IsJsonNumber(const std::string& t) {
    JParser p(t);
    try {
        p.number();
        return p.i == t.size();
    } catch (...) {
        return false;
    }
}

std::string BigHex(const Node& n) {
    static const char hx[] = "0123456789abcdef";
    std::string h;
    for (size_t k = n.s.size(); k-- > 0;) {
        uint8_t b = static_cast<uint8_t>(n.s[k]);
        h.push_back(hx[b >> 4]);
        h.push_back(hx[b & 15]);
    }
    size_t nz = h.find_first_not_of('0');
    h = (nz == std::string::npos) ? "0" : h.substr(nz);
    return std::string(n.neg ? "-0x" : "0x") + h;
}

// 0 = no encoding ivar (binary / plain), 1 = UTF-8 (E=true), 2 = US-ASCII (E=false), 3 = other ivars
int EncKindOf(const Node& n) {
    if (n.ivars.empty()) return 0;
    if (n.ivars.size() == 1 && n.ivars[0].first == "E") {
        if (n.ivars[0].second->k == K::True) return 1;
        if (n.ivars[0].second->k == K::False) return 2;
    }
    return 3;
}

struct Exporter {
    bool defUtf8 = true;

    int EncKind(const Node& n) const { return EncKindOf(n); }
    int DefKind() const { return defUtf8 ? 1 : 0; }

    void AddId(JV& o, const Node& n) const {
        if (n.referenced) o.put("$id", JV::num(std::to_string(n.id)));
    }
    JV IvarsJ(const Node& n) {
        JV o = JV::obj();
        for (const auto& iv : n.ivars) o.put(iv.first, ToJ(*iv.second));
        return o;
    }
    void AddExtraIvars(JV& o, const Node& n) {
        if (!n.ivars.empty()) o.put("$ivars", IvarsJ(n));
    }

    JV FloatJ(const Node& n) {
        const std::string& t = n.s;
        auto hasFrac = [&]() { return t.find_first_of(".eE") != std::string::npos; };
        bool allDigits = !t.empty() && t.find_first_not_of("-0123456789") == std::string::npos && IsJsonNumber(t);
        bool endsDotZero = t.size() > 2 && t.compare(t.size() - 2, 2, ".0") == 0 && t.find_first_of("eE") == std::string::npos;
        if (!n.referenced && !endsDotZero) {
            if (allDigits) return JV::num(t + ".0");
            if (hasFrac() && IsJsonNumber(t)) return JV::num(t);
        }
        JV o = JV::obj();
        AddId(o, n);
        o.put("$float", JV::str(t));
        return o;
    }

    JV StringJ(const Node& n, bool isRegexp) {
        if (n.zlibMode) {
            JV z = JV::obj();
            AddId(z, n);
            if (n.zlibMode == 1) z.put("$zlib", JV::str(n.inflated));
            else z.put("$zlib64", JV::str(B64Encode(n.inflated))); // inflated, but not UTF-8 text
            int zk = EncKind(n);
            if (zk != DefKind()) z.put("$enc", JV::str(zk == 0 ? "plain" : zk == 1 ? "utf8" : "ascii"));
            return z;
        }
        int ek = EncKind(n);
        bool ok = ValidUtf8(n.s);
        if (!isRegexp && ek == DefKind() && ok && !n.referenced) return JV::str(n.s);
        JV o = JV::obj();
        AddId(o, n);
        if (isRegexp) {
            o.put(ok ? "$regexp" : "$regexp64", JV::str(ok ? n.s : B64Encode(n.s)));
            o.put("$flags", JV::num(std::to_string(n.i)));
        } else {
            o.put(ok ? "$s" : "$b64", JV::str(ok ? n.s : B64Encode(n.s)));
        }
        if (ek == 3) o.put("$ivars", IvarsJ(n));
        else if (ek != DefKind()) o.put("$enc", JV::str(ek == 0 ? "plain" : ek == 1 ? "utf8" : "ascii"));
        return o;
    }

    bool BareKey(const Node& k) const {
        return k.k == K::String && EncKind(k) == DefKind() && ValidUtf8(k.s) && !k.referenced &&
               (k.s.empty() || k.s[0] != '$');
    }

    JV ToJ(const Node& n) {
        switch (n.k) {
            case K::Nil: return JV::null();
            case K::True: return JV::boolean(true);
            case K::False: return JV::boolean(false);
            case K::Fixnum: return JV::num(std::to_string(n.i));
            case K::Float: return FloatJ(n);
            case K::Bignum: {
                JV o = JV::obj();
                AddId(o, n);
                o.put("$big", JV::str(BigHex(n)));
                return o;
            }
            case K::String: return StringJ(n, false);
            case K::Regexp: return StringJ(n, true);
            case K::Symbol: {
                if (!ValidUtf8(n.s)) fail("symbol with non-UTF-8 name is not supported");
                JV o = JV::obj();
                o.put("$sym", JV::str(n.s));
                if (n.symEnc >= 0) o.put("$symenc", JV::boolean(n.symEnc == 1));
                return o;
            }
            case K::Array: {
                JV arr = JV::arr();
                for (const auto& e : n.a) arr.a.push_back(ToJ(*e));
                if (!n.referenced && n.ivars.empty()) return arr;
                JV o = JV::obj();
                AddId(o, n);
                o.put("$array", std::move(arr));
                AddExtraIvars(o, n);
                return o;
            }
            case K::Hash: {
                bool objForm = !n.referenced && n.ivars.empty() && !n.def;
                if (objForm) {
                    std::set<std::string> seen;
                    for (size_t k = 0; k < n.a.size(); k += 2) {
                        if (!BareKey(*n.a[k]) || !seen.insert(n.a[k]->s).second) { objForm = false; break; }
                    }
                }
                if (objForm) {
                    JV o = JV::obj();
                    for (size_t k = 0; k < n.a.size(); k += 2) o.put(n.a[k]->s, ToJ(*n.a[k + 1]));
                    return o;
                }
                JV o = JV::obj();
                AddId(o, n);
                JV pairs = JV::arr();
                for (size_t k = 0; k < n.a.size(); k += 2) {
                    JV pr = JV::arr();
                    pr.a.push_back(ToJ(*n.a[k]));
                    pr.a.push_back(ToJ(*n.a[k + 1]));
                    pairs.a.push_back(std::move(pr));
                }
                o.put("$hash", std::move(pairs));
                if (n.def) o.put("$default", ToJ(*n.def));
                AddExtraIvars(o, n);
                return o;
            }
            case K::Object: {
                JV o = JV::obj();
                o.put("$class", JV::str(n.cls));
                AddId(o, n);
                AddExtraIvars(o, n);
                for (size_t k = 0; k < n.a.size(); ++k) {
                    if (!n.names[k].empty() && n.names[k][0] == '$') fail("instance variable name starting with '$' is not supported");
                    o.put(n.names[k], ToJ(*n.a[k]));
                }
                return o;
            }
            case K::Struct: {
                JV o = JV::obj();
                o.put("$struct", JV::str(n.cls));
                AddId(o, n);
                AddExtraIvars(o, n);
                JV m = JV::obj();
                for (size_t k = 0; k < n.a.size(); ++k) m.put(n.names[k], ToJ(*n.a[k]));
                o.put("$members", std::move(m));
                return o;
            }
            case K::UserDef: {
                JV o = JV::obj();
                o.put("$user", JV::str(n.cls));
                AddId(o, n);
                AddExtraIvars(o, n);
                if (!DecodeUser(n.cls, n.s, o)) o.put("$b64", JV::str(B64Encode(n.s)));
                return o;
            }
            case K::UserMarshal: {
                JV o = JV::obj();
                o.put("$usermarshal", JV::str(n.cls));
                AddId(o, n);
                AddExtraIvars(o, n);
                o.put("$data", ToJ(*n.a.at(0)));
                return o;
            }
            case K::ClassRef: {
                JV o = JV::obj();
                AddId(o, n);
                o.put(n.i == 'c' ? "$classref" : n.i == 'm' ? "$moduleref" : "$classormoduleref", JV::str(n.s));
                return o;
            }
            case K::Link: {
                JV o = JV::obj();
                o.put("$ref", JV::num(std::to_string(n.i)));
                return o;
            }
        }
        fail("internal: unhandled node");
    }
};

// Scripts.* layout: Array of [id, String title, String zlib(code)].
// The file is "scripts-like" if every row has that shape. Each code string is then handled on its own:
//   inflates to UTF-8 text      -> {"$zlib": "source"}
//   inflates to other bytes     -> {"$zlib64": "<base64 of the inflated bytes>"}  (e.g. Shift-JIS comments)
//   does not inflate            -> left as an ordinary (binary) string
void MarkScripts(Node& root) {
    if (root.k != K::Array || root.a.empty() || root.referenced) return;
    for (const auto& row : root.a) {
        if (row->k != K::Array || row->a.size() != 3 || !row->ivars.empty() || row->referenced) return;
        if ((row->a[0]->k != K::Fixnum && row->a[0]->k != K::Bignum) || row->a[1]->k != K::String) return;
        const Node& code = *row->a[2];
        // Real VX Ace files carry the UTF-8 flag on the compressed code string too, so allow it.
        if (code.k != K::String || EncKindOf(code) == 3 || code.referenced) return;
    }
    for (auto& row : root.a) {
        Node& code = *row->a[2];
        std::vector<uint8_t> out;
        if (!RpgCrypto::ZlibInflate(reinterpret_cast<const uint8_t*>(code.s.data()), code.s.size(), out)) continue;
        code.inflated.assign(out.begin(), out.end());
        code.zlibMode = ValidUtf8(code.inflated) ? 1 : 2;
    }
}

void CountStrings(const Node& n, size_t& utf8, size_t& plain) {
    if (n.k == K::String) {
        Exporter e;
        int ek = e.EncKind(n);
        if (ek == 1) ++utf8;
        else if (ek == 0) ++plain;
    }
    for (const auto& c : n.a) CountStrings(*c, utf8, plain);
    if (n.def) CountStrings(*n.def, utf8, plain);
    for (const auto& iv : n.ivars) CountStrings(*iv.second, utf8, plain);
}

// ---------------------------------------------------------------------------
// JSON -> Node
// ---------------------------------------------------------------------------
struct Importer {
    bool defUtf8 = true;
    int zlibLevel = 6;
    int depth = 0;

    void SetEnc(Node& n, int kind) {
        n.ivars.clear();
        if (kind == 1 || kind == 2) {
            n.ivars.emplace_back("E", MakeNode(kind == 1 ? K::True : K::False));
        }
    }
    int KindFromName(const std::string& s) {
        if (s == "plain") return 0;
        if (s == "utf8") return 1;
        if (s == "ascii") return 2;
        fail("unknown $enc value '" + s + "'");
    }
    NP StrNode(const std::string& text, int kind) {
        NP x = MakeNode(K::String);
        x->s = text;
        SetEnc(*x, kind);
        return x;
    }
    NP NumNode(const std::string& lex) {
        if (lex.find_first_of(".eE") != std::string::npos) {
            NP x = MakeNode(K::Float);
            // "5.0" is how the exporter shows Ruby's float text "5"
            if (lex.size() > 2 && lex.compare(lex.size() - 2, 2, ".0") == 0 && lex.find_first_of("eE") == std::string::npos) {
                x->s = lex.substr(0, lex.size() - 2);
            } else {
                x->s = lex;
            }
            return x;
        }
        int64_t v = 0;
        auto r = std::from_chars(lex.data(), lex.data() + lex.size(), v);
        if (r.ec != std::errc() || r.ptr != lex.data() + lex.size()) fail("integer out of range: " + lex);
        if (v >= -2147483648LL && v <= 2147483647LL) {
            NP x = MakeNode(K::Fixnum);
            x->i = v;
            return x;
        }
        NP x = MakeNode(K::Bignum);
        x->neg = v < 0;
        uint64_t mag = v < 0 ? (~static_cast<uint64_t>(v) + 1) : static_cast<uint64_t>(v);
        while (mag) { x->s.push_back(static_cast<char>(mag & 0xFF)); mag >>= 8; }
        if (x->s.size() % 2) x->s.push_back('\0');
        return x;
    }
    static const std::string& Text(const JV* v, const char* what) {
        if (!v || v->t != JV::Str) fail(std::string("expected string for ") + what);
        return v->s;
    }
    void ApplyId(Node& n, const JV& o) {
        if (const JV* j = o.find("$id")) n.id = static_cast<int>(JInt(j, "$id"));
    }
    void ApplyStrEnc(Node& n, const JV& o) {
        if (const JV* iv = o.find("$ivars")) {
            n.ivars.clear();
            if (iv->t != JV::Obj) fail("$ivars must be an object");
            for (const auto& kv : iv->o) n.ivars.emplace_back(kv.first, FromJ(kv.second));
        } else if (const JV* e = o.find("$enc")) {
            SetEnc(n, KindFromName(Text(e, "$enc")));
        } else {
            SetEnc(n, defUtf8 ? 1 : 0);
        }
    }
    void ApplyExtraIvars(Node& n, const JV& o) {
        if (const JV* iv = o.find("$ivars")) {
            if (iv->t != JV::Obj) fail("$ivars must be an object");
            for (const auto& kv : iv->o) n.ivars.emplace_back(kv.first, FromJ(kv.second));
        }
    }

    NP FromJ(const JV& v) {
        if (++depth > 1500) fail("nesting too deep");
        struct Guard { int& d; ~Guard() { --d; } } guard{depth};
        switch (v.t) {
            case JV::Null: return MakeNode(K::Nil);
            case JV::Bool: return MakeNode(v.b ? K::True : K::False);
            case JV::Num: return NumNode(v.s);
            case JV::Str: return StrNode(v.s, defUtf8 ? 1 : 0);
            case JV::Arr: {
                NP x = MakeNode(K::Array);
                for (const auto& e : v.a) x->a.push_back(FromJ(e));
                return x;
            }
            case JV::Obj: return FromObj(v);
        }
        fail("internal: bad JSON value");
    }

    NP FromObj(const JV& o) {
        if (const JV* r = o.find("$ref")) {
            NP x = MakeNode(K::Link);
            x->i = JInt(r, "$ref");
            return x;
        }
        if (const JV* c = o.find("$user")) {
            NP x = MakeNode(K::UserDef);
            x->cls = Text(c, "$user");
            ApplyId(*x, o);
            ApplyExtraIvars(*x, o);
            if (const JV* b = o.find("$b64")) x->s = B64Decode(Text(b, "$b64"));
            else if (!EncodeUser(x->cls, o, x->s)) fail("cannot encode $user '" + x->cls + "' (missing fields or unknown type)");
            return x;
        }
        if (const JV* s = o.find("$sym")) {
            NP x = MakeNode(K::Symbol);
            x->s = Text(s, "$sym");
            if (const JV* e = o.find("$symenc")) {
                if (e->t != JV::Bool) fail("$symenc must be true/false");
                x->symEnc = e->b ? 1 : 0;
            }
            return x;
        }
        if (const JV* f = o.find("$float")) {
            NP x = MakeNode(K::Float);
            x->s = Text(f, "$float");
            ApplyId(*x, o);
            return x;
        }
        if (const JV* b = o.find("$big")) {
            NP x = MakeNode(K::Bignum);
            std::string t = Text(b, "$big");
            if (!t.empty() && t[0] == '-') { x->neg = true; t.erase(0, 1); }
            if (t.size() < 3 || t[0] != '0' || (t[1] != 'x' && t[1] != 'X')) fail("$big must look like \"-0x1f\"");
            t.erase(0, 2);
            if (t.size() % 2) t.insert(t.begin(), '0');
            std::string mag;
            for (size_t k = 0; k < t.size(); k += 2) {
                auto hv = [](char c) -> int {
                    if (c >= '0' && c <= '9') return c - '0';
                    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                    fail("bad hex digit in $big");
                };
                mag.insert(mag.begin(), static_cast<char>((hv(t[k]) << 4) | hv(t[k + 1])));
            }
            if (mag.size() % 2) mag.push_back('\0');
            x->s = mag;
            ApplyId(*x, o);
            return x;
        }
        if (const JV* z = o.find("$zlib64")) {
            std::string text = B64Decode(Text(z, "$zlib64"));
            std::vector<uint8_t> packed;
            if (!RpgCrypto::ZlibDeflate(reinterpret_cast<const uint8_t*>(text.data()), text.size(), zlibLevel, packed)) fail("zlib compression failed");
            NP x = MakeNode(K::String);
            x->s.assign(packed.begin(), packed.end());
            ApplyId(*x, o);
            ApplyStrEnc(*x, o);
            return x;
        }
        if (const JV* z = o.find("$zlib")) {
            const std::string& text = Text(z, "$zlib");
            std::vector<uint8_t> packed;
            if (!RpgCrypto::ZlibDeflate(reinterpret_cast<const uint8_t*>(text.data()), text.size(), zlibLevel, packed)) fail("zlib compression failed");
            NP x = MakeNode(K::String);
            x->s.assign(packed.begin(), packed.end());
            ApplyId(*x, o);
            ApplyStrEnc(*x, o); // keeps the original encoding flag (UTF-8 in VX Ace files)
            return x;
        }
        if (o.find("$s") || o.find("$b64")) {
            NP x = MakeNode(K::String);
            x->s = o.find("$s") ? Text(o.find("$s"), "$s") : B64Decode(Text(o.find("$b64"), "$b64"));
            ApplyId(*x, o);
            ApplyStrEnc(*x, o);
            return x;
        }
        if (o.find("$regexp") || o.find("$regexp64")) {
            NP x = MakeNode(K::Regexp);
            x->s = o.find("$regexp") ? Text(o.find("$regexp"), "$regexp") : B64Decode(Text(o.find("$regexp64"), "$regexp64"));
            x->i = JInt(o.find("$flags"), "$flags");
            ApplyId(*x, o);
            ApplyStrEnc(*x, o);
            return x;
        }
        if (const JV* a = o.find("$array")) {
            if (a->t != JV::Arr) fail("$array must be an array");
            NP x = MakeNode(K::Array);
            ApplyId(*x, o);
            for (const auto& e : a->a) x->a.push_back(FromJ(e));
            ApplyExtraIvars(*x, o);
            return x;
        }
        if (const JV* h = o.find("$hash")) {
            if (h->t != JV::Arr) fail("$hash must be an array of [key, value] pairs");
            NP x = MakeNode(K::Hash);
            ApplyId(*x, o);
            for (const auto& pr : h->a) {
                if (pr.t != JV::Arr || pr.a.size() != 2) fail("$hash entries must be [key, value]");
                x->a.push_back(FromJ(pr.a[0]));
                x->a.push_back(FromJ(pr.a[1]));
            }
            if (const JV* d = o.find("$default")) x->def = FromJ(*d);
            ApplyExtraIvars(*x, o);
            return x;
        }
        if (const JV* c = o.find("$class")) {
            NP x = MakeNode(K::Object);
            x->cls = Text(c, "$class");
            ApplyId(*x, o);
            ApplyExtraIvars(*x, o);
            for (const auto& kv : o.o) {
                if (kv.first == "$class" || kv.first == "$id" || kv.first == "$ivars") continue;
                if (!kv.first.empty() && kv.first[0] == '$') fail("unknown key '" + kv.first + "' in object");
                x->names.push_back(kv.first);
                x->a.push_back(FromJ(kv.second));
            }
            return x;
        }
        if (const JV* c = o.find("$struct")) {
            NP x = MakeNode(K::Struct);
            x->cls = Text(c, "$struct");
            ApplyId(*x, o);
            ApplyExtraIvars(*x, o);
            const JV* m = o.find("$members");
            if (!m || m->t != JV::Obj) fail("$struct needs $members");
            for (const auto& kv : m->o) {
                x->names.push_back(kv.first);
                x->a.push_back(FromJ(kv.second));
            }
            return x;
        }
        if (const JV* c = o.find("$usermarshal")) {
            NP x = MakeNode(K::UserMarshal);
            x->cls = Text(c, "$usermarshal");
            ApplyId(*x, o);
            ApplyExtraIvars(*x, o);
            const JV* d = o.find("$data");
            if (!d) fail("$usermarshal needs $data");
            x->a.push_back(FromJ(*d));
            return x;
        }
        const char* refKeys[3] = {"$classref", "$moduleref", "$classormoduleref"};
        const uint8_t refTags[3] = {'c', 'm', 'M'};
        for (int k = 0; k < 3; ++k) {
            if (const JV* r = o.find(refKeys[k])) {
                NP x = MakeNode(K::ClassRef);
                x->i = refTags[k];
                x->s = Text(r, refKeys[k]);
                ApplyId(*x, o);
                return x;
            }
        }
        // Plain hash with string keys
        NP x = MakeNode(K::Hash);
        for (const auto& kv : o.o) {
            if (!kv.first.empty() && kv.first[0] == '$') fail("unknown key '" + kv.first + "'");
            x->a.push_back(StrNode(kv.first, defUtf8 ? 1 : 0));
            x->a.push_back(FromJ(kv.second));
        }
        return x;
    }
};

} // namespace

bool MarshalJson::MarshalToJson(const std::vector<uint8_t>& marshal, std::string& jsonOut, std::string* err) {
    try {
        // One or more consecutive Marshal.dump documents (RPG Maker XP/VX/Ace save files hold several);
        // each has its own symbol and object tables.
        std::vector<NP> roots;
        size_t pos = 0;
        while (pos < marshal.size()) {
            if (marshal.size() - pos < 3 || marshal[pos] != 4 || marshal[pos + 1] != 8) {
                fail(roots.empty() ? "not Ruby Marshal 4.8 data"
                                   : "data after Marshal document #" + std::to_string(roots.size()) + " is not another Marshal document");
            }
            Reader r{marshal.data() + pos + 2, marshal.size() - pos - 2};
            roots.push_back(r.parse());
            pos += 2 + r.pos;
        }
        if (roots.empty()) fail("not Ruby Marshal 4.8 data");

        if (roots.size() == 1) MarkScripts(*roots[0]);
        size_t utf8 = 0, plain = 0;
        for (const auto& root : roots) CountStrings(*root, utf8, plain);
        Exporter ex;
        ex.defUtf8 = (utf8 >= plain);

        JV doc = JV::obj();
        doc.put("$marshal", JV::str("4.8"));
        doc.put("$strings", JV::str(ex.defUtf8 ? "utf8" : "plain"));
        if (roots.size() == 1) {
            doc.put("$root", ex.ToJ(*roots[0]));
        } else {
            JV list = JV::arr();
            for (const auto& root : roots) list.a.push_back(ex.ToJ(*root));
            doc.put("$roots", std::move(list));
        }
        jsonOut.clear();
        Dump(doc, 0, jsonOut);
        jsonOut.push_back('\n');
        return true;
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
}

bool MarshalJson::IsValidJson(const std::string& json) {
    try {
        JParser jp(json);
        jp.value();
        jp.ws();
        return jp.i == json.size();
    } catch (...) {
        return false;
    }
}

bool MarshalJson::IsMarshalJsonDocument(const std::string& json) {
    try {
        std::string text = json;
        if (text.size() >= 3 && static_cast<uint8_t>(text[0]) == 0xEF && static_cast<uint8_t>(text[1]) == 0xBB && static_cast<uint8_t>(text[2]) == 0xBF) text.erase(0, 3);
        JParser jp(text);
        JV doc = jp.value();
        return doc.t == JV::Obj && doc.find("$marshal") != nullptr;
    } catch (...) {
        return false;
    }
}

bool MarshalJson::JsonToMarshal(const std::string& json, std::vector<uint8_t>& marshalOut, std::string* err, int zlibLevel) {
    try {
        std::string text = json;
        if (text.size() >= 3 && static_cast<uint8_t>(text[0]) == 0xEF && static_cast<uint8_t>(text[1]) == 0xBB && static_cast<uint8_t>(text[2]) == 0xBF) {
            text.erase(0, 3);
        }
        JParser jp(text);
        JV doc = jp.value();
        jp.ws();
        if (jp.i != text.size()) fail("trailing characters after JSON document");

        Importer im;
        im.zlibLevel = zlibLevel;
        const JV* root = &doc;
        if (doc.t == JV::Obj && doc.find("$marshal")) {
            if (const JV* s = doc.find("$strings")) {
                const std::string& m = Importer::Text(s, "$strings");
                if (m == "utf8") im.defUtf8 = true;
                else if (m == "plain") im.defUtf8 = false;
                else fail("$strings must be \"utf8\" or \"plain\"");
            }
            if (const JV* many = doc.find("$roots")) {
                if (doc.find("$root")) fail("use either $root or $roots, not both");
                if (many->t != JV::Arr || many->a.empty()) fail("$roots must be a non-empty array");
                std::string all;
                for (const auto& item : many->a) {
                    NP node = im.FromJ(item);
                    Writer w; // fresh symbol/object tables for every document
                    w.out.push_back('\x04');
                    w.out.push_back('\x08');
                    w.write(*node);
                    all += w.out;
                }
                marshalOut.assign(all.begin(), all.end());
                return true;
            }
            root = doc.find("$root");
            if (!root) fail("missing $root");
        }
        NP node = im.FromJ(*root);
        Writer w;
        w.out.push_back('\x04');
        w.out.push_back('\x08');
        w.write(*node);
        marshalOut.assign(w.out.begin(), w.out.end());
        return true;
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        return false;
    }
}

} // namespace RpgMakerPlugin
