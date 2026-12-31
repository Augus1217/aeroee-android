# AeroEE Android Runtime — Architecture Reference

Canonical orientation document for contributors working on **`ChunMargin/aeroee-android`**. Read this before grepping across `runtime/` to locate owning modules, thread boundaries, hook registries, shader variants, cache schemas, and known footguns.

For build/ADB commands, see [ANDROID_PORT.md](ANDROID_PORT.md). For GPU/CPU benchmark history, see [ANDROID_PERF_PLAN.md](ANDROID_PERF_PLAN.md) and [ANDROID_PORT_PROGRESS.md](ANDROID_PORT_PROGRESS.md).

---

## 1. Scope & Core Architectural Invariants

- **Target:** Exclusively **Android (`arm64-v8a`)**, `compileSdk 35`, `minSdk 29` (Android 10+), **Vulkan 1.3 + SDL3 + Dear ImGui + Touch Overlay**. There is no Desktop (`ac5` / `gsreplay`) target or parity roadmap in this repository.
- **Default Execution Mode (`-DPS2_CLEANROOM=ON`):** Zero bundled game binaries or `generated/` guest C sources. Detects and SHA-256-verifies supported NTSC-U titles (`SLUS-20851` and `SLUS-21346`) from the user's ISO/CHD on-device via data-driven `ps2_title_profile_t` descriptors ([ps2_title_profile.h](../runtime/include/ps2_title_profile.h), `runtime/src/titles/`), executes via the native **ARM64 block-chained JIT** (`ps2_arm64_jit.c`) backed by the R5900 differential oracle (`ps2_r5900_interp.c`), and compiles with **`PS2_NO_MODS=1`** (Lua/mod loaders stripped). Optional static AOT builds use `-Pps2Cleanroom=OFF`.
- **Language & Compiler Rules (`CMakeLists.txt`):**
  - C sources compile as **C23**; C++ sources compile as **C++17** with `-fno-exceptions -fno-rtti`, `-fno-strict-aliasing`, `-fwrapv`, `-Wall -Wextra`.
  - Never use C++ exceptions, `dynamic_cast`, or `typeid`.
  - Headers included by C files (`ps2_android.h`, `ps2_ui.h`, `ps2_touch.h`, `ps2_cam_touch.h`, `ps2_gyro.h`, `ps2_menu_touch.h`, `ps2_mc_import.h`, `ps2_android_agent.h`) must remain valid C23 inside `#ifdef __cplusplus extern "C" { #endif`.
- **Build Guardrails:** Never clean the build (`--clean-first`, `--target clean`, deleting `android/app/.cxx/`). Never modify `third_party/` or `generated/`.

---

## 2. Build Matrix, Gradle Variants & Compilation Hotspots

Configured in [android/app/build.gradle.kts](../android/app/build.gradle.kts) and [CMakeLists.txt](../CMakeLists.txt).

### Gradle `buildTypes`

| Variant | `isDebuggable` | `AGENT_ENABLED` | Output APK | `ac5_adb.ps1` Flag | Use Case |
| :--- | :---: | :---: | :--- | :--- | :--- |
| `debug` | `true` | `true` | `app-debug.apk` | *(default)* | Debug symbols, JDWP, `AGENT_CMD` |
| `benchmark` | `false` | `true` | `app-benchmark.apk` | `-Release` | Optimized `-O2/-O3/-O1` with live `AGENT_CMD` & `PS2_REPLAY_*` telemetry |
| `release` | `false` | `false` | `app-release.apk` | `-PureRelease` / CI | Production signed APK (`AGENT_CMD` and replay extras disabled) |

> **Version & Signing Overrides:** `-Pps2VersionCode=<int>` / `AC5_VERSION_CODE`, `-Pps2VersionName=<str>` / `AC5_VERSION_NAME`, and `ANDROID_KEYSTORE_{PATH,PASSWORD}` / `ANDROID_KEY_{ALIAS,PASSWORD}`. Automated builds run via [.github/workflows/android-release.yml](../.github/workflows/android-release.yml) with pinned `SDL3` (`7de38f2d`) and `libchdr` (`72db1971`).

### CMake Options

- `PS2_CLEANROOM` (Gradle default `ON` unless `ps2AndroidStub=ON`): builds `ps2_cleanroom.c`, `ps2_r5900_interp.c`, `ps2_arm64_jit.c`, `runtime/src/titles/title_registry.c`, `slus_20851/*`, `slus_21346/*`, defines `PS2_CLEANROOM=1 PS2_NO_MODS=1`, removes `ps2_lua.c`, `ps2_mod.c`, `ps2_modapi.c`, `ps2_patch.c`, `ps2_params.c`, and omits `lua54`. Removes any stale `ps2_image.bin` from APK assets.
- `PS2_ANDROID_STUB` (`-Pps2AndroidStub=ON`): smoke-test stub (`ps2_stub_gen.c`) when `generated/` is absent.
- `PS2_ENABLE_CHD=1`: auto-enabled when `third_party/libchdr/CMakeLists.txt` exists; compiles `chdr-static` (`-O3 -w`, `WITH_SYSTEM_ZLIB=ON`, bundled `chdr-lzma` & `zstd`) and `runtime/src/ps2_chd.c` (`-O3`).
- `PS2_DIAG` (default `OFF`): compiles guest-store watch and entry histogram checks (do not enable for perf runs).

### Compilation Cost & Hotspots

- **`-O3` Sources (`HOT_SOURCES` + clean-room/CHD):** `ps2_vu.c`, `ps2_gs.c`, `ps2_hw.c`, `ps2_ipu.c`, `ps2_video.c`, `ps2_gfxq.c`, `ps2_spu2.c`, `ps2_nustream.c`, `ps2_r5900_interp.c`, `ps2_arm64_jit.c`, `ps2_chd.c`.
- **Rebuild Cost Warning:** Editing `runtime/include/ps2_runtime.h`, `ps2_mmi.h`, or `ps2_vu0.h` triggers a full rebuild of the runtime (and all 43 `generated/ps2_code_*.c` files under `-Pps2Cleanroom=OFF`). Prefer narrow headers such as `ps2_perf.h`, `ps2_aspect.h`, or `ps2_android.h`.

---

## 3. System Topology, Boot Lifecycle & Threading Model

```mermaid
flowchart TD
    UI["1. Android UI / Main Thread\nAeroActivity.java, UpdateChecker (daemon),\nRecompSaveDoor, WindowInsets, DisplayListener,\nSAF Folder/ISO/Save Pickers, AGENT_CMD Receiver"]
    RENDER["2. SDL / Vulkan Render Thread\nmain() -> ps2_video_run_inline()\npump_events -> ps2_agent_tick -> UI/Library/Touch/Gyro\npoll_pad -> render_list -> present_frame + ImGui"]
    BOOT["3. Clean-Room Boot Thread (transient, 8 MB stack)\nandroid_cleanroom_boot_main()\nIntent/Library/SAF FD -> ps2_vfs_open -> ps2_title_detect_from_vfs\n-> ps2_cleanroom_process_disc -> rn_vp_bind -> spawns ee_th"]
    EE["4. EE Guest Thread(s) & 59.94 Hz vblank_th\nandroid_guest_main() -> capability-gated rn_*_init()\n-> ps2_dispatch(&ps2_cpu, entry)\nps2_kernel.c (threads[256], semas[256])"]
    GFXQ["5. gfxq Worker Thread (16 MB ring)\nDMA/VIF/GIF/GS -> ps2_vu.c / rn_vp\n-> ps2_gs.c / rn_2d + rn_hud_layout + rn_sun\n-> LIST_SLOTS = 3 display lists"]
    AUDIO["6. SDL Audio Callback Thread (48 kHz s16)\naudio_cb() -> ps2_spu2_mix() + ps2_nustream.c\n(512 KB x 2 double-buffered prefetch, lock-free status)"]

    UI -- "JNI atomics + SAF FDs" --> RENDER
    UI -- "AGENT_CMD mailbox (<= 800 ms)" --> RENDER
    RENDER -- "spawns" --> BOOT
    BOOT -- "loads ps2_ram & spawns" --> EE
    EE -- "DMA / VIF / GIF records (q_lock)" --> GFXQ
    GFXQ -- "pub_slot / list_lock" --> RENDER
    EE -- "SIF RPC (g_mc_lock)" --> UI
    AUDIO -- "VFS/CHD reads (vfs_lock)" --> BOOT
```

