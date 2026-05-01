// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <nds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 32 MiB window: 0x08000000-0x09FFFFFF
#ifndef GBA_ROM_WINDOW_BYTES
#define GBA_ROM_WINDOW_BYTES (32u * 1024u * 1024u)
#endif

typedef enum {
    GBA_ROM_SIZE_METHOD_BLANKTAIL = 1, // top-down tail scan (padding/unmapped)
    GBA_ROM_SIZE_METHOD_OPENBUS   = 2, // address/2 signature
    GBA_ROM_SIZE_METHOD_MIRROR    = 3, // mirroring period
    GBA_ROM_SIZE_METHOD_FALLBACK  = 4, // 32MiB fallback
} GbaRomSizeMethod;

// Estimate ROM size without any database.
// Heuristic order:
//   1) top-down "blank tail" scan
//   2) blank-tail boundary probe (secondary)
//   3) open-bus boundary probe
//   4) mirroring-period probe
//   5) fallback 32MiB
uint32_t gba_estimate_rom_size_bytes(volatile const uint16_t *rom16, GbaRomSizeMethod *out_method);

const char *gba_rom_size_method_str(GbaRomSizeMethod m);

// Helper: print "X.YY MiB" (no float) using iprintf.
void gba_print_size_mib(uint32_t bytes);

#ifdef __cplusplus
}
#endif
