# The libraries that draw subtitle text, for FFmpeg's ass and subtitles
# filters: libass with FreeType (a font's glyphs), FriBidi (text that runs
# right to left), HarfBuzz (which glyphs a text takes, and where) and
# fontconfig (which fonts the machine has). Each is built by its own build
# system, static, into one folder (build/<mode>/fontlibs), with a pkg-config
# file FFmpeg's configure and each other's builds find it by. Only our own
# pkg-config folders are searched: nothing of the host is picked up, though
# the host has all of these too.
#
# They go into the `ffmpeg` program (the app runs it to draw a track) and,
# since the style editor's preview, into our own programs: the media module
# calls libass itself to draw subtitles on a picture (mk/modules.mk).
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
# An automake Makefile makes its generated files (aclocal.m4, configure, Makefile.in) again when the files they
# are made from look newer. In a git checkout every file has the time it was checked out at, in no order, so
# that can happen on a fresh clone, and the tools for it (aclocal, autoconf, automake) are not ones this build
# asks for: the build stopped with "aclocal.m4 ... Error 127". The release's own generated files are the ones
# to use, whatever the times say: those tools are made to do nothing.
NO_AUTOTOOLS := ACLOCAL=true AUTOCONF=true AUTOMAKE=true AUTOHEADER=true MAKEINFO=true
FONTCONFIG_ARGS := --prefix=$(FONTLIBS) --libdir=$(FONTLIBS)/lib --sysconfdir=/etc --localstatedir=/var --enable-static --disable-shared \
  --with-pic --disable-docs --disable-nls --disable-cache-build --disable-rpath
$(call args_stamp,$(BUILD)/fontconfig/args,$(FONTCONFIG_ARGS))

$(BUILD)/fontconfig/.installed: $(BUILD)/fontconfig/args $(BUILD)/freetype/.installed $(EXPAT_LIB) $(PC)/expat.pc
	@rm -rf $(BUILD)/fontconfig/build $(BUILD)/fontconfig/stage && mkdir -p $(BUILD)/fontconfig/build
	cd $(BUILD)/fontconfig/build && $(FONTLIBS_ENV) $(LIBS)/fontconfig/configure $(FONTCONFIG_ARGS) > $(BUILD)/fontconfig/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/fontconfig/configure.log; exit 1; }
	$(MAKE) -C $(BUILD)/fontconfig/build -j$(JOBS) install DESTDIR=$(BUILD)/fontconfig/stage $(NO_AUTOTOOLS) > $(BUILD)/fontconfig/build.log 2>&1 \
	    || { grep -B2 -A12 "rror" $(BUILD)/fontconfig/build.log | head -60; exit 1; }
	cp -f $(BUILD)/fontconfig/stage$(FONTLIBS)/lib/libfontconfig.a $(FONTLIBS)/lib/
	cp -f $(BUILD)/fontconfig/stage$(FONTLIBS)/lib/pkgconfig/fontconfig.pc $(FONTLIBS_PC)/
	cp -rf $(BUILD)/fontconfig/stage$(FONTLIBS)/include/fontconfig $(FONTLIBS)/include/
	touch $@

# ---- HarfBuzz 15.2.0 (libs/harfbuzz) ----
# The shaping library alone: none of its drawing, subsetting or tool parts,
# and none of the libraries it can sit on (libass hands it FreeType's
# numbers itself). (OpenCV has a cut-down copy of its own for its labels,
# built with OpenCV; the two are never in one program.)
HARFBUZZ_OFF  := glib gobject cairo chafa png zlib icu freetype raster vector gpu subset tests introspection docs utilities
HARFBUZZ_ARGS := $(MESON_COMMON) $(foreach o,$(HARFBUZZ_OFF),-D$(o)=disabled)
$(call args_stamp,$(BUILD)/harfbuzz/args,$(HARFBUZZ_ARGS))

$(BUILD)/harfbuzz/.installed: $(BUILD)/harfbuzz/args
	@rm -rf $(BUILD)/harfbuzz/build
	$(FONTLIBS_ENV) meson setup $(BUILD)/harfbuzz/build $(LIBS)/harfbuzz $(HARFBUZZ_ARGS) > $(BUILD)/harfbuzz/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/harfbuzz/configure.log; exit 1; }
	ninja -C $(BUILD)/harfbuzz/build -j$(JOBS) install > $(BUILD)/harfbuzz/build.log 2>&1 \
	    || { grep -B2 -A12 "error" $(BUILD)/harfbuzz/build.log | head -60; exit 1; }
	touch $@

# ---- libass 0.17.5 (libs/libass) ----
# The subtitle renderer. Fonts of the machine through fontconfig; its
# assembly routines built with nasm; no libunibreak (line breaking by the
# Unicode rules, an optional extra).
LIBASS_ARGS := $(MESON_COMMON) -Dfontconfig=enabled -Dasm=enabled -Dlibunibreak=disabled -Ddirectwrite=disabled -Dcoretext=disabled \
  -Dtest=disabled -Dcompare=disabled -Dprofile=disabled -Dfuzz=disabled -Dcheckasm=disabled
$(call args_stamp,$(BUILD)/libass/args,$(LIBASS_ARGS))

$(BUILD)/libass/.installed: $(BUILD)/libass/args $(BUILD)/freetype/.installed $(BUILD)/fribidi/.installed $(BUILD)/harfbuzz/.installed \
                            $(BUILD)/fontconfig/.installed
	@rm -rf $(BUILD)/libass/build
	$(FONTLIBS_ENV) meson setup $(BUILD)/libass/build $(LIBS)/libass $(LIBASS_ARGS) > $(BUILD)/libass/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/libass/configure.log; exit 1; }
	ninja -C $(BUILD)/libass/build -j$(JOBS) install > $(BUILD)/libass/build.log 2>&1 \
	    || { grep -B2 -A12 "error" $(BUILD)/libass/build.log | head -60; exit 1; }
	touch $@

# ---- libass for our own programs: one object, its inner names private ----
# The media module calls libass to draw subtitles on a picture
# (src/media/subtitle_draw.cpp). The five libraries cannot simply be added
# to our programs' link: OpenCV brings FreeType and HarfBuzz of its own (for
# the text it draws), under the same names, and the window loads the
# machine's FreeType, HarfBuzz and fontconfig with Qt. So they are joined
# into one object here and every name in it but libass's own calls (ass_*)
# is made private to it: our libass uses our font libraries, and nothing
# else in the program can meet them. What the object still asks of the rest
# of the link: zlib (FreeType), expat (fontconfig), the C and C++ libraries.
# (--force-group-allocation: HarfBuzz is C++, and a C++ function many files
# may hold a copy of comes in a group the linker keeps one of, by name. With
# the groups left in, the linker would keep ours for OpenCV's HarfBuzz too,
# which cannot see into it.)
FONT_BUNDLE := $(FONTLIBS)/libass_bundle.o
$(FONT_BUNDLE): $(BUILD)/libass/.installed $(ROOT)/mk/fontlibs.mk
	ld -r --force-group-allocation -o $@ --whole-archive $(FONTLIBS)/lib/libass.a $(FONTLIBS)/lib/libharfbuzz.a $(FONTLIBS)/lib/libfontconfig.a \
	    $(FONTLIBS)/lib/libfreetype.a $(FONTLIBS)/lib/libfribidi.a --no-whole-archive
	objcopy --wildcard --keep-global-symbol='ass_*' $@
