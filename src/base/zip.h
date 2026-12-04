// A zip file written from files on disk: each under a name, deflated, as
// Python's zipfile writes one with ZIP_DEFLATED (what the Python app zips a
// batch's logs with). Any unzip reads it. Files of 4 GiB and more, and more
// than 65,535 of them, are refused (no zip64).
//
// The only file of base that includes zlib.

#ifndef VSG_BASE_ZIP_H
#define VSG_BASE_ZIP_H

#include <string>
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

} // namespace vsg

#endif
