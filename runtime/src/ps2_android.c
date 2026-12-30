/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "ps2_android.h"
#include "ps2_runtime.h"
#include "ps2_capture.h"
#include "ps2_mc_import.h"
#include "ps2_perf.h"
#include "ps2_settings.h"
#ifdef PS2_ENABLE_CHD
#include "ps2_chd.h"
#endif
#ifdef PS2_CLEANROOM
#include "ps2_arm64_jit.h"
#include "ps2_title_profile.h"
#endif

extern void ps2_memcard_flush_all(void);

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

#ifdef __ANDROID__
#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>
#include <jni.h>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <sched.h>
#include <strings.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>
#endif

static char g_internal_dir[1024];
static char g_cache_dir[1024];
static char g_external_dir[1024];
static pthread_mutex_t g_setup_lock = PTHREAD_MUTEX_INITIALIZER;
static int  g_waiting_for_disc;
static ps2_setup_phase g_setup_phase = PS2_SETUP_READY;
static float g_setup_progress = 0.0f;
static char g_setup_msg[512];
static char g_setup_detail[512];
static int  g_picked_iso_fd = -1;
static char g_picked_iso_name[256];
static atomic_int g_rescan_req;
static atomic_int g_safe_insets[4];
static atomic_int g_display_rotation;
static pthread_mutex_t g_update_lock = PTHREAD_MUTEX_INITIALIZER;
static ps2_update_info g_update_info;

static pthread_mutex_t g_lib_lock = PTHREAD_MUTEX_INITIALIZER;
static ps2_disc_entry  g_lib_saf[PS2_LIBRARY_MAX_DISCS];
static int             g_lib_saf_count;
static ps2_disc_entry  g_lib_local[PS2_LIBRARY_MAX_DISCS];
static int             g_lib_local_count;
static ps2_disc_entry  g_lib_merged[PS2_LIBRARY_MAX_DISCS];
static int             g_lib_merged_count;
static int             g_lib_scanning;
static char            g_lib_status_msg[256];
static int             g_lib_boot_req;
static char            g_lib_boot_title[24];
static int             g_boot_wants_library;
static char            g_boot_target_title[24];
static char            g_boot_disc_uri[1024];

static int serial_support_code(const char *serial) {
    if (!serial || !*serial) return 0;
    if (strcmp(serial, "SLUS-20851") == 0 || strcmp(serial, "SLUS-21346") == 0)
        return 1;
    if (strcmp(serial, "SLUS-20152") == 0)
        return 2;
    return 0;
}

static int serial_sort_rank(const ps2_disc_entry *e) {
    if (strcmp(e->title_id, "SLUS-20851") == 0) return 0;
    if (strcmp(e->title_id, "SLUS-21346") == 0) return 1;
    if (strcmp(e->title_id, "SLUS-20152") == 0) return 2;
    return e->supported ? 3 : 4;
}

static void rebuild_merged_library_locked(void) {
    int n = 0;
    for (int i = 0; i < g_lib_saf_count && n < PS2_LIBRARY_MAX_DISCS; i++) {
        g_lib_merged[n++] = g_lib_saf[i];
    }
    for (int i = 0; i < g_lib_local_count && n < PS2_LIBRARY_MAX_DISCS; i++) {
        int dup = 0;
        for (int j = 0; j < n; j++) {
            if (strcmp(g_lib_merged[j].title_id, g_lib_local[i].title_id) == 0) {
                dup = 1;
                break;
            }
        }
        if (!dup) g_lib_merged[n++] = g_lib_local[i];
    }
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            int ri = serial_sort_rank(&g_lib_merged[i]);
            int rj = serial_sort_rank(&g_lib_merged[j]);
            if (rj < ri || (rj == ri && strcmp(g_lib_merged[j].title_id, g_lib_merged[i].title_id) < 0)) {
                ps2_disc_entry tmp = g_lib_merged[i];
                g_lib_merged[i] = g_lib_merged[j];
                g_lib_merged[j] = tmp;
            }
        }
    }
    g_lib_merged_count = n;
}

static void region_from_serial(const char *serial, char *out, size_t cap) {
    if (!out || cap == 0) return;
    if (!serial) { snprintf(out, cap, "UNKNOWN"); return; }
    if (strncmp(serial, "SLUS", 4) == 0 || strncmp(serial, "SCUS", 4) == 0)
        snprintf(out, cap, "NTSC-U");
    else if (strncmp(serial, "SLES", 4) == 0 || strncmp(serial, "SCES", 4) == 0)
        snprintf(out, cap, "PAL");
    else if (strncmp(serial, "SLPS", 4) == 0 || strncmp(serial, "SLPM", 4) == 0 || strncmp(serial, "SCPS", 4) == 0)
        snprintf(out, cap, "NTSC-J");
    else
        snprintf(out, cap, "PS2");
}

static void format_from_name(const char *name, char *out, size_t cap) {
    if (!out || cap == 0) return;
    size_t len = name ? strlen(name) : 0;
    if (len >= 4 &&
        tolower((unsigned char)name[len - 4]) == '.' &&
        tolower((unsigned char)name[len - 3]) == 'c' &&
        tolower((unsigned char)name[len - 2]) == 'h' &&
        tolower((unsigned char)name[len - 1]) == 'd') {
        snprintf(out, cap, "CHD");
    } else {
        snprintf(out, cap, "ISO");
    }
}

static int json_get_string(const char *obj, const char *obj_end, const char *key,
                           char *out, size_t cap) {
    if (!out || cap == 0) return 0;
    out[0] = 0;
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = obj;
    size_t klen = strlen(pat);
    while (p < obj_end) {
        const char *hit = strstr(p, pat);
        if (!hit || hit >= obj_end) return 0;
        const char *q = hit + klen;
        while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q >= obj_end || *q != ':') { p = hit + 1; continue; }
        q++;
        while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q >= obj_end || *q != '"') return 0;
        q++;
        size_t o = 0;
        while (q < obj_end && *q != '"') {
            if (*q == '\\' && q + 1 < obj_end) {
                q++;
                if (*q == 'n' || *q == 'r' || *q == 't') { q++; continue; }
            }
            if (o + 1 < cap) out[o++] = *q;
            q++;
        }
        out[o] = 0;
        return 1;
    }
    return 0;
}

static int json_get_u64(const char *obj, const char *obj_end, const char *key, uint64_t *out) {
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = obj;
    size_t klen = strlen(pat);
    while (p < obj_end) {
        const char *hit = strstr(p, pat);
        if (!hit || hit >= obj_end) return 0;
        const char *q = hit + klen;
        while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q >= obj_end || *q != ':') { p = hit + 1; continue; }
        q++;
        while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q >= obj_end || !isdigit((unsigned char)*q)) return 0;
        *out = strtoull(q, NULL, 10);
        return 1;
    }
    return 0;
}

static int json_get_bool(const char *obj, const char *obj_end, const char *key, int *out) {
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = obj;
    size_t klen = strlen(pat);
    while (p < obj_end) {
        const char *hit = strstr(p, pat);
        if (!hit || hit >= obj_end) return 0;
        const char *q = hit + klen;
        while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q >= obj_end || *q != ':') { p = hit + 1; continue; }
        q++;
        while (q < obj_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q + 4 <= obj_end && strncmp(q, "true", 4) == 0) { *out = 1; return 1; }
        if (q + 5 <= obj_end && strncmp(q, "false", 5) == 0) { *out = 0; return 1; }
        return 0;
    }
    return 0;
}

static void parse_library_json_locked(const char *json) {
    g_lib_saf_count = 0;
    if (!json || !*json) {
        rebuild_merged_library_locked();
        return;
    }
    const char *p = json;
    while (*p && g_lib_saf_count < PS2_LIBRARY_MAX_DISCS) {
        const char *o = strchr(p, '{');
        if (!o) break;
        const char *c = o + 1;
        int in_str = 0;
        while (*c) {
            if (*c == '\\' && in_str && c[1]) { c += 2; continue; }
            if (*c == '"') in_str = !in_str;
            else if (*c == '}' && !in_str) break;
            c++;
        }
        if (*c != '}') break;

        ps2_disc_entry e;
        memset(&e, 0, sizeof e);
        if (json_get_string(o, c, "title_id", e.title_id, sizeof e.title_id) && e.title_id[0]) {
            json_get_string(o, c, "display_name", e.display_name, sizeof e.display_name);
            json_get_string(o, c, "format", e.format, sizeof e.format);
            if (!e.format[0]) format_from_name(e.display_name, e.format, sizeof e.format);
            region_from_serial(e.title_id, e.region, sizeof e.region);
            json_get_u64(o, c, "size_bytes", &e.size_bytes);
            json_get_u64(o, c, "last_played_ms", &e.last_played_ms);
            int sup = 0;
            if (json_get_bool(o, c, "supported", &sup))
                e.supported = sup ? 1 : 0;
            else
                e.supported = (serial_support_code(e.title_id) == 1) ? 1 : 0;
            char sha[80] = "";
            if (json_get_string(o, c, "verified_sha256", sha, sizeof sha) && sha[0])
                e.verified = 1;
            e.is_local_path = 0;
            g_lib_saf[g_lib_saf_count++] = e;
        }
        p = c + 1;
    }
    rebuild_merged_library_locked();
}

