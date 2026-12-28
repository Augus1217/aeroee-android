/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_title_profile.h"
#include "ps2_hle.h"
#include "ps2_aspect.h"
#include "ps2_perf.h"
#include "rn.h"

/* Forward declarations for SLUS-21346 PS2 SDK HLE overrides (46 entries) */
void hle_kputs(ps2_ctx *ctx);
void hle_sceCdInit(ps2_ctx *ctx);
void hle_sceCdLayerSearchFile(ps2_ctx *ctx);
void hle_sceCdMmode(ps2_ctx *ctx);
void hle_sceCdReadClock(ps2_ctx *ctx);
void hle_sceCdSync(ps2_ctx *ctx);
void hle_sceCdSyncS(ps2_ctx *ctx);
void hle_sceDeci2ExRecv(ps2_ctx *ctx);
void hle_sceDeci2ExSend(ps2_ctx *ctx);
void hle_sceDeci2Open(ps2_ctx *ctx);
void hle_sceDeci2Poll(ps2_ctx *ctx);
void hle_sceDeci2ReqSend(ps2_ctx *ctx);
void hle_scePad2CheckDma(ps2_ctx *ctx);
void hle_scePad2CreateSocket(ps2_ctx *ctx);
void hle_scePad2DeleteSocket(ps2_ctx *ctx);
void hle_scePad2End(ps2_ctx *ctx);
void hle_scePad2GetButtonProfile(ps2_ctx *ctx);
void hle_scePad2GetSide(ps2_ctx *ctx);
void hle_scePad2GetSide2(ps2_ctx *ctx);
void hle_scePad2GetState(ps2_ctx *ctx);
void hle_scePad2Init(ps2_ctx *ctx);
void hle_scePad2InitDmaDBuff(ps2_ctx *ctx);
void hle_scePad2LinkDriver(ps2_ctx *ctx);
void hle_scePad2Read(ps2_ctx *ctx);
void hle_scePad2SetButtonOrder(ps2_ctx *ctx);
void hle_sceSifAllocIopHeap(ps2_ctx *ctx);
void hle_sceSifBindRpc(ps2_ctx *ctx);
void hle_sceSifCallRpc(ps2_ctx *ctx);
void hle_sceSifCheckStatRpc(ps2_ctx *ctx);
void hle_sceSifExitCmd(ps2_ctx *ctx);
void hle_sceSifExitRpc(ps2_ctx *ctx);
void hle_sceSifFreeIopHeap(ps2_ctx *ctx);
void hle_sceSifFreeSysMemory(ps2_ctx *ctx);
void hle_sceSifInitCmd(ps2_ctx *ctx);
void hle_sceSifInitIopHeap(ps2_ctx *ctx);
void hle_sceSifInitRpc(ps2_ctx *ctx);
void hle_sceSifLoadFileReset(ps2_ctx *ctx);
void hle_sceSifLoadModule(ps2_ctx *ctx);
void hle_sceSifRebootIop(ps2_ctx *ctx);
void hle_sceSifResetIop(ps2_ctx *ctx);
void hle_sceSifSearchModuleByName(ps2_ctx *ctx);
void hle_sceSifSetRpcQueue(ps2_ctx *ctx);
void hle_sceSifSyncIop(ps2_ctx *ctx);
void hle_sceSifWriteBackDCache(ps2_ctx *ctx);
void hle_sceVibGetProfile(ps2_ctx *ctx);
void hle_write(ps2_ctx *ctx);
void hook_mission_render(ps2_ctx *ctx);

