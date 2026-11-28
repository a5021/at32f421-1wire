#include <string.h>

#include "event_log.h"
#include "manager.h"
#include "rtc.h"

#define EVENT_LOG_MAGIC         0x31565445u
#define EVENT_LOG_VERSION       1u
#define EVENT_HEADER_CRC_OFF    24u

typedef struct {
    uint8_t bytes[EVENT_LOG_RECORD_SIZE];
} event_record_t;

typedef struct {
    uint8_t      magic[4];
    uint16_t     version;
    uint16_t     record_size;
    uint16_t     capacity;
    uint16_t     count;
    uint16_t     head;
    uint32_t     sequence;
    uint32_t     last_timestamp;
    uint16_t     crc;
    uint8_t      reserved[4];
    uint8_t      pad2[2];
    event_record_t records[EVENT_LOG_CAPACITY];
} event_log_blob_t;

_Static_assert(sizeof(event_log_blob_t) == EVENT_LOG_BLOB_SIZE,
               "event log blob must be exactly 256 bytes");

static event_log_blob_t log_blob __attribute__((section(".noinit")));

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void put32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static uint16_t crc16_update(uint16_t crc, uint8_t value)
{
    crc ^= (uint16_t)value << 8;
    for (int bit = 0; bit < 8; bit++) {
        crc = (uint16_t)((crc & 0x8000u)
                         ? ((uint16_t)(crc << 1) ^ 0x1021u)
                         : (uint16_t)(crc << 1));
    }
    return crc;
}

static uint16_t blob_crc(void)
{
    const uint8_t *bytes = (const uint8_t *)&log_blob;
    uint16_t crc = 0xFFFFu;

    for (uint16_t i = 0u; i < EVENT_LOG_BLOB_SIZE; i++) {
        if ((i >= EVENT_HEADER_CRC_OFF) && (i < EVENT_HEADER_CRC_OFF + 2u)) {
            continue;
        }
        crc = crc16_update(crc, bytes[i]);
    }
    return crc;
}

static void update_crc(void)
{
    put16((uint8_t *)&log_blob + EVENT_HEADER_CRC_OFF, blob_crc());
}

static bool blob_valid(void)
{
    const uint8_t *bytes = (const uint8_t *)&log_blob;

    return (get32(bytes) == EVENT_LOG_MAGIC) &&
           (get16(bytes + 4u) == EVENT_LOG_VERSION) &&
           (get16(bytes + 6u) == EVENT_LOG_RECORD_SIZE) &&
           (get16(bytes + 8u) == EVENT_LOG_CAPACITY) &&
           (get16(bytes + 10u) <= EVENT_LOG_CAPACITY) &&
           (get16(bytes + 12u) < EVENT_LOG_CAPACITY) &&
           (get16(bytes + EVENT_HEADER_CRC_OFF) == blob_crc());
}

static void format_blob(void)
{
    uint8_t *bytes = (uint8_t *)&log_blob;

    memset(&log_blob, 0, sizeof(log_blob));
    put32(bytes, EVENT_LOG_MAGIC);
    put16(bytes + 4u, EVENT_LOG_VERSION);
    put16(bytes + 6u, EVENT_LOG_RECORD_SIZE);
    put16(bytes + 8u, EVENT_LOG_CAPACITY);
    update_crc();
}

void event_log_add(uint8_t type, uint8_t manager_state, uint8_t reason,
                   uint8_t reset_cause, uint16_t cycle)
{
    rtc_time_t now;
    event_record_t *record;
    uint8_t *bytes;
    uint16_t crc;

    if (!blob_valid()) {
        format_blob();
    }
    rtc_snapshot(&now);
    record = &log_blob.records[log_blob.head];
    bytes = record->bytes;
    put32(bytes, (now.status & RTC_STATUS_SET) ? now.unix_seconds
                                               : now.uptime_seconds);
    put32(bytes + 4u, now.uptime_seconds);
    bytes[8] = type;
    bytes[9] = manager_state;
    bytes[10] = reason;
    bytes[11] = reset_cause;
    put16(bytes + 12u, cycle);
    crc = 0xFFFFu;
    for (uint16_t i = 0u; i < 14u; i++) {
        crc = crc16_update(crc, bytes[i]);
    }
    put16(bytes + 14u, crc);

    log_blob.head = (uint16_t)((log_blob.head + 1u) % EVENT_LOG_CAPACITY);
    if (log_blob.count < EVENT_LOG_CAPACITY) {
        log_blob.count++;
    }
    log_blob.sequence++;
    log_blob.last_timestamp = get32(bytes);
    update_crc();
}

void event_log_init(uint8_t reset_cause)
{
    bool fresh = !blob_valid();

    if (fresh) {
        format_blob();
        event_log_add(EVENT_POWER_ON, 0u, 0u, reset_cause, 0u);
    }
    if ((reset_cause & HEALTH_WDT_RESET) != 0u) {
        event_log_add(EVENT_WDT_RESET, 0u, 0u, reset_cause, 0u);
    } else if ((reset_cause & HEALTH_SW_RESET) != 0u) {
        event_log_add(EVENT_SW_RESET, 0u, 0u, reset_cause, 0u);
    }
}

void event_log_clear(void)
{
    format_blob();
}

uint8_t event_log_byte(uint16_t offset)
{
    const uint8_t *bytes = (const uint8_t *)&log_blob;

    return bytes[offset % EVENT_LOG_BLOB_SIZE];
}

uint16_t event_log_count(void)
{
    return blob_valid() ? get16((const uint8_t *)&log_blob + 10u) : 0u;
}

uint8_t event_log_reset_count(void)
{
    return blob_valid() ? ((const uint8_t *)&log_blob)[26] : 0u;
}

void event_log_set_reset_count(uint8_t count)
{
    if (!blob_valid()) {
        format_blob();
    }
    ((uint8_t *)&log_blob)[26] = count;
    update_crc();
}
