#ifndef RTC_HW_H
#define RTC_HW_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t year;
    uint8_t  month;
    uint8_t  day;
    uint8_t  hour;
    uint8_t  minute;
    uint8_t  second;
} rtc_civil_t;

bool rtc_hw_init(void);
bool rtc_hw_read(rtc_civil_t *out);
bool rtc_hw_set(const rtc_civil_t *value);
bool rtc_hw_backup_read(uint32_t *magic, uint32_t *epoch, uint32_t *flags,
                        uint32_t *crc);
bool rtc_hw_backup_write(uint32_t epoch, uint32_t flags, uint32_t crc);
bool rtc_hw_hext_ok(void);

#endif /* RTC_HW_H */