const ps2_cleanroom_binding k_slus_21346_overrides[] = {
    { 0x002FC8A8u, hle_write },
    { 0x002FEE90u, hle_sceSifInitRpc },
    { 0x002FF030u, hle_sceSifExitRpc },
    { 0x002FF638u, hle_sceSifBindRpc },
    { 0x002FF818u, hle_sceSifCallRpc },
    { 0x002FFA18u, hle_sceSifCheckStatRpc },
    { 0x002FFA58u, hle_sceSifSetRpcQueue },
    { 0x00303B80u, hle_sceSifInitIopHeap },
    { 0x00303C08u, hle_sceSifAllocIopHeap },
    { 0x00303CF8u, hle_sceSifFreeSysMemory },
    { 0x00303D70u, hle_sceSifFreeIopHeap },
    { 0x00304260u, hle_sceSifLoadFileReset },
    { 0x00304738u, hle_sceSifSearchModuleByName },
    { 0x00304AD0u, hle_sceSifLoadModule },
    { 0x00304E30u, hle_sceSifResetIop },
    { 0x00304FB0u, hle_sceSifSyncIop },
    { 0x00305000u, hle_sceSifRebootIop },
    { 0x00307340u, hle_sceDeci2Open },
    { 0x003073B0u, hle_sceDeci2ReqSend },
    { 0x003073E0u, hle_sceDeci2Poll },
    { 0x00307460u, hle_sceDeci2ExRecv },
    { 0x00307498u, hle_sceDeci2ExSend },
    { 0x00307550u, hle_kputs },
    { 0x003075F0u, hle_sceSifInitCmd },
    { 0x00307870u, hle_sceSifExitCmd },
    { 0x00307CA0u, hle_sceSifWriteBackDCache },
    { 0x00309830u, hle_scePad2Init },
    { 0x00309870u, hle_scePad2End },
    { 0x003098D8u, hle_scePad2CreateSocket },
    { 0x003099E0u, hle_scePad2DeleteSocket },
    { 0x00309A38u, hle_scePad2Read },
    { 0x00309B10u, hle_scePad2GetButtonProfile },
    { 0x00309BE0u, hle_scePad2GetState },
    { 0x00309E00u, hle_scePad2InitDmaDBuff },
    { 0x00309E78u, hle_scePad2LinkDriver },
    { 0x00309ED0u, hle_scePad2GetSide },
    { 0x00309F38u, hle_scePad2GetSide2 },
    { 0x00309FA0u, hle_scePad2CheckDma },
    { 0x0030A000u, hle_scePad2SetButtonOrder },
    { 0x0030A0E8u, hle_sceVibGetProfile },
    { 0x0030C098u, hle_sceCdLayerSearchFile },
    { 0x0030C5A8u, hle_sceCdSync },
    { 0x0030C648u, hle_sceCdSyncS },
    { 0x0030C8C0u, hle_sceCdInit },
    { 0x0030CFE0u, hle_sceCdMmode },
    { 0x0030D0D8u, hle_sceCdReadClock },
};
const unsigned k_slus_21346_override_count =
    (unsigned)(sizeof(k_slus_21346_overrides) / sizeof(k_slus_21346_overrides[0]));

