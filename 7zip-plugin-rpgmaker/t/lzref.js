// Literal JavaScript transcription of lz-string's _compress/_decompress (base64 variants), used as an
// independent cross-check of the C++ port. Usage: node t/lzref.js c|d <in> <out>
const fs = require('fs');
const keyStr = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";
function getBaseValue(c) { const i = keyStr.indexOf(c); return i < 0 ? undefined : i; }
function _compress(uncompressed, bitsPerChar, getCharFromInt) {
  if (uncompressed == null) return "";
  var i, value, context_dictionary = {}, context_dictionaryToCreate = {}, context_c = "", context_wc = "", context_w = "",
      context_enlargeIn = 2, context_dictSize = 3, context_numBits = 2, context_data = [], context_data_val = 0, context_data_position = 0, ii;
  const has = (o, k) => Object.prototype.hasOwnProperty.call(o, k);
  function push(bit) {
    context_data_val = (context_data_val << 1) | bit;
    if (context_data_position == bitsPerChar - 1) { context_data_position = 0; context_data.push(getCharFromInt(context_data_val)); context_data_val = 0; }
    else context_data_position++;
  }
  function writeNew(w) {
    if (w.charCodeAt(0) < 256) {
      for (i = 0; i < context_numBits; i++) push(0);
      value = w.charCodeAt(0);
      for (i = 0; i < 8; i++) { push(value & 1); value = value >> 1; }
    } else {
      value = 1;
      for (i = 0; i < context_numBits; i++) { push(value); value = 0; }
      value = w.charCodeAt(0);
      for (i = 0; i < 16; i++) { push(value & 1); value = value >> 1; }
    }
    context_enlargeIn--;
    if (context_enlargeIn == 0) { context_enlargeIn = Math.pow(2, context_numBits); context_numBits++; }
    delete context_dictionaryToCreate[w];
  }
  function writeCode(w) {
    if (has(context_dictionaryToCreate, w)) writeNew(w);
    else { value = context_dictionary[w]; for (i = 0; i < context_numBits; i++) { push(value & 1); value = value >> 1; } }
    context_enlargeIn--;
    if (context_enlargeIn == 0) { context_enlargeIn = Math.pow(2, context_numBits); context_numBits++; }
  }
  for (ii = 0; ii < uncompressed.length; ii += 1) {
    context_c = uncompressed.charAt(ii);
    if (!has(context_dictionary, context_c)) { context_dictionary[context_c] = context_dictSize++; context_dictionaryToCreate[context_c] = true; }
    context_wc = context_w + context_c;
    if (has(context_dictionary, context_wc)) context_w = context_wc;
    else {
      writeCode(context_w);
      context_dictionary[context_wc] = context_dictSize++;
      context_w = String(context_c);
    }
  }
  if (context_w !== "") writeCode(context_w);
  value = 2;
  for (i = 0; i < context_numBits; i++) { push(value & 1); value = value >> 1; }
  while (true) {
    context_data_val = (context_data_val << 1);
    if (context_data_position == bitsPerChar - 1) { context_data.push(getCharFromInt(context_data_val)); break; }
    else context_data_position++;
  }
  return context_data.join('');
}
function compressToBase64(input) {
  if (input == null) return "";
  var res = _compress(input, 6, a => keyStr.charAt(a));
  switch (res.length % 4) { default: case 0: return res; case 1: return res + "==="; case 2: return res + "=="; case 3: return res + "="; }
}
function _decompress(length, resetValue, getNextValue) {
  var dictionary = [], next, enlargeIn = 4, dictSize = 4, numBits = 3, entry = "", result = [], i, w, bits, resb, maxpower, power, c,
      data = { val: getNextValue(0), position: resetValue, index: 1 };
  for (i = 0; i < 3; i += 1) dictionary[i] = i;
  function read(n) {
    var b = 0, mp = Math.pow(2, n), p = 1;
    while (p != mp) {
      resb = data.val & data.position; data.position >>= 1;
      if (data.position == 0) { data.position = resetValue; data.val = getNextValue(data.index++); }
      b |= (resb > 0 ? 1 : 0) * p; p <<= 1;
    }
    return b;
  }
  switch (next = read(2)) {
    case 0: c = String.fromCharCode(read(8)); break;
    case 1: c = String.fromCharCode(read(16)); break;
    case 2: return "";
  }
  dictionary[3] = c; w = c; result.push(c);
  while (true) {
    if (data.index > length) return "";
    switch (c = read(numBits)) {
      case 0: dictionary[dictSize++] = String.fromCharCode(read(8)); c = dictSize - 1; enlargeIn--; break;
      case 1: dictionary[dictSize++] = String.fromCharCode(read(16)); c = dictSize - 1; enlargeIn--; break;
      case 2: return result.join('');
    }
    if (enlargeIn == 0) { enlargeIn = Math.pow(2, numBits); numBits++; }
    if (dictionary[c]) entry = dictionary[c];
    else if (c === dictSize) entry = w + w.charAt(0);
    else return null;
    result.push(entry);
    dictionary[dictSize++] = w + entry.charAt(0);
    enlargeIn--; w = entry;
    if (enlargeIn == 0) { enlargeIn = Math.pow(2, numBits); numBits++; }
  }
}
function decompressFromBase64(input) {
  if (input == null) return ""; if (input == "") return null;
  return _decompress(input.length, 32, i => getBaseValue(input.charAt(i)));
}
const [mode, inp, out] = process.argv.slice(2);
if (mode === 'c') fs.writeFileSync(out, compressToBase64(fs.readFileSync(inp, 'utf8')));
else { const r = decompressFromBase64(fs.readFileSync(inp, 'latin1')); if (r == null) process.exit(1); fs.writeFileSync(out, r, 'utf8'); }
