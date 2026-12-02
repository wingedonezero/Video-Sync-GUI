# Rubberband 3.3.0 (libs/rubberband): time stretching without a change of
# pitch, behind FFmpeg's `rubberband` filter. The Python app runs that filter
# for the PAL and linear drift corrections and as one of stepping's ways to
# resample a segment; nothing native uses it yet (it is in so that our FFmpeg
# has what the Python app's has).
#
# Its own meson build, static: the library alone, on its built-in FFT and its
# built-in resampler, so nothing else has to be brought in. The machine's
# librubberband, which the Python app's FFmpeg links, is the same release
# built on FFTW and libsamplerate: the two will not give the same samples to
# the last digit. To be settled when the correction that uses the filter is
# ported (those two libraries added, or the difference accepted).
#
# Installed into our FFmpeg's prefix, where FFmpeg's configure finds its
# pkg-config file.

RUBBERBAND_ARGS := --prefix=$(BUILD)/ffmpeg/install --libdir=lib --buildtype=release -Ddefault_library=static -Db_staticpic=true \
  --wrap-mode=nodownload -Dfft=builtin -Dresampler=builtin \
  -Djni=disabled -Dladspa=disabled -Dlv2=disabled -Dvamp=disabled -Dcmdline=disabled -Dtests=disabled
$(call args_stamp,$(BUILD)/rubberband/args,$(RUBBERBAND_ARGS))

$(BUILD)/rubberband/.installed: $(BUILD)/rubberband/args
	@rm -rf $(BUILD)/rubberband/build
	$(FONTLIBS_ENV) meson setup $(BUILD)/rubberband/build $(LIBS)/rubberband $(RUBBERBAND_ARGS) > $(BUILD)/rubberband/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/rubberband/configure.log; exit 1; }
	ninja -C $(BUILD)/rubberband/build -j$(JOBS) install > $(BUILD)/rubberband/build.log 2>&1 \
	    || { grep -B2 -A12 "error" $(BUILD)/rubberband/build.log | head -60; exit 1; }
	touch $@
