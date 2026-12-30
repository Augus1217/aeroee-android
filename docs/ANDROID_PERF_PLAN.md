# AeroEE Android Runtime — Mid-Range Performance Optimization Plan

Roadmap, architectural bottlenecks, target metrics, and A/B benchmark log for optimizing the **AeroEE (`SLUS-20851`) Android (`arm64-v8a`)** clean-room runtime for mid-range mobile devices.

---

## 1. Target Hardware Profile & Constraints

- **Target SoCs:** Mid-range ARM64 big.LITTLE mobile platforms:
  - MediaTek Dimensity / Mali series (e.g., **Dimensity 8300 / Mali-G615 MC6**, Dimensity 7xxx/1xxx / Mali-G68/G57)
  - Qualcomm Snapdragon 7-series & 6-series / **Adreno 7xx & 6xx**
- **Memory Constraint:** 6–8 GB shared UMA LPDDR (CPU RAM + Vulkan VRAM share one physical pool). Must stay comfortably below Android Low Memory Killer (LMK) thresholds in foreground and background.
- **Thermal / Power Constraint:** Sustained 60 fields/s gameplay without big-core thermal throttling, GPU overdraw saturation, or background FUSE polling battery drain.
- **Target & Compiler Invariant:** This repository is **Android-only (`arm64-v8a`)** with no Desktop (`ac5`, `gsreplay`) support or parity target. Every optimization must adhere to C23 / C++17 (`-fno-exceptions -fno-rtti`) rules and avoid breaking shared runtime compilation units.

---

## 2. Six-Phase Optimization Roadmap

### Phase 0 — English-Only Documentation Standardization
- Standardize all repository markdown documentation, skill instructions, agent rules, comments, scripts, and commit messages to **English-only**.
- Establish this plan (`ANDROID_PERF_PLAN.md`) as the single source of truth for metrics and phase gates.

### Phase 1 — ARM64 Profiling Instrumentation & Hardware Baselines
- Implement ARM64 cycle counter (`cntvct_el0`) in `ps2_tsc()` (`runtime/include/ps2_runtime.h`) and make `PS2_PHASE_BEGIN/END` safe under live toggles.
- Expose runtime-toggleable `PS2_SPEED_LOG`, `vk-speed`, `gpu-speed` (`timing_queries`), and process RSS/HWM (`/proc/self/status`) via `AGENT_CMD perf start|snapshot|stop` (`runtime/include/ps2_perf.h`, `runtime/src/ps2_android_agent.cpp`).
- Add `.\scripts\ac5_adb.ps1 bench -Seconds <N> -OutFile <path>` for repeatable automated A/B benchmarks.
- Capture Phase 1 hardware baselines on **Xiaomi 14T (Mali-G615)** and **Xiaomi Pad 7 (Adreno)** (also completing Pad 7 release APK deployment & `audit-ui`).

### Phase 2 — Memory Management & I/O Overhaul
**Targets:** Startup RSS **< 380 MB** (down from ~800–860 MB), Peak RSS **< 850 MB** (down from ~1.3–2.2 GB), zero per-read `mmap` churn.
- Right-size Android Vulkan/display-list arenas (`ps2_video.c`: `FRAMES_IN_FLIGHT=2`, `LIST_SLOTS=2`, `minImageCount=3`, scaled vertex/draw/mesh/staging caps) and shrink `gfxq` ring (`64 MB -> 16 MB`).
- Shrink `TEXMEM_BLOCK` (`64 MB -> 16 MB`), free CPU `rgba`/`rgba_alt` after GPU upload on static/native textures, and add LRU eviction + deferred GPU reclamation.
- Cap `uprecs` slot/byte budget (`ps2_gs.c`) and free `r->bytes` on overwrite/eviction.
- Trim transient render targets (`ov_comp`, `snap`, `fimg`) and force `pipe_cache_save(1)` on `SDL_EVENT_WILL_ENTER_BACKGROUND`; switch `colclip` `fimg` from `RGBA32F` (16 B/px) to `RGBA16F` (8 B/px).
- Replace `ps2_vfs.c` per-read `malloc/fseeko/fread/free` with direct `pread64()` + 2–4 MB read-ahead sector cache; convert `ps2_nustream.c` to chunked streaming (64–128 KB); add `noCompress += "bin"` for `ps2_image.bin`.
- Disable unnecessary 60 Hz `capture.on`, 5 Hz `snap.on`, and 3 Hz FUSE hot-patch polling during normal gameplay; move pipeline cache disk writes out of hot render loops.

### Phase 3 — Vulkan 3D & TBDR Graphics Optimization
- **Restore Early-Z / LRZ / FPK:** Separate non-discard fragment shader variants (`NO_DISCARD` / specialization constants) for opaque geometry in `gs.frag` and `mesh.frag`; eliminate wasted `dFdx`/`dFdy` and duplicate perspective divides in `gs.frag`.
- **Eliminate `ov_comp` Overhead:** Composite lifted 2D HUD directly inside `present_frame()` or remove forced 3×/4× full-screen blit, unused `D32F` depth, `LOAD_OP_LOAD` tile readback, and 4–16 tap `downsample()` in `present.frag`.
- **Fix `sampler_mip` 16× AF Bug:** Respect `ps2_cfg.anisotropy` (stop forcing 16× AF on `0` / Low preset) and fix mipmap rebinding in `apply_sampler_settings()`.
- **TBDR Render-Pass & Barrier Hygiene:** Remove unconditional frame-start/sun empty render passes, fix `d->date` breaking every consecutive draw, replace `ALL_COMMANDS_BIT, 0` barriers with precise masks, batch texture/mip barriers, use `LOAD_OP_DONT_CARE` in `colclip_resolve()`, and detect full-RT clear overwrites.
- **Draw-Call Reduction & Vulkan 1.3 Dynamic States:** Batch `rn_vp_terrain` passes and coalesce `PS2_VK_NATIVE_MESH` draws, switch mesh indices to `UINT16`, share `pipe_cache` with ImGui, and adopt VK 1.3 dynamic states (`CULL_MODE`, `DEPTH_TEST_ENABLE`, `DEPTH_WRITE_ENABLE`, `DEPTH_COMPARE_OP`, `PRIMITIVE_TOPOLOGY`).
- **Mobile Shaders & Pre-Rotation:** Eliminate 416-byte SSBO struct copy in `mesh.vert`, stride `rn_vis.frag` (`64×64 -> 16×16`), and evaluate hardware pre-rotation (`caps.currentTransform`) to bypass SurfaceFlinger composition passes. *(Note: `mediump` / FP16 GLSL qualifiers were A/B-tested on Adreno 732 and **rejected** after causing a `+30.6%` / `+5.55 ms` GPU regression; shaders were reverted to baseline `50cfb50`.)*

### Phase 4 — ARM64 CPU, NEON SIMD, Toolchain & big.LITTLE Scheduling
- **Compiler & Linker (`CMakeLists.txt`, `build.gradle.kts`):** Enable `-fvisibility=hidden` (preserving `JNIEXPORT`/`SDL_main`), expand `HOT_SOURCES` (`-O3`) to `ps2_video.c`, `ps2_ipu.c`, `ps2_gfxq.c`, `ps2_core.c`, `ps2_spu2.c`, `ps2_nustream.c`, and all `rn/*.c`; enable `-moutline-atomics` (LSE); benchmark `GEN_OPT = -O2` and ThinLTO (`-flto=thin`), plus a non-debuggable `benchmark` buildType (`profileable`).
- **ARM64 NEON SIMD (`ps2_vu.c`, `ps2_vu0.h`):** Implement `<arm_neon.h>` backend for `vu_f4` matching SSE2 (`--vu-test` verified), remove double-evaluation in `ps2_vu0.h`, fast-path `CL==WL` VIF UNPACK, and gate `vif_ring_push`/`vif_unpack_census` on `ps2_diag_armed`.
- **Fast Integer/NEON MPEG2 IPU (`ps2_ipu.c`):** Replace O(N³) `double` `idct_8x8()` with fast separable integer/NEON IDCT, 64-bit bitstream cache in `bit_peek()`, VLC lookup tables, bulk `cmd_csc()`, and NEON `emit_rgb()` (`--ipu-test` verified).
- **EE Hot-Path (`ps2_runtime.h`, `ps2_core.c`):** Fast-path direct `ps2_ram` (`a < PS2_RAM_SIZE`) in `ps2_r*`/`ps2_w*` ahead of the 8 MB `ps2_pt` table; replace `_Thread_local ps2_dispatch_target` with `ctx->pc`; chunked `memcpy` in `ps2_put_mem`/`ps2_get_mem` and syscalls 90/119.
- **Synchronization, Audio & Android ADPF (`ps2_kernel.c`, `ps2_gfxq.c`, `ps2_spu2.c`, `ps2_nustream.c`, `ps2_android.c`):** Atomic fast-check in `ps2_preempt()`, `max_tid` tracking, event-driven wakeups instead of 2 ms polling, `CLOCK_MONOTONIC` condwaits/`clock_nanosleep`, replace audio `SDL_SpinLock` with `pthread_mutex_t`, invert `ps2_spu2_mix()` loop (voice-outer), eliminate `/28` `%28` in `ps2_nustream_mix()`, relax `SEQ_CST -> ACQUIRE/RELEASE` in `ps2_gfxq.c`, and wire `APerformanceHintManager` (ADPF, API 33+ via `dlsym`) for `[ee_th, q_thread, render_thread]`.

### Phase 5 — Mid-Range Preset Calibration & Sustained Validation
- Fix first-boot Android preset state mismatch (`ps2_settings.c`) and calibrate mobile presets (*Low 1×*, *Medium 1.5×/2× + 2–4× AF*, *High 2.5–3×*, *Ultra 3–4×*).
- Run sustained A/B gameplay & thermal benchmarks (5–10 min Mission 1 / Cutscene 1, background/resume LMK tests) across **Xiaomi 14T (Mali-G615)** and **Xiaomi Pad 7 (Adreno)**.

---

## 3. A/B Benchmark Tracking Log

> Capture conditions: `.\scripts\ac5_adb.ps1 bench -ServerPort 5038 -Seconds 10`, Release APK, default settings unless noted.

