/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_title_profile.h"
#include "../../rn/rn_vp_int.h"

const ps2_vu1_prog_desc_t k_slus_20851_vu1_progs[] = {
    { "model 39DB10",    0x0039DB10u, 0x0039FEA0u, (void *)rn_vp_model },
    { "part 3A0080",     0x003A0080u, 0x003A1100u, (void *)rn_vp_part },
    { "shadow 3A1110",   0x003A1110u, 0x003A1D30u, (void *)rn_vp_shadow },
    { "skinned 3A1D40",  0x003A1D40u, 0x003A40B0u, (void *)rn_vp_skin },
    { "aircraft 3A40C0", 0x003A40C0u, 0x003A6600u, (void *)rn_vp_aircraft },
    { "hangar 3A6610",   0x003A6610u, 0x003A91B0u, (void *)rn_vp_hangar },
    { "flat 3A9350",     0x003A9350u, 0x003AA3B0u, (void *)rn_vp_flat },
    { "3AA410",          0x003AA410u, 0x003ACE40u, NULL },
    { "3ACFE0",          0x003ACFE0u, 0x003AE100u, NULL },
    { "3AE110",          0x003AE110u, 0x003B0D50u, NULL },
    { "terrain 3B4080",  0x003B4080u, 0x003B7830u, (void *)rn_vp_terrain },
    { "detail 3BABD0",   0x003BABD0u, 0x003BC220u, (void *)rn_vp_detail },
    { "3BC600",          0x003BC600u, 0x003BD980u, NULL },
    { "loadmap 3BE3E0",  0x003BE3E0u, 0x003BEF00u, (void *)rn_vp_loadmap },
    { "lit 3BEF10",      0x003BEF10u, 0x003C0650u, (void *)rn_vp_lit },
    { "fx1 3C06F0",      0x003C06F0u, 0x003C2230u, (void *)rn_vp_fx1 },
    { "rain 3C2240",     0x003C2240u, 0x003C3D70u, (void *)rn_vp_rain },
    { "fx2 3C3D80",      0x003C3D80u, 0x003C5210u, (void *)rn_vp_fx2 },
    { "trees 3C5220",    0x003C5220u, 0x003C6ED0u, (void *)rn_vp_trees },
};
const unsigned k_slus_20851_vu1_prog_count =
    (unsigned)(sizeof(k_slus_20851_vu1_progs) / sizeof(k_slus_20851_vu1_progs[0]));
