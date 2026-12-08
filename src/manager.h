#ifndef MANAGER_H
#define MANAGER_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Register-map constants shared with the I2C bridge in app/i2c_slave.c.
 */
#define REG_MAGIC               0x00u
#define REG_VERSION             0x01u
#define BRIDGE_MAP_VERSION      0x08u
#define REG_FLAGS               0x02u
#define REG_DEVICES             0x03u
#define REG_DS18B20             0x04u
#define REG_ERROR               0x05u
#define REG_CYCLE_L             0x06u
#define REG_CYCLE_H             0x07u
#define REG_SEQ                 0x08u
#define REG_FRAMES              0x09u   /* 0x09..0x0C, 32-bit LE */
#define REG_HEALTH              0x0Du
#define REG_ERR_BUS             0x0Eu
#define REG_SPEED               0x0Fu
#define REG_TEMP                0x10u
#define REG_TEMP_STATUS         0x30u
#define REG_EEPROM              0x40u
#define REG_EEPROM_STATUS       0x48u
#define REG_CMD                 0x60u
#define REG_SELECTED            0x61u
#define REG_FAULT               0x62u
#define REG_MAP_CRC_L           0x63u
#define REG_MAP_CRC_H           0x64u
#define REG_MGR                 0x65u
#define REG_STALL               0x66u   /* publish phase 0 max, us */
#define REG_STALL_STATE         0x67u   /* publish phase 1 max, us */
#define REG_STALL_P2            0x68u   /* publish phase 2 max, us */
#define REG_STALL_AVG           0x69u   /* publish phase 0/1/2 averages, us */
#define REG_DIAG_CRC_FFFF       0x6Cu   /* long reads stopped before byte 250 */
#define REG_DIAG_BUSY           0x6Du   /* tx_index of the last early STOP */
#define REG_DIAG_ACK            0x6Eu   /* reads decoded as writes (>8 bytes) */
#define REG_DIAG_REASON         0x6Fu   /* transmit underruns (OUF) */
#define REG_DIAG_GATE           0x49u   /* STOPF refused mid-transmit (live) */
#define REG_DIAG_GATE_POS       0x4Au   /* tx_index at the last refusal (live) */
#define REG_DIAG_START          0x4Cu   /* STARTF while a frame was open */
#define REG_DIAG_BUS            0x4Du   /* BUSERR while a frame was open */
#define REG_DIAG_EARLY_NACK     0x4Eu   /* ACKFAIL before the last map byte */
#define REG_DIAG_EARLY_NACK_POS 0x4Fu   /* tx_index of the last early NACK */
#define REG_DIAG_ABORT          0x50u   /* hardware frame aborts */
#define REG_DIAG_ABORT_POS      0x51u   /* tx_index of the last hardware abort */
#define REG_DIAG_NACK_POS       0x52u   /* tx_index of the last early NACK */
/* Live diagnostics for the ow_active / freeze investigation.  0x5C..0x5F are
 * free; 0x70..0x78 is the 9-byte scratchpad, so these must not live there. */
#define REG_DIAG_OW_STATE       0x5Cu   /* b0 ow_active, b1 forced_pullup, b2..b5 fault */
#define REG_DIAG_OW_REPROG      0x5Du   /* TMR1 reprogrammed while ow_active, sat. */
#define REG_DIAG_OW_PHASE       0x5Eu   /* low nibble sensor.phase, high sensor.stage */
#define REG_DIAG_MGR            0x5Fu   /* low nibble started flags, high read_dev */
#define REG_DIAG_OW_MGR         0x5Fu   /* bridge-viz name for the same byte */
#define REG_RTC_UNIX            0x53u   /* 0x53..0x56, Unix seconds, writable */
#define REG_RTC_STATUS          0x57u
#define REG_LOG_OFFSET          0x58u   /* writable byte offset into event log */
#define REG_LOG_DATA            0x59u   /* 0x59..0x5B, three-byte log window */
#define REG_MAX_STEP            0x79u   /* worst manager_poll, us, 16-bit LE */
#define REG_MAX_STEP_H          0x7Au
#define REG_MAX_STATE           0x7Bu   /* manager state of that call */
#define REG_OUF_POS             0x7Cu   /* tx_index when an underrun hit */
#define REG_OUF_PTR             0x7Du   /* reg_ptr at that moment */
#define REG_EEP_START           0x7Eu   /* worst ds2431_read_start, us */
#define REG_EEP_POLL            0x7Fu   /* worst ds2431_read_poll, us */
#define REG_SCRATCH             0x70u
#define REG_ROMS                0x80u
#define REG_MAP_SIZE            256u

