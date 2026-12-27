/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_title_profile.h"
#include "ps2_vfs.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static _Atomic(const ps2_title_profile_t *) g_active_profile = NULL;

typedef const ps2_title_profile_t *(*profile_getter_fn)(void);

static const profile_getter_fn k_profile_getters[] = {
    ps2_title_profile_slus_20851,
    ps2_title_profile_slus_21346,
};
static const unsigned k_profile_count =
    (unsigned)(sizeof(k_profile_getters) / sizeof(k_profile_getters[0]));

static void write_err(char *buf, size_t cap, const char *msg) {
    if (buf && cap > 0) snprintf(buf, cap, "%s", msg ? msg : "unknown error");
}

const ps2_title_profile_t *ps2_title_get_active(void) {
    return atomic_load_explicit(&g_active_profile, memory_order_acquire);
}

void ps2_title_set_active(const ps2_title_profile_t *profile) {
    atomic_store_explicit(&g_active_profile, profile, memory_order_release);
}

const ps2_title_profile_t *ps2_title_find_by_serial(const char *serial) {
    if (!serial || !*serial) return NULL;
    for (unsigned i = 0; i < k_profile_count; i++) {
        const ps2_title_profile_t *p = k_profile_getters[i]();
        if (p && p->serial && strcmp(p->serial, serial) == 0)
            return p;
    }
    return NULL;
}

const ps2_title_profile_t *ps2_title_find_by_id(ps2_title_id_t id) {
    if (id == PS2_TITLE_UNKNOWN) return NULL;
    for (unsigned i = 0; i < k_profile_count; i++) {
        const ps2_title_profile_t *p = k_profile_getters[i]();
        if (p && p->id == id)
            return p;
    }
    return NULL;
}

const ps2_title_profile_t *ps2_title_detect_from_vfs(char *err_buf, size_t err_cap) {
    for (unsigned i = 0; i < k_profile_count; i++) {
        const ps2_title_profile_t *p = k_profile_getters[i]();
        if (p && p->elf_name && ps2_vfs_find(p->elf_name)) {
            return p;
        }
    }

    if (ps2_vfs_find("SCES_524.24")) {
        write_err(err_buf, err_cap,
                  "This is the PAL (SCES-52424) version. Only supported USA NTSC-U (SLUS-20851 / SLUS-21346) discs can run.");
    } else if (ps2_vfs_find("SLPS_254.18")) {
        write_err(err_buf, err_cap,
                  "This is the Japanese (SLPS-25418) version. Only supported USA NTSC-U (SLUS-20851 / SLUS-21346) discs can run.");
    } else if (ps2_vfs_find("SCES_540.41")) {
        write_err(err_buf, err_cap,
                  "This is the PAL (SCES-54041) version. Only supported USA NTSC-U (SLUS-20851 / SLUS-21346) discs can run.");
    } else if (ps2_vfs_find("SLPS_256.29")) {
        write_err(err_buf, err_cap,
                  "This is the Japanese (SLPS-25629) version. Only supported USA NTSC-U (SLUS-20851 / SLUS-21346) discs can run.");
    } else {
        write_err(err_buf, err_cap,
                  "Supported USA NTSC-U executable (SLUS_208.51 or SLUS_213.46) not found on disc.");
    }
    return NULL;
}

static int check_bindings_sorted(const char *serial, const char *label,
                                 const ps2_cleanroom_binding *arr, unsigned n) {
    if (n > 0 && !arr) {
        ps2_log("title: %s %s table is NULL (count=%u)", serial, label, n);
        return -1;
    }
    for (unsigned i = 1; i < n; i++) {
        if (arr[i].addr <= arr[i - 1].addr) {
            ps2_log("title: %s %s table not strictly ascending at idx %u (%08X <= %08X)",
                    serial, label, i, arr[i].addr, arr[i - 1].addr);
            return -1;
        }
    }
    return 0;
}

static int check_symbols_sorted(const char *serial,
                                const ps2_symbol *arr, unsigned n) {
    if (n > 0 && !arr) {
        ps2_log("title: %s symbols table is NULL (count=%u)", serial, n);
        return -1;
    }
    for (unsigned i = 1; i < n; i++) {
        if (arr[i].addr <= arr[i - 1].addr) {
            ps2_log("title: %s symbols table not strictly ascending at idx %u (%s: %08X <= %08X)",
                    serial, i, arr[i].name ? arr[i].name : "?", arr[i].addr, arr[i - 1].addr);
            return -1;
        }
    }
    return 0;
}

int ps2_title_validate_profile(const ps2_title_profile_t *p) {
    if (!p || !p->serial || !p->elf_name || p->expected_elf_size == 0u) {
        ps2_log("title: invalid profile metadata");
        return -1;
    }
    int fails = 0;
    if (check_bindings_sorted(p->serial, "overrides", p->overrides, p->override_count) != 0)
        fails++;
    if (check_bindings_sorted(p->serial, "hooks", p->hooks, p->hook_count) != 0)
        fails++;
    if (check_symbols_sorted(p->serial, p->symbols, p->symbol_count) != 0)
        fails++;
    return fails ? -1 : 0;
}

int ps2_title_validate_all_profiles(void) {
    int fails = 0;
    for (unsigned i = 0; i < k_profile_count; i++) {
        const ps2_title_profile_t *p = k_profile_getters[i]();
        if (ps2_title_validate_profile(p) != 0) fails++;
    }
    return fails ? -1 : 0;
}

int ps2_title_save_prefix_supported(const char *dir_name) {
    if (!dir_name || !*dir_name) return 0;
    return strncmp(dir_name, "BASLUS-20851", 12) == 0
        || strncmp(dir_name, "BASLUS-21346", 12) == 0
        || strncmp(dir_name, "BASLUS-20152", 12) == 0;
}

const char *ps2_title_lookup_symbol(const ps2_title_profile_t *p, u32 addr) {
    if (!p || !p->symbols || p->symbol_count == 0u) return NULL;
    unsigned lo = 0u, hi = p->symbol_count;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2u;
        if (p->symbols[mid].addr == addr) return p->symbols[mid].name;
        if (p->symbols[mid].addr < addr) lo = mid + 1u;
        else hi = mid;
    }
    return NULL;
}

u32 ps2_title_find_symbol(const ps2_title_profile_t *p, const char *name) {
    if (!p || !p->symbols || !name || !*name) return 0u;
    for (unsigned i = 0; i < p->symbol_count; i++) {
        if (p->symbols[i].name && strcmp(p->symbols[i].name, name) == 0)
            return p->symbols[i].addr;
    }
    return 0u;
}
