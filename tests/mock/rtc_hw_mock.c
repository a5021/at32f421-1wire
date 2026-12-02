#include <stdint.h>

#include "rtc_hw.h"
#include "rtc_hw_mock.h"

#define RTC_MAGIC 0x52544331u

static rtc_civil_t civil;
static bool hext_ok = true;
static bool civil_set_ok = true;
static bool backup_write_ok = true;
static uint32_t backup[4];
static uint32_t elapsed_ms;

void rtc_hw_mock_reset(void)
{
    hext_ok = true;
    civil_set_ok = true;
    backup_write_ok = true;
    backup[0] = 0u;
    backup[1] = 0u;
    backup[2] = 0u;
    backup[3] = 0u;
    elapsed_ms = 0u;
    civil.year = 2000u;
    civil.month = 1u;
    civil.day = 1u;
    civil.hour = 0u;
    civil.minute = 0u;
    civil.second = 0u;
}

void rtc_hw_mock_set_hext(bool ok)
{
    hext_ok = ok;
}

void rtc_hw_mock_set_civil_ok(bool ok)
{
    civil_set_ok = ok;
}

void rtc_hw_mock_set_backup_write_ok(bool ok)
{
    backup_write_ok = ok;
}

void rtc_hw_mock_set_civil(uint16_t year, uint8_t month, uint8_t day,
                           uint8_t hour, uint8_t minute, uint8_t second)
{
    civil.year = year;
    civil.month = month;
    civil.day = day;
    civil.hour = hour;
    civil.minute = minute;
    civil.second = second;
    elapsed_ms = 0u;
}

void rtc_hw_mock_advance(uint32_t ms)
{
    elapsed_ms += ms;
}

bool rtc_hw_hext_ok(void)
{
    return hext_ok;
}

bool rtc_hw_init(void)
{
    return hext_ok;
}

static void increment_second(void)
{
    static const uint8_t days[12] = {
        31u, 28u, 31u, 30u, 31u, 30u, 31u, 31u, 30u, 31u, 30u, 31u
    };
    uint8_t max_day = days[civil.month - 1u];

    if ((civil.month == 2u) && (((civil.year % 4u) == 0u) &&
        (((civil.year % 100u) != 0u) || ((civil.year % 400u) == 0u)))) {
        max_day = 29u;
    }
    if (++civil.second < 60u) {
        return;
    }
    civil.second = 0u;
    if (++civil.minute < 60u) {
        return;
    }
    civil.minute = 0u;
    if (++civil.hour < 24u) {
        return;
    }
    civil.hour = 0u;
    if (++civil.day <= max_day) {
        return;
    }
    civil.day = 1u;
    if (++civil.month <= 12u) {
        return;
    }
    civil.month = 1u;
    civil.year++;
}

bool rtc_hw_read(rtc_civil_t *out)
{
    static const uint8_t month_days[12] = {
        31u, 28u, 31u, 30u, 31u, 30u, 31u, 31u, 30u, 31u, 30u, 31u
    };
    uint8_t max_day;

    if (!hext_ok || (out == 0) || (civil.month == 0u) ||
        (civil.month > 12u) || (civil.day == 0u) ||
        (civil.hour > 23u) || (civil.minute > 59u) ||
        (civil.second > 59u) || (civil.year < 2000u) ||
        (civil.year > 2099u)) {
        return false;
    }
    max_day = month_days[civil.month - 1u];
    if ((civil.month == 2u) && ((civil.year % 4u) == 0u) &&
        (((civil.year % 100u) != 0u) || ((civil.year % 400u) == 0u))) {
        max_day = 29u;
    }
    if (civil.day > max_day) {
        return false;
    }
    while (elapsed_ms >= 1000u) {
        increment_second();
        elapsed_ms -= 1000u;
    }
    *out = civil;
    return true;
}

bool rtc_hw_set(const rtc_civil_t *value)
{
    if (!hext_ok || !civil_set_ok || (value == 0)) {
        return false;
    }
    civil = *value;
    elapsed_ms = 0u;
    return true;
}

bool rtc_hw_backup_read(uint32_t *magic, uint32_t *epoch, uint32_t *flags,
                        uint32_t *crc)
{
    if ((magic == 0) || (epoch == 0) || (flags == 0) || (crc == 0)) {
        return false;
    }
    *magic = backup[0];
    *epoch = backup[1];
    *flags = backup[2];
    *crc = backup[3];
    return true;
}

bool rtc_hw_backup_write(uint32_t epoch, uint32_t flags, uint32_t crc)
{
    if (!backup_write_ok) {
        return false;
    }
    backup[0] = RTC_MAGIC;
    backup[1] = epoch;
    backup[2] = flags;
    backup[3] = crc;
    return true;
}
