# torch (the C++ library, ROCm build): the one dependency that is neither in
# libs/ nor built by us. It is a pinned, prebuilt package unpacked once into a
# shared folder outside the repo, so every worktree and both build modes use
# the same copy (the download is 6 GB). We build against it: its headers are
# included by src/gpu only, and vsg-gpu loads its libraries from there.
#
#   TORCH_DIR   where the build finds it: $(TORCH_ROOT)/$(TORCH_VERSION),
#               holding include/ and lib/. local.mk may point it elsewhere.
#   make torch  downloads and unpacks the pinned version into that place.
#               TORCH_ROOT must exist and be writable first:
#                   sudo mkdir -p /opt/libtorch && sudo chown "$USER": /opt/libtorch
#
# The package is PyTorch's own pip wheel, not its "libtorch" zip. A wheel is
# a zip file: only its torch/include, torch/lib and torch/share folders are
# unpacked, and no Python is involved. Both packages hold the same compiled
# library (same build ID; every loaded byte is equal), but the zip's copy of
# libtorch_cpu.so cannot be loaded: PyTorch's libtorch packaging runs
# `strip --strip-debug` and `objcopy --add-gnu-debuglink` on it after patchelf
# has already rearranged it, and the binutils of their build image leaves one
# emptied load segment behind with a file offset that does not match its
# address. The loader checks every load segment, empty or not, and refuses
# the file ("ELF load command address/offset not page-aligned"). The wheel is
# packaged without that strip step for ROCm, so its copy is intact; it also
# has a checksum PyTorch publishes. Only 2.12.1's zip has this: the 2.13.0,
# 2.14.0 and 2.14.1 zips load, so when TORCH_VERSION is raised this goes back
# to the libtorch zip. Details, the reproduction and the newer zips' checksums:
# docs/plans/native-rewrite.md, "torch package".
#
# The version stays the one the Python reference runs until the port matches
# it (docs/plans/native-rewrite.md); a new version unpacks next to the old.

TORCH_VERSION := 2.12.1+rocm7.2
TORCH_ROOT    ?= /opt/libtorch
# Where `make torch` puts it: always the pinned place, whatever TORCH_DIR says
# (a local.mk override must not make the download think it is already done).
TORCH_HOME    := $(TORCH_ROOT)/$(TORCH_VERSION)
TORCH_DIR     ?= $(TORCH_HOME)
# The wheel for any one Python version will do: the folders taken from it do
# not depend on it. The sha256 is the one PyTorch's index publishes for this
# file (https://download.pytorch.org/whl/rocm7.2/torch/).
TORCH_URL     := https://download.pytorch.org/whl/rocm7.2/torch-2.12.1%2Brocm7.2-cp313-cp313-manylinux_2_28_x86_64.whl
TORCH_SHA256  := 2f427b68ca07991c7a323326eaeb12cf9843f657363c8e1a33ebf4c6008c99f6
TORCH_FILE    := $(TORCH_ROOT)/download/torch-$(TORCH_VERSION).whl

TORCH_FOUND := $(wildcard $(TORCH_DIR)/lib/libtorch.so)

.PHONY: torch
torch:
	@if [ -e "$(TORCH_HOME)/lib/libtorch.so" ]; then \
	    echo "torch $(TORCH_VERSION) is already at $(TORCH_HOME)"; exit 0; fi; \
	if [ ! -d "$(TORCH_ROOT)" ] || [ ! -w "$(TORCH_ROOT)" ]; then \
	    echo "$(TORCH_ROOT) does not exist or is not writable. Create it once:"; \
	    echo "    sudo mkdir -p $(TORCH_ROOT) && sudo chown \"\$$USER\": $(TORCH_ROOT)"; exit 1; fi; \
	set -e; mkdir -p "$(TORCH_ROOT)/download"; \
	echo "downloading torch $(TORCH_VERSION) (about 6 GB) to $(TORCH_FILE)"; \
	curl -L --fail -C - -o "$(TORCH_FILE)" "$(TORCH_URL)"; \
	sum=$$(sha256sum "$(TORCH_FILE)" | cut -d' ' -f1); \
	[ "$$sum" = "$(TORCH_SHA256)" ] || { echo "sha256 mismatch: got $$sum, pinned $(TORCH_SHA256)"; exit 1; }; \
	mkdir "$(TORCH_ROOT)/unpack-$(TORCH_VERSION)"; \
	unzip -q "$(TORCH_FILE)" 'torch/include/*' 'torch/lib/*' 'torch/share/*' -d "$(TORCH_ROOT)/unpack-$(TORCH_VERSION)"; \
	mv "$(TORCH_ROOT)/unpack-$(TORCH_VERSION)/torch" "$(TORCH_HOME)"; \
	rmdir "$(TORCH_ROOT)/unpack-$(TORCH_VERSION)"; \
	for lib in libtorch.so libtorch_cpu.so libtorch_hip.so libc10.so libc10_hip.so; do \
	    ldd "$(TORCH_HOME)/lib/$$lib" >/dev/null 2>&1 || { \
	        echo "$(TORCH_HOME)/lib/$$lib cannot be loaded on this system: this torch package is not usable here"; exit 1; }; \
	done; \
	echo "torch $(TORCH_VERSION) is at $(TORCH_HOME); the download stays in $(TORCH_ROOT)/download"; \
	if [ "$(TORCH_DIR)" != "$(TORCH_HOME)" ]; then \
	    echo "note: the build still uses TORCH_DIR=$(TORCH_DIR) (set in local.mk): remove that line to use this one"; fi
