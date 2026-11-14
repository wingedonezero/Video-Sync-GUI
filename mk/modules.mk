# Our modules (src/<name>/ -> libvsg-<name>.a) and the command line, bottom
# to top. Dependencies point down only; what each module may include is set
# by the include paths given here and checked by tests/test_layers.py:
#
#   base    libc, the C++ library, tomlc17 (settings file), JSON
#   media   base + FFmpeg (the only module here with FFmpeg's include path), JSON
#           (mkvmerge -J)
#   audio   base, media: the edit plan, exact sample arithmetic, cuts, the FLAC
#           finisher
#   analysis  base, media: delay selection (later: decode, filters, the
#           diagnosis of drift and stepping)
#   mux     base, media, JSON (reads a plan file; extraction runs tools)
#   engine  base, media, mux: no library's include path but the JSON header
#           (worker messages), so a step or the orchestrator cannot include
#           FFmpeg, torch or any other library
#   cli     engine (its calls and events), base, JSON for --json

JSON_INC := -isystem $(LIBS)/json

# ---- base ----
base_EXTRA := $(BUILD)/base/tomlc17.o
$(BUILD)/base/tomlc17.o: $(LIBS)/tomlc17/tomlc17.c
	@mkdir -p $(dir $@)
	$(CC) $(LIB_CFLAGS) -std=c17 -c $< -o $@
$(eval $(call our_module,base,-isystem $(LIBS)/tomlc17 $(JSON_INC),))

# ---- media ----
$(eval $(call our_module,media,-isystem $(FFMPEG)/include $(JSON_INC),$(BUILD)/ffmpeg/.installed))

# ---- audio ----
$(eval $(call our_module,audio,$(JSON_INC),))

# ---- analysis ----
$(eval $(call our_module,analysis,$(JSON_INC),))

# ---- mux ----
$(eval $(call our_module,mux,$(JSON_INC),))

# ---- engine ----
$(eval $(call our_module,engine,$(JSON_INC),))

# ---- cli: the vsg program ----
$(eval $(call our_module,cli,$(JSON_INC),))

OUR_LIBS   := $(engine_LIB) $(mux_LIB) $(analysis_LIB) $(audio_LIB) $(media_LIB) $(base_LIB)
# -rdynamic keeps our function names in the program, so the crash handler's
# call stack (src/base/crash.cpp) names them even in a stripped release build.
FFMPEG_LINK = $$($(FFMPEG_PC) pkg-config --static --libs libavformat libavcodec libswresample libavutil)

$(BUILD)/bin/vsg: $(cli_OBJS) $(OUR_LIBS) $(BUILD)/ffmpeg/.installed
	@mkdir -p $(BUILD)/bin
	$(CXX) $(SANITIZE) -rdynamic -o $@ $(cli_OBJS) $(OUR_LIBS) $(FFMPEG_LINK) -lpthread
ifeq ($(MODE),release)
	strip $@
endif
