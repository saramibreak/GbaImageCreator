// SPDX-License-Identifier: Apache-2.0
#include "gba_boundary.h"
#include <stdio.h>
#include <string.h>

static void file_print_words(FILE *fp, volatile const u16 *rom16, u32 off, int halfwords) {
    if (!fp || !rom16) return;
    if (halfwords < 1) halfwords = 1;
    if (halfwords > 16) halfwords = 16;
    off &= ~1u;
    if (off + (u32)halfwords * 2u > GBA_ROM_WINDOW_BYTES) return;

    fprintf(fp, "  +0x%06lX :", (unsigned long)off);
    for (int i = 0; i < halfwords; i++) {
        fprintf(fp, " %04X", (unsigned)rom16[(off >> 1) + (u32)i]);
    }
    fprintf(fp, "\n");
}

static void pick_prime_offsets(volatile const u16 *rom16, u32 *out_p1, u32 *out_p2) {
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
        p1 = 0;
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
        p2 = (p1 == 0) ? 2u : 0u;
    }

    *out_p1 = p1;
    *out_p2 = p2;
}

static inline bool word_looks_blank(u16 v, u32 off_bytes) {
    if (v == 0xFFFFu || v == 0x0000u) return true;
    if (__builtin_popcount((unsigned)(v ^ 0xFFFFu)) <= 4) return true;
    if ((v & 0xFFF0u) == 0xFFF0u) return true;

    u16 addr2 = (u16)(((off_bytes >> 1) & 0xFFFFu));
    u16 addr1 = (u16)((off_bytes & 0xFFFFu));
    if (v == addr2 || v == addr1) return true;

    return false;
}

static bool read_stable_halfword(volatile const u16 *rom16,
                                u32 off_bytes,
                                u32 prime1_off,
                                u32 prime2_off,
                                u16 *out_val) {
    off_bytes &= ~1u;
    prime1_off &= ~1u;
    prime2_off &= ~1u;

    if (prime1_off >= 0xC0u) prime1_off = 0;
    if (prime2_off >= 0xC0u) prime2_off = 2;

    (void)rom16[prime1_off >> 1];
    u16 a = rom16[off_bytes >> 1];
    (void)rom16[prime2_off >> 1];
    u16 b = rom16[off_bytes >> 1];

    if (out_val) *out_val = b;
    return (a == b);
}

static void boundary_probe_to_file(FILE *fp, volatile const u16 *rom16, u32 size) {
    if (!fp || !rom16) return;
    if (size >= GBA_ROM_WINDOW_BYTES) return;

    fprintf(fp, "Boundary probe @%lu MiB (off=0x%06lX)\n",
            (unsigned long)(size >> 20),
            (unsigned long)size);

    if (size >= 0x10u) file_print_words(fp, rom16, size - 0x10u, 8);
    file_print_words(fp, rom16, size, 8);
    file_print_words(fp, rom16, size + 0x10u, 8);

    // Quick blankness check: sample within 256 KiB above boundary.
    u32 prime1 = 0, prime2 = 2;
    pick_prime_offsets(rom16, &prime1, &prime2);

    u32 above_len = GBA_ROM_WINDOW_BYTES - size;
    if (above_len > 0x00040000u) above_len = 0x00040000u;

    const int samples = 64;
    u32 blank = 0;

    for (int i = 0; i < samples; i++) {
        // Spread samples across the window.
        u32 off = size + (u32)(((u64)i * (u64)(above_len - 2u)) / (u64)(samples - 1));
        off &= ~1u;
        if (off + 2u > size + above_len) off = (size + above_len - 2u) & ~1u;

        u16 v = 0;
        bool stable = read_stable_halfword(rom16, off, prime1, prime2, &v);
        if (!stable) {
            blank++;
        } else if (word_looks_blank(v, off)) {
            blank++;
        }
    }

    int pct = (int)((blank * 100u) / (u32)samples);
    fprintf(fp, "  above(256KiB) blank=%lu/%d (%d%%)\n", (unsigned long)blank, samples, pct);
    fprintf(fp, "\n");
}

bool gba_boundary_write_report(char *out_path,
                              size_t out_path_cap,
                              volatile const uint16_t *rom16,
                              const tGBAHeader *hdr,
                              uint32_t rom_size,
                              GbaRomSizeMethod method) {
    if (!rom16 || !hdr) return false;

    char path[128];
    if (hdr->gamecode[0]) {
        snprintf(path, sizeof(path), "fat:/%.12s_%.4s.txt", hdr->title, hdr->gamecode);
    } else {
        snprintf(path, sizeof(path), "fat:/GbaImageCreator_boundary.txt");
    }

    FILE *fp = fopen(path, "w");
    if (!fp) return false;

    char maker[3] = {
        (char)(hdr->makercode & 0xFF),
        (char)((hdr->makercode >> 8) & 0xFF),
        0
    };

    fprintf(fp, "Header and boundary probe\n");
    fprintf(fp, "entryPoint : %08lx\n", hdr->entryPoint);
    fprintf(fp, "     title : %.12s\n", hdr->title);
    fprintf(fp, "     code  : %.4s\n", hdr->gamecode);
    fprintf(fp, "     maker : %s\n", maker);
    fprintf(fp, "     is96h : %02x\n", hdr->is96h);
    fprintf(fp, "  unitcode : %02d\n", hdr->unitcode);
    fprintf(fp, "devicecode : %02d\n", hdr->devicecode);
    fprintf(fp, "   version : %02d\n", hdr->version);
    fprintf(fp, "complement : %02d\n", hdr->complement);
    fprintf(fp, "ROM size (est): %lu bytes\n", (unsigned long)rom_size);
    fprintf(fp, "ROM size method: %s\n\n", gba_rom_size_method_str(method));

    boundary_probe_to_file(fp, (volatile const u16 *)rom16, 0x00800000u);
    boundary_probe_to_file(fp, (volatile const u16 *)rom16, 0x01000000u);

    fclose(fp);

    if (out_path && out_path_cap) {
        strncpy(out_path, path, out_path_cap - 1);
        out_path[out_path_cap - 1] = '\0';
    }

    return true;
}
