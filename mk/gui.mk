# vsg-gui (src/gui, Qt 6 Widgets): the GUI, linked with the engine like the
# command line. Qt is the host's (Qt 6 Widgets development files); everything
# else is ours. Built by CMake (for Qt's moc), driven from here.

GUI_SRC  := $(ROOT)/src/gui
GUI_DIR  := $(BUILD)/gui
ifeq ($(MODE),release)
GUI_TYPE := Release
else
GUI_TYPE := Debug
endif
GUI_ARGS := -DCMAKE_BUILD_TYPE=$(GUI_TYPE) -DOUR_LIBS="$(engine_LIB);$(jobs_LIB);$(audit_LIB);$(stepping_LIB);$(mux_LIB);$(ocr_LIB);$(subtitles_LIB);$(analysis_LIB);$(audio_LIB);$(media_LIB);$(base_LIB)" \
            -DSRC_INCLUDE=$(ROOT)/src -DFFMPEG_PKGCONFIG=$(FFMPEG)/lib/pkgconfig:$(PC) -DFONT_BUNDLE=$(FONT_BUNDLE) -DNET_BUNDLE=$(NET_BUNDLE) \
            -DVSG_VERSION=$(VSG_VERSION) -DSANITIZE="$(SANITIZE)" -DENCHANT_LINK="$(ENCHANT_LINK)" -DOPENCV_LINK="$(OPENCV_LINK_LIST)"
$(call args_stamp,$(GUI_DIR)/args,$(GUI_ARGS))

$(GUI_DIR)/build/Makefile: $(GUI_DIR)/args $(GUI_SRC)/CMakeLists.txt $(BUILD)/ffmpeg/.installed
	@mkdir -p $(GUI_DIR)/build
	cd $(GUI_DIR)/build && cmake $(GUI_SRC) $(GUI_ARGS) >/dev/null
	touch $@

$(BUILD)/bin/vsg-gui: $(GUI_DIR)/build/Makefile $(OUR_LIBS) $(FONT_BUNDLE) $(NET_BUNDLE) $(call src_files,$(GUI_SRC)) \
                      $(wildcard $(ROOT)/src/engine/*.h) $(BUILD)/ffmpeg/.installed
	$(MAKE) -C $(GUI_DIR)/build -j$(JOBS) vsg-gui
	@mkdir -p $(BUILD)/bin
	cp -f $(GUI_DIR)/build/vsg-gui $@
ifeq ($(MODE),release)
	strip $@
endif
