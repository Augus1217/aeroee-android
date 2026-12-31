/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_title_profile.h"
#include "ps2_aspect.h"
#include "rn.h"

#include <stdatomic.h>

/* Forward declarations for the 73 HLE overrides & SLUS-20851 entry hooks */
void hle_kputs(ps2_ctx *ctx);
void hle_sceCdBreak(ps2_ctx *ctx);
void hle_sceCdCallback(ps2_ctx *ctx);
void hle_sceCdDiskReady(ps2_ctx *ctx);
void hle_sceCdGetError(ps2_ctx *ctx);
void hle_sceCdGetToc(ps2_ctx *ctx);
void hle_sceCdInit(ps2_ctx *ctx);
void hle_sceCdInitEeCB(ps2_ctx *ctx);
void hle_sceCdLayerSearchFile(ps2_ctx *ctx);
void hle_sceCdMmode(ps2_ctx *ctx);
void hle_sceCdPOffCallback(ps2_ctx *ctx);
void hle_sceCdRead(ps2_ctx *ctx);
void hle_sceCdReadIOPm(ps2_ctx *ctx);
void hle_sceCdSearchFile(ps2_ctx *ctx);
void hle_sceCdSeek(ps2_ctx *ctx);
void hle_sceCdStatus(ps2_ctx *ctx);
void hle_sceCdSync(ps2_ctx *ctx);
void hle_sceCdSyncS(ps2_ctx *ctx);
void hle_sceDeci2Close(ps2_ctx *ctx);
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
void hle_sceSifAllocSysMemory(ps2_ctx *ctx);
void hle_sceSifBindRpc(ps2_ctx *ctx);
void hle_sceSifCallRpc(ps2_ctx *ctx);
void hle_sceSifCheckStatRpc(ps2_ctx *ctx);
void hle_sceSifExitCmd(ps2_ctx *ctx);
void hle_sceSifExitRpc(ps2_ctx *ctx);
void hle_sceSifFreeIopHeap(ps2_ctx *ctx);
void hle_sceSifFreeSysMemory(ps2_ctx *ctx);
void hle_sceSifGetOtherData(ps2_ctx *ctx);
void hle_sceSifInitCmd(ps2_ctx *ctx);
void hle_sceSifInitIopHeap(ps2_ctx *ctx);
void hle_sceSifInitRpc(ps2_ctx *ctx);
void hle_sceSifIsAliveIop(ps2_ctx *ctx);
void hle_sceSifLoadElf(ps2_ctx *ctx);
void hle_sceSifLoadElfPart(ps2_ctx *ctx);
void hle_sceSifLoadFileReset(ps2_ctx *ctx);
void hle_sceSifLoadModule(ps2_ctx *ctx);
void hle_sceSifLoadModuleBuffer(ps2_ctx *ctx);
void hle_sceSifLoadStartModule(ps2_ctx *ctx);
void hle_sceSifLoadStartModuleBuffer(ps2_ctx *ctx);
void hle_sceSifQueryMaxFreeMemSize(ps2_ctx *ctx);
void hle_sceSifQueryMemSize(ps2_ctx *ctx);
void hle_sceSifQueryTotalFreeMemSize(ps2_ctx *ctx);
void hle_sceSifRebootIop(ps2_ctx *ctx);
void hle_sceSifResetIop(ps2_ctx *ctx);
void hle_sceSifSearchModuleByAddress(ps2_ctx *ctx);
void hle_sceSifSearchModuleByName(ps2_ctx *ctx);
void hle_sceSifSetRpcQueue(ps2_ctx *ctx);
void hle_sceSifStopModule(ps2_ctx *ctx);
void hle_sceSifSyncIop(ps2_ctx *ctx);
void hle_sceSifUnloadModule(ps2_ctx *ctx);
void hle_sceSifWriteBackDCache(ps2_ctx *ctx);
void hle_sceVibGetProfile(ps2_ctx *ctx);
void hle_write(ps2_ctx *ctx);

