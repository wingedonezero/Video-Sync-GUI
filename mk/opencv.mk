# OpenCV 5.1.0 (libs/opencv, the whole release as published): its own CMake
# build, out of tree, static. Built: the core and image-processing modules,
# the video module (for one routine of it: findTransformECC, how one picture
# lies on another), the two modules those need (geometry, flann), and HarfBuzz from OpenCV's
# own 3rdparty folder, which its text drawing is written on. Everything else
# is switched off by name, so nothing installed on the host is looked for or
# picked up, and nothing is downloaded (its optional Unicode font would be);
# zlib is ours. The same optimised build in debug and release: it is not our
# code, and its results must not depend on which of our builds calls it.
#
# CPU_DISPATCH is empty: no code paths chosen by the CPU at run time, so a
# picture comes out the same on every machine (baseline SSE3, as upstream).
#
# First user: the OCR debug pictures (src/ocr). Second: how another release's
# picture lies on Source 1's, for the picture map (src/analysis/picture_lay).
# Its include path is those two modules' alone.

OPENCV_SRC := $(LIBS)/opencv
OPENCV     := $(BUILD)/opencv/install

OPENCV_OFF := BUILD_SHARED_LIBS BUILD_TESTS BUILD_PERF_TESTS BUILD_EXAMPLES BUILD_opencv_apps BUILD_DOCS BUILD_JAVA \
  BUILD_opencv_python2 BUILD_opencv_python3 BUILD_ZLIB WITH_IPP WITH_ITT WITH_OPENCL WITH_LAPACK WITH_EIGEN \
  WITH_PROTOBUF WITH_FLATBUFFERS WITH_TBB WITH_OPENMP WITH_VA WITH_VA_INTEL WITH_GTK WITH_QT WITH_FFMPEG \
  WITH_GSTREAMER WITH_V4L WITH_1394 WITH_OBSENSOR WITH_JPEG WITH_WEBP WITH_PNG WITH_TIFF WITH_OPENJPEG WITH_JASPER \
  WITH_OPENEXR WITH_AVIF WITH_UNIFONT WITH_ITALICFONT OPENCV_ALLOW_DOWNLOADS CV_TRACE
OPENCV_ARGS := -DCMAKE_BUILD_TYPE=Release -DBUILD_LIST=core,imgproc,video $(foreach o,$(OPENCV_OFF),-D$(o)=OFF) \
  -DWITH_HARFBUZZ=ON -DBUILD_HARFBUZZ=ON -DCPU_DISPATCH= -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
  -DZLIB_INCLUDE_DIR=$(ZLIB_SRC) -DZLIB_LIBRARY=$(ZLIB_LIB) -DCMAKE_INSTALL_PREFIX=$(OPENCV)
$(call args_stamp,$(BUILD)/opencv/args,$(OPENCV_ARGS))

# Configured and built when the arguments change (the sources are a release:
# they do not change under us; after editing them, remove build/<mode>/opencv).
# From an empty folder each time: CMake keeps what it was told before, and a
# module switched on in the arguments stayed off in a folder that had been
# configured without it (the video module, 2026-12-10).
$(BUILD)/opencv/.installed: $(BUILD)/opencv/args $(ZLIB_LIB)
	@rm -rf $(BUILD)/opencv/build $(BUILD)/opencv/install
	@mkdir -p $(BUILD)/opencv/build
	cd $(BUILD)/opencv/build && cmake -S $(OPENCV_SRC) -B . -G "Unix Makefiles" $(OPENCV_ARGS) > $(BUILD)/opencv/configure.log 2>&1 \
	    || { tail -30 $(BUILD)/opencv/configure.log; exit 1; }
	$(MAKE) -C $(BUILD)/opencv/build -j$(JOBS) install > $(BUILD)/opencv/build.log 2>&1 \
	    || { grep -B2 -A12 "error" $(BUILD)/opencv/build.log | head -60; exit 1; }
	touch $@

OPENCV_INC  := -isystem $(OPENCV)/include/opencv5
# in the order a static link needs: each library before the ones it uses
OPENCV_LIBS := $(OPENCV)/lib/libopencv_video.a $(OPENCV)/lib/libopencv_imgproc.a $(OPENCV)/lib/libopencv_geometry.a $(OPENCV)/lib/libopencv_flann.a \
               $(OPENCV)/lib/libopencv_core.a $(OPENCV)/lib/opencv5/3rdparty/liblibharfbuzz.a
OPENCV_LINK := $(OPENCV_LIBS) $(ZLIB_LIB) -ldl -lrt
# the same as a CMake list (for the GUI's build)
opencv_empty :=
opencv_space := $(opencv_empty) $(opencv_empty)
OPENCV_LINK_LIST := $(subst $(opencv_space),;,$(strip $(OPENCV_LINK)))
