#ifndef MAP_CRC_SKIP_H
#define MAP_CRC_SKIP_H

#include <stdbool.h>
#include <stdint.h>

#include "manager.h"

/* Bytes excluded from the published map CRC.  One definition shared by the
 * firmware, the host tests and the RP2040 tester so the three copies cannot
 * drift apart (a drift shows up as a phantom map/scratchpad CRC failure). */
static inline bool map_crc_skip(uint32_t i)
{
    return (i == REG_FLAGS) || (i == REG_SEQ) || (i == REG_BANK) ||
           ((i >= REG_FRAMES) && (i <= REG_SPEED)) ||
           ((i >= REG_CMD) && (i <= REG_DIAG_REASON)) ||
           ((i >= REG_DIAG_GATE) && (i <= REG_DIAG_GATE_POS)) ||
           ((i >= REG_DIAG_START) && (i <= REG_DIAG_BUS)) ||
           ((i >= REG_DIAG_EARLY_NACK) && (i <= REG_DIAG_EARLY_NACK_POS)) ||
           ((i >= REG_DIAG_ABORT) && (i <= REG_DIAG_NACK_POS)) ||
           ((i >= REG_DIAG_OW_STATE) && (i <= REG_DIAG_MGR)) ||
           ((i >= REG_RTC_UNIX) && (i <= REG_LOG_DATA + 2u)) ||
           ((i >= REG_MAX_STEP) && (i <= REG_EEP_POLL));
}

#endif /* MAP_CRC_SKIP_H */
