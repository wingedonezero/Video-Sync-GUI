// Subtitles drawn on a picture: what the style editor's preview shows. The
// script (an ASS file's text) is laid out and turned into small pictures by
// libass, and those are put on the frame as FFmpeg's `subtitles` filter
// puts them (libavfilter/vf_subtitles.c, drawutils.c: ff_blend_mask), which
// is what the Python app's preview runs. The only file that includes libass.
//
// The picture is RGB, and a script's colours are drawn as they are. (A
// player converts them when the script's "YCbCr Matrix" is not the video's:
// docs/plans/native-rewrite.md, the later list.)

#ifndef VSG_MEDIA_SUBTITLE_DRAW_H
#define VSG_MEDIA_SUBTITLE_DRAW_H

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/error.h"
#include "media/frames.h"

namespace vsg::media {

class SubtitleDrawer {
  public:
    // For pictures of this size. fonts_folder: fonts beside the machine's
    // own (a source's attached fonts); empty for none. font_files: single
    // font files beside those (the fonts put in a style's place in the
    // editor): each is read and handed to libass from memory, so none has
    // to be copied anywhere; one that cannot be read is passed over. Fails
    // with SubtitleDrawFailed when libass cannot be started.
    static Result<SubtitleDrawer> make(int width, int height, const std::string &fonts_folder,
                                       const std::vector<std::string> &font_files = {});

    SubtitleDrawer(SubtitleDrawer &&) noexcept;
    SubtitleDrawer &operator=(SubtitleDrawer &&) noexcept;
    ~SubtitleDrawer();

    // The script that is drawn from now on, read from memory (no file).
    Result<void> set_script(std::string_view ass_text);
    // What the script shows at that time, put on the picture. Returns how
    // many pieces were drawn (0: nothing is shown then).
    //
    // libass remembers where it put a line for as long as the line stays on
    // screen from one call to the next: a line stacked above another stays
    // up there when the other ends. So a frame that is played to (every
    // frame before it laid out in turn: `pass`, or `draw`) can differ from
    // the same frame gone to directly, as in any player. set_script starts
    // afresh.
    Result<int> draw(int64_t time_ms, RgbFrame &picture);
    // The layout for that time alone, nothing drawn: a frame that is played past.
    void pass(int64_t time_ms);

    // A part of the picture: left, top, and one past the right and the bottom.
    struct Region {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };
    // The frames of a video of this rate and length at which the script shows something one can see in any
    // of the regions (a rescaled script's lines in Source 1's black bars: audit/subtitle_file_checks). Frame
    // n is asked for at the time FFmpeg's filter asks for it, n * den / num seconds cut to whole
    // milliseconds, and a piece counts where it would change a black picture's brightness by a step.
    //
    // No picture is drawn and no frame of the video is gone through. libass is asked only when what is on
    // screen changes: at a frame where a line starts or ends, and at every frame of a line that changes while
    // it is shown (\move, \t, a fade, karaoke, an effect). A line that stands still gives the same pieces
    // for as long as it is shown. Of what libass returns, only the pieces that reach into a region are looked
    // at. An episode of 42,000 frames with 3,000 lines takes about 1,600 questions and a fraction of a second,
    // against minutes for drawing every frame, and gives the same frames (Elf 17, 2026-12-05).
    Result<std::vector<int64_t>> frames_showing_in(std::span<const Region> regions, int64_t rate_num, int64_t rate_den,
                                                   double duration_s);

  private:
    struct Impl;
    explicit SubtitleDrawer(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// One piece of a subtitle put on one plane of a picture, as ff_blend_mask
// does it for 8-bit pictures: `mask` (w * h bytes, rows `stride` apart) says
// how much of `value` each pixel gets, `opacity` (0 to 255) scales it; the
// piece's top left corner is at (x, y) and what falls outside the plane is
// left out.
void blend_mask(std::span<uint8_t> plane, int width, int height, uint8_t value, uint8_t opacity, const uint8_t *mask,
                int stride, int w, int h, int x, int y);

// Which frame a time belongs to, for a video's frame times (each in whole
// milliseconds, as libass is given them, rising):
//   shown_at: the frame that is on screen at that time (the last one that
//     starts at or before it; the first frame before any starts);
//   first_from: the first frame that starts at or after it (the last frame
//     when none does): where a line that starts then is first seen.
int64_t frame_shown_at(std::span<const int64_t> times_ms, int64_t time_ms);
int64_t first_frame_from(std::span<const int64_t> times_ms, int64_t time_ms);
// A frame index's times in whole milliseconds (cut, not rounded).
std::vector<int64_t> frame_times_whole_ms(const FrameIndex &index);

} // namespace vsg::media

#endif
