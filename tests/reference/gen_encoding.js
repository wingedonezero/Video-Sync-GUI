// Reference for src/base/encoding.cpp: a web browser's own decoder (TextDecoder,
// which implements the Encoding Standard) gives the answers.
//
// Run in a browser's console on https://encoding.spec.whatwg.org/ (a page
// served over https, which the hashing needs) and put the lines it prints
// into tests/data/encoding.json. That file was made this way with Chrome 156.
//
// Every text gets a decoder of its own: a decoder used again can carry what
// one text left unfinished into the next.
//
// For every encoding of the standard that is for reading text:
//   pairs    every single byte and every pair of bytes, each decoded on its own
//   random   20,000 byte strings of 1 to 8 bytes from a fixed generator, rich in
//            the bytes the decoders treat specially (escapes, lead bytes, edges)
// and
//   gb18030 "four"      every four-byte sequence of its four-byte form
//   EUC-JP "three"      every three-byte sequence (8F and two bytes from A1 to FE)
//   ISO-2022-JP "escapes"  every pair of bytes after each of its five escapes
// Each is kept as the SHA-256 of the answers joined by line feeds, as UTF-8.
// `vsg-unit encoding` builds the same inputs and the same digest.
//
// The file's single texts ("op": "text") were asked one at a time the same
// way: hex(new TextEncoder().encode(new TextDecoder(name).decode(bytes))).
// They are for what no sweep reaches: two ISO-2022-JP escape sequences in a
// row, and the places where the browser leaves the standard's text.
//
// Chrome 156 leaves the standard's text in four places (tests/test_encoding.py
// quotes the text for each). What is done about each here:
//   Big5         the four byte pairs that are a letter with a combining mark
//                come out as two wrong characters: put right below (big5Fix)
//   EUC-JP       after a failed three-byte sequence the next two-byte character
//                is read from the wrong table: "random" leaves out texts with 8F
//   ISO-2022-JP  after a broken escape the second of its bytes is dropped when
//                it is no valid byte: "random" leaves out texts with one
//   ISO-2022-JP  an escape cut short by the end of the text has its byte read
//                as ASCII whatever mode the text was in: "escapes" leaves out
//                the six such texts in katakana and two-byte mode
const names = ["UTF-8","IBM866","ISO-8859-2","ISO-8859-3","ISO-8859-4","ISO-8859-5","ISO-8859-6","ISO-8859-7","ISO-8859-8","ISO-8859-8-I","ISO-8859-10","ISO-8859-13","ISO-8859-14","ISO-8859-15","ISO-8859-16","KOI8-R","KOI8-U","macintosh","windows-874","windows-1250","windows-1251","windows-1252","windows-1253","windows-1254","windows-1255","windows-1256","windows-1257","windows-1258","x-mac-cyrillic","GBK","gb18030","Big5","EUC-JP","ISO-2022-JP","Shift_JIS","EUC-KR","UTF-16BE","UTF-16LE"];
const hex = buf => Array.from(new Uint8Array(buf)).map(b => b.toString(16).padStart(2, "0")).join("");
async function digest(parts) { return hex(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(parts.join("\n")))); }
const pool = [0x1B,0x24,0x28,0x42,0x4A,0x49,0x40,0x0E,0x0F,0x30,0x35,0x39,0x80,0x81,0x8E,0x8F,0xA0,0xA1,0xDF,0xFE,0xFF,0x7E,0x7F,0x5C,0xD8,0xDC,0x00,0x41];
function randomInputs(count) {
  let x = 20261114 >>> 0; const next = () => (x = (Math.imul(x, 1664525) + 1013904223) >>> 0);
  const out = [];
  for (let n = 0; n < count; n++) {
    const length = 1 + ((next() >>> 16) % 8); const bytes = new Uint8Array(length);
    for (let i = 0; i < length; i++) { const v = next() >>> 16; bytes[i] = (v & 3) === 0 ? pool[(v >>> 2) % pool.length] : (v >>> 2) & 0xFF; }
    out.push(bytes);
  }
  return out;
}
const big5Fix = s => s.replaceAll("\u0093\uDF04", "Ê̄").replaceAll("\u0093\uDF0C", "Ê̌").replaceAll("³\uDF04", "ê̄").replaceAll("³\uDF0C", "ê̌");
const decode = (name, bytes) => { const s = new TextDecoder(name, {ignoreBOM: true}).decode(bytes); return name === "Big5" ? big5Fix(s) : s; };
const brokenEscape = b => { for (let i = 0; i + 2 < b.length; i++) { if (b[i] !== 0x1B) continue; const l = b[i + 1], f = b[i + 2]; if (l === 0x28 && !(f === 0x42 || f === 0x4A || f === 0x49)) return true; if (l === 0x24 && !(f === 0x40 || f === 0x42)) return true; } return false; };
const random = randomInputs(20000);
const lines = [];
for (const name of names) {
  const pairs = [];
  for (let a = 0; a < 256; a++) pairs.push(decode(name, new Uint8Array([a])));
  for (let a = 0; a < 256; a++) for (let b = 0; b < 256; b++) pairs.push(decode(name, new Uint8Array([a, b])));
  lines.push(name + " pairs " + await digest(pairs));
  const kept = name === "EUC-JP" ? random.filter(b => !b.includes(0x8F)) : name === "ISO-2022-JP" ? random.filter(b => !brokenEscape(b)) : random;
  lines.push(name + " random (" + kept.length + " texts) " + await digest(kept.map(bytes => decode(name, bytes))));
}
const four = [];
for (let a = 0x81; a <= 0xFE; a++) for (let b = 0x30; b <= 0x39; b++) for (let c = 0x81; c <= 0xFE; c++) for (let e = 0x30; e <= 0x39; e++) four.push(decode("gb18030", new Uint8Array([a, b, c, e])));
lines.push("gb18030 four " + await digest(four));
const three = []; for (let a = 0xA1; a <= 0xFE; a++) for (let b = 0xA1; b <= 0xFE; b++) three.push(decode("EUC-JP", new Uint8Array([0x8F, a, b])));
lines.push("EUC-JP three " + await digest(three));
const escapes = [];
[[0x1B,0x28,0x42],[0x1B,0x28,0x4A],[0x1B,0x28,0x49],[0x1B,0x24,0x40],[0x1B,0x24,0x42]].forEach((e, mode) => { for (let a = 0; a < 256; a++) for (let b = 0; b < 256; b++) { if (mode >= 2 && a === 0x1B && (b === 0x24 || b === 0x28)) continue; escapes.push(decode("ISO-2022-JP", new Uint8Array([...e, a, b]))); } });
lines.push("ISO-2022-JP escapes (" + escapes.length + " texts) " + await digest(escapes));
// every label of the standard's encodings.json must name the same encoding in the browser
const labels = await (await fetch("/encodings.json")).json(); let wrong = 0, count = 0;
for (const group of labels) for (const e of group.encodings) for (const label of e.labels) { count++; let got; try { got = new TextDecoder(label).encoding; } catch (err) { got = "refused"; } if (got !== e.name.toLowerCase() && !(e.name === "replacement" && got === "refused")) wrong++; }
lines.push(count + " labels, " + wrong + " that the browser reads as another encoding");
lines.push(navigator.userAgent);
console.log(lines.join("\n"));
