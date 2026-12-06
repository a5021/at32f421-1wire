#include <stdint.h>
#include <string.h>

#include "aux_regs.h"
#include "event_log.h"
#include "manager.h"
#include "rtc.h"

#define AUX_EVENT_SLOTS 8u

typedef struct {
    bool     used;
    uint8_t  type;
    uint8_t  state;
    uint8_t  reason;
    uint8_t  reset_cause;
    uint16_t cycle;
    uint16_t repeats;
} aux_event_t;

static aux_event_t pending_events[AUX_EVENT_SLOTS];
static uint8_t  aux_event_dropped;
static uint32_t rtc_write_value;
static uint8_t  rtc_write_count;
static bool     rtc_write_active;
static bool     rtc_dispatch_pending;
static uint32_t rtc_dispatch_value;
static uint32_t rtc_read_value;
static uint8_t  rtc_read_next;
static uint8_t  log_offset;

void aux_regs_init(void)
{
    memset(pending_events, 0, sizeof(pending_events));
    aux_event_dropped = 0u;
    rtc_write_value = 0u;
    rtc_write_count = 0u;
    rtc_write_active = false;
    rtc_dispatch_pending = false;
    rtc_dispatch_value = 0u;
    rtc_read_value = 0u;
    rtc_read_next = 0u;
    log_offset = 0u;
}

void aux_regs_on_address(void)
{
    rtc_write_active = false;
    rtc_write_count = 0u;
    rtc_write_value = 0u;
    rtc_dispatch_pending = false;
    rtc_read_next = 0u;
}

void aux_regs_on_stop(void)
{
    if (rtc_write_active && (rtc_write_count == 4u)) {
        rtc_dispatch_value = rtc_write_value;
        rtc_dispatch_pending = true;
    }
    rtc_write_active = false;
    rtc_write_count = 0u;
    rtc_write_value = 0u;
    rtc_read_next = 0u;
}

void aux_regs_abort(void)
{
    aux_regs_on_address();
}

void aux_regs_clear_pending(void)
{
    memset(pending_events, 0, sizeof(pending_events));
}

void aux_regs_dispatch_pending(void)
{
    if (rtc_dispatch_pending) {
        rtc_dispatch_pending = false;
        (void)rtc_set_time(rtc_dispatch_value);
    }
}

void aux_regs_poll(void)
{
    for (uint32_t i = 0u; i < AUX_EVENT_SLOTS; i++) {
        aux_event_t *event = &pending_events[i];

        if (!event->used) {
            continue;
        }
        event_log_add_ex(event->type, event->state, event->reason,
                         event->reset_cause, event->cycle, event->repeats);
        event->used = false;
        event->repeats = 0u;
    }
}

bool aux_regs_read(uint8_t addr, uint8_t *value)
{
    rtc_time_t now;

    if (value == 0) {
        return false;
    }
    if ((addr >= REG_RTC_UNIX) && (addr <= REG_RTC_UNIX + 3u)) {
        if (rtc_read_next == 0u) {
            rtc_snapshot(&now);
            rtc_read_value = now.unix_seconds;
        }
        *value = (uint8_t)(rtc_read_value >> ((addr - REG_RTC_UNIX) * 8u));
        rtc_read_next++;
        if (rtc_read_next >= 4u) {
            rtc_read_next = 0u;
        }
        return true;
    }
    if (addr == REG_RTC_STATUS) {
        *value = rtc_status();
        return true;
    }
    if ((addr >= REG_LOG_DATA) && (addr <= REG_LOG_DATA + 2u)) {
        *value = event_log_byte((uint16_t)(log_offset + addr - REG_LOG_DATA));
        return true;
    }
    return false;
}

bool aux_regs_write(uint8_t addr, uint8_t value)
{
    if ((addr >= REG_RTC_UNIX) && (addr <= REG_RTC_UNIX + 3u)) {
        if (addr == REG_RTC_UNIX) {
            rtc_write_active = true;
            rtc_write_count = 0u;
            rtc_write_value = 0u;
        }
        if (rtc_write_active) {
            rtc_write_value |= (uint32_t)value << ((addr - REG_RTC_UNIX) * 8u);
            rtc_write_count++;
        }
        return true;
    }
    if (addr == REG_LOG_OFFSET) {
        log_offset = value;
        return true;
    }
    return false;
}

void aux_regs_post_event(uint8_t type, uint8_t manager_state, uint8_t reason,
                         uint8_t reset_cause, uint16_t cycle)
{
    for (uint32_t i = 0u; i < AUX_EVENT_SLOTS; i++) {
        aux_event_t *event = &pending_events[i];

        if (event->used && (event->type == type) &&
            (event->state == manager_state) && (event->reason == reason) &&
            (event->reset_cause == reset_cause) && (event->cycle == cycle)) {
            if (event->repeats != 0xFFFFu) {
                event->repeats++;
            }
            return;
        }
    }
    for (uint32_t i = 0u; i < AUX_EVENT_SLOTS; i++) {
        aux_event_t *event = &pending_events[i];

        if (!event->used) {
            event->used = true;
            event->type = type;
            event->state = manager_state;
            event->reason = reason;
            event->reset_cause = reset_cause;
            event->cycle = cycle;
            event->repeats = 1u;
            return;
        }
    }
    /* The 256-byte map has no free byte, so this counter is internal;
     * tests/test_aux_regs.c checks that it increments. */
    if (aux_event_dropped != 0xFFu) {
        aux_event_dropped++;
    }
}

uint8_t aux_regs_dropped(void)
{
    return aux_event_dropped;
}

void aux_regs_log_system_reset(uint8_t manager_state, uint16_t cycle)
{
    event_log_add(EVENT_SYSTEM_RESET, manager_state, EVENT_REASON_REPEAT,
                  HEALTH_SW_RESET, cycle);
}