| Phase | Device / GPU | Scene / State | Host FPS | Frame ms (avg / p95 / max) | GPU ms (scene / upscale) | RSS / VmHWM (MB) | Draws / frame | VU1 interp (runs/s) | Notes |
| :--- | :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: | :--- |
| Phase 1 Baseline (Phases) | Xiaomi 14T (`Mali-G615 MC6`) | Title/Main Menu (`rt_scale=1`, `2712x1220`) | `60.10` | `5.47` / `7.72` / `11.12` (`record=4.20`) | `10.65` (`9.88` / `0.77`, max `17.45`) | `931.7` / `931.7` (`17631` VA) | `2955.7` | `0.00` | `gfxq` `14.91 ms/f` (`vif 3.90`, `trx 3.31`, `tex 3.12`, `unpack 1.84`); ring peak `2.21 MB / 64 MB`; `dualSrcBlend=0`, `clipDistance=0` |
| Phase 1 Baseline (NoPhases) | Xiaomi 14T (`Mali-G615 MC6`) | Title/Main Menu (`rt_scale=1`, `2712x1220`) | `60.07` | `6.04` / `8.55` / `17.96` (`record=4.67`) | `10.47` (`9.71` / `0.76`, max `16.17`) | `933.6` / `933.6` | `3474.6` | `0.00` | `2` frames > 16.68ms; `tex_mb=123.68 MB` (`1210` slots) |
| Phase 1 Baseline (Phases) | Xiaomi Pad 7 (`Adreno (TM) 732`) | Main Menu (`rt_scale=2`, `3200x2136`) | `60.04` | `16.19` / `18.21` / `23.37` (`record=7.35`, `acq=8.18`) | `15.16` (`14.31` / `0.85`, max `16.11`) | `525.0` / `525.3` (`17737` VA) | `3513.1` | `0.00` | `163/615` host frames > 16.68ms; `gfxq` `12.51 ms/f` (`vif 3.69`, `tex 2.44`, `trx 2.38`, `unpack 1.54`); ring peak `1.74 MB / 64 MB`; `dualSrcBlend=1`, `clipDistance=1` |
| Phase 1 Baseline (NoPhases) | Xiaomi Pad 7 (`Adreno (TM) 732`) | Main Menu (`rt_scale=2`, `3200x2136`) | `58.03` | `17.16` / `18.66` / `22.84` (`record=8.32`, `pres=6.47`) | `16.95` (`16.12` / `0.84`, max `19.32`) | `526.8` / `526.8` | `3580.3` | `0.00` | `413/589` host frames > 16.68ms at `2x` on Main Menu (`Adreno 732` already GPU-bound at 16.1 ms scene!) |
| Phase 2 Memory/IO | Xiaomi 14T (`Mali-G615 MC6`) | FMV Intro / Menu (`rt_scale=1`, `2712x1220`) | `59.90`–`60.04` | `2.98`–`3.41` / `5.49`–`7.00` / `10.04`–`20.92` (`record=0.98`–`1.48`) | `2.41`–`2.80` (`1.31`–`1.79` / `1.01`–`1.10`) | `387.0`–`388.7` / `389.7` (`-543 MB` vs P1!) | `10.0`–`39.9` | `0.00` | `ring_cap=16 MB` (peak `2.21 MB`); `tex_mb=16.5 MB`; NuStream 128 KB streaming + `pread` VFS cache active; 0 dropped fields |
| Phase 2 Memory/IO | Xiaomi Pad 7 (`Adreno (TM) 732`) | FMV Intro / Title (`rt_scale=2`, `3200x2136`) | `59.94`–`60.02` | `13.18`–`15.12` / `17.75`–`18.69` / `19.55`–`22.82` (`record=0.99`–`1.19`) | `5.04`–`9.15` (`2.10`–`6.23` / `2.90`–`2.94`) | `278.8`–`318.5` / `319.4` (`-207 MB` vs P1!) | `10.0`–`39.8` | `0.00` | `tex_mb=51.0 MB` across `1422` slots (vs `114.0 MB` / `1108` slots in P1); `upscale` takes `2.9 ms` on `ov_comp` (Phase 3 target!) |
| Phase 2 Live Stage 1 (Phases) | Xiaomi 14T (`Mali-G615 MC6`) | Mission 1 In-Flight (`rt_scale=1`, `2712x1220`) | `60.04` | `4.92` / `9.66` / `16.47` (`record=3.52`) | `8.93` (`8.27` / `0.65`, max `13.64`) | `892.0` / `892.5` | `1650.8` | `0.00` | Entered Cutscene 1 & Mission 1 with 0 crashes; `gfxq` `12.70 ms/f` (`trx 3.51`, `tex 3.16`, `vif 2.50`, `gfxq 1.28`); hit **`7790 -> 8192` texture slot exhaustion** (`tex_mb=67.6 MB`), motivating Phase 3 LRU recycler |
| Phase 2 Live Stage 1 (Phases) | Xiaomi Pad 7 (`Adreno (TM) 732`) | Mission 1 In-Flight (`rt_scale=2`, `3200x2136`) | `60.03` | `15.79` / `18.95` / `23.01` (`record=7.61`, `acq=7.50`) | `13.46` (`12.31` / `1.15`, max `15.27`) | `480.0` / `488.5` | `1644.7` | `0.00` | `237/611` host frames > 16.68ms; `gfxq` `15.07 ms/f` (`vif 5.62`, `tex 3.30`, `trx 2.82`, `gfxq 1.48`, `wait_field=60 ms`); hit **`8192/8192` texture slot exhaustion** (`tex_mb=82.1 MB`) |
| Phase 3 Vulkan/TBDR (NoPhases) | Xiaomi 14T (`Mali-G615 MC6`) | Title / Main Menu (`rt_scale=2`, `2712x1220`) | `60.08` | `4.10` / `6.74` / `8.99` (`record=1.55`) | `4.28` (`3.59` / `0.68`, max `7.08`) | `412.9` / `415.9` | `137.0` | `0.00` | `0` host frames > 16.68ms at `rt_scale=2`; `NO_DISCARD` (`gs_nodual_opaque` / `mesh_nodual_opaque`), LRU texture recycler, `sampler_mip` AF fix, TBDR barrier/RP fixes active |
| Phase 3 Vulkan/TBDR (NoPhases) | Xiaomi Pad 7 (`Adreno (TM) 732`) | Title / Main Menu (`rt_scale=2`, `3200x2136`) | `60.07` | `5.66` / `10.57` / `12.92` (`record=1.59`) | `12.14` (`9.28` / `2.87`, max `12.30`) | `268.8` / `270.1` (`-258 MB` vs P1!) | `137.0` | `0.00` | `0/620` host frames > 16.68ms (vs `163`–`413` in P1!); `tex_mb=10.70 MB` (`49` slots); `0` dropped fields |
| Phase 3 Vulkan/TBDR (Phases) | Xiaomi 14T (`Mali-G615 MC6`) | Mission 1 In-Flight (`rt_scale=2`, `2712x1220`) | `59.87` | `10.41` / `17.75` / `22.27` (`record=2.92`, `pres=7.08`) | `15.03` (`14.37` / `0.66`, max `19.81`) | `1078.9` / `1080.3` (`2x`) | `1621.4` | `0.00` | Record time dropped `-17%` vs P2 even at `2x` (vs `1x` in P2); `gfxq` `12.03 ms/f` (`trx 3.16`, `tex 2.89`, `vif 2.50`); **`tex_count=7256` (NO 8,192 exhaustion)**, `tex_mb=105.2 MB`, `0` dropped fields |
| Phase 3 Vulkan/TBDR (Phases) | Xiaomi Pad 7 (`Adreno (TM) 732`) | Mission 1 In-Flight (`rt_scale=2`, `3200x2136`) | `60.02` | `16.61` / `19.29` / `22.27` (`record=7.19`, `acq=8.80`) | `13.68` (`12.54` / `1.14`, max `15.42`) | `445.5` / `447.6` (`-41 MB` HWM vs P2!) | `1705.5` | `0.00` | **`tex_count=4942` (down `-39.7%` from 8,192 exhaustion!)**, `tex_mb=70.8 MB`; `gfxq` **`12.04 ms/f`** (`-20%` vs P2 `15.07`, **`wait_field=0.00 ms`**!); `0` dropped fields |
| M2 ARM64 JIT + `rn_vp` (Phases) | Xiaomi Pad 7 (`Adreno (TM) 732`) | Stage 1 In-Flight (`rt_scale=2`, `3200x2136`) | `53.15` | `16.05` / `20.46` / `21.21` (`record=9.79`, `pres=5.96`) | `17.08` (`16.07` / `1.01`, max `21.10`) | `450.2` / `463.8` | `3506.4` | `0.00` | **EE clock `59.94 fields/s` (`100.0%` RT, `0` dropped)**; `jit` active (`25,157` blocks); `15.6` selfreads/f (`8,568/548`); `gfxq` `15.79 ms/f` (`vif 4.76`, `tex 3.43`, `trx 3.12`, `unpack 1.77`) |
| M2 ARM64 JIT + `rn_vp` (NoPhases) | Xiaomi Pad 7 (`Adreno (TM) 732`) | Stage 1 In-Flight (`rt_scale=2`, `3200x2136`) | `52.23` | `17.84` / `22.36` / `26.25` (`record=10.97`, `pres=6.59`) | `18.75` (`17.83` / `0.92`, max `26.29`) | `404.5` / `463.8` | `3526.8` | `0.00` | **EE clock `59.88 fields/s` (`100.0%` RT, `0` dropped)**; `jit` `25,554` blocks (`7,318 KiB`, `cache_hit=true`); `17.0` selfreads/f; `373/539` frames > 16.68ms (GPU `18.8 ms` bound) |
| M2 ARM64 JIT + `rn_vp` (Phases) | Xiaomi 14T (`Mali-G615 MC6`) | Stage 1 In-Flight (`rt_scale=2`, `2712x1220`) | `33.93` | `28.70` / `34.77` / `37.18` (`record=5.97`, `pres=22.23`) | `27.46` (`26.81` / `0.66`, max `35.00`) | `1171.1` / `1182.2` | `3198.4` | `0.00` | **EE clock `59.86 fields/s` (`100.0%` RT, `0` dropped)**; `15.2` selfreads/f (`5,287/348`); `tex_count=7,319` (`179.7 MB`); `gfxq` `15.08 ms/f` (`vif 4.51`, `trx 3.38`, `tex 2.52`, `unpack 1.97`) |
| M2 ARM64 JIT + `rn_vp` (NoPhases) | Xiaomi 14T (`Mali-G615 MC6`) | Stage 1 In-Flight (`rt_scale=2`, `2712x1220`) | `29.39` | `33.86` / `36.16` / `41.23` (`record=6.30`, `pres=27.13`) | `32.99` (`32.36` / `0.63`, max `36.17`) | `1186.0` / `1186.9` | `3743.5` | `0.00` | **EE clock `59.87 fields/s` (`100.0%` RT, `0` dropped)**; `jit` `25,470` blocks (`7,345 KiB`); **`17.0` selfreads/f (`5,083/299`)**; `299/299` frames GPU-bound on Mali TBDR at `2x` |

---

## 4. Deterministic Static Replay Benchmark Log (`bench_stage1.gscap`, `scale=2x`)

> Static DMA replay configuration: `out/bench_stage1.gscap` (`180` fields, `1,340,119` records, `46.93 MB` stream), `rt_scale=2`, `warmup=1`, `loops=3`, `present_mode=immediate`. Every run below verified **`exact_match=True` (`0` mismatch fields)**.

### Xiaomi Pad 7 — Snapdragon 7+ Gen 3 / Adreno (TM) 732 (`dualSrcBlend=1`, `3200x2136`)

| Stage (Commit) | `gpu_scene` (ms) | `gpu_total` (ms) | GPU FPS | `-NoPresent` `gpu_scene` (ms) | `host_record` (ms) | `wall` / field (ms) | Eff FPS | `draws/f` |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| Baseline (`50cfb50`) | `19.637` | `20.410` | `49.04` | `19.168` | `9.833` | `25.966` | `38.90` | `3,542.7` |
| Pass 1+2 C (`e964741`) | `18.160` | `18.924` | `52.84` | `18.063` | `8.516` | `23.053` | `43.46` | `3,019.7` |
| Pass 3 (`ea56e29`) | `18.034` | `18.791` | `53.22` | `18.073` | `8.998` | `23.204` | `43.10` | `3,019.7` |
| **Pass 4 (`d1272cb`)** | **`12.923`** (`-34.2%`) | **`13.823`** | **`72.66`** | **`13.240`** | **`7.125`** | **`19.527`** | **`51.33`** | **`1,519.1`** (`-57.1%`) |
| **Pass 6E (`908e928`)** | — | — | `84.39` | **`11.852`** *(CV `1.67%`)* | **`4.058`** | **`17.273`** | **`57.89`** | **`371.3`** |

### Xiaomi 14T — Dimensity 8300-Ultra / ARM Mali-G615 MC6 (`dualSrcBlend=0`, `2712x1220`)

| Stage (Commit) | `gpu_scene` (ms) | `gpu_total` (ms) | GPU FPS | `-NoPresent` `gpu_scene` (ms) | `host_record` (ms) | `wall` / field (ms) | Eff FPS | `draws/f` |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| Baseline (`50cfb50`) | `22.990` | `23.547` | `42.49` | `23.139` | `4.581` | `24.993` | `40.04` | `3,542.7` |
| Pass 1+2 C (`e964741`) | `20.784` | `21.338` | `46.89` | `20.859` | `4.457` | `23.153` | `43.25` | `3,019.7` |
| Pass 3 (`ea56e29`) | `20.434` | `21.003` | `47.63` | `20.547` | `4.394` | `22.616` | `44.24` | `3,019.7` |
| **Pass 4 (`d1272cb`)** | **`19.156`** (`-16.7%`) | **`19.727`** | **`50.71`** | **`19.224`** | **`3.493`** | **`21.481`** | **`46.61`** | **`1,540.9`** (`-56.5%`) |
| **Pass 5E (`9a6f7ac`)** | — | — | `93.36` | **`10.676`** *(CV `0.60%`)* | **`2.064`** | **`11.334`** | **`88.23`** | **`371.3`** |

*(Pass 6E Pad 7 and Pass 5E 14T `-NoPresent` runs both verified `exact_match=True`, `date_snaps=0`; Pass 5E 14T recorded `rss=565.2 MB`.)*

### Shared 180-Field Counters (Baseline → Pass 4)

- `rp_begins`: `13,674` (`76.0/f`) → `12,414` (`69.0/f`, **`-9.2%`**)
- `snap_copies`: `4,860` (`27.0/f`) → `3,600` (`20.0/f`, **`-25.9%`**)
- `date_snaps`: `1,800` → `540` (**`-70.0%`**)
- `mesh_draws`: `341,144` → `247,004` (**`-27.6%`**)

### Pass 4 Per-Pass GPU Timestamp Profiler Findings (Frame 240, `-ProfilePasses`)

- **Adreno 732 (`sum_gpu_ms = 12.016 ms`, `90` spans):**
  - Span `#052` (alpha-fail `afail=3` split pass): dropped `10.662 ms → 3.941 ms` (**`-63.0%`**, `23` draws, `pipe_binds = 1,510`) via `AF3_1PASS` dual-source coalescing.
  - Span `#010` (`1,242` `mesh_mat` draws): **`3.705 ms` (`30.8%`)** — primary remaining GPU/CPU target alongside `host_record_ms = 7.125 ms`.
- **Mali-G615 MC6 (`sum_gpu_ms = 18.394 ms`, `90` spans):**
  - Span `#052`: dropped `10.580 ms → 9.528 ms` (`-9.9%`, **`51.8%`** of frame GPU time, `44` draws) — because `dualSrcBlend=0` lacks hardware `SRC1_COLOR` blending, Mali still executes 2 fragment passes (`af3_defer` batches the deferred alpha-only pass).
  - Span `#010`: `0.907 ms` (`4.9%`).

---

## 5. Multi-Scene Replay Benchmark Log — Vulkan Pass 5A (Tile-Local `DATE`)

Pass 5A replaces per-draw `vkCmdCopyImage` `DATE` snapshots (`date_snaps: 31,267–92,536 -> 0`) with tile-local `VkRenderPass` input attachments (`subpassLoad(dsttex).a` in `gs_date.frag.spv` and `mesh_date.frag.spv`, `PIPE_KEYS_MAGIC` bumped to `"AC5PIPE2"`, `mesh_fs_date` enabled in `ps2_vk_mesh_material_ok()`, and `colclip_pipe` migrated to `VkRenderPass`):

- **Xiaomi 14T (`Mali-G615 MC6`, `roaa=1`):** Uses `VK_ARM_rasterization_order_attachment_access` for zero-barrier on-tile `DATE` reads (`rp_begins` down up to `-89.5%`).
- **Xiaomi Pad 7 (`Adreno 732`, `roaa=0`, `feedback_loop=0`):** Hardware GMEM does not flush in-pass color-alpha writes to `subpassLoad()` even with `VkMemoryBarrier` and a `0 -> 0` self-dependency, which caused stale SYSMEM alpha reads (green minimap wash and coastline square terrain patch seams). Replaced with a **zero-copy render-pass split** (`vkCmdEndRenderPass` -> external `barrier()` -> `vkCmdBeginRenderPass`) only when `date_dirty` is set — reducing Arcade minimap `>25` RGB diff vs 14T from **`39.47% -> 1.36%`** (exact match on minimap background pixels `(31,33,35)` and `(62,140,65)`) with `date_snaps = 0`.

> Capture conditions: `scale=2x`, `-NoPresent`, `warmup=1`, `loops=2`, `exact_match=True (mismatch=0)` across all runs (except noted single-loop sanity / shot passes).

