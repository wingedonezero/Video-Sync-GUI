// Message numbers. Every warning and error the program reports carries one,
// so a line in a log can be searched for and a test can check for the exact
// message instead of matching text. Numbers are grouped by module in
// hundreds and are never reused; add new ones at the end of a group.

#ifndef VSG_BASE_MSG_H
#define VSG_BASE_MSG_H

namespace vsg {

enum class Msg : int {
    None = 0,

    // 100: settings
    SettingsFileUnreadable = 100,
    SettingsFileInvalid = 101,
    SettingRemoved = 102,
    SettingAdded = 103,
    SettingBadValue = 104,
    SettingUnknown = 105,
    SettingsFileWriteFailed = 106,
    SettingsFileWritten = 107,

    // 120: files
    FileUnreadable = 120,
    FileWriteFailed = 121,
    SharedMemoryFailed = 122,
    FolderNotMade = 123, // a folder the app keeps things in could not be made

    // 200: processes and external tools
    ProcessStartFailed = 200,
    ProcessKilledBySignal = 201,
    ProcessExitNonZero = 202,
    ToolNotFound = 203,
    ToolVersionUnreadable = 204,
    ToolCancelled = 205,

    // 300: media
    MediaOpenFailed = 300,
    MediaNoStreamInfo = 301,
    MkvInfoUnreadable = 302,
    MkvInfoInvalid = 303,
    FrameIndexFailed = 304, // a video's frames could not be indexed (unreadable, no video track, cannot be decoded)
    FrameIndexCancelled = 305,
    FrameReadFailed = 306, // one picture of a video could not be given (not decoded, a pixel format or colour marking
                           // that cannot be turned into RGB)

    SubtitleDrawFailed = 307, // subtitles could not be drawn on a picture (libass not started, a script it cannot read)
    TrackContentFailed = 308, // a file's tracks could not be read to their end for their checksums

    // 400: GPU worker
    GpuWorkerMissing = 400,
    GpuWorkerCrashed = 401,
    GpuWorkerBadMessage = 402,
    GpuWorkerFailed = 403,

    // 500: mux
    MuxItemMissingPath = 500,
    MuxPlanUnreadable = 501,
    MuxPlanInvalid = 502,
    ChaptersInvalid = 503, // a chapter file is no chapter file (no XML, a time that is no time): no chapters are used
    ChaptersNotUsed = 504, // the chapters asked for are not the ones used (another source's refused, none found)
    ExtractNoStreamInfo = 510,
    ExtractFailed = 511,
    ExtractVerificationFailed = 512,
    ExtractAcmFailed = 513,
    ZipWriteFailed = 514,     // a zip file could not be written (a file to put in it cannot be read, it is too large)
    GzipUnreadable = 515,     // a gzip file cannot be opened, is no gzip file, is cut short or damaged
    FontSameInTwoFiles = 516, // two font files of a job say they are the same font and differ: both are attached
    AuditFinding = 520,       // a check of the final audit found something in the output (the line says what)
    AuditRemark = 521,        // a warning or an error the final audit says that is not counted as a finding

