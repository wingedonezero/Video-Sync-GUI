// A stepped source's analysis kept for the correction: every window's
// result, the groups of delays and the windows that fell into none, as a
// file in the job's work folder. Port of
// python/vsg_core/correction/stepping/data_io.py; the file is the Python
// app's, byte for byte (`<work folder>/stepping_data/<source>_<track>.json`).
//
// The correction reads the file back instead of correlating the source
// again; `vsg stepping` reads it for each of the correction's parts.

#ifndef VSG_STEPPING_DATA_IO_H
#define VSG_STEPPING_DATA_IO_H

#include <span>
#include <string>
#include <string_view>

#include "base/error.h"
#include "stepping/types.h"

namespace vsg::stepping {

// "Source_2_1.json": the source's name with its spaces made underscores, and the track.
std::string stepping_data_file_name(std::string_view source_key, int64_t track_id);

// The file's text.
std::string stepping_data_text(std::string_view source_key, int64_t track_id,
                               std::span<const analysis::WindowResult> windows, const analysis::Diagnosis &diagnosis);

// Written into `<temp_dir>/stepping_data/` (made when not there); the file's path.
Result<std::string> save_stepping_data(const std::string &temp_dir, std::string_view source_key, int64_t track_id,
                                       std::span<const analysis::WindowResult> windows,
                                       const analysis::Diagnosis &diagnosis);
// The same text into a file of one's own choosing (`vsg correlate --stepping-data`).
Result<void> write_stepping_data(const std::string &path, std::string_view source_key, int64_t track_id,
                                 std::span<const analysis::WindowResult> windows, const analysis::Diagnosis &diagnosis);

// Read back. A file from before the windows in no group were kept has none.
Result<SteppingData> parse_stepping_data(std::string_view text);
Result<SteppingData> load_stepping_data(const std::string &path);

} // namespace vsg::stepping

#endif