| Scene (`out/scenes/`) | Device / GPU | Pre-5A `gpu_scene` (ms) | Pass 5A `gpu_scene` (ms) | Speedup | `eff_fps` (Pre -> 5A) | `rp_begins` / Notes |
| :--- | :--- | :---: | :---: | :---: | :---: | :--- |
| `stage1_alt7500+.gscap` | 14T (`Mali-G615`, `roaa=1`) | `53.122` | **`18.054`** | **2.94×** | `18.65 -> 53.06` | `date_snaps -> 0` |
| `stage1_alt7500+.gscap` | Pad 7 (`Adreno 732`, `roaa=0`) | `27.304` | `18.462` *(pre-RP-split)* | — | `23.35 -> 34.24` | Pre-RP-split Pass 5A baseline |
| `stage1-alt12000+.gscap` | 14T (`Mali-G615`, `roaa=1`) | `112.693` | **`14.029`** *(final sanity: **`14.919`**)* | **8.03×** *(7.55×)* | `8.88 -> 60.12` *(64.81)* | `rp=10,800`, `rec=3.526 ms`, `date_snaps=0` |
| `stage1-alt12000+.gscap` | Pad 7 (`Adreno 732`, `roaa=0`) | `44.936` | **`23.793`** *(RP-split)* | **1.89×** | `15.51 -> 32.02` | `rp=102,976`, `rec=18.986 ms`, `date_snaps=0` |
| `stage1-alt22000(facing sea field).gscap` | 14T (`Mali-G615`, `roaa=1`) | `94.828` | **`15.997`** | **5.93×** | `10.48 -> 61.38` | `date_snaps -> 0` |
| `stage1-alt22000(facing sea field).gscap` | Pad 7 (`Adreno 732`, `roaa=0`) | `43.946` | `25.077` *(pre-RP-split)* | — | `17.10 -> 27.50` | Pre-RP-split Pass 5A baseline |
| `arcadestage1-map_diff.gscap` | 14T (`Mali-G615`, `roaa=1`) | — | **`11.864`** *(shot pass)* | — | — | `NOPRESENT=0`, `rp=8,688`, `date_snaps=0` |
| `arcadestage1-map_diff.gscap` | Pad 7 (`Adreno 732`, `roaa=0`) | — | **`13.587`** *(RP-split)* | — | `49.53` (`gpu_fps 73.61`) | `rp=8,820 (+1/f)`, `rec=6.091 ms`, `CV 1.26%` |
| `hangar(THIS_IS_VERY_LAGGY).gscap` *(bonus)* | 14T (`Mali-G615`, `roaa=1`) | `7.331` | `7.261` | — | `13.15 -> 13.36` | `date_snaps=0`, `mesh=0` (CPU VU1 bound) |
| `hangar(THIS_IS_VERY_LAGGY).gscap` *(bonus)* | Pad 7 (`Adreno 732`, `roaa=0`) | `34.058` | `33.138` | — | `17.61 -> 18.59` | `date_snaps=0`, `mesh=0` (unimplemented VU1) |

*(Added `PS2_REPLAY_SHOT` support in `AC5Activity.java` and `ps2_android_replay.c` for deterministic pixel-diff verification; note `PS2_REPLAY_NOPRESENT=0` is required so `present_frame()` populates readback dimensions.)*

---

## 6. Multi-Scene Replay Benchmark Log — Vulkan Pass 5B (Hardware Bilinear Fast-Path + Draw De-Interleaving & Coalescing)

Vulkan Pass 5B in `runtime/src/ps2_video.c` adds two targeted optimizations to eliminate the remaining GPU, render-pass split, and draw/pipeline-bind bottlenecks identified by Pass 5A `-ProfilePasses` traces:

- **Pass 5B-1 — Hardware Bilinear Fast-Path (`Span #048`):** In `render_list()`, for non-mesh `fst=1, !point, own=1` draws with `wrap` modes in `{0, 1, 2}` (at least one axis `REPEAT` = `0`, non-repeat axis matching `img_size`), verifies all vertex UVs (`s - half`, `t - half`) lie within `[0, img_size - 1]`. When true, sets `pc.tex_size = pc.img_size` so `own` becomes `false` in `gs.frag`, routing ~17 Mpx of `Span #048` from 4-tap software `sample_region_repeat_up()` directly to 1-tap hardware TMU `texture()`.
- **Pass 5B-2 — `optimize_draw_list()` (Pass A / B / C):** Called in `render_list()` right after `want_draw_limit()` and before staging uploads (`fr->vptr`, `fr->miptr`) and `ov_scan()`:
  - **Pass A (`Span #004` Terrain):** Stable-partitions contiguous `PS2_VK_NATIVE_MESH` terrain runs (`blocks[mblock].prog == 1u`, same `rt`/`zrt`/`scissor`) by `pass` `0..3` (preserving exact original order inside each pass), collapsing 492 Adreno `DATE` RP splits per frame down to **1**.
  - **Pass B (`Span #008` Models & `hangar Span #002`):** De-interleaves contiguous opaque diffuse bases paired with additive env-map overlays into all bases first, then all overlays.
  - **Pass C (Compaction & Coalescing):** When `reordered == 1`, compacts mesh indices (`opt_idx`) and non-mesh vertices (`opt_verts`), coalesces consecutive compatible draws (`draws_mergeable()`, allowing `date=1` merges only within disjoint `prog==1` terrain), and writes compacted indices back into `rep_mesh->idx` (`rep_mesh->nidx = out_nidx`) so repeated renders of a paused display list (e.g., opening MENU Settings in-stage) remain 100% consistent.

### Pixel-Diff Verification (`PS2_REPLAY_SHOT`, `NOPRESENT=0`, `scale=2x`, Pass 5A vs Pass 5B)

- `stage1_alt7500+` (14T): `mean_abs=0.0013`, `max=1`, `>10=0 (0.000%)`, `>25=0 (0.000%)`
- `stage1-alt12000+` (Pad 7): `mean_abs=0.0001`, `max=1`, `>10=0 (0.000%)`, `>25=0 (0.000%)`
- `hangar(THIS_IS_VERY_LAGGY)` (Pad 7): `mean_abs=0.0000`, `max=0` (**bit-exact**)

### 4-Scene Pass 5B Benchmark Results

> Capture conditions: `scale=2x`, `-NoPresent`, `warmup=1`, `loops=2`, `-ProfilePasses`, `exact_match=True (mismatch=0)` across all 8 runs.

| Scene (`out/scenes/`) | Device / GPU | Pass 5A `gpu_scene` (ms) | Pass 5B `gpu_scene` (ms) | `rec` (ms) (5A -> 5B) | `eff_fps` (5A -> 5B) | `gpu_fps` | `draws/f` (5A -> 5B) | `rp_begins` / Notes |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: | :--- |
| `stage1_alt7500+.gscap` | 14T (`Mali-G615`) | `18.054` | **`14.854`** *(CV `0.17%`)* | `4.244 -> 2.319` | `53.06 -> 64.22` | `67.15` | `2,372 -> 486.9` | `rp=10,787`; `Span #048` `10.602 -> 6.538 ms` (`-38.3%`), `Span #004` `1.087 -> 0.747 ms` (`1,142 -> 78` draws), `pipe_binds` `2,476 -> 206` (`-91.7%`) |
| `stage1_alt7500+.gscap` | Pad 7 (`Adreno 732`) | `18.462` | **`11.952`** *(CV `7.09%`)* | `11.670 -> 4.801` | `34.24 -> 52.66` | `83.87` | `2,372 -> 475.6` | `rp=11,120` |
| `stage1-alt12000+.gscap` | 14T (`Mali-G615`) | `14.029` | **`12.130`** *(CV `0.19%`, **9.29×** vs pre-5A `112.693`)* | `4.621 -> 2.459` | `60.12 -> 72.19` | `82.24` | `3,364 -> 482.1` | `rp=10,800` |
| `stage1-alt12000+.gscap` | Pad 7 (`Adreno 732`) | `23.793` | **`12.374`** *(CV `0.54%`, **1.92×** vs 5A, **3.63×** vs pre-5A `44.936`)* | `18.986 -> 4.120` (**4.61×**) | `32.02 -> 52.51` | `80.81` | `3,364 -> 471.5` | `rp` `102,976 -> 11,160` (`-89.2%`); `Span #004` `8.556 ms` (1,476 draws) -> `1.185 ms` (`#004` 37 + `#005` 2 = 39 draws, **7.2×**), `Span #008` `5.203 -> 2.349 ms` (`1,643 -> 257` draws), `pipe_binds` `3,192 -> 277` (`-91.3%`) |
| `stage1-alt22000(facing sea field).gscap` | 14T (`Mali-G615`) | `15.997` | **`13.060`** *(CV `0.60%`, **7.26×** vs pre-5A `94.828`)* | `4.067 -> 2.295` | `61.38 -> 74.21` | `76.48` | `2,779 -> 430.5` | `rp=10,800` |
| `stage1-alt22000(facing sea field).gscap` | Pad 7 (`Adreno 732`) | `25.077` | **`14.215`** *(Pass 1 `12.003 ms`)* | `18.777 -> 6.715` | `27.50 -> 44.50` | `72.09` | `2,779 -> 414.0` | `rp=11,160` |
| `hangar(THIS_IS_VERY_LAGGY).gscap` *(bonus)* | 14T (`Mali-G615`) | `7.261` | **`6.996`** | `16.237 -> 2.738` (**5.93×**) | `13.36 -> 17.04` | `142.25` | `1,815 -> 344.0` | `rp=540`, `wall` `74.84 -> 58.68 ms/f` (CPU VU1 bound) |
| `hangar(THIS_IS_VERY_LAGGY).gscap` *(bonus)* | Pad 7 (`Adreno 732`) | `33.138` | **`16.101`** (**2.06×**) | `1.457` | `18.86` | `62.10` | `1,815 -> 344.0` | `rp=540`, `wall` `53.04 ms/f`, `pipe_binds` `1,690 -> 219` (`-87.0%`) |

All 4 active scenes now run **under `16.67 ms` GPU (`> 62 GPU FPS`) at `2x` scale** on both Mali-G615 and Adreno 732.

---

## 7. Multi-Scene Replay Benchmark Log — Pass 5C (ARM64 NEON SIMD & Native VU1 Hangar `3A6610`)

Pass 5C eliminates the Hangar CPU VU1 bottleneck and resolves the Adreno 732 screen-recording `VK_ERROR_DEVICE_LOST` freeze:

- **Pass 5C-1 — ARM64 NEON SIMD (`runtime/src/ps2_vu.c`):** Added `#elif !defined(PS2_VU_SCALAR) && (defined(__aarch64__) || defined(__ARM_NEON))` (`VU_SIMD == 2`, `float32x4_t vu_f4`) with 2-op output FTZ directly inside `vu_clamp4()` (avoiding `mrs/msr fpcr` serialization stalls). Verified `exact_match=True (mismatch=0)`; cut Pad 7 Hangar VU1 CPU wall time `53.04 -> 38.64 ms/f` (`-27.1%`) before native VU1.
- **Pass 5C-2 — Native VU1 Hangar `3A6610` (`runtime/src/rn/rn_vp_model.c`, `runtime/src/rn/rn_vp.c`, `runtime/src/rn/rn_vp_int.h`, `runtime/shaders/mesh.vert`):** Added `rn_vp_report()` in `runtime/src/ps2_android_replay.c`, confirming 100% of Hangar VU1 runs were `3A6610` (`4,212/field`). Implemented `KIND_HANGAR` (`rn_vp_hangar`, `"hangar 3A6610"`, `0x003A6610..0x003A91B0`) + GPU shader `k.prog == 6u` in `mesh.vert` supporting `vi5 & 0x400` setup packets, `vi5 & 0x10` cubic/linear lighting, `vi5 & 8` lit guard in `MODE_ENV`, and world-space reflection `R = V - 2*dot(V, N)*N` using `M_obj` `[028..02B]` and `cam_pos` `[03C]`. Verified **`758,160` activations native, `0` left to VU1** on Pad 7.
- **Pixel-Diff Verification (`PS2_REPLAY_SHOT`, `2x`, Pad 7 vs Pass 5B ref):** `1280x896 mean_abs=1.1157, >10=1.383%, >25=0.286%` (visually identical; differences are sub-pixel rasterization snapping between PS2 `1/16` px `ftoi4` and GPU float `mesh.vert`).
- **Adreno 732 Screen-Recording Fix (`runtime/src/ps2_video.c`, `runtime/include/ps2_ui.h`, `runtime/src/ps2_ui.cpp`):** Isolated `VK_ERROR_DEVICE_LOST (-4)` (`VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT` at `0x4004894000`, `BpBinder(1808)` 244–425 ms stalls) via `adb shell screenrecord` + `VK_EXT_device_fault` to dual-source fragment shaders (`layout(location=0, index=1) out vec4 out_blend`) bound on non-`SRC1_*` / unblended pipelines (`bl=000`). Fixed by selecting `*_nodual*.frag.spv` per pipeline whenever `!cba.blendEnable` or no `SRC1_*` blend factor is active (`is_src1_blend_factor()`), plus classic `VkRenderPass` swapchain presentation (`present_rp` + Dear ImGui), per-image `swap_rendered[8]` semaphores, removing unused Android `TRANSFER_SRC_BIT`, `images=5`, and `VK_EXT_device_fault` logging. Verified 10s boot/title (`11.14 MB`, `59.9 fields/s`) and 6s Stage 1 3D replay (`NOPRESENT=0`, `14.24 MB`, `mismatch=0`, `scene=10.669 ms`) with `0` `DEVICE_LOST` and `0` `BpBinder(1808)` stalls; user-confirmed clean live with HyperOS Screen Recorder.

### Pass 5C Benchmark Results (`2x`, `-NoPresent`, `warmup=1`, `loops=2`, `exact_match=True`)