### Critical Clean-Room Boot Ordering (`runtime/src/ps2_main.c`)

1. `main()` runs `ps2_android_init_paths()`, `ps2_touch_init()`, `ps2_mem_init()`, `ps2_gs_init()`, `ps2_vu1_init()`. If `PS2_REPLAY_BENCH` is configured (`benchmark`/`debug` build), `main()` enters `ps2_android_replay_bench_run()` and exits without booting the guest.
2. Initializes IPU, SIF, CDVD, IOP services, pad, kernel, `ps2_gfxq_init()`, `ps2_settings_load()`, `ps2_video_init_inline()`, and `ps2_audio_start()`.
3. Spawns `android_cleanroom_boot_main()` on an **8 MB stack** (`ps2_android_pthread_create()`). If `>= 2` discs are registered and no `TITLE_ID`/`DISC_URI` intent is pending, the UI opens `PS2_UI_LIBRARY`; `0` discs opens `PS2_UI_SETUP`; `1` disc auto-boots.
4. Once `ps2_title_detect_from_vfs()` identifies the title and `ps2_cleanroom_process_disc()` populates `ps2_ram` (loading per-title `cache/<title_id>/ps2_image.{bin,meta}` and `arm64_cache.bin`), `cleanroom_try_boot()` binds the title's `rn_vp` programs, calls `rn_vp_preparse()`, clears the setup overlay, and spawns `android_guest_main()`.
5. **Capability-Gated Deferred Native Renderer Init:** `rn_init()`, `rn_dump_init()`, `rn_vp_init()`, and (when permitted by `profile->caps & PS2_TITLE_CAP_*`) `rn_intent_init()`, `rn_fixes_init()`, `rn_hud_layout_init()`, and `ps2_aspect_install_hooks()` run **inside `android_guest_main()`** after `ps2_kernel_attach_main_thread()` and after `ps2_ram` is populated. Moving them back into `main()` breaks native VU1/aspect/sun initialization in clean-room builds.

### Locks & Thread-Ownership Boundaries

| Primitive | File | Protects / Rule |
| :--- | :--- | :--- |
| `ee_lock` | `ps2_kernel.c` | Guest cooperative thread scheduler (`threads[256]`, `semas[256]`, `vblank_pending`). |
| `q_lock` | `ps2_gfxq.c` | 16 MB DMA ring buffer (`q_head`/`q_tail`), `q_field_depth = 2`, perf counters. |
| `list_lock` | `ps2_video.c` | Display-list slot handoff (`LIST_SLOTS = 3`: `pub_slot` / `rep_*`). |
| `gpu_lock` | `ps2_video.c` | Vulkan device, swapchain teardown/recreation, and background trimming. |
| `g_present_rect_lock` | `ps2_video.c` | Last presented screen rect shared with touch/menu coordinate projection. |
| `g_jit_lock` | `ps2_arm64_jit.c` | JIT block compilation, arena allocation, and `ac5_arm64_cache.bin` writes. |
| `g_mc_lock` | `ps2_memcard.c` | Serializes guest `ps2_memcard_rpc()` with host import/export/backup APIs. |
| `g_setup_lock` | `ps2_android.c` | Welcome/setup overlay phase, progress, and picked SAF ISO FD. |
| `vfs_lock` / `bounce_lock` | `ps2_vfs.c` | 2 MB `pread` sector cache (`32 × 64 KB`) and CHD/ISO reads. |
| `stream_lock` / `aud_pf_lock` | `ps2_nustream.c` | Audio streaming double-buffer swap (`512 KB × 2`) and `ac5_aud_prefetch` worker (`stream_lock -> aud_pf_lock`; `ps2_nustream_status()` is lock-free atomic). |
| `pf_lock` | `ps2_hle_iop.c` | `2 MB` sequential `nufile` `ac5_io_prefetch` worker (`128 KB` chunks); invalidated alongside `ps2_nustream_prefetch_invalidate()` at the top of `ps2_vfs_close()` before `vfs_lock`. |
| `ps2_kernel_io_begin/end` | `ps2_kernel.c` / `ps2_hle_iop.c` | Releases the cooperative EE token around large `nufile` reads (`> 4 KB`) so EE threads continue while disc I/O runs. |
| Atomic state | `ps2_android.c` | `g_safe_insets[4]`, `g_display_rotation` (`0..3`), `g_rescan_req`. |
| `AGENT_CMD` mailbox | `ps2_android_agent.cpp` | `AeroActivity` waits `<= 800 ms`; executed exclusively by `ps2_agent_tick()` inside `pump_events()`. **Never poll or dispatch inside `ps2_ui_draw()`.** |

> **Android ADPF Hint Session & Dynamic CPU Topology Affinity (`ps2_android.c`, `ps2_kernel.c`):** On Qualcomm/non-MediaTek SoCs (API 33+ via `dlsym`), `APerformanceHintManager` binds `RENDER`, `GFXQ`, and `EE` threads against a `13.33 ms` headroom target, reporting `max(frame_ns, gfxq_ns, ee_ns)` with a `>= 20 ms` backlog overload signal (and direct fallback when render stalls `>= 18 ms`); controllable via `AGENT_CMD adpf on|off|status` and automatically disabled during uncapped `replay-bench`. On **MediaTek PowerHAL** (`ro.soc.manufacturer=Mediatek` / `ro.hardware=mt*`), ADPF is automatically bypassed to prevent sticky `uclamp.max` throttling (`147–196/1024`). `android_pin_perf_thread_locked()` inspects `sched_getaffinity()` cpusets and `cpuinfo_max_freq` to support 3-tier `big.LITTLE+Prime` layouts, filtered 2-tier cpusets where LITTLE cores are already excluded, and **`2×Big + N×LITTLE` SoCs** (such as Helio G99: `EE -> cpu7 (0x80)`, `GFXQ/ac5_replay -> cpu6 (0x40)`, dedicated `PS2_ADPF_THREAD_RENDER` / `g_render_mask -> cpu6..7 (0xC0)`, `BG_IO -> cpu0..5 (0x3f)` — preventing `gfxq` and `render` from being trapped on in-order LITTLE cores). It also raises `EE`, `GFXQ`, and `RENDER` threads to `nice -4` via `setpriority(PRIO_PROCESS, 0, -4)`. `replay_worker_main()` in `ps2_android_replay.c` pins/names `ac5_replay` as `PS2_ADPF_THREAD_GFXQ`, and `ps2_kernel.c` raises `ac5_vblank` to `nice -8` (`prio 112`).

