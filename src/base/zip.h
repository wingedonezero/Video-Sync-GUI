// A zip file written from files on disk: each under a name, deflated, as
// Python's zipfile writes one with ZIP_DEFLATED (what the Python app zips a
// batch's logs with). Any unzip reads it. Files of 4 GiB and more, and more
// than 65,535 of them, are refused (no zip64).
//
// And a gzip file read (the JMdict dictionary comes as one).
//
// The only file of base that includes zlib.

#ifndef VSG_BASE_ZIP_H
#define VSG_BASE_ZIP_H

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"

namespace vsg {

struct ZipEntry {
    std::string name; // the name inside the zip ("a.log", "folder/b.txt")
    std::string path; // the file on disk
};

// Writes `zip_path` (replacing a file of that name) with every entry in the
// order given; each keeps its file's time of last change. Fails with
// ZipWriteFailed, and leaves no half-written zip behind.
Result<void> write_zip(const std::string &zip_path, const std::vector<ZipEntry> &entries);

// A gzip file unpacked piece by piece, as Python's gzip.open reads one:
// every member of the file one after the other (zero bytes between and
// after them are passed over); a file of no bytes holds nothing. `on_bytes`
// is given each piece and says whether to go on. Fails with GzipUnreadable
// when the file cannot be opened, is no gzip file, ends before its end
// mark or does not have the checksum it states; what was unpacked before
// the fault has been handed over by then.
Result<void> read_gzip(const std::string &path, const std::function<bool(std::string_view)> &on_bytes);

} // namespace vsg

#endif
