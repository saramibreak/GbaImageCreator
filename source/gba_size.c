// SPDX-License-Identifier: Apache-2.0
#include "gba_size.h"
#include <stdio.h>
#include <string.h>

// -----------------------------------------------------------------------------
// Compatibility: timer register naming differs between libnds/calico versions.
// We only use Timer0 counter for a non-critical sampling jitter.
// -----------------------------------------------------------------------------
#if !defined(REG_TM0CNT_L)
  #if defined(REG_TMxCNT_L)
    #define REG_TM0CNT_L REG_TMxCNT_L(0)
  #elif defined(REG_TIMER0_DATA)
    #define REG_TM0CNT_L REG_TIMER0_DATA
  #elif defined(TIMER0_DATA)
    #define REG_TM0CNT_L TIMER0_DATA
  #else
    #define REG_TM0CNT_L (*(volatile u16*)0x04000100)
  #endif
#endif

// -----------------------------------------------------------------------------
// Internal helpers
// -----------------------------------------------------------------------------

static inline u32 lcg_next(u32 *state) {
    *state = (*state * 1664525u) + 1013904223u;
    return *state;
}

// Choose two "prime" offsets within header that are (ideally) not 0xFFFF/0x0000
// and not equal to each other. This helps detect last-value open-bus behavior.
static void gba_pick_prime_offsets(volatile const u16 *rom16, u32 *out_p1_off, u32 *out_p2_off) {
    u32 p1 = 0xFFFFFFFFu, p2 = 0xFFFFFFFFu;
    u16 v1 = 0;

    for (u32 i = 0; i < 0x60u; i++) {
        u16 v = rom16[i];
        if (v == 0xFFFFu || v == 0x0000u) continue;
        p1 = i * 2u;
        v1 = v;
        break;
    }
    if (p1 == 0xFFFFFFFFu) {
        p1 = 0x0000u;
        v1 = rom16[0];
    }

    for (u32 i = 0; i < 0x60u; i++) {
        u16 v = rom16[i];
        if (v == 0xFFFFu || v == 0x0000u) continue;
        if (v == v1) continue;
        p2 = i * 2u;
        break;
    }
    if (p2 == 0xFFFFFFFFu) {
        p2 = (p1 == 0x0000u) ? 0x0002u : 0x0000u;
    }

    *out_p1_off = p1;
    *out_p2_off = p2;
}

static inline bool gba_word_looks_blank(u16 v, u32 off_bytes) {
    if (v == 0xFFFFu || v == 0x0000u) return true;

    // DS Lite + Slot-2 often yields "almost FFFF" patterns for unmapped reads.
    if (__builtin_popcount((unsigned)(v ^ 0xFFFFu)) <= 4) return true;

    // Also treat a near-FFFF high-nibble mask as blank (FFFB/FFFD/FFFE...)
    if ((v & 0xFFF0u) == 0xFFF0u) return true;

    // Address-derived signatures are common on open bus.
    u16 addr2 = (u16)(((off_bytes >> 1) & 0xFFFFu));
    u16 addr1 = (u16)((off_bytes & 0xFFFFu));
    if (v == addr2 || v == addr1) return true;

    return false;
}

typedef struct {
    u32 blank;
    u32 checked;
    u32 unstable;
    u32 stable_blank;
    u32 stable_nonblank;
    u32 distinct_n;
    u16 distinct_val[8];
    u32 distinct_cnt[8];
} GbaBlankStats;

static void gba_blank_stats_init(GbaBlankStats *st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
}

static void gba_blank_stats_add_distinct(GbaBlankStats *st, u16 v) {
    if (!st) return;
    for (u32 i = 0; i < st->distinct_n; i++) {
        if (st->distinct_val[i] == v) {
            st->distinct_cnt[i]++;
            return;
        }
    }
    if (st->distinct_n < 8u) {
        st->distinct_val[st->distinct_n] = v;
        st->distinct_cnt[st->distinct_n] = 1u;
        st->distinct_n++;
    }
}

