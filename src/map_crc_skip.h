#ifndef MAP_CRC_SKIP_H
#define MAP_CRC_SKIP_H

#include <stdbool.h>
#include <stdint.h>

#include "at32f421_regs.h"

/* Firmware-local name for the shared helper.  The authoritative definition
 * lives in protocol/at32f421_regs.h and is vendored by Linux. */
static inline bool map_crc_skip(uint32_t i)
{
    return at32_map_crc_skip(i);
}

#endif /* MAP_CRC_SKIP_H */