static uint32_t probe_rd32le(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int parse_ps2_serial_token(const char *src, char *out, size_t cap) {
    if (!src || !out || cap < 12) return 0;
    for (const char *p = src; p[0]; p++) {
        if (isalpha((unsigned char)p[0]) && isalpha((unsigned char)p[1]) &&
            isalpha((unsigned char)p[2]) && isalpha((unsigned char)p[3]) &&
            (p[4] == '_' || p[4] == '-') &&
            isdigit((unsigned char)p[5]) && isdigit((unsigned char)p[6]) &&
            isdigit((unsigned char)p[7])) {
            char d3 = 0, d4 = 0;
            if (p[8] == '.' && isdigit((unsigned char)p[9]) && isdigit((unsigned char)p[10])) {
                d3 = p[9]; d4 = p[10];
            } else if (isdigit((unsigned char)p[8]) && isdigit((unsigned char)p[9])) {
                d3 = p[8]; d4 = p[9];
            } else {
                continue;
            }
            snprintf(out, cap, "%c%c%c%c-%c%c%c%c%c",
                     toupper((unsigned char)p[0]), toupper((unsigned char)p[1]),
                     toupper((unsigned char)p[2]), toupper((unsigned char)p[3]),
                     p[5], p[6], p[7], d3, d4);
            return 1;
        }
    }
    return 0;
}

#ifdef __ANDROID__
static int probe_pread_exact(int fd, uint64_t off, uint32_t len, unsigned char *dst) {
    uint32_t got = 0;
    while (got < len) {
        ssize_t r = pread(fd, dst + got, (size_t)(len - got), (off_t)(off + got));
        if (r <= 0) return -1;
        got += (uint32_t)r;
    }
    return 0;
}

typedef struct {
    int fd;
#ifdef PS2_ENABLE_CHD
    ps2_chd *chd;
#endif
    uint32_t stride;
    uint32_t payload_off;
} probe_reader_t;

static int probe_read_sector(probe_reader_t *r, uint32_t lsn, unsigned char dst[2048]) {
#ifdef PS2_ENABLE_CHD
    if (r->chd) {
        return ps2_chd_read_at(r->chd, (uint64_t)lsn * 2048ull, 2048u, dst);
    }
#endif
    return probe_pread_exact(r->fd, (uint64_t)lsn * r->stride + r->payload_off, 2048u, dst);
}

int ps2_android_probe_disc_fd(int fd, const char *display_name,
                              char *serial_out, size_t serial_cap,
                              char *format_out, size_t format_cap) {
    if (serial_out && serial_cap > 0) serial_out[0] = 0;
    if (format_out && format_cap > 0) format_out[0] = 0;
    if (fd < 0) return -1;

    probe_reader_t rd;
    memset(&rd, 0, sizeof rd);
    rd.fd = fd;
    rd.stride = 2048u;
    rd.payload_off = 0u;

    int is_chd = 0;
#ifdef PS2_ENABLE_CHD
    if (ps2_chd_probe_fd(fd)) {
        rd.chd = ps2_chd_open_fd(fd, (display_name && *display_name) ? display_name : "disc.chd");
        if (!rd.chd) return -1;
        is_chd = 1;
        if (format_out && format_cap > 0) snprintf(format_out, format_cap, "CHD");
    }
#endif

    unsigned char pvd[2048];
    int pvd_ok = 0;
    if (is_chd) {
        if (probe_read_sector(&rd, 16u, pvd) == 0 && pvd[0] == 1 && memcmp(pvd + 1, "CD001", 5) == 0) {
            pvd_ok = 1;
        }
    } else {
        if (format_out && format_cap > 0) snprintf(format_out, format_cap, "ISO");
        static const struct { uint32_t stride; uint32_t off; } k_iso_fmts[] = {
            { 2048u, 0u },
            { 2352u, 16u },
            { 2352u, 24u },
        };
        for (size_t i = 0; i < sizeof(k_iso_fmts) / sizeof(k_iso_fmts[0]); i++) {
            rd.stride = k_iso_fmts[i].stride;
            rd.payload_off = k_iso_fmts[i].off;
            if (probe_read_sector(&rd, 16u, pvd) == 0 &&
                pvd[0] == 1 && memcmp(pvd + 1, "CD001", 5) == 0) {
                pvd_ok = 1;
                break;
            }
        }
    }

    int rc = -1;
    char serial[24] = "";
    if (pvd_ok) {
        uint32_t root_lsn  = probe_rd32le(pvd + 156 + 2);
        uint32_t root_size = probe_rd32le(pvd + 156 + 10);
        uint32_t sectors   = (root_size + 2047u) / 2048u;
        if (sectors > 16u) sectors = 16u;

        uint32_t cnf_lsn = 0u, cnf_size = 0u;
        char fallback_serial[24] = "";
        unsigned char dirbuf[2048];

        for (uint32_t s = 0; s < sectors; s++) {
            if (probe_read_sector(&rd, root_lsn + s, dirbuf) != 0) break;
            uint32_t off = 0;
            while (off < 2048u) {
                uint8_t reclen = dirbuf[off];
                if (reclen == 0 || off + reclen > 2048u) break;
                uint32_t elsn  = probe_rd32le(dirbuf + off + 2);
                uint32_t esize = probe_rd32le(dirbuf + off + 10);
                uint8_t nlen   = dirbuf[off + 32];
                if (nlen > 0 && off + 33u + nlen <= 2048u &&
                    !(nlen == 1 && (dirbuf[off + 33] == 0 || dirbuf[off + 33] == 1))) {
                    char name[128];
                    uint32_t copy_n = nlen < sizeof(name) - 1 ? nlen : (uint32_t)(sizeof(name) - 1);
                    memcpy(name, dirbuf + off + 33, copy_n);
                    name[copy_n] = 0;
                    for (uint32_t i = 0; i < copy_n; i++) {
                        if (name[i] == ';') { name[i] = 0; break; }
                    }
                    if (!(dirbuf[off + 25] & 2u)) {
                        if (strcasecmp(name, "SYSTEM.CNF") == 0) {
                            cnf_lsn = elsn;
                            cnf_size = esize;
                        } else if (!fallback_serial[0]) {
                            char cand[24] = "";
                            if (parse_ps2_serial_token(name, cand, sizeof cand) &&
                                serial_support_code(cand) > 0) {
                                snprintf(fallback_serial, sizeof fallback_serial, "%s", cand);
                            }
                        }
                    }
                }
                off += reclen;
            }
        }

        if (cnf_lsn > 0 && cnf_size > 0) {
            unsigned char cnf[2049];
            if (probe_read_sector(&rd, cnf_lsn, cnf) == 0) {
                size_t len = cnf_size < 2048u ? (size_t)cnf_size : 2048u;
                cnf[len] = 0;
                char *line = (char *)cnf;
                while (*line) {
                    char *eol = strpbrk(line, "\r\n");
                    if (eol) *eol = 0;
                    if (strncasecmp(line, "BOOT2", 5) == 0) {
                        if (parse_ps2_serial_token(line, serial, sizeof serial)) break;
                    }
                    if (!eol) break;
                    line = eol + 1;
                    while (*line == '\r' || *line == '\n') line++;
                }
            }
        }
        if (!serial[0] && fallback_serial[0]) {
            snprintf(serial, sizeof serial, "%s", fallback_serial);
        }
        if (serial[0]) {
            if (serial_out && serial_cap > 0) snprintf(serial_out, serial_cap, "%s", serial);
            rc = serial_support_code(serial);
        }
    }

#ifdef PS2_ENABLE_CHD
    if (rd.chd) ps2_chd_close(rd.chd);
#endif
    return rc;
}

int ps2_android_probe_disc_path(const char *path,
                                char *serial_out, size_t serial_cap,
                                char *format_out, size_t format_cap,
                                uint64_t *size_out) {
    if (size_out) *size_out = 0;
    if (!path || !*path) return -1;
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    if (size_out) *size_out = (uint64_t)st.st_size;
    const char *base = strrchr(path, '/');
    int rc = ps2_android_probe_disc_fd(fd, base ? base + 1 : path,
                                       serial_out, serial_cap, format_out, format_cap);
    close(fd);
    return rc;
}

static int ends_with_ci(const char *s, const char *suf);

void ps2_android_scan_local_discs(void) {
    ps2_disc_entry found[PS2_LIBRARY_MAX_DISCS];
    int nf = 0;
    const char *ext = ps2_android_external_dir();
    DIR *d = opendir(ext);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL && nf < PS2_LIBRARY_MAX_DISCS) {
            if (e->d_name[0] == '.') continue;
            if (!ends_with_ci(e->d_name, ".iso") && !ends_with_ci(e->d_name, ".chd")) continue;
            char full[1200];
            snprintf(full, sizeof full, "%s/%s", ext, e->d_name);
            char serial[24] = "", fmt[8] = "";
            uint64_t fsz = 0;
            int rc = ps2_android_probe_disc_path(full, serial, sizeof serial, fmt, sizeof fmt, &fsz);
            if (rc == 1 || rc == 2) {
                int dup = 0;
                for (int i = 0; i < nf; i++) {
                    if (strcmp(found[i].title_id, serial) == 0) { dup = 1; break; }
                }
                if (!dup) {
                    ps2_disc_entry *en = &found[nf++];
                    memset(en, 0, sizeof *en);
                    snprintf(en->title_id, sizeof en->title_id, "%s", serial);
                    snprintf(en->display_name, sizeof en->display_name, "%s", e->d_name);
                    snprintf(en->local_path, sizeof en->local_path, "%s", full);
                    snprintf(en->format, sizeof en->format, "%s", fmt[0] ? fmt : "ISO");
                    region_from_serial(serial, en->region, sizeof en->region);
                    en->size_bytes = fsz;
                    en->supported = (rc == 1) ? 1 : 0;
                    en->is_local_path = 1;
                }
            }
        }
        closedir(d);
    }
    pthread_mutex_lock(&g_lib_lock);
    g_lib_local_count = nf;
    for (int i = 0; i < nf; i++) g_lib_local[i] = found[i];
    rebuild_merged_library_locked();
    pthread_mutex_unlock(&g_lib_lock);
}
#else
int ps2_android_probe_disc_fd(int fd, const char *display_name,
                              char *serial_out, size_t serial_cap,
                              char *format_out, size_t format_cap) {
    (void)fd; (void)display_name;
    if (serial_out && serial_cap > 0) serial_out[0] = 0;
    if (format_out && format_cap > 0) format_out[0] = 0;
    return -1;
}
int ps2_android_probe_disc_path(const char *path,
                                char *serial_out, size_t serial_cap,
                                char *format_out, size_t format_cap,
                                uint64_t *size_out) {
    (void)path;
    if (serial_out && serial_cap > 0) serial_out[0] = 0;
    if (format_out && format_cap > 0) format_out[0] = 0;
    if (size_out) *size_out = 0;
    return -1;
}
void ps2_android_scan_local_discs(void) {}
#endif

#ifdef __ANDROID__
static int path_exists(const char *p) {
    struct stat st;
    return p && *p && stat(p, &st) == 0;
}