static bool gba_read_stable_halfword(volatile const u16 *rom16,
                                    u32 off_bytes,
                                    u32 prime1_off,
                                    u32 prime2_off,
                                    u16 *out_val) {
    off_bytes &= ~1u;
    prime1_off &= ~1u;
    prime2_off &= ~1u;

    if (prime1_off >= 0x000000C0u) prime1_off = 0x0000u;
    if (prime2_off >= 0x000000C0u) prime2_off = 0x0002u;

    (void)rom16[prime1_off >> 1];
    u16 a = rom16[off_bytes >> 1];
    (void)rom16[prime2_off >> 1];
    u16 b = rom16[off_bytes >> 1];

    if (out_val) *out_val = b;
    return (a == b);
}

static int gba_region_blank_percent(volatile const u16 *rom16,
                                   u32 start_off,
                                   u32 length,
                                   int samples,
                                   u32 prime1_off,
                                   u32 prime2_off,
                                   GbaBlankStats *out_stats) {
    if (out_stats) gba_blank_stats_init(out_stats);

    if (length < 2u) return 0;
    if (samples < 8) samples = 8;

    if (start_off >= GBA_ROM_WINDOW_BYTES) return 0;
    if (start_off + length > GBA_ROM_WINDOW_BYTES) {
        length = GBA_ROM_WINDOW_BYTES - start_off;
        if (length < 2u) return 0;
    }

    prime1_off &= ~1u;
    prime2_off &= ~1u;
    if (prime1_off >= 0x000000C0u) prime1_off = 0x0000u;
    if (prime2_off >= 0x000000C0u) prime2_off = 0x0002u;

    u32 seed = 0xA5A5F00Du ^ (u32)REG_VCOUNT ^ ((u32)REG_TM0CNT_L << 16);

    u32 blank = 0, checked = 0;
    u32 unstable = 0, stable_blank = 0, stable_nonblank = 0;

    for (int i = 0; i < samples; i++) {
        u32 t = (u32)i;
        u32 base = start_off + (u32)(((u64)t * (u64)(length - 2u)) / (u64)(samples - 1));
        u32 jitter = lcg_next(&seed) & 0x3Fu; // 0..63 bytes
        u32 off = (base + jitter) & ~1u;
        if (off < start_off) off = start_off & ~1u;
        if (off + 2u > start_off + length) off = (start_off + length - 2u) & ~1u;

        u16 x = 0;
        bool stable = gba_read_stable_halfword(rom16, off, prime1_off, prime2_off, &x);
        if (!stable) {
            blank++;
            unstable++;
        } else {
            if (gba_word_looks_blank(x, off)) {
                blank++;
                stable_blank++;
            } else {
                stable_nonblank++;
                if (out_stats) gba_blank_stats_add_distinct(out_stats, x);
            }
        }
        checked++;
    }

    if (out_stats) {
        out_stats->blank = blank;
        out_stats->checked = checked;
        out_stats->unstable = unstable;
        out_stats->stable_blank = stable_blank;
        out_stats->stable_nonblank = stable_nonblank;
    }

    if (checked == 0) return 0;
    int pct = (int)((blank * 100u) / checked);

    // If extremely low diversity and at least somewhat blank-ish, treat as blank.
    if (out_stats) {
        if (out_stats->distinct_n <= 2u && checked >= 32u && pct >= 20) {
            pct = 100;
            out_stats->blank = checked;
        }
    }

    return pct;
}

static bool gba_region_is_mostly_blank(volatile const u16 *rom16,
                                      u32 start_off,
                                      u32 length,
                                      int samples,
                                      int blank_percent_threshold,
                                      u32 prime1_off,
                                      u32 prime2_off) {
    GbaBlankStats st;
    int pct = gba_region_blank_percent(rom16, start_off, length, samples, prime1_off, prime2_off, &st);
    return pct >= blank_percent_threshold;
}

