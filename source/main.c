// SPDX-License-Identifier: Apache-2.0
#include "gba_cart.h"
#include "gba_size.h"
#include "gba_boundary.h"
#include <nds.h>
#include <fat.h>
#include <stdio.h>
#include <nds/arm9/cache.h>

static bool  g_sd_ok = false;

typedef enum {
    READ_CART_OK = 0,
    READ_CART_OPEN_FAILED,
    READ_CART_NO_VALID_HEADER,
    READ_CART_WRITE_FAILED
} ReadCartStatus;

static void print_main_menu(void) {
    consoleClear();
    iprintf("GbaImageCreator\n");
    iprintf("\n");
    iprintf("A     : Dump .gba\n");
    iprintf("Y     : Read GBA header + estimate ROM size\n");
    iprintf("X     : Write boundary report (.txt)\n");
    iprintf("START : Exit\n");
    iprintf("\n");
}

static void print_result_screen(const tGBAHeader *hdr, u32 rom_size, GbaRomSizeMethod method) {
    consoleClear();
    char maker[3] = {
        (char)(hdr->makercode & 0xFF),
        (char)((hdr->makercode >> 8) & 0xFF),
        0
    };
    iprintf("GBA cart\n");
    iprintf("Title : %.12s\n", hdr->title);
    iprintf("Code  : %.4s\n", hdr->gamecode);
    iprintf("Maker : %s\n", maker);
    iprintf("\n");
    iprintf("ROM size (est): ");
    gba_print_size_mib(rom_size);
    iprintf("Method: %s\n", gba_rom_size_method_str(method));
    iprintf("\n");
    iprintf("X: write boundary .txt   B: back\n");
}

static ReadCartStatus read_header_and_size(tGBAHeader *out_hdr, u32 *out_size, GbaRomSizeMethod *out_method) {
    volatile const u16 *rom16 = NULL;
    if (!gba_cart_open(&rom16)) {
        return READ_CART_OPEN_FAILED;
    }

    gba_cart_read_header(rom16, out_hdr);

    if (!gba_cart_header_is_valid(out_hdr)) {
        gba_cart_close();
        return READ_CART_NO_VALID_HEADER;
    }

    GbaRomSizeMethod method = GBA_ROM_SIZE_METHOD_FALLBACK;
    u32 size = gba_estimate_rom_size_bytes(rom16, &method);

    gba_cart_close();

    if (out_size) *out_size = size;
    if (out_method) *out_method = method;
    return READ_CART_OK;
}

static ReadCartStatus write_boundary_report_with_fresh_read(char *out_path, size_t out_path_cap) {
    volatile const u16 *rom16 = NULL;
    if (!gba_cart_open(&rom16)) {
        return READ_CART_OPEN_FAILED;
    }

    tGBAHeader hdr;
    gba_cart_read_header(rom16, &hdr);

    if (!gba_cart_header_is_valid(&hdr)) {
        gba_cart_close();
        return READ_CART_NO_VALID_HEADER;
    }

    GbaRomSizeMethod method = GBA_ROM_SIZE_METHOD_FALLBACK;
    u32 size = gba_estimate_rom_size_bytes(rom16, &method);

    bool ok = gba_boundary_write_report(out_path, out_path_cap, rom16, &hdr, size, method);

    gba_cart_close();
    return ok ? READ_CART_OK : READ_CART_WRITE_FAILED;
}

static bool physical_verify_dump(tGBAHeader* hdr, u32 cart_size) {
    char path[160] = {0};
    snprintf(path, sizeof(path), "fat:/%.12s_%.4s.gba", hdr->title, hdr->gamecode);

    const u32 chunk_size = 64 * 1024;
    uint8_t *bufGBA = (uint8_t*)memalign(32, chunk_size);
    uint8_t *bufVerify = (uint8_t*)memalign(32, chunk_size);
    
    u32 processed = 0;
    while (processed < cart_size) {
        u32 current_bytes = (cart_size - processed > chunk_size) ? chunk_size : (cart_size - processed);
        bool success = false;

        gbacartOpen();
        REG_EXMEMCNT &= ~0x4000;
        DC_InvalidateRange(bufGBA, current_bytes);
        memcpy(bufGBA, (void*)(0x08000000 + processed), current_bytes);
        gbacartClose();

        while (!success) {
            FILE *fpW = fopen(path, "rb+");
            if (!fpW) fpW = fopen(path, "wb");
            fseek(fpW, processed, SEEK_SET);
            fwrite(bufGBA, 1, current_bytes, fpW);
            fflush(fpW);
            fclose(fpW);
            fpW = NULL;

            FILE *fpR = fopen(path, "rb");
            fseek(fpR, processed, SEEK_SET);
            memset(bufVerify, 0, current_bytes);
            fread(bufVerify, 1, current_bytes, fpR);
            fclose(fpR);
            fpR = NULL;

            if (memcmp(bufGBA, bufVerify, current_bytes) == 0) {
                success = true;
            } else {
                iprintf("\nUnmatch at %08X\n", (int)processed);
            }
        }

        processed += current_bytes;
        iprintf("\rDumping: %ld / %ld KB", processed / 1024, cart_size / 1024);
    }
    iprintf("\nFinished\n");
    free(bufGBA);
    free(bufVerify);
    return true;
}

