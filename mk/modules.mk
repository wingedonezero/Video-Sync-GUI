# Our modules (src/<name>/ -> libvsg-<name>.a) and the command line, bottom
# to top. Dependencies point down only; what each module may include is set
# by the include paths given here and checked by tests/test_layers.py:
#
#   base    libc, the C++ library, tomlc17 (settings file), JSON, the Encoding
#           Standard's tables (made into C++ at build time)
#   media   base + FFmpeg (the only module here with FFmpeg's include path), ffms2
#           (the index of a video's frames, built on FFmpeg), zimg (a decoded
#           picture into RGB), JSON (mkvmerge -J)
#   net     base + libcurl (the only module with its include path): a file
#           fetched from a web address
#   audio   base, media: the edit plan, exact sample arithmetic, cuts, the FLAC
#           finisher
#   analysis  base, media: delay selection (later: decode, filters, the
#           diagnosis of drift and stepping)
#   subtitles  base, media, uchardet: subtitle data, reading and writing ASS,
#           SRT, WebVTT
#   ocr     base, media, subtitles, PCRE2, expat, the host's enchant: an image
#           subtitle track into text (the model itself runs in the GPU worker;
#           its answers come in as functions)
#   mux     base, media, JSON (reads a plan file; extraction runs tools)
#   stepping  base, media, analysis, audio, JSON: stepping correction (a
#           source whose delay changes at a few places: where to cut it, the
#           edit list, the edits in samples)
#   audit   base, media, mux, audio, analysis, subtitles, JSON: the final audit of a
#           merged output (the tools' answers come in as functions)
#   jobs    base, media (its hashes, a source's track list), JSON: which
#           files make a job, the queue's order, a job's layout and set-up
#   engine  every module above: no library's include path but the JSON header
#           (worker messages), so a step or the orchestrator cannot include
#           FFmpeg, torch or any other library
#   cli     engine (its calls and events), base, JSON for --json

JSON_INC := -isystem $(LIBS)/json

# ---- base ----
# CORE-MATH (libs/core-math): correctly rounded maths functions, one C file
# each, compiled into the base library. GNU C (it uses inline assembly) and
# -frounding-math, as its own build
# uses; no -march, so the app runs on any 64-bit PC (on one without fused
# multiply-add these functions are slow, not wrong).
COREMATH_FUNCS := sin cos tan exp log log10 atan hypot pow
COREMATH_OBJS  := $(foreach f,$(COREMATH_FUNCS),$(BUILD)/base/coremath/$(f).o)
$(BUILD)/base/coremath/%.o:
	@mkdir -p $(dir $@)
	$(CC) $(LIB_CFLAGS) -std=gnu17 -frounding-math -I$(LIBS)/core-math/binary64/$* -MMD -MP -c $(LIBS)/core-math/binary64/$*/$*.c -o $@
$(foreach f,$(COREMATH_FUNCS),$(eval $(BUILD)/base/coremath/$(f).o: $(LIBS)/core-math/binary64/$(f)/$(f).c))
-include $(COREMATH_OBJS:.o=.d)

# The Encoding Standard's tables (libs/encoding), turned into C++ when the
# app is built: src/base/encoding.cpp includes the result.
ENCODING_GEN    := $(BUILD)/bin/gen-encoding-tables
ENCODING_TABLES := $(BUILD)/gen/encoding_tables.inc
$(ENCODING_GEN): $(ROOT)/mk/gen_encoding_tables.cpp
	@mkdir -p $(dir $@)
	$(CXX) -std=c++23 -O1 $(JSON_INC) -o $@ $<