static void slus_21346_hook_mode_update(ps2_ctx *ctx) {
    u32 mgr = ps2_arg(ctx, 0);
    if (mgr < 0x00100000u || mgr + 40u >= PS2_RAM_SIZE) return;
    s32 top = (s32)ps2_r32(mgr + 36u);
    u32 mode = 0u, vptr = 0u;
    u8 ready = 0u;
    int is_stage = 0;
    u32 major = 0u;

    if (top >= 0 && top < 8) {
        mode = ps2_r32(mgr + 4u + 4u * (u32)top);
        if (mode >= 0x00100000u && mode + 16u < PS2_RAM_SIZE) {
            vptr = ps2_r32(mode);
            ready = ps2_r8(mode + 12u);
            switch (vptr) {
            case 0x003CF820u: major = 1u;  is_stage = (ready != 0u); break; /* ModeGameControl */
            case 0x003D8B98u: major = 2u;  is_stage = (ready != 0u); break; /* ModeGameControlVS */
            case 0x003CEF00u: major = 10u; break; /* CModeTitle */
            case 0x003CD2A8u: major = 11u; break; /* CModeMainSelect */
            case 0x003CD8B8u: major = 12u; break; /* CModeBriefing */
            case 0x003CE238u: major = 13u; break; /* CModeAircraftSelect */
            case 0x003CF9C8u:
            case 0x003CFB28u: major = 14u; break; /* ModeDebrief / ModeDebriefVS */
            case 0x003CE498u:
            case 0x003CE460u:
            case 0x003D5EA0u: major = 15u; break; /* ModeMoviePlay / Viewer / BriefingMovie */
            case 0x003D86F0u:
            case 0x003D8298u: major = 16u; break; /* CModeSceneViewer / Campaign */
            case 0x003CE5E0u:
            case 0x003CEA30u: major = 17u; break; /* CModeWakeLogo / Memorycard */
            default:          major = 0u;  break;
            }
        }
    }

    u32 key = (major << 8) | (u32)ready;
    ps2_perf_note_scene(key);
    ps2_aspect_note_scene_direct(key, is_stage);

    {
        static u32 s_last_vptr = 0xFFFFFFFFu;
        static u32 s_last_ready = 0xFFFFFFFFu;
        static s32 s_last_top = -99;
        if (vptr != s_last_vptr || (u32)ready != s_last_ready || top != s_last_top) {
            s_last_vptr = vptr;
            s_last_ready = (u32)ready;
            s_last_top = top;
            ps2_log("scene[21346]: top=%d mode=0x%08X vptr=0x%08X ready=%u key=%u.%u stage=%d",
                    top, mode, vptr, (unsigned)ready, major, (unsigned)ready, is_stage);
        }
    }
}

static void slus_21346_hook_set_aspect(ps2_ctx *ctx) {
    u32 req = ps2_arg(ctx, 1);
    if (req != 0u) {
        ctx->r[5].ud[0] = 0u;
        ps2_aspect_note_guest_16_9_cleared(0x002BFED8u, req);
    }
}

static void slus_21346_hook_slerp_clamp_dot(ps2_ctx *ctx) {
    /* Clamp IEEE-754 RN +1 ULP dot/dot^2 overshoot in SLUS_213.46 quaternion SLERP
     * sites (0x001073F8, 0x00299EE8, 0x002C96DC) right before (1.0f - $f1):
     *   $f1  holds dot*dot
     *   $f12 holds dot (signed at 0x002C96DC, non-negative at 0x001073F8/0x00299EE8)
     * Clamping guarantees (1.0f - dot*dot) == 0.0f takes the fast-return path. */
    int clamped = 0;
    if (ctx->f[1].f  > 1.0f)  { ctx->f[1].f  = 1.0f;  clamped = 1; }
    if (ctx->f[12].f > 1.0f)  { ctx->f[12].f = 1.0f;  clamped = 1; }
    if (ctx->f[12].f < -1.0f) { ctx->f[12].f = -1.0f; clamped = 1; }
    if (clamped) ps2_cleanroom_note_slerp_clamp();
}

static u32 s_slus_21346_target_toggle;
static u32 s_slus_21346_arrow_toggle;

