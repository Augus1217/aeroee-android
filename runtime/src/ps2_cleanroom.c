/*
 * Copyright (c) 2026 Noe Marley Ginting
 * SPDX-License-Identifier: Apache-2.0
 */

#include "ps2_cleanroom.h"
#include "ps2_title_profile.h"
#include "ps2_arm64_jit.h"
#include "ps2_capture.h"
#include "ps2_vfs.h"
#include "ps2_hle.h"
#include "ps2_aspect.h"
#include "rn.h"
#ifdef __ANDROID__
#include "ps2_android.h"
#endif
#ifdef PS2_NO_MODS
#include "ps2_mod.h"
#include "ps2_modapi.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <unistd.h>

/* Placeholder link symbols expected by runtime/src/ps2_core.c, ps2_hook.c, rn_tap.c, ps2_main.c */
const u32 ps2_image_base = 0x00100000u;
const u32 ps2_image_size = 0u;

const ps2_func_entry ps2_func_table[] = {
    { 0u, NULL }
};
const unsigned ps2_func_count = 0u;
const u32 ps2_entry_point = 0x00100000u;

/* Empty fallback symbol array; active title profile supplies runtime symbols. */
const ps2_symbol ps2_symbols[] = {
    { 0u, "" }
};
const unsigned ps2_symbol_count = 0u;

/* Title-specific slerp helper implemented in titles/slus_20851/hooks_20851.c */
void slus_20851_hook_slerp_clamp_dot(ps2_ctx *ctx);

static _Atomic u64 g_slerp_clamps = 0u;
static _Atomic u64 g_acosf_clamps = 0u;

void ps2_cleanroom_note_slerp_clamp(void) {
    atomic_fetch_add_explicit(&g_slerp_clamps, 1u, memory_order_relaxed);
}

void ps2_cleanroom_hook_acosf_clamp_domain(ps2_ctx *ctx) {
    /* Shared safety net for acosf/asinf wrappers across supported titles:
     * clamp tiny IEEE-754 RN domain overshoots (<= 1e-4) into [-1.0f, 1.0f]
     * so __ieee754_acosf/__ieee754_asinf never divide 0.0f/0.0f -> PS2 FMAX. */
    float x = ctx->f[12].f;
    if (x > 1.0f && x <= 1.0001f) {
        ctx->f[12].f = 1.0f;
        atomic_fetch_add_explicit(&g_acosf_clamps, 1u, memory_order_relaxed);
    } else if (x < -1.0f && x >= -1.0001f) {
        ctx->f[12].f = -1.0f;
        atomic_fetch_add_explicit(&g_acosf_clamps, 1u, memory_order_relaxed);
    }
}

void ps2_cleanroom_slerp_stats(u64 *slerp_clamps, u64 *acosf_clamps) {
    if (slerp_clamps) *slerp_clamps = atomic_load_explicit(&g_slerp_clamps, memory_order_relaxed);
    if (acosf_clamps) *acosf_clamps = atomic_load_explicit(&g_acosf_clamps, memory_order_relaxed);
}

void ps2_cleanroom_slerp_set_stats(u64 slerp_clamps, u64 acosf_clamps) {
    atomic_store_explicit(&g_slerp_clamps, slerp_clamps, memory_order_relaxed);
    atomic_store_explicit(&g_acosf_clamps, acosf_clamps, memory_order_relaxed);
}

/* Binary metadata header stored alongside ps2_image.bin in per-title cache dir */
#define AC5_META_MAGIC   0x4D354341u /* "AC5M" LE */
#define AC5_META_VERSION 1u

typedef struct {
    u32 magic;
    u32 version;
    u32 entry_point;
    u32 image_base;
    u32 image_size;
    u32 text_lo;
    u32 text_hi;
    u8  elf_sha256[32];
} ps2_elf_meta;

