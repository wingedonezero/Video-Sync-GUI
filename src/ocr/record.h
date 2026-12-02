// What one read subtitle leaves in the report and in the debug folder: the
// pipeline's bookkeeping between reading a picture and writing the track.
//
// Port of the parts of OCRPipeline._process_subtitles_vlm
// (python/vsg_core/subtitles/ocr/pipeline.py) that call the report and the
// debugger: the pixel check's result, the three pictures, the groups, a
// Blu-ray subtitle's objects, the subtitle's texts, each line's unknown
// words and fixes, and one report entry per event.

#ifndef VSG_OCR_RECORD_H
#define VSG_OCR_RECORD_H

#include <vector>

#include "ocr/debug.h"
#include "ocr/reading.h"
#include "ocr/report.h"
#include "subtitles/image_subs.h"

namespace vsg::ocr {

// `image`: the picture that was read. `pgs_objects`: what read_picture was
// given (null for a DVD subtitle). `results`: what results_of made of the
// reading.
void record_subtitle(OcrReport &report, OcrDebugger &debugger, const subtitles::ImageSubtitle &subtitle,
                     const subtitles::RgbaImage &image, const std::vector<subtitles::PgsObject> *pgs_objects,
                     const Reading &reading, const std::vector<OcrResult> &results);

} // namespace vsg::ocr

#endif