static bool gba_boundary_looks_like_blank_tail(volatile const u16 *rom16, u32 size,
                                              u32 prime1_off, u32 prime2_off) {
    if (size < 0x00040000u) return false;
    if (size >= GBA_ROM_WINDOW_BYTES) return false;

    u32 above_len = GBA_ROM_WINDOW_BYTES - size;
    int above_samples = 160;
    if (above_len >= 0x01000000u) above_samples = 256;
    else if (above_len >= 0x00800000u) above_samples = 224;

    if (!gba_region_is_mostly_blank(rom16, size, above_len, above_samples, 90, prime1_off, prime2_off)) return false;

    u32 below_len = 0x00040000u;
    if (below_len > size) below_len = size;
    u32 below_start = size - below_len;

    if (gba_region_is_mostly_blank(rom16, below_start, below_len, 96, 90, prime1_off, prime2_off)) return false;

    return true;
}

static u32 gba_estimate_rom_size_tail_scan(volatile const u16 *rom16,
                                          u32 prime1_off,
                                          u32 prime2_off) {
    static const u32 candidates_desc[] = {
        0x01000000u, // 16 MiB
        0x00800000u, // 8 MiB
        0x00400000u, // 4 MiB
        0x00200000u, // 2 MiB
        0x00100000u, // 1 MiB
        0x00080000u, // 512 KiB
        0x00040000u, // 256 KiB
        0x00020000u, // 128 KiB
        0x00010000u, // 64 KiB
    };

    u32 assumed = GBA_ROM_WINDOW_BYTES;
    for (u32 i = 0; i < (u32)(sizeof(candidates_desc) / sizeof(candidates_desc[0])); i++) {
        u32 s = candidates_desc[i];
        if (s >= assumed) continue;
        u32 len = assumed - s;
        int samples = 160;
        if (len >= 0x01000000u) samples = 256;
        else if (len >= 0x00800000u) samples = 224;
        else if (len >= 0x00400000u) samples = 192;

        if (gba_region_is_mostly_blank(rom16, s, len, samples, 90, prime1_off, prime2_off)) {
            assumed = s;
        }
    }

    return assumed;
}

// Open-bus "address/2" signature
static bool gba_is_addr2_open_bus(volatile const u16 *rom16, u32 off, int halfwords) {
    if (halfwords < 4) halfwords = 4;
    off &= ~1u;

    if (off >= GBA_ROM_WINDOW_BYTES) return false;
    if (off + (u32)halfwords * 2u > GBA_ROM_WINDOW_BYTES) return false;

    for (int i = 0; i < halfwords; i++) {
        u32 o = off + (u32)i * 2u;
        u16 v = rom16[o >> 1];
        u16 exp = (u16)(((o >> 1) & 0xFFFFu));
        if (v != exp) return false;
    }
    return true;
}

static bool gba_boundary_looks_like_open_bus(volatile const u16 *rom16, u32 size) {
    if (size < 0x00010000u) return false;
    if (size >= GBA_ROM_WINDOW_BYTES) return false;

    const u32 step = 0x2000u;
    u32 above_checked = 0, above_ok = 0;
    for (u32 i = 0; i < 4; i++) {
        u32 off = size + i * step;
        if (off + 16u >= GBA_ROM_WINDOW_BYTES) break;
        above_checked++;
        if (gba_is_addr2_open_bus(rom16, off, 8)) above_ok++;
    }
    if (above_checked < 2) return false;
    if (above_ok != above_checked) return false;

    if (size > step) {
        if (gba_is_addr2_open_bus(rom16, size - step, 8)) return false;
    }
    if (size > (step * 4u)) {
        if (gba_is_addr2_open_bus(rom16, size - step * 4u, 8)) return false;
    }

    return true;
}