void hook_mission_render(ps2_ctx *ctx);
void hook_radio_queue(ps2_ctx *ctx);
void hook_radio_request(ps2_ctx *ctx);
void hook_radio_select(ps2_ctx *ctx);
void hook_scene(ps2_ctx *ctx);
void hook_scene_next(ps2_ctx *ctx);
void hook_sound_load(ps2_ctx *ctx);
void hook_file_open(ps2_ctx *ctx);
void hook_path_split(ps2_ctx *ctx);
void hook_dev_lookup(ps2_ctx *ctx);
#ifdef __ANDROID__
void hook_cam_touch_flight(ps2_ctx *ctx);
void hook_radar_map_cycle(ps2_ctx *ctx);
void hook_menu_player_control(ps2_ctx *ctx);
void hook_title_prompt_main(ps2_ctx *ctx);
void hook_title_prompt_arcade(ps2_ctx *ctx);
void hook_menu_tree_input(ps2_ctx *ctx);
void hook_menu_tree_draw_item(ps2_ctx *ctx);
void hook_menu_tree_draw_begin(ps2_ctx *ctx);
void hook_menu_tree_draw_end(ps2_ctx *ctx);
#endif

void slus_20851_hook_slerp_clamp_dot(ps2_ctx *ctx) {
    /* Clamp IEEE-754 RN +1 ULP dot-product overshoot in sub_3102B0 (0x00310450)
     * and sub_32A6B0 (0x0032A808) before (1.0f - dot*dot) so near-identical
     * quaternions take the fast-return path instead of sqrt(-eps)/acosf(>1)
     * -> PS2 FMAX heading snaps during post-mission replays. */
    int clamped = 0;
    if (ctx->f[20].f > 1.0f) { ctx->f[20].f = 1.0f; clamped = 1; }
    if (ctx->f[1].f  > 1.0f) { ctx->f[1].f  = 1.0f; clamped = 1; }
    if (clamped) ps2_cleanroom_note_slerp_clamp();
}

static void slus_20851_hook_wingman_static(ps2_ctx *ctx) {
    u32 sp = ctx->r[29].uw[0];
    if (sp >= 0x00100000u && sp + 392u < PS2_RAM_SIZE) {
        ps2_w32(sp + 384u, 0u);
        ps2_w32(sp + 388u, 0u);
    }
}

static void slus_20851_hook_wingman_zoom_input(ps2_ctx *ctx) {
    /* Allow D-Pad wingman commands at 0x001284D8 (c.eq.s $f1, $f0) while map is zoomed. */
    ctx->f[1].f = 0.0f;
}

static void slus_20851_hook_wingman_zoom_hud(ps2_ctx *ctx) {
    /* At 0x001342DC (c.eq.s $f1, $f0): when wingman command popup bit (s0+876+27 & 1) is
     * active, route to the native D-Pad command prompt instead of clearing it at 0x00134354.
     * Once the popup timer (0x00149238) expires, zoomed 50%/100% map returns automatically. */
    u32 radar = ctx->r[16].uw[0]; /* s0 */
    if (radar >= 0x00100000u && radar + 912u < PS2_RAM_SIZE) {
        if ((ps2_r8(radar + 876u + 27u) & 1u) != 0u) {
            ctx->f[1].f = 0.0f;
        }
    }
}

static void slus_20851_hook_ccip_ugb_x(ps2_ctx *ctx) {
    ctx->r[19].sd[0] = (s64)ps2_aspect_compress_hud_x(ctx->r[19].sw[0]);
}

static void slus_20851_hook_ccip_bdsp_x(ps2_ctx *ctx) {
    ctx->r[21].sd[0] = (s64)ps2_aspect_compress_hud_x(ctx->r[21].sw[0]);
}

static void slus_20851_hook_ccip_gpb_x(ps2_ctx *ctx) {
    ctx->r[18].sd[0] = (s64)ps2_aspect_compress_hud_x(ctx->r[18].sw[0]);
}