---

## 4. Clean-Room Execution Engine, Memory Map & Hook Registry

### Guest Memory Map (`ps2_runtime.h`, `ps2_core.c`, `ps2_gs.c`)

- **EE RDRAM (`ps2_ram`):** `32 MB` (`PS2_RAM_SIZE = 0x02000000u`), mapped via `ps2_pt` page table (`0x00000000`, `0x20000000`, `0x30000000` mirrors).
- **Scratchpad (`ps2_spr`):** `16 KB` (`PS2_SPR_SIZE = 0x00004000u`).
- **IOP RAM (`ps2_iop_ram`):** `2 MB` (`PS2_IOP_RAM_SIZE = 0x00200000u`).
- **Vector Units:** `VU0` `4 KB` data + `4 KB` micro; `VU1` `16 KB` data + `16 KB` micro.
- **GS VRAM (`gs_vram`):** `4 MB` (`GS_VRAM_SIZE = 4 * 1024 * 1024`).

### On-Device Multi-Title ELF Loader (`runtime/src/ps2_cleanroom.c`, `runtime/src/titles/`)

Title-specific ELF identities, HLE tables, symbols, capabilities (`PS2_TITLE_CAP_*`), and native VU1 slots live in data-driven `ps2_title_profile_t` descriptors ([ps2_title_profile.h](../runtime/include/ps2_title_profile.h)):

| Title Serial | ELF Name | Exact Size (B) | Overrides | Hooks | Native VU1 (`rn_vp`) | `jit_version_salt` | `caps` |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **`SLUS-20851`** | `SLUS_208.51` | `3,634,092` | `73` | `91` | `15 / 19` | `17u` | `0x7Fu` (`ALL`) |
| **`SLUS-21346`** | `SLUS_213.46` | `3,293,064` | `46` | `86` | `14 / 19` (`18` ranges mapped; slot 3 skinned on NEON fallback) | `17u` | `0x3Fu` (`PS2_TITLE_CAP_RN_SUN \| PS2_TITLE_CAP_RN_FIXES \| PS2_TITLE_CAP_RN_HUD_LAYOUT \| PS2_TITLE_CAP_ASPECT_HOOKS \| PS2_TITLE_CAP_CAM_TOUCH \| PS2_TITLE_CAP_MENU_TOUCH`) |

- SHA-256 verification pins `SLUS_208.51` to `C3594227...26667385` and `SLUS_213.46` to `34EE58CA...0EA243C1`.
- Parses `PT_LOAD` segments directly into `ps2_ram`, computes `.text` bounds excluding `.vutext`, and caches **`ps2_image.bin`** + **`ps2_image.meta`** (`AC5_META_MAGIC = "AC5M"`, v1) inside `/data/data/com.aeroee.android/cache/<title_id>/`.

### Native ARM64 Block-Chained JIT (`runtime/src/ps2_arm64_jit.c`, `ps2_arm64_emit.h`)

- **Arena:** `48 MiB` (`JIT_ARENA_SIZE`) dual-mapped W^X (`memfd_create` giving `g_arena` RX + `g_arena_rw` RW, falling back to `mprotect`), max `96` guest insns/block, `JIT_PREEMPT_BUDGET = 2048`.
- **Optimizations (`12u -> 15u`):** Page-0 shared stubs, hot/cold block split, NEON COP2/MMI lowering, bidirectional direct block linking with pending-link backpatching, inline `FDIV`/`FSQRT`/`VDIV`/`VSQRT`/`VRSQRT` page-0 leaf stubs, inline SPR/mirrors/unaligned loads-stores, `STUB_QFSRV` leaf stub (`15u`, Test 12 selftest), direct `0x10002000..0x1000203F` IPU MMIO fast-path in `h_r32`/`h_r64`/`h_w32`/`h_w64`, and toggleable 7-region `slow_mem_regions` profiler (`kseg`, `gs_csr`, `intc`, `ipu`, `dmac`, `timer`, `other`).
- **Pinned ARM64 Register Contract:**
  - `x19 = ps2_ctx *ctx`, `x20 = ps2_ram`, `x21 = block_tbl`, `x22 = ps2_arm64_helpers *`
  - `w23 = text_lo`, `w24 = text_span`, `w25 = preempt_budget`, `w27 = delay_target`, `x28 = &dispatch_loop`
- **Oracle & Differential Self-Test:** `ps2_r5900_interp.c` executes CPU/MMI/COP0/COP1/COP2 fallbacks and verifies JIT output on startup (`arm64-jit selftest: PASSED`, incl. Tests 11–12).
- **Disk Cache:** `/data/data/com.aeroee.android/cache/<title_id>/arm64_cache.bin` (`AC5_JIT_MAGIC = "AC5J"`, `AC5_JIT_VERSION = 16u`, salted by `profile->jit_version_salt` — **`17u`** for `SLUS-20851`, **`17u`** for `SLUS-21346` — validated by `text_lo`, `text_hi`, `ctx_size`, `abi_hash`, and `elf_sha256`).

### Clean-Room Override & Hook Registry (`runtime/src/titles/slus_20851/hooks_20851.c`, `slus_21346/hooks_21346.c`)

- **`SLUS-20851`:** **`k_slus_20851_overrides[73]`** (`0x0032FF68..0x0033F938`) and **`k_slus_20851_hooks[91]`** (`9` gated by `#ifdef __ANDROID__`, plus wingman-in-zoom hooks `0x001284D8`/`0x001342DC`, static wingman HUD lock `0x00140A78`, and 3 CCIP fall-line X compression hooks `0x00142D2C`, `0x001435E0`, `0x001443A0`). **`SLUS-21346`:** **`k_slus_21346_overrides[46]`** and **`k_slus_21346_hooks[86]`** (`17` gated by `#ifdef __ANDROID__`: `9` front-end `CSWG` & title prompt hooks at `0x0014239C` `swg_draw_begin` + `option_setAspect(1)` `CANT_THROUGH` lock, `0x001423AC` `swg_draw_end`, `0x00144458` `swg_focus_jump` into `FocusRule::setFocus`, `0x001464D0` `swg_movie_enter`, `0x00146604`/`0x00146624` `swg_movie_exit`, `0x001492F8` `title_prompt` + dynamic `cur_focus_move` `64px` CLUT alpha-bound capture via `swg_measure_tex_opaque`, and `0x001497A4`/`0x0014AA78` `swg_text` + disabled `16:9` alpha dimming; `1` 360° flight camera look + cockpit curve hook at `0x0023D1D8`; `1` native 3/2-mode Square (`□`) radar zoom cycle hook at `0x0024D9D8`; and `6` in-mission `NMissionControl::NMenu` direct touch hooks at `0x00256250`, `0x002569E0`, `0x00256B88`, `0x00256BA4`, `0x00256CDC`, and `0x00258914`; plus `69` core hooks: `4` DMA/OT hooks including real `DrawCtrl::Flush` **`0x00100F00u`** via `rn_tap_cr_flush` — setting `cr_flush_hook_seen` to disable the VBlank `rn_tap_on_field_end()` fallback and prevent mid-frame wipes — plus `0x00102798`/`0x001027B8` `db_open`/`db_close` and `0x00102B08` `ot_open`; `9` aspect/scene/billboard hooks at `0x00104FB8` `ModeManager::Update`, `0x001066E8` `ViewScreenMatrix`, `0x00106B00` `ClipScreenMatrix`, `0x0014E370` `option_setAspect`, `0x0016AA48` `F_CLOUD_FIELD`, `0x0017EE38` `fx1` scale, `0x001D6EF8` `mission_Render`, `0x0028AC5C` save-apply aspect clamp, and `0x002BFED8` `hook_set_aspect`; `3` CCIP fall-line X compression hooks at `0x0024A524`, `0x0024AD94`, `0x0024BC44`; `5` SLERP/`acosf`/`asinf` domain clamps at `0x001073F8`, `0x00299EE8`, `0x002C96DC`, `0x0031E4D0`, `0x0031E4E8`; `11` native sun occlusion/flare/ghost hooks at `0x0016124C..0x0016E678` with `SUN_CLUT_GHOST_21346 = 0x003FF000u` in `rn_sun.c`; and `37` Stage HUD / `CIndicator*` / `RN_G_WORLD` / isolated per-arrow `0x00246EA8` & per-target `0x0024FA68` / `8` SPW reticle hooks at `0x002437D0..0x0026CD68` routed via multi-title `rn_tap_cr_group_site()` and `rn_tap_cr_item_site()`).

