# The libraries that draw subtitle text, for FFmpeg's ass and subtitles
# filters: libass with FreeType (a font's glyphs), FriBidi (text that runs
# right to left), HarfBuzz (which glyphs a text takes, and where) and
# fontconfig (which fonts the machine has). Each is built by its own build
# system, static, into one folder (build/<mode>/fontlibs), with a pkg-config
# file FFmpeg's configure and each other's builds find it by. Only our own
# pkg-config folders are searched: nothing of the host is picked up, though
# the host has all of these too.
#
# They go into the `ffmpeg` program alone (the app runs it to draw a track),
# not into our own programs.
#
# Tools of the host these builds need, beyond the compilers: cmake (FreeType),
# meson and ninja (the others), nasm (libass's assembly), pkg-config.

FONTLIBS    := $(BUILD)/fontlibs
FONTLIBS_PC := $(FONTLIBS)/lib/pkgconfig
# what a build of one of them sees of the others
FONTLIBS_ENV := PKG_CONFIG_PATH=$(FONTLIBS_PC):$(PC) PKG_CONFIG_LIBDIR=$(FONTLIBS_PC):$(PC)
MESON_COMMON := --prefix=$(FONTLIBS) --libdir=lib --buildtype=release -Ddefault_library=static -Db_staticpic=true --wrap-mode=nodownload

# ---- FreeType 2.15.0 (libs/freetype) ----
# zlib is ours (for compressed fonts); PNG, bzip2 and Brotli (colour bitmap
# glyphs, .bz2 and WOFF2 fonts) are left out, and so is HarfBuzz, which its
# auto-hinter can use.
FREETYPE_ARGS := -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DFT_DISABLE_PNG=TRUE -DFT_DISABLE_BZIP2=TRUE -DFT_DISABLE_BROTLI=TRUE -DFT_DISABLE_HARFBUZZ=TRUE -DFT_DISABLE_HVF=TRUE \
  -DFT_REQUIRE_ZLIB=TRUE -DZLIB_INCLUDE_DIR=$(ZLIB_SRC) -DZLIB_LIBRARY=$(ZLIB_LIB) \
  -DCMAKE_INSTALL_PREFIX=$(FONTLIBS) -DCMAKE_INSTALL_LIBDIR=lib
$(call args_stamp,$(BUILD)/freetype/args,$(FREETYPE_ARGS))

$(BUILD)/freetype/.installed: $(BUILD)/freetype/args $(ZLIB_LIB) $(PC)/zlib.pc
	@mkdir -p $(BUILD)/freetype/build
	cd $(BUILD)/freetype/build && cmake -S $(LIBS)/freetype -B . -G "Unix Makefiles" $(FREETYPE_ARGS) > $(BUILD)/freetype/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/freetype/configure.log; exit 1; }
	$(MAKE) -C $(BUILD)/freetype/build -j$(JOBS) install > $(BUILD)/freetype/build.log 2>&1 \
	    || { grep -B2 -A12 "error" $(BUILD)/freetype/build.log | head -60; exit 1; }
	touch $@

# ---- FriBidi 1.0.18 (libs/fribidi) ----
FRIBIDI_ARGS := $(MESON_COMMON) -Ddocs=false -Dtests=false -Dbin=false
$(call args_stamp,$(BUILD)/fribidi/args,$(FRIBIDI_ARGS))

$(BUILD)/fribidi/.installed: $(BUILD)/fribidi/args
	@rm -rf $(BUILD)/fribidi/build
	$(FONTLIBS_ENV) meson setup $(BUILD)/fribidi/build $(LIBS)/fribidi $(FRIBIDI_ARGS) > $(BUILD)/fribidi/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/fribidi/configure.log; exit 1; }
	ninja -C $(BUILD)/fribidi/build -j$(JOBS) install > $(BUILD)/fribidi/build.log 2>&1 \
	    || { grep -B2 -A12 "error" $(BUILD)/fribidi/build.log | head -60; exit 1; }
	touch $@

# ---- fontconfig 2.18.4 (libs/fontconfig) ----
# Which fonts the machine has: it reads the machine's own font settings
# (/etc/fonts) and keeps its caches where the system's fontconfig does, so
# it is built to look there. Installing it would write its settings files
# into /etc/fonts too; it is installed into a folder of the build instead,
# and only the library, its headers and its pkg-config file are taken from
# there. Built with the configure script the release ships (its meson build
# asks for a newer meson than Debian 13 has); needs the tool gperf. XML
# through our expat.
FONTCONFIG_ARGS := --prefix=$(FONTLIBS) --libdir=$(FONTLIBS)/lib --sysconfdir=/etc --localstatedir=/var --enable-static --disable-shared \
  --with-pic --disable-docs --disable-nls --disable-cache-build --disable-rpath
$(call args_stamp,$(BUILD)/fontconfig/args,$(FONTCONFIG_ARGS))

$(BUILD)/fontconfig/.installed: $(BUILD)/fontconfig/args $(BUILD)/freetype/.installed $(EXPAT_LIB) $(PC)/expat.pc
	@rm -rf $(BUILD)/fontconfig/build $(BUILD)/fontconfig/stage && mkdir -p $(BUILD)/fontconfig/build
	cd $(BUILD)/fontconfig/build && $(FONTLIBS_ENV) $(LIBS)/fontconfig/configure $(FONTCONFIG_ARGS) > $(BUILD)/fontconfig/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/fontconfig/configure.log; exit 1; }
	$(MAKE) -C $(BUILD)/fontconfig/build -j$(JOBS) install DESTDIR=$(BUILD)/fontconfig/stage > $(BUILD)/fontconfig/build.log 2>&1 \
	    || { grep -B2 -A12 "rror" $(BUILD)/fontconfig/build.log | head -60; exit 1; }
	cp -f $(BUILD)/fontconfig/stage$(FONTLIBS)/lib/libfontconfig.a $(FONTLIBS)/lib/
	cp -f $(BUILD)/fontconfig/stage$(FONTLIBS)/lib/pkgconfig/fontconfig.pc $(FONTLIBS_PC)/
	cp -rf $(BUILD)/fontconfig/stage$(FONTLIBS)/include/fontconfig $(FONTLIBS)/include/
	touch $@
