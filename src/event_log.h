#ifndef EVENT_LOG_H
#define EVENT_LOG_H

#include <stdbool.h>
#include <stdint.h>

#define EVENT_LOG_CAPACITY      14u
#define EVENT_LOG_BLOB_SIZE     256u
#define EVENT_LOG_RECORD_SIZE   16u

#define EVENT_POWER_ON          1u
#define EVENT_WDT_RESET         2u
#define EVENT_SW_RESET          3u
#define EVENT_MGR_STALL         4u
#define EVENT_MGR_RECOVER       5u
#define EVENT_SYSTEM_RESET      6u
#define EVENT_I2C_FAULT         7u

#define EVENT_REASON_TIMEOUT    1u
#define EVENT_REASON_REPEAT     2u
#define EVENT_REASON_BUSERR     3u
#define EVENT_REASON_ARLOST     4u
#define EVENT_REASON_OUF        5u

void     event_log_init(uint8_t reset_cause);
void     event_log_add(uint8_t type, uint8_t manager_state, uint8_t reason,
                       uint8_t reset_cause, uint16_t cycle);
void     event_log_clear(void);
uint8_t  event_log_byte(uint16_t offset);
uint16_t event_log_count(void);
uint8_t  event_log_reset_count(void);
void     event_log_set_reset_count(uint8_t count);

#endif /* EVENT_LOG_H */
