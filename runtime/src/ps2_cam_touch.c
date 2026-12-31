/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_cam_touch.h"
#include "ps2_aspect.h"
#include "ps2_runtime.h"
#include "ps2_settings.h"
#ifdef PS2_CLEANROOM
#include "ps2_title_profile.h"
#endif

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>

extern u64 ps2_kernel_vblank_count(void);

#define CAM_PI      3.14159265358979323846f
#define CAM_TWO_PI  6.28318530717958647692f
#define CAM_DEG2RAD (CAM_PI / 180.0f)

/* Extra downward pitch headroom in Cockpit view (~15% of 90 deg = +13.5 deg),
 * capped cleanly so the camera stays within modeled instrument geometry. */
#define CAM_COCKPIT_DOWN_DEFAULT_DEG 13.5f
#define CAM_COCKPIT_DOWN_EXTRA_MAX   25.0f
#define CAM_COCKPIT_DOWN_MAX_DEG     60.0f

#define CAM_GYRO_OVERSHOOT_DEFAULT_DEG 25.0f
#define CAM_GYRO_OVERSHOOT_MIN_DEG     10.0f
#define CAM_GYRO_OVERSHOOT_MAX_DEG     60.0f
#define CAM_GYRO_OVERSHOOT_CAM_MAX_DEG 90.0f
#define CAM_TOUCH_SWIPE_SNAP_RAD     0.015f

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static _Atomic u64 g_last_field = 0u;
static _Atomic u64 g_last_ee_frame = 0u;

static int is_flight_fresh(u64 last_field) {
    u64 cur_seq = ps2_aspect_ee_frame_seq();
    if (cur_seq > 0u) {
        u64 last_seq = atomic_load_explicit(&g_last_ee_frame, memory_order_relaxed);
        return (last_seq > 0u && cur_seq <= last_seq + 2u) ? 1 : 0;
    }
    return (last_field > 0u && ps2_kernel_vblank_count() <= last_field + 10u) ? 1 : 0;
}

/* Camera touch state (guarded by g_lock). */
static int   g_auto_recenter   = 1;
static int   g_override_active = 0;
static int   g_touch_held      = 0;
static int   g_gyro_hold       = 0;
static int   g_returning       = 0;
static u64   g_rstick_yield_field = 0u;
static float g_yaw_rad           = 0.0f;
static float g_pitch_rad         = 0.0f;
static float g_virt_yaw_rad      = 0.0f;
static float g_virt_pitch_rad    = 0.0f;
static float g_touch_drag_accum  = 0.0f;
static int   g_gyro_overshoot_ok = 0;

/* Last snapshot reported by hook_cam_touch_flight (guarded by g_lock). */
static u32   g_last_s4          = 0u;
static int   g_last_view_mode   = 0;
static int   g_last_on_ground   = 0;
static int   g_last_target_look = 0;
static int   g_last_locked      = 0;
static float g_last_game_yaw    = 0.0f;
static float g_last_game_pitch  = 0.0f;