static atomic_int g_ready = 0;
static u32 g_entry_point = 0x00100000u;
static u32 g_text_lo     = 0x00100000u;
static u32 g_text_hi     = 0x00399230u;

/* ---- Minimal FIPS-180-4 SHA-256 ---- */

typedef struct {
    u32 state[8];
    u64 count;
    u8  buf[64];
} sha256_ctx;

static u32 rotr32(u32 x, unsigned n) { return (x >> n) | (x << (32u - n)); }

static void sha256_transform(sha256_ctx *c, const u8 blk[64]) {
    static const u32 K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
        0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
        0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
        0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
        0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
        0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
    };
    u32 w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((u32)blk[i * 4 + 0] << 24) | ((u32)blk[i * 4 + 1] << 16)
             | ((u32)blk[i * 4 + 2] << 8)  | (u32)blk[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        u32 s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 a = c->state[0], b = c->state[1], cv = c->state[2], d = c->state[3];
    u32 e = c->state[4], f = c->state[5], g = c->state[6], h = c->state[7];
    for (int i = 0; i < 64; i++) {
        u32 S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        u32 ch = (e & f) ^ ((~e) & g);
        u32 t1 = h + S1 + ch + K[i] + w[i];
        u32 S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        u32 maj = (a & b) ^ (a & cv) ^ (b & cv);
        u32 t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = cv; cv = b; b = a; a = t1 + t2;
    }
    c->state[0] += a; c->state[1] += b; c->state[2] += cv; c->state[3] += d;
    c->state[4] += e; c->state[5] += f; c->state[6] += g;  c->state[7] += h;
}

static void sha256_init(sha256_ctx *c) {
    c->state[0] = 0x6a09e667u; c->state[1] = 0xbb67ae85u;
    c->state[2] = 0x3c6ef372u; c->state[3] = 0xa54ff53au;
    c->state[4] = 0x510e527fu; c->state[5] = 0x9b05688cu;
    c->state[6] = 0x1f83d9abu; c->state[7] = 0x5be0cd19u;
    c->count = 0;
}

static void sha256_update(sha256_ctx *c, const void *data, size_t len) {
    const u8 *p = (const u8 *)data;
    size_t idx = (size_t)(c->count & 63u);
    c->count += len;
    if (idx) {
        size_t fill = 64u - idx;
        if (len < fill) {
            memcpy(c->buf + idx, p, len);
            return;
        }
        memcpy(c->buf + idx, p, fill);
        sha256_transform(c, c->buf);
        p += fill;
        len -= fill;
    }
    while (len >= 64u) {
        sha256_transform(c, p);
        p += 64u;
        len -= 64u;
    }
    if (len) memcpy(c->buf, p, len);
}

static void sha256_final(sha256_ctx *c, u8 out[32]) {
    u64 bits = c->count * 8ull;
    u8 pad = 0x80;
    sha256_update(c, &pad, 1);
    pad = 0;
    while ((c->count & 63u) != 56u) sha256_update(c, &pad, 1);
    u8 len_be[8];
    for (int i = 0; i < 8; i++) len_be[i] = (u8)(bits >> ((7 - i) * 8));
    sha256_update(c, len_be, 8);
    for (int i = 0; i < 8; i++) {
        out[i * 4 + 0] = (u8)(c->state[i] >> 24);
        out[i * 4 + 1] = (u8)(c->state[i] >> 16);
        out[i * 4 + 2] = (u8)(c->state[i] >> 8);
        out[i * 4 + 3] = (u8)(c->state[i]);
    }
}

/* ---- Helpers ---- */

static u16 rd16le(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }
static u32 rd32le(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }

static void report_progress(ps2_cleanroom_progress_fn cb, void *user, float p, const char *detail) {
    if (cb) cb(p, detail, user);
}

static void set_err(char *buf, size_t cap, const char *msg) {
    if (buf && cap > 0) snprintf(buf, cap, "%s", msg ? msg : "unknown error");
}

