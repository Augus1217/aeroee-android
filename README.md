<p align="center">
  <img src="docs/assets/aeroee_icon.svg" alt="AeroEE app icon" width="160" height="160">
</p>

# AeroEE — Clean-Room Android (`arm64-v8a`) PS2 Runtime

Experimental clean-room **Android-only (`arm64-v8a`)** Emotion Engine ARM64 JIT + **Vulkan 1.3 + SDL3 + Dear ImGui** HLE runtime. AeroEE is dedicated to running the beloved **2001–2006 PS2 arcade combat-flight "Holy Trinity"** natively on Android from user-supplied USA NTSC-U disc images (ISO or CHD).

| PS2 Serial (NTSC-U) | Era | Runtime Status |
| :--- | :--- | :--- |
| **`SLUS-20851`** | 2004 | **Supported (Maintenance Mode)** — 60 FPS playable with full Android feature set (`caps = 0x7Fu`, native VU1, touch/gyro/HUD, 3-mode radar zoom); bug fixes & shared core updates only |
| **`SLUS-21346`** | 2006 | **Supported (Maintenance Mode)** — 60 FPS playable with full Android feature parity (`caps = 0x3Fu`, native VU1, sun/fixes, dynamic aspect/HUD, 360° touch/gyro/FOV, 3-mode radar zoom, direct touch menus); bug fixes & shared core updates only |
| **`SLUS-20152`** | 2001 | **Active Development (Candidate)** — primary bring-up target to complete the 2001–2006 PS2 trilogy |

