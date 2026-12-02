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

/* Independent CRC-16/CCITT-FALSE over the blob with the header CRC field
 * skipped, so the test does not trust the implementation under test. */
static uint16_t header_crc_ref(void)
{
    uint16_t crc = 0xFFFFu;

    for (uint16_t i = 0u; i < EVENT_LOG_BLOB_SIZE; i++) {
        if ((i == 24u) || (i == 25u)) {
            continue;
        }
        crc ^= (uint16_t)((uint16_t)event_log_byte(i) << 8);
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static void test_corrupt_blob_reformats(void)
{
    event_log_clear();
    event_log_add(EVENT_POWER_ON, 0u, 0u, 0u, 0u);
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(header_crc_ref(), blob16(24u));

    event_log_corrupt_byte(24u, 0x00u);
    TF_CHECK_EQ(0u, event_log_count());
    event_log_corrupt_byte(0u, 0x00u);
    TF_CHECK_EQ(0u, event_log_reset_count());

    /* Setting the counter on an invalid blob reformats it first. */
    event_log_set_reset_count(4u);
    TF_CHECK_EQ(4u, event_log_reset_count());
    TF_CHECK_EQ(header_crc_ref(), blob16(24u));
    event_log_clear();

    event_log_add(EVENT_I2C_FAULT, 1u, 2u, 0u, 3u);
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ('E', event_log_byte(0u));
    TF_CHECK_EQ('T', event_log_byte(1u));
    TF_CHECK_EQ('V', event_log_byte(2u));
    TF_CHECK_EQ('1', event_log_byte(3u));
    TF_CHECK_EQ(EVENT_I2C_FAULT,
                event_log_byte(32u + EVENT_LOG_CRITICAL_CAPACITY *
                                      EVENT_LOG_RECORD_SIZE + 8u));
    TF_CHECK_EQ(header_crc_ref(), blob16(24u));
}

static void test_header_crc_maintained(void)
{
    event_log_clear();
    TF_CHECK_EQ(header_crc_ref(), blob16(24u));
    for (uint16_t i = 0u; i < 5u; i++) {
        event_log_add(EVENT_MGR_STALL, MGR_CONVERT, EVENT_REASON_TIMEOUT,
                      0u, i);
    }
    TF_CHECK_EQ(header_crc_ref(), blob16(24u));
    event_log_set_reset_count(7u);
    TF_CHECK_EQ(7u, event_log_reset_count());
    TF_CHECK_EQ(header_crc_ref(), blob16(24u));
    event_log_clear();
}

static void test_repeat_saturation(void)
{
    event_log_clear();
    event_log_add_ex(EVENT_MGR_STALL, MGR_CONVERT, EVENT_REASON_TIMEOUT,
                     0u, 5u, 0xFFF0u);
    TF_CHECK_EQ(1u, event_log_count());
    event_log_add_ex(EVENT_MGR_STALL, MGR_CONVERT, EVENT_REASON_TIMEOUT,
                     0u, 6u, 0x0020u);
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(0xFFFFu, blob16(32u + 14u));
    TF_CHECK_EQ(header_crc_ref(), blob16(24u));

    /* A different key starts a new record instead of coalescing. */
    event_log_add(EVENT_MGR_STALL, MGR_READ, EVENT_REASON_TIMEOUT, 0u, 7u);
    TF_CHECK_EQ(2u, event_log_count());
    event_log_clear();
}

static void test_init_reset_causes(void)
{
    event_log_clear();
    event_log_init(HEALTH_WDT_RESET | HEALTH_SW_RESET);
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(EVENT_WDT_RESET, event_log_byte(32u + 8u));

    event_log_clear();
    event_log_init(HEALTH_SW_RESET);
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(EVENT_SW_RESET, event_log_byte(32u + 8u));
    event_log_clear();

    /* An invalid blob makes init reformat and log a fresh power-on record. */
    event_log_corrupt_byte(0u, 0x00u);
    event_log_init(0u);
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ('E', event_log_byte(0u));
    TF_CHECK_EQ(EVENT_POWER_ON, event_log_byte(32u + 8u));
    event_log_clear();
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

    test_corrupt_blob_reformats();
    test_header_crc_maintained();
    test_repeat_saturation();
    test_init_reset_causes();
}
