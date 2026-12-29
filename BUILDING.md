# Cara Build OBS Studio (siap pakai)

Panduan membangun aplikasi ini dari source untuk Windows, macOS, dan Linux, sampai menjadi folder
atau paket yang bisa dibawa dan dijalankan di komputer lain.

> **Tentang status panduan ini.** Setiap langkah ditandai:
>
> - ✅ **Diuji** — sudah dijalankan sampai berhasil di Windows 11 dengan Visual Studio 2026.
> - 📄 **Dari konfigurasi repo** — diambil dari `CMakePresets.json`, `cmake/`, dan skrip CI di
>   `.github/`, **belum pernah dijalankan** di mesin penulis. Kalau berbeda dengan kenyataan di
>   komputer kamu, percayai pesan error CMake, lalu perbaiki dokumen ini.

## Daftar isi

1. [Ringkasan per OS](#1-ringkasan-per-os)
2. [Persiapan umum](#2-persiapan-umum)
3. [Windows](#3-windows)
4. [macOS](#4-macos)
5. [Linux (Ubuntu dan turunannya)](#5-linux-ubuntu-dan-turunannya)
6. [Opsi build yang sering dipakai](#6-opsi-build-yang-sering-dipakai)
7. [Fitur tambahan di repo ini](#7-fitur-tambahan-di-repo-ini)
8. [Membuat paket yang siap dibawa](#8-membuat-paket-yang-siap-dibawa)
9. [Masalah yang sering muncul](#9-masalah-yang-sering-muncul)

---

## 1. Ringkasan per OS

| OS | Arsitektur | Preset CMake | Generator | Status |
|---|---|---|---|---|
| Windows 11 | x64 | `windows-x64` | Visual Studio 18 2026 | ✅ Diuji (Windows 10 belum diuji) |
| Windows 11 | ARM64 | `windows-arm64` | Visual Studio 18 2026 | 📄 |
| macOS 13+ (target jalan) | satu arsitektur per build | `macos` | Xcode | 📄 |
| Ubuntu | x86_64, aarch64 | `ubuntu` | Ninja | 📄 |
| Distro Linux lain | — | pakai `ubuntu` + paket setara | Ninja | 📄 belum ada panduan resmi di repo |

Versi toolchain minimum, sesuai pemeriksaan di `cmake/*/compilerconfig.cmake`:

| OS | Yang diwajibkan |
|---|---|
| Semua | CMake **3.28** atau lebih baru, Git |
| Windows | Windows SDK **10.0.20348** atau lebih baru. Preset menunjuk SDK `10.0.26100.0` dan toolset `v143` (14.44) |
| macOS | **Xcode 26.5** dan SDK macOS 26.5 (dicek otomatis oleh CMake). Hasil build bisa dijalankan di macOS **13.0** ke atas (`CMAKE_OSX_DEPLOYMENT_TARGET`) |
| Linux | Compiler C/C++ modern (GCC atau Clang), Ninja, Qt 6. CI memakai Ubuntu **26.04** |

CI repo ini memakai: `windows-2025-vs2026`, `macos-26`, `ubuntu-26.04`
(lihat `.github/workflows/build-project.yaml`). Versi OS yang lebih lama dari itu **tidak** dijamin.

Versi dependency (dari `CMakePresets.json`): obs-deps dan Qt6 `2026-10-23`, CEF `7871`,
Sparkle `2.9.2` (macOS). Semuanya diunduh otomatis dan diperiksa hash-nya oleh CMake, jadi
tidak perlu dipasang manual di Windows dan macOS.

## 2. Persiapan umum

Ambil source **beserta submodule** (wajib: `obs-browser`, `obs-websocket`, `libdshowcapture`):

```sh
git clone --recurse-submodules <URL-repo-ini>
cd obs-studio

# kalau sudah terlanjur clone tanpa submodule:
git submodule update --init --recursive
```

Siapkan ruang disk. Terukur di Windows: folder `.deps` (dependency terunduh) **1,9 GB**; hasil
install sekitar **586 MB** (zip sekitar **161 MB**). Folder build ditambah beberapa GB lagi.
Koneksi internet dibutuhkan saat configure pertama.

Folder `build_*` dan `.deps` sudah masuk `.gitignore`.

## 3. Windows

### 3.1 Prasyarat

- Windows 10 atau 11, 64-bit (versi minimum OS tidak ditetapkan di repo; patokannya Windows SDK
  10.0.20348 ke atas dan CI di Windows 2025).
- **Visual Studio** dengan workload **Desktop development with C++** dan **Windows SDK**.
  Visual Studio sudah membawa CMake, jadi CMake terpisah tidak wajib.
- Git.
- Untuk fitur PowerPoint (bagian 7): Microsoft PowerPoint terpasang, hanya diperlukan **saat dijalankan**,
  bukan saat build.

### 3.2 Build ✅

PowerShell, dari folder repo:

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64 --config RelWithDebInfo --parallel
```

Hasil jalan ada di `build_x64\rundir\RelWithDebInfo\bin\64bit\obs64.exe`. **Jalankan dari folder
itu**, supaya data dan plugin ditemukan.

> **Jika Visual Studio kamu 2026 (versi 18) dan preset gagal dengan pesan
> `MSB8020 ... Platform Toolset = 'v143' cannot be found`**, itu karena preset meminta toolset
> `v143` (Visual Studio 2022). Override lewat command line, **tanpa mengubah file preset**:
>
> ```powershell
> cmake --preset windows-x64 -T v145
> ```
>
> `v145` adalah toolset bawaan Visual Studio 2026. Cara ini ✅ diuji (VS 2026 Community,
> MSVC 14.50, Windows SDK 10.0.26100). Jika SDK yang terpasang bukan `10.0.26100.0`, override juga
> dengan `-A x64,version=<versi-SDK-kamu>` (bagian SDK ini belum diuji).
>
> Jika Visual Studio 2022 dengan toolset 14.44 terpasang, pakai preset apa adanya.

Jika `cmake` tidak dikenali di terminal, pakai CMake bawaan Visual Studio, misalnya:
`C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin`.

### 3.3 ARM64 📄

```powershell
cmake --preset windows-arm64
cmake --build --preset windows-arm64 --config RelWithDebInfo --parallel
```

Preset ini mematikan `ENABLE_AJA`, `ENABLE_SCRIPTING`, dan `ENABLE_VST`.

### 3.4 Menjadi folder yang bisa dibawa ✅

```powershell
cmake --install build_x64 --config RelWithDebInfo --prefix D:\OBS
```

Pilih lokasi yang pendek. Lalu, jika mau mode portable (pengaturan tersimpan di dalam folder itu,
tidak di `%APPDATA%`), buat file kosong `portable_mode.txt` di `D:\OBS`. Zip foldernya untuk dibawa:

```powershell
New-Item -ItemType File D:\OBS\portable_mode.txt
Compress-Archive -Path D:\OBS\* -DestinationPath D:\OBS.zip
```

Jalankan `D:\OBS\bin\64bit\obs64.exe`.

**Di komputer tujuan** harus terpasang **Microsoft Visual C++ Redistributable 2015–2022 (x64)**;
runtime itu tidak ikut terkemas. Tanpanya, OBS gagal start dengan pesan seperti
`VCRUNTIME140.dll not found`.

## 4. macOS 📄

Bagian ini diambil dari konfigurasi repo dan **belum pernah dijalankan**.

### 4.1 Prasyarat

- **Xcode 26.5** (atau lebih baru) dan pastikan aktif:
  ```sh
  sudo xcode-select --switch /Applications/Xcode.app/Contents/Developer
  ```
  CMake menolak build dengan pesan jelas jika Xcode atau SDK terlalu lama.
- Homebrew, lalu:
  ```sh
  brew install cmake git jq xcbeautify
  ```
  (daftar ini dari `.github/scripts/.Brewfile`)

### 4.2 Build

Generator wajib **Xcode**. Satu build menghasilkan **satu arsitektur** sesuai Mac yang dipakai
(Apple Silicon atau Intel).

```sh
cmake --preset macos
cmake --build --preset macos --config RelWithDebInfo
```

Hasil: `build_macos/`. Jika folder aplikasi di `build_macos/rundir/` ada, jalankan dari sana.

Preset `macos` memakai variabel code signing dari environment (`CODESIGN_IDENT`, `CODESIGN_TEAM`,
`PROVISIONING_PROFILE`). Untuk pemakaian pribadi, biarkan kosong. Aplikasi yang tidak
ditandatangani akan diblokir Gatekeeper di Mac lain sampai kamu mengizinkannya manual
(System Settings → Privacy & Security).

Fitur PowerPoint (bagian 7) **tidak tersedia** di macOS; source-nya tidak terdaftar.

## 5. Linux (Ubuntu dan turunannya) 📄

Bagian ini diambil dari `.github/scripts/utils.zsh/setup_ubuntu` dan `CMakePresets.json`, dan
**belum pernah dijalankan**.

### 5.1 Paket yang dibutuhkan

Daftar di bawah mengikuti `setup_ubuntu`. Baris pertama (`cmake`, `ninja-build`, `git`, `curl`,
`jq`, `pkg-config`) saya tambahkan sendiri karena dibutuhkan untuk build di luar CI.

```sh
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  build-essential cmake ninja-build git curl jq pkg-config \
  libglib2.0-dev extra-cmake-modules lsb-release dh-cmake \
  libcurl4-openssl-dev \
  libavcodec-dev libavdevice-dev libavfilter-dev libavformat-dev libavutil-dev \
  libswresample-dev libswscale-dev \
  libjansson-dev libx11-xcb-dev libgles2-mesa-dev libwayland-dev \
  libpipewire-0.3-dev libpulse-dev libx264-dev libmbedtls-dev libgl1-mesa-dev \
  uthash-dev libsimde-dev libluajit-5.1-dev python3-dev \
  libx11-dev libxcb-randr0-dev libxcb-shm0-dev libxcb-xinerama0-dev \
  libxcb-composite0-dev libxinerama-dev libxcb1-dev libxcb-xfixes0-dev \
  swig libcmocka-dev libxss-dev libglvnd-dev \
  libxkbcommon-dev libatk1.0-dev libatk-bridge2.0-dev libxcomposite-dev libxdamage-dev \
  libasound2-dev libfdk-aac-dev libfontconfig-dev libfreetype6-dev libjack-jackd2-dev \
  libsndio-dev libspeexdsp-dev libudev-dev libv4l-dev libva-dev libvlc-dev \
  libpci-dev libdrm-dev \
  nlohmann-json3-dev libwebsocketpp-dev libasio-dev libqrcodegencpp-dev \
  libffmpeg-nvenc-dev librist-dev libsrt-openssl-dev \
  qt6-base-dev libqt6svg6-dev qt6-base-private-dev \
  libvpl-dev libvpl2
```

Tambahan yang dikelola skrip CI, bukan apt:

- **CEF** (untuk Browser Source): diunduh dari `cdn-fastly.obsproject.com`, versi `7871`, ke `.deps/`.
  Hash-nya ada di `CMakePresets.json`. Bisa dilewati dengan `-DENABLE_BROWSER=OFF`.
- **Steinberg VST3 SDK**: di-clone ke `.deps/vst3sdk` pada commit
  `9fad9770f2ae8542ab1a548a68c1ad1ac690abe0`. Bisa dilewati dengan `-DENABLE_VST=OFF`.

Skrip `.github/scripts/build-ubuntu` melakukan semua ini otomatis, tetapi **menolak berjalan tanpa
variabel `CI`**. Menjalankannya di mesin sendiri berarti menyetel `CI=1` terlebih dahulu; itu belum
dicoba.

### 5.2 Build

```sh
cmake --preset ubuntu -DENABLE_BROWSER=OFF
cmake --build build_ubuntu --parallel
```

Preset `ubuntu` memakai konfigurasi **Debug**; tambahkan `-DCMAKE_BUILD_TYPE=RelWithDebInfo`
(atau `Release`) untuk hasil yang lebih cepat dan ringan.

### 5.3 Pasang

```sh
cmake --install build_ubuntu --prefix "$HOME/obs-install"
```

### 5.4 Distro lain

Repo tidak memberi daftar paket untuk Fedora, Arch, dan lainnya. Pendekatan umumnya: pasang paket
yang setara dengan daftar apt di atas, lalu pakai preset `ubuntu`. Nama paket berbeda per distro,
jadi baca pesan error CMake untuk melihat apa yang masih kurang.

### 5.5 Flatpak

Manifest resmi ada di `build-aux/com.obsproject.Studio.json`. Cara ini membungkus dependency
sendiri sehingga hasilnya relatif seragam di berbagai distro. Belum dicoba di sini.

## 6. Opsi build yang sering dipakai

Tambahkan ke perintah `cmake --preset ...` dengan `-DNAMA=NILAI`.

| Opsi | Efek | Catatan |
|---|---|---|
| `ENABLE_BROWSER=OFF` | Tanpa Browser Source dan dock browser | Menghindari unduhan CEF. Preset Windows dan macOS secara bawaan `ON`. ✅ Windows dengan `OFF` diuji |
| `ENABLE_SCRIPTING=OFF` | Tanpa skrip Lua/Python | Default `ON`; mati di preset Windows ARM64 |
| `ENABLE_VST=OFF` | Tanpa plugin VST | Mati di preset Windows ARM64 |
| `ENABLE_AJA=OFF` | Tanpa dukungan AJA | Mati di preset Ubuntu dan Windows ARM64 |
| `ENABLE_WEBRTC` | WebRTC | Mati di preset Ubuntu |
| `CMAKE_BUILD_TYPE` | `Debug` / `RelWithDebInfo` / `Release` | Hanya untuk generator satu-konfigurasi (Ninja). Di Windows/macOS pilih lewat `--config` |

Daftar lengkap ada di `CMakeLists.txt` dan `cmake/`. Setelah configure, `cmake -L build_x64`
menampilkan semua variabel.

## 7. Fitur tambahan di repo ini

Selain OBS asli, repo ini memuat:

| Fitur | Di mana | OS |
|---|---|---|
| **Transisi baru**: Glitch, Blur, Wipe, Zoom, Spin, Pixelate, Ripple, Page Curl, Dissolve | `plugins/obs-transitions/` | Semua OS (shader) |
| **Layout Templates** (menu Edit dan klik kanan di panel Sources/preview) | `frontend/dialogs/OBSLayoutTemplates.*` | Semua OS |
| **Label "mandara-ja.com"** di status bar kiri bawah | `frontend/widgets/OBSBasicStatusBar.cpp` | Semua OS |
| **Source PowerPoint** dan jendela **Presenter** | `frontend/utility/PowerPoint*`, `frontend/dialogs/OBSPowerPointPresenter.*` | **Hanya Windows**, dan butuh Microsoft PowerPoint terpasang saat dijalankan |
| `goto_slide` pada source slideshow | `plugins/image-source/obs-slideshow.c` | Semua OS |

Status uji: transisi, Layout Templates, dan source PowerPoint **berhasil di-build** di Windows,
dan urutan panggilan COM ke PowerPoint sudah diuji lewat PowerShell. Tampilan dan perilakunya di
dalam aplikasi belum diverifikasi, dan versi macOS/Linux belum pernah di-build.

Source PowerPoint mengekspor tiap slide sebagai gambar diam, jadi animasi dan video di dalam slide
tidak diputar.

## 8. Membuat paket yang siap dibawa

| OS | Cara | Status |
|---|---|---|
| Windows | `cmake --install` lalu zip, bagian 3.4 | ✅ |
| Windows (resmi) | `.github/scripts/Package-Windows.ps1` | 📄 butuh variabel `CI`, ditujukan untuk CI |
| macOS | `.github/scripts/package-macos` menghasilkan `.dmg`, opsional codesign dan notarize | 📄 butuh `CI`, dan sertifikat Apple untuk distribusi publik |
| Ubuntu | `.github/scripts/package-ubuntu` | 📄 butuh `CI`; format keluarannya belum saya baca, lihat skripnya |
| Linux umum | `cmake --install ... --prefix` lalu arsip `tar.gz` | 📄 |

Distribusi ke banyak orang di macOS (tanpa peringatan Gatekeeper) dan Windows (tanpa peringatan
SmartScreen) membutuhkan **penandatanganan kode** dengan sertifikat yang tidak disediakan repo
ini. Untuk pemakaian pribadi atau internal, hasil tanpa tanda tangan sudah cukup.

## 9. Masalah yang sering muncul

| Gejala | Penyebab dan solusi |
|---|---|
| `MSB8020 ... 'v143' cannot be found` | Visual Studio 2026 tanpa toolset 2022. Pakai `-T v145`, bagian 3.2 ✅ |
| `Error copying file ... w32-pthreads.dll` atau DLL lain saat build | `obs64.exe` masih berjalan dan mengunci DLL. Tutup OBS lalu build ulang ✅ |
| Build di **Git Bash** gagal dengan `Switch: M:/` | Git Bash mengubah argumen `/m` milik MSBuild menjadi path. Jangan teruskan `/m` lewat `--`; pakai `--parallel`, atau jalankan dari PowerShell ✅ |
| Build gagal sesaat dengan `file ... is being used by another process` pada `build_x86` | Tabrakan proses build paralel pada modul virtual camera 32-bit. Jalankan perintah build sekali lagi ✅ |
| Submodule kosong, error file tidak ditemukan di `plugins/obs-browser` atau `obs-websocket` | Lupa `git submodule update --init --recursive` |
| `moc` gagal dengan `Missing access specifier for slots` | Ada variabel atau parameter bernama `slots` di header yang diproses Qt (kata kunci Qt). Ganti namanya ✅ |
| Tidak bisa menjalankan hasil build di komputer lain: `VCRUNTIME140.dll not found` | Pasang Microsoft Visual C++ Redistributable 2015–2022 (x64) |
| macOS: `Your Xcode version ... is too low` | Pasang Xcode 26.5 atau lebih baru dan `xcode-select --switch` ke sana 📄 |
| `Build-Windows.ps1` / `build-ubuntu` / `build-macos`: `requires CI environment` | Skrip itu hanya untuk CI. Pakai perintah `cmake` langsung seperti di panduan ini |

---

Jika kamu menemukan langkah di sini yang tidak cocok dengan hasil di komputermu, koreksi
langsung dokumen ini, terutama bagian yang bertanda 📄.
