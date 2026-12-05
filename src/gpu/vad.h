// The vad task of vsg-gpu: for a piece of audio, how likely it is that
// someone is speaking in each 32 ms of it, by the Silero VAD model (a
// TorchScript file, run as it is). Port of the model's use in the Python
// app's python/vsg_core/correction/stepping/silero_vad.py
// (detect_speech_regions): the model loaded on the CPU, its state reset,
// then one call for every whole piece of 512 samples but the last:
//
//     for i in range(0, len(audio) - 512, 512):
//         prob = model(audio[i : i + 512], 16000).item()
//
// The audio is mono, 32-bit floats, 16,000 samples a second (the app has
// ffmpeg decode it so). What the numbers mean (which pieces are speech,
// where a stretch of speech begins and ends) is the app's rule
// (src/stepping/speech.h), not the worker's.
//
// The model runs on the CPU, as in the Python app: it is 2 MB and takes a
// millisecond a piece, and the graphics card is not started for it.
//
//   vsg-gpu vad <request>
//
// <request> is a path (a file, or a shared memory block) holding JSON:
//
//   {"model": "...",                the TorchScript file (silero_vad.jit)
//    "audio": "...", "samples": N,  N 32-bit floats
//    "output": "..."}               one 32-bit float a piece is written here
//
// The result: {"type":"result","count":M,"load_seconds":0.1,"seconds":0.05}
//
// A search for the places to cut asks many times (every audio track at
// every place), and the model should be loaded once for all of them:
//
//   vsg-gpu vad-session <request>
//
//   {"model": "...",
//    "audio": "...",        a block the app fills with one piece of audio at a time
//    "output": "..."}       a block the worker fills with that piece's numbers
//
// The worker says {"type":"reply","ready":true,...} when the model is
// loaded. Each line on its standard input is then one piece of audio,
// {"samples": N}, answered by {"type":"reply","count":M} once the numbers
// are in the output block (the model's state is reset before each). When
// the input ends the worker sends its result and exits.

#ifndef VSG_GPU_VAD_H
#define VSG_GPU_VAD_H

namespace vsg::gpu {

// Returns the worker's exit code; throws on a bad request or a torch failure.
int task_vad(const char *request_path);
int task_vad_session(const char *request_path);

} // namespace vsg::gpu

#endif
