/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_menu_touch.h"
#include "ps2_runtime.h"
#include "ps2_perf.h"
#include "ps2_hle.h"
#include "ps2_ui.h"
#ifdef __ANDROID__
#include "ps2_android.h"
#ifdef PS2_CLEANROOM
#include "ps2_title_profile.h"
#endif
#endif

#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>

extern u64 ps2_kernel_vblank_count(void);
extern u16 ps2_pad_host_buttons(int port);
extern void ps2_pad_clear_seen_mask(int port, u16 mask);

typedef enum {
    STEP_IDLE = 0,
    STEP_MOVE_PRESS,
    STEP_MOVE_RELEASE,
    STEP_CONFIRM_DELAY,
    STEP_CONFIRM_PRESS,
    STEP_BACK_PRESS,
    STEP_NAV_PRESS,
    STEP_NAV_RELEASE
} step_phase_t;

#define PS2_MENU_NAV_QUEUE_CAP 12

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static _Atomic u64 g_flight_field = 0u;
static _Atomic u64 g_menu_override_field = 0u;
#define PS2_MENU_TRANSITION_HOLD_FIELDS 75u /* ~1.25s at 60 Hz */
static _Atomic u64 g_last_valid_pub_field = 0u;
static _Atomic u64 g_last_title_field = 0u;

/* UI scene tracker (AC5 UI state machine table at 0x003C7F88, machine 1). */
#define AC5_UI_SCENE_TABLE        0x003C7F88u
#define AC5_UI_MAJOR_TITLE        15u
#define AC5_UI_MAJOR_MAIN_MENU    16u
#define AC5_UI_MAJOR_BOOT         17u
#define AC5_UI_MAJOR_FMV           18u
#define AC5_UI_MAJOR_MISSION_TITLE 21u
#define AC5_UI_MAJOR_MISSION_MENU  23u
#define AC5_UI_MAJOR_ARCADE_TL    42u
static _Atomic int g_ui_seen = 0;
static _Atomic u32 g_ui_major = 0u;
static _Atomic u32 g_ui_minor = 0u;
static _Atomic u32 g_ui_fn = 0u;
static _Atomic u64 g_ui_field = 0u;
static _Atomic u64 g_boot_mc_start_field = 0u;
static _Atomic int g_direct_seen = 0;
static _Atomic int g_direct_mode = PS2_TOUCH_SCREEN_NORMAL;
static _Atomic int g_direct_arcade = 0;
static _Atomic u64 g_direct_field = 0u;
static _Atomic u64 g_direct_mc_start_field = 0u;
static _Atomic int g_prompt_replace_on = 1;

static int menu_touch_supported(void);

/* Title "PRESS START BUTTON" sprite state (guarded by g_lock). */
static ps2_title_prompt_state g_title_prompt = {0};

/* EE-thread-only staging buffer filled during draw_begin -> draw_item -> draw_end. */
static ps2_menu_touch_item g_work_items[PS2_MENU_TOUCH_MAX_ITEMS];
static int g_work_count = 0;
static int g_work_draw_depth = 0;

/* Published snapshot & live menu controller state (guarded by g_lock). */
static ps2_menu_touch_item g_pub_items[PS2_MENU_TOUCH_MAX_ITEMS];
static int g_pub_count = 0;
static u64 g_pub_field = 0u;
static u64 g_input_field = 0u;
static u32 g_active_ctrl = 0u;
static int g_active_depth = -1;
static int g_active_max = -1;
static int g_active_sel = -1;

/* Synthetic pad stepper state (guarded by g_lock). */
static step_phase_t g_step_phase = STEP_IDLE;
static u32 g_step_target_ctrl = 0u;
static int g_step_target_depth = -1;
static int g_step_target_idx = -1;
static int g_step_move_act = PS2_ACT_DOWN;
static int g_step_sel_before = -1;
static int g_step_count = 0;
static u64 g_step_start_field = 0u;
static u64 g_step_phase_field = 0u;
static int g_step_press_seen = 0;
static int g_step_zero_seen = 0;
static int g_jump_mode = PS2_MENU_JUMP_NONE;
static int g_nav_target_valid = 0;
static u32 g_nav_target_ctrl = 0u;
static int g_nav_target_depth = -1;
static int g_nav_target_idx = -1;
static int8_t g_nav_queue[PS2_MENU_NAV_QUEUE_CAP];
static int g_nav_head = 0;
static int g_nav_tail = 0;
static int g_nav_count = 0;
static int g_nav_confirm_pending = 0;

static u16 act_pad_mask(int act) {
    return (act >= 0 && act < PS2_ACT_BUTTONS) ? (u16)(1u << act) : 0u;
}

static int nav_opposite_act(int act) {
    switch (act) {
    case PS2_ACT_UP:    return PS2_ACT_DOWN;
    case PS2_ACT_DOWN:  return PS2_ACT_UP;
    case PS2_ACT_LEFT:  return PS2_ACT_RIGHT;
    case PS2_ACT_RIGHT: return PS2_ACT_LEFT;
    default:            return -1;
    }
}

static int nav_queue_has_locked(int act) {
    for (int i = 0; i < g_nav_count; i++) {
        int idx = (g_nav_head + i) % PS2_MENU_NAV_QUEUE_CAP;
        if ((int)g_nav_queue[idx] == act) return 1;
    }
    return 0;
}

static int step_item_locked(int cur, int depth, int dir_act) {
    int dir_i = -1;
    switch (dir_act) {
    case PS2_ACT_UP:    dir_i = 0; break;
    case PS2_ACT_DOWN:  dir_i = 1; break;
    case PS2_ACT_LEFT:  dir_i = 2; break;
    case PS2_ACT_RIGHT: dir_i = 3; break;
    default: return -1;
    }

    const ps2_menu_touch_item *by_idx[PS2_MENU_TOUCH_MAX_ITEMS];
    uint8_t present[PS2_MENU_TOUCH_MAX_ITEMS];
    uint8_t enabled[PS2_MENU_TOUCH_MAX_ITEMS];
    memset(by_idx, 0, sizeof by_idx);
    memset(present, 0, sizeof present);
    memset(enabled, 0, sizeof enabled);
    int has_graph = 0;
    int max_idx = -1;

    for (int i = 0; i < g_pub_count; i++) {
        const ps2_menu_touch_item *it = &g_pub_items[i];
        if ((int)it->depth != depth) continue;
        int idx = (int)it->index;
        if (idx >= 0 && idx < PS2_MENU_TOUCH_MAX_ITEMS) {
            by_idx[idx] = it;
            present[idx] = 1u;
            enabled[idx] = it->enabled;
            if (idx > max_idx) max_idx = idx;
            if (it->nav[0] >= 0 || it->nav[1] >= 0 || it->nav[2] >= 0 || it->nav[3] >= 0) {
                has_graph = 1;
            }
        }
    }

    if (has_graph) {
        if (cur >= 0 && cur < PS2_MENU_TOUCH_MAX_ITEMS && by_idx[cur]) {
            int next = (int)by_idx[cur]->nav[dir_i];
            if (next >= 0 && next < PS2_MENU_TOUCH_MAX_ITEMS && by_idx[next] && by_idx[next]->enabled) {
                /* Reject wrap-around edges in the same vertical column so swiping clamps at top/bottom. */
                float cx_cur = 0.5f * (by_idx[cur]->x0 + by_idx[cur]->x1);
                float cy_cur = 0.5f * (by_idx[cur]->y0 + by_idx[cur]->y1);
                float cx_nxt = 0.5f * (by_idx[next]->x0 + by_idx[next]->x1);
                float cy_nxt = 0.5f * (by_idx[next]->y0 + by_idx[next]->y1);
                if (fabsf(cx_nxt - cx_cur) <= 40.0f) {
                    if (dir_act == PS2_ACT_DOWN && cy_nxt < cy_cur - 2.0f) return -1;
                    if (dir_act == PS2_ACT_UP   && cy_nxt > cy_cur + 2.0f) return -1;
                }
                return next;
            }
        }
        return -1;
    }

    if (dir_act != PS2_ACT_UP && dir_act != PS2_ACT_DOWN) return -1;
    int count = (g_active_max >= max_idx) ? (g_active_max + 1) : (max_idx + 1);
    if (count <= 1 || count > PS2_MENU_TOUCH_MAX_ITEMS || cur < 0 || cur >= count) return -1;
    int delta = (dir_act == PS2_ACT_DOWN) ? 1 : -1;
    for (int p = cur + delta; p >= 0 && p < count; p += delta) {
        if (present[p] && enabled[p]) {
            return p;
        }
    }
    return -1;
}

