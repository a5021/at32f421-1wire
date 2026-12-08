#include <stdint.h>

#include "at32f421_decode.h"
#include "rtc.h"
#include "rtc_hw.h"

#ifdef __arm__
#include "at32f421.h"
#include "clock.h"
#endif

#define RTC_MAGIC               0x52544331u
#define RTC_BACKUP_SET          0x00000001u

static bool     hw_ready;
static bool     time_set;
static bool     time_valid;
static bool     time_stale;
static bool     set_error;
static uint32_t backup_epoch;
static uint32_t sw_epoch;
static uint32_t sw_last_ms;
static uint32_t current_ms;
static uint32_t last_tick_ms;
static uint64_t uptime_ms;
static volatile uint32_t rtc_last_set_us;

static int32_t days_from_civil(int32_t year, uint32_t month, uint32_t day)
{
    int32_t y;
    int32_t era;
    uint32_t yoe;
    uint32_t doy;
    uint32_t doe;

    y = year - ((month <= 2u) ? 1 : 0);
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = (uint32_t)(y - era * 400);
    doy = (153u * (month + ((month > 2u) ? (uint32_t)-3 : 9u)) + 2u) / 5u +
          day - 1u;
    doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int32_t)doe - 719468;
}

static void civil_from_days(int32_t days, int32_t *year, uint32_t *month,
                            uint32_t *day)
{
    int32_t era;
    uint32_t doe;
    uint32_t yoe;
    uint32_t doy;
    uint32_t mp;

    days += 719468;
    era = (days >= 0 ? days : days - 146096) / 146097;
    doe = (uint32_t)(days - era * 146097);
    yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    *year = (int32_t)yoe + era * 400;
    doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    mp = (5u * doy + 2u) / 153u;
    *day = doy - (153u * mp + 2u) / 5u + 1u;
    *month = mp + ((mp < 10u) ? 3u : (uint32_t)-9);
    *year += ((*month <= 2u) ? 1 : 0);
}

static uint32_t civil_to_unix(const rtc_civil_t *civil)
{
    int32_t days = days_from_civil((int32_t)civil->year, civil->month, civil->day);
    int64_t seconds = (int64_t)days * 86400 + (int64_t)civil->hour * 3600 +
                      (int64_t)civil->minute * 60 + civil->second;

    return (uint32_t)seconds;
}

static void unix_to_civil(uint32_t seconds, rtc_civil_t *civil)
{
    int32_t days = (int32_t)(seconds / 86400u);
    int32_t year;
    uint32_t month;
    uint32_t day;
    uint32_t within = seconds % 86400u;

    civil_from_days(days, &year, &month, &day);
    civil->year = (uint16_t)year;
    civil->month = (uint8_t)month;
    civil->day = (uint8_t)day;
    civil->hour = (uint8_t)(within / 3600u);
    civil->minute = (uint8_t)((within % 3600u) / 60u);
    civil->second = (uint8_t)(within % 60u);
}

static uint16_t backup_crc(uint32_t epoch, uint32_t flags)
{
    uint8_t bytes[8];

    bytes[0] = (uint8_t)epoch;
    bytes[1] = (uint8_t)(epoch >> 8);
    bytes[2] = (uint8_t)(epoch >> 16);
    bytes[3] = (uint8_t)(epoch >> 24);
    bytes[4] = (uint8_t)flags;
    bytes[5] = (uint8_t)(flags >> 8);
    bytes[6] = (uint8_t)(flags >> 16);
    bytes[7] = (uint8_t)(flags >> 24);
    return at32_crc16_maxim(bytes, sizeof(bytes));
}

/* Retained for debugger inspection of the blocking ERTC update path. */
static void rtc_note_set_duration(uint32_t start)
{
#ifdef __arm__
    uint32_t hz = clock_ahb_hz();
    uint32_t cycles = DWT->CYCCNT - start;

    rtc_last_set_us = (hz != 0u) ? cycles / (hz / 1000000u) : cycles;
#else
    (void)start;
#endif
}