| Group | Count | Guest PC Range / Addresses | Owning Module(s) |
| :--- | :---: | :--- | :--- |
| Sun occlusion & flare clipping | 8 | `0x001140BC`, `0x001146AC`, `0x00114788`, `0x001148AC`, `0x00118BC8`, `0x0011A888`, `0x0011AAF0`, `0x001B0680` | `rn_tap.c`, `rn_fixes.c`, `rn_sun.c` |
| Android touch camera, menu input & radar | 3* | `0x00126168` (`hook_cam_touch_flight`), `0x001281B8` (`hook_menu_player_control`), `0x00146568` (`hook_radar_map_cycle`) | `ps2_cam_touch.c`, `ps2_menu_touch.c` |
| Stage HUD groups (`rn_tap_cr_group_0..31`) | 32 | `0x00134598..0x00149298`, `0x002D6E00` | `rn_tap.c`, `rn_hud_layout.c` |
| Per-target / per-arrow HUD isolation | 2 | `0x00137DE8` (`rn_tap_cr_target_item`), `0x00138C88` (`rn_tap_cr_arrow_item`) | `rn_tap.c`, `rn_hud_layout.c` |
| Special weapon (SPW) HUD icons | 7 | `0x00142708`, `0x00142F48`, `0x001431E0`, `0x00143808`, `0x00143B98`, `0x00143D00`, `0x00143E60` | `rn_tap.c`, `rn_hud_layout.c` |
| Android title prompt & direct menu tree | 6* | `0x00288D8C`, `0x002B0390`, `0x002B8AA8`, `0x002CFFE0`, `0x002D2B50`, `0x002D2C18` | `ps2_menu_touch.c` |
| Mission, radio, scene & I/O | 10 | `0x00160698`, `0x002E6068`/`6F50`/`7B70`, `0x0031CF00`/`CF88`, `0x0034B998`, `0x0035A974`/`B804`/`ED24` | `ps2_hle_iop.c`, `ps2_aspect.c`, `ps2_menu_touch.c` |
| Native renderer DB/OT/2D & aspect/FOV | 14 | `0x001CFEE8`, `0x00206860`, `0x00320098`/`00D8`/`0538`, `0x003265E8`/`92B8`/`9A90`, `0x0032B3F0..0x0032B928` | `rn_tap.c`, `ps2_aspect.c` |
| Static wingman, zoom cmd & CCIP X compression | 6 | `0x001284D8`, `0x001342DC`, `0x00140A78`, `0x00142D2C`, `0x001435E0`, `0x001443A0` | `ps2_aspect.c`, `hooks_20851.c` |
| Replay SLERP / `acosf` domain clamp | 3 | `0x00310450`, `0x0032A808`, `0x00372570` | `ps2_cleanroom.c` |

*\*`#ifdef __ANDROID__` hooks (`3 + 6 = 9`).*

> **Hard Invariant:** Every title's `overrides[]` and `hooks[]` array **must stay strictly sorted in ascending PC order** (binary-searched and validated by `ps2_title_validate_all_profiles()`). Whenever you add, remove, or change any hook PC, **bump that title's `jit_version_salt`** in `runtime/src/titles/<serial>/profile_*.c` so stale per-title disk caches rebuild automatically.

---

## 5. Graphics Pipeline: DMA/VIF → `rn/` → Vulkan 1.3 TBDR

```mermaid
flowchart LR
    EE["EE DMA\n(VIF/GIF)"] --> Q["gfxq Worker\n16 MB Ring"]
    Q --> VU["ps2_vu.c (NEON SIMD\n+ vif_unpack_bulk)\nor rn_vp (15 native progs)"]
    VU --> GS["ps2_gs.c (bulk TRX)\nrn_2d / rn_hud_layout / rn_sun"]
    GS --> DL["LIST_SLOTS = 3\nslot_verts/draws/mesh"]
    DL --> OPT["optimize_draw_list()\nPass A/B/C + rep_mesh->idx"]
    OPT --> REN["render_list()\nVkRenderPass tile-local DATE\nov_comp / colclip"]
    REN --> PRES["present_frame()\npresent_rp + Dear ImGui\nSwapchain"]
```

### Native Renderer (`runtime/src/rn/`)

- **Hooks & Classification:** `rn_tap.c` (emitters, `cr_wstack[]` nesting), `rn_intent.c`, `rn_fixes.c` (ARM64 clean-room sun flare clipping), `rn_census.c`, `rn_dump.c`.
- **2D, HUD & Aspect:** `rn_2d.c` (title-aware 2D/HUD classification gated on `PS2_TITLE_CAP_RN_HUD_LAYOUT` and re-initialized in `android_guest_main()`, `claim_frontend()`, with 4:3 HUD elements such as FPM, fixed gun sight, ILS, and refuel reticles excluded from `RN_G_WORLD`), `rn_hud_layout.c` (per-title Stage HUD widget tables — `21` defaults on `SLUS-20851`, `22` defaults on `SLUS-21346`, including `fpm`, `gun_sight`, `ils_reticle`, `refuel_reticle` — plus full-screen scissor preservation in `apply_affine_to_prim()`, `RN_G_WORLD` un-stretch, and `titles/<title_id>/hud_layout.ini` v2), `rn_screen.c`.
- **Effects & Geometry:** `rn_sun.c` (occlusion, flare, `PS2_VK_NATIVE_SUN_GHOST_SUB`), `rn_sky.c`, `rn_tri3d.c`, `rn_billboard.c`, `rn_worldtri.c`.
- **Native VU1 Programs (`rn_vp.c`, 19 registered):**
  - **15 Implemented:** `39DB10` model, `3A0080` part, `3A1110` shadow, `3A1D40` skin, `3A40C0` aircraft, `3A6610` hangar (`mesh.vert` `k.prog == 6u`), `3A9350` flat, `3B4080` terrain, `3BABD0` detail, `3BE3E0` loadmap, `3BEF10` lit, `3C06F0` fx1, `3C2240` rain, `3C3D80` fx2, `3C5220` trees.
  - **4 Unimplemented (NEON VU1 fallback):** `3AA410`, `3ACFE0`, `3AE110`, `3BC600`. *(Primary Mission 2+ QA watch list.)*
  - Submodules: `rn_vp_model.c`, `rn_vp_terrain.c`, `rn_vp_shadow.c`, `rn_vp_sprite.c`, `rn_vp_load.c`, `rn_vp_lit.c`, `rn_vp_fx.c`, `rn_vp_flat.c`, `rn_vpfuzz.c`.