static void slus_21346_tap_group_2437D0(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x002437D0u); }
static void slus_21346_tap_group_245D98(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00245D98u); }
static void slus_21346_tap_group_2466D0(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x002466D0u); }
static void slus_21346_tap_group_246BB0(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00246BB0u); }
static void slus_21346_tap_arrow_item(ps2_ctx *ctx)   { rn_tap_cr_item_site(ctx, 0x00246EA8u, &s_slus_21346_arrow_toggle); }
static void slus_21346_tap_group_247760(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00247760u); }
static void slus_21346_tap_group_2483E8(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x002483E8u); }
static void slus_21346_tap_group_2485D0(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x002485D0u); }
static void slus_21346_tap_group_248F68(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00248F68u); }
static void slus_21346_tap_group_2490D0(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x002490D0u); }
static void slus_21346_tap_group_249470(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00249470u); }
static void slus_21346_tap_group_2497B8(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x002497B8u); }
static void slus_21346_tap_spw_saam(ps2_ctx *ctx)     { rn_tap_cr_group_site(ctx, 0x00249E88u); }
static void slus_21346_tap_spw_ugb(ps2_ctx *ctx)      { rn_tap_cr_group_site(ctx, 0x0024A250u); }
static void slus_21346_tap_spw_rcl(ps2_ctx *ctx)      { rn_tap_cr_group_site(ctx, 0x0024A790u); }
static void slus_21346_tap_spw_bdsp(ps2_ctx *ctx)     { rn_tap_cr_group_site(ctx, 0x0024AA40u); }
static void slus_21346_tap_spw_rcam(ps2_ctx *ctx)     { rn_tap_cr_group_site(ctx, 0x0024B058u); }
static void slus_21346_tap_spw_ecmp(ps2_ctx *ctx)     { rn_tap_cr_group_site(ctx, 0x0024B438u); }
static void slus_21346_tap_spw_tls(ps2_ctx *ctx)      { rn_tap_cr_group_site(ctx, 0x0024B630u); }
static void slus_21346_tap_spw_gpb(ps2_ctx *ctx)      { rn_tap_cr_group_site(ctx, 0x0024B7F8u); }
static void slus_21346_tap_group_24F818(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x0024F818u); }
static void slus_21346_tap_target_item(ps2_ctx *ctx)  { rn_tap_cr_item_site(ctx, 0x0024FA68u, &s_slus_21346_target_toggle); }
static void slus_21346_tap_group_25E208(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x0025E208u); }
static void slus_21346_tap_group_25E670(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x0025E670u); }
static void slus_21346_tap_group_25EBF8(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x0025EBF8u); }
static void slus_21346_tap_group_25F750(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x0025F750u); }
static void slus_21346_tap_group_25FD80(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x0025FD80u); }
static void slus_21346_tap_group_2603D0(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x002603D0u); }
static void slus_21346_tap_group_260A58(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00260A58u); }
static void slus_21346_tap_group_261000(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00261000u); }
static void slus_21346_tap_group_261608(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00261608u); }
static void slus_21346_tap_group_2619C0(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x002619C0u); }
static void slus_21346_tap_group_262028(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00262028u); }
static void slus_21346_tap_group_262F10(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00262F10u); }
static void slus_21346_tap_group_264340(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00264340u); }
static void slus_21346_tap_group_266990(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x00266990u); }
static void slus_21346_tap_group_26CD68(ps2_ctx *ctx) { rn_tap_cr_group_site(ctx, 0x0026CD68u); }

