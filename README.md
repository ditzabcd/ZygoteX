# ZygoteX

ZygoteX is a lightweight, standalone Zygisk API implementation for Android root solutions. It injects native Zygisk modules into Android Zygote processes using `ptrace` process monitoring and custom ELF loading without relying on WebUI components or Magisk's built-in Zygisk runtime.

## Overview

Modern Android root frameworks such as KernelSU and APatch do not include a built-in Zygisk runtime, while Magisk users may prefer an independent Zygisk loader. ZygoteX bridges this gap by running a minimal native monitoring daemon and ptrace injector that intercepts Zygote process initialization and exposes the standard Zygisk module ABI (v1 through v5).

This project is a clean-room C recode and structural simplification derived from ReZygisk, removing unnecessary dependencies and web-based management interfaces in favor of a deterministic native-only footprint.

## Features

- **Full Zygisk ABI Support**: Compatible with Zygisk module API versions 1 through 5 (`preAppSpecialize`, `postAppSpecialize`, `preServerSpecialize`, `postServerSpecialize`).
- **Multi-Root Backend Detection**: Automatically detects and integrates with KernelSU (ioctl and legacy prctl), APatch, and Magisk environments.
- **Mount Namespace Isolation**: Separates clean (unmounted) and mounted namespaces per process based on root manager denylist/umount policies.
- **Custom ELF Loader (`csoloader`)**: Maps module shared libraries directly into target processes without leaving standard `dlopen` link-map artifacts.
- **Companion Process Support**: Spawns isolated root companion processes per module via double-forked Unix domain sockets.
- **Android 15–17+ JNI Signature Support**: Automatically adapts to updated `nativeForkAndSpecialize` and `nativeSpecializeAppProcess` JNI signatures.

## Architecture Overview

ZygoteX consists of three native components built for both 32-bit and 64-bit architectures:

1. **`zygisk-ptrace32` / `zygisk-ptrace64` (`loader/src/ptracer`)**:
   - Attaches to `init` (`PID 1`) via `PTRACE_SEIZE` with `PTRACE_O_TRACEFORK` to detect `zygote` and `zygote64` spawns.
   - Maps `libzygisk.so` into newly spawned Zygote processes and invokes its `entry` symbol.
2. **`libzygisk.so` (`loader/src/injector`)**:
   - Hooks `jniRegisterNativeMethods` and `pthread_attr_setstacksize` inside `libandroid_runtime.so` via PLT hooking (`plti`).
   - Intercepts `com.android.internal.os.Zygote` specialization methods, manages mount namespace switching, dispatches module callbacks, and unmaps itself from denylisted processes.
3. **`zygiskd32` / `zygiskd64` (`zygiskd/src`)**:
   - Privileged background daemon running in the `init` mount namespace.
   - Queries root permissions and umount policies from KernelSU, APatch, or Magisk, caches clean/mounted namespace file descriptors, and manages module companion sockets.

## Compatibility

- **Android Versions**: Android 9.0 (API 28) through Android 16/17+
- **Architectures**: `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86`
- **Supported Root Implementations**:
  - KernelSU / KernelSU Next (kernel version >= `MIN_KSU_VERSION`)
  - APatch (`apd` >= `MIN_APATCH_VERSION`)
  - Magisk (`magisk` >= `MIN_MAGISK_VERSION`)

## Requirements

- Rooted Android device running KernelSU, APatch, or Magisk.
- Built-in Zygisk in Magisk must be disabled if using ZygoteX on Magisk to avoid hook conflicts.
- Only one Zygisk provider module should be active at a time.

## Build Information

ZygoteX is built exclusively through automated GitHub Actions pipelines using the Android NDK LLVM/Clang toolchain and GNU Make (`make release`). Local builds and Gradle wrappers are not used in this repository.

## Installation

1. Download the latest `ZygoteX-vX.Y.Z-release.zip` package from the [GitHub Releases](../../releases) page.
2. Open your root manager application (**KernelSU**, **APatch**, or **Magisk**).
3. Navigate to the **Modules** tab and select **Install from storage**.
4. Select the downloaded `ZygoteX-vX.Y.Z-release.zip` file.
5. Reboot your device once installation completes.

## Usage

After rebooting, ZygoteX starts automatically during `post-fs-data` and `late_start` service stages:

- Install any standard Zygisk module through your root manager and reboot.
- To inspect active daemon status and loaded modules from a root shell:
  ```sh
  /data/adb/modules/zygotex/bin/zygisk-ptrace64 info