### Vulkan 1.3 TBDR Arenas & Pass Pipeline (`runtime/src/ps2_video.c`)

- **Android Arenas:** `FRAMES_IN_FLIGHT = 2`, `LIST_SLOTS = 3`, `VK_MAX_VERTS = 262,144`, `VK_MAX_DRAWS = 16,384`, `VK_MAX_TEXTURES = 6,144` + `VK_FMV_SLOTS = 240`, `TEX_HASH = 8,192`, `VK_TEX_BYTES = 160 MB` ceiling (`5,632` slots / `128 MB` Android soft cap, `min_age_a = 90`, O(1) `(w,h,levels)` dimension hash index for texture recycling, `TEXMEM_BLOCK = 16 MB`, `TEXMEM_MAX_BLOCKS = 16` / `256 MB` max slab pool, `VK_TEX_RECLAIM_TARGET = 75%`), `TEX_UPLOAD_BATCH_MAX = 256`, lazy `D32_SFLOAT` depth allocation (`ensure_target_depth()`), Android idle RT reclamation (`reclaim_idle_targets()`, `1,800` frames / 30 s idle checked every `600` frames / 10 s), dedicated non-AF linear `sampler_rt` for `rts[k].set`/`sset`, `VK_STAGING_BYTES = 12 MB`, `VK_COLCLIP_FMT = R16G16B16A16_SFLOAT`, `PIPE_KEYS_MAGIC = "AC5PIPE6"`.
- **Frame Optimization Passes (`Passes 1–5E`, Wave 2A/2B & Waves A–E.2):**
  - `ps2_gs.c`: identical-TRX verify-skip (`uprec_find_exact()` / `trx_skip_abort_to_write()`), exact `texcache[slot].clo`/`chi` bounds (`0..0` non-indexed, `cbp..cbp+(256|2048)` indexed), doubled `TEXCACHE_N = 2048` to avoid redundant uploads and invalidations, untextured full-target `PSM_Z*` depth-buffer clear interception (`gs_try_zbuf_clear()` → `PS2_VK_NATIVE_ZCLEAR` / `ps2_vk_clear_depth()`, fixing missing 3D Debriefing / Tactical Replay backgrounds on `SLUS-21346` and eliminating a wasted render pass), block-aligned `MTBA=1` mipmap offset calculation (`step_w = max(tbw, w)`, 256-byte GS block rounding in `gs_mip_level()`), and native mipmap/anisotropy promotion for `st->tex_lod > 0u` mesh textures in `ps2_gs_native_state()` → `ps2_vk_texture_native()` (keeping `uprec_pick()` strictly on `tex_lod == 0u`).
  - `rn_vp_model.c`: ARM64 NEON frustum clip-test (`vfmaq_laneq_f32`) with fast-exit skipping `convert_records()` for wholly culled batches.
  - **Bulk CPU / VIF / GIF / Replay throughput (`Waves E–E.2`):** bulk `A+D` GIF register streaming (`ps2_hw.c`), bulk `NOP` skipping in `vif_transfer_inner()` (`ps2_vu.c`), and bulk `ps2_vif_transfer()` replay dispatch (`ps2_android_replay.c`).
  - **4 `rp_mode` render passes (`0..3`, `Wave A`):** color-only 1-attachment pass when depth is unused, plus conditional `ROAA` (`GENERAL` vs `COLOR_ATTACHMENT_OPTIMAL`) on secondary targets `rt1..rt19` while keeping `rt0` in `GENERAL` on Mali (`target_use_roaa()`).
  - **Tight vertex-AABB `renderArea` & multi-rect dirty tracking (`Wave B`):** `rp_compute_hint()` tightens `renderArea` to the draw run's vertex AABB (`-63%` RT pass Mpx), and `sdirty[16][4]` + `target_snap_disjoint()` skip redundant `SNAP_SELF` copies for disjoint rects.
  - **Batched frame texture uploads (`Wave C`):** `queue_texture_upload()` / `flush_texture_uploads()` (`TEX_UPLOAD_BATCH_MAX = 256`, deduplicated per frame) coalesce pre-copy barriers, buffer-to-image copies, per-level mip blits, and post-copy barriers.
  - **FP32 `gs.frag` specialization constants (`Wave D`):** `SPEC_RBM`, `SPEC_DATE`, `SPEC_AF3_ATST`, and `SPEC_FAST_MODE` (zero `mediump`/FP16) plus shared early-DATE check in `GS_FAST_LINEAR`.
  - `optimize_draw_list()`: Pass A stable-partitions `prog == 1` terrain runs by pass; Pass B de-interleaves opaque diffuse bases vs additive env-map overlays; Pass C compacts `opt_idx`/`opt_verts`, coalesces draws via `draws_mergeable()`, and **writes compacted indices back into `rep_mesh->idx`** so paused MENU Settings re-renders remain valid.
  - Hardware bilinear fast-path routes in-bounds `fst=1` region-repeat draws (relaxed `[-0.5, img_size - 0.5]` UV bounds for `tex_rt != 0`) to 1-tap TMU `texture()`, hoisted with `pc.tex_size`/`pc.img_size` before `get_pipeline_ex()` so `GS_FAST_LINEAR` (`fast_flag` bit `53`) applies to `rt=1` draws.
  - Classic `VkRenderPass` swapchain presentation (`present_rp` + Dear ImGui) with per-image `swap_rendered[8]` semaphores and `VK_EXT_device_fault` logging.
  - **Mid-Range `1×` Low Preset & Native Swapchain `preTransform` (`Waves 2b–4`):**
    - `tex_native_mip_levels()` returns `levels = 1u` when `rt_scale <= 1u && ps2_cfg.anisotropy == 0` (overrideable via `PS2_MIP_CAP`), and `ps2_vk_texture_native()` returns `src` directly for full-rect `levels == 1u` lookups (zero duplicate allocation/mipmap blits, `-137 to -149 MB` RSS on `Mali-G57 MC2`, zero impact at `2×+`).
    - Native Android Vulkan `preTransform` (`ROTATE_90/180/270`, fallback via `PS2_VK_PRETRANSFORM=0`) keeps physical portrait `swap_extent` separate from logical landscape `swap_logical_w/h`, rotates NDC in `present.vert`, rotates `ImDrawData` vertices & `ClipRect` in-place via `ps2_ui_set_pre_rot()`, checks rotated extents on `VK_SUBOPTIMAL_KHR`, pushes zeroed `present_push` before `colclip_pipe`, and uses `present_rp_dontcare` (`LOAD_OP_DONT_CARE`) when `!letterboxed && !present_blank` — enabling SurfaceFlinger **`DEVICE`** hardware overlay composition (eliminating `CLIENT` GPU rotation).
    - `ov_prepare()` caps `ov_comp` to `1×` at `rt_scale <= 1u && ps2_cfg.anisotropy == 0`, `ov_compose()` bounds blits/renderArea to the visible `[present_x..present_x+present_w, present_y..present_y+present_h]` rect with 1-px edge-clamp blits, and `ps2_vk_texture_ex()` reuses `victim_a` buffers in-place under `soft_cap` (after `min_age_a = 90` frames against `tex_completed_seq`) so `tex_bytes` does not escalate unnecessarily into `hard_cap` evictions.
  - **Linear Homogeneous Mesh `Z` + Vulkan `depthClamp`:** `vk_init()` queries and enables `VkPhysicalDeviceFeatures.depthClamp` (`depth_clamp_ok`), `get_pipeline_ex()` sets `rs.depthClampEnable = VK_TRUE` on mesh pipelines, `render_list()` signals it via `pc.mesh_pad`, and `mesh.vert` outputs strictly linear `Z = (s.z * k.zscale) / k.zmax` (keeping the vertex-clamp fallback when `!depth_clamp_ok`). This prevents near-plane / behind-camera (`w <= 0`) depth-drop holes on coplanar `zscale = 1.03f` runways, roads, and carrier flight decks across both `SLUS-20851` and `SLUS-21346`.

