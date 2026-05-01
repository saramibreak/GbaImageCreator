// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <nds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Opens Slot-2 (GBA cart) via Calico.
// Returns true on success; on success *out_rom16 is set to 0x08000000.
bool gba_cart_open(volatile const uint16_t **out_rom16);

// Closes Slot-2.
void gba_cart_close(void);

// Reads the header fields into out_hdr.
// Requires: cart open, and rom16 points to 0x08000000.
void gba_cart_read_header(volatile const uint16_t *rom16, tGBAHeader *out_hdr);

// Returns true if hdr looks like a valid GBA Game Pak header.
// This checks the Nintendo logo area, fixed 0x96 byte, and header complement.
bool gba_cart_header_is_valid(const tGBAHeader *hdr);

#ifdef __cplusplus
}
#endif
