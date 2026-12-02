// Which files make a job. The user names sources: Source 1 (the reference)
// and any number of others, each a file or a folder. One file gives one job;
// a folder gives a job for every video in it, with the files of the same
// name in the other sources' folders (a batch).
//
// A port of the Python app's vsg_core/job_discovery.py (discover_jobs), of
// how its add-job dialog reads its fields (vsg_qt/add_job_dialog/ui.py,
// find_and_accept) and of the order its job queue puts newly added jobs in
// (vsg_qt/job_queue_dialog/logic.py: natural_sort_key, add_jobs).

#ifndef VSG_JOBS_DISCOVER_H
#define VSG_JOBS_DISCOVER_H

#include <string>
#include <vector>

#include "base/error.h"

namespace vsg::jobs {

struct Source {
    std::string name; // "Source 1", "Source 2", ...
    std::string path;
};

struct Job {
    std::vector<Source> sources; // Source 1 first, the others in the order given
};

struct Found {
    bool batch = false;  // Source 1 was a folder
    std::string folder;  // that folder (batch only)
    std::vector<Job> jobs;
    // sources that were named and are in no job, each with why (a warning)
    std::vector<Error> left_out;
};

// The jobs of sources given by position: paths[0] is Source 1, paths[1]
// Source 2, and so on. Space around a path is dropped and an empty one is a
// source not given (the numbers of the others stay). The jobs come in the
// order Python finds them: a batch's by the path of the Source 1 file.
Result<Found> discover_jobs(const std::vector<std::string> &paths);

// The order the queue shows newly added jobs in: by the Source 1 file's
// name, numbers in it by value ("Ep 2" before "Ep 10") and letters without
// regard to case; jobs the same by that rule keep their order.
void sort_for_queue(std::vector<Job> &jobs);

// Is a (file name of Source 1) before b in the queue's order?
bool queue_name_less(const std::string &a, const std::string &b);

} // namespace vsg::jobs

#endif
