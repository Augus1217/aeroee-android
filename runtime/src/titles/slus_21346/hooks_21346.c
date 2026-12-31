/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_title_profile.h"
#include "ps2_hle.h"
#include "ps2_aspect.h"
#include "ps2_perf.h"
#include "rn.h"
#ifdef __ANDROID__
#include "ps2_cam_touch.h"
#include "ps2_menu_touch.h"
#include "ps2_settings.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static _Atomic int g_21346_in_title = 0;
static _Atomic int g_21346_cswg_allow = 0;
#endif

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
            case 0x003CE4F0u: major = 18u; break; /* ModeMissionTitle */
            default:          major = 0u;  break;
            }
        }
    }

    u32 key = (major << 8) | (u32)ready;
    ps2_perf_note_scene(key);
    ps2_aspect_note_scene_direct(key, is_stage);
#ifdef __ANDROID__
    if (vptr != 0x003CD210u) {
        int smode = PS2_TOUCH_SCREEN_NORMAL;
        int is_boot_mc = 0;
        switch (vptr) {
        case 0x003CD130u: /* InitMode */
        case 0x003CE5E0u: /* CModeWakeLogo */
            smode = PS2_TOUCH_SCREEN_BOOT;
            break;
        case 0x003CEA30u: /* CModeWakeMemorycard */
            smode = PS2_TOUCH_SCREEN_BOOT;
            is_boot_mc = 1;
            break;
        case 0x003CEF00u: /* CModeTitle */
            smode = PS2_TOUCH_SCREEN_TITLE;
            break;
        case 0x003CE498u: /* ModeMoviePlay */
        case 0x003CE460u: /* ModeMovieViewer */
        case 0x003D5EA0u: /* ModeBriefingMovie */
        case 0x003CF390u: /* CModeCM */
        case 0x003CE4F0u: /* ModeMissionTitle */
            smode = PS2_TOUCH_SCREEN_FMV;
            break;
        default:
            smode = PS2_TOUCH_SCREEN_NORMAL;
            break;
        }
        atomic_store_explicit(&g_21346_in_title, (vptr == 0x003CEF00u) ? 1 : 0, memory_order_relaxed);
        ps2_menu_touch_note_scene_direct(smode, 0, is_boot_mc);
        if (vptr == 0x003CE4F0u) {
            ps2_menu_touch_clear_transition();
        }
        int cswg_allow = 0;
        if (smode == PS2_TOUCH_SCREEN_NORMAL && !is_stage) {
            switch (vptr) {
            case 0x003CF820u: /* ModeGameControl */
            case 0x003D8B98u: /* ModeGameControlVS */
            case 0x003CF9C8u: /* ModeDebrief */
            case 0x003CFB28u: /* ModeDebriefVS */
            case 0x003CE238u: /* CModeAircraftSelect */
            case 0x003CD190u: /* CModeAircraftSelectVS2 */
            case 0x003CD1D0u: /* CModeAircraftSelectVS1 */
            case 0x003CE560u: /* ModeShop */
            case 0x003D0A30u: /* CModeAircraftDataCampaign */
            case 0x003D0E98u: /* CModeAircraftData */
            case 0x003D8298u: /* CModeSceneViewerCampaign */
            case 0x003D86F0u: /* CModeSceneViewer */
            case 0x003CD8B8u: /* CModeBriefing */
                cswg_allow = 0;
                break;
            default:
                cswg_allow = 1;
                break;
            }
        }
        atomic_store_explicit(&g_21346_cswg_allow, cswg_allow, memory_order_relaxed);
        if (smode == PS2_TOUCH_SCREEN_NORMAL && !cswg_allow) {
            ps2_menu_touch_clear_transition();
        }
    }
#endif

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

static void slus_21346_hook_option_set_aspect(ps2_ctx *ctx) {
    u32 argp = ctx->r[7].uw[0]; /* a3 -> ActionScript argument slot */
    if (argp < 0x00100000u || argp + 4u >= PS2_RAM_SIZE) return;
    u32 req = ps2_r32(argp);
    if (req != 0u) {
        ps2_w32(argp, 0u);
        ps2_aspect_note_guest_16_9_cleared(0x0014E370u, req);
    }
}

static void slus_21346_hook_save_aspect_apply(ps2_ctx *ctx) {
    u32 req = ctx->r[16].uw[0]; /* s0 before sb s0, 36(v0) -> 0x003FFBC4 */
    if (req != 0u) {
        ctx->r[16].ud[0] = 0u;
        ps2_aspect_note_guest_16_9_cleared(0x0028AC5Cu, req);
    }
}

static void slus_21346_hook_set_aspect(ps2_ctx *ctx) {
    u32 req = ps2_arg(ctx, 1);
    if (req != 0u) {
        ctx->r[5].ud[0] = 0u;
        ps2_aspect_note_guest_16_9_cleared(0x002BFED8u, req);
    }
}

static void slus_21346_hook_ccip_s0_x(ps2_ctx *ctx) {
    ctx->r[16].sd[0] = (s64)ps2_aspect_compress_hud_x(ctx->r[16].sw[0]);
}

