# torch (the C++ library, ROCm build): the one dependency that is neither in
# libs/ nor built by us. It is a pinned, prebuilt package unpacked once into a
# shared folder outside the repo, so every worktree and both build modes use
# the same copy (the download is 6 GB). We build against it: its headers are
# included by src/gpu only, and vsg-gpu loads its libraries from there.
#
#   TORCH_DIR   where this version is: $(TORCH_ROOT)/$(TORCH_VERSION), holding
#               include/ and lib/. local.mk may point it elsewhere (a pip
#               wheel's torch/ folder has the same layout).
#   make torch  downloads and unpacks the pinned version into TORCH_DIR.
#               TORCH_ROOT must exist and be writable first:
#                   sudo mkdir -p /opt/libtorch && sudo chown "$USER": /opt/libtorch
#
# The version stays the one the Python reference runs until the port matches
# it (docs/plans/native-rewrite.md); a new version unpacks next to the old.

TORCH_VERSION := 2.12.1+rocm7.2
TORCH_ROOT    ?= /opt/libtorch
TORCH_DIR     ?= $(TORCH_ROOT)/$(TORCH_VERSION)
TORCH_URL     := https://download.pytorch.org/libtorch/rocm7.2/libtorch-shared-with-deps-2.12.1%2Brocm7.2.zip
TORCH_ZIP     := $(TORCH_ROOT)/download/libtorch-$(TORCH_VERSION).zip
# sha256 of the zip. Empty until the first download: `make torch` prints the
# value it computed, to be pinned here.
TORCH_SHA256  :=

TORCH_FOUND := $(wildcard $(TORCH_DIR)/lib/libtorch.so)

.PHONY: torch
torch:
	@if [ -e "$(TORCH_DIR)/lib/libtorch.so" ]; then \
	    echo "torch $(TORCH_VERSION) is already at $(TORCH_DIR)"; exit 0; fi; \
	if [ ! -d "$(TORCH_ROOT)" ] || [ ! -w "$(TORCH_ROOT)" ]; then \
	    echo "$(TORCH_ROOT) does not exist or is not writable. Create it once:"; \
	    echo "    sudo mkdir -p $(TORCH_ROOT) && sudo chown \"\$$USER\": $(TORCH_ROOT)"; exit 1; fi; \
	set -e; mkdir -p "$(TORCH_ROOT)/download"; \
	echo "downloading torch $(TORCH_VERSION) (about 6 GB) to $(TORCH_ZIP)"; \
	curl -L --fail -C - -o "$(TORCH_ZIP)" "$(TORCH_URL)"; \
	sum=$$(sha256sum "$(TORCH_ZIP)" | cut -d' ' -f1); \
	if [ -n "$(TORCH_SHA256)" ]; then \
	    [ "$$sum" = "$(TORCH_SHA256)" ] || { echo "sha256 mismatch: got $$sum, pinned $(TORCH_SHA256)"; exit 1; }; \
	else \
	    echo "sha256 $$sum (not pinned yet: put it in TORCH_SHA256, mk/torch.mk)"; fi; \
	mkdir "$(TORCH_ROOT)/unpack-$(TORCH_VERSION)"; \
	unzip -q "$(TORCH_ZIP)" -d "$(TORCH_ROOT)/unpack-$(TORCH_VERSION)"; \
	mv "$(TORCH_ROOT)/unpack-$(TORCH_VERSION)/libtorch" "$(TORCH_DIR)"; \
	rmdir "$(TORCH_ROOT)/unpack-$(TORCH_VERSION)"; \
	echo "torch $(TORCH_VERSION) is at $(TORCH_DIR); the zip stays in $(TORCH_ROOT)/download"