/* Raw 1-Wire mailbox, visible in bank 1.  REG_BANK lives in the otherwise
 * reserved byte 0x4B; when it is 1, addresses 0x40..0x7F are the mailbox
 * instead of the published snapshot.  The mailbox is deliberately small and
 * single-outstanding: a host writes the request, polls MB_FLAGS, then reads
 * the reply.  TX is 20 bytes (REG_RAW_TX_MAX) and RX is 32 bytes (the engine
 * limit is 32). */
#define REG_BANK                0x4Bu
#define REG_RAW_BASE            0x40u
#define REG_RAW_CTRL            0x40u
#define REG_RAW_FLAGS           0x41u
#define REG_RAW_TX_LEN          0x42u
#define REG_RAW_RX_LEN          0x43u
#define REG_RAW_PULLUP_L        0x44u
#define REG_RAW_PULLUP_H        0x45u
#define REG_RAW_STATUS          0x46u
#define REG_RAW_TX              0x4Cu   /* 0x4B is REG_BANK, so TX starts after it */
#define REG_RAW_TX_MAX          20u
#define REG_RAW_RX              0x60u
#define REG_RAW_RX_MAX          32u
#define REG_RAW_MB_SIZE         64u

#define MB_CTRL_START           0x01u
#define MB_CTRL_STRONG          0x02u
#define MB_CTRL_NO_RESET        0x04u
#define MB_CTRL_RESET_ONLY      0x08u
#define MB_CTRL_PULLUP_ONLY     0x10u
#define MB_CTRL_SEARCH          0x20u
#define MB_CTRL_TOUCH           0x40u
#define MB_CTRL_RESET_AFTER     0x80u

#define MB_FLAG_BUSY            0x01u
#define MB_FLAG_DONE            0x02u
#define MB_FLAG_ERROR           0x04u
#define MB_FLAG_PRESENCE        0x08u
#define MB_FLAG_STRONG          0x10u
#define MB_FLAG_NO_PRESENCE     0x20u

#define FLAG_SEARCH_DONE        0x01u
#define FLAG_SEARCH_ERROR       0x02u
#define FLAG_BUSY               0x04u
#define FLAG_SNAPSHOT           0x08u
#define FLAG_EEPROM_OK          0x10u
#define FLAG_TEMP_ERROR         0x20u
#define FLAG_BUS_PARASITE       0x40u
#define FLAG_EEPROM_WRITE       0x80u   /* last CMD_EEPROM_WRITE succeeded */

/* REG_HEALTH sticky bits. b0..b2 come from I2C status flags, b3/b4 are
 * production-only recovery indicators, and b6/b7 latch WDT/software reset. */
#define HEALTH_BUSERR           0x01u
#define HEALTH_ARLOST           0x02u
#define HEALTH_OUF              0x04u
#define HEALTH_SDA_STUCK        0x08u   /* production: SDA stuck recovery */
#define HEALTH_RECOVERED        0x10u   /* production: recovery completed */
#define HEALTH_RECOVERY_FAILED  0x20u   /* production: SCL/SDA not released */
#define HEALTH_WDT_RESET        0x40u   /* latched from CRM.WDTRSTF at boot */
#define HEALTH_SW_RESET         0x80u   /* latched from CRM.SWRSTF at boot */

/* REG_FAULT codes: one shot, applied to the next transmitted byte. */
#define FAULT_BIT_FLIP          1u
#define FAULT_STRETCH           2u      /* reserved: not reliable on this slave */
#define FAULT_SKIP_BYTE         3u
#define FAULT_EXTRA_FRAME       4u
#define FAULT_DROP_FRAME        5u
#define FAULT_CURRENT           6u      /* strong pull-up during the transfer */
#define FAULT_EDGES             7u      /* 1-Wire burst during the transfer */
#define FAULT_STALL             8u      /* CPU stall in the middle of a read */
#define FAULT_ABORT             9u      /* cycle I2CEN during an active read */
#define FAULT_MGR_STALL         10u     /* force a manager watchdog stall */
#define FAULT_SYSTEM_RESET      11u     /* test RTC/log persistence across reset */
#define FAULT_UNLOCK_KEY        0xA5u
#define FAULT_UNLOCK_WINDOW_US  10000u

#define CMD_RESCAN              1u
#define CMD_REREAD_EEPROM       2u
#define CMD_CLEAR_COUNTERS      3u
#define CMD_PAUSE               4u
#define CMD_RESUME              5u
#define CMD_SYSTEM_RESET        6u      /* software reset, used by host drivers */
#define CMD_CLEAR_STALL         7u
#define CMD_CLEAR_LOG           8u
#define CMD_EEPROM_WRITE        9u      /* stage 8 data + block in raw TX */
#define CMD_PIO_READ            10u     /* DS2413 PIO read; result in raw RX */
#define CMD_PIO_WRITE           11u     /* DS2413 PIO write; value in raw TX */

