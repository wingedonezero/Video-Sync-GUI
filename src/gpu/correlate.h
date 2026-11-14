// The correlate task of vsg-gpu: the delay between two pieces of audio, one
// window at a time. Port of the per-window maths of the Python app's
// python/vsg_core/analysis/correlation/ (gpu_correlation.py and methods/).
//
// The worker does only what needs the GPU. Which windows are correlated, the
// silence check, rounding a delay to whole milliseconds and what counts as a
// match stay in the app (src/analysis), where they can be tested without a
// GPU.
//
//   vsg-gpu correlate <request>
//
// <request> is a path (a file, or a shared memory block) holding JSON:
//
//   {"rate": 48000,                  samples per second of both signals
//    "window": 480000,               samples per window
//    "ref": {"path": "...", "samples": N},   mono 32-bit float samples
//    "tgt": {"path": "...", "samples": M},
//    "starts": [0, 96000, ...],      first sample of each window, in both
//    "methods": ["gcc_phat", "scc"], which methods to run on every window: scc, gcc_phat,
//                                    gcc_scot, gcc_whiten, onset, spectrogram
//    "scc_peak_fit": false,          SCC only: refine the peak between samples
//    "memory_share": 0.75,           optional: the most of the card's memory
//                                    this worker may take, 0 to 1
//    "float64": false}               optional, for measurements: every step in
//                                    64-bit floats instead of 32-bit (the app
//                                    never asks for it)
//
// The result has one entry per method, in the order asked for, each with one
// delay (milliseconds: what the second signal must be moved by to line up
// with the first, so negative when its sound comes later) and one confidence
// (0 to 100) per window:
//
//   {"type":"result","device":"cuda","runs":[{"method":"gcc_phat","delay_ms":[...],"confidence":[...],
//                                                    "seconds":1.2}, ...]}
//
// "seconds" is the time the method took over all windows.
//
// A number that is not finite is sent as null.

#ifndef VSG_GPU_CORRELATE_H
#define VSG_GPU_CORRELATE_H

namespace vsg::gpu {

// Returns the worker's exit code; throws on a bad request or a torch failure.
int task_correlate(const char *request_path);

} // namespace vsg::gpu

#endif
