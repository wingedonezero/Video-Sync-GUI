# Formatting and lint for our own sources (never libs/).
#
#   make format   clang-format -i, style from .clang-format
#   make lint     clang-tidy, checks from .clang-tidy, with each module's
#                 compile flags (run after a debug build: media needs
#                 FFmpeg's installed headers)

OUR_SOURCES := $(shell find $(ROOT)/src $(ROOT)/tests/unit \( -name '*.cpp' -o -name '*.h' \) 2>/dev/null)
TIDY_BASE   := -std=c++23 -I$(ROOT)/src -DVSG_VERSION='"$(VSG_VERSION)"' $(JSON_INC)

.PHONY: format lint
format:
	clang-format -i $(OUR_SOURCES)

lint:
	clang-tidy --quiet $(wildcard $(ROOT)/src/base/*.cpp) -- $(TIDY_BASE) -isystem $(LIBS)/tomlc17
	clang-tidy --quiet $(wildcard $(ROOT)/src/media/*.cpp) -- $(TIDY_BASE) -isystem $(FFMPEG)/include
	clang-tidy --quiet $(wildcard $(ROOT)/src/analysis/*.cpp $(ROOT)/src/audio/*.cpp $(ROOT)/src/stepping/*.cpp $(ROOT)/src/mux/*.cpp $(ROOT)/src/jobs/*.cpp $(ROOT)/src/engine/*.cpp $(ROOT)/src/cli/*.cpp) -- $(TIDY_BASE)
