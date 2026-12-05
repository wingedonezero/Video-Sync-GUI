// Text files read the two ways the Python app's OCR code reads them, which
// differ in what survives a file that is not UTF-8:
//
//   path.read_text(encoding="utf-8")       the whole file or nothing
//   for line in open(path, encoding=...)   line by line: the lines before
//                                          the bad place are read
//
// Both read in text mode: "\r\n" and a lone "\r" count as line ends.

#ifndef VSG_OCR_TEXT_FILES_H
#define VSG_OCR_TEXT_FILES_H

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vsg::ocr {

// A file's bytes, or nothing when it cannot be opened.
std::optional<std::string> read_bytes(const std::string &path);
bool file_exists(const std::string &path);

// path.read_text(encoding="utf-8"): the text with every line end made
// "\n", or nothing when the file cannot be opened or is not UTF-8. A byte
// order mark is not taken off: it comes out as the character U+FEFF.
std::optional<std::string> read_text(const std::string &path);

// `for line in open(path, encoding="utf-8")`: the file's lines without
// their ends, as far as Python gets. Python decodes such a file 8,192 bytes
// at a time, so when a place in it is not UTF-8, every whole line before the
// 8,192 bytes that hold the bad place is read and the rest is lost, the
// start of that piece included. `failed` is set when that happened (or the
// file could not be opened).
std::vector<std::string> text_lines(const std::string &path, bool *failed = nullptr);
// The same of bytes already read.
std::vector<std::string> text_lines_of(std::string_view bytes, bool *failed = nullptr);

} // namespace vsg::ocr

#endif
