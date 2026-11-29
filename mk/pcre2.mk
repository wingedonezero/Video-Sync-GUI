# PCRE2 10.49 (libs/pcre2): regular expressions, for the OCR fix-up rules (the
# user's replacement patterns and Subtitle Edit's). Built as its
# NON-AUTOTOOLS-BUILD file says: the release's generic config.h and pcre2.h
# and its ready-made character tables are copied into the build folder, and
# the 8-bit library's sources are compiled directly, into the ocr library.
# With Unicode support, without the JIT compiler (pcre2_jit_compile.c is
# compiled all the same: without the JIT it holds the stand-in functions).
# src/ocr is the only module that includes its header.

PCRE2_SRC   := $(LIBS)/pcre2/src
PCRE2_GEN   := $(BUILD)/pcre2/gen
PCRE2_FILES := pcre2_auto_possess.c pcre2_chkdint.c pcre2_compile.c pcre2_compile_cgroup.c pcre2_compile_class.c \
               pcre2_config.c pcre2_context.c pcre2_convert.c pcre2_dfa_match.c pcre2_error.c pcre2_extuni.c \
               pcre2_find_bracket.c pcre2_jit_compile.c pcre2_maketables.c pcre2_match.c pcre2_match_data.c \
               pcre2_match_next.c pcre2_newline.c pcre2_ord2utf.c pcre2_pattern_info.c pcre2_script_run.c \
               pcre2_serialize.c pcre2_string_utils.c pcre2_study.c pcre2_substitute.c pcre2_substring.c \
               pcre2_tables.c pcre2_ucd.c pcre2_valid_utf.c pcre2_xclass.c
PCRE2_OBJS  := $(patsubst %.c,$(BUILD)/pcre2/%.o,$(PCRE2_FILES)) $(BUILD)/pcre2/pcre2_chartables.o
PCRE2_DEFS  := -DPCRE2_CODE_UNIT_WIDTH=8 -DPCRE2_STATIC
# what our code is compiled with: the copied pcre2.h, and the same width
PCRE2_INC   := -isystem $(PCRE2_GEN) $(PCRE2_DEFS)
PCRE2_HEADERS := $(PCRE2_GEN)/config.h $(PCRE2_GEN)/pcre2.h

$(PCRE2_GEN)/config.h: $(PCRE2_SRC)/config.h.generic
	@mkdir -p $(dir $@)
	cp $< $@
$(PCRE2_GEN)/pcre2.h: $(PCRE2_SRC)/pcre2.h.generic
	@mkdir -p $(dir $@)
	cp $< $@
$(PCRE2_GEN)/pcre2_chartables.c: $(PCRE2_SRC)/pcre2_chartables.c.dist
	@mkdir -p $(dir $@)
	cp $< $@

PCRE2_CFLAGS := $(LIB_CFLAGS) -std=c17 -DHAVE_CONFIG_H $(PCRE2_DEFS) -DSUPPORT_PCRE2_8 -DSUPPORT_UNICODE -DHAVE_ASSERT_H \
                -I$(PCRE2_GEN) -I$(PCRE2_SRC)

$(BUILD)/pcre2/%.o: $(PCRE2_SRC)/%.c $(PCRE2_HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(PCRE2_CFLAGS) -MMD -MP -c $< -o $@
$(BUILD)/pcre2/pcre2_chartables.o: $(PCRE2_GEN)/pcre2_chartables.c $(PCRE2_HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(PCRE2_CFLAGS) -MMD -MP -c $< -o $@

-include $(PCRE2_OBJS:.o=.d)
