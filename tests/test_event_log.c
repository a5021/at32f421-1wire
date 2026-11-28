#include "test.h"
#include "event_log.h"
#include "manager.h"
#include "rtc.h"
#include "rtc_hw_mock.h"

static uint16_t blob16(uint16_t offset)
{
    return (uint16_t)event_log_byte(offset) |
           ((uint16_t)event_log_byte((uint16_t)(offset + 1u)) << 8);
}

static uint32_t blob32(uint16_t offset)
{
    return (uint32_t)event_log_byte(offset) |
           ((uint32_t)event_log_byte((uint16_t)(offset + 1u)) << 8) |
           ((uint32_t)event_log_byte((uint16_t)(offset + 2u)) << 16) |
           ((uint32_t)event_log_byte((uint16_t)(offset + 3u)) << 24);
}

void test_event_log_run(void)
{
    rtc_hw_mock_reset();
    rtc_init();
    event_log_clear();
    event_log_add(EVENT_POWER_ON, 0u, 0u, 0u, 0u);
    TF_CHECK_EQ(1u, event_log_count());

    TF_CHECK(rtc_set_time(1700000000u));
    for (uint8_t i = 0u; i < 20u; i++) {
        event_log_add((uint8_t)(EVENT_MGR_STALL + (i % 3u)), MGR_CONVERT,
                      EVENT_REASON_TIMEOUT, 0u, (uint16_t)i);
    }
    TF_CHECK_EQ(EVENT_LOG_CRITICAL_CAPACITY, event_log_count());
    TF_CHECK_EQ(EVENT_LOG_RECORD_SIZE, blob16(6u));
    TF_CHECK_EQ(EVENT_LOG_CAPACITY, blob16(8u));
    TF_CHECK_EQ(EVENT_LOG_CRITICAL_CAPACITY, event_log_byte(27u));
    TF_CHECK_EQ(0u, event_log_byte(28u));
    TF_CHECK_EQ(1700000000u, blob32(20u));

    for (uint8_t i = 0u; i < 20u; i++) {
        event_log_add(EVENT_I2C_FAULT, MGR_CONVERT,
                      (uint8_t)(EVENT_REASON_BUSERR + (i % 3u)), 0u,
                      (uint16_t)i);
    }
    TF_CHECK_EQ(EVENT_LOG_CAPACITY, event_log_count());
    TF_CHECK_EQ(EVENT_LOG_CRITICAL_CAPACITY, event_log_byte(27u));
    TF_CHECK_EQ(EVENT_LOG_FAULT_CAPACITY, event_log_byte(28u));

    event_log_clear();
    event_log_add_ex(EVENT_I2C_FAULT, MGR_CONVERT, EVENT_REASON_BUSERR,
                     0u, 7u, 3u);
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(3u, blob16(32u + EVENT_LOG_CRITICAL_CAPACITY *
                              EVENT_LOG_RECORD_SIZE + 14u));

    event_log_set_reset_count(3u);
    TF_CHECK_EQ(3u, event_log_reset_count());
    event_log_init(0u);
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(3u, event_log_reset_count());

    event_log_init(HEALTH_SW_RESET);
    TF_CHECK_EQ(2u, event_log_count());
    event_log_clear();
    TF_CHECK_EQ(0u, event_log_count());
    TF_CHECK_EQ(0u, event_log_reset_count());

    /* Hardware detail records keep each stall snapshot and never coalesce. */
    event_log_add_ex(EVENT_MGR_STALL_DETAIL, 1u, 2u, 3u, 100u, 200u);
    event_log_add_ex(EVENT_MGR_STALL_DETAIL, 1u, 2u, 3u, 300u, 400u);
    TF_CHECK_EQ(2u, event_log_count());
    TF_CHECK_EQ(100u, blob16(32u + 12u));
    TF_CHECK_EQ(200u, blob16(32u + 14u));
    TF_CHECK_EQ(300u, blob16(32u + EVENT_LOG_RECORD_SIZE + 12u));
    TF_CHECK_EQ(400u, blob16(32u + EVENT_LOG_RECORD_SIZE + 14u));
    event_log_clear();
}
