// The describe task of vsg-gpu: a descriptor for each of a list of pictures,
// a short row of numbers that is alike for alike pictures. The frame matcher
// of video-verified sync compares two videos by them (src/analysis/frame_match.h).
// Port of the two backends in use of the Python app's
//   python/vsg_core/subtitles/sync_mode_plugins/video_verified/backends/
//     sscd_mixup.py   (load, _extract_features)
//     phash.py        (_dct_ii_matrix, load, _extract_descriptors)
//
// Both take a picture as its R, G and B planes of 8-bit values (what
// src/media/frames.h gives), turn each value into a 32-bit float between 0
// and 1, and bring the picture to a small square on the GPU (torch's bilinear
// interpolate, corners not aligned):
//
//   sscd_mixup   320 x 320; the three colours brought to ImageNet's mean and
//                spread; Meta's SSCD "disc_mixup" network, a TorchScript file
//                run as it is. 512 numbers a picture.
//   phash        4 x hash_size a side (at least 32); grey by the BT.601
//                weights; a cosine transform of the square, of which the
//                lowest hash_size x hash_size terms are kept; each term is a
//                bit: above the median of all of them but the first, or not.
//                hash_size * hash_size numbers a picture, each +1 or -1
//                divided by hash_size, so a row has length 1.
//
// Pictures are put through in batches as the Python backends put them: `batch`
// at a time in the order given, the rest at the end. (A network's numbers can
// depend on how many pictures share a batch, so the batches are the same.)
//
//   vsg-gpu describe <request>
//
// <request> is a path (a file, or a shared memory block) holding JSON:
//
//   {"backend": "sscd_mixup",              or "phash"
//    "model": "...",                       sscd_mixup: the TorchScript file
//    "hash_size": 32,                      phash: 4 or more
//    "frames": {"path": "...", "count": N, "width": W, "height": H},
//                                          N pictures one after the other, each its R, G and
//                                          B planes, W * H bytes a plane, rows from the top
//    "batch": 32,
//    "output": "...",                      N * dim 32-bit floats are written here
//    "memory_share": 0.75}                 optional, as in correlate
//
// The result:
//
//   {"type":"result","device":"cuda","dim":512,"count":N,"load_seconds":1.9,"seconds":0.8}
//
// A whole match asks for descriptors many times (two windows at every place
// of the video), and the model should be made ready once for all of them:
//
//   vsg-gpu describe-session <request>
//
//   {"backend": ..., "model": ..., "hash_size": ..., "memory_share": ...,   as above
//    "frames": "...",        a block the app fills with one batch of pictures at a time
//    "output": "..."}        a block the worker fills with that batch's descriptors
//
// The worker says {"type":"reply","ready":true,"dim":512,...} when the model
// is ready. Each line on its standard input is then one batch, already as
// large as the app wants it (the app forms the batches, so that they are the
// Python backend's):
//
//   {"count": 32, "width": W, "height": H}
//
// answered by {"type":"reply","count":32,"seconds":0.2} once the descriptors
// are in the output block. When the input ends the worker sends its result
// (how many batches and pictures it did) and exits.

#ifndef VSG_GPU_DESCRIBE_H
#define VSG_GPU_DESCRIBE_H

namespace vsg::gpu {

// Returns the worker's exit code; throws on a bad request or a torch failure.
int task_describe(const char *request_path);
int task_describe_session(const char *request_path);

} // namespace vsg::gpu

#endif
