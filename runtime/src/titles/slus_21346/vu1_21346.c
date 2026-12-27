/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_title_profile.h"
#include "../../rn/rn_vp_int.h"

/*
 * SLUS-21346 VU1 program address map (18 of 19 slots mapped to rn_vp handlers).
 * Slot 3 (skinned) differs from SLUS-20851 and remains on the NEON VU1 fallback.
 * Native handlers can be verified via PS2_RN_VP=verify or disabled via PS2_RN_VP=0.
 */
const ps2_vu1_prog_desc_t k_slus_21346_vu1_progs[] = {
    { "model 39DB10",    0x0038C5B0u, 0x0038E940u, (void *)rn_vp_model },
    { "part 3A0080",     0x0038ED00u, 0x0038FD80u, (void *)rn_vp_part },
    { "shadow 3A1110",   0x003933A0u, 0x00393FC0u, (void *)rn_vp_shadow },
    { "skinned 3A1D40",  0x00000000u, 0x00000000u, NULL },
    { "aircraft 3A40C0", 0x00390E50u, 0x00393390u, (void *)rn_vp_aircraft },
    { "hangar 3A6610",   0x0039BFC0u, 0x0039EB60u, (void *)rn_vp_hangar },
    { "flat 3A9350",     0x0038FD90u, 0x00390DF0u, (void *)rn_vp_flat },
    { "3AA410",          0x00397D50u, 0x0039A780u, NULL },
    { "3ACFE0",          0x00393FD0u, 0x003950F0u, NULL },
    { "3AE110",          0x00395100u, 0x00397D40u, NULL },
    { "terrain 3B4080",  0x0039ED00u, 0x003A24B0u, (void *)rn_vp_terrain },
    { "detail 3BABD0",   0x0039A920u, 0x0039BF70u, (void *)rn_vp_detail },
    { "3BC600",          0x003A24C0u, 0x003A3840u, NULL },
    { "loadmap 3BE3E0",  0x003AA040u, 0x003AAB60u, (void *)rn_vp_loadmap },
    { "lit 3BEF10",      0x003AAB70u, 0x003AC2B0u, (void *)rn_vp_lit },
    { "fx1 3C06F0",      0x003A5510u, 0x003A7050u, (void *)rn_vp_fx1 },
    { "rain 3C2240",     0x003A7060u, 0x003A8B90u, (void *)rn_vp_rain },
    { "fx2 3C3D80",      0x003A8BA0u, 0x003AA030u, (void *)rn_vp_fx2 },
    { "trees 3C5220",    0x003A3850u, 0x003A5500u, (void *)rn_vp_trees },
};
const unsigned k_slus_21346_vu1_prog_count =
    (unsigned)(sizeof(k_slus_21346_vu1_progs) / sizeof(k_slus_21346_vu1_progs[0]));
