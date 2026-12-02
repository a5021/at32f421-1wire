#include "test.h"
#include "rtc.h"
#include "rtc_hw_mock.h"

void test_rtc_run(void)
{
    rtc_time_t now;

    rtc_hw_mock_reset();
    rtc_init();
    rtc_poll(0u);
    rtc_snapshot(&now);
    TF_CHECK_EQ(0u, now.unix_seconds);
    TF_CHECK_EQ(0u, now.uptime_seconds);
    TF_CHECK_EQ(0u, now.status);

    TF_CHECK(!rtc_set_time(RTC_UNIX_MIN - 1u));
    TF_CHECK(rtc_set_time(951782400u));    /* 2000-02-29 00:00:00 UTC */
    rtc_hw_mock_advance(1500u);
    rtc_poll(1500u);
    rtc_snapshot(&now);
    TF_CHECK_EQ(951782401u, now.unix_seconds);
    TF_CHECK_EQ(1u, now.uptime_seconds);
    TF_CHECK_EQ(RTC_STATUS_SET | RTC_STATUS_VALID | RTC_STATUS_HEXT,
                now.status);

    /* A system reset keeps the ERTC backup state and calendar running. */
    rtc_init();
    rtc_hw_mock_advance(2000u);
    rtc_poll(2000u);
    rtc_snapshot(&now);
    TF_CHECK_EQ(951782403u, now.unix_seconds);
    TF_CHECK((now.status & RTC_STATUS_SET) != 0u);
    TF_CHECK((now.status & RTC_STATUS_VALID) != 0u);

    /* HEXT loss invalidates the source but uptime extrapolation keeps time. */
    rtc_hw_mock_set_hext(false);
    rtc_hw_mock_advance(1500u);
    rtc_poll(3500u);
    rtc_snapshot(&now);
    TF_CHECK_EQ(951782404u, now.unix_seconds);
    TF_CHECK((now.status & RTC_STATUS_STALE) != 0u);
    TF_CHECK((now.status & RTC_STATUS_VALID) == 0u);
    TF_CHECK((now.status & RTC_STATUS_HEXT) == 0u);

    rtc_hw_mock_set_hext(true);
    rtc_hw_mock_advance(1000u);
    rtc_poll(4500u);
    rtc_snapshot(&now);
    TF_CHECK((now.status & RTC_STATUS_VALID) != 0u);
    TF_CHECK((now.status & RTC_STATUS_STALE) == 0u);

    /* Impossible calendar dates are rejected instead of normalized. */
    rtc_hw_mock_set_civil(2024u, 2u, 31u, 0u, 0u, 0u);
    rtc_poll(5000u);
    rtc_snapshot(&now);
    TF_CHECK((now.status & RTC_STATUS_VALID) == 0u);
    TF_CHECK((now.status & RTC_STATUS_STALE) != 0u);

    rtc_hw_mock_set_civil(2024u, 2u, 29u, 23u, 59u, 59u);
    rtc_poll(5000u);
    rtc_snapshot(&now);
    TF_CHECK((now.status & RTC_STATUS_VALID) != 0u);
    TF_CHECK((now.status & RTC_STATUS_STALE) == 0u);

    rtc_hw_mock_set_civil(2023u, 2u, 29u, 0u, 0u, 0u);
    rtc_poll(5000u);
    rtc_snapshot(&now);
    TF_CHECK((now.status & RTC_STATUS_VALID) == 0u);
    TF_CHECK((now.status & RTC_STATUS_STALE) != 0u);

    /* The 32-bit millisecond tick wraps without breaking uptime. */
    rtc_init();
    rtc_poll(0xFFFFFFF0u);
    rtc_poll(0x00000420u);
    rtc_snapshot(&now);
    TF_CHECK_EQ(4294968u, now.uptime_seconds);

    /* Without HEXT the set fails, the error bit is latched and the clock
     * stays unset. */
    rtc_hw_mock_reset();
    rtc_hw_mock_set_hext(false);
    rtc_init();
    TF_CHECK(!rtc_set_time(1700000000u));
    TF_CHECK((rtc_status() & RTC_STATUS_ERROR) != 0u);
    TF_CHECK((rtc_status() & RTC_STATUS_SET) == 0u);
    rtc_snapshot(&now);
    TF_CHECK_EQ(0u, now.unix_seconds);
    TF_CHECK((now.status & RTC_STATUS_HEXT) == 0u);
    TF_CHECK((now.status & RTC_STATUS_VALID) == 0u);

    rtc_hw_mock_set_hext(true);
    rtc_init();
    TF_CHECK(rtc_set_time(1700000000u));
    TF_CHECK((rtc_status() & RTC_STATUS_ERROR) == 0u);

    /* A failed backup write rejects the set and keeps the error latched. */
    rtc_hw_mock_reset();
    rtc_init();
    rtc_hw_mock_set_backup_write_ok(false);
    TF_CHECK(!rtc_set_time(1700000000u));
    TF_CHECK((rtc_status() & RTC_STATUS_ERROR) != 0u);
    TF_CHECK((rtc_status() & RTC_STATUS_SET) == 0u);
    rtc_hw_mock_set_backup_write_ok(true);
    TF_CHECK(rtc_set_time(1700000000u));
    TF_CHECK((rtc_status() & RTC_STATUS_ERROR) == 0u);
    TF_CHECK((rtc_status() & RTC_STATUS_SET) != 0u);

    /* A failed calendar write rejects the set the same way. */
    rtc_hw_mock_reset();
    rtc_init();
    rtc_hw_mock_set_civil_ok(false);
    TF_CHECK(!rtc_set_time(1700000000u));
    TF_CHECK((rtc_status() & RTC_STATUS_ERROR) != 0u);
    TF_CHECK((rtc_status() & RTC_STATUS_SET) == 0u);
    rtc_hw_mock_set_civil_ok(true);
    TF_CHECK(rtc_set_time(1700000000u));
    TF_CHECK((rtc_status() & RTC_STATUS_SET) != 0u);

    rtc_snapshot(0);
    TF_CHECK((rtc_status() & RTC_STATUS_SET) != 0u);
}
