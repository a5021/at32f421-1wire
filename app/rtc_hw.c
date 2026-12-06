#include <stdint.h>

#include "at32f421.h"
#include "rtc_hw.h"

#define RTC_MAGIC               0x52544331u

#define PWC_CTRL                (*(volatile uint32_t *)(PWC_BASE + 0x00u))
#define ERTC_TIME               (*(volatile uint32_t *)(ERTC_BASE + 0x00u))
#define ERTC_DATE               (*(volatile uint32_t *)(ERTC_BASE + 0x04u))
#define ERTC_CTRL               (*(volatile uint32_t *)(ERTC_BASE + 0x08u))
#define ERTC_STS                (*(volatile uint32_t *)(ERTC_BASE + 0x0Cu))
#define ERTC_DIV                (*(volatile uint32_t *)(ERTC_BASE + 0x10u))
#define ERTC_WP                 (*(volatile uint32_t *)(ERTC_BASE + 0x24u))
#define ERTC_DT1                (*(volatile uint32_t *)(ERTC_BASE + 0x50u))
#define ERTC_DT2                (*(volatile uint32_t *)(ERTC_BASE + 0x54u))
#define ERTC_DT3                (*(volatile uint32_t *)(ERTC_BASE + 0x58u))
#define ERTC_DT4                (*(volatile uint32_t *)(ERTC_BASE + 0x5Cu))

#define ERTC_IMF                0x00000040u
#define ERTC_UPDF               0x00000020u
#define ERTC_DIVA_124           124u
#define ERTC_DIVB_1999          1999u

static uint8_t to_bcd(uint8_t value)
{
    return (uint8_t)(((value / 10u) << 4) | (value % 10u));
}

static uint8_t from_bcd(uint8_t value)
{
    return (uint8_t)(((value >> 4) * 10u) + (value & 0x0Fu));
}

static uint8_t days_in_month(uint16_t year, uint8_t month)
{
    static const uint8_t month_days[12] = {
        31u, 28u, 31u, 30u, 31u, 30u, 31u, 31u, 30u, 31u, 30u, 31u
    };
    uint8_t days;

    if ((month == 0u) || (month > 12u)) {
        return 0u;
    }
    days = month_days[month - 1u];
    if ((month == 2u) && ((year % 4u) == 0u) &&
        (((year % 100u) != 0u) || ((year % 400u) == 0u))) {
        days = 29u;
    }
    return days;
}

static void unlock(void)
{
    ERTC_WP = 0xCAu;
    ERTC_WP = 0x53u;
}

static void lock(void)
{
    ERTC_WP = 0xFFu;
}

static bool enter_init(void)
{
    uint32_t guard = 100000u;

    ERTC_STS = 0xFFFFFFFFu;
    while (((ERTC_STS & ERTC_IMF) == 0u) && (guard != 0u)) {
        guard--;
    }
    return (ERTC_STS & ERTC_IMF) != 0u;
}

static void exit_init(void)
{
    ERTC_STS = 0xFFFFFF7Fu;
}

static bool wait_update(void)
{
    uint32_t guard = 100000u;
    uint32_t imen = ERTC_STS & 0x00000080u;

    ERTC_STS = (uint32_t)~(ERTC_UPDF | 0x00000080u) | imen;
    while (((ERTC_STS & ERTC_UPDF) == 0u) && (guard != 0u)) {
        guard--;
    }
    return (ERTC_STS & ERTC_UPDF) != 0u;
}

bool rtc_hw_hext_ok(void)
{
    return (CRM->ctrl_bit.hextstbl != 0u) &&
           (CRM->cfg_bit.sclksts == 2u);
}

