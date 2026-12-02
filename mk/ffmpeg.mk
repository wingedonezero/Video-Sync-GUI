# FFmpeg (libs/ffmpeg, the maintainer's fork): its own configure + make, out
# of tree, static. Nothing installed on the host is picked up (autodetection
# is off); zlib is ours, and so is libass with the libraries under it
# (mk/fontlibs.mk), which gives the `ffmpeg` program its ass and subtitles
# filters: a subtitle track drawn onto a picture. FFmpeg's own make is run
# every time (it rebuilds only what changed); configure only when its
# arguments change.

FFMPEG_SRC := $(LIBS)/ffmpeg
FFMPEG     := $(BUILD)/ffmpeg/install
FFMPEG_PCS := $(PC)/zlib.pc

FFMPEG_ARGS := --prefix=$(FFMPEG) --enable-gpl --disable-autodetect --enable-zlib --enable-libass \
  --enable-static --disable-shared --enable-pic --disable-doc --disable-ffplay \
  --pkg-config=pkg-config --pkg-config-flags=--static
ifeq ($(MODE),debug)
FFMPEG_ARGS += --disable-stripping
endif
$(call args_stamp,$(BUILD)/ffmpeg/args,$(FFMPEG_ARGS))

FFMPEG_LISTS := $(FFMPEG_SRC)/libavcodec/parsers.c $(FFMPEG_SRC)/libavcodec/allcodecs.c \
  $(FFMPEG_SRC)/libavcodec/bitstream_filters.c $(FFMPEG_SRC)/libavformat/allformats.c \
  $(FFMPEG_SRC)/libavformat/protocols.c

$(BUILD)/ffmpeg/build/ffbuild/config.mak: $(BUILD)/ffmpeg/args $(FFMPEG_PCS) $(ZLIB_LIB) $(BUILD)/libass/.installed $(FFMPEG_SRC)/configure $(FFMPEG_LISTS)
	@mkdir -p $(BUILD)/ffmpeg/build
	cd $(BUILD)/ffmpeg/build && $(FONTLIBS_ENV) $(FFMPEG_SRC)/configure $(FFMPEG_ARGS)
	touch $@

.PHONY: ffmpeg-make
ffmpeg-make: $(BUILD)/ffmpeg/build/ffbuild/config.mak
	$(MAKE) -C $(BUILD)/ffmpeg/build -j$(JOBS)

# Installed headers and libraries (for our programs), and the programs.
# Installed again only when FFmpeg's make produced something newer than the
# last install: the stamp then keeps its time, so our own modules are not
# recompiled on every build just because FFmpeg's make was asked.
$(BUILD)/ffmpeg/.installed: ffmpeg-make
	@if [ ! -e $@ ] || [ -n "$$(find $(BUILD)/ffmpeg/build -maxdepth 2 \( -name '*.a' -o -name ffmpeg -o -name ffprobe \) -newer $@ -print -quit)" ]; then \
	    $(MAKE) -C $(BUILD)/ffmpeg/build install >/dev/null && mkdir -p $(BUILD)/bin && \
	    cp -f $(FFMPEG)/bin/ffmpeg $(FFMPEG)/bin/ffprobe $(BUILD)/bin/ && touch $@; \
	fi

$(BUILD)/bin/ffmpeg $(BUILD)/bin/ffprobe: $(BUILD)/ffmpeg/.installed

FFMPEG_PC := PKG_CONFIG_PATH=$(FFMPEG)/lib/pkgconfig:$(FONTLIBS_PC):$(PC) PKG_CONFIG_LIBDIR=$(FFMPEG)/lib/pkgconfig:$(FONTLIBS_PC):$(PC)
