/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef PS2_CAM_TOUCH_H
#define PS2_CAM_TOUCH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int      flight_active;
    int      override_active;
    int      touch_held;
    int      gyro_hold;
    int      returning;
    int      auto_recenter;
    int      view_mode;
    int      on_ground;
    int      target_look;
    int      locked;
    uint32_t cam_ptr;
    float    yaw_rad;
    float    pitch_rad;
    float    overshoot_yaw_rad;
    float    overshoot_pitch_rad;
    float    game_yaw_rad;
    float    game_pitch_rad;
    uint64_t last_field;
} ps2_cam_touch_state;

void ps2_cam_touch_set_auto_recenter(int on);
void ps2_cam_touch_set_gyro_hold(int active);
void ps2_cam_touch_begin(void);
void ps2_cam_touch_add_delta(float dyaw_rad, float dpitch_rad);
void ps2_cam_touch_gyro_add_delta(float dyaw_rad, float dpitch_rad);
void ps2_cam_touch_end(void);
void ps2_cam_touch_recenter(void);
void ps2_cam_touch_yield_to_rstick(void);
void ps2_cam_touch_reset(void);
int  ps2_cam_touch_is_flight_active(void);
int  ps2_cam_touch_is_offset(void);
void ps2_cam_touch_get_state(ps2_cam_touch_state *out);

typedef struct {
    uint32_t cam_ptr;
    int      view_mode;          /* 0 = HUD, 1 = 3rd-Person, 2 = Cockpit */
    int      on_ground;          /* 0 = airborne, 1 = ground, 2 = takeoff yaw-clamped */
    int      target_look;        /* 1 while Triangle target-look is active */
    int      locked;             /* 1 while scripted/cutscene camera lock is active */
    float    game_pitch_rad;     /* +pitch = UP, -pitch = DOWN */
    float    game_yaw_rad;       /* +yaw = RIGHT, -yaw = LEFT */
    int      has_cockpit_curve;  /* 1 if per-aircraft sill curve fields are populated */
    float    max_pos_yaw_deg;
    float    max_neg_yaw_deg;
    float    down_center_deg;
    float    pos_mid_yaw_deg, pos_down_mid_deg, pos_down_end_deg;
    float    neg_mid_yaw_deg, neg_down_mid_deg, neg_down_end_deg;
} ps2_cam_flight_frame;

/* Returns 1 when *out_pitch_rad and *out_yaw_rad should be written back to guest RAM. */
int  ps2_cam_touch_step_flight(const ps2_cam_flight_frame *in,
                               float *out_pitch_rad, float *out_yaw_rad);

typedef struct {
    int      active;
    int      enabled;
    int      mode;       /* 0..mode_count-1 */
    int      mode_count; /* 4 on SLUS-20851 (0/33/66/100%), 3 on SLUS-21346 (Mini/Zoom/Full) */
    float    zoom;       /* guest radar zoom float */
    int      ctrl_type;
    uint64_t last_field;
} ps2_radar_map_state;

/* Shared rising-edge tap cycler & telemetry updater for Square map/radar zoom.
 * Returns 1 if square_map_cycle is enabled and the caller should route through
 * the title's native non-pressure tap cycler (setting *out_rising to 0 or 1). */
int  ps2_radar_map_step(int cur_mode, float cur_zoom, int raw_pressed,
                        int ctrl_type, int mode_count, int *out_rising);

/* Returns native radar map mode count for the active title (4 on SLUS-20851, 3 on SLUS-21346). */
int  ps2_radar_map_title_mode_count(void);

void ps2_radar_map_get_state(ps2_radar_map_state *out);

#ifdef __cplusplus
}
#endif

#endif
