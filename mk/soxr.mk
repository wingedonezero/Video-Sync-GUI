# SoXR 0.1.3 (libs/soxr): the SoX resampler, which FFmpeg's resampling
# library uses when asked to (`-resampler soxr`: the analysis decodes with it
# when the setting analysis.use_soxr is on, as the Python app does through an
# FFmpeg built with it). Its own CMake build, static: the library alone,
# without OpenMP (one thread, and no libgomp to link), its libsamplerate-like
# interface, its tests or its examples.
#
# It is installed into our FFmpeg's own prefix: whatever links our FFmpeg
# statically (the programs, through libswresample's pkg-config file) then
# finds it in the folder that file already names.

SOXR_ARGS := -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DBUILD_TESTS=OFF -DBUILD_EXAMPLES=OFF -DWITH_OPENMP=OFF -DWITH_LSR_BINDINGS=OFF \
  -DCMAKE_INSTALL_PREFIX=$(BUILD)/ffmpeg/install -DCMAKE_INSTALL_LIBDIR=lib
$(call args_stamp,$(BUILD)/soxr/args,$(SOXR_ARGS))

$(BUILD)/soxr/.installed: $(BUILD)/soxr/args
	@mkdir -p $(BUILD)/soxr/build
	cd $(BUILD)/soxr/build && cmake -S $(LIBS)/soxr -B . -G "Unix Makefiles" $(SOXR_ARGS) > $(BUILD)/soxr/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/soxr/configure.log; exit 1; }
	$(MAKE) -C $(BUILD)/soxr/build -j$(JOBS) install > $(BUILD)/soxr/build.log 2>&1 \
	    || { grep -B2 -A12 "rror" $(BUILD)/soxr/build.log | head -60; exit 1; }
	touch $@
