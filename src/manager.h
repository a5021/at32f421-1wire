#ifndef MANAGER_H
#define MANAGER_H

#include <stdint.h>
#include <stdbool.h>

#include "at32f421_regs.h"

#ifdef __cplusplus
extern "C" {
#endif

_Static_assert(REG_ROMS + 8u * DEV_MAX <= REG_MAP_SIZE,
               "ROM map overflows the register file");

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

/* Shared register file, defined in manager.c and also visible to the I2C
 * bridge in app/i2c_slave.c through this declaration. */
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
