// The separate task of vsg-gpu: one voice-or-music stem of a mono signal,
// for correlating two tracks whose mixes differ (a dub against the original
// language). Port of what the Python app does with the audio-separator
// library for an HTDemucs model:
//
//   python/vsg_core/analysis/source_separation.py   the worker script in it
//   audio_separator/separator/architectures/demucs_separator.py
//   audio_separator/separator/uvr_lib_v5/demucs/apply.py
//   audio_separator/separator/common_separator.py   (write_audio_pydub)
//
// The worker does a window of the track at a time, as the app tells it to
// (which windows: src/analysis/separation.h). For each window:
//
//   1. the mono signal twice makes a stereo mix; it is brought to mean 0 and
//      spread 1;
//   2. the model is run over it twice, the mix moved by a different part of
//      half a second each time, and the two answers averaged ("shifts"). Each
//      run cuts the mix into segments the length the model was trained on,
//      a quarter overlapping, and blends their answers with weights that
//      are largest in a segment's middle;
//   3. every stem is brought back to the mix's own level, lowered to a peak
//      of 0.9 when it is above, and cut to 16-bit numbers; the two channels
//      of a stem are averaged; the answer is the vocals stem, or the sum of
//      the others ("instrumental").
//
// Only the window's own part of the answer is kept; the rest was context.
//
//   vsg-gpu separate <request>
//
// <request> is a path (a file, or a shared memory block) holding JSON:
//
//   {"weights": "...",                      the model's weights file
//    "input": {"path": "...", "samples": N},   mono 32-bit float samples
//    "output": "...",                       N 32-bit floats are written here
//    "target": "vocals",                    or "instrumental"
//    "windows": [{"start": 0, "end": E, "from": 0, "to": T}, ...],
//                                           samples [start, end) of the answer come from
//                                           running the model over samples [from, to)
//    "memory_share": 0.75,                  optional, as in correlate
//    "stems_dir": "..."}                    optional, for checks: every window's stems as the
//                                           model gave them are written there
//
// The result:
//
//   {"type":"result","device":"cuda","sources":["drums","bass","other","vocals"],
//    "failed": null,
//    "windows":[{"peaks":{"bass":0.41,"drums":0.2,"other":0.5,"vocals":0.93}}, ...]}
//
// "failed" is null when every window was done. Otherwise the output is not to
// be used, and it says which window and why:
//
//   {"window": 2, "reason": "silent_input"}          every sample of the window is 0
//   {"window": 2, "reason": "flat_input"}            the window has no spread (or numbers that are not finite)
//   {"window": 2, "reason": "silent_stem", "stem": "vocals"}   a stem the answer needs peaks below 0.000001
//   {"window": 2, "reason": "not_finite", "stem": "drums"}     a stem holds a number that is not finite
//
// Where the Python app's separation fails (it then correlates the audio as
// it was), this one fails: a silent window, a flat one, a needed stem too
// quiet to be written.
//
// Three differences from the Python app, on purpose (docs/plans/native-rewrite.md):
// the two shifts are fixed, not drawn at random, so the same audio gives the
// same answer every time; attention uses plain matrix products
// (htdemucs.cpp); and a stem holding a number that is not finite is refused
// ("not_finite"), where Python writes whatever such a number turns into.
#ifndef VSG_GPU_SEPARATE_H
#define VSG_GPU_SEPARATE_H

namespace vsg::gpu {

// Returns the worker's exit code; throws on a bad request or a torch failure.
int task_separate(const char *request_path);

} // namespace vsg::gpu

#endif