static int file_exists_reg(const char *path) {
    struct stat st;
    return path && *path && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void migrate_cache_file(const char *old_dir, const char *old_name,
                               const char *new_dir, const char *new_name) {
    char src[1280], dst[1280];
    snprintf(src, sizeof src, "%s/%s", old_dir, old_name);
    if (!file_exists_reg(src)) return;
    snprintf(dst, sizeof dst, "%s/%s", new_dir, new_name);
    if (file_exists_reg(dst)) {
        unlink(src);
        return;
    }
    if (rename(src, dst) == 0) {
        ps2_log("cleanroom: migrated %s -> %s", src, dst);
    }
}

static int try_load_cached_image(const char *title_cache_dir,
                                 const ps2_title_profile_t *prof,
                                 ps2_elf_meta *out_meta) {
    char meta_path[1280], img_path[1280];
    FILE *fp;
    ps2_elf_meta m;
    if (!title_cache_dir || !*title_cache_dir || !ps2_ram || !prof) return -1;

    snprintf(meta_path, sizeof meta_path, "%s/ps2_elf_meta.bin", title_cache_dir);
    fp = fopen(meta_path, "rb");
    if (!fp) return -1;
    if (fread(&m, 1, sizeof m, fp) != sizeof m) {
        fclose(fp);
        return -1;
    }
    fclose(fp);

    if (m.magic != AC5_META_MAGIC || m.version != AC5_META_VERSION) return -1;
    if (memcmp(m.elf_sha256, prof->expected_elf_sha256, 32) != 0) return -1;
    if (m.image_size == 0 || m.text_hi <= m.text_lo) return -1;

    u32 base_off = m.image_base & (PS2_RAM_SIZE - 1u);
    if ((u64)base_off + m.image_size > PS2_RAM_SIZE) return -1;

    snprintf(img_path, sizeof img_path, "%s/ps2_image.bin", title_cache_dir);
    fp = fopen(img_path, "rb");
    if (!fp) return -1;
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsz != (long)m.image_size) {
        fclose(fp);
        return -1;
    }
    memset(ps2_ram + base_off, 0, m.image_size);
    if (fread(ps2_ram + base_off, 1, m.image_size, fp) != m.image_size) {
        fclose(fp);
        return -1;
    }
    fclose(fp);

    *out_meta = m;
    ps2_log("cleanroom: loaded cached %s image (%u bytes at %08X, text %08X..%08X)",
            prof->serial, m.image_size, m.image_base, m.text_lo, m.text_hi);
    return 0;
}

static void save_cached_image(const char *title_cache_dir, const ps2_elf_meta *m) {
    char tmp_path[1280], final_path[1280];
    FILE *fp;
    if (!title_cache_dir || !*title_cache_dir || !ps2_ram) return;

    u32 base_off = m->image_base & (PS2_RAM_SIZE - 1u);
    if ((u64)base_off + m->image_size > PS2_RAM_SIZE) return;

    snprintf(tmp_path, sizeof tmp_path, "%s/ps2_image.bin.tmp", title_cache_dir);
    snprintf(final_path, sizeof final_path, "%s/ps2_image.bin", title_cache_dir);
    fp = fopen(tmp_path, "wb");
    if (fp) {
        size_t wr = fwrite(ps2_ram + base_off, 1, m->image_size, fp);
        fclose(fp);
        if (wr == m->image_size) rename(tmp_path, final_path);
        else remove(tmp_path);
    }

    snprintf(tmp_path, sizeof tmp_path, "%s/ps2_elf_meta.bin.tmp", title_cache_dir);
    snprintf(final_path, sizeof final_path, "%s/ps2_elf_meta.bin", title_cache_dir);
    fp = fopen(tmp_path, "wb");
    if (fp) {
        size_t wr = fwrite(m, 1, sizeof *m, fp);
        fclose(fp);
        if (wr == sizeof *m) rename(tmp_path, final_path);
        else remove(tmp_path);
    }
}