### 31 SPIR-V Shaders & Mobile GPU Capability Matrix

Compiled at build time via NDK `glslc` into `android/app/src/main/assets/shaders/` (uncompressed via `noCompress += listOf("bin", "spv")`):

- **12 Base Shaders:** `gs.vert`, `gs.frag`, `gs_zcopy.frag`, `colclip.frag`, `present.vert`, `present.frag`, **`present_fast.frag`** (`900 B` low-GPR 1-tap bilinear fast-path for default upscale with no postfx/shrink, avoiding Adreno 732 GPR pressure at `3200×2136`), `rn_vis.frag`, `rn_sun.vert`, `rn_sun.frag`, `mesh.vert`, `mesh.frag`.
- **19 Mobile / Pass Variants:** `{gs,mesh}_nodual.frag` (`-DNO_DUAL_SRC_BLEND`), `{gs,mesh}_opaque.frag` (`-DNO_DISCARD`), `{gs,mesh}_nodual_opaque.frag`, `{gs,mesh}_date.frag` (`-DDATE_SUBPASS`), `{gs,mesh}_nodual_date.frag`, `gs_date_fast.frag`, `gs_nodual_date_fast.frag`, `mesh_noclip.vert` (`-DNO_CLIP_DISTANCE`), `gs_fast.frag` (`-DGS_FAST_LINEAR`), `gs_nodual_fast.frag`, `gs_nodual_af3_roaa.frag` (`-DAF3_ROAA_SUBPASS`), `gs_nodual_af3_roaa_fast.frag`, **`gs_nodual_roaa_disc.frag`** (`-DNO_DUAL_SRC_BLEND -DAF3_ROAA_SUBPASS`, discard-capable + early `DATE` check for `FBA + ROAA`), and **`gs_nodual_roaa_disc_fast.frag`**.

| GPU Family | `dualSrcBlend` | `shaderClipDistance` | `roaa` | Key Runtime Strategy |
| :--- | :---: | :---: | :---: | :--- |
| **Adreno 7xx** (e.g., Pad 7 / 732) | `1` | `1` | `0` | `AF3_1PASS` dual-source coalescing + `GS_FAST_LINEAR` (`gs_fast.frag.spv`); **per-pipeline `is_src1_blend_factor()` guard** forces `*_nodual*` on non-`SRC1_*` / unblended pipelines (prevents screen-recording `VK_ERROR_DEVICE_LOST`); **`vendorID == 0x5143` LRZ guard** in `draw_no_discard()` (prevents `VK_COMPARE_OP_ALWAYS + depthWriteEnable` from poisoning reverse-Z LRZ bounds); zero-copy RP split when `date_dirty`. |
| **ARM Mali-G615** (e.g., Xiaomi 14T) | `0` | `0` | `1` | Loads `*_nodual*` and `mesh_noclip.vert`; **`AF3_ROAA_1PASS`** (bit 30 = 1) + **`FBA + ROAA`** (`fba_roaa_ok`, bit 30 = 0, using `gs_nodual_roaa_disc*.frag.spv` when discard/`DATE` is active so `rt0.a = 1.0` stays intact for `DATE=1, DATM=1` passes; 2-pass RGB/Alpha fallback if `!roaa_color_ok`) via `subpassLoad(dsttex)` + `VK_ARM_rasterization_order_attachment_access`; color-only & conditional-ROAA `rp_mode` passes, vertex-AABB `renderArea`, batched texture uploads, and FP32 specialization constants (`AC5PIPE6`); `ov_safe()`/`ov_compose()` preserve crisp 2D promotion for pure `fba_roaa`; lean `GS_FAST_LINEAR` shaders; native `preTransform` `ROTATE_90` (`1220×2712` physical). |
| **ARM Mali-G57 MC2** (e.g., Samsung A24) | `1` | `0` | `1` | Uses `AF3_1PASS` dual-source blending (`dualSrcBlend=1`) and `mesh_noclip.vert` (`shaderClipDistance=0`), with `2×Big + 6×LITTLE` topology affinity (`EE -> cpu7`, `GFXQ -> cpu6`, `RENDER -> cpu6..7`, `BG_IO -> cpu0..5`). At `1×` Low Preset (`anisotropy == 0`), skips mipmap blit chains (`levels=1u` + full-rect texture reuse), caps `ov_comp` to `1×` with visible-rect `ov_compose()`, reuses `soft_cap` texture buffers in-place, and presents via native `preTransform` `ROTATE_90` (`DEVICE` hardware overlay, `LOAD_OP_DONT_CARE`). |

### Deterministic `GSCAP2` Capture & Replay

- `ps2_capture.c` records deterministic DMA streams (`GSCAP2`, `.gscap`), stamping `g_hdr.reserved[0] = (u32)tp->id` for automatic multi-title replay resolution via `ps2_title_find_by_id()`.
- `ps2_android_replay.c` replays streams headlessly or with `PS2_REPLAY_SHOT`, supporting `PS2_REPLAY_TITLE` / `PS2_RN_VP` overrides, verifying field-exact fidelity, reporting per-slot VU1 counts (`rn_vp_get_slot_stats()`), and emitting per-pass GPU timestamps (`PS2_REPLAY_PROFILE_PASSES=1`).
- `AeroActivity.java` forwards `PS2_REPLAY_*`, `PS2_UPSCALE`, `PS2_PRESENT_MODE`, and `PS2_ASYNC_GFX` intent extras **only when `isAgentEnabled()`** (`debug` / `benchmark`), rejecting out-of-scope paths for `PS2_REPLAY_OUT` / `PS2_REPLAY_SHOT`.

---

## 6. Subsystems & Data Flow

