#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"

#include "i2c_util.h"
#include "regmap.h"
#include "viz.h"

/* The dashboard decodes the raw snapshot and journal itself, so the stream
 * stays a thin transport: two hex blobs per line, no formatting in firmware. */
#define VIZ_LOG_SIZE        256u
#define VIZ_LOG_WINDOW      3u
#define VIZ_LOG_REFRESH_MS  2000u
#define VIZ_DEFAULT_HZ      4u
#define VIZ_MAX_HZ          10u

static uint8_t map[256];
static uint8_t log_blob[VIZ_LOG_SIZE];
static char map_hex[256u * 2u + 1u];
static char log_hex[VIZ_LOG_SIZE * 2u + 1u];

static void hex_encode(const uint8_t *src, size_t len, char *dst)
{
    static const char digits[] = "0123456789abcdef";

    for (size_t i = 0u; i < len; i++) {
        dst[2u * i] = digits[src[i] >> 4];
        dst[2u * i + 1u] = digits[src[i] & 0x0Fu];
    }
    dst[2u * len] = '\0';
}

static bool log_read_blob(void)
{
    for (uint16_t off = 0u; off < VIZ_LOG_SIZE; off += VIZ_LOG_WINDOW) {
        uint8_t offset = (uint8_t)off;
        size_t len = VIZ_LOG_SIZE - off;

        if (len > VIZ_LOG_WINDOW) {
            len = VIZ_LOG_WINDOW;
        }
        if ((bus_write_reg(REG_LOG_OFFSET, &offset, 1u) != 1) ||
            (bus_read_reg(REG_LOG_DATA, log_blob + off, len) != (int)len)) {
            return false;
        }
    }
    return true;
}

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool stop_requested(void)
{
    int c;

    while ((c = getchar_timeout_us(0)) >= 0) {
        if ((c == 'q') || (c == 'Q') || (c == 3) || (c == 27)) {
            return true;
        }
    }
    return false;
}

void cmd_viz(const char *arg)
{
    uint32_t hz = VIZ_DEFAULT_HZ;
    bool log_ok = false;
    uint32_t log_ms = 0u;

    if ((arg != NULL) && (arg[0] != '\0')) {
        hz = (uint32_t)strtoul(arg, NULL, 10);
        if (hz == 0u) {
            hz = VIZ_DEFAULT_HZ;
        }
        if (hz > VIZ_MAX_HZ) {
            hz = VIZ_MAX_HZ;
        }
    }

    printf("viz %u Hz, q stops\n", (unsigned)hz);
    stdio_flush();

    for (;;) {
        uint32_t now_ms;
        uint8_t rtc[4] = { 0u, 0u, 0u, 0u };
        uint8_t rtc_status = 0u;
        uint32_t utc;
        bool map_ok;

        if (stop_requested()) {
            printf("{\"viz\":1,\"bye\":1}\n");
            stdio_flush();
            return;
        }

        now_ms = to_ms_since_boot(get_absolute_time());
        map_ok = bus_read_reg(0x00u, map, sizeof(map)) == (int)sizeof(map);
        if (bus_read_reg(REG_RTC_UNIX, rtc, sizeof(rtc)) != (int)sizeof(rtc)) {
            memset(rtc, 0, sizeof(rtc));
        }
        (void)bus_read_reg(REG_RTC_STATUS, &rtc_status, 1u);
        utc = read_le32(rtc);

        if (!log_ok || ((now_ms - log_ms) >= VIZ_LOG_REFRESH_MS)) {
            log_ok = log_read_blob();
            log_ms = now_ms;
        }

        if (!map_ok) {
            printf("{\"viz\":1,\"t\":%u,\"err\":\"map\"}\n", (unsigned)now_ms);
            stdio_flush();
            sleep_ms(1000u / hz);
            continue;
        }

        hex_encode(map, sizeof(map), map_hex);
        printf("{\"viz\":1,\"t\":%u,\"hz\":%u,\"khz\":%u,\"utc\":%lu,"
               "\"rst\":%u,\"map\":\"%s\"",
               (unsigned)now_ms, (unsigned)hz, (unsigned)bus_nominal_khz(),
               (unsigned long)utc, (unsigned)rtc_status, map_hex);
        if (log_ok) {
            hex_encode(log_blob, sizeof(log_blob), log_hex);
            printf(",\"log\":\"%s\",\"lage\":%u",
                   log_hex, (unsigned)(now_ms - log_ms));
        }
        printf("}\n");
        stdio_flush();
        sleep_ms(1000u / hz);
    }
}