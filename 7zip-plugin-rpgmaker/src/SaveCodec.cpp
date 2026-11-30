#include "SaveCodec.h"
#include "LzString.h"
#include "MarshalJson.h"
#include "RpgCrypto.h"
#include <cstring>

namespace RpgMakerPlugin {

namespace {

const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::string Base64Encode(const std::vector<uint8_t>& in) {
    std::string out;
    size_t i = 0;
    while (i + 2 < in.size()) {
        uint32_t v = (in[i] << 16) | (in[i + 1] << 8) | in[i + 2];
        out += kB64[(v >> 18) & 63]; out += kB64[(v >> 12) & 63]; out += kB64[(v >> 6) & 63]; out += kB64[v & 63];
        i += 3;
    }
    if (i + 1 == in.size()) {
        uint32_t v = in[i] << 16;
        out += kB64[(v >> 18) & 63]; out += kB64[(v >> 12) & 63]; out += "==";
    } else if (i + 2 == in.size()) {
        uint32_t v = (in[i] << 16) | (in[i + 1] << 8);
        out += kB64[(v >> 18) & 63]; out += kB64[(v >> 12) & 63]; out += kB64[(v >> 6) & 63]; out += '=';
    }
    return out;
}

bool Base64Decode(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
    out.clear();
    uint32_t acc = 0;
    int bits = 0;
    for (uint8_t b : in) {
        char c = static_cast<char>(b);
        if (IsSpace(c)) continue;
        if (c == '=') break;
        const char* q = std::strchr(kB64, c);
        if (!q || c == '\0') return false;
        acc = (acc << 6) | static_cast<uint32_t>(q - kB64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    return !out.empty();
}

bool LooksLikeZlib(const std::vector<uint8_t>& d) {
    return d.size() >= 2 && (d[0] & 0x0F) == 8 && ((static_cast<unsigned>(d[0]) << 8) | d[1]) % 31 == 0;
}

std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && IsSpace(s[a])) ++a;
    while (b > a && IsSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string NormalizeEol(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n') continue;
        out.push_back(s[i]);
    }
    return out;
}

enum class MzForm { RawZlib, Base64Zlib };

// Decodes to the plain JSON text the game would see.
bool DecodePlain(SaveKind kind, const std::vector<uint8_t>& raw, std::string& plain, MzForm* form, std::string* err) {
    auto fail = [&](const char* m) { if (err) *err = m; return false; };
    if (kind == SaveKind::MvLzString) {
        std::string text(raw.begin(), raw.end());
        text = Trim(text);
        std::u16string u;
        if (text.empty() || !LzString::DecompressFromBase64(text, u)) return fail("not an LZString/base64 save (.rpgsave)");
        plain = LzString::Utf16ToUtf8(u);
    } else if (kind == SaveKind::MzZlib) {
        std::vector<uint8_t> zbytes;
        if (LooksLikeZlib(raw)) {
            zbytes = raw;
            if (form) *form = MzForm::RawZlib;
        } else if (Base64Decode(raw, zbytes) && LooksLikeZlib(zbytes)) {
            if (form) *form = MzForm::Base64Zlib;
        } else {
            return fail("not a zlib-compressed save (.rmmzsave)");
        }
        std::vector<uint8_t> inflated;
        if (!RpgCrypto::ZlibInflate(zbytes.data(), zbytes.size(), inflated)) return fail("zlib data is corrupt");
        plain.assign(inflated.begin(), inflated.end());
    } else {
        return fail("internal: DecodePlain is for MV/MZ saves");
    }
    if (!MarshalJson::IsValidJson(plain)) return fail("decompressed data is not valid JSON");
    return true;
}

} // namespace

std::string SaveCodec::PrettyJson(const std::string& in) {
    std::string out;
    out.reserve(in.size() + in.size() / 4);
    int indent = 0;
    auto newline = [&]() { out.push_back('\n'); out.append(static_cast<size_t>(indent) * 2, ' '); };
    for (size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (c == '"') { // copy the whole string token verbatim
            out.push_back(c);
            for (++i; i < in.size(); ++i) {
                out.push_back(in[i]);
                if (in[i] == '\\' && i + 1 < in.size()) { out.push_back(in[++i]); }
                else if (in[i] == '"') break;
            }
            continue;
        }
        if (IsSpace(c)) continue;
        switch (c) {
            case '{':
            case '[': {
                size_t j = i + 1;
                while (j < in.size() && IsSpace(in[j])) ++j;
                if (j < in.size() && in[j] == (c == '{' ? '}' : ']')) { // empty container stays on one line
                    out.push_back(c);
                    out.push_back(in[j]);
                    i = j;
                } else {
                    out.push_back(c);
                    ++indent;
                    newline();
                }
                break;
            }
            case '}':
            case ']': --indent; newline(); out.push_back(c); break;
            case ',': out.push_back(c); newline(); break;
            case ':': out += ": "; break;
            default: out.push_back(c);
        }
    }
    out.push_back('\n');
    return out;
}

std::string SaveCodec::MinifyJson(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (c == '"') {
            out.push_back(c);
            for (++i; i < in.size(); ++i) {
                out.push_back(in[i]);
                if (in[i] == '\\' && i + 1 < in.size()) { out.push_back(in[++i]); }
                else if (in[i] == '"') break;
            }
            continue;
        }
        if (!IsSpace(c)) out.push_back(c);
    }
    return out;
}

bool SaveCodec::Decode(SaveKind kind, const std::vector<uint8_t>& raw, std::string& json, std::string* err) {
    if (kind == SaveKind::RgssMarshal) {
        return MarshalJson::MarshalToJson(raw, json, err);
    }
    std::string plain;
    if (!DecodePlain(kind, raw, plain, nullptr, err)) return false;
    json = PrettyJson(plain);
    return true;
}

bool SaveCodec::Encode(SaveKind kind, const std::string& jsonIn, const std::vector<uint8_t>* original,
                       std::vector<uint8_t>& raw, std::string* err) {
    if (kind == SaveKind::RgssMarshal) {
        if (original) {
            std::string orig;
            if (MarshalJson::MarshalToJson(*original, orig) && Trim(NormalizeEol(jsonIn)) == Trim(orig)) {
                raw = *original; // nothing changed
                return true;
            }
        }
        return MarshalJson::JsonToMarshal(jsonIn, raw, err, 6);
    }

    if (!MarshalJson::IsValidJson(jsonIn)) {
        if (err) *err = "the JSON is not valid";
        return false;
    }
    const std::string plain = MinifyJson(jsonIn);

    MzForm form = MzForm::Base64Zlib; // default for archives created from scratch
    if (original) {
        std::string origPlain;
        MzForm origForm = MzForm::Base64Zlib;
        if (DecodePlain(kind, *original, origPlain, &origForm, nullptr)) {
            if (MinifyJson(origPlain) == plain) { // identical content: keep the original bytes exactly
                raw = *original;
                return true;
            }
            form = origForm;
        }
    }

    if (kind == SaveKind::MvLzString) {
        std::string packed = LzString::CompressToBase64(LzString::Utf8ToUtf16(plain));
        raw.assign(packed.begin(), packed.end());
        return true;
    }
    std::vector<uint8_t> z;
    if (!RpgCrypto::ZlibDeflate(reinterpret_cast<const uint8_t*>(plain.data()), plain.size(), 1, z)) {
        if (err) *err = "zlib compression failed";
        return false;
    }
    if (form == MzForm::RawZlib) {
        raw = std::move(z);
    } else {
        std::string b = Base64Encode(z);
        raw.assign(b.begin(), b.end());
    }
    return true;
}

bool SaveCodec::ApplyUpdate(SaveKind kind, const std::vector<uint8_t>* original,
                            const std::vector<SaveUpdateEntry>& entries,
                            std::vector<uint8_t>& out, std::string* err) {
    auto isJsonPath = [](const std::string& p) {
        if (p.size() < 5) return false;
        std::string tail = p.substr(p.size() - 5);
        for (auto& ch : tail) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return tail == ".json";
    };
    const SaveUpdateEntry* direct = nullptr;
    const SaveUpdateEntry* json = nullptr;
    for (const auto& e : entries) {
        if (isJsonPath(e.path)) { if (!json) json = &e; }
        else if (!direct) direct = &e;
    }
    out.clear();
    if (!direct && !json) return true; // nothing left: empty file

    if (direct && direct->newData) { out = direct->bytes; return true; }
    if (json && json->newData) {
        return Encode(kind, std::string(json->bytes.begin(), json->bytes.end()), original, out, err);
    }
    if (original) { out = *original; return true; }
    if (direct) { out = direct->bytes; return true; }
    return Encode(kind, std::string(json->bytes.begin(), json->bytes.end()), nullptr, out, err);
}

bool SaveArchive::Open(SaveKind k, std::vector<uint8_t> bytes, const std::string& stem, const std::string& ext, std::string* err) {
    kind = k;
    raw = std::move(bytes);
    json.clear();
    hasJson = false;
    directName = stem + (ext.empty() ? "" : "." + ext);
    jsonName = stem + ".json";

    if (kind == SaveKind::RgssMarshal && !RpgCrypto::IsRubyMarshal(raw)) {
        if (err) *err = "not a Ruby Marshal save";
        return false;
    }
    std::string text, e;
    if (SaveCodec::Decode(kind, raw, text, &e)) {
        json.assign(text.begin(), text.end());
        hasJson = true;
        return true;
    }
    // MV/MZ saves must decode; a Marshal save that merely uses unsupported constructs is still listed (raw only).
    if (kind != SaveKind::RgssMarshal) {
        if (err) *err = e;
        return false;
    }
    return true;
}

} // namespace RpgMakerPlugin
