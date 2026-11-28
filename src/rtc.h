#ifndef RTC_H
#define RTC_H

#include <stdbool.h>
#include <stdint.h>

#define RTC_UNIX_MIN            946684800u   /* 2000-01-01 00:00:00 UTC */
#define RTC_UNIX_MAX            4102444799u   /* 2099-12-31 23:59:59 UTC */

#define RTC_STATUS_SET          0x01u
#define RTC_STATUS_VALID        0x02u
#define RTC_STATUS_HEXT         0x04u
#define RTC_STATUS_STALE        0x08u
#define RTC_STATUS_ERROR        0x80u

typedef struct {
    uint32_t unix_seconds;
    uint32_t uptime_seconds;
    uint8_t  status;
} rtc_time_t;

void     rtc_init(void);
void     rtc_poll(uint32_t now_ms);
bool     rtc_set_time(uint32_t unix_seconds);
void     rtc_snapshot(rtc_time_t *out);
uint8_t  rtc_status(void);

#endif /* RTC_H */
