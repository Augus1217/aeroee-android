/*
 * Based on upstream PS2 runtime by sal063 (Apache-2.0).
 * Android port modifications Copyright (c) 2026 Noe Marley Ginting.
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_hook.h"
#include "rn_int.h"
#include "ps2_aspect.h"
#ifdef PS2_CLEANROOM
#include "ps2_title_profile.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    u32 fn_addr;
    u32 sig_w0;
    u32 sig_w1;
    u32 stack_frame;   /* subtracted from sp at return to recover local frame */
    u32 cx_off;        /* stack offset of center X float */
    u32 cy_off;        /* stack offset of center Y float */
    int ring_on_stack; /* 1 = sp + ring_addr, 0 = absolute rodata VA */
    u32 ring_addr;     /* stack offset (0x160) or rodata VA (0x003E8658) */
    int const_via_gp;  /* 1 = gp - const, 0 = absolute rodata VA */
    u32 scale_const;   /* gp offset (0x7EF0) or rodata VA (0x003F82C0) */
    u32 xmax_const;    /* gp offset (0x7EE4) or rodata VA (0x003F82C8) */
    u32 ymax_const;    /* gp offset (0x7EE0) or rodata VA (0x003F82D0) */
    u32 xmin_const;    /* 0 (literal 28288.0f) or rodata VA (0x003F82CC) */
    u32 ymin_const;    /* 0 (literal 28800.0f) or rodata VA (0x003F82D4) */
} rn_flare_cfg;

static const rn_flare_cfg k_flare_20851 = {
    0x00118BC8u, 0x27BDFB70u, 0xFFB70458u,
    0x490u, 0x1A0u, 0x1A4u,
    1, 0x160u,
    1, 0x7EF0u, 0x7EE4u, 0x7EE0u, 0u, 0u
};

#ifdef PS2_CLEANROOM
static const rn_flare_cfg k_flare_21346 = {
    0x00164B50u, 0x27BDFC60u, 0x3C0F0040u,
    0x3A0u, 0xE0u, 0xE4u,
    0, 0x003E8658u,
    0, 0x003F82C0u, 0x003F82C8u, 0x003F82D0u, 0x003F82CCu, 0x003F82D4u
};
#endif

static const rn_flare_cfg *active_flare_cfg(void) {
#ifdef PS2_CLEANROOM
    const ps2_title_profile_t *tp = ps2_title_get_active();
    if (!tp) return NULL;
    if (tp->id == PS2_TITLE_SLUS_20851) return &k_flare_20851;
    if (tp->id == PS2_TITLE_SLUS_21346) return &k_flare_21346;
    return NULL;
#else
    return &k_flare_20851;
#endif
}

static struct { u32 obj, pkt, gp; float arg; } fl_in;
static struct { u64 fans, rewritten, compared, matched, differed, skipped, unproven; } st_fl;
static int fl_proven;
static int fl_proven_title = -1;