static int parse_and_load_elf(const ps2_title_profile_t *prof,
                              const u8 *elf, u32 elf_size,
                              ps2_elf_meta *out_meta,
                              char *err_buf, size_t err_cap) {
    char msg[256];
    if (elf_size < 52u || elf[0] != 0x7F || elf[1] != 'E' || elf[2] != 'L' || elf[3] != 'F') {
        snprintf(msg, sizeof msg, "%s is not a valid ELF executable.", prof->elf_name);
        set_err(err_buf, err_cap, msg);
        return -1;
    }
    if (elf[4] != 1u || elf[5] != 1u) {
        snprintf(msg, sizeof msg, "%s is not a 32-bit little-endian ELF.", prof->elf_name);
        set_err(err_buf, err_cap, msg);
        return -1;
    }
    u16 e_machine   = rd16le(elf + 0x12);
    u32 e_entry     = rd32le(elf + 0x18);
    u32 e_phoff     = rd32le(elf + 0x1C);
    u32 e_shoff     = rd32le(elf + 0x20);
    u16 e_phentsize = rd16le(elf + 0x2A);
    u16 e_phnum     = rd16le(elf + 0x2C);
    u16 e_shentsize = rd16le(elf + 0x2E);
    u16 e_shnum     = rd16le(elf + 0x30);
    u16 e_shstrndx  = rd16le(elf + 0x32);

    if (e_machine != 8u) {
        snprintf(msg, sizeof msg, "%s is not a MIPS ELF binary.", prof->elf_name);
        set_err(err_buf, err_cap, msg);
        return -1;
    }
    if (e_phnum == 0 || e_phentsize < 32u || (u64)e_phoff + (u64)e_phnum * e_phentsize > elf_size) {
        snprintf(msg, sizeof msg, "%s has invalid ELF program headers.", prof->elf_name);
        set_err(err_buf, err_cap, msg);
        return -1;
    }

    u32 img_base = 0xFFFFFFFFu, img_top = 0u;
    u32 exec_lo = 0xFFFFFFFFu, exec_hi = 0u;
    int load_count = 0;

    for (u16 i = 0; i < e_phnum; i++) {
        const u8 *ph = elf + e_phoff + (u32)i * e_phentsize;
        u32 p_type   = rd32le(ph + 0x00);
        u32 p_offset = rd32le(ph + 0x04);
        u32 p_vaddr  = rd32le(ph + 0x08);
        u32 p_filesz = rd32le(ph + 0x10);
        u32 p_memsz  = rd32le(ph + 0x14);
        u32 p_flags  = rd32le(ph + 0x18);
        if (p_type != 1u || p_memsz == 0u) continue;
        if (p_filesz > p_memsz || (u64)p_offset + p_filesz > elf_size) {
            snprintf(msg, sizeof msg, "%s PT_LOAD segment out of bounds.", prof->elf_name);
            set_err(err_buf, err_cap, msg);
            return -1;
        }
        if ((u64)p_vaddr + p_memsz > PS2_RAM_SIZE) {
            snprintf(msg, sizeof msg, "%s segment exceeds 32 MB EE RAM.", prof->elf_name);
            set_err(err_buf, err_cap, msg);
            return -1;
        }
        if (p_vaddr < img_base) img_base = p_vaddr;
        if (p_vaddr + p_memsz > img_top) img_top = p_vaddr + p_memsz;
        if ((p_flags & 1u) && p_filesz > 0u) {
            if (p_vaddr < exec_lo) exec_lo = p_vaddr;
            if (p_vaddr + p_filesz > exec_hi) exec_hi = p_vaddr + p_filesz;
        }
        load_count++;
    }
    if (load_count == 0 || img_top <= img_base) {
        snprintf(msg, sizeof msg, "%s contains no loadable segments.", prof->elf_name);
        set_err(err_buf, err_cap, msg);
        return -1;
    }

    memset(ps2_ram + img_base, 0, img_top - img_base);
    for (u16 i = 0; i < e_phnum; i++) {
        const u8 *ph = elf + e_phoff + (u32)i * e_phentsize;
        u32 p_type   = rd32le(ph + 0x00);
        u32 p_offset = rd32le(ph + 0x04);
        u32 p_vaddr  = rd32le(ph + 0x08);
        u32 p_filesz = rd32le(ph + 0x10);
        u32 p_memsz  = rd32le(ph + 0x14);
        if (p_type != 1u || p_memsz == 0u || p_filesz == 0u) continue;
        memcpy(ps2_ram + p_vaddr, elf + p_offset, p_filesz);
    }

    /* Refine .text bounds from section headers (excluding .vutext) */
    u32 text_lo = 0xFFFFFFFFu, text_hi = 0u;
    if (e_shoff && e_shnum > 0 && e_shentsize >= 40u
        && (u64)e_shoff + (u64)e_shnum * e_shentsize <= elf_size
        && e_shstrndx < e_shnum) {
        const u8 *shstr_hdr = elf + e_shoff + (u32)e_shstrndx * e_shentsize;
        u32 shstr_off  = rd32le(shstr_hdr + 0x10);
        u32 shstr_size = rd32le(shstr_hdr + 0x14);
        const char *shstr = ((u64)shstr_off + shstr_size <= elf_size)
                          ? (const char *)(elf + shstr_off) : NULL;
        for (u16 i = 0; i < e_shnum; i++) {
            const u8 *sh = elf + e_shoff + (u32)i * e_shentsize;
            u32 sh_name  = rd32le(sh + 0x00);
            u32 sh_flags = rd32le(sh + 0x08);
            u32 sh_addr  = rd32le(sh + 0x0C);
            u32 sh_size  = rd32le(sh + 0x14);
            if (!(sh_flags & 0x2u) || !(sh_flags & 0x4u) || sh_size == 0u) continue;
            if (shstr && sh_name < shstr_size) {
                size_t max_len = shstr_size - sh_name;
                if (strncmp(shstr + sh_name, ".vutext", max_len) == 0) continue;
            }
            if (sh_addr < text_lo) text_lo = sh_addr;
            if (sh_addr + sh_size > text_hi) text_hi = sh_addr + sh_size;
        }
    }
    if (text_hi <= text_lo) {
        text_lo = exec_lo;
        text_hi = exec_hi;
    }
    if (text_hi <= text_lo) {
        snprintf(msg, sizeof msg, "%s has no executable .text range.", prof->elf_name);
        set_err(err_buf, err_cap, msg);
        return -1;
    }

    memset(out_meta, 0, sizeof *out_meta);
    out_meta->magic = AC5_META_MAGIC;
    out_meta->version = AC5_META_VERSION;
    out_meta->entry_point = e_entry;
    out_meta->image_base = img_base;
    out_meta->image_size = img_top - img_base;
    out_meta->text_lo = text_lo;
    out_meta->text_hi = text_hi;
    memcpy(out_meta->elf_sha256, prof->expected_elf_sha256, 32);

    ps2_log("cleanroom: %s ELF loaded entry=%08X image=%08X..%08X (%u bytes) text=%08X..%08X",
            prof->serial, e_entry, img_base, img_top, out_meta->image_size, text_lo, text_hi);
    return 0;
}