const ps2_cleanroom_binding k_slus_20851_overrides[] = {
    { 0x0032FF68u, hle_write },
    { 0x00331320u, hle_sceSifInitRpc },
    { 0x003314C0u, hle_sceSifExitRpc },
    { 0x00331800u, hle_sceSifGetOtherData },
    { 0x00331AB8u, hle_sceSifBindRpc },
    { 0x00331C88u, hle_sceSifCallRpc },
    { 0x00331E80u, hle_sceSifCheckStatRpc },
    { 0x00331EC0u, hle_sceSifSetRpcQueue },
    { 0x00335AC8u, hle_sceSifInitIopHeap },
    { 0x00335B50u, hle_sceSifAllocIopHeap },
    { 0x00335BC0u, hle_sceSifAllocSysMemory },
    { 0x00335C40u, hle_sceSifFreeSysMemory },
    { 0x00335CB8u, hle_sceSifFreeIopHeap },
    { 0x00335DC8u, hle_sceSifQueryMemSize },
    { 0x00335E38u, hle_sceSifQueryMaxFreeMemSize },
    { 0x00335EA8u, hle_sceSifQueryTotalFreeMemSize },
    { 0x003361A8u, hle_sceSifLoadFileReset },
    { 0x003363E8u, hle_sceSifStopModule },
    { 0x003365F0u, hle_sceSifUnloadModule },
    { 0x00336680u, hle_sceSifSearchModuleByName },
    { 0x00336720u, hle_sceSifSearchModuleByAddress },
    { 0x003367B0u, hle_sceSifLoadModuleBuffer },
    { 0x003367D0u, hle_sceSifLoadStartModuleBuffer },
    { 0x00336A18u, hle_sceSifLoadModule },
    { 0x00336A38u, hle_sceSifLoadStartModule },
    { 0x00336B60u, hle_sceSifLoadElfPart },
    { 0x00336B80u, hle_sceSifLoadElf },
    { 0x00336D78u, hle_sceSifResetIop },
    { 0x00336ED0u, hle_sceSifIsAliveIop },
    { 0x00336EF8u, hle_sceSifSyncIop },
    { 0x00336F48u, hle_sceSifRebootIop },
    { 0x003396C0u, hle_sceDeci2Open },
    { 0x00339708u, hle_sceDeci2Close },
    { 0x00339730u, hle_sceDeci2ReqSend },
    { 0x00339760u, hle_sceDeci2Poll },
    { 0x003397E0u, hle_sceDeci2ExRecv },
    { 0x00339818u, hle_sceDeci2ExSend },
    { 0x003398D0u, hle_kputs },
    { 0x00339970u, hle_sceSifInitCmd },
    { 0x00339BF0u, hle_sceSifExitCmd },
    { 0x0033A020u, hle_sceSifWriteBackDCache },
    { 0x0033B880u, hle_scePad2Init },
    { 0x0033B8C0u, hle_scePad2End },
    { 0x0033B928u, hle_scePad2CreateSocket },
    { 0x0033BA30u, hle_scePad2DeleteSocket },
    { 0x0033BA88u, hle_scePad2Read },
    { 0x0033BB60u, hle_scePad2GetButtonProfile },
    { 0x0033BC30u, hle_scePad2GetState },
    { 0x0033BE50u, hle_scePad2InitDmaDBuff },
    { 0x0033BEC8u, hle_scePad2LinkDriver },
    { 0x0033BF20u, hle_scePad2GetSide },
    { 0x0033BF88u, hle_scePad2GetSide2 },
    { 0x0033BFF0u, hle_scePad2CheckDma },
    { 0x0033C050u, hle_scePad2SetButtonOrder },
    { 0x0033C138u, hle_sceVibGetProfile },
    { 0x0033DAA8u, hle_sceCdCallback },
    { 0x0033DC80u, hle_sceCdInitEeCB },
    { 0x0033DF60u, hle_sceCdPOffCallback },
    { 0x0033E0B0u, hle_sceCdLayerSearchFile },
    { 0x0033E3C8u, hle_sceCdSearchFile },
    { 0x0033E558u, hle_sceCdDiskReady },
    { 0x0033E5F0u, hle_sceCdSync },
    { 0x0033E690u, hle_sceCdSyncS },
    { 0x0033E920u, hle_sceCdInit },
    { 0x0033EDF8u, hle_sceCdDiskReady },
    { 0x0033F000u, hle_sceCdRead },
    { 0x0033F1E0u, hle_sceCdReadIOPm },
    { 0x0033F338u, hle_sceCdGetToc },
    { 0x0033F5C8u, hle_sceCdSeek },
    { 0x0033F730u, hle_sceCdGetError },
    { 0x0033F7C8u, hle_sceCdStatus },
    { 0x0033F880u, hle_sceCdBreak },
    { 0x0033F938u, hle_sceCdMmode },
};
const unsigned k_slus_20851_override_count =
    (unsigned)(sizeof(k_slus_20851_overrides) / sizeof(k_slus_20851_overrides[0]));

