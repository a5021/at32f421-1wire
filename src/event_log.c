#include <string.h>

#include "event_log.h"
#include "manager.h"
#include "rtc.h"

#define EVENT_LOG_MAGIC         0x31565445u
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
    uint16_t     critical_head;
    uint16_t     fault_head;
    uint32_t     sequence;
    uint32_t     last_timestamp;
    uint16_t     crc;
    uint8_t      reset_count;
    uint8_t      critical_count;
    uint8_t      fault_count;
    uint8_t      reserved;
    uint8_t      pad[2];
    event_record_t records[EVENT_LOG_CAPACITY];
    uint8_t      tail[8];
} event_log_blob_t;

_Static_assert(sizeof(event_log_blob_t) == EVENT_LOG_BLOB_SIZE,
               "event log blob must be exactly 256 bytes");

static event_log_blob_t log_blob __attribute__((section(".noinit")));
static uint16_t crc_table[256];
static bool     crc_ready;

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

static void crc_table_init(void)
{
    if (crc_ready) {
        return;
    }
    for (uint32_t i = 0u; i < 256u; i++) {
        uint16_t crc = (uint16_t)(i << 8);

        for (int bit = 0; bit < 8; bit++) {
            crc = (uint16_t)((crc & 0x8000u)
                             ? ((uint16_t)(crc << 1) ^ 0x1021u)
                             : (uint16_t)(crc << 1));
        }
        crc_table[i] = crc;
    }
    crc_ready = true;
}

static uint16_t crc16_update(uint16_t crc, uint8_t value)
{
    crc_table_init();
    return (uint16_t)((uint16_t)(crc << 8) ^ crc_table[(crc >> 8) ^ value]);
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
    uint16_t critical_count = bytes[27];
    uint16_t fault_count = bytes[28];

    return (get32(bytes) == EVENT_LOG_MAGIC) &&
           (get16(bytes + 4u) == EVENT_LOG_VERSION) &&
           (get16(bytes + 6u) == EVENT_LOG_RECORD_SIZE) &&
           (get16(bytes + 8u) == EVENT_LOG_CAPACITY) &&
           (get16(bytes + 10u) == (critical_count + fault_count)) &&
           (get16(bytes + 12u) < EVENT_LOG_CRITICAL_CAPACITY) &&
           (get16(bytes + 14u) < EVENT_LOG_FAULT_CAPACITY) &&
           (critical_count <= EVENT_LOG_CRITICAL_CAPACITY) &&
           (fault_count <= EVENT_LOG_FAULT_CAPACITY) &&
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

static bool same_key(const event_record_t *record, uint8_t type,
                     uint8_t manager_state, uint8_t reason, uint8_t reset_cause)
{
    const uint8_t *bytes = record->bytes;

    return (bytes[8] == type) && (bytes[9] == manager_state) &&
           (bytes[10] == reason) && (bytes[11] == reset_cause);
}

static void write_record(uint16_t index, uint32_t timestamp,
                         uint32_t uptime, uint8_t type, uint8_t manager_state,
                         uint8_t reason, uint8_t reset_cause, uint16_t cycle,
                         uint16_t repeats)
{
    event_record_t *record = &log_blob.records[index];
    uint8_t *bytes = record->bytes;
    uint16_t crc;

    put32(bytes, timestamp);
    put32(bytes + 4u, uptime);
    bytes[8] = type;
    bytes[9] = manager_state;
    bytes[10] = reason;
    bytes[11] = reset_cause;
    put16(bytes + 12u, cycle);
    put16(bytes + 14u, repeats);
    crc = 0xFFFFu;
    for (uint16_t i = 0u; i < 16u; i++) {
        crc = crc16_update(crc, bytes[i]);
    }
    put16(bytes + 16u, crc);
}

void event_log_add_ex(uint8_t type, uint8_t manager_state, uint8_t reason,
                      uint8_t reset_cause, uint16_t cycle, uint16_t repeats)
{
    rtc_time_t now;
    bool critical = (type != EVENT_I2C_FAULT);
    uint16_t *head;
    uint8_t *count;
    uint16_t capacity;
    uint16_t base;
    uint16_t last;
    uint16_t sequence_delta;
    uint32_t timestamp;

    sequence_delta = ((type == EVENT_MGR_STALL_DETAIL) ||
                      (type == EVENT_MGR_DMA_DETAIL) ||
                      (type == EVENT_MGR_STATE_DETAIL)) ? 1u : repeats;
    if (!blob_valid()) {
        format_blob();
    }
    rtc_snapshot(&now);
    timestamp = (now.status & RTC_STATUS_SET) ? now.unix_seconds
                                              : now.uptime_seconds;
    if (critical) {
        head = &log_blob.critical_head;
        count = &log_blob.critical_count;
        capacity = EVENT_LOG_CRITICAL_CAPACITY;
        base = 0u;
    } else {
        head = &log_blob.fault_head;
        count = &log_blob.fault_count;
        capacity = EVENT_LOG_FAULT_CAPACITY;
        base = EVENT_LOG_CRITICAL_CAPACITY;
    }
    if (*count != 0u) {
        last = base + (uint16_t)((*head + capacity - 1u) % capacity);
        if ((type != EVENT_MGR_STALL_DETAIL) &&
            (type != EVENT_MGR_DMA_DETAIL) &&
            (type != EVENT_MGR_STATE_DETAIL) &&
            same_key(&log_blob.records[last], type, manager_state, reason,
                     reset_cause)) {
            uint8_t *bytes = log_blob.records[last].bytes;
            uint16_t old_repeats = get16(bytes + 14u);
            uint16_t new_repeats = (old_repeats > (0xFFFFu - repeats))
                                   ? 0xFFFFu : (uint16_t)(old_repeats + repeats);
            uint16_t crc = 0xFFFFu;

            put16(bytes + 14u, new_repeats);
            for (uint16_t i = 0u; i < 16u; i++) {
                crc = crc16_update(crc, bytes[i]);
            }
            put16(bytes + 16u, crc);
            log_blob.sequence += sequence_delta;
            log_blob.last_timestamp = timestamp;
            update_crc();
            return;
        }
    }

    write_record(base + *head, timestamp, now.uptime_seconds, type,
                 manager_state, reason, reset_cause, cycle, repeats);
    *head = (uint16_t)((*head + 1u) % capacity);
    if (*count < capacity) {
        (*count)++;
    }
    log_blob.count = (uint16_t)(log_blob.critical_count + log_blob.fault_count);
    log_blob.sequence += sequence_delta;
    log_blob.last_timestamp = timestamp;
    update_crc();
}

void event_log_add(uint8_t type, uint8_t manager_state, uint8_t reason,
                   uint8_t reset_cause, uint16_t cycle)
{
    event_log_add_ex(type, manager_state, reason, reset_cause, cycle, 1u);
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

void event_log_corrupt_byte(uint16_t offset, uint8_t value)
{
    ((uint8_t *)&log_blob)[offset % EVENT_LOG_BLOB_SIZE] = value;
}