/* ---- Public API ---- */

void ps2_cleanroom_init_tables(void) {
    /* Tables are bound once a disc is identified by ps2_cleanroom_process_disc(). */
}

int ps2_cleanroom_process_disc(const char *cache_dir,
                               ps2_cleanroom_progress_fn cb,
                               void *user,
                               char *err_buf,
                               size_t err_cap) {
    if (!ps2_vfs_ready()) {
        set_err(err_buf, err_cap, "Disc filesystem is not open.");
        return -1;
    }
    if (!ps2_ram) {
        set_err(err_buf, err_cap, "Guest RAM has not been initialized.");
        return -1;
    }

    report_progress(cb, user, 0.05f, "Detecting supported disc profile...");
    const ps2_title_profile_t *prof = ps2_title_detect_from_vfs(err_buf, err_cap);
    if (!prof) {
        return -1;
    }
    if (ps2_title_validate_profile(prof) != 0) {
        set_err(err_buf, err_cap, "Internal title profile validation failed.");
        return -1;
    }

    ps2_title_set_active(prof);
    g_text_hi = prof->default_text_hi;
    ps2_log("cleanroom: detected title %s (%s, overrides=%u, hooks=%u, vu1=%u)",
            prof->serial, prof->elf_name, prof->override_count,
            prof->hook_count, prof->vu1_program_count);

    const ps2_disc_file *elf_file = ps2_vfs_find(prof->elf_name);
    if (!elf_file) {
        set_err(err_buf, err_cap, "Detected executable disappeared from disc filesystem.");
        return -1;
    }
    if (elf_file->size != prof->expected_elf_size) {
        char msg[256];
        snprintf(msg, sizeof msg,
                 "Invalid %s size (%u bytes; expected %u bytes for NTSC-U %s).",
                 prof->elf_name, elf_file->size, prof->expected_elf_size, prof->serial);
        set_err(err_buf, err_cap, msg);
        return -1;
    }

    char title_cache_dir[1200];
    if (cache_dir && *cache_dir) {
        snprintf(title_cache_dir, sizeof title_cache_dir, "%s/%s", cache_dir, prof->serial);
        ps2_mkdir_p(title_cache_dir);
        if (prof->id == PS2_TITLE_SLUS_20851) {
            migrate_cache_file(cache_dir, "ps2_image.bin", title_cache_dir, "ps2_image.bin");
            migrate_cache_file(cache_dir, "ps2_elf_meta.bin", title_cache_dir, "ps2_elf_meta.bin");
            migrate_cache_file(cache_dir, "ac5_arm64_cache.bin", title_cache_dir, "arm64_cache.bin");
        }
    } else {
        title_cache_dir[0] = 0;
    }

    ps2_elf_meta meta;
    if (try_load_cached_image(title_cache_dir, prof, &meta) == 0) {
        report_progress(cb, user, 0.80f, "Loaded cached ELF image. Initializing R5900 tables...");
    } else {
        u8 *elf_buf = (u8 *)malloc(prof->expected_elf_size);
        if (!elf_buf) {
            set_err(err_buf, err_cap, "Out of memory allocating ELF buffer.");
            return -1;
        }

        char status_msg[160];
        snprintf(status_msg, sizeof status_msg, "Reading & hashing %s...", prof->elf_name);

        sha256_ctx sha;
        sha256_init(&sha);
        u32 pos = 0;
        const u32 chunk_sz = 64u * 1024u;
        while (pos < prof->expected_elf_size) {
            u32 take = prof->expected_elf_size - pos;
            if (take > chunk_sz) take = chunk_sz;
            int got = ps2_vfs_read(elf_file, pos, take, elf_buf + pos);
            if (got <= 0) {
                free(elf_buf);
                snprintf(status_msg, sizeof status_msg, "Failed reading %s from disc.", prof->elf_name);
                set_err(err_buf, err_cap, status_msg);
                return -1;
            }
            sha256_update(&sha, elf_buf + pos, (size_t)got);
            pos += (u32)got;
            float frac = 0.10f + 0.45f * ((float)pos / (float)prof->expected_elf_size);
            report_progress(cb, user, frac, status_msg);
        }

        u8 digest[32];
        sha256_final(&sha, digest);
        snprintf(status_msg, sizeof status_msg, "Verifying NTSC-U %s SHA-256...", prof->serial);
        report_progress(cb, user, 0.60f, status_msg);
        if (memcmp(digest, prof->expected_elf_sha256, 32) != 0) {
            free(elf_buf);
            char msg[256];
            snprintf(msg, sizeof msg,
                     "%s SHA-256 mismatch. Only the USA NTSC-U (%s) disc image is supported.",
                     prof->elf_name, prof->serial);
            set_err(err_buf, err_cap, msg);
            return -2;
        }

        report_progress(cb, user, 0.68f, "Extracting ELF segments into EE RAM...");
        if (parse_and_load_elf(prof, elf_buf, prof->expected_elf_size, &meta, err_buf, err_cap) != 0) {
            free(elf_buf);
            return -1;
        }
        free(elf_buf);

        report_progress(cb, user, 0.78f, "Saving local binary cache...");
        save_cached_image(title_cache_dir, &meta);
    }

    g_entry_point = meta.entry_point;
    g_text_lo = meta.text_lo;
    g_text_hi = meta.text_hi;

    report_progress(cb, user, 0.94f, "Initializing native ARM64 recompiler...");
    ps2_arm64_jit_init(title_cache_dir, meta.text_lo, meta.text_hi, meta.elf_sha256,
                       prof->jit_version_salt,
                       prof->overrides, prof->override_count,
                       prof->hooks, prof->hook_count);

    report_progress(cb, user, 0.97f, "Binding HLE overrides & R5900 execution engine...");
    if (ps2_r5900_init(meta.text_lo, meta.text_hi,
                       prof->overrides, prof->override_count,
                       prof->hooks, prof->hook_count) != 0) {
        set_err(err_buf, err_cap, "Failed initializing R5900 execution engine.");
        return -1;
    }

    atomic_store_explicit(&g_ready, 1, memory_order_release);
#ifdef __ANDROID__
    {
        char hex[65];
        static const char k_hex[] = "0123456789abcdef";
        for (int i = 0; i < 32; i++) {
            hex[i * 2 + 0] = k_hex[(prof->expected_elf_sha256[i] >> 4) & 0xFu];
            hex[i * 2 + 1] = k_hex[prof->expected_elf_sha256[i] & 0xFu];
        }
        hex[64] = 0;
        ps2_android_library_mark_verified(prof->serial, hex);
    }
#endif
    report_progress(cb, user, 1.0f, "Ready to boot guest executable.");
    return 0;
}

