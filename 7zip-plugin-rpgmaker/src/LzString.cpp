#include "LzString.h"
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace RpgMakerPlugin {

namespace {

const char kKeyStrBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";

int Base64Value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return 0; // '=' and anything else behave like JS "undefined" in bit operations
}

struct BitSink {
    std::string out;
    int val = 0;
    int pos = 0;
    static constexpr int kBitsPerChar = 6;

    void bit(int b) {
        val = (val << 1) | b;
        if (pos == kBitsPerChar - 1) {
            pos = 0;
            out.push_back(kKeyStrBase64[val]);
            val = 0;
        } else {
            ++pos;
        }
    }
    void bits(int value, int count) { // LSB first
        for (int i = 0; i < count; ++i) { bit(value & 1); value >>= 1; }
    }
    void flush() {
        while (true) {
            val <<= 1;
            if (pos == kBitsPerChar - 1) {
                out.push_back(kKeyStrBase64[val]);
                break;
            }
            ++pos;
        }
    }
};

} // namespace

std::string LzString::CompressToBase64(const std::u16string& input) {
    BitSink sink;
    std::unordered_map<std::u16string, int> dictionary;
    std::unordered_set<std::u16string> toCreate;
    std::u16string w, c;
    int enlargeIn = 2, dictSize = 3, numBits = 2;

    auto emitNewChar = [&](const std::u16string& token) {
        const unsigned value = token[0];
        if (value < 256) {
            for (int i = 0; i < numBits; ++i) sink.bit(0);
            sink.bits(static_cast<int>(value), 8);
        } else {
            for (int i = 0; i < numBits; ++i) sink.bit(i == 0 ? 1 : 0); // value 1, LSB first
            sink.bits(static_cast<int>(value), 16);
        }
        if (--enlargeIn == 0) { enlargeIn = 1 << numBits; ++numBits; }
        toCreate.erase(token);
    };
    auto emitCode = [&](const std::u16string& token) {
        auto it = toCreate.find(token);
        if (it != toCreate.end()) {
            emitNewChar(token);
        } else {
            sink.bits(dictionary[token], numBits);
        }
        if (--enlargeIn == 0) { enlargeIn = 1 << numBits; ++numBits; }
    };

    for (char16_t unit : input) {
        c.assign(1, unit);
        if (dictionary.find(c) == dictionary.end()) {
            dictionary[c] = dictSize++;
            toCreate.insert(c);
        }
        std::u16string wc = w + c;
        if (dictionary.find(wc) != dictionary.end()) {
            w = std::move(wc);
        } else {
            emitCode(w);
            dictionary[wc] = dictSize++;
            w = c;
        }
    }
    if (!w.empty()) emitCode(w);

    sink.bits(2, numBits); // end of stream marker
    sink.flush();

    std::string res = std::move(sink.out);
    switch (res.size() % 4) {
        case 1: res += "==="; break;
        case 2: res += "=="; break;
        case 3: res += "="; break;
        default: break;
    }
    return res;
}

bool LzString::DecompressFromBase64(const std::string& in, std::u16string& result) {
    result.clear();
    if (in.empty()) return false;

    const int resetValue = 32;
    size_t index = 0;
    auto nextValue = [&](size_t i) -> int { return i < in.size() ? Base64Value(in[i]) : 0; };

    int val = nextValue(index++);
    int position = resetValue;
    auto readBits = [&](int n) -> int {
        int bits = 0, power = 1;
        const int maxPower = 1 << n;
        while (power != maxPower) {
            int resb = val & position;
            position >>= 1;
            if (position == 0) {
                position = resetValue;
                val = nextValue(index++);
            }
            bits |= (resb > 0 ? 1 : 0) * power;
            power <<= 1;
        }
        return bits;
    };

    std::vector<std::u16string> dictionary(3);
    for (int i = 0; i < 3; ++i) dictionary[i] = std::u16string(1, static_cast<char16_t>(i));
    int enlargeIn = 4, dictSize = 4, numBits = 3;

    std::u16string c, w, entry;
    switch (readBits(2)) {
        case 0: c.assign(1, static_cast<char16_t>(readBits(8))); break;
        case 1: c.assign(1, static_cast<char16_t>(readBits(16))); break;
        default: return true; // empty string
    }
    dictionary.push_back(c); // index 3
    w = c;
    result += c;

    while (true) {
        if (index > in.size() + 1) return false; // ran past the input without an end marker
        int code = readBits(numBits);
        switch (code) {
            case 0:
                dictionary.push_back(std::u16string(1, static_cast<char16_t>(readBits(8))));
                code = dictSize++;
                --enlargeIn;
                break;
            case 1:
                dictionary.push_back(std::u16string(1, static_cast<char16_t>(readBits(16))));
                code = dictSize++;
                --enlargeIn;
                break;
            case 2:
                return true;
            default: break;
        }
        if (enlargeIn == 0) { enlargeIn = 1 << numBits; ++numBits; }

        if (static_cast<size_t>(code) < dictionary.size() && !dictionary[code].empty()) {
            entry = dictionary[code];
        } else if (code == dictSize) {
            entry = w + w.substr(0, 1);
        } else {
            return false;
        }
        result += entry;

        dictionary.push_back(w + entry.substr(0, 1));
        ++dictSize;
        --enlargeIn;
        w = entry;
        if (enlargeIn == 0) { enlargeIn = 1 << numBits; ++numBits; }
    }
}

std::u16string LzString::Utf8ToUtf16(const std::string& s) {
    std::u16string out;
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp;
        int extra;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else { out.push_back(static_cast<char16_t>(c)); ++i; continue; } // invalid byte: keep as Latin-1
        if (i + extra >= n + 0 && extra > 0 && i + extra > n - 1) { out.push_back(static_cast<char16_t>(c)); ++i; continue; }
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok) { out.push_back(static_cast<char16_t>(c)); ++i; continue; }
        i += extra + 1;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
        } else {
            out.push_back(static_cast<char16_t>(cp));
        }
    }
    return out;
}

std::string LzString::Utf16ToUtf8(const std::u16string& s) {
    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = s[i++];
        if (cp >= 0xD800 && cp < 0xDC00 && i < s.size() && s[i] >= 0xDC00 && s[i] < 0xE000) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<uint32_t>(s[i++]) - 0xDC00);
        }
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
    return out;
}

} // namespace RpgMakerPlugin