    // 550: jobs
    JobsSource1Missing = 550,         // no path was given for Source 1
    JobsSource1NotFound = 551,        // Source 1's path does not exist
    JobsSource1NotFileOrFolder = 552, // Source 1 is neither a file nor a folder
    JobsSourcesMixed = 553,           // Source 1 is a folder and another source is a file
    JobsSourceUnreadable = 554,       // a source's path or folder cannot be looked at (no permission, a read error)
    JobsSourceLeftOut = 555,          // Source 1 is a file and another source is no file: it is in no job
    JobToolMissing = 560,             // a program every job needs was not found
    JobFolderFailed = 561,            // a job's folder or its log could not be made
    JobFailed = 562,                  // a job ended without its result (the line says why)
    JobStopped = 563,                 // the queue was stopped: the running job was ended and the rest not started
    AnalysisSourceSkipped = 564,      // a source could not be analysed (no track list, no audio track) and has no delay
    JobNoLayout = 565,                // a job that is to be merged has no layout (it was never set up)
    JobStepFailed = 566,              // a step of a merge failed, or what it left did not pass its check
    JobStepNotBuilt = 567,            // the job ends before its last step: the steps after are not built yet
    JobRowLeftOut = 568,              // a row of the layout is not taken (pictures of another source, no file for it)
    JobOutputIsSource = 569,          // the output would be written over one of the job's own sources: not started
    // 570: a job's layout and its set-up
    LayoutUnreadable = 570,     // a layout file cannot be read or is not JSON
    LayoutRefused = 571,        // a layout file does not hold what a layout must (the text says what)
    LayoutSaveFailed = 572,     // a layout file could not be written or removed
    LayoutIncompatible = 573,   // a layout is not pasted: the two jobs' tracks are not the same, track for track
    LayoutNone = 574,           // the job has no layout (nothing to show, nothing to copy)
    LayoutNotInBatch = 575,     // a layout is pasted only between jobs added together from folders
    SetupVideoBlocked = 576,    // video is taken from Source 1 only
    SetupNoSuchTrack = 577,     // the source has no track with that id
    SetupNoSuchRow = 578,       // the set-up has no row with that number
    SetupNotForType = 579,      // the step is not one for that kind of track (Forced on audio, ...)
    SetupStepUnknown = 580,     // a set-up step is not one there is, or lacks what it needs
    SetupEmpty = 581,           // a set-up with no track is not saved
    LayoutJobUnclear = 582,     // the sources give several jobs and none was picked, or there is no job of that number
    TrackNamesUnreadable = 583, // the saved track names' file cannot be read or is not a list of names
    TrackNamesSaveFailed = 584, // the saved track names could not be written
    TrackNameRefused = 585,     // a saved name was not added, renamed or removed (empty, there already, not there)
    TrackSettingRefused = 586,  // a track setting its kind of track cannot have, or a language the list has not
    SourceSettingRefused = 587, // a source setting the source cannot have (a track it has not, separation for Source 1)
    ExternalSubtitleRefused = 588, // a file added as an external subtitle has no subtitle stream ffprobe can name
    // 589 to 591 were used in work on the frame sync exclusions window that was set aside; kept for it
    EditTrackFailed = 592,   // a subtitle track could not be made ready for the style editor (not taken out, not read)
    EditFontsFailed = 593,   // a source's fonts could not be taken out for the editor's preview: it opens without them
    EditTrackRefused = 594,  // a row the style editor does not open for (an image track without OCR, no file to play)
    EditStepRefused = 595,   // a step of the style editor that cannot be done (a style the track has not, ...)
    StyleEditsRefused = 596, // style edits not put on a row, not copied or not pasted (none there, no style fits)
    FavoriteColorsUnreadable =
        597, // favorite_colors.json cannot be read or is no list of colours: the list starts empty
    FavoriteColorsSaveFailed = 598, // favorite_colors.json could not be written
    FavoriteColorRefused =
        599, // a favourite colour not added, changed or removed (no name, no colour, nobody has the id)

    // 600: audio
    AudioPlanInvalid = 600,
    AudioValueInvalid = 601,
    AudioFamilyUnknown = 602,
    AudioFrameInvalid = 603,
    AudioOggInvalid = 604,
    AudioCutRefused = 605,
    AudioFinishFailed = 606,
    // a job's audio step: what a track was not given, and what is to be known of one that was
    AudioFlacKept = 607,      // a track was not made a FLAC (the encode or its check failed): the original is kept
    AudioCutKept = 608,       // a track was not cut by the app (the cut was refused): mkvmerge cuts it as before
    AudioRouteCaveat = 609,   // a track goes a way with a known flaw (Vorbis or a codec the app does not cut; Opus)
    AudioNoVideoEnd = 610,    // Source 1's frame times cannot be read: no audio track is trimmed to the video's end
    AudioDriftKept = 611,     // a source's delay drifts and is not corrected: its audio keeps the one delay
    AudioOutputIsInput = 612, // the file to write is the file read (or a link to it): writing it would destroy it

    // 700: analysis
    AnalysisTooFewWindows = 700,
    AnalysisSelectionFallback = 701,
    AnalysisInputInvalid = 702,
    AnalysisNoAudioTrack = 703,
    AnalysisTrackIndexInvalid = 704,
    AnalysisNoStreamInfo = 705,
    AnalysisFilterInvalid = 706,
    AnalysisDecodeFailed = 707,
    AnalysisDecodeLooksLikeText = 708,
    // 709 was used while the GPU worker had only two of the methods; not used again
    AnalysisWorkerResultInvalid = 710,
    VideoDiffNoFrames = 720,
    VideoDiffTooFewMatches = 721,
    VideoDiffExtractWarning = 722,
    SeparationModelMissing = 730,     // the model the settings name is not in the model folder
    SeparationModelInvalid = 731,     // its files are not what they should be (damaged, or not understood)
    SeparationModelUnsupported = 732, // a kind of model the app cannot run (yet)
    SeparationFailed = 733,           // a track could not be separated; both tracks are then used as they are
    SeparationTimedOut = 734,
    FrameMatchFallback = 740,       // the frames of two videos were not matched; the audio delay stands
    FrameMatchPositionFailed = 741, // one place of the video could not be scored
    FrameMatchPtsDelta = 742,       // the two videos' first frames are at different times; the match allows for it
    FrameMatchTimeline = 743, // a video's frame numbers and frame times part ways (holes), or its times cannot be read
    FrameMatchCrossCheck = 744,   // the second way of describing frames failed, or gives another answer
    FrameMatchModelMissing = 745, // the model that describes frames is not in the model folder
    FrameMatchReportFailed = 746, // the matcher's report could not be written
    PictureMapFrames = 747,       // the picture map: a video gave another number of pictures than it has frame times
    PictureMapFailed = 748,       // the picture map could not be made (a video unreadable, the worker's answer short)
    PictureMapNotWritten = 749,   // the picture map's file could not be written

