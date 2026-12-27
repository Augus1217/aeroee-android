/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef PS2_TITLE_PROFILE_H
#define PS2_TITLE_PROFILE_H

#include "ps2_cleanroom.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PS2_TITLE_UNKNOWN = 0,
    PS2_TITLE_SLUS_20851,
    PS2_TITLE_SLUS_21346,
    PS2_TITLE_SLUS_20152
} ps2_title_id_t;

#define PS2_TITLE_CAP_RN_SUN         (1u << 0)
#define PS2_TITLE_CAP_RN_FIXES       (1u << 1)
#define PS2_TITLE_CAP_RN_HUD_LAYOUT  (1u << 2)
#define PS2_TITLE_CAP_ASPECT_HOOKS   (1u << 3)
#define PS2_TITLE_CAP_CAM_TOUCH      (1u << 4)
#define PS2_TITLE_CAP_MENU_TOUCH     (1u << 5)
#define PS2_TITLE_CAP_RN_INTENT      (1u << 6)
#define PS2_TITLE_CAP_SLUS_20851_ALL 0x7Fu

typedef struct ps2_vu1_prog_desc {
    const char *name;
    u32         start; /* 0 if program does not exist in this title */
    u32         end;
    void       *fn;    /* vp_fn native handler or NULL for NEON VU1 fallback */
} ps2_vu1_prog_desc_t;

typedef struct ps2_title_profile {
    ps2_title_id_t               id;
    const char                  *serial;            /* e.g. "SLUS-20851" */
    const char                  *elf_name;          /* e.g. "SLUS_208.51" */
    const char                  *save_prefix;       /* e.g. "BASLUS-20851" */
    u32                          expected_elf_size;
    u8                           expected_elf_sha256[32];
    u32                          jit_version_salt;  /* per-title JIT cache salt */
    u32                          dbc_version;       /* 0x0300u vs 0x0310u */
    u32                          nusndstr_seq_addr; /* NUSNDSTR issued sequence addr */
    u32                          default_text_hi;   /* fallback .text upper bound */
    const ps2_cleanroom_binding *overrides;
    unsigned                     override_count;
    const ps2_cleanroom_binding *hooks;
    unsigned                     hook_count;
    const ps2_symbol            *symbols;
    unsigned                     symbol_count;
    const ps2_vu1_prog_desc_t   *vu1_programs;
    unsigned                     vu1_program_count;
    u32                          caps;
} ps2_title_profile_t;

const ps2_title_profile_t *ps2_title_get_active(void);
void                       ps2_title_set_active(const ps2_title_profile_t *profile);
const ps2_title_profile_t *ps2_title_find_by_serial(const char *serial);
const ps2_title_profile_t *ps2_title_find_by_id(ps2_title_id_t id);
const ps2_title_profile_t *ps2_title_detect_from_vfs(char *err_buf, size_t err_cap);
int                        ps2_title_validate_profile(const ps2_title_profile_t *profile);
int                        ps2_title_validate_all_profiles(void);
int                        ps2_title_save_prefix_supported(const char *dir_name);
const char                *ps2_title_lookup_symbol(const ps2_title_profile_t *profile, u32 addr);
u32                        ps2_title_find_symbol(const ps2_title_profile_t *profile, const char *name);

/* Registered title profiles */
const ps2_title_profile_t *ps2_title_profile_slus_20851(void);
const ps2_title_profile_t *ps2_title_profile_slus_21346(void);

#ifdef __cplusplus
}
#endif

#endif
