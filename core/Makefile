CROSS   ?=
CC      := $(CROSS)gcc
CFLAGS  ?= -O2 -g
CFLAGS  += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -Iinclude -Isrc -D_FORTIFY_SOURCE=2 \
           -fstack-protector-strong
LDFLAGS ?=
BUILD   ?= build
VIPERA_VERSION := $(shell sed -n 's/.*VIPERA_VERSION "\(.*\)"/\1/p' src/core.h)

HAL_SRC  := $(wildcard src/hal/*.c)
CORE_SRC := src/main.c src/modmgr.c src/ui.c src/server.c src/cmd.c src/conf.c src/log.c src/util.c src/b64.c
RUN_SRC  := src/runner.c src/conf.c src/b64.c $(HAL_SRC)

all: $(BUILD)/vipera $(BUILD)/vipera-runner $(BUILD)/viperactl

$(BUILD)/vipera: $(CORE_SRC) $(wildcard src/*.h) $(wildcard include/vipera/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(CORE_SRC) $(LDFLAGS) -lm

$(BUILD)/vipera-runner: $(RUN_SRC) $(wildcard src/*.h) $(wildcard src/hal/*.h) $(wildcard include/vipera/*.h) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(RUN_SRC) $(LDFLAGS) -ldl -lpthread

$(BUILD)/viperactl: src/viperactl.c | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

$(BUILD):
	mkdir -p $@

FIXTURES := crash hang ok
fixtures: $(addprefix $(BUILD)/fixtures/,$(addsuffix /module.so,$(FIXTURES)))
$(BUILD)/fixtures/%/module.so: tests/fixture_%.c include/vipera/module.h
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fPIC -shared -fvisibility=hidden -o $@ $<

test: all fixtures
	./tests/run-tests.sh $(BUILD)

PREFIX ?= /usr
install: all
	install -Dm755 $(BUILD)/vipera         $(DESTDIR)$(PREFIX)/bin/vipera
	install -Dm755 $(BUILD)/viperactl      $(DESTDIR)$(PREFIX)/bin/viperactl
	install -Dm755 $(BUILD)/vipera-runner  $(DESTDIR)$(PREFIX)/lib/vipera/vipera-runner
	install -Dm644 include/vipera/module.h $(DESTDIR)$(PREFIX)/include/vipera/module.h
	install -Dm644 include/vipera/hal.h    $(DESTDIR)$(PREFIX)/include/vipera/hal.h
	install -Dm644 systemd/vipera.service  $(DESTDIR)/etc/systemd/system/vipera.service
	install -Dm644 config/vipera.conf      $(DESTDIR)/etc/vipera/vipera.conf
	install -d $(DESTDIR)$(PREFIX)/share/vipera/web
	install -m644 web/*                    $(DESTDIR)$(PREFIX)/share/vipera/web/

ARCH ?= $(if $(CROSS),$(patsubst %-linux-gnu-,%,$(CROSS)),$(shell uname -m))
dist: all
	rm -rf $(BUILD)/dist && $(MAKE) --no-print-directory install DESTDIR=$(abspath $(BUILD)/dist)
	tar -C $(BUILD)/dist -czf $(BUILD)/vipera-core-$(VIPERA_VERSION)-$(ARCH).tar.gz usr
	@echo "-> $(BUILD)/vipera-core-$(VIPERA_VERSION)-$(ARCH).tar.gz"

clean:
	rm -rf $(BUILD)

.PHONY: all fixtures test install dist clean