static int compute_move_dir_locked(int cur, int target, int depth);

static int first_valid_edge_locked(int cur, int depth, int target) {
    static const int kDirActs[4] = {
        PS2_ACT_UP, PS2_ACT_DOWN, PS2_ACT_LEFT, PS2_ACT_RIGHT
    };
    int pref = compute_move_dir_locked(cur, target, depth);
    for (int i = 0; i < g_pub_count; i++) {
        const ps2_menu_touch_item *it = &g_pub_items[i];
        if ((int)it->depth != depth || (int)it->index != cur) continue;
        int pref_d = (pref == PS2_ACT_UP) ? 0 : (pref == PS2_ACT_DOWN) ? 1 :
                     (pref == PS2_ACT_LEFT) ? 2 : 3;
        if (it->nav[pref_d] >= 0) return pref;
        for (int d = 0; d < 4; d++) {
            if (it->nav[d] >= 0) return kDirActs[d];
        }
        break;
    }
    return pref;
}

static void nav_queue_clear_locked(void) {
    g_nav_head = 0;
    g_nav_tail = 0;
    g_nav_count = 0;
    g_nav_confirm_pending = 0;
    g_nav_target_valid = 0;
    g_nav_target_idx = -1;
}

static void nav_queue_push_locked(int act) {
    if (g_nav_count >= PS2_MENU_NAV_QUEUE_CAP) return;
    g_nav_queue[g_nav_tail] = (int8_t)act;
    g_nav_tail = (g_nav_tail + 1) % PS2_MENU_NAV_QUEUE_CAP;
    g_nav_count++;
}

static int nav_queue_pop_locked(void) {
    if (g_nav_count <= 0) return -1;
    int act = (int)g_nav_queue[g_nav_head];
    g_nav_head = (g_nav_head + 1) % PS2_MENU_NAV_QUEUE_CAP;
    g_nav_count--;
    return act;
}

static void read_label(u32 str_ptr, char out[32]) {
    size_t pos = 0;
    out[0] = '\0';
    if (str_ptr < 0x00100000u || str_ptr + 32u >= PS2_RAM_SIZE) return;
    for (u32 i = 0; i < 31u; i++) {
        u8 ch = ps2_r8(str_ptr + i);
        if (ch == 0u) break;
        if (ch >= 0x20u && ch <= 0x7Eu) {
            out[pos++] = (char)ch;
        } else {
            break;
        }
    }
    out[pos] = '\0';
}

/* ---- Cleanroom Hooks (EE Thread) ---- */

static float read_ui_black_fade(u32 ui_ctx) {
    if (ui_ctx < 0x00100000u || ui_ctx + 64u >= PS2_RAM_SIZE) return 0.0f;
    u32 fade_mode = ps2_r32(ui_ctx + 44u);
    if (fade_mode == 1u || fade_mode == 2u) {
        u32 bits = ps2_r32(ui_ctx + 56u);
        float f = 0.0f;
        memcpy(&f, &bits, 4);
        if (isfinite(f)) {
            if (f < 0.0f) return 0.0f;
            if (f > 1.0f) return 1.0f;
            return f;
        }
    }
    return 0.0f;
}

/* Main Title sprite draw (sub_288AA0 @ 0x00288D8C, right before jal 0x002C77A0). */
void hook_title_prompt_main(ps2_ctx *ctx) {
    if (ctx->r[30].uw[0] != 2u) return; /* fp == 2 is title/press_srt_btn.gim */

    u32 alpha_u = ctx->r[19].uw[0] & 0xFFu; /* s3 */
    u32 sp = ctx->r[29].uw[0];
    u32 ui_ctx = (sp >= 0x00100000u && sp + 164u < PS2_RAM_SIZE) ? ps2_r32(sp + 160u) : 0u;
    float black = read_ui_black_fade(ui_ctx);
    float eff = (float)alpha_u / 128.0f;
    if (eff < 0.0f) eff = 0.0f;
    if (eff > 1.0f) eff = 1.0f;
    eff *= (1.0f - black);

    float gx0 = (float)(s32)ctx->r[22].uw[0]; /* s6 */
    float gy0 = (float)(s32)ctx->r[23].uw[0]; /* s7 */
    float gx1 = (float)(s32)ctx->r[17].uw[0]; /* s1 */
    float gy1 = (float)(s32)ctx->r[18].uw[0]; /* s2 */

    int rep = ps2_menu_touch_report_title_prompt(0, eff, gx0, gy0, gx1, gy1);
    if (rep) {
        ctx->r[19].ud[0] = 0u;
    }
}

/* Arcade Title sprite draw (sub_2B0168 @ 0x002B0390, right before jal 0x002C77A0). */
void hook_title_prompt_arcade(ps2_ctx *ctx) {
    if (ctx->r[19].uw[0] != 1u) return; /* s3 == 1 is title/am/am_press_srt_btn.gim */

    u32 alpha_u = ctx->r[16].uw[0] & 0xFFu; /* s0 */
    u32 ui_ctx = ctx->r[22].uw[0];          /* s6 */
    u32 sp = ctx->r[29].uw[0];
    float black = read_ui_black_fade(ui_ctx);
    float eff = (float)alpha_u / 128.0f;
    if (eff < 0.0f) eff = 0.0f;
    if (eff > 1.0f) eff = 1.0f;
    eff *= (1.0f - black);

    float gx0 = (sp >= 0x00100000u && sp + 20u < PS2_RAM_SIZE) ? (float)(s32)ps2_r32(sp + 0u)  : 167.0f;
    float gy0 = (sp >= 0x00100000u && sp + 20u < PS2_RAM_SIZE) ? (float)(s32)ps2_r32(sp + 16u) : 392.0f;
    float gx1 = (float)(s32)ctx->r[17].uw[0]; /* s1 */
    float gy1 = (float)(s32)ctx->r[18].uw[0]; /* s2 */

    int rep = ps2_menu_touch_report_title_prompt(1, eff, gx0, gy0, gx1, gy1);
    if (rep) {
        ctx->r[16].ud[0] = 0u;
    }
}

void hook_menu_player_control(ps2_ctx *ctx) {
    (void)ctx;
    ps2_menu_touch_note_flight_active();
}

void hook_menu_tree_input(ps2_ctx *ctx) {
    u32 ctrl = ps2_arg(ctx, 0);
    if (ctrl < 0x00100000u || ctrl + 540u >= PS2_RAM_SIZE) return;

    int depth = (int)(s8)ps2_r8(ctrl + 469u);
    int max_i = (int)(s8)ps2_r8(ctrl + 470u);
    int sel   = (int)ps2_r8(ctrl + 471u);
    int jumped = ps2_menu_touch_consume_direct_sel(ctrl, depth, max_i);
    if (jumped >= 0 && jumped != sel) {
        ps2_w8(ctrl + 471u, (u8)jumped);
        sel = jumped;
    }
    ps2_menu_touch_publish_input(ctrl, depth, max_i, sel, 0);
    ps2_menu_touch_set_jump_mode(PS2_MENU_JUMP_DIRECT_SEL);
}

void hook_menu_tree_draw_begin(ps2_ctx *ctx) {
    u32 ctrl = ps2_arg(ctx, 0);
    int draw_depth = (ctrl >= 0x00100000u && ctrl + 32u < PS2_RAM_SIZE)
                   ? (int)(s8)ps2_r8(ctrl + 20u)
                   : 0;
    ps2_menu_touch_draw_begin(draw_depth);
}

