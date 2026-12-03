include common.mk

OUT_DIR  := $(BUILD_DIR)/out
OBJ_DIR  := $(BUILD_DIR)/obj/$(BUILD_TYPE)

CORE_SRCS := \
    src/core/log.c \
    src/core/elf_parser.c \
    src/core/plt_hook.c

IPC_SRCS := \
    src/ipc/socket.c

PLATFORM_SRCS := \
    src/platform/android.c \
    src/platform/root_backend.c

MODULE_SRCS := \
    src/module/discovery.c \
    src/module/registry.c \
    src/module/api_bridge.c

COMPAT_SRCS := \
    src/compatibility/compat_layer.c

LOADER_SRCS := \
    $(CORE_SRCS) \
    $(IPC_SRCS) \
    $(MODULE_SRCS) \
    $(COMPAT_SRCS) \
    src/core/loader_entry.c

DAEMON_SRCS := \
    $(CORE_SRCS) \
    $(IPC_SRCS) \
    $(PLATFORM_SRCS) \
    src/module/discovery.c \
    src/daemon/main.c \
    src/daemon/event_loop.c \
    src/daemon/companion.c

CTL_SRCS := \
    $(CORE_SRCS) \
    $(IPC_SRCS) \
    $(PLATFORM_SRCS) \
    src/platform/ptrace_inject.c \
    src/platform/monitor.c \
    src/platform/supervisor_main.c

TEST_CORE_SRCS := \
    src/core/log.c \
    src/core/elf_parser.c \
    src/core/plt_hook.c \
    src/ipc/socket.c \
    src/compatibility/compat_layer.c \
    src/module/discovery.c \
    src/module/api_bridge.c \
    src/module/registry.c

TEST_COMPAT_SRCS := \
    src/core/log.c \
    src/core/elf_parser.c \
    src/core/plt_hook.c \
    src/ipc/socket.c \
    src/compatibility/compat_layer.c \
    src/module/discovery.c \
    src/module/api_bridge.c \
    src/module/registry.c

TEST_DAEMON_SRCS := \
    src/core/log.c \
    src/ipc/socket.c \
    src/platform/android.c \
    src/platform/root_backend.c \
    src/module/discovery.c \
    src/daemon/event_loop.c \
    src/daemon/companion.c

.PHONY: all build release debug verify-ndk verify-elf test package verify clean

all: release

verify-ndk:
	@if [ -z "$(NDK_PATH)" ] || [ ! -d "$(NDK_PATH)" ]; then \
		echo "ERROR: Android NDK not found. Set ANDROID_NDK_HOME or NDK_PATH."; \
		exit 1; \
	fi
	@if [ ! -f "$(NDK_PATH)/source.properties" ]; then \
		echo "ERROR: Missing source.properties in $(NDK_PATH)"; \
		exit 1; \
	fi
	@ACTUAL_VER=$$(grep '^Pkg.Revision' "$(NDK_PATH)/source.properties" | cut -d'=' -f2 | tr -d ' '); \
	if [ "$$ACTUAL_VER" != "$(REQUIRED_NDK_VERSION)" ]; then \
		echo "ERROR: Expected NDK $(REQUIRED_NDK_VERSION), found $$ACTUAL_VER"; \
		exit 1; \
	fi
	@if [ ! -x "$(CC)" ]; then \
		echo "ERROR: Clang compiler not found at $(CC)"; \
		exit 1; \
	fi
	@echo "[NDK OK] Verified Android NDK $$ACTUAL_VER at $(NDK_PATH)"

release:
	@$(MAKE) BUILD_TYPE=release build

debug:
	@$(MAKE) BUILD_TYPE=debug build

build: verify-ndk
	@mkdir -p $(OUT_DIR)
	@for abi in $(ABIS); do \
		echo "=== Building $(PROJECT_NAME) for ABI: $$abi ($(BUILD_TYPE)) ==="; \
		$(MAKE) build-abi ABI=$$abi BUILD_TYPE=$(BUILD_TYPE); \
	done

ifdef ABI
TRIPLE      := $(call abi_triple,$(ABI))
ABI_OBJ_DIR := $(OBJ_DIR)/$(ABI)
ABI_OUT_DIR := $(OUT_DIR)/$(ABI)

LOADER_SO   := $(ABI_OUT_DIR)/libzygotex.so
DAEMON_BIN  := $(ABI_OUT_DIR)/zygotexd
CTL_BIN     := $(ABI_OUT_DIR)/zygotex-ctl

LOADER_OBJS := $(patsubst src/%.c,$(ABI_OBJ_DIR)/loader/%.o,$(LOADER_SRCS))
DAEMON_OBJS := $(patsubst src/%.c,$(ABI_OBJ_DIR)/daemon/%.o,$(DAEMON_SRCS))
CTL_OBJS    := $(patsubst src/%.c,$(ABI_OBJ_DIR)/ctl/%.o,$(CTL_SRCS))

