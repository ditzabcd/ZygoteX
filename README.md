# ZygoteX

<div align="center">

[![CI/CD Build & Release](https://github.com/ditzkrx6886/ZygoteX/actions/workflows/ci-build.yml/badge.svg)](https://github.com/ditzkrx6886/ZygoteX/actions/workflows/ci-build.yml)
[![License](https://img.shields.io/badge/license-GPLv3-blue.svg)](LICENSE)
[![Standard](https://img.shields.io/badge/standard-C11-orange.svg)]()
[![NDK](https://img.shields.io/badge/NDK-29.0.13113456-green.svg)]()

</div>

**ZygoteX** adalah implementasi *Zygisk* modern yang dibangun ulang dari nol menggunakan bahasa **C11 murni**. Dirancang dengan fokus penuh pada performa tingkat tinggi, efisiensi memori ekstrem, overhead CPU minimal, serta kompatibilitas luas dengan ekosistem modul Magisk Zygisk yang sudah ada.

---

## Keunggulan Utama

* **100% Native C11**: Tanpa Rust, tanpa C++, tanpa Cargo, dan tanpa dependensi runtime tambahan yang memberatkan sistem.
* **Extreme Lightweight**: Overhead memori dan CPU yang sangat rendah, dirancang khusus agar tidak menguras baterai atau sumber daya perangkat.
* **Kompatibilitas Zygisk API (v1 – v5)**: Dukungan penuh terhadap standar resmi Zygisk (registrasi modul, lifecycle callback, pre/post-specialize, dan companion interface).
* **Isolasi Kegagalan yang Aman**: Error pada satu modul tidak akan menyebabkan daemon utama atau proses Zygote mengalami *crash*.
* **Build Reproducible**: Sistem build menggunakan `Makefile` standar Android NDK yang bersih dan terisolasi.

---

##  Struktur Repositori

```text
ZygoteX/
├── include/       # Kontrak API publik Zygisk, core, IPC, dan platform
├── src/           # Implementasi core, module runtime, daemon, dan IPC (C11)
├── module/        # Template packaging modul Magisk/KernelSU/APatch
├── scripts/       # Skrip otomatisasi packaging dan verifikasi checksum
├── tests/         # Host-side unit test suite (API, core, compatibility)
├── Makefile       # Build system utama berbasis Android NDK
└── common.mk      # Konfigurasi toolchain dan compiler flags
