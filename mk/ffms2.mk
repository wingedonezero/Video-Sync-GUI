# ffms2 (libs/ffms2): an index of a video on top of FFmpeg's libraries: where
# every frame is and when it is shown. Its core files are compiled directly
# into the media library, against our FFmpeg and our zlib; src/media is the
# only module that includes its header. Left out: its VapourSynth and
# AviSynth plugins and the ffmsindex program (the app calls the library
# itself).
#
# Its own build passes a generated config.h to every file. Nothing in the core
# reads a setting from it, so an empty one stands in.

FFMS2_SRC   := $(LIBS)/ffms2
FFMS2_FILES := $(wildcard $(FFMS2_SRC)/src/core/*.cpp)
FFMS2_OBJS  := $(patsubst $(FFMS2_SRC)/src/core/%.cpp,$(BUILD)/ffms2/%.o,$(FFMS2_FILES))
FFMS2_INC   := -isystem $(FFMS2_SRC)/include

$(BUILD)/ffms2/config.h:
	@mkdir -p $(dir $@)
	@: > $@

$(BUILD)/ffms2/%.o: $(FFMS2_SRC)/src/core/%.cpp $(BUILD)/ffms2/config.h $(BUILD)/ffmpeg/.installed
	@mkdir -p $(dir $@)
	$(CXX) $(LIB_CFLAGS) -std=c++17 -D_FILE_OFFSET_BITS=64 -DFFMS_EXPORTS -D__STDC_CONSTANT_MACROS \
	    -I$(BUILD)/ffms2 -I$(FFMS2_SRC)/include -I$(FFMPEG)/include -I$(LIBS)/zlib -include config.h -MMD -MP -c $< -o $@

-include $(FFMS2_OBJS:.o=.d)