#define EVENT_POWER_ON          1u
#define EVENT_WDT_RESET         2u
#define EVENT_SW_RESET          3u
#define EVENT_MGR_STALL         4u
#define EVENT_MGR_RECOVER       5u
#define EVENT_SYSTEM_RESET      6u
#define EVENT_I2C_FAULT         7u
#define EVENT_MGR_STALL_DETAIL  8u
#define EVENT_MGR_DMA_DETAIL    9u
#define EVENT_MGR_STATE_DETAIL  10u

#define EVENT_REASON_TIMEOUT    1u
#define EVENT_REASON_REPEAT     2u
#define EVENT_REASON_BUSERR     3u
#define EVENT_REASON_ARLOST     4u
#define EVENT_REASON_OUF        5u

#define DEV_MAX                 16u
_Static_assert(REG_ROMS + 8u * DEV_MAX <= REG_MAP_SIZE,
               "ROM map overflows the register file");

/* I2C banks.  Bank 0 is the published map, bank 1 the raw mailbox, bank 2
 * the DS18B20 scratchpad cache (read-only). */
#define REG_BANK_MAP             0u
#define REG_BANK_RAW             1u
#define REG_BANK_SCRATCH         2u

/* Bank 2 layout: 16 scratchpads in DS18B20 order, then CRC/valid/cycle. */
#define REG_SCRATCH_STRIDE       9u
#define REG_SCRATCH_BANK_SIZE    (DEV_MAX * REG_SCRATCH_STRIDE)
#define REG_SCRATCH_BANK_CRC_L   (REG_SCRATCH_BANK_SIZE + 0u)
#define REG_SCRATCH_BANK_CRC_H   (REG_SCRATCH_BANK_SIZE + 1u)
#define REG_SCRATCH_BANK_VALID_L (REG_SCRATCH_BANK_SIZE + 2u)
#define REG_SCRATCH_BANK_VALID_H (REG_SCRATCH_BANK_SIZE + 3u)
#define REG_SCRATCH_BANK_CYCLE_L (REG_SCRATCH_BANK_SIZE + 4u)
#define REG_SCRATCH_BANK_CYCLE_H (REG_SCRATCH_BANK_SIZE + 5u)
#define REG_SCRATCH_BANK_TOTAL   (REG_SCRATCH_BANK_SIZE + 6u)

enum {
    MGR_SEARCH = 0,
    MGR_CONVERT,
    MGR_READ,
    MGR_EEPROM,
    MGR_PUBLISH,
    MGR_WAIT,
    MGR_POWER,
    MGR_RAW,
    MGR_EEPROM_WRITE,
    MGR_PIO,
    MGR_PIO_SAMPLE
};

/* Shared register file, defined here but also visible to the I2C bridge
 * in app/i2c_slave.c through this declaration. */
extern uint8_t g_regs[REG_MAP_SIZE];

/* Initial state for a cold start. */
void manager_init(void);

/* Advance the 1-Wire manager state machine.  Call from the superloop
 * together with i2c_poll(). */
void manager_poll(void);
bool manager_watchdog_poll(uint32_t now_ms);
void manager_watchdog_set_scheduled(bool scheduled);
void manager_force_stall(void);

/* Called by the I2C bridge when a command is latched at STOP. */
void manager_command(uint8_t cmd);

/* Manager state, injected into REG_MGR at read time (diagnostics). */
uint8_t manager_state_reg(void);
uint16_t manager_cycle(void);
uint8_t manager_started_flags(void);
uint8_t manager_read_pos(void);
uint8_t manager_sensor_phase(void);
uint8_t manager_sensor_stage(void);
uint8_t manager_eeprom_phase(void);
uint8_t manager_eeprom_mode(void);

/* Publish-window diagnostics. */
bool manager_publish_busy(void);
uint8_t manager_crc_ffff_count(void);
const uint8_t *manager_map(void);
void manager_select(uint8_t idx);
uint32_t manager_eep_start_max(void);
uint32_t manager_eep_poll_max(void);

/* True while the I2C bridge is mid-transaction; overrides the weak stub
 * in manager.c on the real target. */
bool manager_i2c_busy(void);

/* Raw mailbox access, used by the I2C slave when REG_BANK == 1. */
uint8_t manager_scratch_read(uint8_t addr);
uint8_t manager_raw_read(uint8_t addr);
void manager_raw_write(uint8_t addr, uint8_t value);
bool manager_raw_active(void);
uint8_t manager_raw_phase(void);
bool manager_raw_start_pending(void);

/* Test helper: force the manager state (tests only). */
void manager_set_state_for_test(uint32_t state);

#ifdef __cplusplus
}
#endif

#endif /* MANAGER_H */