const ps2_cleanroom_binding k_slus_20851_hooks[] = {
    { 0x001140BCu, rn_tap_cr_sun_zsample_after },
    { 0x001146ACu, rn_tap_cr_sun_chain_after },
    { 0x00114788u, rn_tap_cr_sun_flare_after },
    { 0x001148ACu, rn_tap_cr_sun_ghost_after },
    { 0x00118BC8u, rn_tap_cr_sun_flare_enter },
    { 0x0011A888u, rn_tap_cr_sun_zsample_enter },
    { 0x0011AAF0u, rn_tap_cr_sun_chain_enter },
#ifdef __ANDROID__
    { 0x00126168u, hook_cam_touch_flight },
    { 0x001281B8u, hook_menu_player_control },
#endif
    { 0x001284D8u, slus_20851_hook_wingman_zoom_input },
    { 0x001342DCu, slus_20851_hook_wingman_zoom_hud },
    { 0x00134598u, rn_tap_cr_group_0 },
    { 0x00134EB0u, rn_tap_cr_group_1 },
    { 0x00135378u, rn_tap_cr_group_2 },
    { 0x001354D0u, rn_tap_cr_group_3 },
    { 0x00135928u, rn_tap_cr_group_4 },
    { 0x00135EC0u, rn_tap_cr_group_5 },
    { 0x00136330u, rn_tap_cr_group_6 },
    { 0x00136688u, rn_tap_cr_group_7 },
    { 0x00136A68u, rn_tap_cr_group_8 },
    { 0x00136E88u, rn_tap_cr_group_9 },
    { 0x00137010u, rn_tap_cr_group_10 },
    { 0x00137258u, rn_tap_cr_group_11 },
    { 0x00137C10u, rn_tap_cr_group_12 },
    { 0x00137DE8u, rn_tap_cr_target_item },
    { 0x00138A58u, rn_tap_cr_group_13 },
    { 0x00138C88u, rn_tap_cr_arrow_item },
    { 0x00139250u, rn_tap_cr_group_14 },
    { 0x0013DBD8u, rn_tap_cr_group_15 },
    { 0x0013DE38u, rn_tap_cr_group_16 },
    { 0x0013E300u, rn_tap_cr_group_17 },
    { 0x0013E6F8u, rn_tap_cr_group_18 },
    { 0x0013E920u, rn_tap_cr_group_19 },
    { 0x0013F660u, rn_tap_cr_group_20 },
    { 0x0013F878u, rn_tap_cr_group_21 },
    { 0x0013FB70u, rn_tap_cr_group_22 },
    { 0x00140780u, rn_tap_cr_group_23 },
    { 0x00140A20u, rn_tap_cr_group_24 },
    { 0x00140A78u, slus_20851_hook_wingman_static },
    { 0x001410D0u, rn_tap_cr_group_25 },
    { 0x00141478u, rn_tap_cr_group_26 },
    { 0x00141AC8u, rn_tap_cr_group_27 },
    { 0x00141EC8u, rn_tap_cr_group_28 },
    { 0x00142708u, rn_tap_cr_spw_saam },
    { 0x00142A38u, rn_tap_cr_group_29 },
    { 0x00142D2Cu, slus_20851_hook_ccip_ugb_x },
    { 0x00142F48u, rn_tap_cr_spw_rcl },
    { 0x001431E0u, rn_tap_cr_spw_bdsp },
    { 0x001435E0u, slus_20851_hook_ccip_bdsp_x },
    { 0x00143808u, rn_tap_cr_spw_rcam },
    { 0x00143B98u, rn_tap_cr_spw_ecmp },
    { 0x00143D00u, rn_tap_cr_spw_tls },
    { 0x00143E60u, rn_tap_cr_spw_gpb },
    { 0x001443A0u, slus_20851_hook_ccip_gpb_x },
#ifdef __ANDROID__
    { 0x00146568u, hook_radar_map_cycle },
#endif
    { 0x00149298u, rn_tap_cr_group_30 },
    { 0x00160698u, hook_mission_render },
    { 0x001B0680u, rn_tap_cr_sun_ghost_enter },
    { 0x001CFEE8u, hook_aspect_cloud_field },
    { 0x00206860u, hook_aspect_fx_scale_20851 },
#ifdef __ANDROID__
    { 0x00288D8Cu, hook_title_prompt_main },
    { 0x002B0390u, hook_title_prompt_arcade },
    { 0x002B8AA8u, hook_menu_tree_input },
    { 0x002CFFE0u, hook_menu_tree_draw_item },
    { 0x002D2B50u, hook_menu_tree_draw_begin },
    { 0x002D2C18u, hook_menu_tree_draw_end },
#endif
    { 0x002D6E00u, rn_tap_cr_group_31 },
    { 0x002E6068u, hook_radio_queue },
    { 0x002E6F50u, hook_radio_request },
    { 0x002E7B70u, hook_radio_select },
    { 0x00310450u, slus_20851_hook_slerp_clamp_dot },
    { 0x0031CF00u, hook_scene },
    { 0x0031CF88u, hook_scene_next },
    { 0x00320098u, rn_tap_cr_db_open },
    { 0x003200D8u, rn_tap_cr_db_close },
    { 0x00320538u, rn_tap_cr_ot_open },
    { 0x003265E8u, hook_aspect_flush },
    { 0x003292B8u, hook_aspect_viewscreen },
    { 0x00329A90u, hook_aspect_clipscreen },
    { 0x0032A808u, slus_20851_hook_slerp_clamp_dot },
    { 0x0032B3F0u, rn_tap_cr_2d_0 },
    { 0x0032B5B0u, rn_tap_cr_2d_1 },
    { 0x0032B650u, rn_tap_cr_2d_2 },
    { 0x0032B6F0u, rn_tap_cr_2d_3 },
    { 0x0032B850u, rn_tap_cr_2d_4 },
    { 0x0032B928u, rn_tap_cr_2d_5 },
    { 0x0034B998u, hook_sound_load },
    { 0x0035A974u, hook_file_open },
    { 0x0035B804u, hook_path_split },
    { 0x0035ED24u, hook_dev_lookup },
    { 0x00372570u, ps2_cleanroom_hook_acosf_clamp_domain },
};
const unsigned k_slus_20851_hook_count =
    (unsigned)(sizeof(k_slus_20851_hooks) / sizeof(k_slus_20851_hooks[0]));

