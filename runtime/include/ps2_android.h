/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef PS2_ANDROID_H
#define PS2_ANDROID_H

#include <stddef.h>
#include <stdint.h>
#include <pthread.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_LIBRARY_MAX_DISCS 8

typedef struct ps2_disc_entry {
    char     title_id[24];
    char     display_name[256];
    char     local_path[512];
    char     format[8];
    char     region[16];
    uint64_t size_bytes;
    uint64_t last_played_ms;
    int      supported;
    int      verified;
    int      is_local_path;
} ps2_disc_entry;

void ps2_android_init_paths(void);
const char *ps2_android_internal_dir(void);
const char *ps2_android_cache_dir(void);
const char *ps2_android_external_dir(void);

int  ps2_android_find_disc(char *out, size_t cap);
void ps2_android_save_disc_path(const char *path);

int  ps2_android_probe_disc_fd(int fd, const char *display_name,
                               char *serial_out, size_t serial_cap,
                               char *format_out, size_t format_cap);
int  ps2_android_probe_disc_path(const char *path,
                                 char *serial_out, size_t serial_cap,
                                 char *format_out, size_t format_cap,
                                 uint64_t *size_out);

int  ps2_android_pthread_create(pthread_t *th, void *(*fn)(void *), void *arg);

typedef enum ps2_setup_phase {
    PS2_SETUP_READY      = 0,
    PS2_SETUP_IDLE       = 1,
    PS2_SETUP_PROCESSING = 2,
    PS2_SETUP_ERROR      = 3
} ps2_setup_phase;

void ps2_android_set_setup_state(int waiting_for_disc, const char *msg);
void ps2_android_set_setup_phase(ps2_setup_phase phase, float progress,
                                 const char *msg, const char *detail);
ps2_setup_phase ps2_android_setup_phase(void);
float ps2_android_setup_progress(void);
int   ps2_android_waiting_for_disc(void);
const char *ps2_android_setup_msg(void);
const char *ps2_android_setup_detail(void);

void ps2_android_open_iso_picker(void);
void ps2_android_open_folder_picker(void);
void ps2_android_rescan_folder(void);
int  ps2_android_open_saved_iso_fd(char *name_out, size_t cap);
void ps2_android_clear_saved_iso(void);
int  ps2_android_take_picked_iso_fd(char *name_out, size_t cap);

void ps2_android_scan_local_discs(void);
int  ps2_android_library_count(void);
int  ps2_android_library_get_entries(ps2_disc_entry *out, int max_entries);
int  ps2_android_library_scanning(void);
const char *ps2_android_library_status_msg(void);
void ps2_android_library_remove(const char *title_id);
void ps2_android_library_request_boot(const char *title_id);
int  ps2_android_take_boot_request(char *title_id_out, size_t cap);
int  ps2_android_open_library_disc_fd(const char *title_id,
                                      char *name_out, size_t name_cap,
                                      char *local_path_out, size_t path_cap);
void ps2_android_library_mark_verified(const char *title_id, const char *sha256_hex);

int  ps2_android_boot_wants_library(void);
int  ps2_android_boot_target_title(char *out, size_t cap);
void     ps2_android_get_active_or_pending_serial(char *out, size_t cap);
void     ps2_android_clear_pending_boot_title(void);
uint32_t ps2_android_active_title_caps(void);
int      ps2_android_has_title_cap(uint32_t cap_mask);
int      ps2_android_open_direct_boot_uri_fd(char *name_out, size_t cap);

void ps2_android_switch_to_library(void);
void ps2_android_switch_to_title(const char *title_id);

void ps2_android_open_save_picker(void);
void ps2_android_open_save_exporter(const char *suggested_name);

void ps2_android_request_rescan(void);
int  ps2_android_take_rescan(void);

void ps2_android_set_safe_insets(int left, int top, int right, int bottom);
void ps2_android_get_safe_insets(int *left, int *top, int *right, int *bottom);

void ps2_android_set_display_rotation(int rotation);
int  ps2_android_get_display_rotation(void);

typedef enum ps2_update_status {
    PS2_UPDATE_IDLE       = 0,
    PS2_UPDATE_CHECKING   = 1,
    PS2_UPDATE_UP_TO_DATE = 2,
    PS2_UPDATE_AVAILABLE  = 3,
    PS2_UPDATE_ERROR      = 4
} ps2_update_status;

typedef struct ps2_update_info {
    ps2_update_status status;
    int  dismissed;
    char current_version[64];
    char latest_tag[64];
    char release_url[256];
} ps2_update_info;

int  ps2_android_is_recomp_launcher(void);
void ps2_android_init_update_version(void);
void ps2_android_check_updates(int force);
void ps2_android_open_update_url(void);
void ps2_android_dismiss_update_banner(void);
void ps2_android_get_update_info(ps2_update_info *out);
int  ps2_android_update_available(void);

enum {
    PS2_PAUSE_BACKGROUND  = (1u << 0),
    PS2_PAUSE_ACTIVITY    = (1u << 1),
    PS2_PAUSE_AUDIO_FOCUS = (1u << 2)
};

void ps2_kernel_set_pause_reason(uint32_t reason_bit, int active);
int  ps2_kernel_is_paused(void);
void ps2_audio_set_paused(int paused);
void ps2_timers_on_resume(void);

enum {
    PS2_ADPF_THREAD_RENDER = 0,
    PS2_ADPF_THREAD_GFXQ   = 1,
    PS2_ADPF_THREAD_EE     = 2,
    PS2_ADPF_THREAD_BG_IO  = 3
};

void ps2_android_perf_set_focused(int focused);
int  ps2_android_perf_is_focused(void);
void ps2_android_perf_request_repin(void);
void ps2_android_perf_check_affinity(int slot, uint32_t *seen_epoch, int force_check);
void ps2_android_perf_pin_background_io(void);

void ps2_android_adpf_register_tid(int slot);
void ps2_android_adpf_report_frame_ns(int64_t actual_ns, int64_t target_ns);
void ps2_android_adpf_note_gfxq_ns(int64_t work_ns);
void ps2_android_adpf_note_ee_ns(int64_t work_ns);
void ps2_android_adpf_note_fmv_drop(void);
void ps2_android_adpf_set_paused(int paused);
void ps2_android_adpf_on_lifecycle_pause(void);
void ps2_android_adpf_on_lifecycle_resume(void);
void ps2_android_adpf_set_enabled(int enabled);
int  ps2_android_adpf_is_enabled(void);
int64_t ps2_android_adpf_get_last_gfxq_ns(void);
int64_t ps2_android_adpf_get_last_ee_ns(void);
void ps2_android_adpf_get_status(int *supported, int *active,
                                 int *tid_count, int64_t *last_ns);

#ifdef __cplusplus
}
#endif

#endif