void hook_menu_tree_draw_item(ps2_ctx *ctx) {
    u32 item  = ps2_arg(ctx, 0);
    u32 depth = ps2_arg(ctx, 1);
    u32 idx   = ps2_arg(ctx, 2);
    u32 level = ps2_arg(ctx, 3);

    if (item < 0x00100000u || item + 36u >= PS2_RAM_SIZE) return;
    if (level < 0x00100000u || level + 28u >= PS2_RAM_SIZE) return;

    u16 flags = ps2_r16(item + 10u);
    if ((flags & 0x0002u) == 0u) return;

    u16 state = ps2_r16(item + 8u);
    if (state != 1u) return;

    u16 anim = ps2_r16(item + 12u);
    if (anim != 1536u && anim != 1280u) return;

    u16 w = ps2_r16(item + 14u);
    if (w < 16u || w > 640u) return;

    int x0 = (int)(s16)ps2_r16(level + 24u) + (int)(s16)ps2_r16(item + 32u);
    int y0 = (int)(s16)ps2_r16(level + 26u) + (int)(s16)ps2_r16(item + 34u);
    int x1 = x0 + (int)w;
    int y1 = y0 + 28;

    u32 node = ps2_r32(item + 28u);
    int enabled = (node >= 0x00100000u && node < PS2_RAM_SIZE)
                ? (ps2_r8(node) != 0u ? 1 : 0)
                : 1;
    int selected = (flags & 0x0010u) != 0u ? 1 : 0;

    char label[32];
    read_label(ps2_r32(item + 24u), label);
    ps2_menu_touch_draw_add_item((uint8_t)(depth & 0xFFu), (uint8_t)(idx & 0xFFu),
                                 (uint8_t)enabled, (uint8_t)selected,
                                 (float)x0, (float)y0, (float)x1, (float)y1,
                                 level, node, label);
}

void hook_menu_tree_draw_end(ps2_ctx *ctx) {
    (void)ctx;
    ps2_menu_touch_draw_end();
}

/* ---- Helpers ---- */

static int active_locked(u64 now) {
    return (g_pub_count > 0 && now <= g_pub_field + 8u && now <= g_input_field + 12u) ? 1 : 0;
}

static int in_flight_now(u64 now) {
    u64 mf = atomic_load_explicit(&g_menu_override_field, memory_order_relaxed);
    if (mf > 0u && now <= mf + 6u) return 0;
    u64 ff = atomic_load_explicit(&g_flight_field, memory_order_relaxed);
    return (ff > 0u && now <= ff + 45u) ? 1 : 0;
}

static int compute_move_dir_locked(int cur, int target, int depth) {
    if (cur == target) return PS2_ACT_DOWN;

    /* Check for optional 4-way navigation graph (CSWG front-end menus). */
    const ps2_menu_touch_item *by_idx[PS2_MENU_TOUCH_MAX_ITEMS];
    memset(by_idx, 0, sizeof by_idx);
    int has_graph = 0;
    for (int i = 0; i < g_pub_count; i++) {
        const ps2_menu_touch_item *it = &g_pub_items[i];
        if ((int)it->depth != depth) continue;
        int idx = (int)it->index;
        if (idx >= 0 && idx < PS2_MENU_TOUCH_MAX_ITEMS) {
            by_idx[idx] = it;
            if (it->nav[0] >= 0 || it->nav[1] >= 0 || it->nav[2] >= 0 || it->nav[3] >= 0) {
                has_graph = 1;
            }
        }
    }

    if (has_graph && cur >= 0 && cur < PS2_MENU_TOUCH_MAX_ITEMS &&
        target >= 0 && target < PS2_MENU_TOUCH_MAX_ITEMS &&
        by_idx[cur] && by_idx[target]) {
        static const int kDirActs[4] = {
            PS2_ACT_UP, PS2_ACT_DOWN, PS2_ACT_LEFT, PS2_ACT_RIGHT
        };
        uint8_t visited[PS2_MENU_TOUCH_MAX_ITEMS];
        int first_act[PS2_MENU_TOUCH_MAX_ITEMS];
        int queue[PS2_MENU_TOUCH_MAX_ITEMS];
        memset(visited, 0, sizeof visited);
        memset(first_act, 0, sizeof first_act);
        int head = 0, tail = 0;
        visited[cur] = 1;
        queue[tail++] = cur;
        while (head < tail) {
            int u = queue[head++];
            const ps2_menu_touch_item *iu = by_idx[u];
            if (!iu) continue;
            for (int d = 0; d < 4; d++) {
                int v = (int)iu->nav[d];
                if (v < 0 || v >= PS2_MENU_TOUCH_MAX_ITEMS || !by_idx[v] || !by_idx[v]->enabled) {
                    continue;
                }
                if (visited[v]) continue;
                int act = (u == cur) ? kDirActs[d] : first_act[u];
                if (v == target) return act;
                visited[v] = 1;
                first_act[v] = act;
                if (tail < PS2_MENU_TOUCH_MAX_ITEMS) queue[tail++] = v;
            }
        }
        float cx0 = 0.5f * (by_idx[cur]->x0 + by_idx[cur]->x1);
        float cy0 = 0.5f * (by_idx[cur]->y0 + by_idx[cur]->y1);
        float cx1 = 0.5f * (by_idx[target]->x0 + by_idx[target]->x1);
        float cy1 = 0.5f * (by_idx[target]->y0 + by_idx[target]->y1);
        float dx = cx1 - cx0;
        float dy = cy1 - cy0;
        if (fabsf(dx) > fabsf(dy)) {
            return (dx > 0.0f) ? PS2_ACT_RIGHT : PS2_ACT_LEFT;
        }
        return (dy > 0.0f) ? PS2_ACT_DOWN : PS2_ACT_UP;
    }

    uint8_t present[PS2_MENU_TOUCH_MAX_ITEMS];
    uint8_t enabled[PS2_MENU_TOUCH_MAX_ITEMS];
    memset(present, 0, sizeof present);
    memset(enabled, 0, sizeof enabled);
    int max_idx = -1;

    for (int i = 0; i < g_pub_count; i++) {
        const ps2_menu_touch_item *it = &g_pub_items[i];
        if ((int)it->depth != depth) continue;
        int idx = (int)it->index;
        if (idx >= 0 && idx < PS2_MENU_TOUCH_MAX_ITEMS) {
            present[idx] = 1;
            enabled[idx] = it->enabled;
            if (idx > max_idx) max_idx = idx;
        }
    }

    int count = (g_active_max >= max_idx) ? (g_active_max + 1) : (max_idx + 1);
    if (count <= 1 || count > PS2_MENU_TOUCH_MAX_ITEMS || cur < 0 || target < 0 ||
        cur >= count || target >= count) {
        return (target > cur) ? PS2_ACT_DOWN : PS2_ACT_UP;
    }

    int fwd = 0;
    int found_fwd = 0;
    int p = cur;
    for (int step = 0; step < count; step++) {
        p = (p + 1) % count;
        if (!present[p] || enabled[p]) fwd++;
        if (p == target) {
            found_fwd = 1;
            break;
        }
    }

    int bwd = 0;
    int found_bwd = 0;
    p = cur;
    for (int step = 0; step < count; step++) {
        p = (p - 1 + count) % count;
        if (!present[p] || enabled[p]) bwd++;
        if (p == target) {
            found_bwd = 1;
            break;
        }
    }

    if (found_fwd && found_bwd) {
        return (fwd <= bwd) ? PS2_ACT_DOWN : PS2_ACT_UP;
    }
    return (target > cur) ? PS2_ACT_DOWN : PS2_ACT_UP;
}

static void fill_host_rect(const ps2_present_rect *pr,
                           float gx0, float gy0, float gx1, float gy1,
                           float disp_w, float disp_h,
                           float *hx0, float *hy0, float *hx1, float *hy1) {
    float sx = (pr->swap_w > 0.0f && disp_w > 0.0f) ? (disp_w / pr->swap_w) : 1.0f;
    float sy = (pr->swap_h > 0.0f && disp_h > 0.0f) ? (disp_h / pr->swap_h) : 1.0f;
    float x0 = pr->host_x + ((gx0 - pr->guest_x) / pr->guest_w) * pr->host_w;
    float y0 = pr->host_y + ((gy0 - pr->guest_y) / pr->guest_h) * pr->host_h;
    float x1 = pr->host_x + ((gx1 - pr->guest_x) / pr->guest_w) * pr->host_w;
    float y1 = pr->host_y + ((gy1 - pr->guest_y) / pr->guest_h) * pr->host_h;
    if (hx0) *hx0 = x0 * sx;
    if (hy0) *hy0 = y0 * sy;
    if (hx1) *hx1 = x1 * sx;
    if (hy1) *hy1 = y1 * sy;
}