const ps2_symbol k_slus_20851_symbols[] = {
#ifdef __ANDROID__
    { 0x00126168u, "hook_cam_touch_flight" },
    { 0x001281B8u, "hook_menu_player_control" },
#endif
    { 0x001284D8u, "hook_wingman_zoom_input" },
    { 0x001342DCu, "hook_wingman_zoom_hud" },
    { 0x00140A78u, "hook_wingman_static" },
    { 0x00142D2Cu, "hook_ccip_ugb_x" },
    { 0x001435E0u, "hook_ccip_bdsp_x" },
    { 0x001443A0u, "hook_ccip_gpb_x" },
#ifdef __ANDROID__
    { 0x00146568u, "hook_radar_map_cycle" },
#endif
    { 0x00160698u, "hook_mission_render" },
    { 0x001CFEE8u, "hook_aspect_cloud_field" },
    { 0x00206860u, "hook_aspect_fx_scale_20851" },
#ifdef __ANDROID__
    { 0x00288D8Cu, "hook_title_prompt_main" },
    { 0x002B0390u, "hook_title_prompt_arcade" },
    { 0x002B8AA8u, "hook_menu_tree_input" },
    { 0x002CFFE0u, "hook_menu_tree_draw_item" },
    { 0x002D2B50u, "hook_menu_tree_draw_begin" },
    { 0x002D2C18u, "hook_menu_tree_draw_end" },
#endif
    { 0x002E6068u, "hook_radio_queue" },
    { 0x002E6F50u, "hook_radio_request" },
    { 0x002E7B70u, "hook_radio_select" },
    { 0x00310450u, "hook_slerp_clamp_dot_3102B0" },
    { 0x0031CF00u, "hook_scene" },
    { 0x0031CF88u, "hook_scene_next" },
    { 0x0032A808u, "hook_slerp_clamp_dot_32A6B0" },
    { 0x0032FF68u, "write" },
    { 0x00331320u, "sceSifInitRpc" },
    { 0x003314C0u, "sceSifExitRpc" },
    { 0x00331800u, "sceSifGetOtherData" },
    { 0x00331AB8u, "sceSifBindRpc" },
    { 0x00331C88u, "sceSifCallRpc" },
    { 0x00331E80u, "sceSifCheckStatRpc" },
    { 0x00331EC0u, "sceSifSetRpcQueue" },
    { 0x00335AC8u, "sceSifInitIopHeap" },
    { 0x00335B50u, "sceSifAllocIopHeap" },
    { 0x00335BC0u, "sceSifAllocSysMemory" },
    { 0x00335C40u, "sceSifFreeSysMemory" },
    { 0x00335CB8u, "sceSifFreeIopHeap" },
    { 0x00335DC8u, "sceSifQueryMemSize" },
    { 0x00335E38u, "sceSifQueryMaxFreeMemSize" },
    { 0x00335EA8u, "sceSifQueryTotalFreeMemSize" },
    { 0x003361A8u, "sceSifLoadFileReset" },
    { 0x003363E8u, "sceSifStopModule" },
    { 0x003365F0u, "sceSifUnloadModule" },
    { 0x00336680u, "sceSifSearchModuleByName" },
    { 0x00336720u, "sceSifSearchModuleByAddress" },
    { 0x003367B0u, "sceSifLoadModuleBuffer" },
    { 0x003367D0u, "sceSifLoadStartModuleBuffer" },
    { 0x00336A18u, "sceSifLoadModule" },
    { 0x00336A38u, "sceSifLoadStartModule" },
    { 0x00336B60u, "sceSifLoadElfPart" },
    { 0x00336B80u, "sceSifLoadElf" },
    { 0x00336D78u, "sceSifResetIop" },
    { 0x00336ED0u, "sceSifIsAliveIop" },
    { 0x00336EF8u, "sceSifSyncIop" },
    { 0x00336F48u, "sceSifRebootIop" },
    { 0x003396C0u, "sceDeci2Open" },
    { 0x00339708u, "sceDeci2Close" },
    { 0x00339730u, "sceDeci2ReqSend" },
    { 0x00339760u, "sceDeci2Poll" },
    { 0x003397E0u, "sceDeci2ExRecv" },
    { 0x00339818u, "sceDeci2ExSend" },
    { 0x003398D0u, "kputs" },
    { 0x00339970u, "sceSifInitCmd" },
    { 0x00339BF0u, "sceSifExitCmd" },
    { 0x0033A020u, "sceSifWriteBackDCache" },
    { 0x0033B880u, "scePad2Init" },
    { 0x0033B8C0u, "scePad2End" },
    { 0x0033B928u, "scePad2CreateSocket" },
    { 0x0033BA30u, "scePad2DeleteSocket" },
    { 0x0033BA88u, "scePad2Read" },
    { 0x0033BB60u, "scePad2GetButtonProfile" },
    { 0x0033BC30u, "scePad2GetState" },
    { 0x0033BE50u, "scePad2InitDmaDBuff" },
    { 0x0033BEC8u, "scePad2LinkDriver" },
    { 0x0033BF20u, "scePad2GetSide" },
    { 0x0033BF88u, "scePad2GetSide2" },
    { 0x0033BFF0u, "scePad2CheckDma" },
    { 0x0033C050u, "scePad2SetButtonOrder" },
    { 0x0033C138u, "sceVibGetProfile" },
    { 0x0033DAA8u, "sceCdCallback" },
    { 0x0033DC80u, "sceCdInitEeCB" },
    { 0x0033DF60u, "sceCdPOffCallback" },
    { 0x0033E0B0u, "sceCdLayerSearchFile" },
    { 0x0033E3C8u, "sceCdSearchFile" },
    { 0x0033E558u, "sceCdDiskReady" },
    { 0x0033E5F0u, "sceCdSync" },
    { 0x0033E690u, "sceCdSyncS" },
    { 0x0033E920u, "sceCdInit" },
    { 0x0033EDF8u, "sceCdNcmdDiskReady" },
    { 0x0033F000u, "sceCdRead" },
    { 0x0033F1E0u, "sceCdReadIOPm" },
    { 0x0033F338u, "sceCdGetToc" },
    { 0x0033F5C8u, "sceCdSeek" },
    { 0x0033F730u, "sceCdGetError" },
    { 0x0033F7C8u, "sceCdStatus" },
    { 0x0033F880u, "sceCdBreak" },
    { 0x0033F938u, "sceCdMmode" },
    { 0x0034B998u, "hook_sound_load" },
    { 0x0035A974u, "hook_file_open" },
    { 0x0035B804u, "hook_path_split" },
    { 0x0035ED24u, "hook_dev_lookup" },
    { 0x00372570u, "hook_acosf_clamp_domain" },
};
const unsigned k_slus_20851_symbol_count =
    (unsigned)(sizeof(k_slus_20851_symbols) / sizeof(k_slus_20851_symbols[0]));