int ps2_cleanroom_is_ready(void) {
    return atomic_load_explicit(&g_ready, memory_order_acquire);
}

u32 ps2_cleanroom_entry_point(void) {
    return g_entry_point;
}

void ps2_cleanroom_dispatch(ps2_ctx *ctx, u32 addr) {
    if (!ps2_cleanroom_is_ready()) {
        ps2_log("cleanroom: dispatch to %08X before disc processed", addr);
        return;
    }
    if (ps2_arm64_jit_is_active()) {
        ps2_arm64_jit_dispatch(ctx, addr);
    } else {
        ps2_r5900_dispatch(ctx, addr);
    }
}

ps2_fn ps2_cleanroom_lookup(u32 addr) {
    const ps2_title_profile_t *prof = ps2_title_get_active();
    if (!prof || !prof->overrides || prof->override_count == 0u) return NULL;
    unsigned lo = 0u, hi = prof->override_count;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2u;
        if (prof->overrides[mid].addr == addr) return prof->overrides[mid].fn;
        if (prof->overrides[mid].addr < addr) lo = mid + 1u;
        else hi = mid;
    }
    return NULL;
}

int ps2_cleanroom_fn_known(u32 addr) {
    return (addr >= g_text_lo && addr < g_text_hi && (addr & 3u) == 0u);
}

