#include "test.h"
#include "aux_regs.h"
#include "event_log.h"
#include "manager.h"
#include "rtc.h"
#include "rtc_hw_mock.h"

static void reset_aux(void)
{
    rtc_hw_mock_reset();
    rtc_init();
    event_log_clear();
    aux_regs_init();
}

static void test_rtc_read_snapshot(void)
{
    static const uint32_t epoch = 1700000000u;

    reset_aux();
    TF_CHECK(rtc_set_time(epoch));
    aux_regs_on_address();
    for (uint32_t i = 0u; i < 4u; i++) {
        uint8_t value = 0u;

        TF_CHECK(aux_regs_read((uint8_t)(REG_RTC_UNIX + i), &value));
        TF_CHECK_EQ((uint8_t)(epoch >> (8u * i)), value);
    }

    /* One byte short of a full snapshot still reports the cached value. */
    aux_regs_on_address();
    for (uint8_t i = 0u; i < 3u; i++) {
        uint8_t value = 0u;

        TF_CHECK(aux_regs_read((uint8_t)(REG_RTC_UNIX + i), &value));
        TF_CHECK_EQ((uint8_t)(epoch >> (8u * i)), value);
    }
    {
        uint8_t status = 0u;

        TF_CHECK(aux_regs_read(REG_RTC_STATUS, &status));
        TF_CHECK_EQ(rtc_status(), status);
    }
}

static void test_rtc_write_staging(void)
{
    static const uint32_t epoch = 1700000001u;

    reset_aux();
    aux_regs_on_address();
    for (uint32_t i = 0u; i < 4u; i++) {
        TF_CHECK(aux_regs_write((uint8_t)(REG_RTC_UNIX + i),
                                (uint8_t)(epoch >> (8u * i))));
    }
    aux_regs_on_stop();
    aux_regs_dispatch_pending();
    TF_CHECK((rtc_status() & RTC_STATUS_SET) != 0u);

    /* An incomplete four-byte write is dropped. */
    reset_aux();
    aux_regs_on_address();
    for (uint8_t i = 0u; i < 3u; i++) {
        TF_CHECK(aux_regs_write((uint8_t)(REG_RTC_UNIX + i),
                                (uint8_t)(epoch >> (8u * i))));
    }
    aux_regs_on_stop();
    aux_regs_dispatch_pending();
    TF_CHECK((rtc_status() & RTC_STATUS_SET) == 0u);

    /* A new START cancels the staged value. */
    reset_aux();
    aux_regs_on_address();
    for (uint8_t i = 0u; i < 3u; i++) {
        TF_CHECK(aux_regs_write((uint8_t)(REG_RTC_UNIX + i),
                                (uint8_t)(epoch >> (8u * i))));
    }
    aux_regs_abort();
    aux_regs_on_stop();
    aux_regs_dispatch_pending();
    TF_CHECK((rtc_status() & RTC_STATUS_SET) == 0u);
}

static void test_log_window(void)
{
    uint8_t value = 0u;

    reset_aux();
    event_log_corrupt_byte(0xFEu, 0xA1u);
    event_log_corrupt_byte(0xFFu, 0xB2u);
    event_log_corrupt_byte(0x00u, 0xC3u);

    TF_CHECK(aux_regs_write(REG_LOG_OFFSET, 0xFEu));
    TF_CHECK(aux_regs_read(REG_LOG_DATA, &value));
    TF_CHECK_EQ(0xA1u, value);
    TF_CHECK(aux_regs_read((uint8_t)(REG_LOG_DATA + 1u), &value));
    TF_CHECK_EQ(0xB2u, value);
    TF_CHECK(aux_regs_read((uint8_t)(REG_LOG_DATA + 2u), &value));
    TF_CHECK_EQ(0xC3u, value);

    event_log_clear();
}

static void test_post_event_coalesces(void)
{
    reset_aux();
    aux_regs_post_event(EVENT_I2C_FAULT, 1u, 3u, 0u, 7u);
    aux_regs_post_event(EVENT_I2C_FAULT, 1u, 3u, 0u, 7u);
    aux_regs_post_event(EVENT_I2C_FAULT, 1u, 3u, 0u, 8u);
    aux_regs_poll();
    /* The journal keys records on type/state/reason/cause, so all three
     * pending events collapse into one record with a repeat count. */
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(3u, (uint16_t)(event_log_byte(32u + EVENT_LOG_CRITICAL_CAPACITY *
                                  EVENT_LOG_RECORD_SIZE + 14u) |
                               (event_log_byte(32u + EVENT_LOG_CRITICAL_CAPACITY *
                                  EVENT_LOG_RECORD_SIZE + 15u) << 8)));
}

static void test_post_event_slots(void)
{
    reset_aux();
    for (uint16_t i = 0u; i < 9u; i++) {
        aux_regs_post_event(EVENT_I2C_FAULT, 1u, 3u, 0u, i);
    }
    TF_CHECK_EQ(1u, aux_regs_dropped());
    aux_regs_poll();
    /* Only eight slots exist; the ninth distinct event is dropped. */
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(8u, (uint16_t)(event_log_byte(32u + EVENT_LOG_CRITICAL_CAPACITY *
                                  EVENT_LOG_RECORD_SIZE + 14u) |
                               (event_log_byte(32u + EVENT_LOG_CRITICAL_CAPACITY *
                                  EVENT_LOG_RECORD_SIZE + 15u) << 8)));
}

static void test_clear_pending(void)
{
    reset_aux();
    aux_regs_post_event(EVENT_I2C_FAULT, 1u, 3u, 0u, 7u);
    aux_regs_clear_pending();
    aux_regs_poll();
    TF_CHECK_EQ(0u, event_log_count());
}

static void test_read_rejects_non_aux(void)
{
    uint8_t value = 0u;

    reset_aux();
    TF_CHECK(!aux_regs_read(0x00u, &value));
    TF_CHECK(!aux_regs_read(REG_TEMP, &value));
    TF_CHECK(!aux_regs_read(REG_LOG_OFFSET, &value));
    TF_CHECK(!aux_regs_read(REG_RTC_UNIX, 0));
    TF_CHECK(!aux_regs_write(REG_TEMP, 1u));
}

static void test_log_system_reset(void)
{
    reset_aux();
    aux_regs_log_system_reset(2u, 5u);
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(EVENT_SYSTEM_RESET, event_log_byte(32u + 8u));
}

void test_aux_regs_run(void)
{
    test_rtc_read_snapshot();
    test_rtc_write_staging();
    test_log_window();
    test_post_event_coalesces();
    test_post_event_slots();
    test_clear_pending();
    test_read_rejects_non_aux();
    test_log_system_reset();
}
