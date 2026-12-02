#ifndef RTC_HW_MOCK_H
#define RTC_HW_MOCK_H

#include <stdbool.h>
#include <stdint.h>

void rtc_hw_mock_reset(void);
void rtc_hw_mock_set_hext(bool ok);
void rtc_hw_mock_set_civil_ok(bool ok);
void rtc_hw_mock_set_backup_write_ok(bool ok);
void rtc_hw_mock_set_civil(uint16_t year, uint8_t month, uint8_t day,
                           uint8_t hour, uint8_t minute, uint8_t second);
void rtc_hw_mock_advance(uint32_t ms);

#endif /* RTC_HW_MOCK_H */
