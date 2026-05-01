// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "gba_cart.h"
#include "gba_size.h"
#include <nds.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Writes a boundary report to FAT (SD) as a text file.
// - Initializes FAT on demand.
// - Writes header info, estimated size/method, and boundary probes @8MiB/@16MiB.
// Returns true on success; out_path (if non-null) receives the written file path.
bool gba_boundary_write_report(char *out_path,
                              size_t out_path_cap,
                              volatile const uint16_t *rom16,
                              const tGBAHeader *hdr,
                              uint32_t rom_size,
                              GbaRomSizeMethod method);

#ifdef __cplusplus
}
#endif