static float clampf_cam(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static float wrap_pi(float a) {
    if (!isfinite(a)) return 0.0f;
    a = fmodf(a + CAM_PI, CAM_TWO_PI);
    if (a < 0.0f) a += CAM_TWO_PI;
    return a - CAM_PI;
}

static float rd_f32(u32 addr) {
    u32 bits = ps2_r32(addr);
    float v = 0.0f;
    memcpy(&v, &bits, sizeof(v));
    return v;
}

static void wr_f32(u32 addr, float v) {
    u32 bits = 0u;
    memcpy(&bits, &v, sizeof(bits));
    ps2_w32(addr, bits);
}

void ps2_cam_touch_set_auto_recenter(int on) {
    pthread_mutex_lock(&g_lock);
    g_auto_recenter = on ? 1 : 0;
    if (g_auto_recenter && !g_touch_held && !g_gyro_hold && g_override_active) {
        g_returning = 1;
    } else if (!g_auto_recenter) {
        g_returning = 0;
    }
    pthread_mutex_unlock(&g_lock);
}

void ps2_cam_touch_set_gyro_hold(int active) {
    int next = active ? 1 : 0;
    pthread_mutex_lock(&g_lock);
    int prev = g_gyro_hold;
    g_gyro_hold = next;
    if (prev && !next) {
        g_virt_yaw_rad = g_yaw_rad;
        g_virt_pitch_rad = g_pitch_rad;
        g_gyro_overshoot_ok = 0;
        if (!g_touch_held && g_override_active && g_auto_recenter) {
            g_returning = 1;
        }
    }
    pthread_mutex_unlock(&g_lock);
}

void ps2_cam_touch_begin(void) {
    pthread_mutex_lock(&g_lock);
    if (!g_override_active) {
        g_yaw_rad = wrap_pi(g_last_game_yaw);
        g_pitch_rad = g_last_game_pitch;
        g_virt_yaw_rad = g_yaw_rad;
        g_virt_pitch_rad = g_pitch_rad;
        g_gyro_overshoot_ok = 0;
    }
    g_touch_drag_accum = 0.0f;
    g_touch_held = 1;
    g_returning = 0;
    g_override_active = 1;
    pthread_mutex_unlock(&g_lock);
}

void ps2_cam_touch_add_delta(float dyaw_rad, float dpitch_rad) {
    if (!isfinite(dyaw_rad) || !isfinite(dpitch_rad)) return;
    float mag = fabsf(dyaw_rad) + fabsf(dpitch_rad);
    if (mag < 1e-6f) return;
    pthread_mutex_lock(&g_lock);
    g_touch_drag_accum += mag;
    if (g_touch_drag_accum >= CAM_TOUCH_SWIPE_SNAP_RAD) {
        g_virt_yaw_rad = g_yaw_rad;
        g_virt_pitch_rad = g_pitch_rad;
        g_gyro_overshoot_ok = 0;
    }
    if (g_last_view_mode == 2) {
        g_virt_yaw_rad = clampf_cam(g_virt_yaw_rad + dyaw_rad, -CAM_TWO_PI, CAM_TWO_PI);
    } else {
        g_virt_yaw_rad = wrap_pi(g_virt_yaw_rad + dyaw_rad);
    }
    g_virt_pitch_rad = clampf_cam(g_virt_pitch_rad + dpitch_rad, -CAM_PI, CAM_PI);
    if (!g_gyro_overshoot_ok) {
        g_yaw_rad = (g_last_view_mode == 2) ? g_virt_yaw_rad : wrap_pi(g_virt_yaw_rad);
        g_pitch_rad = g_virt_pitch_rad;
    }
    g_override_active = 1;
    g_returning = 0;
    pthread_mutex_unlock(&g_lock);
}

void ps2_cam_touch_gyro_add_delta(float dyaw_rad, float dpitch_rad) {
    if (!isfinite(dyaw_rad) || !isfinite(dpitch_rad)) return;
    u64 now = ps2_kernel_vblank_count();
    pthread_mutex_lock(&g_lock);
    if (g_last_target_look || g_last_locked || g_returning) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (g_rstick_yield_field > 0u && now <= g_rstick_yield_field + 15u) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (!g_override_active) {
        g_yaw_rad = wrap_pi(g_last_game_yaw);
        g_pitch_rad = g_last_game_pitch;
        g_virt_yaw_rad = g_yaw_rad;
        g_virt_pitch_rad = g_pitch_rad;
    }
    if (g_last_view_mode == 2) {
        g_virt_yaw_rad = clampf_cam(g_virt_yaw_rad + dyaw_rad, -CAM_TWO_PI, CAM_TWO_PI);
    } else {
        g_virt_yaw_rad = wrap_pi(g_virt_yaw_rad + dyaw_rad);
    }
    g_virt_pitch_rad = clampf_cam(g_virt_pitch_rad + dpitch_rad, -CAM_PI, CAM_PI);
    g_gyro_overshoot_ok = 1;
    g_override_active = 1;
    pthread_mutex_unlock(&g_lock);
}

void ps2_cam_touch_end(void) {
    pthread_mutex_lock(&g_lock);
    g_touch_held = 0;
    g_touch_drag_accum = 0.0f;
    if (g_auto_recenter && !g_gyro_hold && g_override_active) {
        g_virt_yaw_rad = g_yaw_rad;
        g_virt_pitch_rad = g_pitch_rad;
        g_gyro_overshoot_ok = 0;
        g_returning = 1;
    }
    pthread_mutex_unlock(&g_lock);
}

void ps2_cam_touch_recenter(void) {
    pthread_mutex_lock(&g_lock);
    if (g_override_active) {
        g_touch_held = 0;
        g_touch_drag_accum = 0.0f;
        g_virt_yaw_rad = g_yaw_rad;
        g_virt_pitch_rad = g_pitch_rad;
        g_gyro_overshoot_ok = 0;
        g_returning = 1;
    }
    pthread_mutex_unlock(&g_lock);
}

void ps2_cam_touch_yield_to_rstick(void) {
    pthread_mutex_lock(&g_lock);
    g_rstick_yield_field = ps2_kernel_vblank_count();
    if (!g_touch_held && g_override_active) {
        g_override_active = 0;
        g_returning = 0;
        g_yaw_rad = 0.0f;
        g_pitch_rad = 0.0f;
        g_virt_yaw_rad = 0.0f;
        g_virt_pitch_rad = 0.0f;
        g_gyro_overshoot_ok = 0;
        g_touch_drag_accum = 0.0f;
    }
    pthread_mutex_unlock(&g_lock);
}

void ps2_cam_touch_reset(void) {
    pthread_mutex_lock(&g_lock);
    g_yaw_rad = 0.0f;
    g_pitch_rad = 0.0f;
    g_virt_yaw_rad = 0.0f;
    g_virt_pitch_rad = 0.0f;
    g_gyro_overshoot_ok = 0;
    g_touch_drag_accum = 0.0f;
    g_touch_held = 0;
    g_returning = 0;
    g_override_active = 0;
    g_rstick_yield_field = 0u;
    g_last_target_look = 0;
    g_last_game_yaw = 0.0f;
    g_last_game_pitch = 0.0f;
    pthread_mutex_unlock(&g_lock);
}

int ps2_cam_touch_is_flight_active(void) {
    u64 last = atomic_load_explicit(&g_last_field, memory_order_relaxed);
    return is_flight_fresh(last);
}

int ps2_cam_touch_is_offset(void) {
    int off = 0;
    pthread_mutex_lock(&g_lock);
    off = (g_override_active &&
           (fabsf(g_yaw_rad) > 0.05f || fabsf(g_pitch_rad) > 0.05f ||
            fabsf(g_virt_yaw_rad) > 0.05f || fabsf(g_virt_pitch_rad) > 0.05f)) ? 1 : 0;
    pthread_mutex_unlock(&g_lock);
    return off;
}

void ps2_cam_touch_get_state(ps2_cam_touch_state *out) {
    if (!out) return;
    u64 last = atomic_load_explicit(&g_last_field, memory_order_relaxed);
    memset(out, 0, sizeof(*out));
    out->flight_active = is_flight_fresh(last);
    out->last_field = last;

    pthread_mutex_lock(&g_lock);
    out->override_active = g_override_active;
    out->touch_held = g_touch_held;
    out->gyro_hold = g_gyro_hold;
    out->returning = g_returning;
    out->auto_recenter = g_auto_recenter;
    out->view_mode = g_last_view_mode;
    out->on_ground = g_last_on_ground;
    out->target_look = g_last_target_look;
    out->locked = g_last_locked;
    out->cam_ptr = g_last_s4;
    out->yaw_rad = g_yaw_rad;
    out->pitch_rad = g_pitch_rad;
    out->overshoot_yaw_rad = g_virt_yaw_rad - g_yaw_rad;
    out->overshoot_pitch_rad = g_virt_pitch_rad - g_pitch_rad;
    out->game_yaw_rad = g_last_game_yaw;
    out->game_pitch_rad = g_last_game_pitch;
    pthread_mutex_unlock(&g_lock);
}

/* ---- Title-Agnostic Flight Camera Core (EE Thread, 60 Hz) ---- */
int ps2_cam_touch_step_flight(const ps2_cam_flight_frame *in,
                              float *out_pitch_rad, float *out_yaw_rad) {
    if (!in || !out_pitch_rad || !out_yaw_rad) return 0;

    int view_mode = in->view_mode;
    int on_ground = in->on_ground;

    atomic_store_explicit(&g_last_field, ps2_kernel_vblank_count(), memory_order_relaxed);
    atomic_store_explicit(&g_last_ee_frame, ps2_aspect_ee_frame_seq(), memory_order_relaxed);

    pthread_mutex_lock(&g_lock);
    int prev_target_look = g_last_target_look;
    g_last_s4 = in->cam_ptr;
    g_last_view_mode = view_mode;
    g_last_on_ground = on_ground;
    g_last_target_look = in->target_look ? 1 : 0;
    g_last_locked = in->locked ? 1 : 0;
    g_last_game_pitch = in->game_pitch_rad;
    g_last_game_yaw = in->game_yaw_rad;

    if (in->target_look || in->locked) {
        g_yaw_rad = 0.0f;
        g_pitch_rad = 0.0f;
        g_virt_yaw_rad = 0.0f;
        g_virt_pitch_rad = 0.0f;
        g_gyro_overshoot_ok = 0;
        g_touch_drag_accum = 0.0f;
        g_returning = 0;
        g_override_active = 0;
        pthread_mutex_unlock(&g_lock);
        return 0;
    }

    if (prev_target_look && !in->target_look && !g_touch_held) {
        g_yaw_rad = wrap_pi(in->game_yaw_rad);
        g_pitch_rad = in->game_pitch_rad;
        g_virt_yaw_rad = g_yaw_rad;
        g_virt_pitch_rad = g_pitch_rad;
        g_gyro_overshoot_ok = 0;
        g_touch_drag_accum = 0.0f;
        g_override_active = 1;
        g_returning = 1;
    }

    if (!g_override_active) {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }

    const int sync_on = (ps2_cfg.gyro_limit_sync != 0 && g_gyro_overshoot_ok) ? 1 : 0;
    float cap_dev_deg = ps2_cfg.gyro_limit_sync_deg;
    if (!isfinite(cap_dev_deg)) cap_dev_deg = CAM_GYRO_OVERSHOOT_DEFAULT_DEG;
    cap_dev_deg = clampf_cam(cap_dev_deg, CAM_GYRO_OVERSHOOT_MIN_DEG, CAM_GYRO_OVERSHOOT_MAX_DEG);
    float sens = ps2_cfg.gyro_sens;
    if (!isfinite(sens)) sens = 1.0f;
    sens = clampf_cam(sens, 0.30f, 3.00f);
    const float cap_cam_rad = clampf_cam(cap_dev_deg * sens, 1.0f, CAM_GYRO_OVERSHOOT_CAM_MAX_DEG) * CAM_DEG2RAD;

    if (view_mode == 2) {
        /* Cockpit: respect per-aircraft canopy yaw & downward sill curve (degrees).
         *   pitch > 0 looks UP (up to +PI/2 = +90 deg),
         *   pitch < 0 looks DOWN (clamped to piecewise-linear dashboard/sill limit). */
        float max_pos_deg = (in->has_cockpit_curve && isfinite(in->max_pos_yaw_deg))
            ? clampf_cam(in->max_pos_yaw_deg, 30.0f, 175.0f) : 120.0f;
        float max_neg_deg = (in->has_cockpit_curve && isfinite(in->max_neg_yaw_deg))
            ? clampf_cam(in->max_neg_yaw_deg, 30.0f, 175.0f) : 120.0f;
        float yaw_lo = -max_neg_deg * CAM_DEG2RAD;
        float yaw_hi =  max_pos_deg * CAM_DEG2RAD;
        if (sync_on) {
            g_virt_yaw_rad = clampf_cam(g_virt_yaw_rad,
                                        yaw_lo - cap_cam_rad,
                                        yaw_hi + cap_cam_rad);
            g_yaw_rad = clampf_cam(g_virt_yaw_rad, yaw_lo, yaw_hi);
        } else {
            g_yaw_rad = clampf_cam(g_virt_yaw_rad, yaw_lo, yaw_hi);
            g_virt_yaw_rad = g_yaw_rad;
        }

        float yaw_deg = g_yaw_rad * (180.0f / CAM_PI);
        float d_center = (in->has_cockpit_curve && isfinite(in->down_center_deg))
            ? clampf_cam(in->down_center_deg, 0.0f, 60.0f) : 12.0f;
        float max_down_deg = d_center;
        if (in->has_cockpit_curve) {
            if (yaw_deg < 0.0f) {
                float abs_y = -yaw_deg;
                float mid_y = isfinite(in->neg_mid_yaw_deg) ? clampf_cam(in->neg_mid_yaw_deg, 1.0f, max_neg_deg) : 1.0f;
                float d_mid = isfinite(in->neg_down_mid_deg) ? clampf_cam(in->neg_down_mid_deg, 0.0f, 60.0f) : d_center;
                float d_end = isfinite(in->neg_down_end_deg) ? clampf_cam(in->neg_down_end_deg, 0.0f, 60.0f) : d_mid;
                if (abs_y <= mid_y) {
                    float t = clampf_cam(abs_y / mid_y, 0.0f, 1.0f);
                    max_down_deg = d_center + (d_mid - d_center) * t;
                } else {
                    float span = max_neg_deg - mid_y;
                    if (span < 1.0f) span = 1.0f;
                    float t = clampf_cam((abs_y - mid_y) / span, 0.0f, 1.0f);
                    max_down_deg = d_mid + (d_end - d_mid) * t;
                }
            } else {
                float mid_y = isfinite(in->pos_mid_yaw_deg) ? clampf_cam(in->pos_mid_yaw_deg, 1.0f, max_pos_deg) : 1.0f;
                float d_mid = isfinite(in->pos_down_mid_deg) ? clampf_cam(in->pos_down_mid_deg, 0.0f, 60.0f) : d_center;
                float d_end = isfinite(in->pos_down_end_deg) ? clampf_cam(in->pos_down_end_deg, 0.0f, 60.0f) : d_mid;
                if (yaw_deg <= mid_y) {
                    float t = clampf_cam(yaw_deg / mid_y, 0.0f, 1.0f);
                    max_down_deg = d_center + (d_mid - d_center) * t;
                } else {
                    float span = max_pos_deg - mid_y;
                    if (span < 1.0f) span = 1.0f;
                    float t = clampf_cam((yaw_deg - mid_y) / span, 0.0f, 1.0f);
                    max_down_deg = d_mid + (d_end - d_mid) * t;
                }
            }
        }
        float extra_down = ps2_cfg.cockpit_down_extra_deg;
        if (!isfinite(extra_down)) extra_down = CAM_COCKPIT_DOWN_DEFAULT_DEG;
        extra_down = clampf_cam(extra_down, 0.0f, CAM_COCKPIT_DOWN_EXTRA_MAX);
        max_down_deg = clampf_cam(max_down_deg + extra_down,
                                  0.0f, CAM_COCKPIT_DOWN_MAX_DEG);
        float pitch_lo = -max_down_deg * CAM_DEG2RAD;
        float pitch_hi = 0.5f * CAM_PI;
        if (sync_on) {
            g_virt_pitch_rad = clampf_cam(g_virt_pitch_rad,
                                          pitch_lo - cap_cam_rad,
                                          pitch_hi + cap_cam_rad);
            g_pitch_rad = clampf_cam(g_virt_pitch_rad, pitch_lo, pitch_hi);
        } else {
            g_pitch_rad = clampf_cam(g_virt_pitch_rad, pitch_lo, pitch_hi);
            g_virt_pitch_rad = g_pitch_rad;
        }
    } else {
        /* HUD (0) & 3rd-Person (1): unrestricted 360-degree yaw orbit (takeoff yaw clamped +-90 deg). */
        g_virt_yaw_rad = wrap_pi(g_virt_yaw_rad);
        if (on_ground == 2 && view_mode == 1) {
            float yaw_lim = 0.5f * CAM_PI;
            if (sync_on) {
                g_virt_yaw_rad = clampf_cam(g_virt_yaw_rad,
                                            -yaw_lim - cap_cam_rad,
                                            yaw_lim + cap_cam_rad);
                g_yaw_rad = clampf_cam(g_virt_yaw_rad, -yaw_lim, yaw_lim);
            } else {
                g_yaw_rad = clampf_cam(g_virt_yaw_rad, -yaw_lim, yaw_lim);
                g_virt_yaw_rad = g_yaw_rad;
            }
        } else {
            g_yaw_rad = g_virt_yaw_rad;
        }
        float pitch_lo = -1.3962634f;
        float pitch_hi =  1.3962634f;
        if (on_ground == 1) {
            if (view_mode == 1 && pitch_lo < 0.0f) pitch_lo = 0.0f;
            else if (view_mode == 0 && pitch_hi > 0.0f) pitch_hi = 0.0f;
        }
        if (sync_on) {
            g_virt_pitch_rad = clampf_cam(g_virt_pitch_rad,
                                          pitch_lo - cap_cam_rad,
                                          pitch_hi + cap_cam_rad);
            g_pitch_rad = clampf_cam(g_virt_pitch_rad, pitch_lo, pitch_hi);
        } else {
            g_pitch_rad = clampf_cam(g_virt_pitch_rad, pitch_lo, pitch_hi);
            g_virt_pitch_rad = g_pitch_rad;
        }
    }

    if ((!g_touch_held && g_returning) || (!g_touch_held && !g_gyro_hold && g_auto_recenter)) {
        g_yaw_rad = wrap_pi(g_yaw_rad) * 0.78f;
        g_pitch_rad *= 0.78f;
        g_virt_yaw_rad = g_yaw_rad;
        g_virt_pitch_rad = g_pitch_rad;
        g_gyro_overshoot_ok = 0;
        if (fabsf(g_yaw_rad) < 0.002f && fabsf(g_pitch_rad) < 0.002f) {
            g_yaw_rad = 0.0f;
            g_pitch_rad = 0.0f;
            g_virt_yaw_rad = 0.0f;
            g_virt_pitch_rad = 0.0f;
            g_last_game_yaw = 0.0f;
            g_last_game_pitch = 0.0f;
            g_returning = 0;
            g_override_active = 0;
            *out_pitch_rad = 0.0f;
            *out_yaw_rad = 0.0f;
            pthread_mutex_unlock(&g_lock);
            return 1;
        }
    }

    *out_pitch_rad = g_pitch_rad;
    *out_yaw_rad = g_yaw_rad;
    pthread_mutex_unlock(&g_lock);
    return 1;
}

/* ---- SLUS-20851 Cleanroom Hook Adapter at 0x00126168 (EE Thread, 60 Hz) ---- */
void hook_cam_touch_flight(ps2_ctx *ctx) {
    u32 s4 = ctx->r[20].uw[0];
    u32 sp = ctx->r[29].uw[0];
    u32 fp = ctx->r[30].uw[0];

    if (s4 < 0x00100000u || s4 + 336u >= PS2_RAM_SIZE) return;
    if (sp < 0x00100000u || sp + 1320u >= PS2_RAM_SIZE) return;

    ps2_cam_flight_frame fr;
    memset(&fr, 0, sizeof(fr));
    fr.cam_ptr = s4;
    fr.view_mode = (int)ps2_r8(s4 + 314u);
    fr.on_ground = (int)ps2_r8(s4 + 321u);
    fr.target_look = (ps2_r32(sp + 1312u) != 0u) ? 1 : 0;
    fr.locked = (fp != 0u) ? 1 : 0;
    fr.game_pitch_rad = rd_f32(s4 + 240u);
    fr.game_yaw_rad = rd_f32(s4 + 244u);
    fr.has_cockpit_curve = 1;
    fr.down_center_deg = rd_f32(s4 + 36u);
    fr.pos_mid_yaw_deg = rd_f32(s4 + 40u);
    fr.pos_down_mid_deg = rd_f32(s4 + 44u);
    fr.max_pos_yaw_deg = rd_f32(s4 + 60u);
    fr.pos_down_end_deg = rd_f32(s4 + 64u);
    fr.neg_mid_yaw_deg = rd_f32(s4 + 80u);
    fr.neg_down_mid_deg = rd_f32(s4 + 84u);
    fr.max_neg_yaw_deg = rd_f32(s4 + 100u);
    fr.neg_down_end_deg = rd_f32(s4 + 104u);

    float out_p = 0.0f, out_y = 0.0f;
    if (ps2_cam_touch_step_flight(&fr, &out_p, &out_y)) {
        wr_f32(s4 + 240u, out_p);
        wr_f32(s4 + 244u, out_y);
    }
}

/* ---- Native Square Map/Radar Zoom Cycling (Title-Agnostic Core + SLUS-20851 Adapter) ---- */
static pthread_mutex_t g_radar_lock = PTHREAD_MUTEX_INITIALIZER;
static _Atomic u64 g_radar_last_field = 0u;
static int   g_radar_prev_pressed = 0;
static int   g_radar_last_mode = 0;
static int   g_radar_last_mode_count = 4;
static float g_radar_last_zoom = 0.0f;
static int   g_radar_last_ctrl_type = 0;

int ps2_radar_map_title_mode_count(void) {
#ifdef PS2_CLEANROOM
    const ps2_title_profile_t *tp = ps2_title_get_active();
    if (tp && tp->id == PS2_TITLE_SLUS_21346) return 3;
#endif
    return 4;
}

void ps2_radar_map_get_state(ps2_radar_map_state *out) {
    if (!out) return;
    u64 last = atomic_load_explicit(&g_radar_last_field, memory_order_relaxed);
    u64 now = ps2_kernel_vblank_count();
    memset(out, 0, sizeof(*out));
    out->active = (last > 0u && now <= last + 15u) ? 1 : 0;
    out->enabled = ps2_cfg.square_map_cycle ? 1 : 0;
    out->last_field = last;

    pthread_mutex_lock(&g_radar_lock);
    out->mode = g_radar_last_mode;
    out->mode_count = g_radar_last_mode_count > 0 ? g_radar_last_mode_count : ps2_radar_map_title_mode_count();
    out->zoom = g_radar_last_zoom;
    out->ctrl_type = g_radar_last_ctrl_type;
    pthread_mutex_unlock(&g_radar_lock);
}

int ps2_radar_map_step(int cur_mode, float cur_zoom, int raw_pressed,
                       int ctrl_type, int mode_count, int *out_rising) {
    if (out_rising) *out_rising = 0;
    if (!isfinite(cur_zoom)) cur_zoom = 0.0f;
    if (mode_count < 2) mode_count = 2;

    u64 now = ps2_kernel_vblank_count();
    u64 prev_field = atomic_exchange_explicit(&g_radar_last_field, now, memory_order_relaxed);

    if (!ps2_cfg.square_map_cycle) {
        pthread_mutex_lock(&g_radar_lock);
        g_radar_prev_pressed = 0;
        g_radar_last_mode = 0;
        g_radar_last_mode_count = mode_count;
        g_radar_last_zoom = cur_zoom;
        g_radar_last_ctrl_type = ctrl_type;
        pthread_mutex_unlock(&g_radar_lock);
        return 0;
    }

    if (ctrl_type != 3) {
        int pressed = raw_pressed ? 1 : 0;
        int rising = 0;

        pthread_mutex_lock(&g_radar_lock);
        if (prev_field == 0u || now > prev_field + 10u) {
            g_radar_prev_pressed = pressed;
        }
        rising = (pressed && !g_radar_prev_pressed) ? 1 : 0;
        g_radar_prev_pressed = pressed;
        g_radar_last_mode = (cur_mode + rising) % mode_count;
        g_radar_last_mode_count = mode_count;
        g_radar_last_zoom = cur_zoom;
        g_radar_last_ctrl_type = 3;
        pthread_mutex_unlock(&g_radar_lock);

        if (out_rising) *out_rising = rising;
        return 1;
    }

    pthread_mutex_lock(&g_radar_lock);
    g_radar_last_mode = cur_mode;
    g_radar_last_mode_count = mode_count;
    g_radar_last_zoom = cur_zoom;
    g_radar_last_ctrl_type = ctrl_type;
    pthread_mutex_unlock(&g_radar_lock);
    return 0;
}

void hook_radar_map_cycle(ps2_ctx *ctx) {
    u32 radar = ctx->r[4].uw[0];
    if (radar < 0x00100000u || radar + 1284u >= PS2_RAM_SIZE) return;

    u32 ctrl_type = ctx->r[7].uw[0] & 0xFFu;
    int mode = (int)(ps2_r8(radar + 1280u) & 3u);
    float zoom = rd_f32(radar + 1136u);
    float raw_f12 = ctx->f[12].f;
    int pressed = (isfinite(raw_f12) && raw_f12 > 0.5f) ? 1 : 0;
    int rising = 0;

    if (!ps2_cfg.square_map_cycle && mode != 0) {
        ps2_w8(radar + 1280u, 0u);
    }

    if (ps2_radar_map_step(mode, zoom, pressed, (int)ctrl_type, 4, &rising)) {
        /* Route through native non-pressure 4-mode tap cycler (a3 == 3). */
        ctx->r[7].ud[0] = 3u;
        ctx->f[12].f = rising ? 1.0f : 0.0f;
    }
}
