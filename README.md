# ZygoteX

[![CI/CD Build & Release](https://github.com/ditzabcd/ZygoteX/actions/workflows/ci-build.yml/badge.svg)](https://github.com/ditzabcd/ZygoteX/actions/workflows/ci-build.yml)
![Standard](https://img.shields.io/badge/C-C11-blue)
![Android API](https://img.shields.io/badge/Android-8.0%2B%20(API%2026)-green)
![ABI](https://img.shields.io/badge/ABI-arm64--v8a%20%7C%20armeabi--v7a%20%7C%20x86%20%7C%20x86__64-lightgrey)

ZygoteX adalah implementasi Zygisk yang ditulis ulang dari awal menggunakan C11 murni tanpa C++, Rust, maupun Gradle. Proyek ini dibangun langsung di atas Bionic libc dan syscall Linux agar ukuran binary kecil, alokasi memori minimal saat Zygote fork, dan tetap kompatibel penuh dengan modul Zygisk yang sudah beredar.

---

## Kenapa ZygoteX?

Sebagian besar implementasi Zygisk modern membawa beban runtime besar—mulai dari standard library C++ (`libc++_shared`), compiler Rust, hingga sistem build Gradle yang berat. ZygoteX membuang seluruh lapisan tersebut dan fokus pada hal-hal teknis berikut:

1. **100% C11 Murni & Zero External Runtime**
   Seluruh kode dikompilasi dengan standar `-std=c11` dan hanya menautkan `libc`, `libdl`, serta `liblog` bawaan Android. Tidak ada alokasi tersembunyi dari exception unwinding (`-fno-unwind-tables`, `-fno-asynchronous-unwind-tables`) maupun RTTI.
2. **Ukuran Binary Sangat Ringkas**
   Kompilasi release menggunakan `-Os`, Link-Time Optimization (`-flto`), `--gc-sections`, `--icf=safe`, dan simbol internal disembunyikan (`-fvisibility=hidden`). Hasil binary setelah di-strip hanya puluhan kilobyte per arsitektur.
3. **Kompatibilitas Penuh Zygisk API v1 sampai v5**
   Mendukung modul lama maupun baru tanpa perlu kompilasi ulang. Layer kompatibilitas (`compat_layer.c` dan `api_bridge.c`) menegosiasikan versi ABI modul secara otomatis, memetakan struct argumen `AppSpecialize` dan `ServerSpecialize` lintas versi, serta meneruskan seluruh callback lifecycle dengan urutan yang presisi.
4. **Pemuatan Modul via Sealed `memfd`**
   Library modul dimuat melalui anonymous memory file descriptor (`memfd_create`) yang disegel (`F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE`). Cara ini mencegah modifikasi file `.so` di memori saat runtime dan mengurangi jejak file terbuka di `/proc/[pid]/maps`.
5. **IPC & Penerusan File Descriptor (`SCM_RIGHTS`)**
   Komunikasi antara proses aplikasi/Zygote dengan daemon latar belakang (`zygotexd`) memakai UNIX domain socket lokal yang mendukung pengiriman file descriptor langsung antar proses melalui `SCM_RIGHTS`.
6. **Isolasi Kegagalan Modul**
   Jika sebuah modul memiliki simbol yang rusak, mengembalikan versi API tidak valid, atau gagal diinisialisasi, registry akan menonaktifkan modul tersebut secara terisolasi tanpa menjatuhkan proses Zygote maupun modul lain yang aktif.
7. **Deteksi Root Backend Otomatis**
   Daemon dan supervisor mendeteksi lingkungan root secara otomatis—baik **Magisk**, **KernelSU**, maupun **APatch**—dan menyesuaikan direktori kerja serta jalur modul tanpa konfigurasi manual.
8. **PLT Hooking & ELF Parser Mandiri**
   Parsing header ELF, resolusi simbol dinamis, pembacaan `/proc/self/maps`, dan patching GOT/PLT dikerjakan langsung oleh parser internal (`elf_parser.c` dan `plt_hook.c`) tanpa bergantung pada library hooking pihak ketiga.
9. **Verifikasi Integritas Paket Otomatis**
   Setiap kali paket `.zip` dibuat, skrip packaging menghitung hash `SHA-256` untuk setiap binary dan skrip di dalam modul. Saat dipasang lewat recovery atau aplikasi root manager, `customize.sh` memvalidasi seluruh checksum sebelum instalasi selesai.
10. **Host-Side Unit Test Suite**
    Logika ABI struct layout, negosiasi API v1–v5, IPC socket roundtrip, ELF parser, hingga pemuatan dinamis `.so` modul tiruan dapat diuji langsung di mesin Linux host lewat `make test` tanpa harus selalu menyalakan emulator Android.

---

## Arsitektur Komponen

ZygoteX memecah tanggung jawab ke dalam tiga komponen binary terpisah untuk menjaga hak akses tetap minimal:

| Binary | Lokasi di Modul | Peran Utama |
| :--- | :--- | :--- |
| `libzygotex.so` | `zygisk/<abi>.so` | Shared library yang disuntikkan ke proses Zygote. Menangani PLT hook spesialisasi proses (`forkAndSpecialize` / `specializeAppProcess`), memuat modul Zygisk dari `memfd`, dan menjalankan callback `pre/postAppSpecialize` serta `pre/postServerSpecialize`. |
| `zygotexd` | `bin/<abi>/zygotexd` | Daemon latar belakang yang berjalan dengan hak akses root. Mengelola event loop IPC, menyimpan cache daftar modul aktif, dan menjalankan entry point `zygisk_companion_entry` milik modul secara terpisah. |
| `zygotex-ctl` | `bin/<abi>/zygotex-ctl` | Utilitas supervisor dan injeksi berbasis `ptrace` untuk memantau status proses Zygote, menyuntikkan loader saat startup, serta mengirim perintah kontrol ke `zygotexd`. |

---

## Struktur Direktori

```text
ZygoteX/
├── include/
│   ├── core/            # Tipe dasar, logging, konfigurasi, ELF parser, PLT hook
│   ├── internal/        # Struktur internal registry dan state modul
│   ├── ipc/             # Definisi protokol IPC, opcode, dan socket helper
│   ├── platform/        # Abstraksi Android, deteksi root backend, ptrace
│   └── zygisk/          # Definisi ABI publik Zygisk API v1–v5 & layer kompatibilitas
├── src/
│   ├── compatibility/   # Validasi versi API dan adaptasi struct lintas versi
│   ├── core/            # Entry point loader, logger, parser ELF, PLT hooker
│   ├── daemon/          # Main daemon, event loop epoll/poll, companion spawner
│   ├── ipc/             # Implementasi stream socket & SCM_RIGHTS fd passing
│   ├── module/          # Discovery modul, sealed memfd, registry, API bridge
│   └── platform/        # Inspeksi /proc, deteksi Magisk/KSU/APatch, ptrace inject
├── module/
│   ├── META-INF/        # Updater binary & script standar Android
│   ├── customize.sh     # Installer Magisk / KernelSU / APatch
│   ├── sepolicy.rule    # Aturan SELinux untuk domain zygote & system_server
│   ├── post-fs-data.sh  # Inisialisasi direktori kerja sebelum Zygote mulai
│   ├── service.sh       # Menjalankan zygotexd saat late_start service
│   └── verify.sh        # Verifikasi integritas SHA-256 saat instalasi
├── scripts/
│   ├── package.sh       # Penyusunan struktur modul, generate SHA-256, dan arsip ZIP
│   └── verify.sh        # Verifikasi checksum paket di lingkungan build
├── tests/               # Unit test C11 (foundation, core, daemon, mock module .so)
├── common.mk            # Konfigurasi NDK toolchain, target triple, dan flag compiler
└── Makefile             # Target build utama (test, release, debug, package, verify)
