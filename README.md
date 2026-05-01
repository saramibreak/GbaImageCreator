# GbaImageCreator

## Overview

GbaImageCreator is a Nintendo DS / DS Lite homebrew utility for reading a GBA cartridge inserted in Slot-2.

Use this tool only for cartridges or data that you have the legal right to back up or inspect. Do not distribute copyrighted ROM images.

## Important: launch method

For reliable SD card writing, launch this application through TWiLight Menu++.

Direct launch from the EZ-FLASH Parallel stock kernel is not recommended. In testing, the stock kernel / DLDI path can make `fwrite()` output randomly shift or corrupt data even when the write buffer is aligned and the write size is a multiple of 512 bytes.

Recommended launch path:

1. Install TWiLight Menu++ for flashcards.
2. Start TWiLight Menu++ from EZ-FLASH Parallel.
3. Launch `GbaImageCreator.nds` from TWiLight Menu++.

## Controls

- A     : Dump `.gba`
- Y     : Read header and estimate ROM size
- X     : Write boundary report `.txt`
- B     : Back from result/report screen
- START : Exit

## Requirements

- Nintendo DS or Nintendo DS Lite
- Slot-1 flash cart, tested with EZ-FLASH Parallel
- TWiLight Menu++
- microSD card formatted for the flash cart environment

## Development tools

- devkitPro
- libnds
- libfat

## License

This project is licensed under the Apache License, Version 2.0. See `LICENSE` for details.

## Disclaimer

This software is provided as-is, without warranty of any kind. Use it at your own risk.
