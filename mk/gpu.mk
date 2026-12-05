# vsg-gpu (src/gpu): the GPU worker, the only program that links torch and
# the only sources that may include its headers. The engine starts it for one
# task and reads its messages (src/base/worker_protocol.h); it exits when the
# task ends, which frees the GPU memory.
#
# Built only when torch is installed (mk/torch.mk). It is compiled without
# the sanitizers: torch and the ROCm runtime under it are not sanitizer-clean,
# and it shares no object code with the other programs (it uses only header
# files of src/base).

ifneq ($(TORCH_FOUND),)
GPU_OBJS := $(patsubst $(ROOT)/src/gpu/%.cpp,$(BUILD)/gpu/%.o,$(wildcard $(ROOT)/src/gpu/*.cpp))
GPU_CXXFLAGS := -std=c++23 -fPIC -ffp-contract=off $(OUR_OPT) $(OUR_WARN) -I$(ROOT)/src $(JSON_INC) \
                -isystem $(TORCH_DIR)/include -isystem $(TORCH_DIR)/include/torch/csrc/api/include \
                -DVSG_VERSION='"$(VSG_VERSION)"' -DVSG_TORCH_VERSION='"$(TORCH_VERSION)"'
GPU_LINK := -L$(TORCH_DIR)/lib -Wl,-rpath,$(TORCH_DIR)/lib \
            -Wl,--no-as-needed -ltorch -ltorch_cpu -ltorch_hip -lc10 -lc10_hip -Wl,--as-needed -lpthread

# Which torch it was built against is part of its arguments: pointing
# TORCH_DIR elsewhere, or a new TORCH_VERSION, rebuilds the worker.
$(call args_stamp,$(BUILD)/gpu/args,$(TORCH_DIR) $(TORCH_VERSION) $(OUR_OPT))

$(BUILD)/gpu/%.o: $(ROOT)/src/gpu/%.cpp $(BUILD)/gpu/args
	@mkdir -p $(dir $@)
	$(CXX) $(GPU_CXXFLAGS) -MMD -MP -c $< -o $@

# The library objects the worker shares with the other programs: the
# correctly rounded log and log10 (libs/core-math, built without sanitizers
# like every library), for base/crmath.h.
GPU_MATH := $(BUILD)/base/coremath/log10.o $(BUILD)/base/coremath/log.o

$(BUILD)/bin/vsg-gpu: $(GPU_OBJS) $(GPU_MATH) $(BUILD)/gpu/args
	@mkdir -p $(BUILD)/bin
	$(CXX) -o $@ $(GPU_OBJS) $(GPU_MATH) $(GPU_LINK)
ifeq ($(MODE),release)
	strip $@
endif

DIST_PROGRAMS += $(DIST)/vsg-gpu
-include $(GPU_OBJS:.o=.d)
else
$(info torch $(TORCH_VERSION) not found at $(TORCH_DIR): vsg-gpu is not built (./build.sh torch))
endif