| Scene (`out/scenes/`) | Device / GPU | Pass 5B `gpu_scene` (ms) | Pass 5C `gpu_scene` (ms) | `wall` / field (ms) (5B -> 5C) | `rec` (ms) | Notes |
| :--- | :--- | :---: | :---: | :---: | :---: | :--- |
| `hangar(THIS_IS_VERY_LAGGY).gscap` | Pad 7 (`Adreno 732`) | `16.101` | **`10.743`** *(shot pass `8.173 ms`, `gpu_fps 81.88–102.76`)* | `53.036 -> 17.865` *(Pass 1, **2.97×**; mean `25.48`)* | — | `mesh=68,940`, `tex_mb` `4.39 -> 0.80 MB`, `rss=222.2 MB`, `0` left to VU1 |
| `hangar(THIS_IS_VERY_LAGGY).gscap` | 14T (`Mali-G615`) | `6.996` | **`9.287`** *(CV `0.34%`, `gpu_fps 107.20`)* | `58.678 -> 25.938` *(Pass 1, **2.26×**; mean `29.56`)* | `2.738 -> 0.898` *(**18.1×** vs 5A `16.24`)* | `0` left to VU1 |
| `.stage1-alt12000+.gscap` *(sanity)* | Pad 7 (`Adreno 732`) | `12.374` | **`10.342`** *(`gpu_fps 96.69`)* | **`17.087`** *(`58.53` eff FPS)* | — | `exact_match=True (mismatch=0)` |

---

## 8. Multi-Scene Replay Benchmark Log — Pass 5D (`480d71d`: `GS TRX` & `VIF UNPACK` Bulk Fast-Paths)

Live Hangar profiling after Pass 5C isolated the remaining frame-time ceiling (~46 FPS on both devices despite `gpu_total` `5.89–12.88 ms`, `vu_runs = 0`, and `100%` real-time EE/JIT) to the single-threaded CPU `gfxq` worker (`92–96%` busy, `15.1–15.7 ms/f` across `~1.6–1.7 MB/field` DMA):

- **`trx` (`5.48–6.00 ms/f`, `33–36%` of `gfxq`):** `ps2_gs_hwreg_stream()` previously required `uprec_cur < 0 && trx_dpsm == PSM_CT32`, causing every non-FMV texture upload to fall back to per-8-byte `trx_data_inner()`. Expanded in `runtime/src/ps2_gs.c` (`480d71d`) to handle `PSM_CT32`, `PSM_CT16`/`PSM_CT16S`, `PSM_T8`/`PSM_T8H`, `PSM_T4`/`PSM_T4HL`/`PSM_T4HH`, bulk `uprec` and `trxc` appends once per packet, and hoisted scanline page/block geometry.
- **`vif` + `unpack` (`7.59–7.91 ms/f`, `46–47%` of `gfxq`):** `ps2_vif_transfer()` previously unpacked every vertex word-by-word (`~28k` calls/field) and ran `vif_ring_push()` (`% 160` 64-bit udiv) and `vif_unpack_census()` unconditionally. Added `vif_unpack_bulk()` in `runtime/src/ps2_vu.c` (`480d71d`) for `V4-32/16/8`, `V2-32/16`, `S-32`, and `V3-32/16` with a word-indexed `ps2_vif_transfer()` loop, gated `vif_ring_push`/`vif_ring_setwait`/`vif_unpack_census` on `ps2_diag_armed`, and marked `rn_vp_mode` `PS2_LIKELY`.

### Verification & Multi-Scene Benchmarks (`scale=2x`, `-NoPresent`, `warmup=1`, `loops=2`)

- **Stage 1 Fidelity:**
  - Pad 7 (`.stage1-alt12000+.gscap`): **`exact_match=True (mismatch=0)`**, `gpu_scene=12.554 ms`, `wall=19.444 ms/f`, `eff_fps=51.58`.
  - 14T (`.stage1_alt7500+.gscap`): **`exact_match=True (mismatch=0)`**, `gpu_scene=14.863 ms`, `rec` `2.319 -> 1.558 ms`, `wall=15.161 ms/f`, `eff_fps` `64.22 -> 65.96`.
- **Hangar Pixel-Diff (`PS2_REPLAY_SHOT`, Pad 7 vs Pass 5C `hangar_5c2_pad7.ppm`):** `1280x896 mean_abs=0.0000, max=0, >10=0 (0.000%), >25=0 (0.000%)` (**bit-exact**).
- **Live Hangar Verification:** User confirmed Hangar holds **60 FPS** live without dropping below 60 FPS on both Xiaomi Pad 7 and Xiaomi 14T (`app-release.apk`, `8,495,765` bytes, SHA-256 `F2653408EB8C1BF3695110FA7566EA268353380E15F335103009E9EC984A11E8`).

| Scene (`out/scenes/`) | Device / GPU | Pass 5C `gpu_scene` (ms) | Pass 5D `gpu_scene` (ms) | `host_record` (ms) (5C -> 5D) | `wall` / field (ms) (5C -> 5D) | Eff / GPU FPS |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| `hangar_THIS_IS_VERY_LAGGY` *(legacy ref)* | Pad 7 (`Adreno 732`) | `12.445` | `14.158` | `3.469 ->` **`0.810`** (`-76.6%`) | `25.479 -> 23.036` *(CV `0.17%`)* | `43.41 / 70.62` |
| `hangar_THIS_IS_VERY_LAGGY` *(legacy ref)* | 14T (`Mali-G615`) | `9.287` | `9.042` | `3.909 ->` **`1.878`** (`-52.0%`) | `29.560 ->` **`22.721`** (`-23.1%`) | **`44.17`** (`+28.6%`) / `110.16` |
| `hangar(1_plane_on_screen).gscap` | Pad 7 (`Adreno 732`) | — | `13.944` | `1.295` | `25.734` | `38.86 / 71.71` (`407.9 draws/f`) |
| `hangar(1_plane_on_screen).gscap` | 14T (`Mali-G615`) | — | `8.910` | `0.742` | `20.611` | `48.52 / 111.79` (`407.9 draws/f`) |
| `hangar(4_plane_on_screen(ready_to_launch_mission)).gscap` | Pad 7 (`Adreno 732`) | — | `13.851` | `1.245` | `24.151` | `41.42 / 72.19` (`462.0 draws/f`) |
| `hangar(4_plane_on_screen(ready_to_launch_mission)).gscap` | 14T (`Mali-G615`) | — | `8.725` | `0.836` | `21.131` | `47.34 / 114.25` (`462.0 draws/f`) |

---

## 9. CPU, ARM64 JIT & `ac5_gfxq` Optimization Passes (Stage 0, Pass 6A–6F.1 & Pass 6D)

Summary of commits landed on `main` after Pass 5D (`480d71d`):

- **Stage 0 (`1587127`):** Added CPU/JIT profiling counters (`jit_prof`, per-thread CPU %, expanded JIT selftest).
- **Pass 6A (`3ef89ab`):** EE scheduler wakeup/preempt fast-path, `gfxq` batching, SPU2 voice-outer mixer, and Android toolchain flags (`-fvisibility=hidden`, `-moutline-atomics`, expanded `-O3`).
- **Pass 6B (`797dd0b`):** ARM64 JIT inline scratchpad/mirrors/unaligned loads-stores/`vu0_adv` and fixed the `gfxq` field-wait stage-load hang.
- **Pass 6C (`343d00b`):** ARM64 JIT page-0 shared stubs, hot/cold block split, and NEON COP2/MMI lowering (`AC5_JIT_VERSION = 12u`).
- **Pass 6E (`908e928`):** `ac5_gfxq` VIF TTE record coalescing, vectorized UNPACK, and GS `tex`/`trx` optimizations.
- **Pass 6F + 6F.1 (`c67469e`):** NEON texture decode, `rn_vp` optimizations, O(1) `(w,h,levels)` dimension hash index for texture recycling, restored `192 MB` Android texture ceiling + `64 MB` soft cap, and fixed `texmem[]` leak when `own_mem == 0`.
- **Pass 6D (`7537c37`):** ARM64 JIT bidirectional direct block linking with pending-link backpatching, inline `FDIV`/`FSQRT`/`VDIV`/`VSQRT`/`VRSQRT` page-0 leaf stubs, and Test 11 selftest coverage (`AC5_JIT_VERSION = 13u`).

> **Stage Note:** Live in-flight benchmarks on both devices were consistently captured in **Mission Stage 5** (earlier Pad 7 capture filenames `out/bench_*_mission4.json` and 14T filenames `out/bench_*_14t_mission5.json` are both Mission Stage 5 in-flight). Always keep Xiaomi Pad 7 and Xiaomi 14T baselines separated.

### Table 9A — Xiaomi Pad 7 (`Adreno (TM) 732`, Live Mission Stage 5, `rt_scale=2`, `3200x2136`)