- **Disc, SAF Library, VFS & CHD:** `AeroActivity.java` (SAF `REQ_PICK_ISO = 4201`, `REQ_PICK_FOLDER = 4204`, `OPEN_LIBRARY` / `TITLE_ID` / `DISC_URI` intents, `library_discs_json` in `aeroee_prefs` auto-migrated from `ac5_prefs`, clean process relaunch for **Switch Title**) → `ps2_android.c` (merged SAF + local disc registry, `PS2_UI_LIBRARY` when `>= 2` discs) → `ps2_vfs.c` (2 MB `pread` cache: `32 × 64 KB`, calls `ps2_nufile_prefetch_invalidate()` + `ps2_nustream_prefetch_invalidate()` before `vfs_lock` in `ps2_vfs_close()`) → `ps2_chd.c` (`libchdr`, `"MComprHD"` magic probe, auto `createdvd`/`createcd` LSN 16 `"CD001"` offset, **`8 MB` LRU hunk cache `16–512` slots**, **`2 MB` compressed read-ahead**) → `ps2_hle_cdvd.c` / `ps2_hle_iop.c` (`NUFILE`, `2 MB` sequential `ac5_io_prefetch` worker in `128 KB` chunks + async EE token release via `ps2_kernel_io_begin()`/`end()` + page-chunked `ps2_put_mem()`/`ps2_get_mem()` in `ps2_core.c`).
- **Audio & FMV:** `ps2_audio.c` (48 kHz s16 stereo SDL3 stream) → `ps2_spu2.c` + `ps2_nustream.c` (**`512 KB × 2` double-buffered background `ac5_aud_prefetch` worker** for both ISO and CHD + **lock-free atomic `ps2_nustream_status()`**); `ps2_ipu.c` (MPEG2 IPU with 2D ARM64 NEON IDCT, zero-copy `u8 -> RGBA32` NEON CSC, O(1) VLC LUTs, streaming `toIPU` refill in `bit_peek()` & `FDEC`/`VDEC` fast-path, `ps2_ipu_read64`, and 7-test NEON selftest) + `ps2_gs.c` (NEON `fmv_lin_append_ct32`, zero-swizzle `gs_vram` skip on verified `fmv_lin` strips, `fmv_cadence` / `fmv-drop:` telemetry) + `ps2_hw.c` (fast-path IPU/DMAC ch3/ch4 dispatch, `gs_csr_read()` VSync sleep, `16 ms` VBlank safety timeout, immediate `ps2_loop_service()` on `DMAC ch3`).
- **Memory Cards & Save Sync:** `ps2_memcard.c` (`g_mc_lock`, refuses live import while guest handles `0..31` are open, automatic timestamped backups, atomic `.tmp` + `fsync` + `rename`) + `ps2_mc_import.c` (`.ps2`/`.mcd`/`.bin`/`.psu`, Shift-JIS `icon.sys` decoder, accepts `BASLUS-20851*` & `BASLUS-21346*`) + `AeroActivity.java` (`REQ_PICK_SAVE = 4202`, `REQ_EXPORT_SAVE = 4203`) + `RecompSaveDoor.java` (`{applicationId}.recompsaves` exposing `{external}/saves` to `com.recomplauncher.app`).
- **Mobile UI, Dynamic Themes, Capability Gating & Input:** `ps2_ui.cpp` (state machine `GAME`/`SETUP`/`LIBRARY`/`SETTINGS`/`TOUCH_EDITOR`, strict event consumption outside `GAME`) → `ps2_ui_mobile.cpp` (`COMPACT_LANDSCAPE`/`TABLET`, `ui_theme.ini` **v3** automatic per-title theme switching: **`green`** for `SLUS-20851`, **`yellow`** for `SLUS-21346`, **`neutral`** in Library; hides unsupported Settings sections when `!ps2_android_has_title_cap(...)`) → `ps2_touch.cpp` (`responsive_v4` 12 clusters / 18 controls, themed palette, standard full overlay on titles without `PS2_TITLE_CAP_MENU_TOUCH`, Dual Control Mode & idle auto-hide). `PS2_TITLE_CAP_RN_FIXES`, `PS2_TITLE_CAP_CAM_TOUCH` (360° touch look, 60 Hz gyro, custom flight FOV + R1/L1 kick, Dual Control Mode, and native Square map zoom cycle: 3-mode (0% / 50% / 100%)), `PS2_TITLE_CAP_MENU_TOUCH` (Boot/Title/FMV/Mission Title clean overlay & `[ TAP SCREEN TO START ]`, direct touch menus with dynamic `cur_focus_move` hitbox sizing on `SLUS-21346` `CSWG` + `NMissionControl::NMenu`, zero-lag direct selection jump via `ctrl+471u` / `FocusRule::setFocus`, and outside-hitbox vertical swipe with top/bottom clamp + single-tap confirm), and Dynamic Aspect Ratio / Zero-Stretch Stage HUD (`ps2_aspect.c`, `rn_hud_layout.c`) are enabled on both **`SLUS-20851`** (`0x7Fu`) and **`SLUS-21346`** (`0x3Fu`) while remaining gated on `ps2_android_has_title_cap(...)` for future titles.
- **Update Check:** `UpdateChecker.java` queries `api.github.com/repos/ChunMargin/aeroee-android/releases?per_page=5` on a daemon thread (24 h cooldown, strict URL prefix allowlist, never downloads/installs APKs).

---

## 7. On-Disk Storage, Configuration & Cache Schema Map

| Storage Tier | Android Path | Files / Keys |
| :--- | :--- | :--- |
| **Internal** | `/data/data/com.aeroee.android/files/` | `ac5_settings.ini`, `disc_path.txt` |
| **Cache** *(per-title, auto-migrated from `SLUS-20851` root)* | `/data/data/com.aeroee.android/cache/<title_id>/` | `ps2_image.bin`, `ps2_image.meta` (`AC5M` v1), `arm64_cache.bin` (`AC5J`, salted by `profile->jit_version_salt`) |
| **Cache** *(shared)* | `/data/data/com.aeroee.android/cache/` | `ac5_pipelines.cache`, `ac5_pipelines.keys` (`AC5PIPE6`) |
| **External** | `/sdcard/Android/data/com.aeroee.android/files/` | `ac5.iso` / `ac5.chd` / `disc/`, `titles/<title_id>/hud_layout.ini` (v2, auto-migrated), `saves/card0.ps2mc` (shared: `BASLUS-20851*` & `BASLUS-21346*`), `save_backups/card0_YYYYMMDD_HHMMSS.ps2mc` (outside `saves/` for clean `RecompSaveDoor` sync), `touch_layout.ini` (`responsive_v4`), `ui_theme.ini` (v3), `mods/` *(inactive under `PS2_CLEANROOM=ON`)*, `agent_state.json`, `agent_perf.json`, `*.gscap`, `replay_bench_result.json`, `replay_pass_profile.txt` |
| **`SharedPreferences`** | `aeroee_prefs` *(migrated from `ac5_prefs`)* | `library_discs_json`, `library_tree_uri`, `open_library_once`, `boot_title_once`, `iso_uri`, `iso_name`, `update_last_check_ms`, `update_cached_tag`, `update_cached_url` |

---

## 8. Agentic Task-Routing Matrix & Known Footguns

### Where to Touch What