static void fat_init(void) {
    g_sd_ok = fatInitDefault();
    if (!g_sd_ok) {
        iprintf("fatInitDefault: NG (log disabled)\n");
        return;
    }
}

static void print_read_cart_status(ReadCartStatus st) {
    switch (st) {
        case READ_CART_OPEN_FAILED:
            iprintf("gbacartOpen() failed.\n");
            iprintf("(Slot-2 busy / owned by ARM7?)\n");
            break;
        case READ_CART_NO_VALID_HEADER:
            iprintf("No valid GBA cart detected.\n");
            iprintf("Insert a GBA Game Pak and retry.\n");
            break;
        case READ_CART_WRITE_FAILED:
            iprintf("Failed (FAT init? file open?)\n");
            break;
        default:
            iprintf("Unknown error.\n");
            break;
    }
}

int main(void) {
    consoleDemoInit();
    fat_init();
    defaultExceptionHandler();

    print_main_menu();

    tGBAHeader last_hdr;
    u32 last_size = 0;
    GbaRomSizeMethod last_method = GBA_ROM_SIZE_METHOD_FALLBACK;
    bool have_last = false;
    bool in_result = false;

    while (1) {
        scanKeys();
        int kd = keysDown();

        if (kd & KEY_START) {
            break;
        }

        if (!in_result) {
            if (kd & KEY_A || kd & KEY_Y) {
                ReadCartStatus st = read_header_and_size(&last_hdr, &last_size, &last_method);
                if (st != READ_CART_OK) {
                    consoleClear();
                    print_read_cart_status(st);
                    iprintf("Press B to return.\n");
                    while (1) {
                        scanKeys();
                        if (keysDown() & KEY_B) break;
                        swiWaitForVBlank();
                    }
                    print_main_menu();
                    continue;
                }
                have_last = true;
                in_result = true;
                if (kd & KEY_A) {
                    physical_verify_dump(&last_hdr, last_size);
                }
                else if (kd & KEY_Y) {
                    print_result_screen(&last_hdr, last_size, last_method);
                }
            } else if (kd & KEY_X) {
                consoleClear();
                iprintf("Writing boundary report...\n");
                char path[160] = {0};
                ReadCartStatus st = write_boundary_report_with_fresh_read(path, sizeof(path));
                if (st == READ_CART_OK) {
                    iprintf("OK\n%s\n", path);
                } else {
                    print_read_cart_status(st);
                }
                iprintf("\nPress B to return.\n");
                while (1) {
                    scanKeys();
                    if (keysDown() & KEY_B) break;
                    swiWaitForVBlank();
                }
                print_main_menu();
            }
        } else {
            // result screen
            if (kd & KEY_B) {
                in_result = false;
                print_main_menu();
            } else if (kd & KEY_X) {
                consoleClear();
                iprintf("Writing boundary report...\n");
                char path[160] = {0};
                ReadCartStatus st = write_boundary_report_with_fresh_read(path, sizeof(path));
                if (st == READ_CART_OK) {
                    iprintf("OK\n%s\n", path);
                } else {
                    print_read_cart_status(st);
                }
                iprintf("\nPress B to go back.\n");
                while (1) {
                    scanKeys();
                    if (keysDown() & KEY_B) break;
                    swiWaitForVBlank();
                }
                // re-show last result if we still have it
                if (have_last) {
                    print_result_screen(&last_hdr, last_size, last_method);
                } else {
                    in_result = false;
                    print_main_menu();
                }
            }
        }

        swiWaitForVBlank();
    }

    consoleClear();
    iprintf("Bye.\n");
    return 0;
}