$(ENCODING_TABLES): $(ENCODING_GEN) $(wildcard $(LIBS)/encoding/*)
	@mkdir -p $(dir $@)
	$(ENCODING_GEN) $(LIBS)/encoding $@

base_EXTRA := $(BUILD)/base/tomlc17.o $(COREMATH_OBJS) $(EXPAT_OBJS)
$(BUILD)/base/tomlc17.o: $(LIBS)/tomlc17/tomlc17.c
	@mkdir -p $(dir $@)
	$(CC) $(LIB_CFLAGS) -std=c17 -c $< -o $@
$(eval $(call our_module,base,-isystem $(LIBS)/tomlc17 $(JSON_INC) $(EXPAT_INC) -isystem $(ZLIB_SRC) -I$(BUILD)/gen,$(ENCODING_TABLES)))

# ---- media ----
media_EXTRA := $(FFMS2_OBJS) $(ZIMG_OBJS)
# (libass: subtitles drawn on a picture, src/media/subtitle_draw.cpp)
$(eval $(call our_module,media,-isystem $(FFMPEG)/include -isystem $(FONTLIBS)/include $(FFMS2_INC) $(ZIMG_INC) $(JSON_INC),$(BUILD)/ffmpeg/.installed))

# ---- net ----
# (libcurl: the only module with its include path; mk/curl.mk)
# (-fno-gnu-unique: the C++ library's inline variables come out as names the
# linker keeps one of across the program, a kind that cannot be made
# private; without that kind they are ordinary shared names, and the bundle
# below can keep its own)
$(eval $(call our_module,net,$(CURL_INC) $(JSON_INC) -fno-gnu-unique,$(BUILD)/curl/.installed))

# The net module for our programs: one object, everything in it private but
# the module's own calls. As with libass (mk/fontlibs.mk): the module's code,
# libcurl and the two OpenSSL libraries are joined into one object, and
# every name in it but vsg::net's is made private to it. The window loads
# Qt, and Qt (or what the desktop adds to it) may load the machine's own
# OpenSSL or libcurl: with our copies' names open, that code would land in
# ours, a different release built another way. So our fetch uses our
# libcurl and our OpenSSL, and nothing else in the program can meet them.
# What the object still asks of the rest of the link: the C and C++
# libraries, threads. (--force-group-allocation: as for the fonts' bundle.)
NET_BUNDLE := $(BUILD)/curl/net_bundle.o
$(NET_BUNDLE): $(net_OBJS) $(BUILD)/curl/.installed $(ROOT)/mk/modules.mk
	ld -r --force-group-allocation -o $@ $(net_OBJS) --whole-archive $(CURL)/lib/libcurl.a $(OPENSSL)/lib/libssl.a \
	    $(OPENSSL)/lib/libcrypto.a --no-whole-archive
	objcopy --wildcard --keep-global-symbol='_ZN3vsg3net*' $@

# ---- audio ----
$(eval $(call our_module,audio,$(JSON_INC),))

# ---- analysis ----
$(eval $(call our_module,analysis,$(JSON_INC) $(OPENCV_INC),$(BUILD)/opencv/.installed))

# ---- subtitles ----
subtitles_EXTRA := $(UCHARDET_OBJS)
$(eval $(call our_module,subtitles,$(JSON_INC) $(UCHARDET_INC),))

# ---- ocr ----
# enchant is the host's (like Qt): the spell checker the Python app uses, with
# whatever checkers and dictionaries the machine has. Its development files
# must be installed (Debian: libenchant-2-dev).
ENCHANT_INC  := $(shell pkg-config --cflags enchant-2 2>/dev/null)
ENCHANT_LINK := $(shell pkg-config --libs enchant-2 2>/dev/null)
ifeq ($(ENCHANT_LINK),)
$(error enchant-2 was not found by pkg-config: install its development files (Debian: libenchant-2-dev))
endif
ocr_EXTRA := $(PCRE2_OBJS)
$(eval $(call our_module,ocr,$(JSON_INC) $(PCRE2_INC) $(ENCHANT_INC) $(OPENCV_INC) -isystem $(ZLIB_SRC),$(PCRE2_HEADERS) $(BUILD)/opencv/.installed))

# ---- mux ----
$(eval $(call our_module,mux,$(JSON_INC),))

# ---- stepping ----
$(eval $(call our_module,stepping,$(JSON_INC),))

# ---- audit ----
$(eval $(call our_module,audit,$(JSON_INC),))

# ---- jobs ----
$(eval $(call our_module,jobs,$(JSON_INC),))

# ---- engine ----
$(eval $(call our_module,engine,$(JSON_INC),))

# ---- cli: the vsg program ----
$(eval $(call our_module,cli,$(JSON_INC),))

OUR_LIBS   := $(engine_LIB) $(jobs_LIB) $(audit_LIB) $(stepping_LIB) $(mux_LIB) $(ocr_LIB) $(subtitles_LIB) $(analysis_LIB) $(audio_LIB) $(media_LIB) $(base_LIB)
# -rdynamic keeps our function names in the program, so the crash handler's
# call stack (src/base/crash.cpp) names them even in a stripped release build.
FFMPEG_LINK = $$($(FFMPEG_PC) pkg-config --static --libs libavformat libavcodec libswscale libswresample libavutil)

# $(FONT_BUNDLE): libass with its font libraries, for the media module (mk/fontlibs.mk)
# $(NET_BUNDLE): the net module with libcurl and OpenSSL (above)
$(BUILD)/bin/vsg: $(cli_OBJS) $(OUR_LIBS) $(FONT_BUNDLE) $(NET_BUNDLE) $(BUILD)/ffmpeg/.installed
	@mkdir -p $(BUILD)/bin
	$(CXX) $(SANITIZE) -rdynamic -o $@ $(cli_OBJS) $(FONT_BUNDLE) $(OUR_LIBS) $(NET_BUNDLE) $(OPENCV_LINK) $(FFMPEG_LINK) $(ENCHANT_LINK) -lpthread
ifeq ($(MODE),release)
	strip $@
endif