void ps2_cleanroom_text_bounds(u32 *lo, u32 *hi) {
    if (lo) *lo = g_text_lo;
    if (hi) *hi = g_text_hi;
}

int ps2_cleanroom_selftest(void) {
    int fails = 0;
    /* FIPS-180-4 SHA-256(""); e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855 */
    static const u8 k_empty[32] = {
        0xe3,0xb0,0xc4,0x42,0x98,0xfc,0x1c,0x14,0x9a,0xfb,0xf4,0xc8,0x99,0x6f,0xb9,0x24,
        0x27,0xae,0x41,0xe4,0x64,0x9b,0x93,0x4c,0xa4,0x95,0x99,0x1b,0x78,0x52,0xb8,0x55
    };
    /* FIPS-180-4 SHA-256("abc"); ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad */
    static const u8 k_abc[32] = {
        0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
        0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad
    };
    sha256_ctx c;
    u8 out[32];

    sha256_init(&c);
    sha256_final(&c, out);
    if (memcmp(out, k_empty, 32) != 0) {
        ps2_log("cleanroom selftest: SHA-256 empty failed");
        fails++;
    }

    sha256_init(&c);
    sha256_update(&c, "abc", 3);
    sha256_final(&c, out);
    if (memcmp(out, k_abc, 32) != 0) {
        ps2_log("cleanroom selftest: SHA-256 'abc' failed");
        fails++;
    }

    if (ps2_title_validate_all_profiles() != 0) fails++;
    if (ps2_r5900_selftest() != 0) fails++;
    if (ps2_arm64_jit_selftest() != 0) fails++;
    {
        u64 saved_slerp = 0u, saved_acosf = 0u;
        ps2_cleanroom_slerp_stats(&saved_slerp, &saved_acosf);
        ps2_cleanroom_slerp_set_stats(0u, 0u);

        ps2_ctx tctx;
        memset(&tctx, 0, sizeof tctx);
        tctx.f[20].u = 0x3F800001u; /* +1.00000012f */
        tctx.f[1].u  = 0x3F7FFFFFu; /* +0.99999994f */
        slus_20851_hook_slerp_clamp_dot(&tctx);
        if (tctx.f[20].u != 0x3F800000u || tctx.f[1].u != 0x3F7FFFFFu) {
            ps2_log("cleanroom selftest: slerp clamp failed (f20=%08X f1=%08X)",
                    tctx.f[20].u, tctx.f[1].u);
            fails++;
        }

        tctx.f[12].f = 1.00000012f;
        ps2_cleanroom_hook_acosf_clamp_domain(&tctx);
        if (tctx.f[12].f != 1.0f) {
            ps2_log("cleanroom selftest: acosf clamp(+eps) failed (%08X)", tctx.f[12].u);
            fails++;
        }
        tctx.f[12].f = -1.00000012f;
        ps2_cleanroom_hook_acosf_clamp_domain(&tctx);
        if (tctx.f[12].f != -1.0f) {
            ps2_log("cleanroom selftest: acosf clamp(-eps) failed (%08X)", tctx.f[12].u);
            fails++;
        }
        tctx.f[12].f = 1.5f;
        ps2_cleanroom_hook_acosf_clamp_domain(&tctx);
        if (tctx.f[12].f != 1.5f) {
            ps2_log("cleanroom selftest: acosf clamp(1.5) failed (%08X)", tctx.f[12].u);
            fails++;
        }
        {
            u64 c_slerp = 0u, c_acosf = 0u;
            ps2_cleanroom_slerp_stats(&c_slerp, &c_acosf);
            if (c_slerp != 1u || c_acosf != 2u) {
                ps2_log("cleanroom selftest: clamp counters unexpected");
                fails++;
            }
        }

        ps2_cleanroom_slerp_set_stats(saved_slerp, saved_acosf);
    }
    ps2_log("cleanroom selftest: %s", fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}

#ifdef PS2_NO_MODS
void ps2_mod_init(void) {}
void ps2_mod_start(void) {}
void ps2_mod_report(void) {}
void ps2_lua_report(void) {}
void ps2_modapi_field_tick(void) {}
void ps2_modapi_input(ps2_pad_state *pads, int ports) { (void)pads; (void)ports; }
#endif