static void slus_21346_hook_ccip_s1_x(ps2_ctx *ctx) {
    ctx->r[17].sd[0] = (s64)ps2_aspect_compress_hud_x(ctx->r[17].sw[0]);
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

#ifdef __ANDROID__
static float rd_f32_21346(u32 addr) {
    u32 bits = ps2_r32(addr);
    float v = 0.0f;
    memcpy(&v, &bits, sizeof(v));
    return v;
}

static void wr_f32_21346(u32 addr, float v) {
    u32 bits = 0u;
    memcpy(&bits, &v, sizeof(bits));
    ps2_w32(addr, bits);
}

static void slus_21346_hook_cam_touch_flight(ps2_ctx *ctx) {
    u32 s2 = ctx->r[18].uw[0];
    u32 s5 = ctx->r[21].uw[0];
    u32 s7 = ctx->r[23].uw[0];

    if (s2 < 0x00100000u || s2 + 344u >= PS2_RAM_SIZE) return;
    ps2_menu_touch_note_flight_active();

    ps2_cam_flight_frame fr;
    memset(&fr, 0, sizeof(fr));
    fr.cam_ptr = s2;
    fr.view_mode = (int)ps2_r8(s2 + 334u);
    fr.on_ground = (int)ps2_r8(s2 + 341u);
    fr.target_look = (s5 != 0u) ? 1 : 0;
    fr.locked = (s7 != 0u || (ps2_r8(s2 + 335u) & 1u) != 0u) ? 1 : 0;
    fr.game_pitch_rad = rd_f32_21346(s2 + 240u);
    fr.game_yaw_rad = rd_f32_21346(s2 + 244u);
    fr.has_cockpit_curve = 1;
    fr.down_center_deg = rd_f32_21346(s2 + 36u);
    fr.pos_mid_yaw_deg = rd_f32_21346(s2 + 40u);
    fr.pos_down_mid_deg = rd_f32_21346(s2 + 44u);
    fr.max_pos_yaw_deg = rd_f32_21346(s2 + 60u);
    fr.pos_down_end_deg = rd_f32_21346(s2 + 64u);
    fr.neg_mid_yaw_deg = rd_f32_21346(s2 + 80u);
    fr.neg_down_mid_deg = rd_f32_21346(s2 + 84u);
    fr.max_neg_yaw_deg = rd_f32_21346(s2 + 100u);
    fr.neg_down_end_deg = rd_f32_21346(s2 + 104u);

    float out_p = 0.0f, out_y = 0.0f;
    if (ps2_cam_touch_step_flight(&fr, &out_p, &out_y)) {
        wr_f32_21346(s2 + 240u, out_p);
        wr_f32_21346(s2 + 244u, out_y);
    }
}

static void slus_21346_hook_radar_map_cycle(ps2_ctx *ctx) {
    u32 radar = ctx->r[4].uw[0];
    if (radar < 0x00100000u || radar + 884u >= PS2_RAM_SIZE) return;

    u32 frame_cnt = ps2_r32(radar + 760u);
    float zoom = rd_f32_21346(radar + 768u);
    if (!isfinite(zoom)) zoom = 0.0f;
    float raw_f12 = ctx->f[12].f;
    int pressed = (isfinite(raw_f12) && raw_f12 > 0.5f) ? 1 : 0;
    int mode = 0;

    if (ps2_radar_map_step(frame_cnt <= 2u, zoom, pressed, &mode)) {
        /* Route through native analog pressure zoom engine (radar+240 == 1): 0% / 50% / 100%. */
        ps2_w8(radar + 240u, 1u);
        ctx->f[12].f = (mode == 0) ? 0.0f : (mode == 1) ? 0.50f : 1.0f;
    }
}

static void slus_21346_hook_title_prompt(ps2_ctx *ctx); /* defined below after s_swg */

/* ---- Phase 4A: NMissionControl::NMenu in-mission direct touch ---- */
static u32     s_21346_menu_root = 0u;
static int     s_21346_menu_nesting = 0;
static int     s_21346_menu_depth = -1;
static int     s_21346_menu_pending = 0;
static uint8_t s_21346_menu_item_depth = 0u;
static uint8_t s_21346_menu_item_idx = 0u;
static uint8_t s_21346_menu_item_sel = 0u;
static u32     s_21346_menu_item_level = 0u;
static u32     s_21346_menu_item_node = 0u;
static u32     s_21346_menu_item_id = 0u;

static void slus_21346_hook_menu_update(ps2_ctx *ctx) {
    u32 menu = ctx->r[4].uw[0];
    if (menu < 0x00100000u || menu + 608u >= PS2_RAM_SIZE) return;
    u32 root = ps2_r32(menu + 64u);
    if (root < 0x00100000u || root + 84u >= PS2_RAM_SIZE) return;

    u32 cur = root;
    int depth = 0;
    for (int lvl = 0; lvl < 8; lvl++) {
        u8 cnt = ps2_r8(cur + 82u);
        if (cnt == 0u || cnt > 16u) break;
        u32 open_child = 0u;
        for (u8 i = 0; i < cnt; i++) {
            u32 ch = ps2_r32(cur + 4u + 4u * (u32)i);
            if (ch < 0x00100000u || ch + 84u >= PS2_RAM_SIZE) continue;
            if (ps2_r8(ch + 81u) != 0u) {
                open_child = ch;
                break;
            }
        }
        if (open_child != 0u) {
            cur = open_child;
            depth++;
        } else {
            break;
        }
    }

    u8 cnt = ps2_r8(cur + 82u);
    if (cnt == 0u || cnt > 16u) return;
    int sel = 0;
    for (u8 i = 0; i < cnt; i++) {
        u32 ch = ps2_r32(cur + 4u + 4u * (u32)i);
        if (ch < 0x00100000u || ch + 84u >= PS2_RAM_SIZE) continue;
        if (ps2_r8(ch + 80u) != 0u) {
            sel = (int)i;
            break;
        }
    }
    ps2_menu_touch_publish_input(menu, depth, (int)cnt - 1, sel, 1);
    ps2_menu_touch_set_jump_mode(PS2_MENU_JUMP_NONE);
}

static int slus_21346_find_node_depth(u32 root, u32 target) {
    u32 cur = root;
    for (int d = 0; d < 8; d++) {
        if (cur == target) return d;
        if (cur < 0x00100000u || cur + 84u >= PS2_RAM_SIZE) break;
        u8 cnt = ps2_r8(cur + 82u);
        if (cnt == 0u || cnt > 16u) break;
        u32 next = 0u;
        for (u8 i = 0; i < cnt; i++) {
            u32 ch = ps2_r32(cur + 4u + 4u * (u32)i);
            if (ch < 0x00100000u || ch + 84u >= PS2_RAM_SIZE) continue;
            if (ch == target) return d + 1;
            if (ps2_r8(ch + 81u) != 0u) next = ch;
        }
        if (!next) break;
        cur = next;
    }
    return 0;
}

static void slus_21346_hook_menu_draw_enter(ps2_ctx *ctx) {
    u32 menu = ctx->r[4].uw[0];
    u32 node = ctx->r[6].uw[0];
    if (menu < 0x00100000u || menu + 68u >= PS2_RAM_SIZE) return;
    if (node < 0x00100000u || node + 84u >= PS2_RAM_SIZE) return;
    u32 root = ps2_r32(menu + 64u);
    if (s_21346_menu_nesting <= 0) {
        int start_depth = slus_21346_find_node_depth(root, node);
        s_21346_menu_nesting = 1;
        s_21346_menu_root = node;
        s_21346_menu_depth = start_depth;
        s_21346_menu_pending = 0;
        ps2_menu_touch_draw_begin(start_depth);
    } else if (s_21346_menu_nesting < 8) {
        s_21346_menu_nesting++;
        s_21346_menu_depth++;
    }
}

static void slus_21346_hook_menu_draw_pre_item(ps2_ctx *ctx) {
    if (s_21346_menu_depth < 0) return;
    u32 parent   = ctx->r[20].uw[0]; /* s4 */
    u32 child    = ctx->r[16].uw[0]; /* s0 */
    u32 idx      = ctx->r[19].uw[0]; /* s3 (0-based) */
    u32 has_open = ctx->r[23].uw[0]; /* s7 */
    if (child < 0x00100000u || child + 84u >= PS2_RAM_SIZE) return;

    s_21346_menu_pending    = 1;
    s_21346_menu_item_depth = (uint8_t)s_21346_menu_depth;
    s_21346_menu_item_idx   = (uint8_t)(idx & 0xFFu);
    s_21346_menu_item_sel   = (!has_open && ps2_r8(child + 80u) != 0u) ? 1u : 0u;
    s_21346_menu_item_level = parent;
    s_21346_menu_item_node  = child;
    s_21346_menu_item_id    = ps2_r32(child + 68u);
}

static void slus_21346_hook_menu_draw_exit(ps2_ctx *ctx) {
    (void)ctx;
    s_21346_menu_pending = 0;
    if (s_21346_menu_nesting > 0) {
        s_21346_menu_nesting--;
        if (s_21346_menu_nesting == 0) {
            ps2_menu_touch_draw_end();
            s_21346_menu_depth = -1;
            s_21346_menu_root = 0u;
        } else {
            s_21346_menu_depth--;
        }
    }
}

static void slus_21346_emit_menu_item(s32 x, s32 y, u32 sp) {
    if (!s_21346_menu_pending) return;
    s_21346_menu_pending = 0;
    if (sp < 0x00100000u || sp + 104u >= PS2_RAM_SIZE) return;
    s32 max_w = (s32)ps2_r32(sp + 96u);
    if (max_w < 8 || max_w > 512) return;

    float gx0 = (float)(x - 8);
    float gy0 = (float)(y - 5);
    float gx1 = (float)(x + max_w + 8);
    float gy1 = (float)(y + 16);
    ps2_aspect_state ast;
    ps2_aspect_ee_current(&ast);
    if (ast.mode != PS2_SCENE_ASPECT_4_3 && ast.k_horiz > 1.001f &&
        ast.inv_k > 0.1f && ast.inv_k < 1.0f) {
        const float cx = 256.5f;
        gx0 = cx + (gx0 - cx) * ast.inv_k;
        gx1 = cx + (gx1 - cx) * ast.inv_k;
    }
    char lbl[32];
    snprintf(lbl, sizeof(lbl), "m_%u_%u",
             (unsigned)s_21346_menu_item_depth,
             (unsigned)s_21346_menu_item_id);
    ps2_menu_touch_draw_add_item(s_21346_menu_item_depth,
                                 s_21346_menu_item_idx,
                                 1u,
                                 s_21346_menu_item_sel,
                                 gx0, gy0, gx1, gy1,
                                 s_21346_menu_item_level,
                                 s_21346_menu_item_node,
                                 lbl);
}

static void slus_21346_hook_menu_draw_item_base(ps2_ctx *ctx) {
    slus_21346_emit_menu_item((s32)ctx->r[23].uw[0], (s32)ctx->r[17].uw[0], ctx->r[29].uw[0]);
}

static void slus_21346_hook_menu_draw_item_pause(ps2_ctx *ctx) {
    slus_21346_emit_menu_item((s32)ctx->r[23].uw[0], (s32)ctx->r[30].uw[0], ctx->r[29].uw[0]);
}

/* ---- Phase 4B: Front-end CSWG FocusRule + ButtonController direct touch ---- */
typedef struct {
    float m00, m01, m10, m11, tx, ty;
} swg_mat2d_t;

static swg_mat2d_t swg_mat2d_identity(void) {
    swg_mat2d_t m = { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f };
    return m;
}

static swg_mat2d_t swg_mat2d_load(u32 addr) {
    if (addr < 0x00100000u || addr + 64u >= PS2_RAM_SIZE) return swg_mat2d_identity();
    swg_mat2d_t m;
    m.m00 = rd_f32_21346(addr + 0u);
    m.m01 = rd_f32_21346(addr + 4u);
    m.m10 = rd_f32_21346(addr + 16u);
    m.m11 = rd_f32_21346(addr + 20u);
    m.tx  = rd_f32_21346(addr + 48u);
    m.ty  = rd_f32_21346(addr + 52u);
    if (!isfinite(m.m00) || !isfinite(m.m01) || !isfinite(m.m10) ||
        !isfinite(m.m11) || !isfinite(m.tx)  || !isfinite(m.ty)) {
        return swg_mat2d_identity();
    }
    return m;
}

static swg_mat2d_t swg_mat2d_mul(swg_mat2d_t a, swg_mat2d_t b) {
    swg_mat2d_t c;
    c.m00 = a.m00 * b.m00 + a.m10 * b.m01;
    c.m01 = a.m01 * b.m00 + a.m11 * b.m01;
    c.m10 = a.m00 * b.m10 + a.m10 * b.m11;
    c.m11 = a.m01 * b.m10 + a.m11 * b.m11;
    c.tx  = a.m00 * b.tx  + a.m10 * b.ty  + a.tx;
    c.ty  = a.m01 * b.tx  + a.m11 * b.ty  + a.ty;
    return c;
}

static u32 swg_get_place_mat(u32 movie, u32 place) {
    if (movie < 0x00100000u || movie + 36u >= PS2_RAM_SIZE) return 0u;
    u32 data = ps2_r32(movie + 32u);
    if (data < 0x00100000u || data + 12u >= PS2_RAM_SIZE) return 0u;
    u32 base    = ps2_r32(data);
    u32 mat_tbl = ps2_r32(data + 8u);
    if (base < 0x00100000u || mat_tbl < 0x00100000u) return 0u;
    for (int hop = 0; hop < 4; hop++) {
        if (place < 0x00100000u || place + 20u >= PS2_RAM_SIZE) return 0u;
        u32 cmd = ps2_r32(place);
        if (cmd == 0u || cmd == 1u) {
            place = base + ps2_r32(place + 8u);
            continue;
        }
        if (cmd == 2u) {
            u32 idx = ps2_r32(place + 12u);
            u32 addr = mat_tbl + (idx << 6);
            return (addr >= 0x00100000u && addr + 64u < PS2_RAM_SIZE) ? addr : 0u;
        }
        if (cmd == 3u) {
            u32 idx = ps2_r32(place + 8u);
            u32 addr = mat_tbl + (idx << 6);
            return (addr >= 0x00100000u && addr + 64u < PS2_RAM_SIZE) ? addr : 0u;
        }
        if (cmd == 4u || cmd == 5u) {
            u32 idx = ps2_r32(place + 16u);
            u32 addr = mat_tbl + (idx << 6);
            return (addr >= 0x00100000u && addr + 64u < PS2_RAM_SIZE) ? addr : 0u;
        }
        break;
    }
    return 0u;
}

static int swg_get_name(u32 swg_data, u32 kind, u32 idx, char *out, size_t out_sz) {
    if (!out || out_sz < 2u) return 0;
    out[0] = '\0';
    if (swg_data < 0x00100000u || swg_data + 220u >= PS2_RAM_SIZE) return 0;
    u32 swg_base = ps2_r32(swg_data);
    u32 tbl_off  = 116u + kind * 12u;
    u32 t_start  = ps2_r32(swg_data + tbl_off);
    u32 t_end    = ps2_r32(swg_data + tbl_off + 4u);
    if (swg_base < 0x00100000u || t_start < 0x00100000u || t_end <= t_start || t_end >= PS2_RAM_SIZE) {
        return 0;
    }
    u32 tbl_cnt = (t_end - t_start) / 4u;
    if (idx >= tbl_cnt) return 0;
    u32 str_off = ps2_r32(t_start + idx * 4u);
    u32 addr = swg_base + str_off;
    if (addr < 0x00100000u || addr >= PS2_RAM_SIZE) return 0;
    size_t pos = 0;
    for (u32 i = 0; i + 1u < (u32)out_sz && addr + i < PS2_RAM_SIZE; i++) {
        u8 ch = ps2_r8(addr + i);
        if (ch == 0u) break;
        if (ch < 0x20u || ch > 0x7Eu) return 0;
        out[pos++] = (char)ch;
    }
    out[pos] = '\0';
    return pos > 0u;
}

typedef struct {
    int  kind; /* 0=other, 1=str, 2=int, 3=path */
    int  ival;
    int  nseg;
    char path[8][32];
} swg_bc_val_t;

static int swg_find_visual_path_in_bc(u32 swg_data, u32 bc_addr, char segs[8][32], int *out_nseg) {
    if (bc_addr < 0x00100000u || bc_addr + 8u >= PS2_RAM_SIZE) return 0;
    swg_bc_val_t stk[32];
    int sp = 0;
    char eq_var[32];
    int  eq_val = -1;
    int  has_eq = 0;
    eq_var[0] = '\0';
    u32 pc = bc_addr;
    for (int step = 0; step < 160 && pc + 4u < PS2_RAM_SIZE; step++) {
        u32 op = ps2_r32(pc);
        pc += 4u;
        if (op == 0u) break;
        if (op == 0x2Eu) { /* ActionPush */
            if (pc + 4u >= PS2_RAM_SIZE) break;
            u32 nbytes = ps2_r32(pc);
            pc += 4u;
            if (nbytes > 256u) break;
            u32 end = pc + (nbytes & ~3u);
            if (end >= PS2_RAM_SIZE) break;
            while (pc + 4u <= end) {
                u32 t = ps2_r32(pc);
                pc += 4u;
                swg_bc_val_t v;
                memset(&v, 0, sizeof(v));
                if (t == 0u) {
                    if (pc + 4u > end) break;
                    u32 sidx = ps2_r32(pc);
                    pc += 4u;
                    if (swg_get_name(swg_data, 7u, sidx, v.path[0], sizeof(v.path[0]))) {
                        v.kind = 1;
                        v.nseg = 1;
                    }
                } else if (t == 1u) {
                    if (pc + 4u > end) break;
                    float fv = rd_f32_21346(pc);
                    pc += 4u;
                    if (isfinite(fv)) {
                        v.kind = 2;
                        v.ival = (int)fv;
                    }
                } else if (t == 7u) {
                    if (pc + 4u > end) break;
                    v.kind = 2;
                    v.ival = (int)ps2_r32(pc);
                    pc += 4u;
                } else if (t == 4u || t == 5u) {
                    if (pc + 4u > end) break;
                    pc += 4u;
                } else if (t == 6u) {
                    if (pc + 8u > end) break;
                    pc += 8u;
                } else if (t == 2u || t == 3u) {
                    /* null / undefined */
                } else {
                    break;
                }
                if (sp < 32) stk[sp++] = v;
            }
            pc = end;
        } else if (op == 0x19u) { /* ActionGetVariable */
            if (sp > 0 && stk[sp - 1].kind == 1) {
                stk[sp - 1].kind = 3;
                stk[sp - 1].nseg = 1;
            }
        } else if (op == 0x1Au || op == 0x37u) { /* ActionSetVariable / ActionDefineLocal */
            if (sp >= 2) {
                sp--; /* val */
                swg_bc_val_t name = stk[--sp];
                if (has_eq && name.kind == 1 && strcmp(name.path[0], eq_var) == 0) {
                    has_eq = 0;
                }
            } else {
                sp = 0;
            }
        } else if (op == 0x44u) { /* ActionEquals2 */
            swg_bc_val_t z;
            memset(&z, 0, sizeof(z));
            if (sp >= 2) {
                swg_bc_val_t rhs = stk[--sp];
                swg_bc_val_t lhs = stk[--sp];
                if (lhs.kind == 3 && lhs.nseg == 1 && rhs.kind == 2) {
                    memcpy(eq_var, lhs.path[0], sizeof(eq_var));
                    eq_val = rhs.ival;
                    has_eq = 1;
                } else if (rhs.kind == 3 && rhs.nseg == 1 && lhs.kind == 2) {
                    memcpy(eq_var, rhs.path[0], sizeof(eq_var));
                    eq_val = lhs.ival;
                    has_eq = 1;
                }
            } else {
                sp = 0;
            }
            if (sp < 32) stk[sp++] = z;
        } else if (op == 0x42u) { /* ActionAdd2 */
            swg_bc_val_t res;
            memset(&res, 0, sizeof(res));
            if (sp >= 2) {
                swg_bc_val_t rhs = stk[--sp];
                swg_bc_val_t lhs = stk[--sp];
                if (lhs.kind == 1 && rhs.kind == 3 && rhs.nseg == 1 &&
                    has_eq && strcmp(rhs.path[0], eq_var) == 0) {
                    snprintf(res.path[0], sizeof(res.path[0]), "%s%d", lhs.path[0], eq_val);
                    res.kind = 1;
                    res.nseg = 1;
                } else if (lhs.kind == 1 && rhs.kind == 2) {
                    snprintf(res.path[0], sizeof(res.path[0]), "%s%d", lhs.path[0], rhs.ival);
                    res.kind = 1;
                    res.nseg = 1;
                } else if (lhs.kind == 1 && rhs.kind == 1) {
                    snprintf(res.path[0], sizeof(res.path[0]), "%s%s", lhs.path[0], rhs.path[0]);
                    res.kind = 1;
                    res.nseg = 1;
                }
            } else {
                sp = 0;
            }
            if (sp < 32) stk[sp++] = res;
        } else if (op == 0x49u) { /* ActionGetMember */
            if (sp >= 2) {
                swg_bc_val_t m = stk[--sp];
                swg_bc_val_t o = stk[--sp];
                if (o.kind == 3 && m.kind == 1 && o.nseg < 8) {
                    memcpy(o.path[o.nseg], m.path[0], 32);
                    o.nseg++;
                    stk[sp++] = o;
                } else {
                    swg_bc_val_t z;
                    memset(&z, 0, sizeof(z));
                    stk[sp++] = z;
                }
            }
        } else if (op == 0x4Du) { /* ActionCallMethod */
            if (sp >= 3) {
                swg_bc_val_t meth = stk[--sp];
                swg_bc_val_t obj  = stk[--sp];
                swg_bc_val_t argc = stk[--sp];
                int narg = (argc.kind == 2 && argc.ival > 0) ? argc.ival : 0;
                if (narg > sp) narg = sp;
                const swg_bc_val_t *arg0 = (narg >= 1 && sp >= 1) ? &stk[sp - 1] : NULL;
                int skip_normal = (has_eq && arg0 && arg0->kind == 1 &&
                                   strcmp(arg0->path[0], "normal") == 0);
                sp -= narg;
                if (!skip_normal && obj.kind == 3 && obj.nseg >= 2 && meth.kind == 1 &&
                    (strcmp(meth.path[0], "gotoAndStop") == 0 ||
                     strcmp(meth.path[0], "gotoAndPlay") == 0)) {
                    const char *last = obj.path[obj.nseg - 1];
                    if (strncmp(last, "target_", 7) != 0 &&
                        strncmp(last, "cur_", 4) != 0 &&
                        strcmp(last, "cur") != 0 &&
                        strncmp(last, "help", 4) != 0 &&
                        strncmp(last, "info", 4) != 0 &&
                        strcmp(last, "contents") != 0 &&
                        strcmp(last, "mcA") != 0 &&
                        strcmp(last, "mcB") != 0 &&
                        strcmp(last, "mcC") != 0 &&
                        strcmp(obj.path[0], "SWG") != 0) {
                        for (int k = 0; k < obj.nseg; k++) {
                            memcpy(segs[k], obj.path[k], 32);
                        }
                        *out_nseg = obj.nseg;
                        return 1;
                    }
                }
                swg_bc_val_t z;
                memset(&z, 0, sizeof(z));
                if (sp < 32) stk[sp++] = z;
            }
        } else if (op == 0x3Du) { /* ActionCallFunction */
            if (sp >= 2) {
                sp--; /* fn */
                swg_bc_val_t argc = stk[--sp];
                int narg = (argc.kind == 2 && argc.ival > 0) ? argc.ival : 0;
                if (narg > sp) narg = sp;
                sp -= narg;
            } else {
                sp = 0;
            }
            swg_bc_val_t z;
            memset(&z, 0, sizeof(z));
            if (sp < 32) stk[sp++] = z;
        } else if (op == 0x13u || op == 0x4Bu || op == 0x4Cu) { /* Not / Inc / Dec */
            swg_bc_val_t z;
            memset(&z, 0, sizeof(z));
            if (sp > 0) stk[sp - 1] = z;
        } else if (op == 0x5Cu || op == 0x0Fu || op == 0x10u || op == 0x11u ||
                   op == 0x12u || op == 0x45u || op == 0x46u || op == 0x47u || op == 0x48u) {
            swg_bc_val_t z;
            memset(&z, 0, sizeof(z));
            if (sp >= 2) sp -= 2;
            else sp = 0;
            if (sp < 32) stk[sp++] = z;
        } else if (op == 0x17u) { /* Pop */
            if (sp > 0) sp--;
        } else if (op == 0x4Au) { /* SetMember */
            if (sp >= 3) sp -= 3;
            else sp = 0;
        } else if (op == 0x2Fu) { /* ActionJump */
            pc += 4u;
            has_eq = 0;
        } else if (op == 0x32u) { /* ActionIf */
            if (sp > 0) sp--;
            pc += 4u;
        } else if (op == 0x34u || op == 0x35u) { /* Jump / If */
            pc += 4u;
        }
    }
    return 0;
}

static u32 swg_resolve_btn_visual_mc(u32 swg_data, u32 root_mov, u32 btn_mov, u32 btn_addr) {
    if (btn_addr < 0x00100000u || btn_addr + 24u >= PS2_RAM_SIZE) return 0u;
    u32 act_s = ps2_r32(btn_addr + 16u);
    u32 act_e = ps2_r32(btn_addr + 20u);
    if (act_s < 0x00100000u || act_e <= act_s || act_e >= PS2_RAM_SIZE) return 0u;
    u32 nev = (act_e - act_s) / 8u;
    if (nev == 0u || nev > 16u) return 0u;
    u32 swg_base = ps2_r32(swg_data);
    if (swg_base < 0x00100000u || swg_base >= PS2_RAM_SIZE) return 0u;

    static const u32 k_ev_order[3] = { 0x00000800u, 0x00000400u, 0x00000100u };
    char segs[8][32];
    int nseg = 0;
    int found_path = 0;
    for (int ei = 0; ei < 3 && !found_path; ei++) {
        u32 want = k_ev_order[ei];
        for (u32 k = 0; k < nev; k++) {
            u32 ev = ps2_r32(act_s + k * 8u);
            if (ev == want) {
                u32 off = ps2_r32(act_s + k * 8u + 4u);
                if (swg_find_visual_path_in_bc(swg_data, swg_base + off, segs, &nseg)) {
                    found_path = 1;
                    break;
                }
            }
        }
    }
    if (!found_path || nseg < 2) return 0u;

    u32 cur = root_mov;
    for (int k = 0; k < nseg; k++) {
        if (cur < 0x00100000u || cur + 240u >= PS2_RAM_SIZE) return 0u;
        if (strcmp(segs[k], "_root") == 0) {
            cur = root_mov;
            continue;
        }
        if (strcmp(segs[k], "_parent") == 0) {
            cur = ps2_r32(cur + 20u);
            continue;
        }
        if (strcmp(segs[k], "this") == 0) {
            cur = btn_mov;
            continue;
        }
        u32 ch = ps2_r32(cur + 232u);
        u32 first_match = 0u;
        u32 vis_match = 0u;
        for (int sib = 0; sib < 64 && ch >= 0x00100000u && ch + 220u < PS2_RAM_SIZE; sib++) {
            char nm[32];
            if (swg_get_name(swg_data, 3u, ps2_r32(ch + 208u), nm, sizeof(nm)) &&
                strcmp(nm, segs[k]) == 0) {
                if (!first_match) first_match = ch;
                if (ps2_r8(ch + 215u) != 0u) {
                    vis_match = ch;
                    break;
                }
            }
            ch = ps2_r32(ch + 28u);
        }
        cur = vis_match ? vis_match : first_match;
        if (!cur) return 0u;
    }
    return cur;
}

static int swg_find_aspect_call_in_bc(u32 swg_data, u32 bc_addr, int *out_arg) {
    if (bc_addr < 0x00100000u || bc_addr + 8u >= PS2_RAM_SIZE) return 0;
    swg_bc_val_t stk[16];
    int sp = 0;
    u32 pc = bc_addr;
    for (int step = 0; step < 128 && pc + 4u < PS2_RAM_SIZE; step++) {
        u32 op = ps2_r32(pc);
        pc += 4u;
        if (op == 0u) break;
        if (op == 0x2Eu) { /* ActionPush */
            if (pc + 4u >= PS2_RAM_SIZE) break;
            u32 nbytes = ps2_r32(pc);
            pc += 4u;
            if (nbytes > 256u) break;
            u32 end = pc + (nbytes & ~3u);
            if (end >= PS2_RAM_SIZE) break;
            while (pc + 4u <= end) {
                u32 t = ps2_r32(pc);
                pc += 4u;
                swg_bc_val_t v;
                memset(&v, 0, sizeof(v));
                if (t == 0u) {
                    if (pc + 4u > end) break;
                    u32 sidx = ps2_r32(pc);
                    pc += 4u;
                    if (swg_get_name(swg_data, 7u, sidx, v.path[0], sizeof(v.path[0]))) {
                        v.kind = 1;
                        v.nseg = 1;
                    }
                } else if (t == 1u) {
                    if (pc + 4u > end) break;
                    float fv = rd_f32_21346(pc);
                    pc += 4u;
                    if (isfinite(fv)) {
                        v.kind = 2;
                        v.ival = (int)fv;
                    }
                } else if (t == 4u) {
                    if (pc + 4u > end) break;
                    pc += 4u;
                } else if (t == 5u) {
                    if (pc + 4u > end) break;
                    v.kind = 2;
                    v.ival = (ps2_r32(pc) != 0u) ? 1 : 0;
                    pc += 4u;
                } else if (t == 6u) {
                    if (pc + 8u > end) break;
                    u64 bits = (u64)ps2_r32(pc) | ((u64)ps2_r32(pc + 4u) << 32);
                    double dv = 0.0;
                    memcpy(&dv, &bits, sizeof(dv));
                    pc += 8u;
                    if (isfinite(dv)) {
                        v.kind = 2;
                        v.ival = (int)dv;
                    }
                } else if (t == 7u) {
                    if (pc + 4u > end) break;
                    v.kind = 2;
                    v.ival = (int)ps2_r32(pc);
                    pc += 4u;
                } else if (t == 2u || t == 3u) {
                    /* null / undefined */
                } else {
                    break;
                }
                if (sp < 16) stk[sp++] = v;
            }
            pc = end;
        } else if (op == 0x19u) { /* ActionGetVariable */
            if (sp > 0 && stk[sp - 1].kind == 1) {
                stk[sp - 1].kind = 3;
                stk[sp - 1].nseg = 1;
            }
        } else if (op == 0x49u) { /* ActionGetMember */
            if (sp >= 2) {
                swg_bc_val_t m = stk[--sp];
                swg_bc_val_t o = stk[--sp];
                if (o.kind == 3 && m.kind == 1 && o.nseg < 8) {
                    memcpy(o.path[o.nseg], m.path[0], 32);
                    o.nseg++;
                    stk[sp++] = o;
                } else {
                    swg_bc_val_t z;
                    memset(&z, 0, sizeof(z));
                    stk[sp++] = z;
                }
            }
        } else if (op == 0x4Du) { /* ActionCallMethod */
            if (sp >= 3) {
                swg_bc_val_t meth = stk[--sp];
                swg_bc_val_t obj  = stk[--sp];
                swg_bc_val_t argc = stk[--sp];
                (void)obj;
                int narg = (argc.kind == 2 && argc.ival > 0) ? argc.ival : 0;
                if (narg > sp) narg = sp;
                if (meth.kind == 1 && strcmp(meth.path[0], "option_setAspect") == 0 && narg >= 1) {
                    if (stk[sp - 1].kind == 2) {
                        *out_arg = stk[sp - 1].ival;
                        return 1;
                    }
                }
                sp -= narg;
                swg_bc_val_t z;
                memset(&z, 0, sizeof(z));
                if (sp < 16) stk[sp++] = z;
            }
        } else if (op == 0x3Du) { /* ActionCallFunction */
            if (sp >= 2) {
                swg_bc_val_t fn   = stk[--sp];
                swg_bc_val_t argc = stk[--sp];
                int narg = (argc.kind == 2 && argc.ival > 0) ? argc.ival : 0;
                if (narg > sp) narg = sp;
                if (fn.kind == 1 && strcmp(fn.path[0], "option_setAspect") == 0 && narg >= 1) {
                    if (stk[sp - 1].kind == 2) {
                        *out_arg = stk[sp - 1].ival;
                        return 1;
                    }
                }
                sp -= narg;
                swg_bc_val_t z;
                memset(&z, 0, sizeof(z));
                if (sp < 16) stk[sp++] = z;
            }
        } else if (op == 0x17u) { /* Pop */
            if (sp > 0) sp--;
        } else if (op == 0x4Au) { /* SetMember */
            if (sp >= 3) sp -= 3;
            else sp = 0;
        } else if (op == 0x34u || op == 0x35u) { /* Jump / If */
            pc += 4u;
        }
    }
    return 0;
}

static int swg_btn_sets_aspect_val(u32 swg_data, u32 btn_addr, int *out_arg) {
    if (!out_arg || btn_addr < 0x00100000u || btn_addr + 24u >= PS2_RAM_SIZE) return 0;
    u32 act_s = ps2_r32(btn_addr + 16u);
    u32 act_e = ps2_r32(btn_addr + 20u);
    if (act_s < 0x00100000u || act_e <= act_s || act_e >= PS2_RAM_SIZE) return 0;
    u32 nev = (act_e - act_s) / 8u;
    if (nev == 0u || nev > 16u) return 0;
    u32 swg_base = ps2_r32(swg_data);
    if (swg_base < 0x00100000u || swg_base >= PS2_RAM_SIZE) return 0;
    for (u32 k = 0; k < nev; k++) {
        u32 off = ps2_r32(act_s + k * 8u + 4u);
        if (swg_find_aspect_call_in_bc(swg_data, swg_base + off, out_arg)) {
            return 1;
        }
    }
    return 0;
}

static u32 swg_find_child_mc_by_name(u32 swg_data, u32 parent, const char *name) {
    if (parent < 0x00100000u || parent + 240u >= PS2_RAM_SIZE || !name) return 0u;
    u32 ch = ps2_r32(parent + 232u);
    u32 first_match = 0u;
    for (int sib = 0; sib < 64 && ch >= 0x00100000u && ch + 220u < PS2_RAM_SIZE; sib++) {
        char nm[32];
        if (swg_get_name(swg_data, 3u, ps2_r32(ch + 208u), nm, sizeof(nm)) &&
            strcmp(nm, name) == 0) {
            if (!first_match) first_match = ch;
            if (ps2_r8(ch + 215u) != 0u) return ch;
        }
        ch = ps2_r32(ch + 28u);
    }
    return first_match;
}

typedef struct {
    u32 tex_obj;
    u32 pix_addr;
    u32 clut_addr;
    int tw;
    int th;
    int pad_l;
    int pad_r;
    int pad_t;
    int pad_b;
    int valid;
} swg_tex_pad_cache_t;

static swg_tex_pad_cache_t s_swg_tex_cache[8];
static int s_swg_tex_cache_next = 0;

static int swg_measure_tex_opaque(u32 tex_obj, int tw, int th,
                                  int *out_l, int *out_r, int *out_t, int *out_b) {
    if (tex_obj < 0x00100000u || tex_obj + 36u >= PS2_RAM_SIZE) return 0;
    if (tw < 16 || tw > 512 || th < 16 || th > 128) return 0;
    u32 pix_addr  = ps2_r32(tex_obj + 20u);
    u32 clut_addr = ps2_r32(tex_obj + 24u);
    u32 nbytes    = ps2_r32(tex_obj + 28u);
    int bpp = 0;
    if (nbytes == (u32)(tw * th / 2) && (tw & 1) == 0) bpp = 4;
    else if (nbytes == (u32)(tw * th)) bpp = 8;
    else return 0;
    if (pix_addr < 0x00100000u || pix_addr + nbytes >= PS2_RAM_SIZE) return 0;
    u32 clut_cnt = (bpp == 4) ? 16u : 256u;
    if (clut_addr < 0x00100000u || clut_addr + clut_cnt * 4u >= PS2_RAM_SIZE) return 0;

    for (int i = 0; i < 8; i++) {
        const swg_tex_pad_cache_t *c = &s_swg_tex_cache[i];
        if (c->valid && c->tex_obj == tex_obj && c->pix_addr == pix_addr &&
            c->clut_addr == clut_addr && c->tw == tw && c->th == th) {
            *out_l = c->pad_l;
            *out_r = c->pad_r;
            *out_t = c->pad_t;
            *out_b = c->pad_b;
            return 1;
        }
    }

    u8 alpha_lut[256];
    for (u32 i = 0; i < clut_cnt; i++) {
        alpha_lut[i] = (u8)((ps2_r32(clut_addr + i * 4u) >> 24) & 0xFFu);
    }

    u32 bpr = nbytes / (u32)th;
    int min_x = tw, max_x = -1;
    int probe_ys[3] = { th / 2, th / 2 - 4, th / 2 + 4 };
    for (int pi = 0; pi < 3 && max_x < min_x; pi++) {
        int py = probe_ys[pi];
        if (py < 0 || py >= th) continue;
        u32 row_addr = pix_addr + (u32)py * bpr;
        if (bpp == 4) {
            for (u32 bx = 0; bx < bpr; bx++) {
                u8 b = ps2_r8(row_addr + bx);
                if (alpha_lut[b & 0xFu] >= 64u) {
                    int x = (int)(bx * 2u);
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                }
                if (alpha_lut[(b >> 4) & 0xFu] >= 64u) {
                    int x = (int)(bx * 2u + 1u);
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                }
            }
        } else {
            for (int x = 0; x < tw; x++) {
                if (alpha_lut[ps2_r8(row_addr + (u32)x)] >= 64u) {
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                }
            }
        }
    }
    if (max_x - min_x < 16) return 0;

    int mid_x = (min_x + max_x) / 2;
    int min_y = th, max_y = -1;
    for (int y = 0; y < th; y++) {
        u32 row_addr = pix_addr + (u32)y * bpr;
        u8 idx;
        if (bpp == 4) {
            u8 b = ps2_r8(row_addr + (u32)(mid_x >> 1));
            idx = (mid_x & 1) ? ((b >> 4) & 0xFu) : (b & 0xFu);
        } else {
            idx = ps2_r8(row_addr + (u32)mid_x);
        }
        if (alpha_lut[idx] >= 64u) {
            if (y < min_y) min_y = y;
            if (y > max_y) max_y = y;
        }
    }
    if (max_y - min_y < 8) return 0;

    int pad_l = min_x;
    int pad_r = (tw - 1) - max_x;
    int pad_t = min_y;
    int pad_b = (th - 1) - max_y;

    swg_tex_pad_cache_t *slot = &s_swg_tex_cache[s_swg_tex_cache_next & 7];
    s_swg_tex_cache_next++;
    slot->tex_obj = tex_obj;
    slot->pix_addr = pix_addr;
    slot->clut_addr = clut_addr;
    slot->tw = tw;
    slot->th = th;
    slot->pad_l = pad_l;
    slot->pad_r = pad_r;
    slot->pad_t = pad_t;
    slot->pad_b = pad_b;
    slot->valid = 1;

    *out_l = pad_l;
    *out_r = pad_r;
    *out_t = pad_t;
    *out_b = pad_b;
    return 1;
}

typedef struct {
    int     tracking;
    u32     rule;
    u32     cnt;
    int     cur_idx;
    float   aspect_x;
    int     stack[32];
    int     depth;
    int     active_idx;
    u32     cur_focus_mc;
    int     in_focus_mc;
    int     has_cur_bar;
    int     cur_bar_exact; /* 1 = from cur_focus_mc subtree, 0 = fallback th==64 quad */
    float   cur_bar[4];    /* exact opaque yellow bar rect [x0, y0, x1, y1] */
    u32     last_bar_rule;
    float   last_bar_dy;
    int     locked_16_9_idx;
    u32     last_locked_rule;
    int     last_locked_idx;
    u32     disabled_16_9_mc;
    int     in_disabled_16_9_mc;
    u32     dim_log_rule;
    u32     dim_quad_hits;
    u32     dim_text_hits;
    uint8_t valid_nav[PS2_MENU_TOUCH_MAX_ITEMS];
    uint8_t reachable[PS2_MENU_TOUCH_MAX_ITEMS];
    uint8_t has_direct[PS2_MENU_TOUCH_MAX_ITEMS];
    uint8_t has_bbox[PS2_MENU_TOUCH_MAX_ITEMS];
    uint8_t has_text[PS2_MENU_TOUCH_MAX_ITEMS];
    uint8_t has_anchor[PS2_MENU_TOUCH_MAX_ITEMS];
    int32_t raw_nav[PS2_MENU_TOUCH_MAX_ITEMS][4];
    int16_t resolved_nav[PS2_MENU_TOUCH_MAX_ITEMS][4];
    u32     btn_id[PS2_MENU_TOUCH_MAX_ITEMS];
    u32     btn_addr[PS2_MENU_TOUCH_MAX_ITEMS];
    u32     target_mc[PS2_MENU_TOUCH_MAX_ITEMS];
    float   direct_rect[PS2_MENU_TOUCH_MAX_ITEMS][4];
    float   bbox[PS2_MENU_TOUCH_MAX_ITEMS][4];
    float   text_bbox[PS2_MENU_TOUCH_MAX_ITEMS][4];
    float   anchor_x[PS2_MENU_TOUCH_MAX_ITEMS];
    float   anchor_y[PS2_MENU_TOUCH_MAX_ITEMS];
} swg_track_state_t;

static swg_track_state_t s_swg;

static void swg_union_rect(uint8_t *has, float box[4], float x0, float y0, float x1, float y1) {
    if (!*has) {
        box[0] = x0;
        box[1] = y0;
        box[2] = x1;
        box[3] = y1;
        *has = 1u;
    } else {
        if (x0 < box[0]) box[0] = x0;
        if (y0 < box[1]) box[1] = y0;
        if (x1 > box[2]) box[2] = x1;
        if (y1 > box[3]) box[3] = y1;
    }
}

static void slus_21346_hook_title_prompt(ps2_ctx *ctx) {
    if (s_swg.in_disabled_16_9_mc > 0) {
        s32 alpha_i = (s32)ctx->r[19].uw[0];
        if (alpha_i > 0) {
            s32 dimmed = (alpha_i * 44) >> 7;
            if (dimmed < 1) dimmed = 1;
            ctx->r[19].ud[0] = (u64)(u32)dimmed;
            s_swg.dim_quad_hits++;
        }
    }
    int in_title = atomic_load_explicit(&g_21346_in_title, memory_order_relaxed);
    int track_swg = (s_swg.tracking && s_swg.active_idx >= 0 &&
                     s_swg.active_idx < (int)s_swg.cnt);
    if (!in_title && !s_swg.tracking) return;

    u32 sp = ctx->r[29].uw[0];
    if (sp < 0x00100000u || sp + 128u >= PS2_RAM_SIZE) return;

    float x0 = rd_f32_21346(sp + 64u);
    float y0 = rd_f32_21346(sp + 68u);
    float x1 = rd_f32_21346(sp + 80u);
    float y1 = rd_f32_21346(sp + 84u);
    float x2 = rd_f32_21346(sp + 96u);
    float y2 = rd_f32_21346(sp + 100u);
    float x3 = rd_f32_21346(sp + 112u);
    float y3 = rd_f32_21346(sp + 116u);

    float gx0 = fminf(fminf(x0, x1), fminf(x2, x3));
    float gx1 = fmaxf(fmaxf(x0, x1), fmaxf(x2, x3));
    float gy0 = fminf(fminf(y0, y1), fminf(y2, y3));
    float gy1 = fmaxf(fmaxf(y0, y1), fmaxf(y2, y3));
    if (!isfinite(gx0) || !isfinite(gx1) || !isfinite(gy0) || !isfinite(gy1)) return;
    if (gx1 <= gx0 || gy1 <= gy0) return;

    if (s_swg.tracking) {
        u32 fp = ctx->r[30].uw[0];
        u32 s2 = ctx->r[18].uw[0];
        u32 s1 = ctx->r[17].uw[0];
        int tw = (s1 >= 0x00100000u && s1 + 8u < PS2_RAM_SIZE) ? (s16)ps2_r16(s1 + 4u) : -1;
        int th = (s1 >= 0x00100000u && s1 + 8u < PS2_RAM_SIZE) ? (s16)ps2_r16(s1 + 6u) : -1;
        float w = gx1 - gx0, h = gy1 - gy0;
        int is_focus_bar = (s_swg.in_focus_mc > 0 && tw >= 64 && th >= 40 && th <= 80 &&
                            w >= 64.0f && w <= 480.0f && h >= 40.0f && h <= 80.0f);
        int is_fallback_bar = (!s_swg.cur_bar_exact &&
                               th == 64 && tw >= 64 && tw <= 460 &&
                               w >= 64.0f && w <= 460.0f && fabsf(h - 64.0f) <= 2.0f &&
                               gx1 > 0.0f && gx0 < 512.0f && gy1 > 0.0f && gy0 < 448.0f &&
                               (!s_swg.has_anchor[s_swg.cur_idx] ||
                                (s_swg.anchor_x[s_swg.cur_idx] >= gx0 &&
                                 s_swg.anchor_x[s_swg.cur_idx] <= gx1)));
        if (is_focus_bar || is_fallback_bar) {
            int pad_l = 3, pad_r = 3, pad_t = 16, pad_b = 17;
            if (fp >= 0x00100000u && fp + 20u < PS2_RAM_SIZE &&
                s2 >= 0x00100000u && s2 + 16u < PS2_RAM_SIZE) {
                u32 tex_id = ps2_r32(s2 + 12u);
                u32 tex_tbl = ps2_r32(fp + 16u);
                if (tex_id < 256u && tex_tbl >= 0x00100000u &&
                    tex_tbl + tex_id * 8u + 4u < PS2_RAM_SIZE) {
                    u32 tex_obj = ps2_r32(tex_tbl + tex_id * 8u);
                    swg_measure_tex_opaque(tex_obj, tw, th, &pad_l, &pad_r, &pad_t, &pad_b);
                }
            }
            float sx = (tw > 0) ? (w / (float)tw) : 1.0f;
            float sy = (th > 0) ? (h / (float)th) : 1.0f;
            float bx0 = gx0 + (float)pad_l * sx;
            float bx1 = gx1 - (float)pad_r * sx;
            float by0 = gy0 + (float)pad_t * sy;
            float by1 = gy1 - (float)pad_b * sy;
            if (isfinite(bx0) && isfinite(bx1) && isfinite(by0) && isfinite(by1) &&
                bx1 - bx0 >= 40.0f && by1 - by0 >= 14.0f) {
                s_swg.cur_bar[0] = bx0;
                s_swg.cur_bar[1] = by0;
                s_swg.cur_bar[2] = bx1;
                s_swg.cur_bar[3] = by1;
                s_swg.has_cur_bar = 1;
                if (is_focus_bar) s_swg.cur_bar_exact = 1;
            }
        }
    }

    if (track_swg) {
        float w = gx1 - gx0;
        float h = gy1 - gy0;
        if (w >= 4.0f && h >= 4.0f && w <= 460.0f && h <= 200.0f &&
            gx1 > 0.0f && gx0 < 512.0f && gy1 > 0.0f && gy0 < 448.0f) {
            int idx = s_swg.active_idx;
            swg_union_rect(&s_swg.has_bbox[idx], s_swg.bbox[idx], gx0, gy0, gx1, gy1);
        }
    }

    if (!in_title) return;
    u32 s2 = ctx->r[18].uw[0];
    u32 s1 = ctx->r[17].uw[0];
    if (s2 < 0x00100000u || s2 + 128u >= PS2_RAM_SIZE) return;
    if (s1 < 0x00100000u || s1 + 128u >= PS2_RAM_SIZE) return;
    u32 tex_id = ps2_r32(s2 + 12u);
    s16 tex_w  = (s16)ps2_r16(s1 + 4u);
    s16 tex_h  = (s16)ps2_r16(s1 + 6u);
    if (tex_id != 0u || tex_w != 160 || tex_h != 16 || gy0 < 250.0f) return;

    s32 alpha_i = (s32)ctx->r[19].uw[0];
    float eff = (alpha_i <= 0) ? 0.0f : ((float)alpha_i / 128.0f);
    if (ps2_menu_touch_report_title_prompt(0, eff, gx0, gy0, gx1, gy1)) {
        ctx->r[19].ud[0] = 0u;
    }
}

static void slus_21346_hook_swg_movie_enter(ps2_ctx *ctx) {
    u32 movie = ctx->r[4].uw[0];
    if (s_swg.disabled_16_9_mc != 0u) {
        if (s_swg.in_disabled_16_9_mc > 0 || movie == s_swg.disabled_16_9_mc) {
            s_swg.in_disabled_16_9_mc++;
        }
    }
    if (!s_swg.tracking) return;
    if (s_swg.depth < 32) {
        s_swg.stack[s_swg.depth] = s_swg.active_idx;
    }
    s_swg.depth++;
    if (s_swg.cur_focus_mc != 0u && movie == s_swg.cur_focus_mc) {
        s_swg.in_focus_mc++;
    } else if (s_swg.in_focus_mc > 0) {
        s_swg.in_focus_mc++;
    }
    if (s_swg.active_idx < 0) {
        for (u32 i = 0; i < s_swg.cnt; i++) {
            if (s_swg.reachable[i] && s_swg.target_mc[i] == movie) {
                s_swg.active_idx = (int)i;
                break;
            }
        }
    }
}

static void slus_21346_hook_swg_movie_exit(ps2_ctx *ctx) {
    (void)ctx;
    if (s_swg.in_disabled_16_9_mc > 0) {
        s_swg.in_disabled_16_9_mc--;
    }
    if (!s_swg.tracking) return;
    if (s_swg.in_focus_mc > 0) {
        s_swg.in_focus_mc--;
    }
    if (s_swg.depth > 0) {
        s_swg.depth--;
        if (s_swg.depth < 32) {
            s_swg.active_idx = s_swg.stack[s_swg.depth];
        }
    }
}

static void slus_21346_hook_swg_text(ps2_ctx *ctx) {
    if (s_swg.in_disabled_16_9_mc > 0) {
        u32 col = ctx->r[9].uw[0]; /* t1: (a << 24) | (b << 16) | (g << 8) | r */
        u32 a = (col >> 24) & 0xFFu;
        if (a > 0u) {
            u32 da = (a * 44u) >> 7;
            if (da < 1u) da = 1u;
            ctx->r[9].ud[0] = (u64)((col & 0x00FFFFFFu) | (da << 24));
            s_swg.dim_text_hits++;
        }
    }
    if (!s_swg.tracking || s_swg.active_idx < 0 || s_swg.active_idx >= (int)s_swg.cnt) return;
    float x = (float)(s32)ctx->r[7].uw[0]; /* a3 */
    float y = (float)(s32)ctx->r[8].uw[0]; /* t0 */
    if (!isfinite(x) || !isfinite(y)) return;
    if (x < 0.0f || x >= 512.0f || y < 0.0f || y >= 448.0f) return;
    int idx = s_swg.active_idx;
    swg_union_rect(&s_swg.has_text[idx], s_swg.text_bbox[idx],
                   x - 4.0f, y - 2.0f, x + 130.0f, y + 14.0f);
}

static void slus_21346_hook_swg_draw_begin(ps2_ctx *ctx) {
    s_swg.tracking = 0;
    s_swg.depth = 0;
    s_swg.active_idx = -1;
    s_swg.cur_focus_mc = 0u;
    s_swg.in_focus_mc = 0;
    s_swg.has_cur_bar = 0;
    s_swg.cur_bar_exact = 0;
    s_swg.locked_16_9_idx = -1;
    s_swg.disabled_16_9_mc = 0u;
    s_swg.in_disabled_16_9_mc = 0;

    if (!atomic_load_explicit(&g_21346_cswg_allow, memory_order_relaxed)) return;
    if (s_21346_menu_nesting > 0) return;

    u32 player = ctx->r[16].uw[0]; /* s0 */
    if (player < 0x00100000u || player + 260u >= PS2_RAM_SIZE) return;
    u32 rule     = ps2_r32(player + 252u);
    u32 mem      = ps2_r32(player + 220u);
    u32 renderer = ps2_r32(player + 224u);
    u32 root_mov = ps2_r32(player + 244u);
    u32 swg_data = player + 8u;
    if (rule < 0x00100000u || rule + 40u >= PS2_RAM_SIZE) return;
    if (mem  < 0x00100000u || mem  + 32u >= PS2_RAM_SIZE) return;

    u32 entries = ps2_r32(rule + 12u);
    u32 cnt     = ps2_r32(rule + 20u);
    s32 cur_idx = (s32)ps2_r32(rule + 32u);
    if (cnt < 2u || cnt > PS2_MENU_TOUCH_MAX_ITEMS) return;
    if (cur_idx < 0 || (u32)cur_idx >= cnt) return;
    if (entries < 0x00100000u || entries + cnt * 36u >= PS2_RAM_SIZE) return;

    u32 btn_base = ps2_r32(mem + 16u);
    u32 btn_end  = ps2_r32(mem + 20u);
    if (btn_base < 0x00100000u || btn_end <= btn_base || btn_end >= PS2_RAM_SIZE) return;
    u32 max_btns = (btn_end - btn_base) / 44u;
    if (max_btns == 0u) return;

    /* Lock guest SCREEN RATIO 16:9 button to CANT_THROUGH (4u) and dim its visual MC. */
    int idx_4_3 = -1;
    int idx_16_9 = -1;
    u32 movie_4_3 = 0u;
    u32 movie_16_9 = 0u;
    u32 btn_16_9 = 0u;
    u32 btn_id_16_9 = 0u;
    for (u32 i = 0; i < cnt; i++) {
        u32 btn_id = ps2_r32(entries + i * 36u);
        if (btn_id >= max_btns) continue;
        u32 btn = btn_base + btn_id * 44u;
        if (btn + 44u >= PS2_RAM_SIZE) continue;
        int arg_val = -1;
        if (swg_btn_sets_aspect_val(swg_data, btn, &arg_val)) {
            if (arg_val == 0) {
                idx_4_3 = (int)i;
                movie_4_3 = ps2_r32(btn + 32u);
            } else if (arg_val == 1) {
                idx_16_9 = (int)i;
                btn_16_9 = btn;
                btn_id_16_9 = btn_id;
                movie_16_9 = ps2_r32(btn + 32u);
            }
        }
    }
    if (idx_16_9 >= 0 && btn_16_9 != 0u) {
        s_swg.locked_16_9_idx = idx_16_9;
        s_swg.last_locked_rule = rule;
        s_swg.last_locked_idx = idx_16_9;
        if (root_mov >= 0x00100000u && root_mov < PS2_RAM_SIZE) {
            u32 mc = swg_resolve_btn_visual_mc(swg_data, root_mov, movie_16_9, btn_16_9);
            if (!mc && movie_16_9 != root_mov && movie_16_9 != movie_4_3) {
                mc = movie_16_9;
            }
            s_swg.disabled_16_9_mc = mc;
        }
        if (ps2_r32(btn_16_9 + 28u) != 4u) {
            ps2_w32(btn_16_9 + 28u, 4u); /* CANT_THROUGH: FocusRule::moveFocus blocks focus */
            char mc_nm[32] = "";
            if (s_swg.disabled_16_9_mc >= 0x00100000u && s_swg.disabled_16_9_mc + 220u < PS2_RAM_SIZE) {
                swg_get_name(swg_data, 3u, ps2_r32(s_swg.disabled_16_9_mc + 208u), mc_nm, sizeof(mc_nm));
            }
            ps2_log("aspect: locked SLUS-21346 CSWG SCREEN RATIO 16:9 button (rule=0x%08X btn=%u mc=0x%08X:%s movie=0x%08X)",
                    rule, btn_id_16_9, s_swg.disabled_16_9_mc, mc_nm, movie_16_9);
        }
        if (cur_idx == idx_16_9 && idx_4_3 >= 0) {
            ps2_w32(rule + 32u, (u32)idx_4_3);
            ps2_w32(rule + 28u, (u32)idx_4_3);
            cur_idx = idx_4_3;
        }
    }

    float aspect_x = 1.0f;
    if (renderer >= 0x00100000u && renderer + 40u < PS2_RAM_SIZE) {
        float ax = rd_f32_21346(renderer + 32u);
        if (isfinite(ax) && ax > 0.5f && ax < 2.0f) {
            aspect_x = ax;
        }
    }

    s_swg.rule = rule;
    s_swg.cnt = cnt;
    s_swg.cur_idx = (int)cur_idx;
    s_swg.aspect_x = aspect_x;
    memset(s_swg.valid_nav, 0, sizeof s_swg.valid_nav);
    memset(s_swg.reachable, 0, sizeof s_swg.reachable);
    memset(s_swg.has_direct, 0, sizeof s_swg.has_direct);
    memset(s_swg.has_bbox, 0, sizeof s_swg.has_bbox);
    memset(s_swg.has_text, 0, sizeof s_swg.has_text);
    memset(s_swg.has_anchor, 0, sizeof s_swg.has_anchor);
    memset(s_swg.target_mc, 0, sizeof s_swg.target_mc);

    /* Pass 1: collect direct or ActionScript-resolved visual MovieClip target and raw nav. */
    for (u32 i = 0; i < cnt; i++) {
        u32 e = entries + i * 36u;
        u32 btn_id = ps2_r32(e);
        s_swg.raw_nav[i][0] = (int32_t)ps2_r32(e + 4u);  /* UP */
        s_swg.raw_nav[i][1] = (int32_t)ps2_r32(e + 12u); /* DOWN */
        s_swg.raw_nav[i][2] = (int32_t)ps2_r32(e + 20u); /* LEFT */
        s_swg.raw_nav[i][3] = (int32_t)ps2_r32(e + 28u); /* RIGHT */
        for (int d = 0; d < 4; d++) s_swg.resolved_nav[i][d] = -1;
        s_swg.btn_id[i] = btn_id;
        s_swg.btn_addr[i] = 0u;
        if (btn_id >= max_btns) continue;

        u32 btn = btn_base + btn_id * 44u;
        if (btn + 44u >= PS2_RAM_SIZE) continue;
        s_swg.btn_addr[i] = btn;
        if ((ps2_r32(btn + 28u) & 0xCu) != 0u) continue;

        u32 movie = ps2_r32(btn + 32u);
        u32 def   = ps2_r32(btn + 12u);
        if (movie < 0x00100000u || movie + 320u >= PS2_RAM_SIZE) continue;
        if (ps2_r8(movie + 215u) == 0u) continue;

        int got_direct = 0;
        if (def >= 0x00100000u && def + 20u < PS2_RAM_SIZE) {
            float lw = rd_f32_21346(def + 8u);
            float lh = rd_f32_21346(def + 12u);
            u32 data = ps2_r32(movie + 32u);
            if (isfinite(lw) && isfinite(lh) && lw > 1.0f && lh > 1.0f &&
                data >= 0x00100000u && data + 12u < PS2_RAM_SIZE) {
                u32 mat_tbl = ps2_r32(data + 8u);
                if (mat_tbl >= 0x00100000u && mat_tbl < PS2_RAM_SIZE) {
                    swg_mat2d_t m_movie = swg_mat2d_load(movie + 256u);
                    u32 place = ps2_r32(btn + 8u);
                    if (place == 0u) place = ps2_r32(btn + 4u);
                    u32 place_mat_addr = place ? swg_get_place_mat(movie, place) : 0u;
                    swg_mat2d_t m_place = swg_mat2d_load(place_mat_addr);
                    u32 def_mat_idx = ps2_r32(def + 16u);
                    swg_mat2d_t m_def = swg_mat2d_load(mat_tbl + (def_mat_idx << 6));
                    swg_mat2d_t m = swg_mat2d_mul(swg_mat2d_mul(m_movie, m_place), m_def);

                    float cx[4] = { 0.0f, lw, 0.0f, lw };
                    float cy[4] = { 0.0f, 0.0f, lh, lh };
                    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
                    for (int k = 0; k < 4; k++) {
                        float tx = (m.m00 * cx[k] + m.m10 * cy[k] + m.tx) * aspect_x;
                        float ty =  m.m01 * cx[k] + m.m11 * cy[k] + m.ty;
                        if (tx < minx) minx = tx;
                        if (tx > maxx) maxx = tx;
                        if (ty < miny) miny = ty;
                        if (ty > maxy) maxy = ty;
                    }
                    if (isfinite(minx) && isfinite(maxx) && isfinite(miny) && isfinite(maxy) &&
                        maxx - minx >= 10.0f && maxy - miny >= 6.0f &&
                        maxx > 0.0f && minx < 512.0f && maxy > 0.0f && miny < 448.0f) {
                        s_swg.direct_rect[i][0] = minx;
                        s_swg.direct_rect[i][1] = miny;
                        s_swg.direct_rect[i][2] = maxx;
                        s_swg.direct_rect[i][3] = maxy;
                        s_swg.has_direct[i] = 1u;
                        got_direct = 1;
                    }
                }
            }
        }

        if (!got_direct && root_mov >= 0x00100000u && root_mov < PS2_RAM_SIZE) {
            u32 mc = swg_resolve_btn_visual_mc(swg_data, root_mov, movie, btn);
            if (mc >= 0x00100000u && mc + 320u < PS2_RAM_SIZE && ps2_r8(mc + 215u) != 0u) {
                s_swg.target_mc[i] = mc;
                float ax = rd_f32_21346(mc + 304u) * aspect_x;
                float ay = rd_f32_21346(mc + 308u);
                if (isfinite(ax) && isfinite(ay) &&
                    ax >= -20.0f && ax <= 532.0f && ay >= -20.0f && ay <= 468.0f) {
                    s_swg.anchor_x[i] = ax;
                    s_swg.anchor_y[i] = ay;
                    s_swg.has_anchor[i] = 1u;
                }
            }
        }
        s_swg.valid_nav[i] = (uint8_t)(s_swg.has_direct[i] || s_swg.target_mc[i] != 0u);
    }

    /* Pass 2: resolve edges across disabled buttons and check reachability from cur_idx. */
    if (!s_swg.valid_nav[cur_idx]) return;
    int has_edges = 0;
    for (u32 i = 0; i < cnt; i++) {
        if (!s_swg.valid_nav[i]) continue;
        for (int d = 0; d < 4; d++) {
            int32_t next = s_swg.raw_nav[i][d];
            for (int hop = 0; hop < 16; hop++) {
                if (next < 0 || (u32)next >= cnt || s_swg.valid_nav[next]) break;
                next = s_swg.raw_nav[next][d];
            }
            if (next >= 0 && (u32)next < cnt && s_swg.valid_nav[next] && next != (int32_t)i) {
                s_swg.resolved_nav[i][d] = (int16_t)next;
                has_edges = 1;
            }
        }
    }
    if (!has_edges && s_swg.locked_16_9_idx < 0) return;

    int queue[PS2_MENU_TOUCH_MAX_ITEMS];
    int head = 0, tail = 0;
    s_swg.reachable[cur_idx] = 1u;
    queue[tail++] = cur_idx;
    while (head < tail) {
        int u = queue[head++];
        for (int d = 0; d < 4; d++) {
            int v = (int)s_swg.resolved_nav[u][d];
            if (v >= 0 && (u32)v < cnt && s_swg.valid_nav[v] && !s_swg.reachable[v]) {
                s_swg.reachable[v] = 1u;
                queue[tail++] = v;
            }
        }
    }
    if (tail < 2 && s_swg.locked_16_9_idx < 0) return;

    int need_track = 0;
    for (u32 i = 0; i < cnt; i++) {
        if (s_swg.reachable[i] && !s_swg.has_direct[i]) {
            need_track = 1;
            break;
        }
    }

    if (!need_track) {
        ps2_menu_touch_draw_begin(0);
        for (u32 i = 0; i < cnt; i++) {
            if (!s_swg.reachable[i]) continue;
            float x0 = fmaxf(0.0f, s_swg.direct_rect[i][0]);
            float y0 = fmaxf(0.0f, s_swg.direct_rect[i][1]);
            float x1 = fminf(512.0f, s_swg.direct_rect[i][2]);
            float y1 = fminf(448.0f, s_swg.direct_rect[i][3]);
            char lbl[32];
            snprintf(lbl, sizeof(lbl), "b_%u_%u", (unsigned)i, (unsigned)s_swg.btn_id[i]);
            ps2_menu_touch_draw_add_item_ex(0u, (uint8_t)i, 1u,
                                            (uint8_t)((int)i == cur_idx),
                                            x0, y0, x1, y1,
                                            rule, s_swg.btn_addr[i], lbl,
                                            s_swg.resolved_nav[i]);
        }
        ps2_menu_touch_publish_input(rule, 0, (int)cnt - 1, cur_idx, 0);
        ps2_menu_touch_set_jump_mode(PS2_MENU_JUMP_FOCUS_HOOK);
        ps2_menu_touch_draw_end();
        return;
    }

    s_swg.cur_focus_mc = 0u;
    if (root_mov >= 0x00100000u && root_mov < PS2_RAM_SIZE) {
        u32 contents = swg_find_child_mc_by_name(swg_data, root_mov, "contents");
        if (contents) {
            u32 cfm = swg_find_child_mc_by_name(swg_data, contents, "cur_focus_move");
            if (!cfm) {
                u32 mca = swg_find_child_mc_by_name(swg_data, contents, "mcA");
                if (mca) cfm = swg_find_child_mc_by_name(swg_data, mca, "cur_focus_move");
            }
            s_swg.cur_focus_mc = cfm;
        }
    }
    s_swg.in_focus_mc = 0;
    s_swg.has_cur_bar = 0;
    s_swg.cur_bar_exact = 0;
    s_swg.tracking = 1;
}

static void slus_21346_hook_swg_draw_end(ps2_ctx *ctx) {
    (void)ctx;
    if (s_swg.locked_16_9_idx >= 0 && s_swg.dim_log_rule != s_swg.rule) {
        s_swg.dim_log_rule = s_swg.rule;
        ps2_log("aspect: SLUS-21346 16:9 dim pass rule=0x%08X mc=0x%08X quad_hits=%u text_hits=%u",
                s_swg.rule, s_swg.disabled_16_9_mc, s_swg.dim_quad_hits, s_swg.dim_text_hits);
    }
    s_swg.dim_quad_hits = 0u;
    s_swg.dim_text_hits = 0u;
    s_swg.disabled_16_9_mc = 0u;
    s_swg.in_disabled_16_9_mc = 0;
    if (!s_swg.tracking) return;
    int has_cur_bar = s_swg.has_cur_bar;
    int had_locked_16_9 = (s_swg.locked_16_9_idx >= 0);
    s_swg.tracking = 0;
    s_swg.depth = 0;
    s_swg.active_idx = -1;
    s_swg.cur_focus_mc = 0u;
    s_swg.in_focus_mc = 0;
    s_swg.has_cur_bar = 0;
    s_swg.cur_bar_exact = 0;
    s_swg.locked_16_9_idx = -1;

    u32 cnt = s_swg.cnt;
    if (cnt < 2u || cnt > PS2_MENU_TOUCH_MAX_ITEMS) return;

    float rx0[PS2_MENU_TOUCH_MAX_ITEMS];
    float ry0[PS2_MENU_TOUCH_MAX_ITEMS];
    float rx1[PS2_MENU_TOUCH_MAX_ITEMS];
    float ry1[PS2_MENU_TOUCH_MAX_ITEMS];
    uint8_t ok[PS2_MENU_TOUCH_MAX_ITEMS];
    memset(ok, 0, sizeof ok);

    int ok_count = 0;
    float bar_x0 = s_swg.cur_bar[0];
    float bar_y0 = s_swg.cur_bar[1];
    float bar_x1 = s_swg.cur_bar[2];
    float bar_y1 = s_swg.cur_bar[3];
    float bar_h  = bar_y1 - bar_y0;
    float bar_cy = 0.5f * (bar_y0 + bar_y1);
    float bar_dy = 1.0f;
    if (has_cur_bar && s_swg.has_anchor[s_swg.cur_idx]) {
        float cand_dy = bar_cy - s_swg.anchor_y[s_swg.cur_idx];
        if (fabsf(cand_dy) <= 10.0f) {
            bar_dy = cand_dy;
            s_swg.last_bar_rule = s_swg.rule;
            s_swg.last_bar_dy = cand_dy;
        } else if (s_swg.last_bar_rule == s_swg.rule) {
            bar_dy = s_swg.last_bar_dy;
        }
    }
    float ref_ax = s_swg.anchor_x[s_swg.cur_idx];
    for (u32 i = 0; i < cnt; i++) {
        if (!s_swg.reachable[i]) continue;
        float x0, y0, x1, y1;
        if (s_swg.has_direct[i]) {
            x0 = s_swg.direct_rect[i][0];
            y0 = s_swg.direct_rect[i][1];
            x1 = s_swg.direct_rect[i][2];
            y1 = s_swg.direct_rect[i][3];
        } else if (has_cur_bar && s_swg.has_anchor[i] &&
                   (!s_swg.has_anchor[s_swg.cur_idx] || fabsf(s_swg.anchor_x[i] - ref_ax) <= 24.0f)) {
            float cy = s_swg.anchor_y[i] + bar_dy;
            float hh = (bar_h >= 18.0f && bar_h <= 42.0f) ? (0.5f * bar_h) : 14.5f;
            x0 = bar_x0;
            x1 = bar_x1;
            y0 = cy - hh;
            y1 = cy + hh;
        } else if (s_swg.has_bbox[i]) {
            x0 = s_swg.bbox[i][0];
            y0 = s_swg.bbox[i][1];
            x1 = s_swg.bbox[i][2];
            y1 = s_swg.bbox[i][3];
        } else if (s_swg.has_text[i]) {
            x0 = s_swg.text_bbox[i][0];
            y0 = s_swg.text_bbox[i][1];
            x1 = s_swg.text_bbox[i][2];
            y1 = s_swg.text_bbox[i][3];
        } else if (s_swg.has_anchor[i]) {
            x0 = s_swg.anchor_x[i] - 20.0f;
            y0 = s_swg.anchor_y[i] - 12.0f;
            x1 = s_swg.anchor_x[i] + 150.0f;
            y1 = s_swg.anchor_y[i] + 12.0f;
        } else {
            return; /* Unresolvable reachable item -> fall back to PAD */
        }
        if (!isfinite(x0) || !isfinite(y0) || !isfinite(x1) || !isfinite(y1)) return;
        rx0[i] = x0;
        ry0[i] = y0;
        rx1[i] = x1;
        ry1[i] = y1;
        ok[i] = 1u;
        ok_count++;
    }
    if (ok_count < (had_locked_16_9 ? 1 : 2) || !ok[s_swg.cur_idx]) return;

    /* Column alignment & non-overlap guard for vertical lists sharing an X column. */
    int col_members[PS2_MENU_TOUCH_MAX_ITEMS];
    int col_cnt = 0;
    float ref_x = s_swg.has_anchor[s_swg.cur_idx] ? s_swg.anchor_x[s_swg.cur_idx] : rx0[s_swg.cur_idx];
    for (u32 i = 0; i < cnt; i++) {
        if (!ok[i]) continue;
        float ix = s_swg.has_anchor[i] ? s_swg.anchor_x[i] : rx0[i];
        if (fabsf(ix - ref_x) <= 24.0f) {
            col_members[col_cnt++] = (int)i;
        }
    }
    if (col_cnt >= 2) {
        int distinct_y = 1;
        for (int a = 0; a < col_cnt && distinct_y; a++) {
            float cya = 0.5f * (ry0[col_members[a]] + ry1[col_members[a]]);
            for (int b = a + 1; b < col_cnt; b++) {
                float cyb = 0.5f * (ry0[col_members[b]] + ry1[col_members[b]]);
                if (fabsf(cya - cyb) < 6.0f) {
                    distinct_y = 0;
                    break;
                }
            }
        }
        if (distinct_y) {
            if (!has_cur_bar) {
                float col_x0 = 1e9f, col_x1 = -1e9f;
                for (int a = 0; a < col_cnt; a++) {
                    int idx = col_members[a];
                    if (rx0[idx] < col_x0) col_x0 = rx0[idx];
                    if (rx1[idx] > col_x1) col_x1 = rx1[idx];
                }
                if (col_x0 < 0.0f) col_x0 = 0.0f;
                if (col_x1 > 512.0f) col_x1 = 512.0f;
                for (u32 i = 0; i < cnt; i++) {
                    if (!ok[i]) continue;
                    float ix = s_swg.has_anchor[i] ? s_swg.anchor_x[i] : rx0[i];
                    if (fabsf(ix - ref_x) > 24.0f && rx0[i] > col_x0 + 16.0f) {
                        if (col_x1 > rx0[i] - 2.0f) col_x1 = rx0[i] - 2.0f;
                    }
                }
                for (int a = 0; a < col_cnt; a++) {
                    int idx = col_members[a];
                    rx0[idx] = col_x0;
                    rx1[idx] = col_x1;
                }
            }
            for (int a = 0; a < col_cnt; a++) {
                int idx = col_members[a];
                float cy = 0.5f * (ry0[idx] + ry1[idx]);
                if (ry1[idx] - ry0[idx] < 20.0f) {
                    ry0[idx] = cy - 10.0f;
                    ry1[idx] = cy + 10.0f;
                }
            }
            /* Sort column members by vertical center and prevent overlap. */
            for (int a = 0; a < col_cnt; a++) {
                for (int b = a + 1; b < col_cnt; b++) {
                    float cya = 0.5f * (ry0[col_members[a]] + ry1[col_members[a]]);
                    float cyb = 0.5f * (ry0[col_members[b]] + ry1[col_members[b]]);
                    if (cyb < cya) {
                        int tmp = col_members[a];
                        col_members[a] = col_members[b];
                        col_members[b] = tmp;
                    }
                }
            }
            for (int a = 0; a + 1 < col_cnt; a++) {
                int ia = col_members[a];
                int ib = col_members[a + 1];
                if (ry1[ia] > ry0[ib] - 1.0f) {
                    float mid = 0.5f * (0.5f * (ry0[ia] + ry1[ia]) + 0.5f * (ry0[ib] + ry1[ib]));
                    if (ry1[ia] > mid - 0.5f) ry1[ia] = mid - 0.5f;
                    if (ry0[ib] < mid + 0.5f) ry0[ib] = mid + 0.5f;
                }
            }
        }
    }

    /* Final strict bounds validation for all reachable items. */
    for (u32 i = 0; i < cnt; i++) {
        if (!ok[i]) continue;
        if (rx0[i] < 0.0f) rx0[i] = 0.0f;
        if (ry0[i] < 0.0f) ry0[i] = 0.0f;
        if (rx1[i] > 512.0f) rx1[i] = 512.0f;
        if (ry1[i] > 448.0f) ry1[i] = 448.0f;
        if (rx1[i] - rx0[i] < 10.0f || ry1[i] - ry0[i] < 8.0f) return;
    }

    ps2_menu_touch_draw_begin(0);
    for (u32 i = 0; i < cnt; i++) {
        if (!ok[i]) continue;
        char lbl[32];
        snprintf(lbl, sizeof(lbl), "b_%u_%u", (unsigned)i, (unsigned)s_swg.btn_id[i]);
        ps2_menu_touch_draw_add_item_ex(0u, (uint8_t)i, 1u,
                                        (uint8_t)((int)i == s_swg.cur_idx),
                                        rx0[i], ry0[i], rx1[i], ry1[i],
                                        s_swg.rule, s_swg.btn_addr[i], lbl,
                                        s_swg.resolved_nav[i]);
    }
    ps2_menu_touch_publish_input(s_swg.rule, 0, (int)cnt - 1, s_swg.cur_idx, 0);
    ps2_menu_touch_set_jump_mode(PS2_MENU_JUMP_FOCUS_HOOK);
    ps2_menu_touch_draw_end();
}

static void slus_21346_hook_swg_focus_jump(ps2_ctx *ctx) {
    u32 rule = ctx->r[4].uw[0];
    if (rule < 0x00100000u || rule + 36u >= PS2_RAM_SIZE) return;
    int target = ps2_menu_touch_consume_focus_jump(rule, 0);
    if (target >= 0 && (u32)target < ps2_r32(rule + 20u)) {
        if (s_swg.last_locked_rule == rule && target == s_swg.last_locked_idx) {
            return;
        }
        u32 entries = ps2_r32(rule + 12u);
        u32 player = ps2_r32(rule + 0u);
        if (entries >= 0x00100000u && player >= 0x00100000u && player + 224u < PS2_RAM_SIZE) {
            u32 btn_id = ps2_r32(entries + (u32)target * 36u);
            u32 mem = ps2_r32(player + 220u);
            if (mem >= 0x00100000u && mem + 24u < PS2_RAM_SIZE) {
                u32 btn_base = ps2_r32(mem + 16u);
                u32 btn_end = ps2_r32(mem + 20u);
                if (btn_base >= 0x00100000u && btn_end > btn_base && btn_end < PS2_RAM_SIZE) {
                    u32 max_btns = (btn_end - btn_base) / 44u;
                    if (btn_id < max_btns) {
                        u32 btn = btn_base + btn_id * 44u;
                        if (btn + 32u < PS2_RAM_SIZE && (ps2_r32(btn + 28u) & 0xCu) != 0u) {
                            return;
                        }
                    }
                }
            }
        }
        ctx->r[5].ud[0] = (u64)(u32)target;
    }
}
#endif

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
#ifdef __ANDROID__
    { 0x0014239Cu, slus_21346_hook_swg_draw_begin },
    { 0x001423ACu, slus_21346_hook_swg_draw_end },
    { 0x00144458u, slus_21346_hook_swg_focus_jump },
    { 0x001464D0u, slus_21346_hook_swg_movie_enter },
    { 0x00146604u, slus_21346_hook_swg_movie_exit },
    { 0x00146624u, slus_21346_hook_swg_movie_exit },
    { 0x001492F8u, slus_21346_hook_title_prompt },
    { 0x001497A4u, slus_21346_hook_swg_text },
    { 0x0014AA78u, slus_21346_hook_swg_text },
#endif
    { 0x0014E370u, slus_21346_hook_option_set_aspect },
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
    { 0x0016AA48u, hook_aspect_cloud_field },
    { 0x0016E678u, rn_tap_cr_sun_ghost_enter },
    { 0x0017EE38u, hook_aspect_fx_scale_21346 },
    { 0x001D6EF8u, hook_mission_render },
#ifdef __ANDROID__
    { 0x0023D1D8u, slus_21346_hook_cam_touch_flight },
#endif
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
    { 0x0024A524u, slus_21346_hook_ccip_s0_x },
    { 0x0024A790u, slus_21346_tap_spw_rcl },
    { 0x0024AA40u, slus_21346_tap_spw_bdsp },
    { 0x0024AD94u, slus_21346_hook_ccip_s1_x },
    { 0x0024B058u, slus_21346_tap_spw_rcam },
    { 0x0024B438u, slus_21346_tap_spw_ecmp },
    { 0x0024B630u, slus_21346_tap_spw_tls },
    { 0x0024B7F8u, slus_21346_tap_spw_gpb },
    { 0x0024BC44u, slus_21346_hook_ccip_s0_x },
#ifdef __ANDROID__
    { 0x0024D9D8u, slus_21346_hook_radar_map_cycle },
#endif
    { 0x0024F818u, slus_21346_tap_group_24F818 },
    { 0x0024FA68u, slus_21346_tap_target_item },
#ifdef __ANDROID__
    { 0x00256250u, slus_21346_hook_menu_update },
    { 0x002569E0u, slus_21346_hook_menu_draw_enter },
    { 0x00256B88u, slus_21346_hook_menu_draw_pre_item },
    { 0x00256BA4u, slus_21346_hook_menu_draw_exit },
    { 0x00256CDCu, slus_21346_hook_menu_draw_item_base },
    { 0x00258914u, slus_21346_hook_menu_draw_item_pause },
#endif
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
    { 0x0028AC5Cu, slus_21346_hook_save_aspect_apply },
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
#ifdef __ANDROID__
    { 0x0014239Cu, "hook_swg_draw_begin" },
    { 0x001423ACu, "hook_swg_draw_end" },
    { 0x00144458u, "hook_swg_focus_jump" },
    { 0x001464D0u, "hook_swg_movie_enter" },
    { 0x00146604u, "hook_swg_movie_exit_tail" },
    { 0x00146624u, "hook_swg_movie_exit_ret" },
    { 0x001492F8u, "hook_title_prompt" },
    { 0x001497A4u, "hook_swg_text_id" },
    { 0x0014AA78u, "hook_swg_text_raw" },
#endif
    { 0x0014E370u, "hook_option_set_aspect" },
    { 0x0016AA48u, "hook_aspect_cloud_field" },
    { 0x0017EE38u, "hook_aspect_fx_scale_21346" },
    { 0x001D6EF8u, "hook_mission_render" },
#ifdef __ANDROID__
    { 0x0023D1D8u, "hook_cam_touch_flight" },
#endif
    { 0x0024A524u, "hook_ccip_ugb_x" },
    { 0x0024AD94u, "hook_ccip_bdsp_x" },
    { 0x0024BC44u, "hook_ccip_gpb_x" },
#ifdef __ANDROID__
    { 0x0024D9D8u, "hook_radar_map_cycle" },
    { 0x00256250u, "hook_menu_update" },
    { 0x002569E0u, "hook_menu_draw_enter" },
    { 0x00256B88u, "hook_menu_draw_pre_item" },
    { 0x00256BA4u, "hook_menu_draw_exit" },
    { 0x00256CDCu, "hook_menu_draw_item_base" },
    { 0x00258914u, "hook_menu_draw_item_pause" },
#endif
    { 0x0028AC5Cu, "hook_save_aspect_apply" },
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
