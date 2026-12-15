# Per-module build settings (included by libvipera/mk/module.mk).
# Defaults: every .c in src/ is compiled into module.so.
MODULE_SRCS   := $(wildcard $(MODULE_DIR)/src/*.c)
MODULE_CFLAGS :=
MODULE_LDLIBS :=
