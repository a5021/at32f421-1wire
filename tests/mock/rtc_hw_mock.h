#ifndef RTC_HW_MOCK_H
#define RTC_HW_MOCK_H

#include <stdbool.h>
#include <stdint.h>

void rtc_hw_mock_reset(void);
void rtc_hw_mock_set_hext(bool ok);
void rtc_hw_mock_advance(uint32_t ms);

#endif /* RTC_HW_MOCK_H */
