/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_title_profile.h"

extern const ps2_cleanroom_binding k_slus_21346_overrides[];
extern const unsigned              k_slus_21346_override_count;
extern const ps2_cleanroom_binding k_slus_21346_hooks[];
extern const unsigned              k_slus_21346_hook_count;
extern const ps2_symbol            k_slus_21346_symbols[];
extern const unsigned              k_slus_21346_symbol_count;
extern const ps2_vu1_prog_desc_t   k_slus_21346_vu1_progs[];
extern const unsigned              k_slus_21346_vu1_prog_count;

const ps2_title_profile_t *ps2_title_profile_slus_21346(void) {
    static ps2_title_profile_t profile;
    static int inited = 0;
    if (!inited) {
        static const u8 k_sha256[32] = {
            0x34, 0xEE, 0x58, 0xCA, 0x92, 0xA6, 0xE8, 0x91,
            0x3A, 0xA8, 0x4B, 0x6D, 0xC5, 0xAF, 0x35, 0x34,
            0xB8, 0x78, 0xA4, 0x4C, 0xA4, 0xE3, 0x31, 0x73,
            0xE9, 0x62, 0xC6, 0x09, 0x0E, 0xA2, 0x43, 0xC1
        };
        profile.id = PS2_TITLE_SLUS_21346;
        profile.serial = "SLUS-21346";
        profile.elf_name = "SLUS_213.46";
        profile.save_prefix = "BASLUS-21346";
        profile.expected_elf_size = 3293064u;
        for (int i = 0; i < 32; i++) profile.expected_elf_sha256[i] = k_sha256[i];
        profile.jit_version_salt = 15u;
        profile.dbc_version = 0x0310u;
        profile.nusndstr_seq_addr = 0x004233ECu;
        profile.default_text_hi = 0x00389720u;
        profile.overrides = k_slus_21346_overrides;
        profile.override_count = k_slus_21346_override_count;
        profile.hooks = k_slus_21346_hooks;
        profile.hook_count = k_slus_21346_hook_count;
        profile.symbols = k_slus_21346_symbols;
        profile.symbol_count = k_slus_21346_symbol_count;
        profile.vu1_programs = k_slus_21346_vu1_progs;
        profile.vu1_program_count = k_slus_21346_vu1_prog_count;
        profile.caps = PS2_TITLE_CAP_RN_SUN | PS2_TITLE_CAP_RN_FIXES | PS2_TITLE_CAP_RN_HUD_LAYOUT | PS2_TITLE_CAP_ASPECT_HOOKS | PS2_TITLE_CAP_CAM_TOUCH | PS2_TITLE_CAP_MENU_TOUCH;
        inited = 1;
    }
    return &profile;
}