void rtc_poll(uint32_t now_ms)
{
    rtc_civil_t civil;

    current_ms = now_ms;
    uptime_ms += (uint32_t)(now_ms - last_tick_ms);
    last_tick_ms = now_ms;
    if (!time_set) {
        time_valid = false;
        time_stale = false;
        return;
    }
    if (hw_ready && rtc_hw_hext_ok() && rtc_hw_read(&civil)) {
        sw_epoch = civil_to_unix(&civil);
        sw_last_ms = now_ms;
        time_valid = true;
        time_stale = false;
    } else {
        time_valid = false;
        time_stale = true;
    }
}

void rtc_init(void)
{
    uint32_t magic = 0u;
    uint32_t epoch = 0u;
    uint32_t flags = 0u;
    uint32_t crc = 0u;
    uint32_t stored_crc = 0u;
    bool backup_valid = false;

    hw_ready = rtc_hw_init();
    if (hw_ready && rtc_hw_backup_read(&magic, &epoch, &flags, &stored_crc)) {
        crc = backup_crc(epoch, flags);
        backup_valid = (magic == RTC_MAGIC) && (crc == stored_crc) &&
                       (((flags & RTC_BACKUP_SET) == 0u) ||
                        ((epoch >= RTC_UNIX_MIN) && (epoch <= RTC_UNIX_MAX)));
    }
    if (!backup_valid && hw_ready) {
        epoch = 0u;
        flags = 0u;
        crc = backup_crc(epoch, flags);
        (void)rtc_hw_backup_write(epoch, flags, crc);
    }
    backup_epoch = epoch;
    time_set = (flags & RTC_BACKUP_SET) != 0u;
    time_valid = false;
    time_stale = false;
    set_error = false;
    sw_epoch = backup_epoch;
    sw_last_ms = 0u;
    current_ms = 0u;
    last_tick_ms = 0u;
    uptime_ms = 0u;
    rtc_poll(0u);
}

__attribute__((noinline)) bool rtc_set_time(uint32_t unix_seconds)
{
    rtc_civil_t civil;
    uint32_t flags;
    uint16_t crc;
    uint32_t started = 0u;

#ifdef __arm__
    started = DWT->CYCCNT;
#endif
    set_error = true;
    if (!hw_ready || (unix_seconds < RTC_UNIX_MIN) ||
        (unix_seconds > RTC_UNIX_MAX)) {
        rtc_note_set_duration(started);
        return false;
    }
    unix_to_civil(unix_seconds, &civil);
    if (!rtc_hw_set(&civil)) {
        rtc_note_set_duration(started);
        return false;
    }
    flags = RTC_BACKUP_SET;
    crc = backup_crc(unix_seconds, flags);
    if (!rtc_hw_backup_write(unix_seconds, flags, crc)) {
        rtc_note_set_duration(started);
        return false;
    }
    backup_epoch = unix_seconds;
    sw_epoch = unix_seconds;
    sw_last_ms = current_ms;
    time_set = true;
    time_valid = true;
    time_stale = false;
    set_error = false;
    rtc_note_set_duration(started);
    return true;
}

void rtc_snapshot(rtc_time_t *out)
{
    if (out == 0) {
        return;
    }
    out->uptime_seconds = (uint32_t)(uptime_ms / 1000u);
    out->unix_seconds = 0u;
    out->status = 0u;
    if (time_set) {
        out->unix_seconds = sw_epoch +
                            (uint32_t)((current_ms - sw_last_ms) / 1000u);
        out->status |= RTC_STATUS_SET;
        if (time_valid) {
            out->status |= RTC_STATUS_VALID;
        }
        if (time_stale) {
            out->status |= RTC_STATUS_STALE;
        }
        if (hw_ready && rtc_hw_hext_ok()) {
            out->status |= RTC_STATUS_HEXT;
        }
    }
    if (set_error) {
        out->status |= RTC_STATUS_ERROR;
    }
}

uint8_t rtc_status(void)
{
    rtc_time_t snapshot;

    rtc_snapshot(&snapshot);
    return snapshot.status;
}
