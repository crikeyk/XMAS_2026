#pragma once

#include "pico.h"

/* The RP2354 has 2 MB of flash, set in CMakeLists.txt. The program lives at
 * the start. The CANDYCANE drive is the rest, so a later UF2 update does not
 * wipe message.txt. Flash past the end of the chip wraps back onto the start,
 * so the drive must never be larger than what is left. */
#define FS_FLASH_OFFSET (1024u * 1024u)
#define FS_FLASH_SIZE   ((uint32_t)PICO_FLASH_SIZE_BYTES - FS_FLASH_OFFSET)
#define FS_BLOCK        512u

_Static_assert(FS_FLASH_OFFSET + FS_FLASH_SIZE == (uint32_t)PICO_FLASH_SIZE_BYTES,
               "the drive must end at the end of the flash");
_Static_assert(FS_FLASH_SIZE % 4096u == 0, "the drive is whole erase blocks");
