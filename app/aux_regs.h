#ifndef AUX_REGS_H
#define AUX_REGS_H

#include <stdbool.h>
#include <stdint.h>

void aux_regs_init(void);
void aux_regs_on_address(void);
void aux_regs_on_stop(void);
void aux_regs_abort(void);
void aux_regs_clear_pending(void);
void aux_regs_dispatch_pending(void);
void aux_regs_poll(void);
bool aux_regs_read(uint8_t addr, uint8_t *value);
bool aux_regs_write(uint8_t addr, uint8_t value);
void aux_regs_post_event(uint8_t type, uint8_t manager_state, uint8_t reason,
                         uint8_t reset_cause, uint16_t cycle);
uint8_t aux_regs_dropped(void);
void aux_regs_log_system_reset(uint8_t manager_state, uint16_t cycle);

#endif /* AUX_REGS_H */