static int file_exists(const char *p) {
    struct stat st;
    return p && *p && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static int dir_exists(const char *p) {
    struct stat st;
    return p && *p && stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int ends_with_ci(const char *s, const char *suf) {
    size_t ls = strlen(s), lf = strlen(suf);
    if (ls < lf) return 0;
    return strcasecmp(s + ls - lf, suf) == 0;
}

static void trim_trailing_slash(char *p) {
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') p[--n] = 0;
}
static void migrate_legacy_cache_file(const char *old_dir, const char *new_dir, const char *name) {
    char src[1200], dst[1200];
    snprintf(src, sizeof src, "%s/%s", old_dir, name);
    if (!file_exists(src)) return;
    snprintf(dst, sizeof dst, "%s/%s", new_dir, name);
    if (file_exists(dst)) {
        unlink(src);
        return;
    }
    if (rename(src, dst) == 0) {
        ps2_log("android: migrated cache file %s -> %s", src, dst);
    }
}
#endif

void ps2_android_init_paths(void) {
#ifdef __ANDROID__
    const char *intp = SDL_GetAndroidInternalStoragePath();
    const char *cachep = SDL_GetAndroidCachePath();
    const char *extp = SDL_GetAndroidExternalStoragePath();
    char buf[1200];

    if (intp && *intp) {
        snprintf(g_internal_dir, sizeof g_internal_dir, "%s", intp);
        trim_trailing_slash(g_internal_dir);
    } else {
        snprintf(g_internal_dir, sizeof g_internal_dir, ".");
    }

    if (cachep && *cachep) {
        snprintf(g_cache_dir, sizeof g_cache_dir, "%s", cachep);
        trim_trailing_slash(g_cache_dir);
    } else {
        snprintf(g_cache_dir, sizeof g_cache_dir, "%s", g_internal_dir);
    }

    if (extp && *extp) {
        snprintf(g_external_dir, sizeof g_external_dir, "%s", extp);
        trim_trailing_slash(g_external_dir);
    } else {
        snprintf(g_external_dir, sizeof g_external_dir, "%s", g_internal_dir);
    }

    ps2_mkdir_p(g_internal_dir);
    ps2_mkdir_p(g_cache_dir);
    ps2_mkdir_p(g_external_dir);

    if (strcmp(g_cache_dir, g_internal_dir) != 0) {
        static const char *const k_legacy_cache[] = {
            "ps2_image.bin",
            "ps2_image.meta",
            "ps2_elf_meta.bin",
            "ac5_arm64_cache.bin",
            "ac5_pipelines.cache",
        };
        for (size_t i = 0; i < sizeof(k_legacy_cache) / sizeof(k_legacy_cache[0]); i++) {
            migrate_legacy_cache_file(g_internal_dir, g_cache_dir, k_legacy_cache[i]);
        }
    }

    {
        char old_cfg[1200], new_cfg[1200];
        snprintf(old_cfg, sizeof old_cfg, "%s/ac5_settings.ini", g_internal_dir);
        snprintf(new_cfg, sizeof new_cfg, "%s/aeroee_settings.ini", g_internal_dir);
        if (file_exists(old_cfg) && !file_exists(new_cfg)) {
            if (rename(old_cfg, new_cfg) == 0) {
                ps2_log("android: migrated settings %s -> %s", old_cfg, new_cfg);
            }
        }
    }

    snprintf(buf, sizeof buf, "%s/saves", g_external_dir);
    ps2_mkdir_p(buf);
    setenv("PS2_SAVE_DIR", buf, 0);

    snprintf(buf, sizeof buf, "%s/save_backups", g_external_dir);
    setenv("PS2_SAVE_BACKUP_DIR", buf, 0);

    /* Migrate legacy {external}/saves/backups -> {external}/save_backups so
     * RecompSaveDoor only syncs active memory card files. */
    {
        char old_bdir[1100], new_bdir[1100];
        snprintf(old_bdir, sizeof old_bdir, "%s/saves/backups", g_external_dir);
        snprintf(new_bdir, sizeof new_bdir, "%s/save_backups", g_external_dir);
        DIR *bd = opendir(old_bdir);
        if (bd) {
            int moved = 0;
            struct dirent *de;
            while ((de = readdir(bd)) != NULL) {
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                ps2_mkdir_p(new_bdir);
                char src[1360], dst[1360];
                snprintf(src, sizeof src, "%s/%s", old_bdir, de->d_name);
                snprintf(dst, sizeof dst, "%s/%s", new_bdir, de->d_name);
                if (!file_exists(dst) && rename(src, dst) == 0) moved++;
            }
            closedir(bd);
            rmdir(old_bdir); /* removes legacy dir only if now empty */
            if (moved > 0) {
                ps2_log("android: migrated %d legacy save backup(s) -> %s", moved, new_bdir);
            }
        }
    }

    snprintf(buf, sizeof buf, "%s/mods", g_external_dir);
    ps2_mkdir_p(buf);
    setenv("PS2_MOD_DIR", buf, 0);

    snprintf(buf, sizeof buf, "%s/aeroee_settings.ini", g_internal_dir);
    setenv("PS2_SETTINGS_FILE", buf, 0);

    snprintf(buf, sizeof buf, "%s/ac5_pipelines", g_cache_dir);
    setenv("PS2_PIPELINE_CACHE", buf, 0);

    ps2_log("android: internal dir = %s", g_internal_dir);
    ps2_log("android: cache dir = %s", g_cache_dir);
    ps2_log("android: external dir = %s", g_external_dir);
#else
    snprintf(g_internal_dir, sizeof g_internal_dir, ".");
    snprintf(g_cache_dir, sizeof g_cache_dir, ".");
    snprintf(g_external_dir, sizeof g_external_dir, ".");
#endif
}

const char *ps2_android_internal_dir(void) {
    return g_internal_dir[0] ? g_internal_dir : ".";
}

const char *ps2_android_cache_dir(void) {
    return g_cache_dir[0] ? g_cache_dir : ps2_android_internal_dir();
}

const char *ps2_android_external_dir(void) {
    return g_external_dir[0] ? g_external_dir : ".";
}

int ps2_android_find_disc(char *out, size_t cap) {
#ifdef __ANDROID__
    char cand[1200];
    FILE *f;
    DIR *d;
    struct dirent *e;

    if (!out || cap == 0) return 0;
    out[0] = 0;

    /* 1. Saved path in <internal>/disc_path.txt */
    snprintf(cand, sizeof cand, "%s/disc_path.txt", ps2_android_internal_dir());
    f = fopen(cand, "r");
    if (f) {
        char saved[1024] = "";
        if (fgets(saved, sizeof saved, f)) {
            size_t len = strlen(saved);
            while (len > 0 && (saved[len - 1] == '\n' || saved[len - 1] == '\r' ||
                               saved[len - 1] == ' '  || saved[len - 1] == '\t'))
                saved[--len] = 0;
            if (path_exists(saved)) {
                snprintf(out, cap, "%s", saved);
                fclose(f);
                return 1;
            }
        }
        fclose(f);
    }

    /* 2. <external>/ac5.iso, AC5.iso, ac5.chd, or AC5.chd */
    snprintf(cand, sizeof cand, "%s/ac5.iso", ps2_android_external_dir());
    if (file_exists(cand)) { snprintf(out, cap, "%s", cand); return 1; }
    snprintf(cand, sizeof cand, "%s/AC5.iso", ps2_android_external_dir());
    if (file_exists(cand)) { snprintf(out, cap, "%s", cand); return 1; }
    snprintf(cand, sizeof cand, "%s/ac5.chd", ps2_android_external_dir());
    if (file_exists(cand)) { snprintf(out, cap, "%s", cand); return 1; }
    snprintf(cand, sizeof cand, "%s/AC5.chd", ps2_android_external_dir());
    if (file_exists(cand)) { snprintf(out, cap, "%s", cand); return 1; }

    /* 3. First *.iso / *.ISO / *.chd / *.CHD in <external> */
    d = opendir(ps2_android_external_dir());
    if (d) {
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') continue;
            if (!ends_with_ci(e->d_name, ".iso") && !ends_with_ci(e->d_name, ".chd")) continue;
            snprintf(cand, sizeof cand, "%s/%s", ps2_android_external_dir(), e->d_name);
            if (file_exists(cand)) {
                snprintf(out, cap, "%s", cand);
                closedir(d);
                return 1;
            }
        }
        closedir(d);
    }

    /* 4. <external>/disc directory with SYSTEM.CNF */
    snprintf(cand, sizeof cand, "%s/disc", ps2_android_external_dir());
    if (dir_exists(cand)) {
        char cnf1[1280], cnf2[1280];
        snprintf(cnf1, sizeof cnf1, "%s/SYSTEM.CNF", cand);
        snprintf(cnf2, sizeof cnf2, "%s/system.cnf", cand);
        if (file_exists(cnf1) || file_exists(cnf2)) {
            snprintf(out, cap, "%s", cand);
            return 1;
        }
    }
    return 0;
#else
    (void)out; (void)cap;
    return 0;
#endif
}

void ps2_android_save_disc_path(const char *path) {
#ifdef __ANDROID__
    char file[1200];
    FILE *f;
    if (!path || !*path) return;
    snprintf(file, sizeof file, "%s/disc_path.txt", ps2_android_internal_dir());
    f = fopen(file, "w");
    if (!f) return;
    fprintf(f, "%s\n", path);
    fclose(f);
#else
    (void)path;
#endif
}

int ps2_android_pthread_create(pthread_t *th, void *(*fn)(void *), void *arg) {
#ifdef __ANDROID__
    pthread_attr_t attr;
    int rc;
    if (pthread_attr_init(&attr) != 0)
        return pthread_create(th, NULL, fn, arg);
    pthread_attr_setstacksize(&attr, 8u * 1024u * 1024u);
    rc = pthread_create(th, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return rc;
#else
    return pthread_create(th, NULL, fn, arg);
#endif
}

void ps2_android_set_setup_phase(ps2_setup_phase phase, float progress,
                                 const char *msg, const char *detail) {
    pthread_mutex_lock(&g_setup_lock);
    g_setup_phase = phase;
    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;
    g_setup_progress = progress;
    if (msg) snprintf(g_setup_msg, sizeof g_setup_msg, "%s", msg);
    else g_setup_msg[0] = 0;
    if (detail) snprintf(g_setup_detail, sizeof g_setup_detail, "%s", detail);
    else g_setup_detail[0] = 0;
    __atomic_store_n(&g_waiting_for_disc,
                     phase != PS2_SETUP_READY ? 1 : 0, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_setup_lock);
}

void ps2_android_set_setup_state(int waiting_for_disc, const char *msg) {
    ps2_android_set_setup_phase(
        waiting_for_disc ? PS2_SETUP_IDLE : PS2_SETUP_READY,
        waiting_for_disc ? 0.0f : 1.0f,
        msg, NULL);
}

ps2_setup_phase ps2_android_setup_phase(void) {
    pthread_mutex_lock(&g_setup_lock);
    ps2_setup_phase p = g_setup_phase;
    pthread_mutex_unlock(&g_setup_lock);
    return p;
}

float ps2_android_setup_progress(void) {
    pthread_mutex_lock(&g_setup_lock);
    float p = g_setup_progress;
    pthread_mutex_unlock(&g_setup_lock);
    return p;
}

int ps2_android_waiting_for_disc(void) {
    return __atomic_load_n(&g_waiting_for_disc, __ATOMIC_ACQUIRE);
}

const char *ps2_android_setup_msg(void) {
    static __thread char tls_msg[512];
    pthread_mutex_lock(&g_setup_lock);
    snprintf(tls_msg, sizeof tls_msg, "%s", g_setup_msg);
    pthread_mutex_unlock(&g_setup_lock);
    return tls_msg;
}

const char *ps2_android_setup_detail(void) {
    static __thread char tls_detail[512];
    pthread_mutex_lock(&g_setup_lock);
    snprintf(tls_detail, sizeof tls_detail, "%s", g_setup_detail);
    pthread_mutex_unlock(&g_setup_lock);
    return tls_detail;
}

#ifdef __ANDROID__
JNIEXPORT void JNICALL
Java_com_aeroee_android_AeroActivity_nativeOnIsoPicked(
    JNIEnv *env, jclass cls, jint fd, jstring jname) {
    const char *utf = NULL;
    (void)cls;
    pthread_mutex_lock(&g_setup_lock);
    if (g_picked_iso_fd >= 0 && g_picked_iso_fd != (int)fd) {
        close(g_picked_iso_fd);
    }
    g_picked_iso_fd = (int)fd;
    if (jname) {
        utf = (*env)->GetStringUTFChars(env, jname, NULL);
    }
    snprintf(g_picked_iso_name, sizeof g_picked_iso_name, "%s",
             (utf && *utf) ? utf : "ac5.iso");
    if (utf) {
        (*env)->ReleaseStringUTFChars(env, jname, utf);
    }
    pthread_mutex_unlock(&g_setup_lock);
}

static jclass get_activity_class(JNIEnv **out_env, jobject *out_act) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject act = (jobject)SDL_GetAndroidActivity();
    if (!env || !act) return NULL;
    jclass cls = (*env)->GetObjectClass(env, act);
    if ((*env)->ExceptionCheck(env) || !cls) {
        (*env)->ExceptionClear(env);
        (*env)->DeleteLocalRef(env, act);
        return NULL;
    }
    *out_env = env;
    *out_act = act;
    return cls;
}

void ps2_android_open_iso_picker(void) {
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(env, cls, "openIsoPicker", "()V");
    if ((*env)->ExceptionCheck(env) || !mid) {
        (*env)->ExceptionClear(env);
    } else {
        (*env)->CallStaticVoidMethod(env, cls, mid);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}

JNIEXPORT void JNICALL
Java_com_aeroee_android_AeroActivity_nativeOnSavePicked(
    JNIEnv *env, jclass cls, jint fd, jstring jname) {
    const char *utf = NULL;
    char name[256];
    (void)cls;
    if (jname) {
        utf = (*env)->GetStringUTFChars(env, jname, NULL);
    }
    snprintf(name, sizeof name, "%s", (utf && *utf) ? utf : "save.ps2");
    if (utf) {
        (*env)->ReleaseStringUTFChars(env, jname, utf);
    }
    ps2_mc_import_inspect_fd((int)fd, name);
}

JNIEXPORT void JNICALL
Java_com_aeroee_android_AeroActivity_nativeOnSaveExportPicked(
    JNIEnv *env, jclass cls, jint fd, jstring jname) {
    const char *utf = NULL;
    char name[256];
    (void)cls;
    if (jname) {
        utf = (*env)->GetStringUTFChars(env, jname, NULL);
    }
    snprintf(name, sizeof name, "%s", (utf && *utf) ? utf : "save.psu");
    if (utf) {
        (*env)->ReleaseStringUTFChars(env, jname, utf);
    }
    ps2_mc_export_to_fd((int)fd, name);
}

void ps2_android_open_save_picker(void) {
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(env, cls, "openSavePicker", "()V");
    if ((*env)->ExceptionCheck(env) || !mid) {
        (*env)->ExceptionClear(env);
    } else {
        (*env)->CallStaticVoidMethod(env, cls, mid);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}

void ps2_android_open_save_exporter(const char *suggested_name) {
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(
        env, cls, "openSaveExporter", "(Ljava/lang/String;)V");
    if ((*env)->ExceptionCheck(env) || !mid) {
        (*env)->ExceptionClear(env);
    } else {
        jstring jnm = (*env)->NewStringUTF(
            env, (suggested_name && *suggested_name) ? suggested_name : "BASLUS-20851.psu");
        if (jnm) {
            (*env)->CallStaticVoidMethod(env, cls, mid, jnm);
            if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
            (*env)->DeleteLocalRef(env, jnm);
        }
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}

int ps2_android_open_saved_iso_fd(char *name_out, size_t cap) {
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    int fd = -1;
    if (!cls) return -1;
    jmethodID mid_fd = (*env)->GetStaticMethodID(env, cls, "openSavedIsoFd", "()I");
    if ((*env)->ExceptionCheck(env) || !mid_fd) {
        (*env)->ExceptionClear(env);
    } else {
        fd = (int)(*env)->CallStaticIntMethod(env, cls, mid_fd);
        if ((*env)->ExceptionCheck(env)) {
            (*env)->ExceptionClear(env);
            fd = -1;
        }
    }
    if (fd >= 0 && name_out && cap > 0) {
        snprintf(name_out, cap, "ac5.iso");
        jmethodID mid_nm = (*env)->GetStaticMethodID(
            env, cls, "getSavedIsoName", "()Ljava/lang/String;");
        if (!(*env)->ExceptionCheck(env) && mid_nm) {
            jstring jnm = (jstring)(*env)->CallStaticObjectMethod(env, cls, mid_nm);
            if (!(*env)->ExceptionCheck(env) && jnm) {
                const char *utf = (*env)->GetStringUTFChars(env, jnm, NULL);
                if (utf && *utf) snprintf(name_out, cap, "%s", utf);
                if (utf) (*env)->ReleaseStringUTFChars(env, jnm, utf);
                (*env)->DeleteLocalRef(env, jnm);
            } else {
                (*env)->ExceptionClear(env);
            }
        } else {
            (*env)->ExceptionClear(env);
        }
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
    return fd;
}

void ps2_android_clear_saved_iso(void) {
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(env, cls, "clearSavedIso", "()V");
    if ((*env)->ExceptionCheck(env) || !mid) {
        (*env)->ExceptionClear(env);
    } else {
        (*env)->CallStaticVoidMethod(env, cls, mid);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}

static jclass get_activity_class(JNIEnv **out_env, jobject *out_act);

static void copy_jstring(JNIEnv *env, jstring jstr, char *dst, size_t cap);

JNIEXPORT jstring JNICALL
Java_com_aeroee_android_AeroActivity_nativeProbeDiscFd(
    JNIEnv *env, jclass cls, jint fd, jstring jname) {
    char name[256], serial[24], fmt[8], out[64];
    (void)cls;
    copy_jstring(env, jname, name, sizeof name);
    int rc = ps2_android_probe_disc_fd((int)fd, name, serial, sizeof serial, fmt, sizeof fmt);
    if ((int)fd >= 0) close((int)fd);
    snprintf(out, sizeof out, "%d|%s|%s", rc, serial, fmt);
    return (*env)->NewStringUTF(env, out);
}

JNIEXPORT void JNICALL
Java_com_aeroee_android_AeroActivity_nativeOnLibraryUpdated(
    JNIEnv *env, jclass cls, jstring jjson, jboolean scanning, jstring jstatus) {
    (void)cls;
    const char *json_utf = jjson ? (*env)->GetStringUTFChars(env, jjson, NULL) : NULL;
    char status[256];
    copy_jstring(env, jstatus, status, sizeof status);

    pthread_mutex_lock(&g_lib_lock);
    if (json_utf) parse_library_json_locked(json_utf);
    g_lib_scanning = scanning ? 1 : 0;
    if (status[0]) snprintf(g_lib_status_msg, sizeof g_lib_status_msg, "%s", status);
    else if (!scanning) g_lib_status_msg[0] = 0;
    pthread_mutex_unlock(&g_lib_lock);

    if (json_utf) (*env)->ReleaseStringUTFChars(env, jjson, json_utf);
}

JNIEXPORT void JNICALL
Java_com_aeroee_android_AeroActivity_nativeSetBootIntent(
    JNIEnv *env, jclass cls, jboolean open_library, jstring jtitle_id, jstring jdisc_uri) {
    (void)cls;
    char tid[24], uri[1024];
    copy_jstring(env, jtitle_id, tid, sizeof tid);
    copy_jstring(env, jdisc_uri, uri, sizeof uri);
    pthread_mutex_lock(&g_lib_lock);
    g_boot_wants_library = open_library ? 1 : 0;
    snprintf(g_boot_target_title, sizeof g_boot_target_title, "%s", tid);
    snprintf(g_boot_disc_uri, sizeof g_boot_disc_uri, "%s", uri);
    pthread_mutex_unlock(&g_lib_lock);
    ps2_log("android: boot intent open_library=%d title_id=%s disc_uri=%s",
            open_library ? 1 : 0, tid[0] ? tid : "-", uri[0] ? "set" : "-");
}

void ps2_android_open_folder_picker(void) {
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(env, cls, "openFolderPicker", "()V");
    if ((*env)->ExceptionCheck(env) || !mid) {
        (*env)->ExceptionClear(env);
    } else {
        (*env)->CallStaticVoidMethod(env, cls, mid);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}

void ps2_android_rescan_folder(void) {
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(env, cls, "rescanSavedFolder", "()V");
    if ((*env)->ExceptionCheck(env) || !mid) {
        (*env)->ExceptionClear(env);
    } else {
        (*env)->CallStaticVoidMethod(env, cls, mid);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}

void ps2_android_library_remove(const char *title_id) {
    if (!title_id || !*title_id) return;
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (cls) {
        jmethodID mid = (*env)->GetStaticMethodID(
            env, cls, "removeLibraryDisc", "(Ljava/lang/String;)V");
        if (!(*env)->ExceptionCheck(env) && mid) {
            jstring jtid = (*env)->NewStringUTF(env, title_id);
            if (jtid) {
                (*env)->CallStaticVoidMethod(env, cls, mid, jtid);
                if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
                (*env)->DeleteLocalRef(env, jtid);
            }
        } else {
            (*env)->ExceptionClear(env);
        }
        (*env)->DeleteLocalRef(env, cls);
        (*env)->DeleteLocalRef(env, act);
    }
    pthread_mutex_lock(&g_lib_lock);
    int w = 0;
    for (int i = 0; i < g_lib_local_count; i++) {
        if (strcmp(g_lib_local[i].title_id, title_id) != 0)
            g_lib_local[w++] = g_lib_local[i];
    }
    g_lib_local_count = w;
    rebuild_merged_library_locked();
    pthread_mutex_unlock(&g_lib_lock);
}

int ps2_android_open_library_disc_fd(const char *title_id,
                                     char *name_out, size_t name_cap,
                                     char *local_path_out, size_t path_cap) {
    if (name_out && name_cap > 0) name_out[0] = 0;
    if (local_path_out && path_cap > 0) local_path_out[0] = 0;
    if (!title_id || !*title_id) return -1;

    int fd = -1;
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (cls) {
        jstring jtid = (*env)->NewStringUTF(env, title_id);
        if (jtid) {
            jmethodID mid_fd = (*env)->GetStaticMethodID(
                env, cls, "openLibraryDiscFd", "(Ljava/lang/String;)I");
            if (!(*env)->ExceptionCheck(env) && mid_fd) {
                fd = (int)(*env)->CallStaticIntMethod(env, cls, mid_fd, jtid);
                if ((*env)->ExceptionCheck(env)) {
                    (*env)->ExceptionClear(env);
                    fd = -1;
                }
            } else {
                (*env)->ExceptionClear(env);
            }
            if (fd >= 0 && name_out && name_cap > 0) {
                jmethodID mid_nm = (*env)->GetStaticMethodID(
                    env, cls, "getLibraryDiscName", "(Ljava/lang/String;)Ljava/lang/String;");
                if (!(*env)->ExceptionCheck(env) && mid_nm) {
                    jstring jnm = (jstring)(*env)->CallStaticObjectMethod(env, cls, mid_nm, jtid);
                    if (!(*env)->ExceptionCheck(env) && jnm) {
                        copy_jstring(env, jnm, name_out, name_cap);
                        (*env)->DeleteLocalRef(env, jnm);
                    } else {
                        (*env)->ExceptionClear(env);
                    }
                } else {
                    (*env)->ExceptionClear(env);
                }
            }
            (*env)->DeleteLocalRef(env, jtid);
        }
        (*env)->DeleteLocalRef(env, cls);
        (*env)->DeleteLocalRef(env, act);
    }

    if (fd >= 0) return fd;

    pthread_mutex_lock(&g_lib_lock);
    for (int i = 0; i < g_lib_merged_count; i++) {
        if (strcmp(g_lib_merged[i].title_id, title_id) == 0 &&
            g_lib_merged[i].is_local_path && g_lib_merged[i].local_path[0]) {
            if (local_path_out && path_cap > 0)
                snprintf(local_path_out, path_cap, "%s", g_lib_merged[i].local_path);
            if (name_out && name_cap > 0)
                snprintf(name_out, name_cap, "%s", g_lib_merged[i].display_name);
            break;
        }
    }
    pthread_mutex_unlock(&g_lib_lock);
    return -1;
}

void ps2_android_library_mark_verified(const char *title_id, const char *sha256_hex) {
    if (!title_id || !*title_id || !sha256_hex || !*sha256_hex) return;
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(
        env, cls, "markDiscVerified", "(Ljava/lang/String;Ljava/lang/String;)V");
    if (!(*env)->ExceptionCheck(env) && mid) {
        jstring jtid = (*env)->NewStringUTF(env, title_id);
        jstring jsha = (*env)->NewStringUTF(env, sha256_hex);
        if (jtid && jsha) {
            (*env)->CallStaticVoidMethod(env, cls, mid, jtid, jsha);
            if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        }
        if (jtid) (*env)->DeleteLocalRef(env, jtid);
        if (jsha) (*env)->DeleteLocalRef(env, jsha);
    } else {
        (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}

int ps2_android_open_direct_boot_uri_fd(char *name_out, size_t cap) {
    char uri[1024];
    if (name_out && cap > 0) name_out[0] = 0;
    pthread_mutex_lock(&g_lib_lock);
    snprintf(uri, sizeof uri, "%s", g_boot_disc_uri);
    g_boot_disc_uri[0] = 0;
    pthread_mutex_unlock(&g_lib_lock);
    if (!uri[0]) return -1;

    int fd = -1;
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return -1;
    jmethodID mid = (*env)->GetStaticMethodID(
        env, cls, "openDirectUriFd", "(Ljava/lang/String;)I");
    if (!(*env)->ExceptionCheck(env) && mid) {
        jstring juri = (*env)->NewStringUTF(env, uri);
        if (juri) {
            fd = (int)(*env)->CallStaticIntMethod(env, cls, mid, juri);
            if ((*env)->ExceptionCheck(env)) {
                (*env)->ExceptionClear(env);
                fd = -1;
            }
            (*env)->DeleteLocalRef(env, juri);
        }
    } else {
        (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
    if (fd >= 0 && name_out && cap > 0) snprintf(name_out, cap, "disc.iso");
    return fd;
}

static void invoke_relaunch_app(int open_library, const char *title_id) {
    if (ps2_settings_save_pending()) ps2_settings_save();
    ps2_memcard_flush_all();
#ifdef PS2_CLEANROOM
    ps2_arm64_jit_save_cache();
#endif
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(
        env, cls, "relaunchApp", "(ZLjava/lang/String;)V");
    if (!(*env)->ExceptionCheck(env) && mid) {
        jstring jtid = (*env)->NewStringUTF(env, title_id ? title_id : "");
        if (jtid) {
            (*env)->CallStaticVoidMethod(env, cls, mid, open_library ? JNI_TRUE : JNI_FALSE, jtid);
            if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
            (*env)->DeleteLocalRef(env, jtid);
        }
    } else {
        (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}

void ps2_android_switch_to_library(void) {
    invoke_relaunch_app(1, "");
}

void ps2_android_switch_to_title(const char *title_id) {
    invoke_relaunch_app(0, title_id ? title_id : "");
}

int ps2_android_take_picked_iso_fd(char *name_out, size_t cap) {
    pthread_mutex_lock(&g_setup_lock);
    int fd = g_picked_iso_fd;
    g_picked_iso_fd = -1;
    if (fd >= 0 && name_out && cap > 0) {
        snprintf(name_out, cap, "%s", g_picked_iso_name);
    }
    pthread_mutex_unlock(&g_setup_lock);
    return fd;
}
#else
void ps2_android_open_iso_picker(void) {}
void ps2_android_open_folder_picker(void) {}
void ps2_android_rescan_folder(void) {}
void ps2_android_library_remove(const char *title_id) { (void)title_id; }
int ps2_android_open_library_disc_fd(const char *title_id,
                                     char *name_out, size_t name_cap,
                                     char *local_path_out, size_t path_cap) {
    (void)title_id;
    if (name_out && name_cap > 0) name_out[0] = 0;
    if (local_path_out && path_cap > 0) local_path_out[0] = 0;
    return -1;
}
void ps2_android_library_mark_verified(const char *title_id, const char *sha256_hex) {
    (void)title_id; (void)sha256_hex;
}
int ps2_android_open_direct_boot_uri_fd(char *name_out, size_t cap) {
    if (name_out && cap > 0) name_out[0] = 0;
    return -1;
}
void ps2_android_switch_to_library(void) {}
void ps2_android_switch_to_title(const char *title_id) { (void)title_id; }
void ps2_android_open_save_picker(void) {}
void ps2_android_open_save_exporter(const char *suggested_name) { (void)suggested_name; }
int ps2_android_open_saved_iso_fd(char *name_out, size_t cap) {
    if (name_out && cap > 0) name_out[0] = 0;
    return -1;
}
void ps2_android_clear_saved_iso(void) {}
int ps2_android_take_picked_iso_fd(char *name_out, size_t cap) {
    if (name_out && cap > 0) name_out[0] = 0;
    return -1;
}
#endif

int ps2_android_library_count(void) {
    pthread_mutex_lock(&g_lib_lock);
    int n = g_lib_merged_count;
    pthread_mutex_unlock(&g_lib_lock);
    return n;
}

int ps2_android_library_get_entries(ps2_disc_entry *out, int max_entries) {
    if (!out || max_entries <= 0) return 0;
    pthread_mutex_lock(&g_lib_lock);
    int n = g_lib_merged_count < max_entries ? g_lib_merged_count : max_entries;
    for (int i = 0; i < n; i++) out[i] = g_lib_merged[i];
    pthread_mutex_unlock(&g_lib_lock);
    return n;
}

int ps2_android_library_scanning(void) {
    pthread_mutex_lock(&g_lib_lock);
    int s = g_lib_scanning;
    pthread_mutex_unlock(&g_lib_lock);
    return s;
}

const char *ps2_android_library_status_msg(void) {
    static __thread char tls_lib_msg[256];
    pthread_mutex_lock(&g_lib_lock);
    snprintf(tls_lib_msg, sizeof tls_lib_msg, "%s", g_lib_status_msg);
    pthread_mutex_unlock(&g_lib_lock);
    return tls_lib_msg;
}

void ps2_android_library_request_boot(const char *title_id) {
    if (!title_id || !*title_id) return;
    pthread_mutex_lock(&g_lib_lock);
    snprintf(g_lib_boot_title, sizeof g_lib_boot_title, "%s", title_id);
    g_lib_boot_req = 1;
    pthread_mutex_unlock(&g_lib_lock);
}

int ps2_android_take_boot_request(char *title_id_out, size_t cap) {
    pthread_mutex_lock(&g_lib_lock);
    int req = g_lib_boot_req;
    if (req) {
        g_lib_boot_req = 0;
        if (title_id_out && cap > 0) snprintf(title_id_out, cap, "%s", g_lib_boot_title);
    }
    pthread_mutex_unlock(&g_lib_lock);
    return req;
}

int ps2_android_boot_wants_library(void) {
    pthread_mutex_lock(&g_lib_lock);
    int w = g_boot_wants_library;
    pthread_mutex_unlock(&g_lib_lock);
    return w;
}

int ps2_android_boot_target_title(char *out, size_t cap) {
    if (out && cap > 0) out[0] = 0;
    pthread_mutex_lock(&g_lib_lock);
    int has = g_boot_target_title[0] ? 1 : 0;
    if (has && out && cap > 0) snprintf(out, cap, "%s", g_boot_target_title);
    pthread_mutex_unlock(&g_lib_lock);
    return has;
}

void ps2_android_get_active_or_pending_serial(char *out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = 0;
#ifdef PS2_CLEANROOM
    const ps2_title_profile_t *prof = ps2_title_get_active();
    if (prof && prof->serial && prof->serial[0]) {
        snprintf(out, cap, "%s", prof->serial);
        return;
    }
#endif
    pthread_mutex_lock(&g_lib_lock);
    if (g_lib_boot_title[0]) {
        snprintf(out, cap, "%s", g_lib_boot_title);
    } else if (g_boot_target_title[0]) {
        snprintf(out, cap, "%s", g_boot_target_title);
    }
    pthread_mutex_unlock(&g_lib_lock);
}

void ps2_android_clear_pending_boot_title(void) {
    pthread_mutex_lock(&g_lib_lock);
    g_lib_boot_title[0] = 0;
    pthread_mutex_unlock(&g_lib_lock);
}

uint32_t ps2_android_active_title_caps(void) {
#ifdef PS2_CLEANROOM
    const ps2_title_profile_t *prof = ps2_title_get_active();
    return prof ? prof->caps : 0u;
#else
    return 0x7Fu;
#endif
}

int ps2_android_has_title_cap(uint32_t cap_mask) {
    return (ps2_android_active_title_caps() & cap_mask) == cap_mask ? 1 : 0;
}

void ps2_android_request_rescan(void) {
    atomic_store(&g_rescan_req, 1);
}

int ps2_android_take_rescan(void) {
    return atomic_exchange(&g_rescan_req, 0);
}

void ps2_android_set_safe_insets(int left, int top, int right, int bottom) {
    atomic_store(&g_safe_insets[0], left > 0 ? left : 0);
    atomic_store(&g_safe_insets[1], top > 0 ? top : 0);
    atomic_store(&g_safe_insets[2], right > 0 ? right : 0);
    atomic_store(&g_safe_insets[3], bottom > 0 ? bottom : 0);
}

void ps2_android_get_safe_insets(int *left, int *top, int *right, int *bottom) {
    if (left)   *left   = atomic_load(&g_safe_insets[0]);
    if (top)    *top    = atomic_load(&g_safe_insets[1]);
    if (right)  *right  = atomic_load(&g_safe_insets[2]);
    if (bottom) *bottom = atomic_load(&g_safe_insets[3]);
}

void ps2_android_set_display_rotation(int rotation) {
    atomic_store_explicit(&g_display_rotation, rotation & 3, memory_order_relaxed);
}

int ps2_android_get_display_rotation(void) {
    return atomic_load_explicit(&g_display_rotation, memory_order_relaxed);
}

#ifdef __ANDROID__
JNIEXPORT void JNICALL
Java_com_aeroee_android_AeroActivity_nativeSetDisplayRotation(
    JNIEnv *env, jclass cls, jint rotation) {
    (void)env;
    (void)cls;
    ps2_android_set_display_rotation((int)rotation);
}
#endif

#ifdef __ANDROID__
static void copy_jstring(JNIEnv *env, jstring jstr, char *dst, size_t cap) {
    if (!dst || cap == 0) return;
    dst[0] = 0;
    if (!jstr) return;
    const char *utf = (*env)->GetStringUTFChars(env, jstr, NULL);
    if (utf) {
        snprintf(dst, cap, "%s", utf);
        (*env)->ReleaseStringUTFChars(env, jstr, utf);
    }
}

JNIEXPORT void JNICALL
Java_com_aeroee_android_AeroActivity_nativeSetUpdateInfo(
    JNIEnv *env, jclass cls, jint status, jstring jver, jstring jtag, jstring jurl) {
    char ver[64], tag[64], url[256];
    int st = (int)status;
    (void)cls;
    if (st < PS2_UPDATE_IDLE || st > PS2_UPDATE_ERROR)
        st = PS2_UPDATE_IDLE;
    copy_jstring(env, jver, ver, sizeof ver);
    copy_jstring(env, jtag, tag, sizeof tag);
    copy_jstring(env, jurl, url, sizeof url);

    pthread_mutex_lock(&g_update_lock);
    if (ver[0])
        snprintf(g_update_info.current_version, sizeof g_update_info.current_version, "%s", ver);
    if (st == PS2_UPDATE_AVAILABLE && strcmp(g_update_info.latest_tag, tag) != 0)
        g_update_info.dismissed = 0;
    g_update_info.status = (ps2_update_status)st;
    snprintf(g_update_info.latest_tag, sizeof g_update_info.latest_tag, "%s", tag);
    snprintf(g_update_info.release_url, sizeof g_update_info.release_url, "%s", url);
    pthread_mutex_unlock(&g_update_lock);

    ps2_log("update: status=%d current=%s latest=%s", st,
            ver[0] ? ver : "-", tag[0] ? tag : "-");
}

void ps2_android_init_update_version(void) {
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(
        env, cls, "getAppVersionName", "()Ljava/lang/String;");
    if ((*env)->ExceptionCheck(env) || !mid) {
        (*env)->ExceptionClear(env);
    } else {
        jstring jver = (jstring)(*env)->CallStaticObjectMethod(env, cls, mid);
        if (!(*env)->ExceptionCheck(env) && jver) {
            char ver[64];
            copy_jstring(env, jver, ver, sizeof ver);
            (*env)->DeleteLocalRef(env, jver);
            if (ver[0]) {
                pthread_mutex_lock(&g_update_lock);
                snprintf(g_update_info.current_version,
                         sizeof g_update_info.current_version, "%s", ver);
                pthread_mutex_unlock(&g_update_lock);
            }
        } else {
            (*env)->ExceptionClear(env);
        }
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}

int ps2_android_is_recomp_launcher(void) {
    const char *v = getenv("RECOMPLAUNCHER");
    return (v && strcmp(v, "1") == 0) ? 1 : 0;
}

void ps2_android_check_updates(int force) {
    if (ps2_android_is_recomp_launcher()) return;
    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(env, cls, "checkForUpdates", "(Z)V");
    if ((*env)->ExceptionCheck(env) || !mid) {
        (*env)->ExceptionClear(env);
    } else {
        (*env)->CallStaticVoidMethod(env, cls, mid, force ? JNI_TRUE : JNI_FALSE);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}

void ps2_android_open_update_url(void) {
    if (ps2_android_is_recomp_launcher()) return;
    char url[256];
    pthread_mutex_lock(&g_update_lock);
    snprintf(url, sizeof url, "%s", g_update_info.release_url);
    pthread_mutex_unlock(&g_update_lock);

    JNIEnv *env = NULL;
    jobject act = NULL;
    jclass cls = get_activity_class(&env, &act);
    if (!cls) return;
    jmethodID mid = (*env)->GetStaticMethodID(
        env, cls, "openUpdateUrl", "(Ljava/lang/String;)V");
    if ((*env)->ExceptionCheck(env) || !mid) {
        (*env)->ExceptionClear(env);
    } else {
        jstring jurl = (*env)->NewStringUTF(env, url);
        if (jurl) {
            (*env)->CallStaticVoidMethod(env, cls, mid, jurl);
            if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
            (*env)->DeleteLocalRef(env, jurl);
        }
    }
    (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, act);
}
#else
int ps2_android_is_recomp_launcher(void) {
    const char *v = getenv("RECOMPLAUNCHER");
    return (v && strcmp(v, "1") == 0) ? 1 : 0;
}
void ps2_android_init_update_version(void) {}
void ps2_android_check_updates(int force) { (void)force; }
void ps2_android_open_update_url(void) {}
#endif

void ps2_android_dismiss_update_banner(void) {
    pthread_mutex_lock(&g_update_lock);
    g_update_info.dismissed = 1;
    pthread_mutex_unlock(&g_update_lock);
}

void ps2_android_get_update_info(ps2_update_info *out) {
    if (!out) return;
    pthread_mutex_lock(&g_update_lock);
    *out = g_update_info;
    pthread_mutex_unlock(&g_update_lock);
}

int ps2_android_update_available(void) {
    if (ps2_android_is_recomp_launcher()) return 0;
    pthread_mutex_lock(&g_update_lock);
    int avail = (g_update_info.status == PS2_UPDATE_AVAILABLE && !g_update_info.dismissed) ? 1 : 0;
    pthread_mutex_unlock(&g_update_lock);
    return avail;
}

#ifdef __ANDROID__
typedef struct APerformanceHintManager APerformanceHintManager;
typedef struct APerformanceHintSession APerformanceHintSession;

typedef APerformanceHintManager *(*adpf_get_manager_fn)(void);
typedef APerformanceHintSession *(*adpf_create_session_fn)(
    APerformanceHintManager *, const int32_t *, size_t, int64_t);
typedef int (*adpf_report_actual_fn)(APerformanceHintSession *, int64_t);
typedef int (*adpf_set_threads_fn)(APerformanceHintSession *, const int32_t *, size_t);
typedef void (*adpf_close_session_fn)(APerformanceHintSession *);

static pthread_mutex_t g_adpf_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_adpf_probed;
static int g_adpf_supported;
static atomic_int g_adpf_paused;
static atomic_int g_adpf_enabled = 1;
static int32_t g_adpf_tids[3];
static int64_t g_adpf_target_ns = 13333333LL;
static _Atomic int64_t g_adpf_last_ns = 0;
static _Atomic int64_t g_adpf_last_gfxq_ns = 0;
static _Atomic int64_t g_adpf_last_gfxq_mono_ns = 0;
static _Atomic int64_t g_adpf_last_ee_ns = 0;
static _Atomic int64_t g_adpf_last_ee_mono_ns = 0;
static _Atomic int64_t g_adpf_last_report_mono_ns = 0;
static APerformanceHintManager *g_adpf_mgr;
static APerformanceHintSession *g_adpf_session;
static adpf_create_session_fn g_adpf_create;
static adpf_report_actual_fn g_adpf_report;
static adpf_set_threads_fn g_adpf_set_threads;
static adpf_close_session_fn g_adpf_close;

static int64_t adpf_mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static void adpf_probe_locked(void) {
    if (g_adpf_probed) return;
    g_adpf_probed = 1;
    {
        char soc_mfr[PROP_VALUE_MAX] = { 0 };
        char hw[PROP_VALUE_MAX] = { 0 };
        __system_property_get("ro.soc.manufacturer", soc_mfr);
        __system_property_get("ro.hardware", hw);
        if (strncasecmp(soc_mfr, "mediatek", 8) == 0
            || (hw[0] && hw[1]
                && (hw[0] == 'm' || hw[0] == 'M')
                && (hw[1] == 't' || hw[1] == 'T'))) {
            ps2_log("adpf: disabled on MediaTek PowerHAL (%s/%s) to prevent sticky uclamp.max throttling",
                    soc_mfr, hw);
            g_adpf_supported = 0;
            return;
        }
    }
    void *lib = NULL;
    adpf_get_manager_fn fn_get_mgr = (adpf_get_manager_fn)dlsym(RTLD_DEFAULT, "APerformanceHint_getManager");
    if (!fn_get_mgr) {
        lib = dlopen("libandroid.so", RTLD_LAZY | RTLD_LOCAL);
        if (lib) fn_get_mgr = (adpf_get_manager_fn)dlsym(lib, "APerformanceHint_getManager");
    }
    void *sym_src = lib ? lib : RTLD_DEFAULT;
    g_adpf_create = (adpf_create_session_fn)dlsym(sym_src, "APerformanceHint_createSession");
    g_adpf_report = (adpf_report_actual_fn)dlsym(sym_src, "APerformanceHint_reportActualWorkDuration");
    g_adpf_set_threads = (adpf_set_threads_fn)dlsym(sym_src, "APerformanceHint_setThreads");
    g_adpf_close = (adpf_close_session_fn)dlsym(sym_src, "APerformanceHint_closeSession");
    if (!fn_get_mgr || !g_adpf_create || !g_adpf_report || !g_adpf_close) {
        ps2_log("adpf: unavailable on this API level (missing symbols)");
        return;
    }
    g_adpf_mgr = fn_get_mgr();
    if (!g_adpf_mgr) {
        ps2_log("adpf: unavailable (APerformanceHint_getManager returned NULL)");
        return;
    }
    g_adpf_supported = 1;
}

static void adpf_open_session_locked(void) {
    if (g_adpf_session || !g_adpf_supported || !g_adpf_mgr) return;
    int32_t list[3];
    size_t n = 0;
    for (int i = 0; i < 3; i++) {
        if (g_adpf_tids[i] > 0) list[n++] = g_adpf_tids[i];
    }
    if (n == 0) return;
    g_adpf_session = g_adpf_create(g_adpf_mgr, list, n, g_adpf_target_ns);
}

static int g_topo_probed;
static int g_topo_ok;
static cpu_set_t g_ee_mask;
static cpu_set_t g_gfx_mask;
static cpu_set_t g_render_mask;
static cpu_set_t g_io_mask;
static unsigned long long g_ee_bits;
static unsigned long long g_gfx_bits;
static unsigned long long g_render_bits;
static unsigned long long g_io_bits;
static atomic_uint g_perf_repin_epoch = 1u;
static atomic_int  g_perf_focused = 1;
static atomic_uint g_perf_repin_log_count = 0u;

void ps2_android_perf_set_focused(int focused) {
    atomic_store_explicit(&g_perf_focused, focused ? 1 : 0, memory_order_release);
}

int ps2_android_perf_is_focused(void) {
    return atomic_load_explicit(&g_perf_focused, memory_order_acquire);
}

void ps2_android_perf_request_repin(void) {
    atomic_fetch_add_explicit(&g_perf_repin_epoch, 1u, memory_order_release);
}

void ps2_android_perf_check_affinity(int slot, uint32_t *seen_epoch, int force_check) {
    if (!g_topo_ok) return;
    if (!atomic_load_explicit(&g_perf_focused, memory_order_acquire)) return;
    if (ps2_kernel_is_paused()) return;
    uint32_t ep = atomic_load_explicit(&g_perf_repin_epoch, memory_order_acquire);
    if (!force_check && seen_epoch && *seen_epoch == ep) return;
    const cpu_set_t *want = (slot == PS2_ADPF_THREAD_EE)     ? &g_ee_mask
                          : (slot == PS2_ADPF_THREAD_BG_IO)  ? &g_io_mask
                          : (slot == PS2_ADPF_THREAD_RENDER) ? &g_render_mask
                                                             : &g_gfx_mask;
    unsigned long long want_bits = (slot == PS2_ADPF_THREAD_EE)     ? g_ee_bits
                                 : (slot == PS2_ADPF_THREAD_BG_IO)  ? g_io_bits
                                 : (slot == PS2_ADPF_THREAD_RENDER) ? g_render_bits
                                                                    : g_gfx_bits;
    if (want_bits == 0ull) return;
    cpu_set_t cur;
    CPU_ZERO(&cur);
    if (sched_getaffinity(0, sizeof(cur), &cur) != 0) return;
    if (CPU_EQUAL(&cur, want)) {
        if (seen_epoch) *seen_epoch = ep;
        return;
    }
    if (sched_setaffinity(0, sizeof(*want), want) == 0) {
        if (seen_epoch) *seen_epoch = ep;
        unsigned int n = atomic_fetch_add_explicit(&g_perf_repin_log_count, 1u, memory_order_relaxed);
        if (n < 32u) {
            ps2_log("perf: restored affinity slot=%d (tid=%d) -> mask=0x%llx",
                    slot, (int)syscall(SYS_gettid), want_bits);
        }
    }
}

static u32 read_cpu_max_freq_khz(int cpu) {
    char path[128];
    char buf[64];
    const char *names[2] = { "cpuinfo_max_freq", "scaling_max_freq" };
    for (int k = 0; k < 2; k++) {
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/%s", cpu, names[k]);
        FILE *fp = fopen(path, "r");
        if (!fp) continue;
        if (fgets(buf, sizeof buf, fp)) {
            unsigned long v = strtoul(buf, NULL, 10);
            fclose(fp);
            if (v > 0ul) return (u32)v;
        } else {
            fclose(fp);
        }
    }
    return 0u;
}

static void android_probe_cpu_topology_locked(void) {
    if (g_topo_probed) return;
    g_topo_probed = 1;
    g_topo_ok = 0;
    CPU_ZERO(&g_ee_mask);
    CPU_ZERO(&g_gfx_mask);
    CPU_ZERO(&g_render_mask);
    CPU_ZERO(&g_io_mask);
    g_ee_bits = 0ull;
    g_gfx_bits = 0ull;
    g_render_bits = 0ull;
    g_io_bits = 0ull;

    cpu_set_t allowed;
    CPU_ZERO(&allowed);
    if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0) {
        ps2_log("perf: sched_getaffinity failed, skipping affinity");
        return;
    }

    u32 freqs[64];
    memset(freqs, 0, sizeof freqs);
    int allowed_n = 0;
    u32 min_f = 0xFFFFFFFFu, max_f = 0u;
    for (int c = 0; c < 64; c++) {
        if (!CPU_ISSET(c, &allowed)) continue;
        allowed_n++;
        u32 f = read_cpu_max_freq_khz(c);
        freqs[c] = f;
        if (f > 0u) {
            if (f < min_f) min_f = f;
            if (f > max_f) max_f = f;
        }
    }

    if (allowed_n < 4 || max_f == 0u || max_f <= min_f) {
        ps2_log("perf: cpu topology homogeneous/unreadable (allowed=%d min=%u max=%u kHz), skipping affinity",
                allowed_n, min_f == 0xFFFFFFFFu ? 0u : min_f, max_f);
        return;
    }

    cpu_set_t prime_set, big_set;
    CPU_ZERO(&prime_set);
    CPU_ZERO(&big_set);
    unsigned long long prime_bits = 0ull, big_bits = 0ull;
    int little_n = 0, big_n = 0, prime_n = 0;
    int top_prime = -1;
    for (int c = 0; c < 64; c++) {
        if (!CPU_ISSET(c, &allowed) || freqs[c] == 0u) continue;
        if (freqs[c] == max_f) {
            CPU_SET(c, &prime_set);
            prime_bits |= (1ull << c);
            prime_n++;
            top_prime = c;
        } else if (freqs[c] > min_f) {
            CPU_SET(c, &big_set);
            big_bits |= (1ull << c);
            big_n++;
        } else {
            little_n++;
        }
    }

    ps2_log("perf: cpu topology allowed=%d (little=%d big=%d prime=%d, min=%u max=%u kHz)",
            allowed_n, little_n, big_n, prime_n, min_f, max_f);

    if (prime_n >= 1 && big_n >= 1) {
        /* 3-tier SoC (e.g., 1+4+3 or 1+3+4): Prime -> EE, Big -> GFXQ/Render. */
        g_ee_mask = prime_set;
        g_ee_bits = prime_bits;
        g_gfx_mask = big_set;
        g_gfx_bits = big_bits;
        g_render_mask = big_set;
        g_render_bits = big_bits;
        g_topo_ok = 1;
    } else if (big_n == 0 && prime_n >= 2 && top_prime >= 0) {
        /* 2-tier SoC with >= 2 top Big cores (e.g., 2xA76 + 6xA55 Helio G99 / SD 6xx,
         * or 4xBig + 4xLITTLE): NEVER trap gfxq/render on LITTLE cores.
         * Dedicate top_prime to EE, remaining Big core(s) to GFXQ, and let Render
         * share Big cores on 2-Big SoCs (or remaining Big cores on >=3-Big SoCs). */
        CPU_SET(top_prime, &g_ee_mask);
        g_ee_bits = (1ull << top_prime);
        g_gfx_mask = prime_set;
        CPU_CLR(top_prime, &g_gfx_mask);
        g_gfx_bits = prime_bits & ~(1ull << top_prime);
        if (prime_n == 2) {
            g_render_mask = prime_set;
            g_render_bits = prime_bits;
        } else {
            g_render_mask = g_gfx_mask;
            g_render_bits = g_gfx_bits;
        }
        if (little_n > 0) {
            for (int c = 0; c < 64; c++) {
                if (CPU_ISSET(c, &allowed) && !CPU_ISSET(c, &prime_set)) {
                    CPU_SET(c, &g_io_mask);
                    g_io_bits |= (1ull << c);
                }
            }
        }
        g_topo_ok = 1;
    } else if (big_n == 0 && prime_n == 1 && little_n >= 1) {
        /* 2-tier cpuset with 1 top core (e.g., Android-filtered 1 Prime + 3..4 Big). */
        cpu_set_t other_set;
        unsigned long long other_bits = 0ull;
        CPU_ZERO(&other_set);
        for (int c = 0; c < 64; c++) {
            if (!CPU_ISSET(c, &allowed) || freqs[c] == 0u || freqs[c] == max_f) continue;
            CPU_SET(c, &other_set);
            other_bits |= (1ull << c);
        }
        g_ee_mask = prime_set;
        g_ee_bits = prime_bits;
        g_gfx_mask = other_set;
        g_gfx_bits = other_bits;
        g_render_mask = other_set;
        g_render_bits = other_bits;
        g_topo_ok = 1;
    }
    if (g_topo_ok) {
        if (g_io_bits == 0ull) {
            for (int c = 0; c < 64; c++) {
                if (CPU_ISSET(c, &allowed) && !CPU_ISSET(c, &g_ee_mask)) {
                    CPU_SET(c, &g_io_mask);
                    g_io_bits |= (1ull << c);
                }
            }
        }
        if (g_io_bits == 0ull) {
            g_io_mask = allowed;
            for (int c = 0; c < 64; c++)
                if (CPU_ISSET(c, &allowed)) g_io_bits |= (1ull << c);
        }
        ps2_log("perf: affinity masks ee=0x%llx gfxq=0x%llx render=0x%llx io=0x%llx",
                g_ee_bits, g_gfx_bits, g_render_bits, g_io_bits);
    }
}

void ps2_android_perf_pin_background_io(void) {
    setpriority(PRIO_PROCESS, 0, 2);
    int topo_ok = 0;
    cpu_set_t io_mask;
    unsigned long long io_bits = 0ull;
    pthread_mutex_lock(&g_adpf_lock);
    android_probe_cpu_topology_locked();
    topo_ok = g_topo_ok;
    io_mask = g_io_mask;
    io_bits = g_io_bits;
    pthread_mutex_unlock(&g_adpf_lock);
    if (topo_ok && io_bits != 0ull) {
        int rc = sched_setaffinity(0, sizeof(io_mask), &io_mask);
        ps2_log("perf: pinned bg-io (tid=%d) -> mask=0x%llx (rc=%d)",
                (int)syscall(SYS_gettid), io_bits, rc);
    }
}

static void android_pin_perf_thread_locked(int slot, int32_t tid) {
    int prc = -1;
    const char *name = "unknown";
    if (slot == PS2_ADPF_THREAD_EE)          name = "ee";
    else if (slot == PS2_ADPF_THREAD_GFXQ)   name = "gfxq";
    else if (slot == PS2_ADPF_THREAD_RENDER) name = "render";
    if (slot == PS2_ADPF_THREAD_EE || slot == PS2_ADPF_THREAD_GFXQ
        || slot == PS2_ADPF_THREAD_RENDER) {
        prc = setpriority(PRIO_PROCESS, 0, -4);
    }
    android_probe_cpu_topology_locked();
    if (!g_topo_ok) {
        if (prc >= 0 || slot == PS2_ADPF_THREAD_EE || slot == PS2_ADPF_THREAD_GFXQ
            || slot == PS2_ADPF_THREAD_RENDER) {
            ps2_log("perf: setpriority %s (tid=%d) -> nice=-4 (rc=%d)",
                    name, (int)tid, prc);
        }
        return;
    }
    const cpu_set_t *mask = NULL;
    unsigned long long bits = 0ull;
    if (slot == PS2_ADPF_THREAD_EE) {
        mask = &g_ee_mask;
        bits = g_ee_bits;
    } else if (slot == PS2_ADPF_THREAD_GFXQ) {
        mask = &g_gfx_mask;
        bits = g_gfx_bits;
    } else if (slot == PS2_ADPF_THREAD_RENDER) {
        mask = &g_render_mask;
        bits = g_render_bits;
    }
    if (!mask || bits == 0ull) return;
    int rc = sched_setaffinity(0, sizeof(*mask), mask);
    ps2_log("perf: pinned %s (tid=%d) -> mask=0x%llx (rc=%d, nice_rc=%d)",
            name, (int)tid, bits, rc, prc);
}

void ps2_android_adpf_register_tid(int slot) {
    if (slot < 0 || slot > 2) return;
    int32_t tid = (int32_t)syscall(SYS_gettid);
    if (tid <= 0) return;

    pthread_mutex_lock(&g_adpf_lock);
    adpf_probe_locked();
    if (g_adpf_tids[slot] == tid) {
        pthread_mutex_unlock(&g_adpf_lock);
        return;
    }
    g_adpf_tids[slot] = tid;
    android_pin_perf_thread_locked(slot, tid);
    if (!g_adpf_supported || !g_adpf_mgr) {
        pthread_mutex_unlock(&g_adpf_lock);
        return;
    }
    if (!atomic_load_explicit(&g_adpf_enabled, memory_order_relaxed)) {
        pthread_mutex_unlock(&g_adpf_lock);
        return;
    }
    int32_t list[3];
    size_t n = 0;
    for (int i = 0; i < 3; i++) {
        if (g_adpf_tids[i] > 0) list[n++] = g_adpf_tids[i];
    }
    if (n == 0) {
        pthread_mutex_unlock(&g_adpf_lock);
        return;
    }
    if (!g_adpf_session) {
        g_adpf_session = g_adpf_create(g_adpf_mgr, list, n, g_adpf_target_ns);
    } else if (g_adpf_set_threads) {
        if (g_adpf_set_threads(g_adpf_session, list, n) != 0) {
            g_adpf_close(g_adpf_session);
            g_adpf_session = g_adpf_create(g_adpf_mgr, list, n, g_adpf_target_ns);
        }
    } else {
        g_adpf_close(g_adpf_session);
        g_adpf_session = g_adpf_create(g_adpf_mgr, list, n, g_adpf_target_ns);
    }
    if (g_adpf_session) {
        ps2_log("adpf: session active (%zu threads: r=%d q=%d ee=%d, target=%.2fms)",
                n, (int)g_adpf_tids[0], (int)g_adpf_tids[1], (int)g_adpf_tids[2],
                (double)g_adpf_target_ns / 1e6);
    } else {
        ps2_log("adpf: createSession failed (%zu threads)", n);
    }
    pthread_mutex_unlock(&g_adpf_lock);
}

void ps2_android_adpf_report_frame_ns(int64_t actual_ns, int64_t target_ns) {
    (void)target_ns;
    if (atomic_load_explicit(&g_adpf_paused, memory_order_relaxed)) return;
    if (!atomic_load_explicit(&g_adpf_enabled, memory_order_relaxed)) return;
    int64_t now = adpf_mono_ns();
    int64_t gfxq_ns = atomic_load_explicit(&g_adpf_last_gfxq_ns, memory_order_relaxed);
    int64_t gfxq_ts = atomic_load_explicit(&g_adpf_last_gfxq_mono_ns, memory_order_relaxed);
    if (gfxq_ns > 0 && (now - gfxq_ts) < 500000000LL && gfxq_ns > actual_ns)
        actual_ns = gfxq_ns;
    int64_t ee_ns = atomic_load_explicit(&g_adpf_last_ee_ns, memory_order_relaxed);
    int64_t ee_ts = atomic_load_explicit(&g_adpf_last_ee_mono_ns, memory_order_relaxed);
    if (ee_ns > 0 && (now - ee_ts) < 500000000LL && ee_ns > actual_ns)
        actual_ns = ee_ns;
    if (actual_ns < 500000LL) actual_ns = 500000LL;
    if (actual_ns > 100000000LL) actual_ns = 100000000LL;
    if (pthread_mutex_trylock(&g_adpf_lock) != 0) return;
    if (g_adpf_session && g_adpf_report) {
        g_adpf_report(g_adpf_session, actual_ns);
        atomic_store_explicit(&g_adpf_last_ns, actual_ns, memory_order_relaxed);
        atomic_store_explicit(&g_adpf_last_report_mono_ns, now, memory_order_relaxed);
    }
    pthread_mutex_unlock(&g_adpf_lock);
}

void ps2_android_adpf_note_gfxq_ns(int64_t work_ns) {
    int64_t now = adpf_mono_ns();
    atomic_store_explicit(&g_adpf_last_gfxq_ns, work_ns, memory_order_relaxed);
    atomic_store_explicit(&g_adpf_last_gfxq_mono_ns, now, memory_order_relaxed);
    if (atomic_load_explicit(&g_adpf_enabled, memory_order_relaxed) &&
        !atomic_load_explicit(&g_adpf_paused, memory_order_relaxed)) {
        int64_t last_rep = atomic_load_explicit(&g_adpf_last_report_mono_ns, memory_order_relaxed);
        if (now - last_rep >= 18000000LL) {
            ps2_android_adpf_report_frame_ns(work_ns, g_adpf_target_ns);
        }
    }
}

void ps2_android_adpf_note_ee_ns(int64_t work_ns) {
    int64_t now = adpf_mono_ns();
    atomic_store_explicit(&g_adpf_last_ee_ns, work_ns, memory_order_relaxed);
    atomic_store_explicit(&g_adpf_last_ee_mono_ns, now, memory_order_relaxed);
    if (atomic_load_explicit(&g_adpf_enabled, memory_order_relaxed) &&
        !atomic_load_explicit(&g_adpf_paused, memory_order_relaxed)) {
        int64_t last_rep = atomic_load_explicit(&g_adpf_last_report_mono_ns, memory_order_relaxed);
        if (now - last_rep >= 18000000LL ||
            (work_ns >= 18000000LL && now - last_rep >= 14000000LL)) {
            ps2_android_adpf_report_frame_ns(work_ns, g_adpf_target_ns);
        }
    }
}

void ps2_android_adpf_note_fmv_drop(void) {
    if (!atomic_load_explicit(&g_adpf_enabled, memory_order_relaxed) ||
        atomic_load_explicit(&g_adpf_paused, memory_order_relaxed))
        return;
    int64_t now = adpf_mono_ns();
    atomic_store_explicit(&g_adpf_last_ee_ns, 22000000LL, memory_order_relaxed);
    atomic_store_explicit(&g_adpf_last_ee_mono_ns, now, memory_order_relaxed);
    ps2_android_adpf_report_frame_ns(22000000LL, g_adpf_target_ns);
}

void ps2_android_adpf_set_paused(int paused) {
    atomic_store_explicit(&g_adpf_paused, paused ? 1 : 0, memory_order_relaxed);
}

void ps2_android_adpf_on_lifecycle_pause(void) {
    atomic_store_explicit(&g_adpf_paused, 1, memory_order_release);
    atomic_store_explicit(&g_adpf_last_ns, 0, memory_order_relaxed);
    atomic_store_explicit(&g_adpf_last_gfxq_ns, 0, memory_order_relaxed);
    atomic_store_explicit(&g_adpf_last_ee_ns, 0, memory_order_relaxed);
    pthread_mutex_lock(&g_adpf_lock);
    if (g_adpf_session && g_adpf_close) {
        g_adpf_close(g_adpf_session);
        g_adpf_session = NULL;
    }
    pthread_mutex_unlock(&g_adpf_lock);
}

void ps2_android_adpf_on_lifecycle_resume(void) {
    atomic_store_explicit(&g_adpf_paused, 0, memory_order_release);
    pthread_mutex_lock(&g_adpf_lock);
    if (g_adpf_supported && atomic_load_explicit(&g_adpf_enabled, memory_order_relaxed)
        && !g_adpf_session && g_adpf_mgr) {
        adpf_open_session_locked();
        if (g_adpf_session && g_adpf_report) {
            g_adpf_report(g_adpf_session, g_adpf_target_ns);
            atomic_store_explicit(&g_adpf_last_report_mono_ns, adpf_mono_ns(), memory_order_relaxed);
        }
    }
    pthread_mutex_unlock(&g_adpf_lock);
}

JNIEXPORT void JNICALL
Java_com_aeroee_android_AeroActivity_nativeOnLifecyclePause(
    JNIEnv *env, jclass cls, jboolean paused) {
    (void)env; (void)cls;
    if (paused) {
        ps2_kernel_set_pause_reason(PS2_PAUSE_ACTIVITY, 1);
        ps2_android_adpf_on_lifecycle_pause();
    } else {
        ps2_android_perf_request_repin();
        ps2_android_adpf_on_lifecycle_resume();
        ps2_kernel_set_pause_reason(PS2_PAUSE_ACTIVITY, 0);
    }
}

JNIEXPORT void JNICALL
Java_com_aeroee_android_AeroActivity_nativeOnAudioFocusPause(
    JNIEnv *env, jclass cls, jboolean paused) {
    (void)env; (void)cls;
    ps2_kernel_set_pause_reason(PS2_PAUSE_AUDIO_FOCUS, paused ? 1 : 0);
}

JNIEXPORT void JNICALL
Java_com_aeroee_android_AeroActivity_nativeOnWindowFocusChanged(
    JNIEnv *env, jclass cls, jboolean hasFocus) {
    (void)env; (void)cls;
    ps2_android_perf_set_focused(hasFocus ? 1 : 0);
    if (hasFocus) {
        ps2_kernel_set_pause_reason(PS2_PAUSE_AUDIO_FOCUS, 0);
        ps2_android_perf_request_repin();
        ps2_android_adpf_on_lifecycle_resume();
    } else {
        ps2_android_adpf_on_lifecycle_pause();
    }
}

void ps2_android_adpf_set_enabled(int enabled) {
    int en = enabled ? 1 : 0;
    atomic_store_explicit(&g_adpf_enabled, en, memory_order_relaxed);
    pthread_mutex_lock(&g_adpf_lock);
    if (!en) {
        if (g_adpf_session && g_adpf_close) {
            if (g_adpf_report) g_adpf_report(g_adpf_session, g_adpf_target_ns);
            g_adpf_close(g_adpf_session);
            g_adpf_session = NULL;
            ps2_log("adpf: disabled (session closed)");
        }
    } else {
        adpf_probe_locked();
        if (!g_adpf_session && g_adpf_supported && g_adpf_mgr) {
            adpf_open_session_locked();
            if (g_adpf_session) {
                ps2_log("adpf: enabled (r=%d q=%d ee=%d, target=%.2fms)",
                        (int)g_adpf_tids[0], (int)g_adpf_tids[1], (int)g_adpf_tids[2],
                        (double)g_adpf_target_ns / 1e6);
            } else {
                ps2_log("adpf: enable createSession failed");
            }
        }
    }
    pthread_mutex_unlock(&g_adpf_lock);
}

int ps2_android_adpf_is_enabled(void) {
    return atomic_load_explicit(&g_adpf_enabled, memory_order_relaxed);
}

int64_t ps2_android_adpf_get_last_gfxq_ns(void) {
    return atomic_load_explicit(&g_adpf_last_gfxq_ns, memory_order_relaxed);
}

int64_t ps2_android_adpf_get_last_ee_ns(void) {
    return atomic_load_explicit(&g_adpf_last_ee_ns, memory_order_relaxed);
}

void ps2_android_adpf_get_status(int *supported, int *active,
                                 int *tid_count, int64_t *last_ns) {
    pthread_mutex_lock(&g_adpf_lock);
    int n = 0;
    for (int i = 0; i < 3; i++) if (g_adpf_tids[i] > 0) n++;
    if (supported) *supported = g_adpf_supported;
    if (active) *active = (g_adpf_session != NULL) ? 1 : 0;
    if (tid_count) *tid_count = n;
    if (last_ns) *last_ns = atomic_load_explicit(&g_adpf_last_ns, memory_order_relaxed);
    pthread_mutex_unlock(&g_adpf_lock);
}
#else
void ps2_android_perf_set_focused(int focused) { (void)focused; }
int  ps2_android_perf_is_focused(void) { return 1; }
void ps2_android_perf_request_repin(void) {}
void ps2_android_perf_check_affinity(int slot, uint32_t *seen_epoch, int force_check) {
    (void)slot; (void)seen_epoch; (void)force_check;
}
void ps2_android_perf_pin_background_io(void) {}
void ps2_android_adpf_register_tid(int slot) { (void)slot; }
void ps2_android_adpf_report_frame_ns(int64_t actual_ns, int64_t target_ns) {
    (void)actual_ns; (void)target_ns;
}
void ps2_android_adpf_note_gfxq_ns(int64_t work_ns) { (void)work_ns; }
void ps2_android_adpf_note_ee_ns(int64_t work_ns) { (void)work_ns; }
void ps2_android_adpf_note_fmv_drop(void) {}
void ps2_android_adpf_set_paused(int paused) { (void)paused; }
void ps2_android_adpf_on_lifecycle_pause(void) {}
void ps2_android_adpf_on_lifecycle_resume(void) {}
void ps2_android_adpf_set_enabled(int enabled) { (void)enabled; }
int ps2_android_adpf_is_enabled(void) { return 0; }
int64_t ps2_android_adpf_get_last_gfxq_ns(void) { return 0; }
int64_t ps2_android_adpf_get_last_ee_ns(void) { return 0; }
void ps2_android_adpf_get_status(int *supported, int *active,
                                 int *tid_count, int64_t *last_ns) {
    if (supported) *supported = 0;
    if (active) *active = 0;
    if (tid_count) *tid_count = 0;
    if (last_ns) *last_ns = 0;
}
#endif