> **Repositories:** GitHub [github.com/ChunMargin/aeroee-android](https://github.com/ChunMargin/aeroee-android) · Codeberg mirror [codeberg.org/ChunMargin/aeroee-android](https://codeberg.org/ChunMargin/aeroee-android). Download APKs from [GitHub Releases](https://github.com/ChunMargin/aeroee-android/releases) or [Codeberg Releases](https://codeberg.org/ChunMargin/aeroee-android/releases).

> **Status — `v0.4.2` Hotfix Release & Roadmap Shift:** **`SLUS-20851`** (`caps = 0x7Fu`, `91` hooks, `jit_version_salt = 17u`) and **`SLUS-21346`** (`caps = 0x3Fu`, `86` hooks, `jit_version_salt = 17u`) are now transitioning into **Maintenance Mode** — while neither title has been playtested start-to-finish yet, both are solid enough to stand as a strong native Android alternative alongside traditional emulators, and will continue receiving bug/regression fixes and shared core improvements rather than frequent feature waves. **Active development is now focused on bringing up the next supported title candidate: `SLUS-20152` (2001).** `v0.4.1` adds **full Android feature parity for `SLUS-21346`** (fast direct touch menus incl. Campaign menu, 360° touch look, 60 Hz gyro, custom FOV, `rn_fixes`, locked/dimmed guest `16:9` option), **mid-range Android CPU & Vulkan Waves 1–4** (`2×Big + N×LITTLE` CPU affinity, native Vulkan swapchain `preTransform` -> `DEVICE` hardware overlay, zero-duplicate `1×` Low Preset textures & `1×` bounded `ov_comp`, in-place `soft_cap` reuse — **2.59×–3.05×** replay speedup and `59.56 FPS` live on Samsung Galaxy A24 `Helio G99 / Mali-G57 MC2`), **Vulkan & GS rendering fixes** (native `PSM_Z*` depth clears fixing `SLUS-21346` 3D debriefing, `depthClamp` + linear mesh Z eliminating coplanar runway/road/deck holes, block-aligned `MTBA=1` mipmap & anisotropic promotion), **widescreen HUD/billboard fixes** (1:1 cloud/`fx1` billboards, center-anchored 4:3 cockpit reticles, wide scissors, CCIP fall-line alignment, static wingman HUD), and **touch/camera polish** (unified 3-mode `0%/50%/100%` Square radar cycle, `SLUS-20851` wingman D-Pad commands while zoomed, Mission Title tap-to-skip, and Target-Look camera return). `v0.4.2` fixes a critical `v0.4.1` texture-store thrash and `vkDeviceWaitIdle` stall regression triggered by `tex_lod > 0` native mipmap promotion (eliminating severe Mali texture popping and frame-rate collapse while keeping `depthClamp`, `MTBA=1`, and native mipmaps intact, and cutting `z_terrain_close` texture slots from `6,144` to `552` with `0` steady-state uploads). If upgrading from an older `com.ac5recomp.android` build, export your saves as `.psu` first before installing `com.aeroee.android`.

> **Android-Only Scope:** This repository is strictly focused on **Android (`arm64-v8a`)**. There is **no Desktop support** (Windows, Linux, macOS, or AppImage) and no plan to implement or maintain Desktop features.

> **Upstream Attribution:** Derived from the Apache-2.0 PS2 runtime architecture originally created by **sal063** and upstream contributors (see [NOTICE](NOTICE)). Credit for the original native renderer architecture (`runtime/src/rn/`) and HLE PS2 kernel/IOP/GS/SPU2 runtime goes to **sal063** and upstream contributors.

> **Legal Notice:** There is no copyrighted game code, disc asset, artwork, or symbol dump in this repository (`SLUS_208.51`, `SLUS_213.46`, `ac5.iso`, `ac5.chd`, `ps2_image.bin`, and `generated/` are never included or committed). You must supply your own personal USA NTSC-U (`SLUS-20851` or `SLUS-21346`) disc image (ISO or CHD), which is processed strictly locally on your Android device.

The default Android build (`-DPS2_CLEANROOM=ON`) ships a lightweight `~6 MB` APK with zero bundled game binaries or copyrighted disc assets: at first launch, users select their own USA NTSC-U (`SLUS-20851` / `SLUS-21346`) ISO or CHD files through the in-app **SAF Disc Library** (**Select Folder** / **Add Disc**) or ADB, and the Android runtime validates the executable on-device and executes it via a native **ARM64 block-chained JIT** (`ps2_arm64_jit.c`) with per-title persistent relocatable disk caching (`cache/<title_id>/arm64_cache.bin`). The runtime handles GS (Vulkan 1.3), VU vector units / native VU1 (`rn_vp`), SPU2 + NuStream audio, MPEG2 IPU video, IOP modules, shared virtual memory card (`card0.ps2mc`), and touch/gamepad controllers.

---

## Documentation Index

| Document | Purpose |
| :--- | :--- |
| [ARCHITECTURE.md](docs/ARCHITECTURE.md) | Canonical architecture reference (threading model, clean-room JIT/hook registry, native VU1 programs, Vulkan shader/GPU matrix, cache schemas, task routing, and footguns). |
| [ANDROID_PORT.md](docs/ANDROID_PORT.md) | Full Android build, ADB installation, controls, mobile Vulkan compatibility, and troubleshooting guide. |
| [ANDROID_PERF_PLAN.md](docs/ANDROID_PERF_PLAN.md) | 6-phase mid-range mobile optimization roadmap and hardware A/B benchmark log (Mali-G615 & Adreno 732). |
| [ANDROID_PORT_PROGRESS.md](docs/ANDROID_PORT_PROGRESS.md) | Engineering changelog, device verification telemetry, root-cause fixes, and checklist. |
| [ANDROID_HANGAR_ASPECT_PLAN.md](docs/ANDROID_HANGAR_ASPECT_PLAN.md) | Archived investigation and revival plan for fullscreen Hangar dynamic aspect ratio (Option 2). |

---

## Technical Highlights (`arm64-v8a`)

- **Multi-Title Clean-Room Core & ARM64 JIT (`-DPS2_CLEANROOM=ON` Default):** Default Android builds produce an `~6 MB` APK with zero bundled PS2 binaries (`ps2_image.bin` absent), isolating title-specific ELF hashes, HLE overrides, hooks, symbols, capabilities (`PS2_TITLE_CAP_*`), and native VU1 slots behind `ps2_title_profile_t` ([ps2_title_profile.h](runtime/include/ps2_title_profile.h), `runtime/src/titles/`). Currently supports **`SLUS-20851`** (`73` overrides, `91` hooks, `15/19` native VU1, `caps = 0x7Fu`, `jit_version_salt = 17u`) and **`SLUS-21346`** (`46` overrides, `86` hooks, `14/19` native VU1, `caps = 0x3Fu`, `jit_version_salt = 17u`) in Maintenance Mode, with **`SLUS-20152`** under active bring-up, running via the native **ARM64 block-chained JIT** backed by an R5900 differential oracle interpreter (`ps2_r5900_interp.c`) and per-title caches (`cache/<title_id>/arm64_cache.bin`).
- **In-App SAF Disc Library, Dynamic Per-Title Themes & Capability Gating:** Supports multi-disc onboarding via Android Storage Access Framework (**Select Folder** / **Add Disc**), procedural `PS2_UI_LIBRARY` card grid (when `>= 2` discs are registered; `0` -> setup, `1` -> auto-boot), in-game **Switch Title** relaunch, external frontend launch intents (`TITLE_ID`, `DISC_URI`, `OPEN_LIBRARY`), per-title `hud_layout.ini` isolation with a shared `card0.ps2mc` (`BASLUS-20851*` & `BASLUS-21346*`), strict `PS2_TITLE_CAP_*` UI/touch/gyro/menu/aspect gating so title-specific hooks only activate on profiles that declare them, and automatic dynamic UI/touch themes (`ui_theme.ini` v3: `green` for `SLUS-20851`, `yellow` for `SLUS-21346`, `neutral` in Library).
- **Post-Mission Replay Heading-Snap Fix (`SLUS-20851` & `SLUS-21346`, Clean-Room SLERP/`acosf`/`asinf` Clamp):** Fixes intermittent replay heading snaps via surgical clean-room entry hooks in [hooks_20851.c](runtime/src/titles/slus_20851/hooks_20851.c), [hooks_21346.c](runtime/src/titles/slus_21346/hooks_21346.c), and [ps2_cleanroom.c](runtime/src/ps2_cleanroom.c). Clamps IEEE-754 RN +1 ULP dot-product overshoots (`> 1.0f`) before `1.0f - dot*dot` (plus epsilon-domain `acosf`/`asinf` safety nets) without altering global `FPCR`/JIT rounding.
- **Native CHD Support & Mobile-First Responsive UI:** Native **CHD (`v1–v5`, `createdvd` & legacy `createcd`)** streaming via `rtissera/libchdr` (`ps2_chd.c`, 4 MB LRU hunk cache, 1 MB compressed read-ahead), landscape-only layouts (`COMPACT_LANDSCAPE` phones & `TABLET`), hardware cutout/gesture `WindowInsets` awareness, external gamepad auto-hide/resume, and an edge-anchored 12-cluster / 18-control touch engine with 4 presets and a live WYSIWYG **Configure Touch Layout** editor.
- **In-App PS2 Save Importer, Auto-Backup & `.psu` Exporter:** Pure C23 `.ps2`/`.mcd`/`.bin` (plain & ECC) and EMS `.psu` parser/exporter ([ps2_mc_import.c](runtime/src/ps2_mc_import.c)) wired to Android SAF pickers/exporters ([AeroActivity.java](android/app/src/main/java/com/aeroee/android/AeroActivity.java)) under **Settings -> Quick -> SAVES & MEMORY CARD**. Decodes Shift-JIS `icon.sys` titles for preview, auto-detects `BASLUS-20851*` saves with region mismatch and overwrite warnings, and performs mutex-guarded live Slot 1 injection with automatic timestamped backups and atomic `.ps2mc` commits.
- **Experimental Direct Touch Menus, Clean Overlay & Native 360° Touch Camera Look:** Supported on both **`SLUS-20851`** and **`SLUS-21346`**. Includes clean-room experimental direct touch selection (`ps2_menu_touch.c`, `PAD`/`TOUCH` toggle, zero-lag direct selection jumps via `ctrl+471u` / `FocusRule::setFocus`, dynamic `CSWG` hitbox sizing & Campaign menu mapping on `SLUS-21346`, transition-held menu chrome, and outside-hitbox vertical swipe with top/bottom clamp + single-tap confirm), MENU-only overlay with tap-to-skip for FMVs & Mission Title screens, configurable idle auto-hide (`0–30 s`), native 360° flight camera look hooks (`ps2_cam_touch.c`, `0x00126168` / `0x0023D1D8`, with clean Target-Look return recovery), **`Dual Control Mode [Experimental]`** for gamepad + touch look coexistence, unified 3-mode Square (`□`) map zoom cycling (`0% / 50% / 100%`), and wingman D-Pad commands while zoomed on `SLUS-20851`.
- **60 Hz Android Gyroscope Head-Tracking:** Lazy SDL3 sensor integration (`ps2_gyro.c`, `SDL_INIT_SENSOR`, zero battery usage when `Off` or backgrounded) with `0/90/180/270°` display rotation remapping, gravity-projected **World-Space Yaw**, per-view flight filtering, and automatic yielding to Target-Look and physical Right-Stick input.
- **Mobile GPU Vulkan 1.3 Compatibility & Multi-Tier Optimization (Passes 1–5E, Waves A–E.2 & Mid-Range Waves 1–4):**
  - `NO_DUAL_SRC_BLEND`, `NO_CLIP_DISTANCE`, Qualcomm Adreno LRZ guard, native Vulkan `PSM_Z*` depth clears (fixing `SLUS-21346` 3D debriefing), `depthClamp` linear mesh Z (preventing coplanar runway/road/deck holes), block-aligned `MTBA=1` mipmaps & `tex_lod > 0` anisotropic promotion, and native Android Vulkan swapchain `preTransform` (`ROTATE_90/180/270` -> SurfaceFlinger `DEVICE` hardware overlay) + `LOAD_OP_DONT_CARE` present pass.
  - Tile-local `DATE` subpass reads (`date_snaps = 0`), Mali `AF3_ROAA_1PASS` + `FBA + ROAA` (`gs_nodual_roaa_disc.frag.spv`) + FP32 specialized `GS_FAST_LINEAR` shaders (`31` SPIR-V variants, `AC5PIPE6`), `present_fast.frag`, batched texture uploads, zero-duplicate `1×` Low Preset textures & bounded `1×` `ov_comp`, in-place `soft_cap` buffer reuse, `2×Big + N×LITTLE` CPU affinity, hardware bilinear fast-path, draw de-interleaving/coalescing, ARM64 NEON VU1 SIMD, native VU1 Hangar `3A6610`, and `GS TRX` / `VIF UNPACK` bulk fast-paths.
  - Verified across **Xiaomi Pad 7 (Adreno 732)**, **Xiaomi 14T (Mali-G615 MC6)**, and **Samsung Galaxy A24 (Helio G99 / Mali-G57 MC2)** using deterministic `GSCAP2` replay benchmarks (`ps2_android_replay.c`, `-ProfilePasses`).
- **Experimental Dynamic Aspect Ratio & Safe-Area HUD Positioner:** Supported on both **`SLUS-20851`** and **`SLUS-21346`**. Keeps menus, FMV, briefings, debriefings, and Hangar in strict **`4:3`**, locks and dims the guest `16:9` option so legacy saves cannot re-enable anamorphic widescreen, preserves 1:1 cloud/`fx1` billboard proportions, keeps 4:3 cockpit reticles & CCIP fall lines aligned with full-screen wide scissors, expands active missions to full device aspect ratio with repositionable safe-area Stage HUD widgets persisted per title in `titles/<title_id>/hud_layout.ini` (`21` defaults on `SLUS-20851`, `22` defaults on `SLUS-21346`), and includes experimental custom flight FOV (`85%–135%`) & dynamic afterburner/airbrake FOV kick (`ps2_aspect.c`, gated on `PS2_TITLE_CAP_CAM_TOUCH`).
- **Native Clean-Room Sun Occlusion & Visibility Sampling:** Resolves sun bleed-through natively with subpixel-accurate GPU depth + cloud-alpha visibility sampling (`rn_vis.frag`, `rn_sun.frag`) and tight-rect `rn_vis_box_img` copies.
- **Android Launcher & CI Release Support:** Includes Android-only RecompLauncher verified save-sync ([RecompSaveDoor.java](android/app/src/main/java/com/recomplauncher/savedoor/RecompSaveDoor.java) serving `{external}/saves`), Android TV `LEANBACK_LAUNCHER` banner ([tv_banner.xml](android/app/src/main/res/drawable/tv_banner.xml)), configurable release signing/versioning in [build.gradle.kts](android/app/build.gradle.kts), and automated APK release builds via [.github/workflows/android-release.yml](.github/workflows/android-release.yml).

---

## Android Quick Start

For full step-by-step instructions, see **[ANDROID_PORT.md](docs/ANDROID_PORT.md)**.

### 1. Prerequisites
- **Android SDK** (`compileSdk 35`, `minSdk 29`), **Android NDK r27+** (`27.3.13750724`), **CMake >= 3.22.1**, **Ninja**, **JDK 17 or 21**.
- Your personal USA NTSC-U (`SLUS-20851` or `SLUS-21346`) PS2 disc image (ISO or CHD).
- **SDL3** source checkout in `third_party/SDL3` (not vendored in git):
  ```powershell
  git clone --depth 1 --branch release-3.4.x https://github.com/libsdl-org/SDL.git third_party/SDL3
  ```
- **libchdr** source checkout in `third_party/libchdr` for CHD support (optional, not vendored in git; CI pins commit `72db197125ab29f1ef3bec4066884ec0e10851c8`):
  ```powershell
  git clone --depth 1 https://github.com/rtissera/libchdr.git third_party/libchdr
  ```

### 2. Build & Install APK
Build & deploy the default `~6 MB` optimized `benchmark` APK (with `AGENT_CMD` telemetry enabled):
```powershell
.\scripts\ac5_adb.ps1 build-deploy -Release -Launch
```
*(Pass `-PureRelease` for the final `release` APK `app-release.apk` with `AGENT_ENABLED=false`, or run `.\gradlew.bat assembleRelease` inside `android/` and install `app\build\outputs\apk\release\app-release.apk` via `adb install -r`.)*

### 3. Supply Your Disc Image(s) (ISO or CHD)
Launch AeroEE and tap **Select Folder** or **Add Disc** on the Welcome Screen to register your personal USA NTSC-U (`SLUS-20851` and/or `SLUS-21346`) ISO or CHD files via Android's system file picker, **or** push a disc over ADB:
```powershell
adb push "C:\path\to\ac5.iso" /sdcard/Android/data/com.aeroee.android/files/ac5.iso
# or CHD:
adb push "C:\path\to\ac5.chd" /sdcard/Android/data/com.aeroee.android/files/ac5.chd
```
*(Both `chdman createdvd` and legacy `createcd` CHDs are detected automatically. When 2+ discs are registered, AeroEE opens the tactical Disc Library screen; launch directly into one title using `--es TITLE_ID SLUS-21346` or switch in-game via **MENU Settings -> Switch Title**.)*

---

## Repository Layout

- `.github/workflows/`: Android CI invariant checks (`android-ci.yml`) and signed release APK workflow (`android-release.yml`)
- `android/`: Android Gradle / `SDLActivity` wrapper ([AeroActivity.java](android/app/src/main/java/com/aeroee/android/AeroActivity.java)), Android-only [RecompSaveDoor.java](android/app/src/main/java/com/recomplauncher/savedoor/RecompSaveDoor.java), manifest (incl. Android TV banner), and original vector icons
- `runtime/`: Core runtime (GS/Vulkan 1.3, ARM64 JIT + R5900 oracle interpreter, on-device ISO/CHD/ELF loader, VU, IPU, SPU2/NuStream, kernel/HLE, Mobile UI, touch overlay, ADB agent bridge)
- `runtime/src/titles/`: Data-driven per-title clean-room profiles (`title_registry.c`, `slus_20851/`, `slus_21346/`)
- `runtime/src/rn/`: Native 3D/HUD/sky/sun renderer
- `runtime/shaders/`: GLSL shaders compiled into SPIR-V at Android build time
- `scripts/`: PowerShell helpers for Android builds, wireless ADB testing, and `GSCAP2` scene capture (`ac5_adb.ps1`, `capture_scene.ps1`)
- `third_party/imgui/` & `third_party/lua/`: Dear ImGui & Lua 5.4.9 (plus untracked `third_party/SDL3/` and `third_party/libchdr/` checkouts required for Android builds with CHD support)
- `tools/`: Host invariant checks run by Android CI (`check_gfxq_model.py`, `check_texture_index.py`, `check_upload_streams.py`, `check_gs_sampling.py`) and standalone runtime tests

---

## Troubleshooting

- **Android build cannot find SDL3 (or CHD disabled):** Clone SDL3 into `third_party/SDL3` (`release-3.4.x` branch) and `rtissera/libchdr` into `third_party/libchdr` for CHD support.
- **Android NDK / `glslc` errors:** Ensure Android NDK `27.3.13750724`, CMake `3.22.1`, and `compileSdk 35` are installed in `%LOCALAPPDATA%\Android\Sdk`.
- **ISO / CHD not detected at startup:** Tap **Select Folder** or **Add Disc** on the Welcome Screen to register your personal USA NTSC-U (`SLUS-20851` / `SLUS-21346`) ISO or CHD via Android's file picker, or push `ac5.iso` / `ac5.chd` to `/sdcard/Android/data/com.aeroee.android/files/` and tap **Re-scan Storage**.
- **Wireless ADB shows `offline` or `unknown host service` on Windows:** A third-party `adb.exe` may occupy port `5037`; run Android SDK `adb.exe -P 5038 nodaemon server` and pass `-ServerPort 5038` to `.\scripts\ac5_adb.ps1`.

---

## Legal & Credits

- **Author & Notice:** AeroEE Copyright (c) 2026 **Noe Marley Ginting**, licensed under the **Apache License 2.0**. Forks and redistributions must retain [LICENSE](LICENSE) and [NOTICE](NOTICE) per Apache-2.0 Section 4(c)–(d).
- **Upstream Attribution:** Original PS2 HLE runtime and native renderer architecture by **sal063** and upstream contributors (Apache License 2.0; see [NOTICE](NOTICE)).
- **Trademark Notice:** All third-party product names, console names, and trademarks belong to their respective owners. AeroEE is an independent, unofficial open-source runtime project not affiliated with or endorsed by any hardware manufacturer or game publisher. No copyrighted game files or disc assets are included.
- **Third-Party Licenses:** Repository source code is released under the **Apache License 2.0** (see [LICENSE](LICENSE) and [NOTICE](NOTICE)). Dear ImGui is MIT licensed ([third_party/imgui/LICENSE.txt](third_party/imgui/LICENSE.txt)), Lua is MIT licensed ([third_party/lua/LICENSE.html](third_party/lua/LICENSE.html)), SDL3 (fetched separately) is licensed under the zlib License, and `libchdr` (fetched separately into `third_party/libchdr`) is licensed under the BSD 3-Clause License (with bundled LZMA SDK, Zstd, and `dr_flac`).