static float rdf(u32 a) {
    u32 v = ps2_r32(a);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

static void wrf(u32 a, float f) {
    u32 v;
    memcpy(&v, &f, 4);
    ps2_w32(a, v);
}

typedef struct { float x, y, s, t; } fl_vtx;

static u32 clip_edge(const fl_vtx *in, u32 n, fl_vtx *out, int axis, float bound, int keep_le) {
    u32 m = 0;
    for (u32 i = 0; i < n; i++) {
        const fl_vtx *a = &in[i], *b = &in[(i + 1u) % n];
        float va = axis ? a->y : a->x, vb = axis ? b->y : b->x;
        int ina = keep_le ? va <= bound : va >= bound;
        int inb = keep_le ? vb <= bound : vb >= bound;
        if (ina) out[m++] = *a;
        if (ina != inb) {
            float t = (bound - va) / (vb - va);
            fl_vtx c;
            c.x = a->x + (b->x - a->x) * t;
            c.y = a->y + (b->y - a->y) * t;
            c.s = a->s + (b->s - a->s) * t;
            c.t = a->t + (b->t - a->t) * t;
            if (axis) c.y = bound; else c.x = bound;
            out[m++] = c;
        }
    }
    return m;
}

static int tap_flare_enter(ps2_ctx *ctx, void *u) {
    (void)u;
    fl_in.obj = (u32)ctx->r[4].ud[0];
    fl_in.pkt = (u32)ctx->r[5].ud[0];
    fl_in.gp = (u32)ctx->r[28].ud[0];
    fl_in.arg = ctx->f[12].f;
    return 0;
}

static int tap_flare(ps2_ctx *ctx, void *u) {
    static const float st_outer[8][2] = { { 1, 0 }, { 0, 0 }, { 0, 1 }, { 0, 0 },
                                          { 1, 0 }, { 0, 0 }, { 0, 1 }, { 0, 0 } };
    const rn_flare_cfg *cfg = active_flare_cfg();
    int tid = 0;
    u32 end = (u32)ctx->r[2].ud[0];
    u32 fan = fl_in.pkt + 0x70u;
    u32 sp;
    u32 obj = fl_in.obj, gp = fl_in.gp;
    float cx, cy, f0, sx_raw, sx, sy, xmin, ymin, xmax, ymax;
    fl_vtx ring_raw[8], ring[8], a[64], b[64];
    u32 n, old_count, new_count;
    (void)u;
    if (!cfg) return 0;
#ifdef PS2_CLEANROOM
    {
        const ps2_title_profile_t *tp = ps2_title_get_active();
        tid = tp ? (int)tp->id : 0;
    }
#endif
    if (fl_proven_title != tid) {
        fl_proven = 0;
        fl_proven_title = tid;
    }
    sp = (u32)ctx->r[29].ud[0] - cfg->stack_frame;
    if (end == fl_in.pkt) return 0;
    if (end < fan + 48u || (ps2_r32(fan + 20u) != 0x112AC000u)
        || (ps2_r32(fan) & 0xF0000000u) != 0x10000000u) {
        st_fl.skipped++;
        return 0;
    }
    st_fl.fans++;
    old_count = (end - (fan + 48u)) / 32u;

    cx = rdf(sp + cfg->cx_off);
    cy = rdf(sp + cfg->cy_off);
    f0 = rdf(obj + 0x68u) * 4096.0f;
    f0 = f0 * rdf(cfg->const_via_gp ? (gp - cfg->scale_const) : cfg->scale_const);
    f0 = f0 * (fl_in.arg * 0.001953125f);
    sx_raw = f0 * rdf(obj + 0x48u);
    sy = f0 * rdf(obj + 0x4Cu);
    sx = sx_raw;
    if (ps2_aspect_sprite_fix_enabled()) {
        ps2_aspect_state ast;
        ps2_aspect_ee_current(&ast);
        if (ast.mode != PS2_SCENE_ASPECT_4_3 && ast.inv_k < 0.999f)
            sx *= ast.inv_k;
    }
    xmax = rdf(cfg->const_via_gp ? (gp - cfg->xmax_const) : cfg->xmax_const);
    ymax = rdf(cfg->const_via_gp ? (gp - cfg->ymax_const) : cfg->ymax_const);
    xmin = cfg->xmin_const ? rdf(cfg->xmin_const) : 28288.0f;
    ymin = cfg->ymin_const ? rdf(cfg->ymin_const) : 28800.0f;
    {
        u32 ring_base = cfg->ring_on_stack ? (sp + cfg->ring_addr) : cfg->ring_addr;
        for (u32 k = 0; k < 8u; k++) {
            float dx = rdf(ring_base + 8u * k), dy = rdf(ring_base + 4u + 8u * k);
            ring_raw[k].x = cx + sx_raw * dx;
            ring_raw[k].y = cy + sy * dy;
            ring_raw[k].s = st_outer[k][0];
            ring_raw[k].t = st_outer[k][1];
            ring[k].x = cx + sx * dx;
            ring[k].y = ring_raw[k].y;
            ring[k].s = st_outer[k][0];
            ring[k].t = st_outer[k][1];
        }
    }

    {
        int centre_ok = ps2_r32(fan + 48u + 16u) == ((u32)(s32)cx | ((u32)(s32)cy << 16))
                     && rdf(fan + 48u) == 1.0f && rdf(fan + 52u) == 1.0f;
        if (centre_ok) {
            if (!fl_proven && ps2_r32(cfg->fn_addr) == cfg->sig_w0
                && ps2_r32(cfg->fn_addr + 4u) == cfg->sig_w1) {
                fl_proven = 1;
            }
            for (u32 j = 1; j < old_count && j < 64u && !fl_proven; j++) {
                u32 base = fan + 48u + 32u * j, xy = ps2_r32(base + 16u);
                float s = rdf(base), t = rdf(base + 4u);
                for (u32 k = 0; k < 8u; k++) {
                    const fl_vtx *v = &ring_raw[k];
                    if (v->x > xmax || v->x < xmin || v->y > ymax || v->y < ymin)
                        continue;
                    if (xy == ((u32)(s32)v->x | ((u32)(s32)v->y << 16)) && s == v->s
                        && t == v->t) {
                        fl_proven = 1;
                        break;
                    }
                }
            }
        }
    }
    {
        int inside = 1;
        for (u32 k = 0; k < 8u; k++)
            if (ring_raw[k].x > xmax || ring_raw[k].x < xmin || ring_raw[k].y > ymax
                || ring_raw[k].y < ymin)
                inside = 0;
        if (inside && old_count == 10u) {
            int same = 1;
            for (u32 k = 0; k < 9u && same; k++) {
                const fl_vtx *v = &ring_raw[k % 8u];
                u32 base = fan + 48u + 32u * (k + 1u);
                u32 xy = ps2_r32(base + 16u);
                u32 want = (u32)(s32)v->x | ((u32)(s32)v->y << 16);
                same = xy == want && rdf(base) == v->s && rdf(base + 4u) == v->t;
            }
            st_fl.compared++;
            if (same) st_fl.matched++;
            else {
                static int shown;
                st_fl.differed++;
                if (shown++ < 4)
                    ps2_log("rn-fix: flare inputs disagree with the engine's unclipped fan "
                            "(centre %.1f,%.1f scale %g,%g); the fix is off", (double)cx,
                            (double)cy, (double)sx_raw, (double)sy);
                fl_proven = 0;
                return 0;
            }
        }
    }

    if (!fl_proven) {
        st_fl.unproven++;
        return 0;
    }
    n = clip_edge(ring, 8u, a, 0, xmax, 1);
    n = clip_edge(a, n, b, 0, xmin, 0);
    n = clip_edge(b, n, a, 1, ymax, 1);
    n = clip_edge(a, n, b, 1, ymin, 0);
    if (n < 2u || n > 60u) return 0;

    new_count = n + 2u;
    ps2_w32(fan, (2u * new_count + 2u) | 0x10000000u);
    ps2_w32(fan + 12u, (2u * new_count + 2u) | 0x50000000u);
    ps2_w32(fan + 16u, (2u * new_count + 1u) | 0x8000u);
    for (u32 k = 0; k < new_count; k++) {
        u32 base = fan + 48u + 32u * k;
        fl_vtx v;
        if (k == 0u) { v.x = cx; v.y = cy; v.s = 1.0f; v.t = 1.0f; }
        else v = b[(k - 1u) % n];
        wrf(base, v.s);
        wrf(base + 4u, v.t);
        ps2_w32(base + 8u, 2u);
        ps2_w32(base + 12u, 0u);
        ps2_w32(base + 16u, (u32)(s32)v.x | ((u32)(s32)v.y << 16));
        ps2_w32(base + 20u, 0xFF000000u);
        ps2_w32(base + 24u, 4u);
        ps2_w32(base + 28u, 0u);
    }
    ctx->r[2].ud[0] = (u64)(s64)(s32)(fan + 48u + 32u * new_count);
    st_fl.rewritten++;
    return 0;
}

static int cr_flare_title_id = -1;
static int cr_flare_ok;
static int cr_flare_active;

void rn_fixes_cr_flare_enter(ps2_ctx *ctx) {
    const rn_flare_cfg *cfg = active_flare_cfg();
    int tid = 0;
    if (!cfg) {
        cr_flare_active = 0;
        return;
    }
#ifdef PS2_CLEANROOM
    {
        const ps2_title_profile_t *tp = ps2_title_get_active();
        tid = tp ? (int)tp->id : 0;
    }
#endif
    if (cr_flare_title_id != tid) {
        const char *e = getenv("PS2_FIX_FLARE");
        cr_flare_title_id = tid;
        if (e && *e == '0') {
            cr_flare_ok = 0;
        } else if (ps2_r32(cfg->fn_addr) == cfg->sig_w0
                   && ps2_r32(cfg->fn_addr + 4u) == cfg->sig_w1) {
            cr_flare_ok = 1;
            ps2_log("rn-fix: clean-room sun flare clipping fix active at %08X", cfg->fn_addr);
        } else {
            cr_flare_ok = 0;
            ps2_log("rn-fix: the sun flare %08X does not match; not fixed", cfg->fn_addr);
        }
    }
    cr_flare_active = 0;
    if (!cr_flare_ok) return;
    tap_flare_enter(ctx, NULL);
    cr_flare_active = 1;
}

void rn_fixes_cr_flare_after(ps2_ctx *ctx) {
    if (!cr_flare_active) return;
    cr_flare_active = 0;
    tap_flare(ctx, NULL);
}

void rn_fixes_init(void) {
#ifdef PS2_CLEANROOM
    /* Clean-room builds dispatch sun flare clipping via rn_tap_cr_sun_flare_enter/after. */
    return;
#else
    const rn_flare_cfg *cfg = active_flare_cfg();
    const char *e = getenv("PS2_FIX_FLARE");
    if (e && *e == '0') return;
    if (!cfg) return;
    if (ps2_r32(cfg->fn_addr) != cfg->sig_w0 || ps2_r32(cfg->fn_addr + 4u) != cfg->sig_w1) {
        ps2_log("rn-fix: the sun flare %08X does not match; not fixed", cfg->fn_addr);
        return;
    }
    if (ps2_hook_before(cfg->fn_addr, tap_flare_enter, NULL, 110, "rn-fixes") < 0
        || ps2_hook_after(cfg->fn_addr, tap_flare, NULL, 110, "rn-fixes") < 0)
        ps2_log("rn-fix: the hook layer refused the sun flare fix");
#endif
}

void rn_fixes_report(void) {
    if (!st_fl.fans && !st_fl.skipped) return;
    ps2_log("rn-fix: sun flare -- %llu fans seen, %llu rewritten with proper clipping; "
            "%llu unclipped ones compared with the engine's, %llu identical, %llu not; "
            "%llu not recognised as the flare's fan, %llu left as the engine wrote "
            "them because its inputs were not proven yet",
            (unsigned long long)st_fl.fans,
            (unsigned long long)st_fl.rewritten, (unsigned long long)st_fl.compared,
            (unsigned long long)st_fl.matched, (unsigned long long)st_fl.differed,
            (unsigned long long)st_fl.skipped, (unsigned long long)st_fl.unproven);
}