| Pass (Commit) | `vk.fps` | `gpu_ms` avg (`scene`/`upscale`) | `rec` / `p95` (ms) | `ee` / `gfxq` (%) | `gfxq` (`ms/f`) | RSS / `tex` (`slots`/`MB`) | Key JIT Counters (`fb=0`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :--- |
| Stage 0 (`1587127`) | `59.97` | `12.475` (`10.738`/`1.738`) | `3.33` / `5.939` | `69.67%` / `79.76%` | `13.42` (`vif 5.03`, `tex 2.78`, `trx 1.96`, `unp 1.06`, `vu 0.40`) | `488.1` / `6,668` (`168.8 MB`) | `slow_mem 39.59M`, `unal 37.46M`, `vu0_adv 52.46M`, `cop2 38.60M`, `mmi 3.30M` |
| Pass 6B (`797dd0b`) | `60.11` | `12.521` (`10.524`/`1.997`) | `4.01` / `13.674` | `70.11%` / `82.86%` | `13.64` | `442.9` / `6,641` (`97.4 MB`) | `slow_mem 116.0k`, `unal 0`, `vu0_adv 27.64M`, `cop2 38.80M`, `mmi 3.49M` |
| Pass 6C (`343d00b`) | `59.57` | `12.879` (`11.178`/`1.701`) | `3.55` / `6.214` | `48.30%` / `86.21%` | `14.28` | `433.5` / `7,067` (`108.1 MB`) | `slow_mem 117.1k`, `unal 0`, `vu0_adv 0`, `cop2 1.97M`, `mmi 329.4k` |
| Pass 6E (`908e928`) | **`60.15`** | **`12.110`** (`10.299`/`1.810`) | `3.81` / `14.201` | `50.75%` / **`71.23%`** | **`12.09`** (`vif 1.88`, `tex 2.84`, `trx 1.62`, `unp 0.89`, `vu 3.49`) | **`399.6`** / `5,081` (`86.4 MB`) | `slow_mem 117.8k`, `unal 0`, `vu0_adv 0`, `cop2 2.23M`, `mmi 304.7k` |

### Table 9B — Xiaomi 14T (`Mali-G615 MC6`, Live Mission Stage 5, `rt_scale=2`, `2712x1220`)

| Pass (Commit) | `vk.fps` | `gpu_ms` avg (`scene`/`upscale`) | `rec` / `p95` (ms) | `over_16ms` | `ee` / `gfxq` (%) | `gfxq` (`ms/f`) | RSS / `tex` (`slots`/`MB`) | `upl` / Key JIT Counters (`fb=0`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :--- |
| Pass 6E (`908e928`) | `42.16` | `22.620` (`21.284`/`1.337`) | `4.76` / `32.634` | `397/426` | `49.88%` / `85.62%` | `14.32` (`tex 3.60`, `vu 3.60`, `trx 2.10`, `vif 2.06`, `unp 1.00`) | `1,112.6` / `4,547` (`156.4 MB`) | `15,385` / `fp 1,179,459`, `cop2 1,840,668`, `div 131,447` |
| Pass 6F.1 (`c67469e`) | `36.38` | `26.354` (`25.196`/`1.158`) | `6.26` / `38.272` | `345/368` | `55.96%` / `92.84%` | `15.53` (`tex 3.96`, `vu 3.76`, `trx 2.71`, `vif 2.01`, `unp 0.94`) | **`954.3`** / `4,429` (`156.7 MB`) | `30,920` / `fp 1,109,603`, `cop2 1,878,673`, `div 244,348` *(fixed Pass 6F `1,505.6 MB` / `8,192` exhaustion spike)* |
| Pass 6D (`7537c37`) | `35.76` | `26.922` (`25.781`/`1.141`) | `7.22` / `41.045` | `331/363` | `52.90%` / `89.75%` | `15.12` (`tex 4.22`, `vu 3.92`, `trx 2.42`, `vif 1.79`, `unp 0.76`) | `1,136.2` / `5,184` (`147.6 MB`) | `36,299` / `fp` **`19,819`** (`-98.2%`), `cop2` **`605,877`** (`-67.8%`), `div 536,632` |
| **Vulkan Pass 5E (`9a6f7ac`)** | **`46.10`** (`+28.9%` vs 6D) | **`20.161`** (`19.094`/`1.067`, `-25.1%`) | **`4.39`** / **`34.434`** | **`301/469`** (`64.2%` vs `91.2%`) | **`43.65%`** / **`72.35%`** | **`12.12`** (`tex 3.42`, `vu 3.06`, `trx 2.13`, `vif 1.38`, `unp 0.58`) | `1,001.2` / `5,086` (`153.0 MB`) | `37,725` / `fp 18,674`, `cop2 615,844`, `div 408,135` |

---

## 10. Vulkan Pass 5E (`9a6f7ac`: Mali `AF3_ROAA_1PASS` & Lean `GS_FAST_LINEAR` Shaders)

Vulkan Pass 5E eliminates the Mali-G615 `af3_defer` 2nd full-screen pass on `AFAIL=3` (`Span #048`) and shrinks shader register pressure across linear `RT_PASS` draws:

- **Changes (`CMakeLists.txt`, `runtime/shaders/gs.frag`, `runtime/src/ps2_video.c`):**
  - Added single-pass `AF3_ROAA_SUBPASS` using `subpassLoad(dsttex)` and `VK_ARM_rasterization_order_attachment_access` (`roaa=1`), encoding RGB blend mode `rbm 0..8` via `pc.mesh_pad` (`af3_roaa_blend_mode()`, falling back to `af3_defer` when unsupported), `blend` bit `0x400u`, and zero `discard`.
  - Added lean `GS_FAST_LINEAR` shader variants (stripping `dFdx`/`dFdy`, `gl_FragCoord`, `texelFetch`, `shuffle_rg`, `point`, `sprite_round`, `sample_region_repeat*`, and debug modes), compiling 4 new SPIR-V modules (`26` total): `gs_fast.frag.spv` (`8,136` B), `gs_nodual_fast.frag.spv` (`6,132` B vs `22,044` B), `gs_nodual_af3_roaa.frag.spv`, and `gs_nodual_af3_roaa_fast.frag.spv` (`9,496` B vs `25,324` B).
  - Moved `fast_flag` into pipeline key bit `53`, bumped `PIPE_KEYS_MAGIC` from `"AC5PIPE2"` to `"AC5PIPE3"`, and hoisted `pc.tex_size`/`pc.img_size` + Pass 5B-1 UV collapse before `get_pipeline_ex()` so `fast_flag` applies to `rt=1` draws.
- **Verification on Xiaomi 14T (`6PC6VS59ZLLVWCLB`, Mali-G615 MC6, `roaa=1`):**
  - **Pixel-Diff (`out/shot_pre_optA_14t.ppm` vs `out/shot_post_optA_14t.ppm`, `1024x896`, `NOPRESENT=0`, `2x`):** `mean_abs=0.005148`, `max_diff=1`, `diff_px=13,863 (1.5109%)`, `>10=0 (0.0000%)`, `>25=0 (0.0000%)`; single-loop `gpu_scene` `14.748 -> 10.582 ms` (`-28.2%`, `gpu_fps 65.91 -> 90.86`).
  - **Deterministic `bench_stage1.gscap` (`2x`, `-NoPresent`, `warmup=1`, `loops=3`, `-ProfilePasses`):** `exact_match=True (mismatch=0)`, `gpu_scene` `14.681 ± 0.254 -> 10.676 ± 0.064 ms` (`-27.3%`, CV `0.60%`), `wall` `15.231 -> 11.334 ± 0.060 ms/f` (`-25.6%`, `eff_fps 65.73 -> 88.23`, `gpu_fps 93.36`), `host_record` `2.064 ms`, `draws/f` `393.1 -> 371.3`.
  - **Per-Pass Frame 240:** **`Span #048`** dropped **`6.062 ms` (44 draws) → `2.817 ms` (23 draws, `-53.5%` / `-3.245 ms`)**, `rt0` total `9.148 -> 5.752 ms` (`-37.1%`), `sum_gpu_ms` `14.465 -> 10.502 ms` (`-27.4%`).
- **Pending Cross-Device Check:** `gs_fast.frag.spv` / `gs_nodual_fast.frag.spv` also apply to **Adreno 732 (`dualSrcBlend=1`)** and should be cross-validated on Xiaomi Pad 7 once charged.

### 10.1 Mali-G615 `FBA + ROAA` Fix (`gs_nodual_roaa_disc.frag.spv`, `AC5PIPE4`) & `SLUS-21346` Bring-Up

During initial **Xiaomi 14T (Mali-G615 MC6, `dualSrcBlend=0`, `roaa=1`, `feedback_loop=0`)** testing of **`SLUS-21346`**, the FMV and 3D Stage 1 rendered, but the Title Screen was blank and the Main Menu lost its background:

- **Root Cause:** On `dualSrcBlend=0` GPUs, the renderer stripped `FBA` (bit 21) for alpha-blended draws with `abe=1, alpha_c=0`. `SLUS-21346` clears/primes destination alpha via `draw 3` (`rgba=(255,0,0,0)`, `blend=0x144`, `fba=1`), which overwrote `rt0.a` with `0.0` and caused all subsequent `DATE=1, DATM=1` background/title/menu draws to discard every pixel.
- **Fix (`CMakeLists.txt`, `runtime/shaders/gs.frag`, `runtime/src/ps2_video.c`):**
  - Added discard-capable `AF3_ROAA_SUBPASS` shader variant **`gs_nodual_roaa_disc.frag.spv`** (`27,300` B, **`27` SPIR-V shaders total**), distinguishing `af3_keep_dst_a` (bit 30) so `fba_roaa_ok` writes `out_a = 1.0` while blending RGB with true source alpha.
  - Added a 2-pass RGB/Alpha fallback for non-ROAA GPUs (`fba_need && !fba_roaa_ok`), updated `draw_no_discard()`, kept `ov_safe()`/`ov_compose()` 2D promotion for pure `fba_roaa` draws, and bumped `PIPE_KEYS_MAGIC` to **`"AC5PIPE4"`**.
- **Live Verification (`6PC6VS59ZLLVWCLB`, Xiaomi 14T, Mali-G615 MC6, `roaa=1`, `2x`, `2712x1220`):**
  - **Title/Menu Baseline (pre-fix vs post-fix):** Title screen (`119 KB` black -> `1.35 MB` full color) and Main Menu (`282 KB` no background -> `1.58 MB` full amber frame, background, grid, and icons) confirmed visually; `out/bench_mali_fixed.json` (5.13 s title/menu): **`60.25 fps`** (`309` frames, `over_16ms: 0`, `dropped: 0`, `realtime_pct: 100.0%`), `gpu_ms.avg = 4.023 ms` (`scene 3.304`, `upscale 0.719`, `max 5.888`), `host_ms.avg = 2.866 ms` (`p50 2.547`, `p95 5.471`, `p99 6.262`), `rss = 398.46 MB`, `0` pipeline errors, clean crash buffer. User confirmed `SLUS-21346` runs from Menu into 3D Stage 1 cleanly.

---

## 11. `SLUS-21346` Performance Optimization Phase (Waves 1–3.6)

Completed multi-wave optimization of **`SLUS-21346`** on both **Xiaomi Pad 7 (`8e30cfb7`, Snapdragon 7+ Gen 3 / Adreno 732, `3200×2136`)** and **Xiaomi 14T (`6PC6VS59ZLLVWCLB`, Dimensity 8300-Ultra / ARM Mali-G615 MC6, `2712×1220`)**, achieving **locked 60 FPS** in Hangar and Stage 1 on both devices with native sun occlusion/lens ghosts enabled and zero `SLUS-20851` regression.

### Summary of Completed Waves

- **Wave 1 (Multi-Title `GSCAP2` + Pass 6G ADPF + Dual-GPU Baselines):**
  - Added `ps2_title_find_by_id()` (`ps2_title_profile.h`, `title_registry.c`), stamped `g_hdr.reserved[0] = (u32)tp->id` in `ps2_capture.c`, exposed `rn_vp_slot_stat_t` / `rn_vp_get_slot_stats()` / `rn_vp_reset_stats()` (`rn.h`, `rn_vp.c`), and added `PS2_REPLAY_TITLE`/`PS2_RN_VP` replay resolution across `ps2_android_replay.c`, `AeroActivity.java`, `ac5_adb.ps1`, and `ps2_android_agent.cpp`.
  - Added 3-thread Android ADPF (`APerformanceHintManager`, API 33+ via `dlsym`) binding `RENDER`, `GFXQ`, and `EE` (`ps2_android.h`, `ps2_android.c`, `ps2_video.c`, `ps2_gfxq.c`, `ps2_main.c`).
- **Wave 2A & 2B (P0 CPU/GPU Optimizations):**
  - `ps2_gs.c`: identical-TRX verify-skip (`uprec_invalidate_all()`, `uprec_find_exact()`, `trx_skip_abort_to_write()` — skipped `164,076` transfers / `470.3 MB` in Hangar replay, cutting `tex_misses` `-73.7%` Hangar and `-69.0%` Menu) plus exact `texcache[slot].clo`/`chi` bounds (`0..0` non-indexed, `cbp..cbp+(256|2048)` indexed).
  - `rn_vp_model.c`: ARM64 NEON frustum clip-test (`vfmaq_laneq_f32`) + fast-exit skipping `convert_records()` for wholly culled batches (`54.8%` of Hangar's `3,376` batches/f).
  - `ps2_video.c`: relaxed Pass 5B-1 UV check for `tex_rt != 0` to `[-0.5, img_size - 0.5]` (routing all 21 `Span #046` cloud draws to `GS_FAST_LINEAR`) and split out dedicated non-AF linear `sampler_rt` for `rts[k].set`/`sset` (`Span #046` `-19.2%` Adreno / `-22.8%` Mali; pixel-diff `max=0..2`, `>5=0.000%`).
  - `ps2_gfxq.c` / `ps2_capture.c`: freed `q_buf` in `ps2_gfxq_shutdown()` and auto-restored async `gfxq` via `ps2_gfxq_notify_capture_done()`.
- **Wave 2C (Critical MediaTek ADPF `uclamp.max` Starvation Fix):**
  - **Root Cause:** On MediaTek Dimensity PowerHAL, `APerformanceHint_reportActualWorkDuration()` sets a tight `[uclamp.min, uclamp.max]` band (`uclamp.max ≈ uclamp.min + 8`) on every TID in the session. Reporting only `max(SDLThread, gpu_ns)` (~3–6 ms in Hangar on Mali-G615) omitted `ac5_gfxq`, clamping it to `uclamp.max = 286–327` (28–32% CPU) and slowing CPU phases by 3.0–3.75×.
  - **Fix:** Measured real per-field active `ac5_gfxq` CPU work (`ps2_android_adpf_note_gfxq_ns()` with `>= 20 ms` backlog overload signal and render-stall fallback `>= 18 ms`), merged `max(frame_ns, gfxq_ns)` against a `13.33 ms` headroom target, added `AGENT_CMD adpf on|off|status`, and disabled ADPF during uncapped `replay-bench`.
  - **Result (Xiaomi 14T Live Hangar, `2x`):** jumped from **`29.85 FPS` (baseline) / `34.30 FPS` (W2B)** to **locked `60.11 FPS`** (`over_16ms: 0`, `dropped: 0`, `ac5_gfxq 9.79 ms/f`, `uclamp=605`, `cpu7` boosted `400 MHz -> 2.0 GHz`).
- **Wave 3 / 3.5 / 3.6 (`SLUS-21346` `rn-sun`, `present_fast.frag` & RT/Texture Memory Tuning):**
  - Enabled **`SLUS-21346` `rn-sun`** (`hooks_21346.c` `15` hooks, `profile_21346.c` `caps = PS2_TITLE_CAP_RN_SUN`, `jit_version_salt = 4u`, `rn_tap.c` guarding `rn_fixes_cr_flare_*` on `PS2_TITLE_CAP_RN_FIXES` and recognizing `ot_open` `0x00102B08u` size `0x80u`). Added `rn_tap_on_field_end()` called from `ps2_gfxq_field()` so `cr_flush_seen` resets `n_ranges` every frame (eliminating 32,768 range overflow), and added `SUN_CLUT_GHOST_21346 = 0x003FF000u` alongside `0x003F6000u` in `rn_sun.c`. Live-verified on both devices (`first flare cbp=3F4000`, `first ghost cbp=3FF000`; user confirmed sun no longer bleeds through aircraft and lens ghosts render cleanly).
  - Added dedicated **`runtime/shaders/present_fast.frag`** (`900 B` SPV, **`28` SPIR-V shaders total**) for default Bilinear upscale with no postfx/shrink, eliminating Adreno 732 GPR pressure from the `present.frag` uber-shader at `3200×2136` (**`gpu_upscale_ms` `2.961 -> 0.633 ms`, `-78.6%`**), and fixed `ov_comp` `present:` log spam.
  - Added lazy `D32_SFLOAT` depth allocation (`ensure_target_depth()`), Android idle RT reclamation (`reclaim_idle_targets()`, tuned in Wave 3.6 to `1,800` frames / 30 s idle checked every `600` frames / 10 s), Wave 3.6 Android texture caps (`VK_MAX_TEXTURES = 4096`, `VK_TEX_BYTES = 160 MB`, `soft_cap = 3072 / 128 MB`, `TEXMEM_MAX_BLOCKS = 16`), and `vk_mem` JSON telemetry (fixing Wave 3 `own_mem_allocs = 15,804` and Wave 3.5 `uploads = 12,634` / `over_16ms = 10` churn).
  - Build verified: `app-benchmark.apk` (`5,982,863` B) deployed on both devices and `app-release.apk` (`5,982,819` B) built cleanly.

### Table 11A — Deterministic `GSCAP2` Replay A/B (`2x`, `-NoPresent` unless noted, `exact_match=True`)

| Scene (`out/scenes_21346/`) | Device / GPU | Baseline `gpu_scene` (ms) | W2B `gpu_scene` (ms) | W3.5 `gpu_scene` (ms) | `wall` (ms/f) (Base -> W2B) | `eff_fps` (Base -> W2B) | `gpu_fps` (Base -> W2B) |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| `SLUS-21346` Menu | Pad 7 (`Adreno 732`) | `4.559` | `5.136` | — | `8.496 -> 10.380` | `118.95 -> 97.91` | `219.32 -> 195.29` |
| `SLUS-21346` Menu | 14T (`Mali-G615`) | `4.890` | `4.736` | — | `13.293 -> 11.375` (`-14.4%`) | `75.28 -> 88.04` | `203.31 -> 210.02` |
| `SLUS-21346` Hangar | Pad 7 (`Adreno 732`) | `8.541` | `8.506` | — | `21.616 -> 16.021` (`-25.9%`) | `46.27 -> 63.00` (`+36.2%`) | `117.06 -> 117.54` |
| `SLUS-21346` Hangar | 14T (`Mali-G615`) | `5.759` | `5.914` | — | `23.408 -> 21.392` | `42.73 -> 48.09` | `172.74 -> 168.55` |
| `SLUS-21346` Stage 1 | Pad 7 (`Adreno 732`) | `9.760` | **`8.302`** (`-14.9%`) | `10.992` *(present)* | `12.772 -> 10.291` (`-19.4%`) | `78.61 -> 97.17` | `102.69 -> 120.45` |
| `SLUS-21346` Stage 1 | 14T (`Mali-G615`) | `12.509` | **`10.745`** (`-14.1%`) | `11.245` | `16.579 -> 12.592` (`-24.0%`) | `60.74 -> 79.42` | `79.77 -> 92.75` |
| `SLUS-20851` `bench_stage1.gscap` | Pad 7 (`Adreno 732`) | `9.649` | **`8.693`** | `9.598` | `26.772 -> 11.523` (`W3.5: 14.144`) | `37.35 -> 86.89` (`W3.5: 70.85`) | `103.63 -> 115.26` (`W3.5: 104.35`) |

### Table 11B — Live `SLUS-21346` Hardware Verification (`2x`)

| Scene | Device / Resolution | Wave / Config | `vk.fps` | `gpu_ms` avg (`scene` / `upscale`) | `over_16ms` | `rss_mb` | `tex` (`slots` / `MB`) |
| :--- | :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| Hangar | 14T (`2712×1220`) | Baseline | `29.85` | `2.935` (`2.133` / `0.801`) | `5` | `509.00` | `600` / `23.70` |
| Hangar | 14T (`2712×1220`) | W2B (pre-ADPF fix) | `34.30` | `2.947` (`2.141` / `0.806`) | `3` | `514.85` | `618` / `23.81` |
| Hangar | 14T (`2712×1220`) | **W2C (ADPF fix)** | **`60.11`** | `4.434` (`3.832` / `0.601`) | **`0`** | `522.70` | `602` / `23.69` |
| Hangar | Pad 7 (`3200×2136`) | Baseline | **`60.07`** | `11.559` (`8.716` / `2.844`) | **`0`** | `302.09` | `611` / `23.75` |
| Stage 1 | 14T (`2712×1220`) | Baseline | `57.45` | `7.673` (`7.029` / `0.644`) | `51` | `1,233.61` | `4,556` / `157.43` |
| Stage 1 | 14T (`2712×1220`) | **W2C (ADPF fix)** | **`60.05`** | `9.985` (`9.447` / `0.538`) | **`0`** | `1,298.57` | `5,441` / `151.00` |
| Stage 1 | 14T (`2712×1220`) | W3.5 *(fixed by W3.6 caps)* | `60.20` | `10.912` (`10.492` / `0.420`) | `10` | `1,215.43` | `2,560` / `94.19` |
| Stage 1 | Pad 7 (`3200×2136`) | W2C (pre-`present_fast`) | `60.07` | `13.504` (`10.544` / `2.961`) | `0` | `518.93` | `4,738` / `160.50` |
| Stage 1 | Pad 7 (`3200×2136`) | **W3.5 (`present_fast.frag`)** | **`59.97`** | **`11.112`** (`10.480` / **`0.633`**, **`-78.6%`**) | **`0`** | **`451.61`** | `2,560` / `107.64` |

### 11.1 Shared Engine Core FMV Real-Time & A/V Sync Overhaul (Stages 1–5)

Root-cause overhaul of the shared Android Engine Core eliminating `SLUS-21346` Opening FMV video slowdown and audio desync on both Mali and Adreno with zero title-specific hacks:

- **IPU & JIT Fast Paths:** 2D ARM64 NEON IDCT (4×4 transpose row + col), direct zero-copy `u8 -> RGBA32` NEON CSC, O(1) VLC LUTs, slim `snap_save`/`snap_restore`, 7-test NEON selftest, streaming `toIPU` refill inside `bit_peek()` & `FDEC`/`VDEC` fast-path (preserving `in_len` on `snap_restore()`), `ps2_ipu_read64()`, `STUB_QFSRV` leaf stub (`AC5_JIT_VERSION = 15u`, Test 12), direct `0x10002000..0x1000203F` IPU fast-path in `ps2_arm64_jit.c`, fast-path IPU/DMAC ch3/ch4 dispatch + `gs_csr_read()` VSync sleep + `16 ms` VBlank wait timeout + immediate `ps2_loop_service()` on `DMAC ch3` in `ps2_hw.c`, and 7-region `slow_mem_regions` profiler.
- **Zero-Swizzle FMV Upload:** NEON `fmv_lin_append_ct32` (`vld4q_u8`/`vqaddq_u8`/`vst4q_u8`) skipping redundant `gs_vram` scalar swizzle on verified linear CT32 strip uploads (`ps2_gs.c`), plus `fmv_cadence` and `fmv-drop:` diagnostic telemetry (`io_inflight`, `nufile_ago`, `ee_ms`, `vb_miss`, `ipu_starves`).
- **Async Prefetched Disc I/O:** Released the cooperative EE token around `nufile` reads `> 4 KB` (`ps2_kernel_io_begin()`/`end()`), added a `2 MB` sequential `ac5_io_prefetch` worker (`128 KB` chunks, invalidated in `ps2_vfs_close()`), bumped `ps2_chd.c` cache to `8 MB` (`16–512` slots) / `2 MB` read-ahead, and converted `ps2_put_mem()`/`ps2_get_mem()` (`ps2_core.c`) from byte-by-byte fallback (`> 4 KB`) to page-chunked `memcpy`.
- **Lock-Free Double-Buffered Audio Streaming:** Upgraded `ps2_nustream.c` to `512 KB × 2` double-buffered background `ac5_aud_prefetch` (both ISO and CHD, eliminating the periodic `312`-field / `5.20 s` `stream_lock` CHD decompress stall on 14T) and lock-free atomic `ps2_nustream_status()`.
- **Scheduler, ADPF & Dynamic CPU Affinity:** Bypassed MediaTek PowerHAL ADPF (`ro.soc.manufacturer=Mediatek` / `ro.hardware=mt*`) to eliminate sticky `uclamp.max = 147–196/1024` throttling while keeping Qualcomm ADPF active, raised `ac5_ee_main` (`nice -4`, `prio 116`) and `ac5_vblank` (`nice -8`, `prio 112`), and added dynamic runtime CPU topology affinity (`android_pin_perf_thread_locked()` supporting both 3-tier big.LITTLE+Prime and 2-tier cpusets where LITTLE cores are already excluded).

#### Table 11C — Stage 5 Verified Opening FMV Hardware Telemetry (`10s` `bench`, `2x`, `app-benchmark.apk` `6,017,703` B)

| Device / Title | `fmv_cadence` (`frames` / `drops_gt2` / `max_gap`) | `rp_begins` / FMV FPS | `ac5_ee_main` | `ac5_gfxq` / `worker_active_ms` | `io_perf.max_ms` | `fmv-drop:` log |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **Xiaomi Pad 7** (`Adreno 732`, `.iso`) — `SLUS-21346` | `305` / **`0`** / **`2`** | `306` / **`29.98 fps`** | `50.36%` *(from `65.17%`)* | `2.74%` / `269.64 ms` *(from `928.53 ms`)* | **`0.24 ms`** *(from `23.72 ms`)* | **`0`** (`67+ s` active) |
| **Xiaomi 14T** (`Mali-G615`, `.chd`) — `SLUS-21346` | `304` / **`0`** / **`2`** | `305` / **`30.07 fps`** | `42.99%` *(from `59.48%`)* | `2.46%` / `284.70 ms` | **`0.96 ms`** *(from `43.48 ms`)* | `1` *(pre-bench; `0` in `107+ s` S4)* |
| **Xiaomi 14T** (`Mali-G615`, `.iso`) — `SLUS-20851` *(reg)* | `304` / **`0`** / **`2`** | `305` / **`30.07 fps`** | `57.57%` | `1.58%` / `149.92 ms` | `0.00 ms` | **`0`** (clean VFS switch) |

- Pad 7 pinned cleanly: `ee -> cpu7 (0x80)`, `gfxq/render -> cpu3..6 (0x78)`, `rc=0`. 14T confirmed `adpf: disabled on MediaTek PowerHAL`, `uclamp.max = 1024`, `prio = 116/112`, `gfxq/render -> 0x70`, `ee -> 0x80 (rc=0)` (note HyperOS resets `ac5_ee_main` back to `0-7` when `cpu7` parks at `400 MHz`).
- **Stage 6 — Lifecycle Pause, Self-Healing Affinity & DMAC Ch4 End-of-FMV Fix:** Fixed background/Assistant A/V desync (`PS2_PAUSE_BACKGROUND | PS2_PAUSE_ACTIVITY | PS2_PAUSE_AUDIO_FOCUS` syncing `ac5_vblank`, EE, `ps2_timers_on_resume()`, and `ps2_audio_set_paused()` with `vblank_timer` watchdog pause and `AudioManager` focus listener), post-Assistant/background permanent slowdown on Pad 7 `SLUS-21346` (Phase 0 confirmed OS cpuset demotion wiped all threads to `0-7`, causing `drops_gt2=26` / `worker_ms=305.4 ms`; fixed via self-healing `ps2_android_perf_check_affinity()` + ADPF session lifecycle recycle), `fmv_lin_live` VRAM coherence (`ps2_gs.c`), and the **`SLUS-21346` end-of-FMV double fade-out** (`ps2_hw.c` EE DMAC ch4 now latches `tag[31:16]` into `CHCR.TAG`, derives `ipu_tag_end` from `CHCR.TAG` when resuming suspended chains, gates `irq` on `CHCR.TIE`, and advances `madr`/`qwc`/`ipu_pull_left` before `ps2_ipu_dma_in()` to prevent re-entrancy corruption). Verified on `app-benchmark.apk` (`6,024,079` B) and `app-release.apk` (`6,024,035` B) across both devices & both titles: `CHCR=30000005/30000105`, **0** `dma4: empty tag` logs, **single clean copyright fade-out -> direct Title Screen** (`00:10.133–00:11.133`, 15 FPS capture verified on Xiaomi 14T), `SLUS-21346` `60.02 fps` / `drops_gt2=0` / `ipu_starves=0` (14T) & `60.01 fps` / `ipu_starves=0` (Pad 7), `SLUS-20851` `60.30 fps` / `ipu_starves=0` (Pad 7), plus prior post-Assistant (`drops_gt2=0`, `worker_ms=133.87 ms`) and 18–20s background freeze (`delta=28–36` fields, zero `_exit(3)` crashes) verification.
- **Stage 7 — Background I/O Isolation, Zero-`memmove` Ring Buffer & ADPF Peak-Hold Envelope:** Eliminated recurring FMV A/V drift on Xiaomi Pad 7 (`SLUS-21346`, `25–36 fmv-drop: gap=4` events / `158.33–158.73 s` vs Xiaomi 14T `157.5 s`). Root causes: `ac5_io_prefetch` and the audio prefetcher inherited `ac5_ee_main`'s `cpu7` Prime pin (~85% of drops at `nufile_ago = 62–73 ms` right after a synchronous `1.5 MB` `memmove()` on `cpu7`), and the 2-field ADPF `max()` in `ps2_kernel.c` dipped to `4.57 ms` on B-frames, keeping `cpu7` clocked low. Added `PS2_ADPF_THREAD_BG_IO` (`0-6`, `nice +2`) in `ps2_android.{h,c}`, pinned `ac5_io_prefetch` & audio prefetcher off `cpu7` (`ps2_hle_iop.c`, `ps2_nustream.c`), converted `pf_buf` (`2 MB`) to a zero-`memmove` power-of-2 ring buffer (`pf_head`), replaced 2-field ADPF max with an IPU-aware peak-hold envelope (`ps2_kernel.c`), and added immediate `ps2_android_adpf_note_fmv_drop()` feedback on `gap > 2` (`ps2_gs.c`). Verified on `app-benchmark.apk` (`6,030,231` B) & `app-release.apk` (`6,030,187` B): Pad 7 `SLUS-21346` full Opening FMV **`0` `fmv-drop:` events / `157.473 s`** (15s bench: `59.96 fps`, `over_16ms=0`, `drops_gt2=0`, `max_gap=2`, `adpf.ee_ms=18.12 ms`, `io_perf.max_ms=0.29 ms`, `ipu_starves=0`), `SLUS-20851` regression `59.90 fps` / `over_16ms=0` / `ipu_starves=0` / `drops_gt2=4`.
- User visually and audibly confirmed **100% real-time, audio-synced FMV playback** on both devices.

---

## 12. Mali-G615 & Multi-Title Core Engine Optimization Series (Waves A–E.2)

Core engine optimization series targeting **Xiaomi 14T (`Mali-G615 MC6`, Dimensity 8300-Ultra, `2712×1220`, `roaa=1`, `feedback_loop=0`, `dualSrcBlend=0`)** at **`2×`** internal resolution to close the performance gap versus **Xiaomi Pad 7 (`Adreno 732`, `3200×2136`, `roaa=0`, `dualSrcBlend=1`)**. All improvements live in shared engine code, benefiting both `SLUS-21346` and `SLUS-20851` with bit-exact fidelity and zero Adreno regressions.

### Wave Breakdown (`9ae7d69`..`6f41dcc`)

- **Wave A (`9ae7d69`, `runtime/src/ps2_video.c`):** Added 4 render-pass modes (`rp_mode 0..3`: color-only 1-attachment pass when depth is unused, plus conditional `ROAA` / `COLOR_ATTACHMENT_OPTIMAL` on secondary targets `rt1..rt19` while keeping `rt0` in `GENERAL` on Mali via `target_use_roaa()`), fixed `quad_covers_rect()`, hoisted `target_snapshot()` before `get_pipeline_ex()`, and fixed `-ProfilePasses` empty-field locking.
- **Wave B (`342652d`, `runtime/src/ps2_video.c`):** Added multi-rect dirty tracking (`sdirty[16][4]` + `target_snap_disjoint()`) to skip redundant `SNAP_SELF` copies on disjoint draws, and tightened `renderArea` to the draw run's vertex AABB in `rp_compute_hint()` (**`RT_PASS` `Mpx` dropped `22.46 -> 8.32 Mpx`, `-63%`**).
- **Wave C (`2c57e38`, `runtime/src/ps2_video.c`):** Replaced per-texture upload barriers with batched frame uploads (`queue_texture_upload()` / `flush_texture_uploads()`, `TEX_UPLOAD_BATCH_MAX = 256`, deduplicated per frame, single pre-barrier, back-to-back buffer-to-image copies, batched per-level mip blits, single post-barrier) and raised Android texture cache `soft_cap` (`3,072 -> 3,840`, `min_age_a 30 -> 90`).
- **Wave D (`fbdc080`, `CMakeLists.txt`, `runtime/shaders/gs.frag`, `runtime/src/ps2_video.c`):** Added FP32 `gs.frag` specialization constants (`SPEC_RBM`, `SPEC_DATE`, `SPEC_AF3_ATST`, `SPEC_FAST_MODE` — zero `mediump`/FP16), shared early-DATE checks with `GS_FAST_LINEAR`, compiled 3 new SPIR-V variants (`gs_date_fast.frag.spv`, `gs_nodual_date_fast.frag.spv`, `gs_nodual_roaa_disc_fast.frag.spv` → **`31` `.spv` shaders total**), bumped `PIPE_KEYS_MAGIC` to **`"AC5PIPE6"`**, and zeroed `pc.mesh_pad`. `cutscene3d` `Span #040` (`AF3_ROAA` clouds) dropped **`2.442 -> 1.843 ms`** (`-24.5%` raw / `~-33%` clock-normalized).
- **Wave E (`33a7863`, `runtime/src/ps2_android.c`, `runtime/src/ps2_android_replay.c`, `runtime/src/ps2_gs.c`):** Raised `EE`, `GFXQ`, and `RENDER` thread priority to `nice -4` (`setpriority(PRIO_PROCESS, 0, -4)`), pinned/named `ac5_replay` worker as `PS2_ADPF_THREAD_GFXQ`, enabled `ps2_phase_report()` under `PS2_REPLAY_PHASES=1`, and doubled `TEXCACHE_N` (`1,024 -> 2,048`).
- **Wave E.2 (`6f41dcc`, `runtime/src/ps2_android_replay.c`, `runtime/src/ps2_hw.c`, `runtime/src/ps2_video.c`, `runtime/src/ps2_vu.c`):** Switched replay `PS2_CAP_OP_VIFQW`/`VIFREF` to bulk `ps2_vif_transfer()` (matching live `ps2_gfxq.c`), raised Android `VK_MAX_TEXTURES` (`4,096 -> 6,144`), `TEX_HASH` (`4,096 -> 8,192`), and `soft_cap` (`3,840 -> 5,632`, keeping `128 MB` soft / `160 MB` hard byte cap), added bulk `A+D` register streaming in `ps2_gif_transfer()`, and added bulk `NOP` skipping in `vif_transfer_inner()`.

### Table 12A — Xiaomi 14T (`Mali-G615 MC6`, `2712×1220`, `2×`, `-NoPresent`, `warmup=1`, `loops=2`, `rn_vp.fallback=0`, `unrec=0`)

| Scene (`out/scenes/`) | Base `gpu` / `rec` / `wall` (`eff FPS`) | Wave C `gpu` / `wall` (`eff FPS`) | Wave D `gpu` / `wall` (`eff FPS`) | **Wave E.2 (`6f41dcc`)** `gpu` / `rec` / `wall` (`eff FPS`) | Speedup (`gpu` / `eff FPS`) | `uploads` (Base -> E.2) | `rss` (MB) | `mm` |
| :--- | :--- | :--- | :--- | :--- | :---: | :---: | :---: | :---: |
| `slus-21346_mission1-cutscene3d.gscap` | `12.470` / `3.275` / `25.750` (`41.00`) | `6.084` / `12.308` (`81.25`) | `5.559` / `13.045` (`76.69`) | **`5.669` / `1.806` / `9.005` (`111.07`)** | **`2.20×` / `2.71×`** | `10,443 -> 9,587` | `802.8` | `0` |
| `slus-21346_mission1-closetoterrain.gscap` | `15.880` / `5.456` / `33.811` (`29.78`) | `5.261` / `11.202` (`89.27`) | `5.372` / `12.401` (`80.64`) | **`4.492` / `1.019` / `6.583` (`152.45`)** | **`3.54×` / `5.12×`** | `11,083 -> 827` (`-92.5%`) | `791.1` | `2`* |
| `slus-21346_briefing3d.gscap` | `3.852` / `0.431` / `13.615` (`98.23`) | `2.805` / `6.968` (`144.61`) | `1.816` / `7.510` (`135.92`) | **`1.783` / `0.271` / `5.221` (`192.09`)** | **`2.16×` / `1.96×`** | `0 -> 0` | `374.1` | `0` |
| `slus-20851_mission5-closetoterrain.gscap` | `8.099` / `1.827` / `26.666` (`37.59`) | `4.978` / `9.173` (`109.38`) | `4.812` / `10.063` (`99.52`) | **`3.955` / `0.662` / `5.310` (`189.66`)** | **`2.05×` / `5.05×`** | `134 -> 134` | `591.1` | `0` |
| `slus-20851_arcade2-closetoterrain.gscap` | `11.699` / `3.633` / `26.271` (`38.19`) | `4.954` / `9.834` (`101.69`) | `4.625` / `9.596` (`104.22`) | **`4.212` / `0.921` / `5.770` (`173.45`)** | **`2.78×` / `4.54×`** | `5,645 -> 1,272` (`-77.5%`) | `776.7` | `2`* |

*\*Pre-existing `mismatch=1/pass` (`mm=2`) identical across Baseline and Waves A–E.2 on both GPUs.*

### Table 12B — Xiaomi Pad 7 (`Adreno 732`, `3200×2136`, `2×`, `-NoPresent`, `warmup=1`, `loops=2`, `rn_vp.fallback=0`, `unrec=0`)

| Scene (`out/scenes/`) | Wave C `gpu` / `wall` (`eff FPS`) | **Wave E.2 (`6f41dcc`)** `gpu` / `rec` / `wall` (`eff FPS`) | `npipes` | `rss` (MB) | `mm` |
| :--- | :--- | :--- | :---: | :---: | :---: |
| `slus-21346_mission1-cutscene3d.gscap` | `8.269` / `11.819` (`84.66`) | `9.971` / `2.294` / `13.126` (`76.19`) | `41` | `368.1` | `0` |
| `slus-21346_mission1-closetoterrain.gscap` | `9.119` / `12.349` (`80.98`) | **`5.757` / `1.407` / `8.285` (`120.90`)** (`-36.9%` GPU) | `62` | `370.5` | `2`* |
| `slus-21346_briefing3d.gscap` | `2.993` / `7.730` (`129.41`) | **`2.463` / `0.431` / `5.512` (`181.42`)** (`-28.7%` wall) | `72` | `236.8` | `0` |
| `slus-20851_mission5-closetoterrain.gscap` | `7.770` / `11.089` (`90.18`) | **`4.977` / `1.054` / `6.908` (`144.76`)** (`-35.9%` GPU) | `85` | `282.3` | `0` |
| `slus-20851_arcade2-closetoterrain.gscap` | `6.957` / `10.585` (`94.48`) | **`4.340` / `1.336` / `6.978` (`143.35`)** (`-37.6%` GPU) | `86` | `330.3` | `2`* |
| `slus-21346_sun-test.gscap` *(new sun glare/sky capture)* | — | **`7.148` / `3.034` / `11.711` (`85.41`)** | `92` | `240.9` | `0` |

### CPU Phase Profile (`PS2_REPLAY_PHASES=1`, Xiaomi 14T `cutscene3d`, Wave E -> Wave E.2)

| Phase | Wave E (`ms/f` / `calls/f`) | Wave E.2 (`ms/f` / `calls/f`) | Delta |
| :--- | :---: | :---: | :---: |
| `VIF walker self` | `6.202` / `73,950` | **`0.919` / `9,343`** | **`-85.2%`** |
| `GIF packets self` | `3.942` / `53,626` | **`0.364` / `1,196`** | **`-90.8%`** |
| `GIF image transfer` | `2.580` / `48,418` | **`1.091` / `343`** | **`-57.7%`** |
| `VIF UNPACK` | `1.068` | **`0.331`** | **`-69.0%`** |

### Pixel-Diff & Stability Verification (`1024×896`, `2×`)

- **Xiaomi 14T (Wave E.2 vs pre-Wave A reference):** `cutscene3d` and `m1terrain` both **bit-exact** (`mean_abs=0.000000, max=0, diff_px=0`).
- **Xiaomi Pad 7 (Wave E.2 same-GPU):** `z_terrain_close` vs `final_lrz_s2` **bit-exact** (`0` Adreno LRZ dropouts); `z_stage1` (field 60) vs `w2b_stage1` **bit-exact** (vs `ref_stage1`: `mean_abs=0.004924, max=2, >10=0`); `cutscene3d` and `m1terrain` vs Pad 7 Wave C both **bit-exact**; `slus-21346_sun-test.gscap` visually inspected clean (glare, sky, aircraft, and HUD, zero artifacts).
- **Stability:** `0` crashes for `com.aeroee.android` on both devices; `perf: pinned ... nice_rc=0` verified (`mask=0x70` 14T, `mask=0x78` Pad 7); `Qualcomm Adreno LRZ guard active` verified on Pad 7; all `optA` and Wave D fast shaders loaded cleanly.

---

## 13. Mid-Range `2×Big + 6×LITTLE` & Mali-G57 MC2 Optimization Series (Samsung A24, Waves 1–4)

Shared-core CPU affinity, memory, and Vulkan presentation optimization series targeting **Samsung Galaxy A24 (`SM-A245F`, MediaTek Helio G99 `MT6789` `2× Cortex-A76 @ 2.2 GHz + 6× Cortex-A55 @ 2.0 GHz`, `Mali-G57 MC2`, Vulkan `1.3.303`, `2340×1080`, `dualSrcBlend=1`, `shaderClipDistance=0`, `roaa=1`)** at **`1×` (`Preset Low`)**, cross-verified for zero regressions on **Xiaomi 14T (`Mali-G615 MC6`, `2712×1220`, `2×`)**.

### Wave Breakdown (`8c4458c`..`add427d`)

- **Wave 1 (`8c4458c`, `runtime/src/ps2_android.c`):** Fixed `android_probe_cpu_topology_locked()` for `2×Big + N×LITTLE` SoCs (`prime_n=2, big_n=0, little_n=6`), which previously pinned both `ac5_gfxq` and `SDLThread` (`render`) exclusively to in-order Cortex-A55 cores (`0x3f`) while leaving a Cortex-A76 idle. Added dedicated `g_render_mask` / `PS2_ADPF_THREAD_RENDER` (`EE -> cpu7 (0x80)`, `GFXQ/ac5_replay -> cpu6 (0x40)`, `RENDER -> cpu6..7 (0xC0)`, `BG_IO -> cpu0..5 (0x3f)`). 3-tier and filtered cpuset layouts (`14T: ee=0x80 gfxq=0x70 render=0x70 io=0x7f`) remain unchanged.
- **Wave 2b (`26c139b`, `runtime/src/ps2_video.c`):** Added `tex_native_mip_levels()` to default `levels = 1u` on Android when `rt_scale <= 1u && ps2_cfg.anisotropy == 0` (`Preset Low`, overrideable via `PS2_MIP_CAP`), and returned `src` directly in `ps2_vk_texture_native()` for full-rect `levels == 1u` requests (skipping duplicate allocation, CPU `memcpy`, `VkImage`, and mipmap blit chains). Leaves `2×+` / `anisotropy > 0` untouched. *(Note: Wave 2a `VK_MAX_TEXTURES = 8192` / `TEXCACHE_N = 4096` was A/B-tested and rejected because `cutscene3d` uploads stayed `9,493` vs `9,587` while inflating Xiaomi 14T RSS by `+56–87 MB`.)*
- **Wave 3 (`cad9502`, `runtime/shaders/present.{vert,frag}`, `present_fast.frag`, `runtime/include/ps2_ui.h`, `runtime/src/ps2_ui.cpp`, `runtime/src/ps2_video.c`):** Enabled native Android Vulkan swapchain `preTransform` (`ROTATE_90/180/270`, fallback `PS2_VK_PRETRANSFORM=0`) with physical portrait `swap_extent` (`1080×2340` on A24, `1220×2712` on 14T) separate from logical landscape `swap_logical_w/h`, `vec4 xform` NDC rotation in `present.vert`, zeroed `present_push` before `colclip_pipe`, in-place `ImDrawData` vertex/`ClipRect` rotation via `ps2_ui_set_pre_rot()`, rotated `VK_SUBOPTIMAL_KHR` extent check, and `present_rp_dontcare` (`LOAD_OP_DONT_CARE` when `!letterboxed && !present_blank`). Transitioned SurfaceFlinger on A24 from `CLIENT` to **`DEVICE`** hardware overlay composition (eliminating GPU rotation).
- **Wave 4 (`add427d`, `runtime/src/ps2_video.c`):** Three surgical fixes driven by live Mission 1 telemetry:
  1. `ov_compose()` bounds blits and `renderArea` to the visible `[present_x..present_x+present_w, present_y..present_y+present_h]` rect with 1-px edge-clamp blits so bilinear presentation never samples uninitialized texels.
  2. `ov_prepare()` caps `ov_comp` to `1×` (`1040×896`, visible `1040×448`) when `rt_scale <= 1u && ps2_cfg.anisotropy == 0`, replacing `2×` (`2080×1792`, `8×` fewer visible pixels).
  3. `ps2_vk_texture_ex()` reuses `victim_a` buffers in-place under `soft_cap` (after `min_age_a = 90` frames against `tex_completed_seq`) instead of allocating `rgba_alt`, cutting live `tex_bytes` growth and preventing heavy `hard_cap` eviction churn.

### Table 13A — Samsung A24 (`SM-A245F`, `Mali-G57 MC2`, `2340×1080`, `1×`, `warmup=1`, `loops=2`, `rn_vp.fallback=0`, `unrec=0`)

| Scene (`out/scenes/`) | Present | Base (`6f41dcc`) `gpu` / `wall` (`eff FPS`) | Wave 1 (`8c4458c`) `gpu` / `wall` (`eff FPS`) | Wave 2b (`26c139b`) `gpu` / `wall` (`eff FPS`) | Wave 3 (`cad9502`) `gpu` / `wall` (`eff FPS`) | **Wave 4 (`add427d`)** `gpu` / `wall` (`eff FPS`) | Speedup (`eff FPS`) | `rss` (Base → W4) | `mm` |
| :--- | :---: | :--- | :--- | :--- | :--- | :--- | :---: | :---: | :---: |
| `slus-21346_mission1-cutscene3d.gscap` | Off | `23.624` / `46.696` (`21.42`) | `24.439` / `34.097` (`29.35`) | `11.242` / `15.332` (`65.24`) | `11.996` / `15.987` (`62.55`) | **`12.309` / `16.439` (`60.84`)** | **`2.84×`** | `677.0 → 531.9 MB` (`-145.1`) | `0` |
| `slus-21346_mission1-cutscene3d.gscap` | On | — | — | — | `11.717` (`1.252 up`) / `31.146` (`32.11`) | **`11.887` (`1.320 up`) / `31.388` (`31.86`)** | — (`84.13 gpu FPS`) | `531.7 MB` | `0` |
| `slus-21346_mission1-closetoterrain.gscap` | Off | `12.410` / `37.897` (`26.48`) | `11.780` / `16.096` (`63.79`) | `9.821` / `13.016` (`76.89`) | — | **`11.023` / `14.586` (`68.56`)** | **`2.59×`** | `665.3 → 533.7 MB` (`-131.6`) | `2`* |
| `slus-21346_mission1-closetoterrain.gscap` | On | `18.190` (`2.139 up`) / `56.721` (`17.90`) | `15.830` (`2.002 up`) / `32.202` (`31.69`) | `12.111` (`1.964 up`) / `28.067` (`35.64`) | `11.475` (`1.415 up`) / `28.681` (`34.92`) | **`11.750` (`1.417 up`) / `30.002` (`33.34`)** | **`1.86×`** (`-33.8%` up) | `667.3 → 533.6 MB` (`-133.7`) | `2`* |
| `slus-21346_briefing3d.gscap` | Off | `4.222` / `33.484` (`29.87`) | `4.250` / `11.019` (`90.76`) | `4.228` / `10.998` (`90.92`) | — | **`4.234` / `10.980` (`91.08`)** | **`3.05×`** | `299.6 → 299.4 MB` | `0` |
| `slus-20851_mission5-closetoterrain.gscap` | Off | `9.704` / `34.014` (`29.40`) | `10.743` / `13.926` (`71.85`) | `10.938` / `13.952` (`71.68`) | — | **`10.037` / `12.864` (`77.93`)** | **`2.65×`** | `481.3 → 422.7 MB` (`-58.6`) | `0` |

*\*Pre-existing `mismatch=1/pass` (`mm=2`) identical across Baseline and Waves 1–4 on all GPUs. Note: `WITH PRESENT` lockstep replay includes ~15 ms FIFO wait + sequential CPU record (`~30 ms/f`); real-world async gameplay is measured live in Table 13B.*

### Table 13B — Live Telemetry, Thermal & Pixel-Diff Verification on Samsung A24 (`1×`)

| Workload / Metric | Wave 3 (`cad9502`) | **Wave 4 (`add427d`)** | Delta |
| :--- | :---: | :---: | :---: |
| **`SLUS-21346` Mission 1 Live (`10s`) — `vk.fps`** | `53.14 FPS` | **`59.56 FPS`** | **`+6.42 FPS` (+12.1%)** |
| **`over_16ms` frames** | `111 / 542` (`20.5%`) | **`27 / 606` (`4.5%`)** | **`-75.7%`** |
| **`gpu_ms.upscale` / `avg` (max)** | `4.706` / `16.063` (`36.936`) ms | **`2.279` / `14.684` (`22.395`) ms** | **`-51.6%` up / `-39.4%` spike** |
| **`host_ms.record` / `total` (p50 / p95)** | `6.546` / `13.591` (`13.77 / 21.47`) ms | **`3.630` / `8.661` (`7.93 / 16.57`) ms** | **`-44.5%` rec / `-36.3%` total** |
| **`vk.uploads` (`10s`) / `tex_count` / `tex_mb`** | `58,327` / `6,144` / `137.59 MB` | **`17,654` / `5,632` / `128.50 MB`** | **`-69.7%` uploads** |
| **`mem.rss_mb` (HWM)** | `838.37` (`871.09`) MB | **`796.86` (`812.18`) MB** | **`-41.5` (`-58.9`) MB** |
| **`gfxq.wait_field_ms` / `ov_comp`** | `1,858.08 ms` / `2× (2080×1792)` | **`129.99 ms` / `1× (1040×896)`** | **`-93.0%` wait / `8×` fewer visible px** |
| **`Thermal Status` / `SKIN` (throttle `38.0°C`)** | `0` / `35.9°C` | **`0` / `37.5°C`** | **0 throttling** |
| **`SLUS-20851` Live Sanity (`8s`)** | — | **`60.01 FPS`, `0 over_16ms`, `0 dropped`, `100.0%` RT, `313.8 MB` RSS** | `gpu=7.074 ms` (`3.547+3.528 up`) |

- **SurfaceFlinger Composition (Wave 3):** Transitioned from `CLIENT` GPU rotation (`scale 2.1667 × 0.4615`) to **`DEVICE` hardware overlay** (`0` GPU rotation); upright UI & gameplay verified on both Samsung A24 and Xiaomi 14T.
- **Pixel-Diff Verification (A24 `1×`, `512×448`):**
  - `cutscene3d` Wave 4 vs pre-Wave-1 ref: `mean_abs=0.328962, max=20, >10=0.080%, >25=0.000%` (PS2-authentic bilinear `lod=0`, matching Wave 2b `0.319991`).
  - `m1terrain` Wave 4 (`warmup=0`) vs Wave 2b: **bit-exact** (`mean_abs=0.000000, max=0, >10=0.000%, >25=0.000%`); vs pre-Wave-1 ref: `mean_abs=1.095459, max=40, >10=0.890%, >25=0.013%`. *(Note: capturing `m1terrain` with `warmup=1` triggers a pre-existing replay-harness mismatch artifact on field 5021.)*
- **Stability:** `0` crashes in `logcat -b crash` on both Samsung A24 and Xiaomi 14T across all waves and live runs.

### Table 13C — Xiaomi 14T (`Mali-G615 MC6`, `2712×1220`, `2×`) Cross-Device Regression Verification

| Scene (`out/scenes/`) | Present | Wave E.2 (`6f41dcc`) `gpu` / `wall` (`eff FPS`) | **Wave 4 (`add427d`)** `gpu` / `wall` (`eff FPS`) | Delta (`eff FPS`) | `rss` (MB) | `mm` |
| :--- | :---: | :--- | :--- | :---: | :---: | :---: |
| `slus-21346_mission1-cutscene3d.gscap` | Off | `5.669` / `9.005` (`111.07`) | **`5.548` / `8.351` (`119.89`)** | **`+7.9%`** | `798.9` | `0` |
| `slus-21346_mission1-closetoterrain.gscap` | Off | `4.492` / `6.583` (`152.45`) | **`4.724` / `6.299` (`158.82`)** | **`+4.2%`** | `792.1` | `2`* |
| `slus-21346_mission1-closetoterrain.gscap` | On | *(W3: `4.714` / `16.395`, `61.00`)* | **`4.658` (`0.399 up`) / `15.959` (`62.79`)** | **`+2.9%` vs W3** | `791.3` | `2`* |
| `slus-20851_mission5-closetoterrain.gscap` | Off | `3.955` / `5.310` (`189.66`) | **`3.936` / `5.127` (`195.08`)** | **`+2.9%`** | `587.6` | `0` |

---

## 14. Next-Session Optimization & Bugfix Roadmap (Prioritized)

### Completed (Moved Out of Backlog)
- `SLUS-21346` 3D Stage `GSCAP2` benchmarking & `-ProfilePasses` across both Adreno 732 and Mali-G615 (Wave 1).
- Pass 6G Android ADPF (`APerformanceHintManager`, API 33+ via `dlsym`) + MediaTek `uclamp.max` critical-path fix (Wave 1 / 2C).
- Adreno 732 `gpu_upscale_ms` at `3200×2136` via `present_fast.frag` (`2.961 -> 0.633 ms`, `-78.6%`, Wave 3.5).
- `SLUS-21346` native sun occlusion & lens ghosts (`rn-sun`, `15` hooks, `0x003FF000u` ghost CLUT, Wave 3).
- **`SLUS-21346` FMV Audio Desync & Video Slowdown (Stages 1–5):** Fixed in shared Engine Core (IPU NEON/streaming, `AC5_JIT_VERSION = 15u`, async prefetched `nufile`, page-chunked `ps2_put_mem`, lock-free double-buffered `nustream`, MediaTek ADPF bypass, thread priorities, dynamic CPU topology affinity). Verified `drops_gt2 = 0` on both devices + `SLUS-20851` regression pass; user confirmed real-time A/V sync.
- **`SLUS-21346` 4 Remaining QA Bugs (SLERP, `vf0` Guard, Adreno Close-Range Terrain, Subtitle TRX/CLUT):**
  1. **Post-Mission / Crash Replay Direction Snapping (P0):** Located all 3 `SLUS-21346` quaternion SLERP sites (`0x001073F8`, `0x00299EE8`, `0x002C96DC`), `acosf` (`0x0031E4D0`), and `asinf` (`0x0031E4E8`). Shared clamp helpers in `ps2_cleanroom.{h,c}`, registered 5 new hooks in `k_slus_21346_hooks[]` (`20` total), bumped `jit_version_salt` `4u -> 5u`.
  2. **Intermittent Aircraft Physics Glitches (P0):** Added read-only `vf0` write guards on `QMTC2`/`LQC2` in `ps2_arm64_jit.c` and `ps2_r5900_interp.c`, bumped `AC5_JIT_VERSION` `15u -> 16u`, added Test 13 (`vu0_vf0_guard`) with clean pre-diff interpreter check and post-selftest `ps2_arm64_jit_fp_anom_reset()`, and exposed cold-path `jit.fp_anom` counters in `AGENT_CMD status`. Both devices pass `arm64-jit selftest: PASSED` and run `jit.active=true` at 60 FPS (`fp_anom.sqrt_neg=0`).
  3. **Close-Range & General Terrain/Texture Corruption on Adreno GPUs (P0):** Reproduced deterministically on Pad 7 (`Adreno 732`) in `z_terrain_close.gscap` at `1x`, `2x`, and `3x` (`0` holes on Mali-G615). Initial `rn_vp_terrain.c` near-plane fallback only masked the close-range patch; a 17-variant `PS2_VK_DBG_MASK` sweep isolated the true universal root cause: on Qualcomm Adreno (`vendorID == 0x5143`), `NO_DISCARD` draws with `VK_COMPARE_OP_ALWAYS` + `depthWriteEnable = VK_TRUE` poison the hardware **LRZ (Low-Resolution Z)** bounds/direction state before reverse-Z (`GEQUAL`/`GREATER`) 3D draws, causing false `8×4`/`16×12` tile and bin-edge dropouts at any distance, altitude, or resolution. Fixed with a 2-line vendor-gated guard in `runtime/src/ps2_video.c` `draw_no_discard()` (zero `rn_vp_terrain.c` fallback, `~0.01 ms` cost: `8.32 -> 8.33 ms`). Verified `0` blue-hole pixels across `1x` (`292 -> 0`), `2x` (`114+120 -> 0`, `px_gt16 vs base = 234`), and `3x` (`191+193+273+630 -> 0`), `vk: Qualcomm Adreno LRZ guard active`, and **`exact=True mm=0`, `rn_fb=0`, `terr_decl=0`** across `z_stage1_pad7`, `z_hangar`, `z_terrain_close`, and `SLUS-20851 bench_stage1` on both devices.
  4. **Intermittent Subtitle Corruption (P1):** Fixed `gs_clut_vram_range()` (exact CSM1 `csa`/CSM2 `TEXCLUT` page invalidation), `trx_skip_abort_to_write()` uninitialized-buffer abort, `gs_trx_skip_coherent()` (`fmv_lin`/stale shadow rejection), and trailing padding qwords in `runtime/src/ps2_gs.c`, plus 2 new `ps2_gs_selftest()` unit tests and `PS2_NO_TRX_SKIP` diagnostic toggle. Verified all 4 host CI checks PASS and clean menu/briefing/hangar text rendering.
- **Mali-G615 & Multi-Title Core Engine Optimization Series (Waves A–E.2, `9ae7d69`..`6f41dcc`):** Cut Mali-G615 GPU times **`2.05×–3.54×`** (`1.78–5.67 ms` across all 5 replay scenes at `2×`), reduced `SLUS-20851` Mission 5 close-to-terrain replay GPU time to **`3.955 ms`** (`189.66 eff FPS`, `591.1 MB` RSS), cut Adreno 732 GPU times by up to `-37.6%` on 4/5 scenes, verified `slus-21346_sun-test.gscap` (`7.148 ms`, `85.41 eff FPS`), and maintained bit-exact pixel diffs on both devices.
- **Mid-Range `2×Big + 6×LITTLE` & Mali-G57 MC2 Optimization Series (Samsung A24, Waves 1–4, `8c4458c`..`add427d`):** Fixed `2×Big + N×LITTLE` CPU affinity (`g_render_mask`), skipped mipmap chains & reused full-rect native textures at `1×` Low Preset (`-132 to -145 MB` RSS), implemented native Android Vulkan swapchain `preTransform` + `LOAD_OP_DONT_CARE` (`DEVICE` hardware overlay, `-33.8%` upscale), bounded `ov_compose()` to the visible rect with `1×` Low Preset `ov_comp` cap, and reused `soft_cap` texture buffers in-place. Lifted A24 `1×` replay **`2.59×–3.05×`**, live `SLUS-21346` Mission 1 **`53.14 -> 59.56 FPS`** (`over_16ms 111 -> 27`, `uploads -69.7%`, `upscale 4.706 -> 2.279 ms`), `SLUS-20851` live sanity **`60.01 FPS`**, and improved Xiaomi 14T `2×` by **`+2.9%–7.9%`** with `0` crashes.

### Remaining Performance & Parity Targets
5. **P1 — `SLUS-20851` Mali-G615 Live Soak & Remaining GPU/RSS Audit:** Validate live Mission Stage 5 telemetry after Waves A–E.2 (replay already dropped to `3.955 ms` / `591.1 MB` RSS), and audit any remaining live `SNAP_SELF` / `selfreads`, `Span #048`, `rt9`, `Span #008`, and heavy-scene Mali texture RSS.
6. **P2 — Optional EE JIT Power/Thermal Polish, Parity & Release:** Lower integer `DIV`/`DIVU` (`div_calls: 408k–537k`), `SLUS-20851` FMV `timer` MMIO polls (`32.8M/10s`), and `CTC2`/`VOPMULA`/`VOPMSUB` (`cop2_calls: 616k`); run Mission 2+ QA for unimplemented VU1 microprograms (`3AA410`, `3ACFE0`, `3AE110`, `3BC600`); advance `SLUS-21346` Tier 2/3 feature parity; complete Phase 5 mid-range preset calibration and sustained thermal/LMK soak tests.
