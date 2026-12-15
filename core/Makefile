# raspberry-flippa core
#   make                      native build (for testing on a Linux PC / WSL2)
#   make CROSS=aarch64-linux-gnu-   cross-compile for the Pi 4 (64-bit OS)
#   make install DESTDIR=/path/to/rootfs
CROSS   ?=
CC      := $(CROSS)gcc
CFLAGS  ?= -O2 -g
CFLAGS  += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -Iinclude -Isrc -D_FORTIFY_SOURCE=2 \
           -fstack-protector-strong
LDFLAGS ?=
BUILD   ?= build
FLIPPA_VERSION := $(shell sed -n 's/.*FLIPPA_VERSION "\(.*\)"/\1/p' src/core.h)

HAL_SRC  := $(wildcard src/hal/*.c)
CORE_SRC := src/main.c src/modmgr.c src/ui.c src/server.c src/cmd.c src/conf.c src/log.c src/util.c
RUN_SRC  := src/runner.c src/conf.c $(HAL_SRC)

all: $(BUILD)/flippa $(BUILD)/flippa-runner $(BUILD)/flippactl

$(BUILD)/flippa: $(CORE_SRC) $(wildcard src/*.h) $(wildcard include/flippa/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(CORE_SRC) $(LDFLAGS) -lm

# The runner exports nothing to modules except the host table, so no -rdynamic.
$(BUILD)/flippa-runner: $(RUN_SRC) $(wildcard src/*.h) $(wildcard src/hal/*.h) $(wildcard include/flippa/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(RUN_SRC) $(LDFLAGS) -ldl -lpthread

$(BUILD)/flippactl: src/flippactl.c | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

$(BUILD):
	mkdir -p $@

# Test fixtures (not real modules): crash / hang / ok, used by tests/run-tests.sh
FIXTURES := crash hang ok
fixtures: $(addprefix $(BUILD)/fixtures/,$(addsuffix /module.so,$(FIXTURES)))
$(BUILD)/fixtures/%/module.so: tests/fixture_%.c include/flippa/module.h
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fPIC -shared -fvisibility=hidden -o $@ $<

test: all fixtures
	./tests/run-tests.sh $(BUILD)

PREFIX ?= /usr
install: all
	install -Dm755 $(BUILD)/flippa         $(DESTDIR)$(PREFIX)/bin/flippa
	install -Dm755 $(BUILD)/flippactl      $(DESTDIR)$(PREFIX)/bin/flippactl
	install -Dm755 $(BUILD)/flippa-runner  $(DESTDIR)$(PREFIX)/lib/flippa/flippa-runner
	install -Dm644 include/flippa/module.h $(DESTDIR)$(PREFIX)/include/flippa/module.h
	install -Dm644 include/flippa/hal.h    $(DESTDIR)$(PREFIX)/include/flippa/hal.h
	install -Dm644 systemd/flippa.service  $(DESTDIR)/etc/systemd/system/flippa.service
	install -Dm644 config/flippa.conf      $(DESTDIR)/etc/flippa/flippa.conf
	install -d $(DESTDIR)$(PREFIX)/share/flippa/web
	install -m644 web/*                    $(DESTDIR)$(PREFIX)/share/flippa/web/

# Core update tarball for `flippa-recovery core-update` (binaries only, no config)
ARCH ?= $(if $(CROSS),$(patsubst %-linux-gnu-,%,$(CROSS)),$(shell uname -m))
dist: all
	rm -rf $(BUILD)/dist && $(MAKE) --no-print-directory install DESTDIR=$(abspath $(BUILD)/dist)
	tar -C $(BUILD)/dist -czf $(BUILD)/flippa-core-$(FLIPPA_VERSION)-$(ARCH).tar.gz usr
	@echo "-> $(BUILD)/flippa-core-$(FLIPPA_VERSION)-$(ARCH).tar.gz"

clean:
	rm -rf $(BUILD)

.PHONY: all fixtures test install dist clean
