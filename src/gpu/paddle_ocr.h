// The ocr task of vsg-gpu: PaddleOCR-VL 1.5 reading the text of a subtitle
// picture. The network is written here on torch's own operations and reads
// the model's files as they are downloaded (model.safetensors and
// tokenizer.json): no Python, no conversion step.
//
// Port of the Python app's engine "paddleocr-vl-native":
//   python/vsg_core/subtitles/ocr/vlm_backends/paddleocr_vl_torch.py
//       (_generate, spotting_direct, ocr_single; the picture laid on black
//        is annotator.py's rgba_to_rgb_on_black)
// and of what that file calls in the transformers package (5.17):
//   models/paddleocr_vl/image_processing_paddleocr_vl.py   the picture's way in
//   models/paddleocr_vl/modeling_paddleocr_vl.py           the network
//   the tokenizers package's BPE model and decoder, as tokenizer.json sets them up
//
// What happens to one picture:
//   1. The full frame (R, G, B, A) is laid on black: each colour value times
//      alpha over 255, in 32-bit floats, cut to a whole number.
//   2. It is resized so that both sides are multiples of 28 and the area is
//      between 112,896 and 1,003,520 pixels (torch's bicubic resize with
//      antialiasing, on the 8-bit values), brought to -1..1, and cut into
//      patches of 14 x 14.
//   3. The vision encoder (27 layers) turns the patches into vectors; the
//      projector merges each 2 x 2 block of them into one vector the
//      language model reads as a token.
//   4. The language model (18 layers) is given "User: <the picture>Spotting:"
//      (or "OCR:") and writes its answer a token at a time, always the most
//      likely one, until it ends the answer or has written 512.
//
// "Spotting:" answers with lines of text, each followed by eight position
// tokens (the corners of its box in thousandths of the frame); "OCR:" with
// the text alone.
//
// Two things are not as the Python app runs the model, so that the answer
// does not depend on the torch build or on a file of tuning choices (see
// "PaddleOCR-VL in C++" in docs/plans/native-rewrite.md):
//   * attention is computed from plain matrix products (what transformers
//     calls "eager"), not by the GPU library's fused kernel;
//   * torch's kernel auto-tuning is left off.
//
//   vsg-gpu ocr <request>
//
// <request> is a path (a file, or a shared memory block) holding JSON:
//
//   {"model": "...",                 model.safetensors
//    "tokenizer": "...",             tokenizer.json
//    "frames": {"path": "...",       the pictures one after the other, each width * height * 4
//               "items": [{"width": W, "height": H, "task": "spotting"}, ...]},   bytes (R, G, B, A), rows from the top
//    "max_new_tokens": 512,          optional
//    "stages": "...",                optional: a folder; what the picture is at each stage is written
//                                    there (NNNN_rgb.bin, _resized.bin, _pixels.bin, _projector.bin,
//                                    _logits0.bin), for checking against the Python model
//    "taps": true,                   optional, with "stages": every layer's value as well (NNNN_tap_<name>.bin)
//    "decode": [[ids], ...],         optional: token lists to turn into text
//    "memory_share": 0.75}           optional, as in correlate
//
// The result:
//
//   {"type":"result","device":"cuda","load_seconds":1.2,
//    "items":[{"prefix":[...],"image_tokens":442,"suffix":[...],   the prompt's token ids
//              "resized":[476,728],"grid":[34,52],
//              "ids":[...],             the answer's token ids, the end token included when it was written
//              "text":"...",            the answer as text, position tokens and end token as they are
//              "seconds":0.3}, ...],
//    "decoded":["...", ...]}

#ifndef VSG_GPU_PADDLE_OCR_H
#define VSG_GPU_PADDLE_OCR_H

namespace vsg::gpu {

// Returns the worker's exit code; throws on a bad request, a file that is
// not the model's, or a torch failure.
int task_ocr(const char *request_path);

//   vsg-gpu ocr-session <request>
//
// The same for a whole track: the model is made ready once, then every line
// read from standard input is one picture to read, answered in turn (the
// app decides the next question from the last answer: a picture nothing was
// read from is asked again for its text alone). The request:
//
//   {"model": "...", "tokenizer": "...",
//    "frames": "...",                a shared block the app writes each picture into (R, G, B, A)
//    "frames_bytes": N,              its size: the largest picture's width * height * 4
//    "max_new_tokens": 512, "memory_share": 0.75}     optional, as above
//
// First a reply {"ready":true,"device":"cuda","load_seconds":1.2}; then for
// each line {"width":W,"height":H,"task":"spotting"} (or "ocr") a reply
// {"text":"...","tokens":31,"seconds":0.4}; at the end of input the result
// {"type":"result","device":"cuda","count":N,"seconds":S}.
int task_ocr_session(const char *request_path);

} // namespace vsg::gpu

#endif
