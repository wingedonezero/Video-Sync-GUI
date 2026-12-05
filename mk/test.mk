# The tests (tests/, pytest). They drive the finished programs: vsg with
# --json, and vsg-unit, a small program of checks on the base module's own
# code (exact types, the settings file, the process runner) that has no
# command of its own to go through.
#
#   build/venv/               the venv with the test tools (one for both modes)
#   build/<mode>/bin/vsg-unit the unit checks (not copied to dist/)
#
# PY=<python> uses an existing interpreter that has pytest instead of the venv.

VENV := $(ROOT)/build/venv
PY   ?= $(VENV)/bin/python
PY_READY := $(if $(filter $(VENV)/bin/python,$(PY)),$(VENV)/.installed)

$(VENV)/.installed: $(ROOT)/tests/requirements.txt
	python3 -m venv $(VENV)
	$(VENV)/bin/pip install -q -r $<
	touch $@

UNIT_OBJS := $(patsubst $(ROOT)/tests/unit/%.cpp,$(BUILD)/unit/%.o,$(wildcard $(ROOT)/tests/unit/*.cpp))

$(BUILD)/unit/%.o: $(ROOT)/tests/unit/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(OUR_CXXFLAGS) -I$(ROOT)/tests/unit $(JSON_INC) -MMD -MP -c $< -o $@

$(BUILD)/bin/vsg-unit: $(UNIT_OBJS) $(jobs_LIB) $(audit_LIB) $(stepping_LIB) $(mux_LIB) $(ocr_LIB) $(subtitles_LIB) $(analysis_LIB) $(audio_LIB) $(media_LIB) $(base_LIB) $(FONT_BUNDLE) $(BUILD)/ffmpeg/.installed
	@mkdir -p $(BUILD)/bin
	$(CXX) $(SANITIZE) -o $@ $(UNIT_OBJS) $(FONT_BUNDLE) $(jobs_LIB) $(audit_LIB) $(stepping_LIB) $(mux_LIB) $(ocr_LIB) $(subtitles_LIB) $(analysis_LIB) $(audio_LIB) $(media_LIB) $(base_LIB) $(OPENCV_LINK) $(FFMPEG_LINK) $(ENCHANT_LINK) -lpthread

.PHONY: check unit
unit: $(BUILD)/bin/vsg-unit
check: dist $(BUILD)/bin/vsg-unit $(PY_READY)
	cd $(ROOT) && VSG_MODE=$(MODE) $(PY) -m pytest tests $(PYTEST_ARGS)

-include $(UNIT_OBJS:.o=.d)