.PHONY: build-abi
build-abi: $(LOADER_SO) $(DAEMON_BIN) $(CTL_BIN)

$(ABI_OBJ_DIR)/loader/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) --target=$(TRIPLE) --sysroot=$(SYSROOT) -fPIC \
		$(CFLAGS) -Iinclude -Isrc -DZX_BUILD_LOADER=1 -c $< -o $@

$(ABI_OBJ_DIR)/daemon/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) --target=$(TRIPLE) --sysroot=$(SYSROOT) -fPIE \
		$(CFLAGS) -Iinclude -Isrc -DZX_BUILD_DAEMON=1 -c $< -o $@

$(ABI_OBJ_DIR)/ctl/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) --target=$(TRIPLE) --sysroot=$(SYSROOT) -fPIE \
		$(CFLAGS) -Iinclude -Isrc -DZX_BUILD_CTL=1 -c $< -o $@

$(LOADER_SO): $(LOADER_OBJS)
	@mkdir -p $(dir $@)
	$(CC) --target=$(TRIPLE) --sysroot=$(SYSROOT) -shared -fPIC \
		$(CFLAGS) $(LOADER_OBJS) $(LDFLAGS) -ldl -llog -o $@
ifeq ($(BUILD_TYPE),release)
	$(STRIP) --strip-unneeded $@
endif

$(DAEMON_BIN): $(DAEMON_OBJS)
	@mkdir -p $(dir $@)
	$(CC) --target=$(TRIPLE) --sysroot=$(SYSROOT) -fPIE -pie \
		$(CFLAGS) $(DAEMON_OBJS) $(LDFLAGS) -ldl -llog -o $@
ifeq ($(BUILD_TYPE),release)
	$(STRIP) --strip-unneeded $@
endif

$(CTL_BIN): $(CTL_OBJS)
	@mkdir -p $(dir $@)
	$(CC) --target=$(TRIPLE) --sysroot=$(SYSROOT) -fPIE -pie \
		$(CFLAGS) $(CTL_OBJS) $(LDFLAGS) -ldl -llog -o $@
ifeq ($(BUILD_TYPE),release)
	$(STRIP) --strip-unneeded $@
endif
endif

verify-elf:
	@for abi in $(ABIS); do \
		for bin in libzygotex.so zygotexd zygotex-ctl; do \
			FILE="$(OUT_DIR)/$$abi/$$bin"; \
			test -f "$$FILE" || { echo "MISSING: $$FILE"; exit 1; }; \
			$(READELF) -h "$$FILE" | grep -q "ELF" || { echo "INVALID ELF: $$FILE"; exit 1; }; \
		done; \
		echo "[ELF OK] $$abi -> libzygotex.so, zygotexd, zygotex-ctl"; \
	done

test:
	@mkdir -p $(BUILD_DIR)/tests
	$(HOST_CC) $(HOST_CFLAGS) tests/api/test_foundation.c -o $(BUILD_DIR)/tests/test_foundation
	@$(BUILD_DIR)/tests/test_foundation
	$(HOST_CC) $(HOST_CFLAGS) -Isrc $(TEST_COMPAT_SRCS) tests/compatibility/test_compat.c -ldl -o $(BUILD_DIR)/tests/test_compat
	@$(BUILD_DIR)/tests/test_compat
	$(HOST_CC) $(HOST_CFLAGS) -Isrc $(TEST_CORE_SRCS) tests/api/test_core_modules.c -ldl -o $(BUILD_DIR)/tests/test_core_modules
	@$(BUILD_DIR)/tests/test_core_modules
	$(HOST_CC) $(HOST_CFLAGS) -Isrc $(TEST_DAEMON_SRCS) tests/api/test_daemon_platform.c -ldl -o $(BUILD_DIR)/tests/test_daemon_platform
	@$(BUILD_DIR)/tests/test_daemon_platform

package: release verify-elf
	@chmod +x scripts/package.sh
	@./scripts/package.sh "$(VER_NAME)" "$(VER_CODE)"

verify:
	@chmod +x scripts/verify.sh
	@./scripts/verify.sh "$(VER_NAME)" "$(VER_CODE)"

package: release verify-elf
	@chmod +x scripts/package.sh
	@./scripts/package.sh "$(VER_NAME)" "$(VER_CODE)"

verify:
	@chmod +x scripts/verify.sh
	@./scripts/verify.sh


clean:
	@rm -rf $(BUILD_DIR)
	@echo "[CLEAN] Removed $(BUILD_DIR)"
