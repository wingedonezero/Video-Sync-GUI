// The OCR dictionary editor, for a front end: what the editor shows is the
// engine's answer (Engine::ocr_dictionaries, an EventOcrDictionaries), and
// every button is a step sent with that call. One thing is asked on the
// spot, because it is asked at every key typed and reads one small file:
// which words of a word list a filter text leaves. It holds nothing and
// runs nothing, so it is a plain call: what it does is in ocr/dict_edit.h.

#ifndef VSG_ENGINE_DICTIONARIES_H
#define VSG_ENGINE_DICTIONARIES_H

#include "ocr/dict_edit.h"

namespace vsg::dicts {

using ocr::PlainList;  // the user dictionary, the names
using ocr::words_view; // a word list's words, which of them a filter text leaves, and its count line
using ocr::WordsView;

} // namespace vsg::dicts

#endif