    // 750: stepping correction
    SteppingDataUnreadable = 750,  // a stepped source's kept analysis (its JSON file) cannot be read
    SteppingDataNotWritten = 751,  // that file could not be written
    SteppingEditsRefused = 752,    // an edit list gives no edits: it is empty, or a cut is longer than its piece
    SteppingRequestInvalid = 753,  // what `vsg stepping` was given cannot be used (a cuts file, a rate, a group's id)
    SteppingAudioUnreadable = 754, // the stepped source's audio track could not be probed or decoded
    SteppingCutsNotWritten = 755,  // the file of the places to cut could not be written
    SteppingSpeechModelMissing = 756, // the speech model is not on the machine, or could not be started: the
                                      // tracks are not asked whether anyone speaks where a cut falls

    // 800: subtitles
    SubtitleFormatUnsupported = 800, // a file name's ending is none the app reads, or writes
    SubtitleUnreadable = 801,        // the bytes cannot be read as text in the encoding found for them
    SubtitleValueInvalid = 802,      // a number in a style or an event that is no number
    SubtitleWriteFailed = 803,       // a time or a number that cannot be written, or the file cannot be written
    SubtitleEncodingGuessed =
        804, // the file is neither marked nor UTF-8: its encoding is the detector's judgement, or the stand-in
    SubtitleBytesReplaced = 805, // bytes that are no text in the file's encoding were replaced
    FrameTimesInvalid =
        806, // a video's frame times are no frame list (fewer than two, two at one time, not as many as frames)
    BitmapShiftFailed =
        807, // an image subtitle track could not be moved by its delay (a time that no longer fits the format)
    // 850: OCR
    XmlUnreadable = 850, // an XML file (a word or rule list, a chapter file) is no well-formed XML, or cannot be opened
    OcrListUnreadable = 851, // a word list, rule file or settings file of the OCR dictionaries cannot be read
    OcrSpellUnavailable =
        852, // the machine has no spell-check dictionary for the language: unknown words are not looked for
    OcrPatternInvalid = 853, // a rule's pattern is no regular expression (Python refuses it too): the rule is left out
    OcrPatternNotCarried =
        854, // a rule's pattern or replacement uses what is not carried over from Python: the rule is left out
    OcrReplacementInvalid =
        855, // a rule's replacement text is one Python refuses (a group that is not there, a bad escape)
    OcrPatternRunFailed = 856, // a pattern could not be matched against a line (PCRE2 gave up)
    OcrDebugNotWritten = 857,  // a file of the OCR debug folder could not be written
    OcrReportNotWritten = 858, // the OCR report could not be written
    OcrTrackFailed =
        859, // an image subtitle track could not be turned into text (unreadable, empty, no answer for a subtitle)
    OcrCancelled = 860,       // the OCR run was stopped
    OcrFontNotFound = 861,    // the OCR font is not in the fonts folder: positioned lines keep their size
    OcrModelMissing = 862,    // the OCR model's files are not where the settings say
    OcrDictStepRefused = 863, // a step of the dictionary editor is not one there is, lacks what it needs, or names a
                              // row that is not there
    OcrJmdictMissing = 864,   // the Japanese dictionary (JMdict_e.gz) could not be fetched from any of its addresses
    OcrRomajiNotBuilt = 865, // the romaji list could not be made (the JMdict file cannot be read, the list not written)

    // 870: downloads
    FetchFailed = 870,  // a file was not fetched (the server not reached, an HTTP error, the certificate not accepted,
                        // the connection lost, the file not writable)
    FetchRefused = 871, // an address that is neither http nor https
    FetchCancelled = 872,   // a fetch was stopped
    ModelUnknown = 873,     // a model the app has no such one of (its list names it by another id)
    ModelFileWrong = 874,   // a model's file is not the one the list names (its size or its SHA-256): not kept
    ModelListInvalid = 875, // a model list of one's own cannot be read (no JSON, or not laid out as one)

    // 880: the fonts library
    FontLibraryFailed = 880, // a font file could not be moved, copied or removed (or its place is taken)
    FontFolderMissing = 881, // the fonts folder, or a file or folder to add fonts from, is not there

    // 900: command line
    UsageError = 900,
};

constexpr int number(Msg m) {
    return static_cast<int>(m);
}

} // namespace vsg

#endif