static int menu_touch_supported(void) {
#if defined(__ANDROID__) && defined(PS2_CLEANROOM)
    return ps2_android_has_title_cap(PS2_TITLE_CAP_MENU_TOUCH);
#else
    return 1;
#endif
}

/* ---- Public API ---- */

void ps2_menu_touch_publish_input(uint32_t ctrl, int depth, int max_idx,
                                  int sel, int clear_flight) {
    if (!menu_touch_supported()) return;
    u64 now = ps2_kernel_vblank_count();
    if (clear_flight) {
        atomic_store_explicit(&g_menu_override_field, now, memory_order_relaxed);
        atomic_store_explicit(&g_flight_field, 0u, memory_order_relaxed);
    }
    u16 host_btns = ps2_pad_host_buttons(0);
    pthread_mutex_lock(&g_lock);
    g_input_field = now;
    g_active_ctrl = ctrl;
    g_active_depth = depth;
    g_active_max = max_idx;
    g_active_sel = sel;
    if (g_step_phase == STEP_NAV_PRESS || g_step_phase == STEP_MOVE_PRESS) {
        u16 mask = act_pad_mask(g_step_move_act);
        if (mask && (host_btns & mask) != 0u) g_step_press_seen++;
    } else if (g_step_phase == STEP_NAV_RELEASE || g_step_phase == STEP_MOVE_RELEASE ||
               g_step_phase == STEP_CONFIRM_DELAY) {
        u16 mask = act_pad_mask(g_step_move_act);
        if (mask && (host_btns & mask) == 0u) g_step_zero_seen = 1;
    }
    pthread_mutex_unlock(&g_lock);
}

void ps2_menu_touch_set_jump_mode(int mode) {
    if (mode < PS2_MENU_JUMP_NONE || mode > PS2_MENU_JUMP_FOCUS_HOOK) {
        mode = PS2_MENU_JUMP_NONE;
    }
    pthread_mutex_lock(&g_lock);
    if (g_jump_mode != mode) {
        g_jump_mode = mode;
        g_nav_target_valid = 0;
        g_nav_target_idx = -1;
    }
    pthread_mutex_unlock(&g_lock);
}

