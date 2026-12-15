# Shared build rules for one module. Called by build.sh:
#   make -f mk/module.mk MODULE_DIR=modules/<cat>/<name> OUT=out/<name> CROSS=aarch64-linux-gnu-
# Each module's own build.mk sets MODULE_SRCS / MODULE_CFLAGS / MODULE_LDLIBS.
MODULE_DIR     ?= $(error MODULE_DIR not set)
OUT            ?= out/$(notdir $(MODULE_DIR))
CROSS          ?= aarch64-linux-gnu-
VIPERA_INCLUDE ?= $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../../core/include)
LIBFZ_SDK      := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../sdk)

MODULE_SRCS   := $(wildcard $(MODULE_DIR)/src/*.c)
MODULE_CFLAGS :=
MODULE_LDLIBS :=
include $(MODULE_DIR)/build.mk

CC       := $(CROSS)gcc
HOSTCC   ?= cc
CFLAGS   ?= -O2 -g
BASEFLAGS = -std=gnu11 -Wall -Wextra -Wno-unused-parameter -I$(VIPERA_INCLUDE) -I$(MODULE_DIR)/src $(MODULE_CFLAGS)

# -z defs: fail at build time on undefined symbols instead of at dlopen time
$(OUT)/module.so: $(MODULE_SRCS) $(MODULE_DIR)/build.mk $(MODULE_DIR)/manifest.toml $(wildcard $(MODULE_DIR)/web/*)
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(BASEFLAGS) -fPIC -shared -fvisibility=hidden -Wl,-z,defs \
	    -o $@ $(MODULE_SRCS) $(MODULE_LDLIBS) -lpthread
	cp $(MODULE_DIR)/manifest.toml $(OUT)/manifest.toml
	@[ -f $(MODULE_DIR)/README.md ] && cp $(MODULE_DIR)/README.md $(OUT)/ || true
	@rm -rf $(OUT)/web; [ -d $(MODULE_DIR)/web ] && cp -r $(MODULE_DIR)/web $(OUT)/web || true

# Host-side unit test: links module sources with the mock host (sdk/vp_test.c)
TEST_SRCS := $(wildcard $(MODULE_DIR)/tests/*.c)
test: $(TEST_SRCS) $(MODULE_SRCS)
	@mkdir -p $(OUT)/test
	$(HOSTCC) -O0 -g $(BASEFLAGS) -I$(LIBFZ_SDK) -o $(OUT)/test/run $(TEST_SRCS) $(MODULE_SRCS) \
	    $(LIBFZ_SDK)/vp_test.c $(MODULE_LDLIBS) -lpthread
	$(OUT)/test/run

.PHONY: test
