# uchardet 0.0.8 (libs/uchardet): Mozilla's universal charset detector, the
# one mpv and VLC use and Subtitle Edit falls back on. Compiled directly, as
# its own CMakeLists lists the files, into the subtitles library: src/subtitles
# is the only module that includes its header (it asks it what encoding a
# subtitle file is in when the file is neither marked nor UTF-8).

UCHARDET_SRC   := $(LIBS)/uchardet/src
UCHARDET_FILES := $(filter-out $(UCHARDET_SRC)/tools/%,$(wildcard $(UCHARDET_SRC)/*.cpp $(UCHARDET_SRC)/LangModels/*.cpp))
UCHARDET_OBJS  := $(patsubst $(UCHARDET_SRC)/%.cpp,$(BUILD)/uchardet/%.o,$(UCHARDET_FILES))
UCHARDET_INC   := -isystem $(UCHARDET_SRC)

$(BUILD)/uchardet/%.o: $(UCHARDET_SRC)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(LIB_CFLAGS) -std=c++17 -DVERSION='"0.0.8"' -I$(UCHARDET_SRC) -MMD -MP -c $< -o $@

-include $(UCHARDET_OBJS:.o=.d)