| Task | Primary File(s) | Thread Context | Version / Cache Bump | Verification |
| :--- | :--- | :--- | :--- | :--- |
| Add/modify clean-room title hook | `runtime/src/titles/<serial>/hooks_*.c` (sorted PC!), owning module | EE guest thread | **Bump `jit_version_salt`** in `profile_*.c` | `build-deploy -Release -Launch`, check `jit` cache rebuild + `status` |
| Add/extend title profile | `ps2_title_profile.h`, `runtime/src/titles/<serial>/*`, `title_registry.c` | Boot + EE + `gfxq` | Per-title `jit_version_salt` | `library list`, `library boot <serial>`, `status` |
| Add persisted setting + UI | `ps2_settings.{h,c}`, `ps2_ui_mobile.cpp` | Render thread | None | `ac5_adb.ps1 cmd "reload"` + `status` |
| Add `AGENT_CMD` handler | `ps2_android_agent.cpp` | Render thread (`ps2_agent_tick`) | None | `ac5_adb.ps1 cmd "<new_cmd>"` |
| Modify touch / dual control / idle hide | `ps2_touch.{h,cpp}`, `ps2_ui_mobile.cpp` | Render thread | Bump migration if `touch_layout.ini` schema changes | `ui dump` (`valid=true, overlaps=0, oob=0`) |
| Modify gyro / 360° camera / map zoom | `ps2_gyro.c`, `ps2_cam_touch.c`, `ps2_touch.cpp` | Render (gyro/touch) + EE (hooks) | Bump `AC5_JIT_VERSION` **only** if hook PC changes | `gyro status`, `touchcam dump`, `status` |
| Change aspect ratio / FOV / HUD layout | `ps2_aspect.c`, `rn_hud_layout.c`, `rn_2d.c` | EE (matrix/hooks) + `gfxq` (HUD) | Bump `hud_layout.ini` migration if defaults change | `aspect status`, `fov status`, `hud dump` |
| Implement native VU1 program | `rn_vp.c`, `rn_vp_*.c`, `mesh.vert` | `gfxq` worker | None | `replay-bench -ProfilePasses` (`0` left to VU1) + pixel-diff |
| Edit Vulkan shaders / render passes | `runtime/shaders/*`, `ps2_video.c`, `CMakeLists.txt` | Render thread (`gpu_lock`) | Bump `PIPE_KEYS_MAGIC` if pipe key bits change | `replay-bench` on **both** Adreno & Mali + pixel-diff |
| Modify VFS / CHD / audio streaming | `ps2_vfs.c`, `ps2_chd.c`, `ps2_nustream.c`, `ps2_spu2.c` | Boot/EE/`audio_cb` (`vfs_lock`) | None | `bench` (`realtime_pct: 100.0`, `0 dropped`) |
| Modify save import / export / backup | `ps2_mc_import.c`, `ps2_memcard.c`, `AeroActivity.java` | Main (SAF) / Render / EE (`g_mc_lock`) | None | `mc status`, `mc backup`, round-trip `mc export` + `mc inspect` |

### Top Known Footguns (Do Not Re-Introduce or Re-Test)

1. **Unsorted hook tables / stale JIT cache:** Inserting into `k_cleanroom_hooks[]` or `k_cleanroom_overrides[]` out of ascending PC order breaks binary search; changing hook PCs without bumping `AC5_JIT_VERSION` runs stale cached blocks.
2. **GLSL `mediump` / FP16 qualifiers:** Previously A/B-tested on Adreno 732 and **rejected** after a `+30.6%` (`+5.55 ms`) GPU regression. Do not re-add them blindly.
3. **Dual-source shaders on non-`SRC1_*` pipelines:** Binding `index=1` `out_blend` shaders when `!blendEnable` or no `SRC1_*` factor is used triggers Adreno 732 `VK_ERROR_DEVICE_LOST` (`READ_INVALID`) during screen recording. Always route through `is_src1_blend_factor()`.
4. **`subpassLoad()` on `roaa=0` GPUs:** Adreno 732 does not flush GMEM color-alpha writes to `subpassLoad()` in the same render pass even with barriers/self-dependencies. Keep the zero-copy RP split on `!roaa_color_ok && dt->date_dirty`.
5. **Paused display-list mutation:** Rewriting `rep_draws` indices in `optimize_draw_list()` without writing compacted `opt_idx` back into `rep_mesh->idx` corrupts background 3D polygons when opening **MENU Settings** mid-stage.
6. **Polling inside `ps2_ui_draw()`:** Execute `AGENT_CMD` and hot-reloads only inside `ps2_agent_tick()` (`pump_events()`), never inside Vulkan rendering functions.
7. **Early `rn_*_init()` in clean-room mode:** Calling `rn_*_init()` before `ps2_ram` is populated breaks native VU1, sun occlusion, and aspect hooks.
8. **Assuming mods work by default:** Default `-DPS2_CLEANROOM=ON` Android builds set `PS2_NO_MODS=1`. Lua/`.pnach`/file mods only run under `-Pps2Cleanroom=OFF`.
9. **Using `-PureRelease` for ADB tests:** `release` sets `AGENT_ENABLED=false` (so `AGENT_CMD` and `PS2_REPLAY_*` are disabled). Use `-Release` (`benchmark` variant) for telemetry.
10. **Shared header edits & clean builds:** Avoid touching `ps2_runtime.h` / `ps2_mmi.h` / `ps2_vu0.h` casually, and never clean `android/app/.cxx/`.
11. **HyperOS logcat & Windows port 5037:** On HyperOS, global `adb logcat -d -t N` drops `AC5Recomp` entries—use `--pid=<pid>` and `-b crash`. If third-party `adb.exe` hijacks port `5037`, pass `-ServerPort 5038` to `ac5_adb.ps1`.
12. **Stripping `FBA` on `dualSrcBlend=0` GPUs (ARM Mali):** Stripping bit 21 (`FBA`) on `abe=1, alpha_c=0` draws clobbers destination alpha (`rt0.a -> 0.0`), causing downstream `DATE=1, DATM=1` passes (e.g., `SLUS-21346` Title Screen and Main Menu background) to discard every pixel. Always keep these routed through `fba_roaa_ok` (`gs_nodual_roaa_disc.frag.spv` when discard/`DATE` is active) or the 2-pass RGB/Alpha fallback.
13. **Leaking title-specific hooks/UI across titles:** Never assume `SLUS-20851` addresses or hooks exist on other profiles. Always gate UI panels, touch screen-mode tracking, gyro, camera, menu touch, and aspect hooks on `ps2_android_has_title_cap(PS2_TITLE_CAP_*)`.
14. **MediaTek ADPF `uclamp.max` starvation:** On MediaTek Dimensity PowerHAL, `APerformanceHint_reportActualWorkDuration()` sets a tight `[uclamp.min, uclamp.max]` ceiling across every TID in the session. Reporting only `max(SDLThread, gpu_ns)` without `ac5_gfxq` clamps `ac5_gfxq` to ~28–32% CPU (`uclamp.max ≈ 286–327`) and starves CPU-bound scenes (e.g., `SLUS-21346` Hangar dropping to ~34 FPS). Always merge real `ac5_gfxq` per-field active work plus a `>= 20 ms` backlog overload signal against the `13.33 ms` target, and disable ADPF during uncapped `replay-bench`.
15. **Vertex-stage `Z` clamping before clipping in `mesh.vert`:** Clamping `Z` to `zlim * max(w, 0.0)` before clip-space clipping crushes behind-camera vertices (`w <= 0`) to `Z = 0` and tilts interpolated `Z/w` backward, making coplanar `zscale = 1.03f` runways, roads, and carrier decks lose `GEQUAL` against terrain/hulls near the camera. Always keep `rs.depthClampEnable = VK_TRUE` on mesh pipelines with linear `Z = (s.z * k.zscale) / k.zmax` when `depth_clamp_ok` is supported.
16. **Rasterizing untextured `PSM_Z*` depth clears as color sprites:** Full-target untextured `PSM_Z*` sprites (e.g., `SLUS-21346` Debriefing / Tactical Replay) must route through `gs_try_zbuf_clear()` → `PS2_VK_NATIVE_ZCLEAR` (`ps2_vk_clear_depth()`), not standard color sprite draws.