int ps2_menu_touch_consume_direct_sel(uint32_t ctrl, int depth, int max_idx) {
    if (!menu_touch_supported()) return -1;
    u64 now = ps2_kernel_vblank_count();
    int ret = -1;
    pthread_mutex_lock(&g_lock);
    if (g_jump_mode == PS2_MENU_JUMP_DIRECT_SEL &&
        g_nav_target_valid &&
        g_nav_target_ctrl == ctrl &&
        g_nav_target_depth == depth &&
        g_nav_target_idx >= 0 &&
        g_nav_target_idx <= max_idx) {
        ret = g_nav_target_idx;
        g_nav_target_valid = 0;
        g_nav_target_idx = -1;
        g_active_sel = ret;
        if (g_nav_confirm_pending) {
            g_nav_confirm_pending = 0;
            g_step_phase = STEP_CONFIRM_PRESS;
            g_step_target_ctrl = ctrl;
            g_step_target_depth = depth;
            g_step_target_idx = ret;
            g_step_start_field = now;
            g_step_phase_field = now;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return ret;
}

int ps2_menu_touch_consume_focus_jump(uint32_t ctrl, int depth) {
    if (!menu_touch_supported()) return -1;
    int ret = -1;
    pthread_mutex_lock(&g_lock);
    if (g_jump_mode == PS2_MENU_JUMP_FOCUS_HOOK &&
        g_nav_target_valid &&
        g_nav_target_ctrl == ctrl &&
        g_nav_target_depth == depth &&
        g_nav_target_idx >= 0 &&
        g_nav_target_idx <= g_active_max) {
        ret = g_nav_target_idx;
        g_nav_target_valid = 0;
        g_nav_target_idx = -1;
        g_step_target_idx = ret;
    }
    pthread_mutex_unlock(&g_lock);
    return ret;
}
void ps2_menu_touch_draw_begin(int draw_depth) {
    g_work_count = 0;
    g_work_draw_depth = draw_depth;
}

void ps2_menu_touch_draw_add_item_ex(uint8_t depth, uint8_t index,
                                     uint8_t enabled, uint8_t selected,
                                     float x0, float y0, float x1, float y1,
                                     uint32_t level_addr, uint32_t node_addr,
                                     const char *label, const int16_t nav[4]) {
    if (!menu_touch_supported() || g_work_count >= PS2_MENU_TOUCH_MAX_ITEMS) return;
    ps2_menu_touch_item *dst = &g_work_items[g_work_count++];
    dst->depth = depth;
    dst->index = index;
    dst->enabled = enabled;
    dst->selected = selected;
    dst->x0 = x0;
    dst->y0 = y0;
    dst->x1 = x1;
    dst->y1 = y1;
    dst->level_addr = level_addr;
    dst->node_addr = node_addr;
    if (nav) {
        for (int i = 0; i < 4; i++) dst->nav[i] = nav[i];
    } else {
        for (int i = 0; i < 4; i++) dst->nav[i] = -1;
    }
    if (label && label[0]) {
        size_t n = strlen(label);
        if (n > 31u) n = 31u;
        memcpy(dst->label, label, n);
        dst->label[n] = '\0';
    } else {
        dst->label[0] = '\0';
    }
}

void ps2_menu_touch_draw_add_item(uint8_t depth, uint8_t index,
                                  uint8_t enabled, uint8_t selected,
                                  float x0, float y0, float x1, float y1,
                                  uint32_t level_addr, uint32_t node_addr,
                                  const char *label) {
    ps2_menu_touch_draw_add_item_ex(depth, index, enabled, selected,
                                    x0, y0, x1, y1,
                                    level_addr, node_addr, label, NULL);
}

void ps2_menu_touch_draw_end(void) {
    if (!menu_touch_supported()) return;
    u64 now = ps2_kernel_vblank_count();
    pthread_mutex_lock(&g_lock);
    if (g_work_count > 0) {
        memcpy(g_pub_items, g_work_items, (size_t)g_work_count * sizeof(ps2_menu_touch_item));
        atomic_store_explicit(&g_last_valid_pub_field, now, memory_order_relaxed);
    }
    g_pub_count = g_work_count;
    g_pub_field = now;
    pthread_mutex_unlock(&g_lock);
}

void ps2_menu_touch_clear_transition(void) {
    atomic_store_explicit(&g_last_valid_pub_field, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_last_title_field, 0u, memory_order_relaxed);
}

void ps2_menu_touch_note_flight_active(void) {
    atomic_store_explicit(&g_flight_field, ps2_kernel_vblank_count(), memory_order_relaxed);
    ps2_menu_touch_clear_transition();
}

int ps2_menu_touch_report_title_prompt(int is_arcade, float alpha,
                                       float gx0, float gy0,
                                       float gx1, float gy1) {
    if (!menu_touch_supported()) return 0;
    if (!isfinite(alpha) || alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;

    int rep = atomic_load_explicit(&g_prompt_replace_on, memory_order_relaxed);
    u64 now = ps2_kernel_vblank_count();
    atomic_store_explicit(&g_last_title_field, now, memory_order_relaxed);

    pthread_mutex_lock(&g_lock);
    g_title_prompt.active = 1;
    g_title_prompt.is_arcade = is_arcade ? 1 : 0;
    g_title_prompt.suppressed = rep;
    g_title_prompt.alpha = alpha;
    g_title_prompt.gx0 = gx0;
    g_title_prompt.gy0 = gy0;
    g_title_prompt.gx1 = gx1;
    g_title_prompt.gy1 = gy1;
    g_title_prompt.last_field = now;
    pthread_mutex_unlock(&g_lock);
    return rep;
}

void ps2_menu_touch_note_scene_direct(int screen_mode, int is_arcade, int is_boot_mc_check) {
    if (!menu_touch_supported()) return;
    u64 now = ps2_kernel_vblank_count();
    atomic_store_explicit(&g_direct_seen, 1, memory_order_relaxed);
    atomic_store_explicit(&g_direct_mode, screen_mode, memory_order_relaxed);
    atomic_store_explicit(&g_direct_arcade, is_arcade ? 1 : 0, memory_order_relaxed);
    atomic_store_explicit(&g_direct_field, now, memory_order_relaxed);
    if (screen_mode == PS2_TOUCH_SCREEN_TITLE) {
        atomic_store_explicit(&g_last_title_field, now, memory_order_relaxed);
    } else if (screen_mode == PS2_TOUCH_SCREEN_FMV) {
        atomic_store_explicit(&g_flight_field, 0u, memory_order_relaxed);
    }
    if (screen_mode == PS2_TOUCH_SCREEN_BOOT && is_boot_mc_check) {
        u64 expected = 0u;
        atomic_compare_exchange_strong_explicit(&g_direct_mc_start_field, &expected, now,
                                                memory_order_relaxed, memory_order_relaxed);
    } else {
        atomic_store_explicit(&g_direct_mc_start_field, 0u, memory_order_relaxed);
    }
}

void ps2_menu_touch_note_scene(uint32_t obj, uint32_t tab,
                               uint32_t major, uint32_t minor, uint32_t fn) {
    (void)obj;
    if (!menu_touch_supported()) return;
    if (tab != AC5_UI_SCENE_TABLE) return;
    u64 now = ps2_kernel_vblank_count();
    atomic_store_explicit(&g_ui_seen, 1, memory_order_relaxed);
    atomic_store_explicit(&g_ui_major, major, memory_order_relaxed);
    atomic_store_explicit(&g_ui_minor, minor, memory_order_relaxed);
    atomic_store_explicit(&g_ui_fn, fn, memory_order_relaxed);
    atomic_store_explicit(&g_ui_field, now, memory_order_relaxed);
    if (major == AC5_UI_MAJOR_TITLE || major == AC5_UI_MAJOR_ARCADE_TL ||
        ((major == AC5_UI_MAJOR_MAIN_MENU || major == AC5_UI_MAJOR_MISSION_MENU) && minor < 4u)) {
        atomic_store_explicit(&g_last_title_field, now, memory_order_relaxed);
    } else if (major == AC5_UI_MAJOR_MISSION_TITLE) {
        atomic_store_explicit(&g_flight_field, 0u, memory_order_relaxed);
        ps2_menu_touch_clear_transition();
    }
    if (major == AC5_UI_MAJOR_BOOT && minor == 4u) {
        u64 expected = 0u;
        atomic_compare_exchange_strong_explicit(&g_boot_mc_start_field, &expected, now,
                                                memory_order_relaxed, memory_order_relaxed);
    } else {
        atomic_store_explicit(&g_boot_mc_start_field, 0u, memory_order_relaxed);
    }
}

int ps2_menu_touch_screen_mode(void) {
    if (!menu_touch_supported()) return PS2_TOUCH_SCREEN_NORMAL;
    u64 now = ps2_kernel_vblank_count();
    if (in_flight_now(now)) return PS2_TOUCH_SCREEN_NORMAL;
    if (ps2_menu_touch_is_active()) return PS2_TOUCH_SCREEN_NORMAL;

    if (atomic_load_explicit(&g_direct_seen, memory_order_relaxed)) {
        int dm = atomic_load_explicit(&g_direct_mode, memory_order_relaxed);
        u64 df = atomic_load_explicit(&g_direct_field, memory_order_relaxed);
        int dfresh = (now <= df + 12u) ? 1 : 0;

        if (dfresh && dm == PS2_TOUCH_SCREEN_TITLE) {
            return PS2_TOUCH_SCREEN_TITLE;
        }

        pthread_mutex_lock(&g_lock);
        u64 tp_field = g_title_prompt.last_field;
        pthread_mutex_unlock(&g_lock);
        if (tp_field > 0u && now <= tp_field + 8u) {
            return PS2_TOUCH_SCREEN_TITLE;
        }

        if (ps2_perf_ipu_active() || (dfresh && dm == PS2_TOUCH_SCREEN_FMV)) {
            return PS2_TOUCH_SCREEN_FMV;
        }

        if (dfresh && dm == PS2_TOUCH_SCREEN_BOOT) {
            u64 mc0 = atomic_load_explicit(&g_direct_mc_start_field, memory_order_relaxed);
            if (mc0 > 0u && now > mc0 + 90u) {
                return PS2_TOUCH_SCREEN_NORMAL;
            }
            return PS2_TOUCH_SCREEN_BOOT;
        }

        return PS2_TOUCH_SCREEN_NORMAL;
    }

    int ui_seen  = atomic_load_explicit(&g_ui_seen, memory_order_relaxed);
    u32 ui_major = atomic_load_explicit(&g_ui_major, memory_order_relaxed);
    u32 ui_minor = atomic_load_explicit(&g_ui_minor, memory_order_relaxed);
    u64 ui_field = atomic_load_explicit(&g_ui_field, memory_order_relaxed);
    int ui_fresh = (ui_seen && now <= ui_field + 12u) ? 1 : 0;

    if (ui_fresh && (ui_major == AC5_UI_MAJOR_TITLE || ui_major == AC5_UI_MAJOR_ARCADE_TL)) {
        return PS2_TOUCH_SCREEN_TITLE;
    }

    pthread_mutex_lock(&g_lock);
    u64 tp_field = g_title_prompt.last_field;
    pthread_mutex_unlock(&g_lock);
    if (tp_field > 0u && now <= tp_field + 8u) {
        return PS2_TOUCH_SCREEN_TITLE;
    }

    if (ps2_perf_ipu_active() ||
        (ui_fresh && (ui_major == AC5_UI_MAJOR_FMV || ui_major == AC5_UI_MAJOR_MISSION_TITLE))) {
        return PS2_TOUCH_SCREEN_FMV;
    }

    if (!ui_seen) {
        return PS2_TOUCH_SCREEN_BOOT;
    }

    if (ui_fresh && ui_major == AC5_UI_MAJOR_BOOT) {
        if (ui_minor == 4u) {
            u64 mc0 = atomic_load_explicit(&g_boot_mc_start_field, memory_order_relaxed);
            if (mc0 > 0u && now > mc0 + 90u) {
                return PS2_TOUCH_SCREEN_NORMAL;
            }
        }
        return PS2_TOUCH_SCREEN_BOOT;
    }

    return PS2_TOUCH_SCREEN_NORMAL;
}

int ps2_menu_touch_is_arcade_title(void) {
    if (!menu_touch_supported()) return 0;
    u64 now = ps2_kernel_vblank_count();
    if (atomic_load_explicit(&g_direct_seen, memory_order_relaxed)) {
        int dm = atomic_load_explicit(&g_direct_mode, memory_order_relaxed);
        u64 df = atomic_load_explicit(&g_direct_field, memory_order_relaxed);
        if (now <= df + 12u && dm == PS2_TOUCH_SCREEN_TITLE) {
            return atomic_load_explicit(&g_direct_arcade, memory_order_relaxed) ? 1 : 0;
        }
    }
    int ui_seen  = atomic_load_explicit(&g_ui_seen, memory_order_relaxed);
    u32 ui_major = atomic_load_explicit(&g_ui_major, memory_order_relaxed);
    u64 ui_field = atomic_load_explicit(&g_ui_field, memory_order_relaxed);
    if (ui_seen && now <= ui_field + 12u && ui_major == AC5_UI_MAJOR_ARCADE_TL) {
        return 1;
    }
    pthread_mutex_lock(&g_lock);
    int arc = (g_title_prompt.last_field > 0u &&
               now <= g_title_prompt.last_field + 8u &&
               g_title_prompt.is_arcade) ? 1 : 0;
    pthread_mutex_unlock(&g_lock);
    return arc;
}

const char *ps2_menu_touch_screen_mode_name(int mode) {
    switch (mode) {
    case PS2_TOUCH_SCREEN_BOOT:  return "boot";
    case PS2_TOUCH_SCREEN_TITLE: return "title";
    case PS2_TOUCH_SCREEN_FMV:   return "fmv";
    default:                     return "normal";
    }
}

void ps2_menu_touch_set_prompt_replace(int on) {
    if (!menu_touch_supported()) on = 0;
    atomic_store_explicit(&g_prompt_replace_on, on ? 1 : 0, memory_order_relaxed);
}

int ps2_menu_touch_get_title_prompt(ps2_title_prompt_state *out) {
    if (!out) return 0;
    if (!menu_touch_supported()) {
        memset(out, 0, sizeof *out);
        return 0;
    }
    u64 now = ps2_kernel_vblank_count();
    pthread_mutex_lock(&g_lock);
    *out = g_title_prompt;
    pthread_mutex_unlock(&g_lock);
    out->active = (out->last_field > 0u && now <= out->last_field + 8u) ? 1 : 0;
    return out->active;
}

int ps2_menu_touch_guest_rect_to_host(float gx0, float gy0, float gx1, float gy1,
                                      float disp_w, float disp_h,
                                      float *hx0, float *hy0,
                                      float *hx1, float *hy1) {
    ps2_present_rect pr;
    if (!ps2_video_get_present_rect(&pr)) return 0;
    if (pr.host_w <= 1.0f || pr.host_h <= 1.0f || pr.guest_w <= 1.0f || pr.guest_h <= 1.0f) return 0;
    fill_host_rect(&pr, gx0, gy0, gx1, gy1, disp_w, disp_h, hx0, hy0, hx1, hy1);
    return 1;
}

int ps2_menu_touch_is_active(void) {
    if (!menu_touch_supported()) return 0;
    u64 now = ps2_kernel_vblank_count();
    if (in_flight_now(now)) return 0;
    pthread_mutex_lock(&g_lock);
    int act = active_locked(now);
    pthread_mutex_unlock(&g_lock);
    return act;
}

int ps2_menu_touch_is_transition(void) {
    if (!menu_touch_supported()) return 0;
    u64 now = ps2_kernel_vblank_count();
    if (in_flight_now(now)) return 0;
    if (ps2_menu_touch_is_active()) return 0;
    if (ps2_menu_touch_screen_mode() != PS2_TOUCH_SCREEN_NORMAL) return 0;
    u64 last_pub = atomic_load_explicit(&g_last_valid_pub_field, memory_order_relaxed);
    if (last_pub > 0u && now >= last_pub && (now - last_pub) <= PS2_MENU_TRANSITION_HOLD_FIELDS) {
        return 1;
    }
    u64 last_title = atomic_load_explicit(&g_last_title_field, memory_order_relaxed);
    if (last_title > 0u && now >= last_title && (now - last_title) <= PS2_MENU_TRANSITION_HOLD_FIELDS) {
        return 1;
    }
    return 0;
}

int ps2_menu_touch_in_flight(void) {
    return in_flight_now(ps2_kernel_vblank_count());
}

int ps2_menu_touch_get_snapshot(ps2_menu_touch_snapshot *out) {
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (!menu_touch_supported()) return 0;
    u64 now = ps2_kernel_vblank_count();
    out->in_flight = in_flight_now(now);

    pthread_mutex_lock(&g_lock);
    out->active = out->in_flight ? 0 : active_locked(now);
    out->count = g_pub_count;
    out->active_depth = g_active_depth;
    out->active_sel = g_active_sel;
    out->active_max = g_active_max;
    out->stepping = (g_step_phase != STEP_IDLE) ? 1 : 0;
    out->step_target_depth = g_step_target_depth;
    out->step_target_idx = g_step_target_idx;
    out->draw_field = g_pub_field;
    out->input_field = g_input_field;
    if (g_pub_count > 0) {
        memcpy(out->items, g_pub_items, (size_t)g_pub_count * sizeof(ps2_menu_touch_item));
    }
    pthread_mutex_unlock(&g_lock);
    return out->active;
}

int ps2_menu_touch_item_host_rect(const ps2_menu_touch_item *item,
                                  float disp_w, float disp_h,
                                  float *hx0, float *hy0,
                                  float *hx1, float *hy1) {
    ps2_present_rect pr;
    if (!item || !ps2_video_get_present_rect(&pr)) return 0;
    if (pr.host_w <= 1.0f || pr.host_h <= 1.0f || pr.guest_w <= 1.0f || pr.guest_h <= 1.0f) return 0;
    fill_host_rect(&pr, item->x0, item->y0, item->x1, item->y1,
                   disp_w, disp_h, hx0, hy0, hx1, hy1);
    return 1;
}

int ps2_menu_touch_hit_test(float norm_x, float norm_y, ps2_menu_touch_hit *out) {
    ps2_present_rect pr;
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (!menu_touch_supported()) return 0;

    u64 now = ps2_kernel_vblank_count();
    if (in_flight_now(now)) return 0;
    if (!ps2_video_get_present_rect(&pr)) return 0;
    if (pr.host_w <= 1.0f || pr.host_h <= 1.0f || pr.guest_w <= 1.0f || pr.guest_h <= 1.0f) return 0;

    float px = norm_x * pr.swap_w;
    float py = norm_y * pr.swap_h;
    if (px < pr.host_x || px > pr.host_x + pr.host_w ||
        py < pr.host_y || py > pr.host_y + pr.host_h) {
        return 0;
    }

    float gx = pr.guest_x + ((px - pr.host_x) / pr.host_w) * pr.guest_w;
    float gy = pr.guest_y + ((py - pr.host_y) / pr.host_h) * pr.guest_h;

    const float pad_x = 6.0f;
    const float pad_y = 4.0f;

    int found = 0;
    pthread_mutex_lock(&g_lock);
    if (active_locked(now)) {
        const ps2_menu_touch_item *hit_item = NULL;
        /* Pass 1: enabled items at active depth. */
        for (int i = 0; i < g_pub_count; i++) {
            const ps2_menu_touch_item *it = &g_pub_items[i];
            if (!it->enabled || (int)it->depth != g_active_depth) continue;
            if (gx >= it->x0 - pad_x && gx <= it->x1 + pad_x &&
                gy >= it->y0 - pad_y && gy <= it->y1 + pad_y) {
                hit_item = it;
                break;
            }
        }
        /* Pass 2: enabled items at parent depth (tapping parent column triggers Back). */
        if (!hit_item) {
            for (int i = 0; i < g_pub_count; i++) {
                const ps2_menu_touch_item *it = &g_pub_items[i];
                if (!it->enabled || (int)it->depth >= g_active_depth) continue;
                if (gx >= it->x0 - pad_x && gx <= it->x1 + pad_x &&
                    gy >= it->y0 - pad_y && gy <= it->y1 + pad_y) {
                    hit_item = it;
                    break;
                }
            }
        }
        if (hit_item) {
            out->depth = (int)hit_item->depth;
            out->index = (int)hit_item->index;
            out->enabled = (int)hit_item->enabled;
            out->selected = (int)hit_item->selected;
            out->gx0 = hit_item->x0;
            out->gy0 = hit_item->y0;
            out->gx1 = hit_item->x1;
            out->gy1 = hit_item->y1;
            memcpy(out->label, hit_item->label, sizeof out->label);
            fill_host_rect(&pr, hit_item->x0, hit_item->y0, hit_item->x1, hit_item->y1,
                           pr.swap_w, pr.swap_h,
                           &out->hx0, &out->hy0, &out->hx1, &out->hy1);
            found = 1;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return found;
}

int ps2_menu_touch_trigger(const ps2_menu_touch_hit *hit) {
    if (!menu_touch_supported() || !hit || !hit->enabled) return 0;
    u64 now = ps2_kernel_vblank_count();
    if (in_flight_now(now)) return 0;

    pthread_mutex_lock(&g_lock);
    if (!active_locked(now)) {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }

    g_step_start_field = now;
    g_step_phase_field = now;
    g_step_press_seen = 0;
    g_step_zero_seen = 0;
    g_step_count = 0;
    g_step_target_ctrl = g_active_ctrl;
    nav_queue_clear_locked();

    if (hit->depth < g_active_depth) {
        g_step_phase = STEP_BACK_PRESS;
        g_step_target_depth = hit->depth;
        g_step_target_idx = hit->index;
    } else if (hit->depth == g_active_depth) {
        g_step_target_depth = hit->depth;
        g_step_target_idx = hit->index;
        if (hit->index == g_active_sel) {
            g_step_phase = STEP_CONFIRM_PRESS;
        } else if (g_jump_mode == PS2_MENU_JUMP_DIRECT_SEL) {
            g_nav_target_valid = 1;
            g_nav_target_ctrl = g_active_ctrl;
            g_nav_target_depth = hit->depth;
            g_nav_target_idx = hit->index;
            g_nav_confirm_pending = 1;
            g_step_phase = STEP_IDLE;
        } else if (g_jump_mode == PS2_MENU_JUMP_FOCUS_HOOK) {
            g_nav_target_valid = 1;
            g_nav_target_ctrl = g_active_ctrl;
            g_nav_target_depth = hit->depth;
            g_nav_target_idx = hit->index;
            g_nav_confirm_pending = 1;
            g_step_phase = STEP_NAV_PRESS;
            g_step_move_act = first_valid_edge_locked(g_active_sel, hit->depth, hit->index);
            g_step_sel_before = g_active_sel;
        } else {
            g_step_phase = STEP_MOVE_PRESS;
            g_step_move_act = compute_move_dir_locked(g_active_sel, hit->index, hit->depth);
            g_step_sel_before = g_active_sel;
        }
    } else {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    pthread_mutex_unlock(&g_lock);
    return 1;
}

void ps2_menu_touch_trigger_nav(int dir_act) {
    if (!menu_touch_supported()) return;
    if (dir_act != PS2_ACT_UP && dir_act != PS2_ACT_DOWN &&
        dir_act != PS2_ACT_LEFT && dir_act != PS2_ACT_RIGHT) {
        return;
    }
    u64 now = ps2_kernel_vblank_count();
    u16 clear_mask = 0u;
    pthread_mutex_lock(&g_lock);
    if (!active_locked(now)) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (g_jump_mode == PS2_MENU_JUMP_DIRECT_SEL) {
        int base = (g_nav_target_valid && g_nav_target_ctrl == g_active_ctrl &&
                    g_nav_target_depth == g_active_depth)
                 ? g_nav_target_idx : g_active_sel;
        int next = step_item_locked(base, g_active_depth, dir_act);
        if (next >= 0) {
            g_nav_target_valid = 1;
            g_nav_target_ctrl = g_active_ctrl;
            g_nav_target_depth = g_active_depth;
            g_nav_target_idx = next;
        }
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (g_jump_mode == PS2_MENU_JUMP_FOCUS_HOOK) {
        if (g_step_phase == STEP_CONFIRM_PRESS || g_step_phase == STEP_BACK_PRESS) {
            pthread_mutex_unlock(&g_lock);
            return;
        }
        int base = (g_nav_target_valid && g_nav_target_ctrl == g_active_ctrl &&
                    g_nav_target_depth == g_active_depth)
                 ? g_nav_target_idx : g_active_sel;
        int next = step_item_locked(base, g_active_depth, dir_act);
        if (next < 0) {
            pthread_mutex_unlock(&g_lock);
            return;
        }
        g_nav_target_valid = 1;
        g_nav_target_ctrl = g_active_ctrl;
        g_nav_target_depth = g_active_depth;
        g_nav_target_idx = next;
        if (g_step_phase != STEP_NAV_PRESS && g_step_phase != STEP_NAV_RELEASE) {
            g_step_phase = STEP_NAV_PRESS;
            g_step_move_act = first_valid_edge_locked(g_active_sel, g_active_depth, next);
            g_step_sel_before = g_active_sel;
            g_step_target_ctrl = g_active_ctrl;
            g_step_target_depth = g_active_depth;
            g_step_target_idx = next;
            g_step_count = 0;
            g_step_start_field = now;
            g_step_phase_field = now;
            g_step_press_seen = 0;
            g_step_zero_seen = 0;
        } else if (next == g_active_sel) {
            clear_mask = act_pad_mask(g_step_move_act);
            g_nav_target_valid = 0;
            g_nav_target_idx = -1;
            g_step_phase = STEP_IDLE;
        }
        pthread_mutex_unlock(&g_lock);
        if (clear_mask) ps2_pad_clear_seen_mask(0, clear_mask);
        return;
    }
    if (g_step_phase == STEP_NAV_PRESS || g_step_phase == STEP_NAV_RELEASE) {
        if (g_active_ctrl == g_step_target_ctrl && g_active_depth == g_step_target_depth) {
            int opp = nav_opposite_act(dir_act);
            if (opp >= 0 && nav_queue_has_locked(opp)) {
                nav_queue_clear_locked();
            }
            if (g_step_phase == STEP_NAV_PRESS && g_step_move_act == opp) {
                clear_mask = act_pad_mask(opp);
                if (g_step_press_seen == 0) {
                    /* Opposite press has not been consumed by the game yet; flip immediately. */
                    nav_queue_clear_locked();
                    g_step_move_act = dir_act;
                    g_step_sel_before = g_active_sel;
                    g_step_phase_field = now;
                    g_step_press_seen = 0;
                    g_step_zero_seen = 0;
                } else {
                    /* Release the consumed opposite press cleanly, then move in dir_act. */
                    nav_queue_clear_locked();
                    nav_queue_push_locked(dir_act);
                    g_step_phase = STEP_NAV_RELEASE;
                    g_step_phase_field = now;
                    g_step_zero_seen = 0;
                }
            } else {
                int sim_sel = g_active_sel;
                if (g_step_phase == STEP_NAV_PRESS) {
                    int stepped = step_item_locked(sim_sel, g_active_depth, g_step_move_act);
                    if (stepped >= 0) sim_sel = stepped;
                }
                for (int i = 0; i < g_nav_count; i++) {
                    int qi = (g_nav_head + i) % PS2_MENU_NAV_QUEUE_CAP;
                    int stepped = step_item_locked(sim_sel, g_active_depth, (int)g_nav_queue[qi]);
                    if (stepped >= 0) sim_sel = stepped;
                }
                if (step_item_locked(sim_sel, g_active_depth, dir_act) >= 0) {
                    nav_queue_push_locked(dir_act);
                }
            }
            pthread_mutex_unlock(&g_lock);
            if (clear_mask) ps2_pad_clear_seen_mask(0, clear_mask);
            return;
        }
    }
    if (g_step_phase == STEP_CONFIRM_PRESS || g_step_phase == STEP_BACK_PRESS) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (step_item_locked(g_active_sel, g_active_depth, dir_act) < 0) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    nav_queue_clear_locked();
    g_step_phase = STEP_NAV_PRESS;
    g_step_move_act = dir_act;
    g_step_sel_before = g_active_sel;
    g_step_target_ctrl = g_active_ctrl;
    g_step_target_depth = g_active_depth;
    g_step_target_idx = -1;
    g_step_count = 0;
    g_step_start_field = now;
    g_step_phase_field = now;
    g_step_press_seen = 0;
    g_step_zero_seen = 0;
    pthread_mutex_unlock(&g_lock);
}

void ps2_menu_touch_trigger_confirm(void) {
    if (!menu_touch_supported()) return;
    u64 now = ps2_kernel_vblank_count();
    pthread_mutex_lock(&g_lock);
    if (!active_locked(now)) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (g_nav_target_valid || g_step_phase == STEP_NAV_PRESS || g_step_phase == STEP_NAV_RELEASE) {
        if (g_active_ctrl == g_step_target_ctrl && g_active_depth == g_step_target_depth) {
            g_nav_confirm_pending = 1;
            pthread_mutex_unlock(&g_lock);
            return;
        }
        if (g_nav_target_valid && g_active_ctrl == g_nav_target_ctrl &&
            g_active_depth == g_nav_target_depth) {
            g_nav_confirm_pending = 1;
            pthread_mutex_unlock(&g_lock);
            return;
        }
    }
    nav_queue_clear_locked();
    g_step_phase = STEP_CONFIRM_PRESS;
    g_step_target_ctrl = g_active_ctrl;
    g_step_target_depth = g_active_depth;
    g_step_target_idx = g_active_sel;
    g_step_count = 0;
    g_step_start_field = now;
    g_step_phase_field = now;
    pthread_mutex_unlock(&g_lock);
}

void ps2_menu_touch_trigger_back(void) {
    if (!menu_touch_supported()) return;
    u64 now = ps2_kernel_vblank_count();
    pthread_mutex_lock(&g_lock);
    if (active_locked(now)) {
        nav_queue_clear_locked();
        g_step_phase = STEP_BACK_PRESS;
        g_step_start_field = now;
        g_step_phase_field = now;
        g_step_count = 0;
        g_step_target_depth = g_active_depth;
        g_step_target_idx = -1;
    }
    pthread_mutex_unlock(&g_lock);
}

void ps2_menu_touch_cancel(void) {
    u16 clear_mask = 0u;
    pthread_mutex_lock(&g_lock);
    if (g_step_phase == STEP_NAV_PRESS || g_step_phase == STEP_NAV_RELEASE ||
        g_step_phase == STEP_MOVE_PRESS || g_step_phase == STEP_MOVE_RELEASE ||
        g_step_phase == STEP_CONFIRM_DELAY) {
        clear_mask = act_pad_mask(g_step_move_act);
    }
    nav_queue_clear_locked();
    g_step_phase = STEP_IDLE;
    g_step_target_depth = -1;
    g_step_target_idx = -1;
    g_step_count = 0;
    g_step_press_seen = 0;
    g_step_zero_seen = 0;
    pthread_mutex_unlock(&g_lock);
    if (clear_mask) ps2_pad_clear_seen_mask(0, clear_mask);
}

void ps2_menu_touch_apply(float value[PS2_ACT_COUNT]) {
    if (!value || !menu_touch_supported()) return;
    u64 now = ps2_kernel_vblank_count();
    u16 clear_mask = 0u;

    pthread_mutex_lock(&g_lock);
    if (g_step_phase == STEP_IDLE) {
        pthread_mutex_unlock(&g_lock);
        return;
    }

    int act = in_flight_now(now) ? 0 : active_locked(now);

    switch (g_step_phase) {
    case STEP_MOVE_PRESS:
        if (!act || g_active_ctrl != g_step_target_ctrl ||
            g_active_depth != g_step_target_depth ||
            g_step_count >= 24 || (now - g_step_start_field) > 120u) {
            clear_mask = act_pad_mask(g_step_move_act);
            g_step_phase = STEP_IDLE;
            break;
        }
        if (g_active_sel == g_step_target_idx) {
            clear_mask = act_pad_mask(g_step_move_act);
            g_step_phase = STEP_CONFIRM_DELAY;
            g_step_phase_field = now;
            g_step_zero_seen = 0;
            break;
        }
        if (g_active_sel != g_step_sel_before || g_step_press_seen >= 2 ||
            (now - g_step_phase_field) >= 3u) {
            clear_mask = act_pad_mask(g_step_move_act);
            g_step_phase = STEP_MOVE_RELEASE;
            g_step_phase_field = now;
            g_step_zero_seen = 0;
            g_step_count++;
            break;
        }
        if (g_step_move_act >= 0 && g_step_move_act < PS2_ACT_COUNT) {
            if (value[g_step_move_act] < 1.0f) value[g_step_move_act] = 1.0f;
        }
        break;

    case STEP_MOVE_RELEASE:
        if (!act || g_active_ctrl != g_step_target_ctrl ||
            g_active_depth != g_step_target_depth ||
            g_step_count >= 24 || (now - g_step_start_field) > 120u) {
            clear_mask = act_pad_mask(g_step_move_act);
            g_step_phase = STEP_IDLE;
            break;
        }
        if (!g_step_zero_seen && (now - g_step_phase_field) < 3u) {
            break;
        }
        if (g_active_sel == g_step_target_idx) {
            g_step_phase = STEP_CONFIRM_DELAY;
            g_step_phase_field = now;
        } else {
            g_step_move_act = compute_move_dir_locked(g_active_sel, g_step_target_idx, g_step_target_depth);
            g_step_sel_before = g_active_sel;
            g_step_phase = STEP_MOVE_PRESS;
            g_step_phase_field = now;
            g_step_press_seen = 0;
            g_step_zero_seen = 0;
            if (g_step_move_act >= 0 && g_step_move_act < PS2_ACT_COUNT) {
                if (value[g_step_move_act] < 1.0f) value[g_step_move_act] = 1.0f;
            }
        }
        break;

    case STEP_CONFIRM_DELAY:
        if (!act || g_active_ctrl != g_step_target_ctrl ||
            g_active_depth != g_step_target_depth) {
            g_step_phase = STEP_IDLE;
            break;
        }
        if (g_step_zero_seen || (now - g_step_phase_field) >= 2u) {
            g_step_phase = STEP_CONFIRM_PRESS;
            g_step_phase_field = now;
            if (value[PS2_ACT_CROSS] < 1.0f) value[PS2_ACT_CROSS] = 1.0f;
        }
        break;

    case STEP_CONFIRM_PRESS:
        if ((now - g_step_phase_field) < 3u) {
            if (value[PS2_ACT_CROSS] < 1.0f) value[PS2_ACT_CROSS] = 1.0f;
        } else {
            g_step_phase = STEP_IDLE;
        }
        break;

    case STEP_BACK_PRESS:
        if ((now - g_step_phase_field) < 3u) {
            if (value[PS2_ACT_TRIANGLE] < 1.0f) value[PS2_ACT_TRIANGLE] = 1.0f;
        } else {
            g_step_phase = STEP_IDLE;
        }
        break;

    case STEP_NAV_PRESS:
        if (!act || g_active_ctrl != g_step_target_ctrl ||
            g_active_depth != g_step_target_depth) {
            clear_mask = act_pad_mask(g_step_move_act);
            nav_queue_clear_locked();
            g_step_phase = STEP_IDLE;
            break;
        }
        if (g_active_sel != g_step_sel_before || g_step_press_seen >= 2 ||
            (now - g_step_phase_field) >= 3u) {
            clear_mask = act_pad_mask(g_step_move_act);
            if (g_nav_confirm_pending && !g_nav_target_valid &&
                (g_step_target_idx < 0 || g_active_sel == g_step_target_idx)) {
                g_nav_confirm_pending = 0;
                g_step_phase = STEP_CONFIRM_PRESS;
                g_step_phase_field = now;
                if (value[PS2_ACT_CROSS] < 1.0f) value[PS2_ACT_CROSS] = 1.0f;
                break;
            }
            g_step_phase = STEP_NAV_RELEASE;
            g_step_phase_field = now;
            g_step_zero_seen = 0;
            break;
        }
        if (g_step_move_act >= 0 && g_step_move_act < PS2_ACT_COUNT) {
            if (value[g_step_move_act] < 1.0f) value[g_step_move_act] = 1.0f;
        }
        break;

    case STEP_NAV_RELEASE:
        if (!act || g_active_ctrl != g_step_target_ctrl ||
            g_active_depth != g_step_target_depth) {
            clear_mask = act_pad_mask(g_step_move_act);
            nav_queue_clear_locked();
            g_step_phase = STEP_IDLE;
            break;
        }
        if (!g_step_zero_seen && (now - g_step_phase_field) < 3u) {
            break;
        }
        if (g_jump_mode == PS2_MENU_JUMP_FOCUS_HOOK && g_nav_target_valid &&
            g_nav_target_idx >= 0 && g_nav_target_idx != g_active_sel) {
            int next_act = first_valid_edge_locked(g_active_sel, g_active_depth, g_nav_target_idx);
            g_step_move_act = next_act;
            g_step_sel_before = g_active_sel;
            g_step_target_idx = g_nav_target_idx;
            g_step_phase = STEP_NAV_PRESS;
            g_step_phase_field = now;
            g_step_press_seen = 0;
            g_step_zero_seen = 0;
            if (next_act >= 0 && next_act < PS2_ACT_COUNT && value[next_act] < 1.0f) {
                value[next_act] = 1.0f;
            }
            break;
        }
        {
            int next_act = nav_queue_pop_locked();
            if (next_act >= 0 && next_act < PS2_ACT_COUNT) {
                g_step_move_act = next_act;
                g_step_sel_before = g_active_sel;
                g_step_phase = STEP_NAV_PRESS;
                g_step_phase_field = now;
                g_step_press_seen = 0;
                g_step_zero_seen = 0;
                if (value[next_act] < 1.0f) value[next_act] = 1.0f;
            } else if (g_nav_confirm_pending) {
                g_nav_confirm_pending = 0;
                g_step_phase = STEP_CONFIRM_PRESS;
                g_step_phase_field = now;
                if (value[PS2_ACT_CROSS] < 1.0f) value[PS2_ACT_CROSS] = 1.0f;
            } else {
                g_step_phase = STEP_IDLE;
            }
        }
        break;

    case STEP_IDLE:
    default:
        break;
    }

    pthread_mutex_unlock(&g_lock);
    if (clear_mask) ps2_pad_clear_seen_mask(0, clear_mask);
}