bool rtc_hw_init(void)
{
    uint32_t magic;

    if (!rtc_hw_hext_ok()) {
        return false;
    }
    CRM->apb1en_bit.pwcen = 1u;
    PWC_CTRL |= (1u << 8);                    /* BPWEN */
    if (CRM->bpdc_bit.ertcsel == 0u) {        /* not selected yet */
        CRM->bpdc_bit.ertcsel = 3u;           /* HEXT/32 */
    } else if (CRM->bpdc_bit.ertcsel != 3u) {
        return false;
    }
    CRM->bpdc_bit.ertcen = 1u;

    unlock();
    if ((ERTC_STS & ERTC_IMF) != 0u) {
        exit_init();
        (void)wait_update();
    }
    magic = ERTC_DT1;
    if (magic != RTC_MAGIC) {
        if (!enter_init()) {
            lock();
            return false;
        }
        ERTC_DIV = ERTC_DIVB_1999 | (ERTC_DIVA_124 << 16);
        ERTC_TIME = 0u;
        ERTC_DATE = to_bcd(0u) | (to_bcd(1u) << 8) | (1u << 13) |
                    (to_bcd(0u) << 16);
        exit_init();
        if (!wait_update()) {
            lock();
            return false;
        }
        /* Mark the hardware clock as initialized even if the backup CRC is
         * rewritten later by rtc_init(). */
        ERTC_DT1 = RTC_MAGIC;
    }
    lock();
    return true;
}

bool rtc_hw_read(rtc_civil_t *out)
{
    uint32_t time;
    uint32_t date;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint8_t day;
    uint8_t month;
    uint8_t year;
    uint16_t full_year;
    uint8_t max_day;

    if ((out == 0) || !rtc_hw_hext_ok()) {
        return false;
    }
    (void)ERTC_STS;
    time = ERTC_TIME;
    date = ERTC_DATE;
    hour = from_bcd((uint8_t)((time >> 16) & 0x3Fu));
    minute = from_bcd((uint8_t)((time >> 8) & 0x7Fu));
    second = from_bcd((uint8_t)(time & 0x7Fu));
    day = from_bcd((uint8_t)(date & 0x3Fu));
    month = from_bcd((uint8_t)((date >> 8) & 0x1Fu));
    year = from_bcd((uint8_t)((date >> 16) & 0xFFu));
    if ((hour > 23u) || (minute > 59u) || (second > 59u) ||
        (day == 0u) || (month == 0u) || (month > 12u) || (year > 99u)) {
        return false;
    }
    full_year = (uint16_t)(2000u + year);
    max_day = days_in_month(full_year, month);
    if (day > max_day) {
        return false;
    }
    out->year = (uint16_t)(2000u + year);
    out->month = month;
    out->day = day;
    out->hour = hour;
    out->minute = minute;
    out->second = second;
    return true;
}

bool rtc_hw_set(const rtc_civil_t *value)
{
    uint32_t time;
    uint32_t date;
    uint8_t max_day;
    bool ok;

    if ((value == 0) || (value->year < 2000u) || (value->year > 2099u) ||
        (value->month == 0u) || (value->month > 12u) ||
        (value->day == 0u) || (value->hour > 23u) ||
        (value->minute > 59u) || (value->second > 59u) ||
        !rtc_hw_hext_ok()) {
        return false;
    }
    max_day = days_in_month(value->year, value->month);
    if ((max_day == 0u) || (value->day > max_day)) {
        return false;
    }
    unlock();
    if (!enter_init()) {
        lock();
        return false;
    }
    time = to_bcd(value->second) | (to_bcd(value->minute) << 8) |
           (to_bcd(value->hour) << 16);
    date = to_bcd(value->day) | (to_bcd(value->month) << 8) | (1u << 13) |
           (to_bcd((uint8_t)(value->year - 2000u)) << 16);
    ERTC_TIME = time;
    ERTC_DATE = date;
    exit_init();
    ok = wait_update();
    lock();
    return ok;
}

bool rtc_hw_backup_read(uint32_t *magic, uint32_t *epoch, uint32_t *flags,
                        uint32_t *crc)
{
    if ((magic == 0) || (epoch == 0) || (flags == 0) || (crc == 0)) {
        return false;
    }
    *magic = ERTC_DT1;
    *epoch = ERTC_DT2;
    *flags = ERTC_DT3;
    *crc = ERTC_DT4;
    return true;
}

bool rtc_hw_backup_write(uint32_t epoch, uint32_t flags, uint32_t crc)
{
    bool ok;

    /* ERTC_WP protects the backup registers too: unlock first.  The magic is
     * written last so a partial update is never treated as valid. */
    unlock();
    ERTC_DT2 = epoch;
    ERTC_DT3 = flags;
    ERTC_DT4 = crc;
    ERTC_DT1 = RTC_MAGIC;
    /* Read back the commit marker and CRC; a protected/locked write would
     * leave the old values here. */
    ok = (ERTC_DT1 == RTC_MAGIC) && (ERTC_DT4 == crc);
    lock();
    return ok;
}