static bool gba_is_mirror_period(volatile const u16 *rom16, u32 period, int samples) {
    if (period < 0x00010000u || period > 0x01000000u) return false;
    if (samples < 4) samples = 4;

    u32 seed = 0xC0FFEE01u ^ (u32)REG_VCOUNT ^ ((u32)REG_TM0CNT_L << 16);
    const u32 margin = 8u;
    const u32 limit = period - margin;
    if (limit < 2u) return false;

    for (int i = 0; i < samples; i++) {
        u32 off = lcg_next(&seed) % limit;
        off &= ~1u;
        u32 i0 = off >> 1;
        u32 i1 = (off + period) >> 1;
        for (int j = 0; j < 4; j++) {
            if (rom16[i0 + (u32)j] != rom16[i1 + (u32)j]) return false;
        }

        u32 tail = lcg_next(&seed) & 0x3FFu;
        u32 off2 = (limit - tail) & ~1u;
        i0 = off2 >> 1;
        i1 = (off2 + period) >> 1;
        for (int j = 0; j < 4; j++) {
            if (rom16[i0 + (u32)j] != rom16[i1 + (u32)j]) return false;
        }
    }

    return true;
}

// -----------------------------------------------------------------------------
// Public API
// -----------------------------------------------------------------------------

const char *gba_rom_size_method_str(GbaRomSizeMethod m) {
    switch (m) {
        case GBA_ROM_SIZE_METHOD_BLANKTAIL: return "blank-tail(padding)";
        case GBA_ROM_SIZE_METHOD_OPENBUS:   return "open-bus(signature)";
        case GBA_ROM_SIZE_METHOD_MIRROR:    return "mirror(period)";
        default:                            return "fallback(32MiB)";
    }
}

uint32_t gba_estimate_rom_size_bytes(volatile const uint16_t *rom16, GbaRomSizeMethod *out_method) {
    static const u32 candidates[] = {
        0x00010000u,
        0x00020000u,
        0x00040000u,
        0x00080000u,
        0x00100000u,
        0x00200000u,
        0x00400000u,
        0x00800000u,
        0x01000000u,
    };

    u32 prime1_off = 0x0000u, prime2_off = 0x0002u;
    gba_pick_prime_offsets((volatile const u16 *)rom16, &prime1_off, &prime2_off);

    // 1) Top-down tail scan
    u32 s = gba_estimate_rom_size_tail_scan((volatile const u16 *)rom16, prime1_off, prime2_off);
    if (s != GBA_ROM_WINDOW_BYTES) {
        if (out_method) *out_method = GBA_ROM_SIZE_METHOD_BLANKTAIL;
        return s;
    }

    // 1b) boundary blank-tail detection
    for (u32 i = 0; i < (u32)(sizeof(candidates) / sizeof(candidates[0])); i++) {
        u32 s = candidates[i];
        if (gba_boundary_looks_like_blank_tail((volatile const u16 *)rom16, s, prime1_off, prime2_off)) {
            if (out_method) *out_method = GBA_ROM_SIZE_METHOD_BLANKTAIL;
            return s;
        }
    }

    // 2) open-bus boundary detection
    for (u32 i = 0; i < (u32)(sizeof(candidates) / sizeof(candidates[0])); i++) {
        u32 s = candidates[i];
        if (gba_boundary_looks_like_open_bus((volatile const u16 *)rom16, s)) {
            if (out_method) *out_method = GBA_ROM_SIZE_METHOD_OPENBUS;
            return s;
        }
    }

    // 3) mirroring-period detection
    for (u32 i = 0; i < (u32)(sizeof(candidates) / sizeof(candidates[0])); i++) {
        u32 s = candidates[i];
        if (gba_is_mirror_period((volatile const u16 *)rom16, s, 24)) {
            if (out_method) *out_method = GBA_ROM_SIZE_METHOD_MIRROR;
            return s;
        }
    }

    if (out_method) *out_method = GBA_ROM_SIZE_METHOD_FALLBACK;
    return GBA_ROM_WINDOW_BYTES;
}

void gba_print_size_mib(uint32_t bytes) {
    u32 mib_x100 = (bytes * 100u + (1u << 19)) >> 20;
    iprintf("%lu bytes (%lu.%02lu MiB)\n",
            (unsigned long)bytes,
            (unsigned long)(mib_x100 / 100u),
            (unsigned long)(mib_x100 % 100u));
}
