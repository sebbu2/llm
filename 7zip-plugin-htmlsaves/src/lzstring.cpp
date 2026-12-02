// Port of lz-string (pieroxy) compressToBase64 / decompressFromBase64.
// Operates on UTF-16 code units like the JS original; I/O is UTF-8 bytes.
#include "savefmt.h"
#include <unordered_map>

namespace savefmt {
namespace {

const char *kAlpha = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";

bool utf8ToUtf16(const Bytes &in, std::u16string &out) {
  out.clear();
  size_t i = 0, n = in.size();
  while (i < n) {
    uint32_t c = in[i];
    int extra = 0;
    if (c < 0x80) extra = 0;
    else if ((c >> 5) == 6) { c &= 0x1F; extra = 1; }
    else if ((c >> 4) == 14) { c &= 0x0F; extra = 2; }
    else if ((c >> 3) == 30) { c &= 0x07; extra = 3; }
    else return false;
    for (int k = 1; k <= extra; k++) {
      if (i + k >= n || (in[i + k] & 0xC0) != 0x80) return false;
      c = (c << 6) | (in[i + k] & 0x3F);
    }
    i += extra + 1;
    if (c >= 0x10000) {
      c -= 0x10000;
      out.push_back(char16_t(0xD800 + (c >> 10)));
      out.push_back(char16_t(0xDC00 + (c & 0x3FF)));
    } else out.push_back(char16_t(c));
  }
  return true;
}

void utf16ToUtf8(const std::u16string &in, Bytes &out) {
  out.clear();
  for (size_t i = 0; i < in.size(); i++) {
    uint32_t c = in[i];
    if (c >= 0xD800 && c < 0xDC00 && i + 1 < in.size() && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000) {
      c = 0x10000 + ((c - 0xD800) << 10) + (in[i + 1] - 0xDC00);
      i++;
    }
    if (c < 0x80) out.push_back(uint8_t(c));
    else if (c < 0x800) { out.push_back(0xC0 | (c >> 6)); out.push_back(0x80 | (c & 63)); }
    else if (c < 0x10000) { out.push_back(0xE0 | (c >> 12)); out.push_back(0x80 | ((c >> 6) & 63)); out.push_back(0x80 | (c & 63)); }
    else { out.push_back(0xF0 | (c >> 18)); out.push_back(0x80 | ((c >> 12) & 63)); out.push_back(0x80 | ((c >> 6) & 63)); out.push_back(0x80 | (c & 63)); }
  }
}

struct BitWriter {
  std::string out;
  int val = 0, pos = 0;
  void bit(int b) {
    val = (val << 1) | b;
    if (pos == 5) { pos = 0; out.push_back(kAlpha[val]); val = 0; } else pos++;
  }
  void bits(int value, int n) { for (int i = 0; i < n; i++) { bit(value & 1); value >>= 1; } }
};

}  // namespace

bool lzCompressBase64(const Bytes &inUtf8, Bytes &out) {
  std::u16string s;
  if (!utf8ToUtf16(inUtf8, s)) return false;
  BitWriter w;
  std::unordered_map<std::u16string, int> dict;
  std::unordered_map<char16_t, bool> toCreate;
  std::u16string cur;
  int enlargeIn = 2, dictSize = 3, numBits = 2;

  auto bump = [&]() { if (--enlargeIn == 0) { enlargeIn = 1 << numBits; numBits++; } };
  auto emitW = [&](const std::u16string &wv) {
    auto it = (wv.size() == 1) ? toCreate.find(wv[0]) : toCreate.end();
    if (it != toCreate.end()) {
      char16_t ch = wv[0];
      if (ch < 256) { w.bits(0, numBits); w.bits(ch, 8); }
      else { w.bits(1, numBits); w.bits(ch, 16); }
      bump();
      toCreate.erase(it);
    } else {
      w.bits(dict[wv], numBits);
    }
    bump();
  };

  for (char16_t c : s) {
    std::u16string cs(1, c);
    if (!dict.count(cs)) { dict[cs] = dictSize++; toCreate[c] = true; }
    std::u16string wc = cur + c;
    if (dict.count(wc)) cur = wc;
    else {
      emitW(cur);
      dict[wc] = dictSize++;
      cur = cs;
    }
  }
  if (!cur.empty()) emitW(cur);
  w.bits(2, numBits);
  while (true) {
    w.val <<= 1;
    if (w.pos == 5) { w.out.push_back(kAlpha[w.val]); break; }
    w.pos++;
  }
  switch (w.out.size() % 4) { case 1: w.out += "==="; break; case 2: w.out += "=="; break; case 3: w.out += "="; break; }
  out.assign(w.out.begin(), w.out.end());
  return true;
}

bool lzDecompressBase64(const Bytes &in, Bytes &outUtf8) {
  int rev[256];
  for (int &r : rev) r = -1;
  for (int i = 0; i < 65; i++) rev[(uint8_t)kAlpha[i]] = i;
  std::vector<int> v;
  for (uint8_t ch : in) { if (rev[ch] >= 0) v.push_back(rev[ch]); }
  if (v.empty()) return false;

  size_t index = 1;
  int val = v[0], position = 32;
  auto readBits = [&](int n, int &bits) -> bool {
    bits = 0;
    for (int p = 0; p < n; p++) {
      int r = val & position;
      position >>= 1;
      if (position == 0) {
        position = 32;
        if (index > v.size()) return false;
        val = index < v.size() ? v[index] : 0;
        index++;
      }
      bits |= (r > 0 ? 1 : 0) << p;
    }
    return true;
  };

  std::vector<std::u16string> dict(3);
  for (int i = 0; i < 3; i++) dict[i] = std::u16string(1, char16_t(i));
  int enlargeIn = 4, numBits = 3, bits;
  std::u16string result, w, entry;

  if (!readBits(2, bits)) return false;
  int next = bits;
  char16_t c;
  if (next == 0) { if (!readBits(8, bits)) return false; c = char16_t(bits); }
  else if (next == 1) { if (!readBits(16, bits)) return false; c = char16_t(bits); }
  else if (next == 2) { outUtf8.clear(); return true; }
  else return false;
  dict.push_back(std::u16string(1, c));
  w = std::u16string(1, c);
  result += w;

  while (true) {
    if (index > v.size()) return false;
    if (!readBits(numBits, bits)) return false;
    int cc = bits;
    if (cc == 0) {
      if (!readBits(8, bits)) return false;
      dict.push_back(std::u16string(1, char16_t(bits)));
      cc = int(dict.size()) - 1; enlargeIn--;
    } else if (cc == 1) {
      if (!readBits(16, bits)) return false;
      dict.push_back(std::u16string(1, char16_t(bits)));
      cc = int(dict.size()) - 1; enlargeIn--;
    } else if (cc == 2) {
      utf16ToUtf8(result, outUtf8);
      return true;
    }
    if (enlargeIn == 0) { enlargeIn = 1 << numBits; numBits++; }
    if (cc < int(dict.size())) entry = dict[cc];
    else if (cc == int(dict.size())) entry = w + w[0];
    else return false;
    result += entry;
    dict.push_back(w + entry[0]);
    enlargeIn--;
    w = entry;
    if (enlargeIn == 0) { enlargeIn = 1 << numBits; numBits++; }
  }
}

}  // namespace savefmt
