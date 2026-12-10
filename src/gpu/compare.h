// The compare task of vsg-gpu: two videos' pictures held against each other
// point by point, for the picture map (src/analysis/picture_map.h), which puts
// the subtitles of one release on the frames of an interlaced or telecined
// Source 1.
//
// No model is used: a picture is its brightness, 8 bits a point, and two
// pictures are as far apart as the mean of the differences of their points.
// The app sends pictures of one size (720 x 480, to which it has brought both
// videos); what it asks for is counted here because there is much of it (every
// stored frame of Source 1 against 21 frames of the other video).
//
//   vsg-gpu compare-session <request>
//
// <request> is a path (a file, or a shared memory block) holding JSON:
//
//   {"width": 720, "height": 480,
//    "frames": "...",        a block the app fills with pictures, one after the other,
//                            width * height bytes each, rows from the top
//    "others": "...",        a second such block (the other video's pictures of a compare)
//    "output": "...",        a block the worker fills with 32-bit floats
//    "memory_share": 0.75}   optional, as in correlate
//
// The worker says {"type":"reply","ready":true,...}. Each line on its standard
// input is then one piece of work, answered by a reply once the output block
// holds the numbers:
//
//   {"op": "stats", "stream": 0, "count": N}
//       N pictures in "frames", the next N of a video read in order (stream 0
//       or 1: the worker keeps each stream's last picture). For each picture
//       1351 numbers: the picture made small (30 rows of 45, each the mean of
//       a 16 x 16 square), then how much it differs from the picture before it
//       (the largest mean difference of an 8 x 8 square, squares 4 apart,
//       without the picture's edge of 16 points; 0 for a stream's first).
//
//   {"op": "rough", "count": N, "offsets": K}
//       where the two videos roughly lie against each other, from the small
//       pictures of all the stats so far (the worker keeps them). "frames"
//       holds N whole numbers of 64 bits (which pictures of stream 0), then
//       N * K of 32 bits (for each of them, at each of K offsets in time,
//       the picture of stream 1 opposite; below 0: none). Each small picture
//       is brought to its own mean and spread (a spread below 5 counts as
//       5). N * K numbers: the mean difference of the two small pictures, 3
//       where there is none.
//
//   {"op": "lay", "m": [a, 0, c, 0, e, f], "gain": k, "offset": o, "whole": false}
//       how the other video's picture lies on Source 1's, for the compares
//       that follow: Source 1's point (x, y) shows the other picture's point
//       (a*x + c, e*y + f), and the other picture's brightness b reads k*b + o.
//       whole: the picture is only moved by whole points (c and f rounded),
//       which moves it without making a new value of any point.
//
//   {"op": "compare", "count": N, "others": M, "base": [N numbers], "reach": 10}
//       N pictures of Source 1 in "frames", M of the other video in "others";
//       base[i] is which of the M is opposite picture i. For each picture
//       2 * (2*reach + 1) numbers: against the other pictures base[i]-reach ..
//       base[i]+reach, the mean difference of its even rows (its first half
//       as stored: the top field), then of its odd rows. Not a number where
//       there is no such picture among the M. The edge is left out (rows 16
//       to 459, columns 16 to 703).
//
// When the input ends the worker sends its result and exits.

#ifndef VSG_GPU_COMPARE_H
#define VSG_GPU_COMPARE_H

namespace vsg::gpu {

// Returns the worker's exit code; throws on a bad request or a torch failure.
int task_compare_session(const char *request_path);

} // namespace vsg::gpu

#endif