const ps2_cleanroom_binding k_slus_21346_hooks[] = {
    { 0x00100F00u, rn_tap_cr_flush },
    { 0x00102798u, rn_tap_cr_db_open },
    { 0x001027B8u, rn_tap_cr_db_close },
    { 0x00102B08u, rn_tap_cr_ot_open },
    { 0x00104FB8u, slus_21346_hook_mode_update },
    { 0x001066E8u, hook_aspect_viewscreen },
    { 0x00106B00u, hook_aspect_clipscreen },
    { 0x001073F8u, slus_21346_hook_slerp_clamp_dot },
    { 0x0016124Cu, rn_tap_cr_sun_zsample_after },
    { 0x00161268u, rn_tap_cr_sun_zsample_after },
    { 0x001619E4u, rn_tap_cr_sun_chain_after },
    { 0x00161A9Cu, rn_tap_cr_sun_flare_after },
    { 0x00161B70u, rn_tap_cr_sun_ghost_after },
    { 0x00161BA8u, rn_tap_cr_sun_chain_after },
    { 0x00161C60u, rn_tap_cr_sun_flare_after },
    { 0x00164B50u, rn_tap_cr_sun_flare_enter },
    { 0x00166288u, rn_tap_cr_sun_zsample_enter },
    { 0x001664B0u, rn_tap_cr_sun_chain_enter },
    { 0x0016E678u, rn_tap_cr_sun_ghost_enter },
    { 0x001D6EF8u, hook_mission_render },
    { 0x002437D0u, slus_21346_tap_group_2437D0 },
    { 0x00245D98u, slus_21346_tap_group_245D98 },
    { 0x002466D0u, slus_21346_tap_group_2466D0 },
    { 0x00246BB0u, slus_21346_tap_group_246BB0 },
    { 0x00246EA8u, slus_21346_tap_arrow_item },
    { 0x00247760u, slus_21346_tap_group_247760 },
    { 0x002483E8u, slus_21346_tap_group_2483E8 },
    { 0x002485D0u, slus_21346_tap_group_2485D0 },
    { 0x00248F68u, slus_21346_tap_group_248F68 },
    { 0x002490D0u, slus_21346_tap_group_2490D0 },
    { 0x00249470u, slus_21346_tap_group_249470 },
    { 0x002497B8u, slus_21346_tap_group_2497B8 },
    { 0x00249E88u, slus_21346_tap_spw_saam },
    { 0x0024A250u, slus_21346_tap_spw_ugb },
    { 0x0024A790u, slus_21346_tap_spw_rcl },
    { 0x0024AA40u, slus_21346_tap_spw_bdsp },
    { 0x0024B058u, slus_21346_tap_spw_rcam },
    { 0x0024B438u, slus_21346_tap_spw_ecmp },
    { 0x0024B630u, slus_21346_tap_spw_tls },
    { 0x0024B7F8u, slus_21346_tap_spw_gpb },
    { 0x0024F818u, slus_21346_tap_group_24F818 },
    { 0x0024FA68u, slus_21346_tap_target_item },
    { 0x0025E208u, slus_21346_tap_group_25E208 },
    { 0x0025E670u, slus_21346_tap_group_25E670 },
    { 0x0025EBF8u, slus_21346_tap_group_25EBF8 },
    { 0x0025F750u, slus_21346_tap_group_25F750 },
    { 0x0025FD80u, slus_21346_tap_group_25FD80 },
    { 0x002603D0u, slus_21346_tap_group_2603D0 },
    { 0x00260A58u, slus_21346_tap_group_260A58 },
    { 0x00261000u, slus_21346_tap_group_261000 },
    { 0x00261608u, slus_21346_tap_group_261608 },
    { 0x002619C0u, slus_21346_tap_group_2619C0 },
    { 0x00262028u, slus_21346_tap_group_262028 },
    { 0x00262F10u, slus_21346_tap_group_262F10 },
    { 0x00264340u, slus_21346_tap_group_264340 },
    { 0x00266990u, slus_21346_tap_group_266990 },
    { 0x0026CD68u, slus_21346_tap_group_26CD68 },
    { 0x00299EE8u, slus_21346_hook_slerp_clamp_dot },
    { 0x002BFED8u, slus_21346_hook_set_aspect },
    { 0x002C96DCu, slus_21346_hook_slerp_clamp_dot },
    { 0x0031E4D0u, ps2_cleanroom_hook_acosf_clamp_domain },
    { 0x0031E4E8u, ps2_cleanroom_hook_acosf_clamp_domain },
};
const unsigned k_slus_21346_hook_count =
    (unsigned)(sizeof(k_slus_21346_hooks) / sizeof(k_slus_21346_hooks[0]));

