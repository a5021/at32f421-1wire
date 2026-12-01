#ifndef EVENT_LOG_H
#define EVENT_LOG_H

#include <stdbool.h>
#include <stdint.h>

#define EVENT_LOG_CRITICAL_CAPACITY  8u
#define EVENT_LOG_FAULT_CAPACITY     4u
#define EVENT_LOG_CAPACITY           12u
#define EVENT_LOG_BLOB_SIZE          256u
#define EVENT_LOG_RECORD_SIZE        18u
#define EVENT_LOG_VERSION            2u

void     event_log_init(uint8_t reset_cause);
void     event_log_add(uint8_t type, uint8_t manager_state, uint8_t reason,
                       uint8_t reset_cause, uint16_t cycle);
void     event_log_add_ex(uint8_t type, uint8_t manager_state, uint8_t reason,
                          uint8_t reset_cause, uint16_t cycle, uint16_t repeats);
void     event_log_clear(void);
uint8_t  event_log_byte(uint16_t offset);
uint16_t event_log_count(void);
uint8_t  event_log_reset_count(void);
void     event_log_set_reset_count(uint8_t count);

/* Test helper: write one blob byte to simulate a corrupted journal. */
void     event_log_corrupt_byte(uint16_t offset, uint8_t value);

#endif /* EVENT_LOG_H */
