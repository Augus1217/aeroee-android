/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_title_profile.h"

extern const ps2_cleanroom_binding k_slus_20851_overrides[];
extern const unsigned              k_slus_20851_override_count;
extern const ps2_cleanroom_binding k_slus_20851_hooks[];
extern const unsigned              k_slus_20851_hook_count;
extern const ps2_symbol            k_slus_20851_symbols[];
extern const unsigned              k_slus_20851_symbol_count;
extern const ps2_vu1_prog_desc_t   k_slus_20851_vu1_progs[];
extern const unsigned              k_slus_20851_vu1_prog_count;

const ps2_title_profile_t *ps2_title_profile_slus_20851(void) {
    static ps2_title_profile_t profile;
    static int inited = 0;
    if (!inited) {
        static const u8 k_sha256[32] = {
            0xC3, 0x59, 0x42, 0x27, 0x60, 0x53, 0x07, 0x80,
            0x65, 0x92, 0x41, 0x6D, 0xBD, 0x72, 0x3B, 0xF5,
            0x77, 0x19, 0x52, 0xE2, 0x79, 0xEE, 0x28, 0x1A,
            0x40, 0xDA, 0x30, 0x54, 0x26, 0x66, 0x73, 0x85
        };
        profile.id = PS2_TITLE_SLUS_20851;
        profile.serial = "SLUS-20851";
        profile.elf_name = "SLUS_208.51";
        profile.save_prefix = "BASLUS-20851";
        profile.expected_elf_size = 3634092u;
        for (int i = 0; i < 32; i++) profile.expected_elf_sha256[i] = k_sha256[i];
        profile.jit_version_salt = 15u;
        profile.dbc_version = 0x0300u;
        profile.nusndstr_seq_addr = 0x0047EC9Cu;
        profile.default_text_hi = 0x00399230u;
        profile.overrides = k_slus_20851_overrides;
        profile.override_count = k_slus_20851_override_count;
        profile.hooks = k_slus_20851_hooks;
        profile.hook_count = k_slus_20851_hook_count;
        profile.symbols = k_slus_20851_symbols;
        profile.symbol_count = k_slus_20851_symbol_count;
        profile.vu1_programs = k_slus_20851_vu1_progs;
        profile.vu1_program_count = k_slus_20851_vu1_prog_count;
        profile.caps = PS2_TITLE_CAP_SLUS_20851_ALL;
        inited = 1;
    }
    return &profile;
}
