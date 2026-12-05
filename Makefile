# vsg: one build for everything.
#
#   make            = make debug
#   make debug      build every library and program into build/debug/,
#                   the finished files into dist/debug/
#   make release    the same into build/release/ and dist/release/
#   make test       the debug build, then every test (tests/, pytest);
#                   PYTEST_ARGS="-k settings" passes arguments to pytest
#   make torch      download and unpack the pinned torch (mk/torch.mk)
#   make format     clang-format over our sources
#   make lint       clang-tidy over our sources
#   make clean      remove build/ and dist/
#
# Every library is built from libs/ and linked statically, so dist/<mode>/
# holds programs that run on their own. Two things are not ours to build:
# Qt 6 (the host's, for the GUI) and torch (a shared install outside the
# repo, for the GPU worker only; see mk/torch.mk). Without torch everything
# but vsg-gpu is built, and the app reports GPU features as unavailable.
#
# local.mk (not committed) may set machine-specific paths, e.g. TORCH_DIR.

MODE ?= debug
-include local.mk

.PHONY: all debug release test clean
all: debug

debug:
	@$(MAKE) --no-print-directory MODE=debug dist
release:
	@$(MAKE) --no-print-directory MODE=release dist
test:
	@$(MAKE) --no-print-directory MODE=debug check
clean:
	rm -rf build dist

ifneq ($(filter dist libs check unit torch format lint,$(MAKECMDGOALS)),)
include mk/build.mk
endif
