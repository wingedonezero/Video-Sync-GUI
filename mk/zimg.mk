# zimg 3.0.6 (libs/zimg): the library that turns a decoded picture into
# another pixel format (here: a video's own format into 8-bit RGB). It is what
# VapourSynth's resize functions call, so the frames the matcher compares are
# the Python app's, pixel for pixel. Compiled directly into the media library,
# file by file as its own Makefile.am does on a 64-bit PC: src/media is the
# only module that includes its header.
#
# The files named after an instruction set are each compiled for that set and
# no other file is; zimg looks at the CPU when it runs and picks among them.
# Left out: the ARM files, its test program and its examples.

ZIMG_SRC   := $(LIBS)/zimg/src/zimg
ZIMG_FILES := $(wildcard $(ZIMG_SRC)/*/*.cpp $(ZIMG_SRC)/*/x86/*.cpp)
ZIMG_OBJS  := $(patsubst $(ZIMG_SRC)/%.cpp,$(BUILD)/zimg/%.o,$(ZIMG_FILES))
ZIMG_INC   := -isystem $(ZIMG_SRC)/api

ZIMG_SIMD :=
$(BUILD)/zimg/%_sse.o:         ZIMG_SIMD := -msse
$(BUILD)/zimg/%_sse2.o:        ZIMG_SIMD := -msse2
$(BUILD)/zimg/%_avx.o:         ZIMG_SIMD := -mavx -mtune=sandybridge
$(BUILD)/zimg/%/f16c_ivb.o:    ZIMG_SIMD := -mavx -mf16c -mtune=ivybridge
$(BUILD)/zimg/%_avx2.o:        ZIMG_SIMD := -mavx2 -mf16c -mfma -mtune=haswell
$(BUILD)/zimg/%_avx512.o:      ZIMG_SIMD := -mavx512f -mavx512cd -mavx512vl -mavx512bw -mavx512dq -mtune=skylake-avx512
$(BUILD)/zimg/%_avx512_vnni.o: ZIMG_SIMD := -mavx512f -mavx512cd -mavx512vl -mavx512bw -mavx512dq -mavx512vnni -mtune=cascadelake

$(BUILD)/zimg/%.o: $(ZIMG_SRC)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(LIB_CFLAGS) -std=c++14 -DNDEBUG -DZIMG_X86 -DZIMG_X86_AVX512 -fvisibility=hidden $(ZIMG_SIMD) -I$(ZIMG_SRC) -MMD -MP -c $< -o $@

-include $(ZIMG_OBJS:.o=.d)
