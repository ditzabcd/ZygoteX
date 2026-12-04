# ZygoteX — Common NDK & Host Build Configuration
# Target NDK: r27d | Standard: C11

PROJECT_NAME    := ZygoteX
VER_NAME        ?= v1.0.0
VER_CODE        ?= 100

REQUIRED_NDK_VERSION := 27.3.13750724
MIN_API_LEVEL        := 26
ABIS                 := arm64-v8a armeabi-v7a x86 x86_64

BUILD_TYPE ?= release
BUILD_DIR  ?= build

# Resolve Android NDK without hardcoded machine paths
ifndef NDK_PATH
    ifneq ($(ANDROID_NDK_HOME),)
        NDK_PATH := $(ANDROID_NDK_HOME)
    else ifneq ($(ANDROID_NDK_ROOT),)
        NDK_PATH := $(ANDROID_NDK_ROOT)
    else ifneq ($(ANDROID_HOME),)
        NDK_PATH := $(ANDROID_HOME)/ndk/$(REQUIRED_NDK_VERSION)
    else ifneq ($(ANDROID_SDK_ROOT),)
        NDK_PATH := $(ANDROID_SDK_ROOT)/ndk/$(REQUIRED_NDK_VERSION)
    endif
endif

# Detect host OS tag for NDK prebuilt toolchain
UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)
ifeq ($(UNAME_S),Linux)
    HOST_TAG := linux-x86_64
else ifeq ($(UNAME_S),Darwin)
    ifeq ($(UNAME_M),arm64)
        HOST_TAG := darwin-arm64
    else
        HOST_TAG := darwin-x86_64
    endif
else
    HOST_TAG := windows-x86_64
endif

TOOLCHAIN_BIN := $(NDK_PATH)/toolchains/llvm/prebuilt/$(HOST_TAG)/bin
SYSROOT       := $(NDK_PATH)/toolchains/llvm/prebuilt/$(HOST_TAG)/sysroot

CC      := $(TOOLCHAIN_BIN)/clang
AR      := $(TOOLCHAIN_BIN)/llvm-ar
STRIP   := $(TOOLCHAIN_BIN)/llvm-strip
READELF := $(TOOLCHAIN_BIN)/llvm-readelf

# Host compiler for native C11 unit tests
HOST_CC ?= cc

# Map Android ABI to LLVM target triple (Stripped whitespace to fix clang error)
define abi_triple
$(strip \
$(if $(filter arm64-v8a,$(1)),aarch64-linux-android$(MIN_API_LEVEL),\
$(if $(filter armeabi-v7a,$(1)),armv7a-linux-androideabi$(MIN_API_LEVEL),\
$(if $(filter x86,$(1)),i686-linux-android$(MIN_API_LEVEL),\
$(if $(filter x86_64,$(1)),x86_64-linux-android$(MIN_API_LEVEL),\
$(error Unsupported ABI: $(1)))))))
endef

# Reproducible build path normalization
REPRO_FLAGS := -ffile-prefix-map=$(CURDIR)=. -fdebug-prefix-map=$(CURDIR)=.

# Base C11 compiler flags
BASE_CFLAGS := \
    -std=c11 \
    -D_GNU_SOURCE \
    -DZX_VER_NAME=\"$(VER_NAME)\" \
    -DZX_VER_CODE=$(VER_CODE) \
    -Wall \
    -Wextra \
    -Werror \
    -Wpedantic \
    -Wshadow \
    -Wstrict-prototypes \
    -Wmissing-prototypes \
    -Wformat=2 \
    -fno-common \
    -fvisibility=hidden \
    -ffunction-sections \
    -fdata-sections \
    $(REPRO_FLAGS)

ifeq ($(BUILD_TYPE),debug)
    CFLAGS := $(BASE_CFLAGS) -O0 -g3 -DZX_DEBUG=1
    LDFLAGS := -Wl,--build-id=sha1 -Wl,-z,relro -Wl,-z,now
else
    CFLAGS := $(BASE_CFLAGS) -Os -flto -DNDEBUG -fno-unwind-tables -fno-asynchronous-unwind-tables
    LDFLAGS := -flto -Wl,--gc-sections -Wl,--icf=safe -Wl,--exclude-libs,ALL \
               -Wl,--build-id=none -Wl,-z,relro -Wl,-z,now
endif

HOST_CFLAGS := \
    -std=c11 \
    -D_GNU_SOURCE \
    -DZX_VER_NAME=\"$(VER_NAME)\" \
    -DZX_VER_CODE=$(VER_CODE) \
    -O2 \
    -g \
    -Wall \
    -Wextra \
    -Werror \
    -Wpedantic \
    -Wshadow \
    -Wstrict-prototypes \
    -Wmissing-prototypes \
    -Iinclude \
    -Itests