const ps2_symbol k_slus_21346_symbols[] = {
    { 0x00104FB8u, "hook_mode_update" },
    { 0x001066E8u, "hook_aspect_viewscreen" },
    { 0x00106B00u, "hook_aspect_clipscreen" },
    { 0x001D6EF8u, "hook_mission_render" },
    { 0x002BFED8u, "hook_set_aspect" },
    { 0x002FC8A8u, "write" },
    { 0x002FEE90u, "sceSifInitRpc" },
    { 0x002FF030u, "sceSifExitRpc" },
    { 0x002FF370u, "sceSifGetOtherData" },
    { 0x002FF638u, "sceSifBindRpc" },
    { 0x002FF818u, "sceSifCallRpc" },
    { 0x002FFA18u, "sceSifCheckStatRpc" },
    { 0x002FFA58u, "sceSifSetRpcQueue" },
    { 0x00303B80u, "sceSifInitIopHeap" },
    { 0x00303C08u, "sceSifAllocIopHeap" },
    { 0x00303C78u, "sceSifAllocSysMemory" },
    { 0x00303CF8u, "sceSifFreeSysMemory" },
    { 0x00303D70u, "sceSifFreeIopHeap" },
    { 0x00303E80u, "sceSifQueryMemSize" },
    { 0x00303EF0u, "sceSifQueryMaxFreeMemSize" },
    { 0x00303F60u, "sceSifQueryTotalFreeMemSize" },
    { 0x00304260u, "sceSifLoadFileReset" },
    { 0x003044A0u, "sceSifStopModule" },
    { 0x003046A8u, "sceSifUnloadModule" },
    { 0x00304738u, "sceSifSearchModuleByName" },
    { 0x003047D8u, "sceSifSearchModuleByAddress" },
    { 0x00304868u, "sceSifLoadModuleBuffer" },
    { 0x00304888u, "sceSifLoadStartModuleBuffer" },
    { 0x00304AD0u, "sceSifLoadModule" },
    { 0x00304AF0u, "sceSifLoadStartModule" },
    { 0x00304C18u, "sceSifLoadElfPart" },
    { 0x00304C38u, "sceSifLoadElf" },
    { 0x00304E30u, "sceSifResetIop" },
    { 0x00304F88u, "sceSifIsAliveIop" },
    { 0x00304FB0u, "sceSifSyncIop" },
    { 0x00305000u, "sceSifRebootIop" },
    { 0x00307340u, "sceDeci2Open" },
    { 0x00307388u, "sceDeci2Close" },
    { 0x003073B0u, "sceDeci2ReqSend" },
    { 0x003073E0u, "sceDeci2Poll" },
    { 0x00307460u, "sceDeci2ExRecv" },
    { 0x00307498u, "sceDeci2ExSend" },
    { 0x00307550u, "kputs" },
    { 0x003075F0u, "sceSifInitCmd" },
    { 0x00307870u, "sceSifExitCmd" },
    { 0x00307CA0u, "sceSifWriteBackDCache" },
    { 0x00309830u, "scePad2Init" },
    { 0x00309870u, "scePad2End" },
    { 0x003098D8u, "scePad2CreateSocket" },
    { 0x003099E0u, "scePad2DeleteSocket" },
    { 0x00309A38u, "scePad2Read" },
    { 0x00309B10u, "scePad2GetButtonProfile" },
    { 0x00309BE0u, "scePad2GetState" },
    { 0x00309E00u, "scePad2InitDmaDBuff" },
    { 0x00309E78u, "scePad2LinkDriver" },
    { 0x00309ED0u, "scePad2GetSide" },
    { 0x00309F38u, "scePad2GetSide2" },
    { 0x00309FA0u, "scePad2CheckDma" },
    { 0x0030A000u, "scePad2SetButtonOrder" },
    { 0x0030A0E8u, "sceVibGetProfile" },
    { 0x0030BA90u, "sceCdCallback" },
    { 0x0030BC68u, "sceCdInitEeCB" },
    { 0x0030BF48u, "sceCdPOffCallback" },
    { 0x0030C098u, "sceCdLayerSearchFile" },
    { 0x0030C398u, "sceCdSearchFile" },
    { 0x0030C510u, "sceCdNcmdDiskReady" },
    { 0x0030C5A8u, "sceCdSync" },
    { 0x0030C648u, "sceCdSyncS" },
    { 0x0030C8C0u, "sceCdInit" },
    { 0x0030CDC0u, "sceCdDiskReady" },
    { 0x0030CFE0u, "sceCdMmode" },
    { 0x0030D0D8u, "sceCdReadClock" },
};
const unsigned k_slus_21346_symbol_count =
    (unsigned)(sizeof(k_slus_21346_symbols) / sizeof(k_slus_21346_symbols[0]));
