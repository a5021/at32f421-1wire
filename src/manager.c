#include <stdint.h>
#include <string.h>

#ifdef __arm__
#include "at32f421.h"
#define NOW_CYCLES() (DWT->CYCCNT)
#else
#define NOW_CYCLES() (0u)
#endif

#include "manager.h"
#include "map_crc_skip.h"
#include "aux_regs.h"
#include "event_log.h"
#include "onewire.h"
#include "ow_families.h"
#include "ds18b20.h"
#include "ds2431.h"
#include "ow_hal.h"

static ow_search_t search;
static ds18b20_t   sensor;
static ds2431_t    eeprom;

/* device_count counts every device the search finds; roms[] stores at most
 * DEV_MAX of them.  REG_DEVICES is clamped to DEV_MAX so the published count
 * and the ROM list cannot disagree. */
static uint8_t  roms[DEV_MAX][8];
static uint32_t device_count;
static uint32_t ds18b20_count;

/* Search results are staged here and copied into roms[] only when the pass
 * completes, so a failed rescan cannot leave a partial list published. */
static uint8_t  roms_next[DEV_MAX][8];
static uint32_t search_next_count;
static uint32_t search_next_ds;

static int16_t  temp_raw[DEV_MAX];
static uint8_t  temp_status[DEV_MAX];
static uint8_t  sp_sel[9];
/* Full scratchpad cache, in DS18B20 order.  Bank 2 publishes this so the
 * host can read TH/TL/config for every sensor without re-selecting. */
static uint8_t  scratchpad_cache[DEV_MAX][9];
static uint16_t scratchpad_valid;
static uint16_t scratchpad_crc;
static uint16_t scratchpad_cycle;
static uint8_t  eeprom_data[8];
static uint8_t  eeprom_status;
static uint8_t  eeprom_write_data[8];
static uint8_t  eeprom_write_block;
static uint32_t eeprom_write_started;
static uint8_t  eeprom_write_ok;
static uint8_t  pio_mode;           /* CMD_PIO_READ / CMD_PIO_WRITE */
static uint8_t  pio_write_value;
static uint8_t  pio_value;
static uint8_t  pio_phase;
static uint32_t pio_started;
static uint8_t  pio_state;          /* last DS2413 sample, published */
static uint8_t  pio_status;         /* 0 = valid, 0xFF = no device */
static uint8_t  pio_sample_phase;
static bool     pio_sample_started;

enum {
    PIO_RESET_ARM = 0,
    PIO_RESET_WAIT,
    PIO_WRITE_ARM,
    PIO_WRITE_WAIT,
    PIO_READ_WAIT,
    PIO_DONE
};

enum {
    PIO_SAMPLE_RESET = 0,
    PIO_SAMPLE_RESET_WAIT,
    PIO_SAMPLE_WRITE,
    PIO_SAMPLE_WRITE_WAIT,
    PIO_SAMPLE_READ,
    PIO_SAMPLE_DONE
};

static uint32_t manager_state;
static uint8_t  pause_requested;
static uint8_t  paused;
static uint32_t search_started;
static uint32_t convert_started;
static uint32_t power_started;
static bool     bus_parasite = true;
static uint32_t read_started;
static uint32_t read_dev;
static uint32_t read_sensor;
static uint32_t eeprom_started;
static uint32_t search_done;
static uint32_t search_error;
static uint32_t last_error;
static uint32_t ok_count;
static uint32_t err_count;
static uint32_t cycle;
static uint8_t  pub_seq;
static uint32_t wait_cycles;        /* MGR_WAIT passes since the last search */
static uint8_t  rescan_auto;        /* this search was periodic, keep readings */

#define MGR_STALL_MS             2000u
#define MGR_WAIT_STALL_MS        8000u
#define MGR_STALL_RESET_WINDOW   60000u
#define MGR_STALL_MAX_RESETS     3u

static bool     wd_init;
static bool     wd_scheduled = true;
static uint32_t wd_state;
static uint32_t wd_token;
static uint32_t wd_progress_ms;
static uint32_t wd_last_reset_ms;
static uint8_t  wd_reset_count;
static bool     wd_stalled;

/* A bridge that only searches at boot never notices a sensor that is plugged
 * in later.  Search again on a slow cadence, and keep searching while no
 * DS18B20 is known so a hot-plug is picked up within a cycle or two. */
#define RESCAN_CYCLES           60u

/* Latched by the I2C bridge at STOP; consumed by manager_poll(). */
static uint32_t g_cmd;

/* Raw 1-Wire mailbox (bank 1).  raw_mb[] is the host-visible window at
 * 0x40..0x7F; the manager copies a request into the raw_* working state when
 * it accepts it, so the host can read the reply immediately after DONE. */
static uint8_t  raw_mb[REG_RAW_MB_SIZE];

/* The published map has no spare byte, so the periodic DS2413 sample is kept
 * in the raw-mailbox RX window: the driver reads it with a plain bank-1 read
 * and never has to touch the 1-Wire bus for a status refresh. */
static void pio_store_sample(void)
{
    /* Use the last three TX bytes: EEPROM reads fill RX, and the normal TX
     * lengths (4..9 bytes) never reach these.  A full 20-byte generic transfer
     * overwrites them, which the marker lets the host detect. */
    raw_mb[REG_RAW_TX + REG_RAW_TX_MAX - 3u - REG_RAW_BASE] = pio_status;
    raw_mb[REG_RAW_TX + REG_RAW_TX_MAX - 2u - REG_RAW_BASE] = pio_state;
    raw_mb[REG_RAW_TX + REG_RAW_TX_MAX - 1u - REG_RAW_BASE] = 0xA5u;
}
static volatile uint8_t raw_start_req;
static uint8_t  raw_active;
static uint8_t  raw_ctrl;
static uint8_t  raw_tx_len;
static uint8_t  raw_rx_len;
static uint16_t raw_pullup_ms;
static uint8_t  raw_tx[REG_RAW_TX_MAX];
static uint8_t  raw_rx[REG_RAW_RX_MAX];
static uint8_t  raw_phase;
static uint8_t  raw_status;
static bool     raw_presence;
static bool     raw_did_reset;
static bool     raw_strong_on;
static bool     raw_delay_started;
static bool     raw_search_started;
static bool     raw_touch_started;
static uint32_t raw_search_next_count;
static uint32_t raw_search_next_ds;

enum {
    RAW_IDLE = 0,
    RAW_RESET_ARM,
    RAW_RESET_WAIT,
    RAW_TX_BUILD,
    RAW_TX_WAIT,
    RAW_RX_WAIT,
    RAW_PULLUP_WAIT,
    RAW_SEARCH,
    RAW_PUBLISH,
    RAW_TOUCH,
    RAW_TOUCH_PULLUP,
    RAW_POST_RESET_ARM,
    RAW_POST_RESET_WAIT,
    RAW_DONE
};

/* Shared register file, visible to app/i2c_slave.c through the extern in
 * manager.h. */
uint8_t  g_regs[256] __attribute__((aligned(4)));
volatile uint32_t g_i2c_speed = 0;
static uint32_t roms_dirty = 1;

/* Three buffers.  map_live is what the master reads and is never written; the
 * build runs in map_build and the swap is one pointer store.  The buffer a
 * read may still be holding is parked in map_spare and reused only two
 * publishes later.  The 4 x 64-byte commit this replaces was visible to the
 * master as a run of 0xFF from the chunk boundary onwards whenever a read
 * overlapped it. */
static uint8_t  map_a[256] __attribute__((aligned(4)));
static uint8_t  map_b[256] __attribute__((aligned(4)));
static uint8_t  map_c[256] __attribute__((aligned(4)));
static uint8_t *map_live = map_a;
static uint8_t *map_build = map_b;
static uint8_t *map_spare = map_c;

static uint16_t crc_table[256];
static void crc_table_init(void);
static void crc_skip_table_init(void);

/* Number of ROMs actually stored in roms[] (the search counts more). */
static uint32_t rom_count(void)
{
    return (device_count < DEV_MAX) ? device_count : DEV_MAX;
}

/* Called by the I2C bridge when a command is latched at STOP. */
void manager_command(uint8_t cmd)
{
    /* 4 pauses the cycle, 5 resumes it.  Pause only takes effect in MGR_WAIT
     * so a conversion or an EEPROM read is never cut in half. */
    if (cmd == CMD_PAUSE) {
        pause_requested = 1u;
        return;
    }
    if (cmd == CMD_RESUME) {
        pause_requested = 0u;
        paused = 0u;
        return;
    }
    if (cmd == CMD_CLEAR_LOG) {
        aux_regs_clear_pending();
        event_log_clear();
        wd_reset_count = 0u;
        wd_last_reset_ms = 0u;
        return;
    }
    if (cmd == CMD_EEPROM_WRITE) {
        for (uint32_t i = 0u; i < 8u; i++) {
            eeprom_write_data[i] = raw_mb[REG_RAW_TX - REG_RAW_BASE + i];
        }
        eeprom_write_block = raw_mb[REG_RAW_TX - REG_RAW_BASE + 8u];
        eeprom_write_ok = 0u;
        g_regs[REG_CMD] = 0x40u;    /* running */
        g_cmd = cmd;
        return;
    }
    if ((cmd == CMD_PIO_READ) || (cmd == CMD_PIO_WRITE)) {
        pio_mode = cmd;
        pio_write_value = raw_mb[REG_RAW_TX - REG_RAW_BASE];
        pio_started = 0u;
        pio_phase = PIO_RESET_ARM;
        g_regs[REG_CMD] = 0x40u;
        g_cmd = cmd;
        return;
    }
    if ((cmd == CMD_RESCAN) || (cmd == CMD_REREAD_EEPROM) ||
        (cmd == CMD_CLEAR_COUNTERS)) {
        g_cmd = cmd;
        return;
    }
    if ((cmd == CMD_SYSTEM_RESET) || (cmd == CMD_CLEAR_STALL)) {
        /* Handled by the I2C slave dispatch, not by the manager loop. */
        return;
    }
    /* Unknown command: report failure instead of leaving REG_CMD stale. */
    g_regs[REG_CMD] = 0x81u;
}

uint8_t manager_raw_read(uint8_t addr)
{
    if ((addr < REG_RAW_BASE) || (addr >= (REG_RAW_BASE + REG_RAW_MB_SIZE))) {
        return 0xFFu;
    }
    return raw_mb[addr - REG_RAW_BASE];
}

void manager_raw_write(uint8_t addr, uint8_t value)
{
    uint32_t off;

    if ((addr < REG_RAW_BASE) || (addr >= (REG_RAW_BASE + REG_RAW_MB_SIZE))) {
        return;
    }
    off = (uint32_t)(addr - REG_RAW_BASE);

    if (off == (REG_RAW_CTRL - REG_RAW_BASE)) {
        /* A start request is latched here and accepted by the manager at the
         * next idle point.  MB_FLAG_BUSY is set immediately so the host sees
         * that the request was taken even while the normal cycle finishes. */
        if (((value & MB_CTRL_START) != 0u) &&
            ((raw_mb[REG_RAW_FLAGS - REG_RAW_BASE] & MB_FLAG_BUSY) == 0u)) {
            raw_mb[off] = value;
            raw_mb[REG_RAW_FLAGS - REG_RAW_BASE] = MB_FLAG_BUSY;
            raw_start_req = 1u;
        }
        return;
    }
    if ((off == (REG_RAW_FLAGS - REG_RAW_BASE)) ||
        (off == (REG_RAW_STATUS - REG_RAW_BASE)) ||
        ((addr >= REG_RAW_RX) &&
         (addr < (REG_RAW_RX + REG_RAW_RX_MAX)))) {
        return;                     /* read-only from the host side */
    }
    raw_mb[off] = value;
}

bool manager_raw_active(void)
{
    return raw_active != 0u;
}

uint8_t manager_raw_phase(void)
{
    return raw_phase;
}

bool manager_raw_start_pending(void)
{
    return raw_start_req != 0u;
}

uint8_t manager_state_reg(void)
{
    return (uint8_t)(manager_state | (paused ? 0x80u : 0u));
}

uint16_t manager_cycle(void)
{
    return (uint16_t)cycle;
}

uint8_t manager_started_flags(void)
{
    return (uint8_t)(power_started |
                      (convert_started << 1) |
                      (read_started << 2) |
                      (eeprom_started << 3));
}

uint8_t manager_read_pos(void)
{
    return (uint8_t)((read_dev & 0x0Fu) | ((read_sensor & 0x0Fu) << 4));
}

uint8_t manager_sensor_phase(void)
{
    return (uint8_t)(sensor.phase & 0x0Fu);
}

uint8_t manager_sensor_stage(void)
{
    return (uint8_t)(sensor.stage & 0x0Fu);
}

uint8_t manager_eeprom_phase(void)
{
    return (uint8_t)(eeprom.phase & 0x0Fu);
}

uint8_t manager_eeprom_mode(void)
{
    return (uint8_t)(eeprom.mode & 0x0Fu);
}

/* Test helper: force the manager state (tests only). */
void manager_set_state_for_test(uint32_t state)
{
    manager_state = state;
}

static void clear_results(void);

/* Weak stub for the host build; app/main.c overrides it with the real
 * I2C2 register read. */
bool __attribute__((weak)) manager_i2c_busy(void)
{
    return false;
}

static uint16_t scratch_crc16(const uint8_t *data, uint32_t len)
{
    uint16_t crc = 0xFFFFu;

    for (uint32_t i = 0u; i < len; i++) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static void scratch_cache_meta(void)
{
    scratchpad_crc = scratch_crc16((const uint8_t *)scratchpad_cache,
                                   sizeof(scratchpad_cache));
    scratchpad_cycle = (uint16_t)cycle;
}

static void scratch_cache_reset(void)
{
    memset(scratchpad_cache, 0xFF, sizeof(scratchpad_cache));
    scratchpad_valid = 0u;
    scratch_cache_meta();
}

uint8_t manager_scratch_read(uint8_t addr)
{
    if (addr < sizeof(scratchpad_cache)) {
        return ((const uint8_t *)scratchpad_cache)[addr];
    }
    switch (addr) {
    case REG_SCRATCH_BANK_CRC_L:
        return (uint8_t)(scratchpad_crc & 0xFFu);
    case REG_SCRATCH_BANK_CRC_H:
        return (uint8_t)(scratchpad_crc >> 8);
    case REG_SCRATCH_BANK_VALID_L:
        return (uint8_t)(scratchpad_valid & 0xFFu);
    case REG_SCRATCH_BANK_VALID_H:
        return (uint8_t)(scratchpad_valid >> 8);
    case REG_SCRATCH_BANK_CYCLE_L:
        return (uint8_t)(scratchpad_cycle & 0xFFu);
    case REG_SCRATCH_BANK_CYCLE_H:
        return (uint8_t)(scratchpad_cycle >> 8);
    default:
        return 0xFFu;
    }
}

void manager_init(void)
{
    memset((void *)g_regs, 0, sizeof(g_regs));
    crc_table_init();
    crc_skip_table_init();
    g_regs[REG_MAGIC] = 0x5Au;
    g_regs[REG_VERSION] = BRIDGE_MAP_VERSION;
    memset(map_a, 0, sizeof(map_a));
    map_a[REG_MAGIC] = 0x5Au;
    map_a[REG_VERSION] = BRIDGE_MAP_VERSION;
    ds18b20_init(&sensor, true);
    ds2431_init(&eeprom);
    memset(eeprom_write_data, 0, sizeof(eeprom_write_data));
    eeprom_write_block = 0u;
    eeprom_write_started = 0u;
    eeprom_write_ok = 0u;
    pio_mode = 0u;
    pio_write_value = 0u;
    pio_value = 0u;
    pio_phase = PIO_DONE;
    pio_started = 0u;
    pio_state = 0u;
    pio_status = 0xFFu;
    pio_sample_phase = PIO_SAMPLE_DONE;
    pio_sample_started = false;
    clear_results();
    scratch_cache_reset();

    memset(raw_mb, 0, sizeof(raw_mb));
    raw_mb[REG_RAW_STATUS - REG_RAW_BASE] = (uint8_t)OW_OK;
    pio_store_sample();
    raw_start_req = 0u;
    raw_active = 0u;
    raw_ctrl = 0u;
    raw_tx_len = 0u;
    raw_rx_len = 0u;
    raw_pullup_ms = 0u;
    raw_phase = RAW_IDLE;
    raw_status = (uint8_t)OW_OK;
    raw_presence = false;
    raw_did_reset = false;
    raw_search_started = false;
    raw_touch_started = false;
    raw_strong_on = false;
    raw_delay_started = false;
    raw_search_next_count = 0u;
    raw_search_next_ds = 0u;

    manager_state = MGR_SEARCH;
    pause_requested = 0u;
    paused = 0u;
    search_started = 0;
    power_started = 0;
    bus_parasite = true;
    roms_dirty = 1;
    g_cmd = 0u;                 /* a latched command belongs to no session */
    wd_init = false;
    wd_scheduled = true;
    wd_state = manager_state;
    wd_token = 0u;
    wd_progress_ms = 0u;
    wd_last_reset_ms = 0u;
    wd_reset_count = event_log_reset_count();
    wd_stalled = false;
}

static void clear_results(void)
{
    for (uint32_t i = 0u; i < DEV_MAX; i++) {
        temp_raw[i] = (int16_t)0x8000;
        temp_status[i] = 0xFFu;
    }
    memset(sp_sel, 0, sizeof(sp_sel));
    memset(eeprom_data, 0, sizeof(eeprom_data));
    eeprom_status = 0xFFu;
    last_error = 0u;
    ok_count = 0u;
    err_count = 0u;
}

/* Table-driven CRC-16/CCITT-FALSE.  The bitwise version blocked the CPU for
 * ~150 us inside publish(), and the I2C slave stretches while the CPU is busy:
 * the master then corrupts the byte it was transferring.  The table is built
 * once at init and the loop drops to ~25 us. */
static void crc_table_init(void)
{
    for (uint32_t i = 0u; i < 256u; i++) {
        uint16_t c = (uint16_t)(i << 8);

        for (int b = 0; b < 8; b++) {
            c = ((c & 0x8000u) != 0u)
                ? (uint16_t)((uint16_t)(c << 1) ^ 0x1021u)
                : (uint16_t)(c << 1);
        }
        crc_table[i] = c;
    }
}

/* Build state for the snapshot in progress. */
static uint8_t  pub_phase;
static uint32_t pub_pos;
static uint16_t pub_crc;
static uint16_t cycle_next;
uint32_t pub_phase_max[3];
uint32_t pub_phase_sum[3];
uint32_t pub_phase_cnt[3];
static uint32_t eep_start_max;
static uint32_t eep_poll_max;
static uint8_t diag_crc_ffff;
static uint8_t  crc_skip_tab[256];

static bool crc_skip(uint32_t i)
{
    return map_crc_skip(i);
}

/* One 64-byte quarter of the 256-byte map, copied in words.  The whole map is
 * four chunks: a full copy measured 14 us, which sits on the slave's ~20 us
 * service budget at 400 kHz. */
static void map_copy_chunk(uint8_t *dst, const uint8_t *src, uint32_t pos)
{
    for (uint32_t i = 0u; i < 16u; i++) {
        uint32_t word;

        memcpy(&word, src + pos + 4u * i, sizeof(word));
        memcpy(dst + pos + 4u * i, &word, sizeof(word));
    }
}

static void crc_skip_table_init(void)
{
    for (uint32_t i = 0u; i < 256u; i++) {
        crc_skip_tab[i] = crc_skip(i) ? 1u : 0u;
    }
}

/* Build the next snapshot into the map_build buffer. */
static void publish_fill(uint8_t *dst)
{
    uint8_t flags = FLAG_SNAPSHOT | FLAG_SEARCH_DONE;
    if (search_error != 0u) {
        flags |= FLAG_SEARCH_ERROR;
    }
    if (eeprom_status == 0u) {
        flags |= FLAG_EEPROM_OK;
    }
    if (err_count != 0u) {
        flags |= FLAG_TEMP_ERROR;
    }
    if (bus_parasite) {
        flags |= FLAG_BUS_PARASITE;
    }
    if (eeprom_write_ok != 0u) {
        flags |= FLAG_EEPROM_WRITE;
    }

    cycle_next = (uint16_t)(cycle + 1u);
    dst[REG_MAGIC] = 0x5Au;
    dst[REG_VERSION] = BRIDGE_MAP_VERSION;
    dst[REG_FLAGS] = flags;
    dst[REG_DEVICES] = (uint8_t)((device_count > DEV_MAX) ? DEV_MAX : device_count);
    dst[REG_DS18B20] = (uint8_t)((ds18b20_count > 255u) ? 255u : ds18b20_count);
    dst[REG_ERROR] = (uint8_t)last_error;
    dst[REG_CYCLE_L] = (uint8_t)(cycle_next & 0xFFu);
    dst[REG_CYCLE_H] = (uint8_t)(cycle_next >> 8);
    dst[REG_SPEED] = (uint8_t)g_i2c_speed;

    for (uint32_t i = 0u; (i < ds18b20_count) && (i < DEV_MAX); i++) {
        dst[REG_TEMP + 2u * i] = (uint8_t)((uint16_t)temp_raw[i] & 0xFFu);
        dst[REG_TEMP + 2u * i + 1u] = (uint8_t)((uint16_t)temp_raw[i] >> 8);
        dst[REG_TEMP_STATUS + i] = temp_status[i];
    }
    /* Slots this cycle did not fill must not keep the previous cycle's
     * readings: a rescan can leave fewer sensors than before. */
    for (uint32_t i = ds18b20_count; i < DEV_MAX; i++) {
        dst[REG_TEMP + 2u * i] = 0x00u;
        dst[REG_TEMP + 2u * i + 1u] = 0x80u;      /* 0x8000 = invalid */
        dst[REG_TEMP_STATUS + i] = 0xFFu;
    }

    memcpy((void *)&dst[REG_EEPROM], eeprom_data, 8u);
    dst[REG_EEPROM_STATUS] = eeprom_status;

    /* The host owns REG_SELECTED, so the snapshot carries the value that is
     * current at build time: the scratchpad below must match what the master
     * reads back from REG_SELECTED itself. */
    dst[REG_SELECTED] = g_regs[REG_SELECTED];

    /* A selection outside the DS18B20 table must not expose a stale
     * scratchpad: publish the invalid marker instead. */
    if ((dst[REG_SELECTED] & 0x0Fu) >= ds18b20_count) {
        memset(sp_sel, 0xFF, sizeof(sp_sel));
    }

    memcpy((void *)&dst[REG_SCRATCH], sp_sel, 9u);

    if (roms_dirty != 0u) {
        for (uint32_t i = 0u; (i < device_count) && (i < DEV_MAX); i++) {
            memcpy((void *)&dst[REG_ROMS + 8u * i], roms[i], 8u);
        }
        for (uint32_t i = device_count; i < DEV_MAX; i++) {
            memset((void *)&dst[REG_ROMS + 8u * i], 0xFF, 8u);
        }
        roms_dirty = 0u;
    }
}

/* One short step of the publish.  The CRC is spread over several calls: the
 * I2C slave can only keep the CPU busy for about eight bit times before the
 * master corrupts the byte it is transferring, and the whole 256-byte CRC is
 * far longer than that. */
static void publish_step(void){
    uint32_t t0 = NOW_CYCLES();
    uint8_t ph_in = pub_phase;

    switch (pub_phase) {
    case 0u:
        map_copy_chunk(map_build, map_live, pub_pos);
        pub_pos += 64u;
        if (pub_pos >= 256u) {
            publish_fill(map_build);
            pub_crc = 0xFFFFu;
            pub_pos = 0u;
            pub_phase = 1u;
        }
        break;

    case 1u: {
        uint32_t end = pub_pos + 32u;

        if (end > 256u) {
            end = 256u;
        }
        for (uint32_t i = pub_pos; i < end; i++) {
            if (crc_skip_tab[i] != 0u) {
                continue;
            }
            pub_crc = (uint16_t)((uint16_t)(pub_crc << 8) ^
                       crc_table[(uint8_t)((pub_crc >> 8) ^ map_build[i])]);
        }
        pub_pos = end;
        if (pub_pos >= 256u) {
            map_build[REG_MAP_CRC_L] = (uint8_t)(pub_crc & 0xFFu);
            map_build[REG_MAP_CRC_H] = (uint8_t)(pub_crc >> 8);
            pub_pos = 0u;
            pub_phase = 2u;
        }
        break;
    }

    default:
        if ((g_regs[REG_SELECTED] & 0x0Fu) != map_build[REG_SELECTED]) {
            /* A selection change restarts the build. */
            pub_phase = 0u;
            pub_pos = 0u;
            break;
        }
        if (pub_crc == 0xFFFFu) {
            if (diag_crc_ffff != 0xFFu) {
                diag_crc_ffff++;
            }
        }
        /* Even SEQ: the snapshot is stable.  A publish is now a pointer swap,
         * so there is no odd "update in progress" phase any more. */
        pub_seq = (uint8_t)(pub_seq + 2u);
        map_build[REG_SEQ] = pub_seq;
        {
            uint8_t *t = map_live;

            map_live = map_build;   /* single store: readers see one map */
            map_build = map_spare;
            map_spare = t;          /* buffer a running read may still hold */
        }
        cycle = cycle_next;
        pub_pos = 0u;
        pub_phase = 0u;
        manager_state = MGR_WAIT;
        ow_delay_start(200000u);
        break;
    }

    {
        uint32_t d = NOW_CYCLES() - t0;

        if (ph_in > 2u) {
            ph_in = 2u;
        }
        if (d > pub_phase_max[ph_in]) {
            pub_phase_max[ph_in] = d;
        }
        pub_phase_sum[ph_in] += d;
        pub_phase_cnt[ph_in]++;
    }
}

bool manager_publish_busy(void)
{
    return pub_phase != 0u;
}

uint8_t manager_crc_ffff_count(void)
{
    return diag_crc_ffff;
}

/* The map a read must serve.  Latched by the caller at the address match so a
 * swap in the middle of a transaction cannot mix two snapshots. */
const uint8_t *manager_map(void)
{
    return map_live;
}

/* The host owns the selection.  A change invalidates the scratchpad: what the
 * map publishes must belong to the index the master reads back, and the
 * previous sensor's scratchpad is a lie.  It becomes valid again when the
 * manager reads the newly selected sensor. */
void manager_select(uint8_t idx)
{
    g_regs[REG_SELECTED] = (uint8_t)(idx & 0x0Fu);
    memset(sp_sel, 0xFF, sizeof(sp_sel));
}

uint32_t manager_eep_start_max(void)
{
    return eep_start_max;
}

uint32_t manager_eep_poll_max(void)
{
    return eep_poll_max;
}

static void manager_search(void)
{
    ow_status_t st;

    if (search_started == 0u) {
        ow_search_begin(&search);
        search_next_count = 0;
        search_next_ds = 0;
        search_error = 0;
        search_done = 0;
        search_started = 1;
        map_live[REG_FLAGS] |= FLAG_BUSY;
        return;
    }

    st = ow_search_poll(&search);
    if (st == OW_BUSY) {
        return;
    }
    if (st == OW_OK) {
        if (search_next_count < DEV_MAX) {
            memcpy(roms_next[search_next_count], search.rom, 8u);
            if (search.rom[0] == OW_FAMILY_DS18B20) {
                search_next_ds++;
            }
        }
        search_next_count++;
        return;
    }

    search_started = 0;
    if (st == OW_END) {
        /* Only a complete pass replaces the published list: a failed rescan
         * leaves the last known-good devices in place instead of publishing a
         * truncated count over the old ROM map. */
        bool list_changed = (device_count != search_next_count) ||
                            (ds18b20_count != search_next_ds);

        for (uint32_t i = 0u; (i < search_next_count) && !list_changed; i++) {
            if (memcmp(roms[i], roms_next[i], 8u) != 0) {
                list_changed = true;
            }
        }
        memcpy(roms, roms_next, sizeof(roms));
        device_count = search_next_count;
        ds18b20_count = search_next_ds;
        if (list_changed) {
            scratch_cache_reset();
        }
        if (ds18b20_count == 0u) {
            bus_parasite = false;
        }
        search_done = 1;
        roms_dirty = 1;
    } else {
        search_error = (uint32_t)st;
    }

    if (rescan_auto == 0u) {
        clear_results();
    }
    rescan_auto = 0u;
    manager_state = (ds18b20_count != 0u && search_error == 0u) ? MGR_POWER
                                                               : MGR_EEPROM;
}

static void raw_finish(ow_status_t st, bool presence)
{
    uint8_t flags = MB_FLAG_DONE;

    if (raw_strong_on) {
        ow_hal_strong_pullup(false);
        raw_strong_on = false;
    }
    if ((raw_rx_len != 0u) && (raw_rx_len <= REG_RAW_RX_MAX)) {
        memcpy(&raw_mb[REG_RAW_RX - REG_RAW_BASE], raw_rx, raw_rx_len);
    }
    raw_mb[REG_RAW_STATUS - REG_RAW_BASE] = (uint8_t)st;
    if (st != OW_OK) {
        flags |= MB_FLAG_ERROR;
    }
    if (presence) {
        flags |= MB_FLAG_PRESENCE;
    } else if (raw_did_reset) {
        flags |= MB_FLAG_NO_PRESENCE;
    }
    raw_mb[REG_RAW_FLAGS - REG_RAW_BASE] = flags;
    raw_mb[REG_RAW_CTRL - REG_RAW_BASE] = 0u;

    raw_active = 0u;
    raw_phase = RAW_IDLE;
    raw_start_req = 0u;
    raw_search_started = false;
    raw_touch_started = false;
    raw_strong_on = false;
    raw_delay_started = false;
    /* A raw transaction can leave the timer/DMA configured for the last
     * primitive.  Reinitialize the engine before the regular manager runs
     * again; otherwise the next MGR_CONVERT/MGR_READ pass can arm a timer
     * that never produces its update event.  The host mock uses ow_hal_init()
     * to clear its virtual devices, so only do this on the target. */
#ifdef __arm__
    ow_hal_init();
#endif
    manager_state = MGR_WAIT;
    /* Keep a short service window open before the next autonomous cycle.
     * Back-to-back raw requests (for example a multi-block EEPROM read) are
     * then accepted here instead of waiting for the next full cycle.  A
     * pull-up-only request has no return data and keeps its exact duration. */
    if ((raw_ctrl & MB_CTRL_PULLUP_ONLY) == 0u) {
        ow_delay_start(200000u);
    }
}

static bool raw_accept(void)
{
    uint32_t i;

    if ((raw_start_req == 0u) || (raw_active != 0u)) {
        return raw_active != 0u;
    }
    if ((manager_state == MGR_WAIT) && ow_hal_busy()) {
        /* MGR_WAIT only arms the inter-cycle delay.  Complete it normally so
         * the timer/DMA are left in the same state as after a regular wait;
         * the caller keeps the manager in MGR_WAIT until the raw request is
         * accepted, so the regular cycle cannot slip into MGR_CONVERT. */
        if (!ow_delay_poll()) {
            return false;
        }
    }
    if ((manager_state != MGR_WAIT) || ow_hal_busy() ||
        manager_i2c_busy() || manager_publish_busy()) {
        return false;
    }

    raw_ctrl = raw_mb[REG_RAW_CTRL - REG_RAW_BASE];
    raw_tx_len = raw_mb[REG_RAW_TX_LEN - REG_RAW_BASE];
    raw_rx_len = raw_mb[REG_RAW_RX_LEN - REG_RAW_BASE];
    if (raw_tx_len > REG_RAW_TX_MAX) {
        raw_tx_len = REG_RAW_TX_MAX;
    }
    if (raw_rx_len > REG_RAW_RX_MAX) {
        raw_rx_len = REG_RAW_RX_MAX;
    }
    raw_pullup_ms = (uint16_t)(raw_mb[REG_RAW_PULLUP_L - REG_RAW_BASE] |
                               ((uint16_t)raw_mb[REG_RAW_PULLUP_H - REG_RAW_BASE] << 8));
    for (i = 0u; i < raw_tx_len; i++) {
        raw_tx[i] = raw_mb[REG_RAW_TX - REG_RAW_BASE + i];
    }
    memset(raw_rx, 0, sizeof(raw_rx));
    raw_mb[REG_RAW_CTRL - REG_RAW_BASE] = 0u;
    raw_start_req = 0u;
    raw_active = 1u;
    raw_status = (uint8_t)OW_BUSY;
    raw_presence = false;
    raw_did_reset = ((raw_ctrl & (MB_CTRL_NO_RESET | MB_CTRL_PULLUP_ONLY |
                                  MB_CTRL_SEARCH | MB_CTRL_TOUCH)) == 0u);
    raw_search_started = false;
    raw_touch_started = false;
    raw_strong_on = false;
    raw_delay_started = false;
    raw_mb[REG_RAW_FLAGS - REG_RAW_BASE] = MB_FLAG_BUSY;
    raw_mb[REG_RAW_STATUS - REG_RAW_BASE] = (uint8_t)OW_BUSY;
    manager_state = MGR_RAW;

    if ((raw_ctrl & MB_CTRL_TOUCH) != 0u) {
        raw_rx_len = 1u;
        raw_phase = RAW_TOUCH;
    } else if ((raw_ctrl & MB_CTRL_SEARCH) != 0u) {
        raw_phase = RAW_SEARCH;
    } else if ((raw_ctrl & MB_CTRL_PULLUP_ONLY) != 0u) {
        raw_phase = RAW_PULLUP_WAIT;
    } else if ((raw_ctrl & MB_CTRL_RESET_ONLY) != 0u) {
        raw_phase = RAW_RESET_ARM;
    } else if ((raw_ctrl & MB_CTRL_NO_RESET) != 0u) {
        if (raw_tx_len != 0u) {
            ow_hal_strong_pullup(false);
            ow_tx_reset();
            raw_phase = RAW_TX_BUILD;
        } else if (raw_rx_len != 0u) {
            ow_hal_strong_pullup(false);
            if (!ow_read_start(raw_rx_len)) {
                raw_phase = RAW_DONE;
                raw_status = (uint8_t)OW_BUS_ERROR;
            } else {
                raw_phase = RAW_RX_WAIT;
            }
        } else {
            raw_phase = ((raw_ctrl & MB_CTRL_STRONG) != 0u)
                        ? RAW_PULLUP_WAIT : RAW_DONE;
        }
    } else {
        raw_phase = RAW_RESET_ARM;
    }
    return true;
}

static void raw_poll(void)
{
    ow_status_t st;

    if (raw_active == 0u) {
        (void)raw_accept();
        return;
    }

    switch (raw_phase) {
    case RAW_RESET_ARM:
        if (ow_hal_busy()) {
            return;
        }
        /* A previous strong pull-up leaves PA10 push-pull; the reset and the
         * following read slots need the open-drain pad. */
        ow_hal_strong_pullup(false);
        ow_reset_start();
        raw_phase = RAW_RESET_WAIT;
        return;

    case RAW_RESET_WAIT: {
        bool presence = false;

        st = ow_reset_poll(&presence);
        if (st == OW_BUSY) {
            return;
        }
        if (st != OW_OK) {
            raw_finish(st, false);
            return;
        }
        raw_presence = presence;
        if (!presence && (raw_tx_len != 0u || raw_rx_len != 0u)) {
            raw_finish(OW_NO_PRESENCE, false);
            return;
        }
        if ((raw_ctrl & MB_CTRL_RESET_ONLY) != 0u) {
            if (((raw_ctrl & MB_CTRL_STRONG) != 0u) && presence) {
                raw_phase = RAW_PULLUP_WAIT;
            } else {
                raw_finish(OW_OK, presence);
            }
            return;
        }
        if (((raw_ctrl & MB_CTRL_STRONG) != 0u) &&
            ((raw_ctrl & (MB_CTRL_RESET_ONLY | MB_CTRL_PULLUP_ONLY |
                          MB_CTRL_TOUCH)) == 0u) &&
            (raw_rx_len == 0u) && (raw_tx_len != 0u)) {
            /* Parasite-powered DS18B20s need the strong pull-up during the
             * Convert T command, not only during the conversion. */
            ow_hal_strong_pullup(true);
            raw_strong_on = true;
            raw_mb[REG_RAW_FLAGS - REG_RAW_BASE] |= MB_FLAG_STRONG;
        }
        if (raw_tx_len != 0u) {
            ow_tx_reset();
            raw_phase = RAW_TX_BUILD;
        } else if (raw_rx_len != 0u) {
            if (!ow_read_start(raw_rx_len)) {
                raw_finish(OW_BUS_ERROR, presence);
            } else {
                raw_phase = RAW_RX_WAIT;
            }
        } else if ((raw_ctrl & MB_CTRL_STRONG) != 0u) {
            raw_phase = RAW_PULLUP_WAIT;
        } else {
            raw_finish(OW_OK, presence);
        }
        return;
    }

    case RAW_TX_BUILD: {
        uint16_t left = ow_tx_build(raw_tx, raw_tx_len);

        if (left != 0u) {
            return;
        }
        if (!ow_tx_fire(raw_tx_len)) {
            raw_finish(OW_BUS_ERROR, raw_presence);
            return;
        }
        raw_phase = RAW_TX_WAIT;
        return;
    }

    case RAW_TX_WAIT:
        st = ow_write_poll();
        if (st == OW_BUSY) {
            return;
        }
        if (st != OW_OK) {
            raw_finish(st, raw_presence);
            return;
        }
        if (raw_rx_len != 0u) {
            if (!raw_strong_on) {
                ow_hal_strong_pullup(false);
            }
            if (!ow_read_start(raw_rx_len)) {
                raw_finish(OW_BUS_ERROR, raw_presence);
            } else {
                raw_phase = RAW_RX_WAIT;
            }
        } else if ((raw_ctrl & MB_CTRL_STRONG) != 0u) {
            ow_delay_start((raw_pullup_ms != 0u)
                           ? ((uint32_t)raw_pullup_ms * 1000u) : 1u);
            raw_delay_started = true;
            raw_phase = RAW_PULLUP_WAIT;
        } else if ((raw_ctrl & MB_CTRL_RESET_AFTER) != 0u) {
            raw_phase = RAW_POST_RESET_ARM;
        } else {
            raw_finish(OW_OK, raw_presence);
        }
        return;

    case RAW_RX_WAIT:
        st = ow_read_poll(raw_rx);
        if (st == OW_BUSY) {
            return;
        }
        if (st != OW_OK) {
            raw_finish(st, raw_presence);
            return;
        }
        if ((raw_ctrl & MB_CTRL_STRONG) != 0u) {
            raw_phase = RAW_PULLUP_WAIT;
        } else if ((raw_ctrl & MB_CTRL_RESET_AFTER) != 0u) {
            raw_phase = RAW_POST_RESET_ARM;
        } else {
            raw_finish(OW_OK, raw_presence);
        }
        return;

    case RAW_PULLUP_WAIT:
        if (!raw_delay_started) {
            if (ow_hal_busy()) {
                return;
            }
            if (!raw_strong_on) {
                ow_hal_strong_pullup(true);
                raw_strong_on = true;
                raw_mb[REG_RAW_FLAGS - REG_RAW_BASE] |= MB_FLAG_STRONG;
            }
            ow_delay_start((raw_pullup_ms != 0u)
                           ? ((uint32_t)raw_pullup_ms * 1000u) : 1u);
            raw_delay_started = true;
            return;
        }
        if (!ow_delay_poll()) {
            return;
        }
        if (raw_strong_on) {
            ow_hal_strong_pullup(false);
            raw_strong_on = false;
        }
        raw_mb[REG_RAW_FLAGS - REG_RAW_BASE] &= (uint8_t)~MB_FLAG_STRONG;
        raw_delay_started = false;
        if ((raw_ctrl & MB_CTRL_RESET_AFTER) != 0u) {
            raw_phase = RAW_POST_RESET_ARM;
        } else {
            raw_finish(OW_OK, raw_presence);
        }
        return;

    case RAW_SEARCH:
        if (!raw_search_started) {
            ow_search_begin(&search);
            raw_search_next_count = 0u;
            raw_search_next_ds = 0u;
            raw_search_started = true;
            return;
        }
        st = ow_search_poll(&search);
        if (st == OW_BUSY) {
            return;
        }
        if (st == OW_OK) {
            if (raw_search_next_count < DEV_MAX) {
                memcpy(roms_next[raw_search_next_count], search.rom, 8u);
                if (search.rom[0] == OW_FAMILY_DS18B20) {
                    raw_search_next_ds++;
                }
            }
            raw_search_next_count++;
            return;
        }
        if (st == OW_END) {
            memcpy(roms, roms_next, sizeof(roms));
            device_count = raw_search_next_count;
            ds18b20_count = raw_search_next_ds;
            search_done = 1u;
            search_error = 0u;
            roms_dirty = 1u;
            raw_search_started = false;
    raw_touch_started = false;
    raw_strong_on = false;
    raw_delay_started = false;
            raw_phase = RAW_PUBLISH;
            return;
        }
        raw_finish(st, false);
        return;

    case RAW_PUBLISH:
        if (manager_i2c_busy()) {
            return;
        }
        publish_step();
        if ((pub_phase == 0u) && (manager_state == MGR_WAIT)) {
            raw_finish(OW_OK, raw_presence);
        }
        return;

    case RAW_POST_RESET_ARM:
        if (ow_hal_busy()) {
            return;
        }
        ow_hal_strong_pullup(false);
        ow_reset_start();
        raw_phase = RAW_POST_RESET_WAIT;
        return;

    case RAW_POST_RESET_WAIT: {
        bool presence = false;

        st = ow_reset_poll(&presence);
        if (st == OW_BUSY) {
            return;
        }
        raw_finish(st, presence);
        return;
    }

    case RAW_TOUCH:
        if (!raw_touch_started) {
            if (ow_hal_busy()) {
                return;
            }
            ow_hal_touch((raw_tx_len != 0u && raw_tx[0] != 0u) ? 1u : 0u);
            raw_touch_started = true;
            return;
        }
        if (!ow_hal_done()) {
            return;
        }
        raw_rx[0] = (uint8_t)((ow_hal_touch_value() <= OW_T_SAMPLE_MAX)
                              ? 1u : 0u);
        raw_rx_len = 1u;
        /* The Read Power Supply bit is followed by a short strong pulse:
         * parasite-powered devices charge the bus and the pad is forced
         * high, so the next reset/read does not start on a low line. */
        ow_hal_strong_pullup(true);
        raw_strong_on = true;
        raw_mb[REG_RAW_FLAGS - REG_RAW_BASE] |= MB_FLAG_STRONG;
        ow_delay_start(1000u);
        raw_delay_started = true;
        raw_phase = RAW_TOUCH_PULLUP;
        return;

    case RAW_TOUCH_PULLUP:
        if (!ow_delay_poll()) {
            return;
        }
        if (raw_strong_on) {
            ow_hal_strong_pullup(false);
            raw_strong_on = false;
        }
        raw_mb[REG_RAW_FLAGS - REG_RAW_BASE] &= (uint8_t)~MB_FLAG_STRONG;
        raw_delay_started = false;
        raw_finish(OW_OK, raw_presence);
        return;

    case RAW_DONE:
    default:
        raw_finish((ow_status_t)raw_status, raw_presence);
        return;
    }
}

void manager_poll(void)
{
    ow_status_t st;

    if ((raw_active != 0u) || (raw_start_req != 0u)) {
        raw_poll();
        if ((raw_active != 0u) || (manager_state == MGR_RAW)) {
            return;
        }
        if ((raw_start_req != 0u) && (manager_state == MGR_WAIT)) {
            /* Do not let the regular cycle leave MGR_WAIT while a raw
             * request is waiting for the inter-cycle delay to finish. */
            return;
        }
    }

    if ((manager_state == MGR_WAIT) && (pause_requested != 0u)) {
        if (ow_hal_busy() && !ow_delay_poll()) {
            return;              /* let the inter-cycle delay finish normally */
        }
        paused = 1u;
    }
    if (paused != 0u) {
        return;
    }

    if ((g_cmd != 0u) && (manager_state == MGR_WAIT) && ow_delay_poll()) {
        uint8_t cmd = g_cmd;
        g_cmd = 0;

        if (cmd == 1u) {
            manager_state = MGR_SEARCH;
            search_started = 0;
            search_done = 0;
            map_live[REG_FLAGS] |= FLAG_BUSY;
            return;
        }
        if (cmd == 2u) {
            eeprom_started = 0;
            manager_state = MGR_EEPROM;
            map_live[REG_FLAGS] |= FLAG_BUSY;
            return;
        }
        if (cmd == 3u) {
            cycle = 0;
            clear_results();
            return;
        }
        if (cmd == CMD_EEPROM_WRITE) {
            eeprom_write_started = 0u;
            eeprom_write_ok = 0u;
            manager_state = MGR_EEPROM_WRITE;
            map_live[REG_FLAGS] |= FLAG_BUSY;
            return;
        }
        if ((cmd == CMD_PIO_READ) || (cmd == CMD_PIO_WRITE)) {
            pio_started = 0u;
            pio_phase = PIO_RESET_ARM;
            manager_state = MGR_PIO;
            map_live[REG_FLAGS] |= FLAG_BUSY;
            return;
        }
        return;
    }

    switch (manager_state) {
    case MGR_SEARCH:
        manager_search();
        break;

    case MGR_POWER:
        if (power_started == 0u) {
            if (ow_hal_busy()) {
                return;
            }
            if (!ds18b20_power_supply_start(&sensor, 0)) {
                last_error = OW_PARAM;
                err_count++;
                manager_state = MGR_CONVERT;
                return;
            }
            power_started = 1u;
            return;
        } else {
            bool parasite = true;

            st = ds18b20_power_supply_poll(&sensor, &parasite);
            if (st == OW_BUSY) {
                return;
            }
            power_started = 0u;
            if (st == OW_OK) {
                bus_parasite = parasite;
            } else {
                /* Conservative fallback: an unknown bus may contain parasite
                 * sensors, so keep strong pull-up available for this cycle. */
                bus_parasite = true;
                last_error = (uint32_t)st;
                err_count++;
            }
            ds18b20_init(&sensor, bus_parasite);
            convert_started = 0u;
            manager_state = MGR_CONVERT;
        }
        break;

    case MGR_CONVERT:
        if (convert_started == 0u) {
            if (ow_hal_busy()) {
                return;
            }
            clear_results();
            if (!ds18b20_convert_start(&sensor, 0)) {
                last_error = (uint32_t)OW_PARAM;
                err_count++;
                manager_state = MGR_EEPROM;
                return;
            }
            convert_started = 1;
            return;
        }
        st = ds18b20_convert_poll(&sensor);
        if (st == OW_BUSY) {
            return;
        }
        convert_started = 0;
        if (st != OW_OK) {
            last_error = (uint32_t)st;
            err_count++;
            manager_state = MGR_EEPROM;
            return;
        }
        read_dev = 0;
        read_sensor = 0;
        read_started = 0;
        manager_state = MGR_READ;
        break;

    case MGR_READ:
        /* device_count counts every device the search found, while roms[]
         * stores at most DEV_MAX of them: walk only the stored range. */
        while ((read_dev < rom_count()) && (roms[read_dev][0] != OW_FAMILY_DS18B20)) {
            read_dev++;
        }
        if ((read_dev >= rom_count()) || (read_sensor >= DEV_MAX)) {
            manager_state = MGR_EEPROM;
            return;
        }
        if (read_started == 0u) {
            if (ow_hal_busy()) {
                return;
            }
            if (!ds18b20_read_start(&sensor, roms[read_dev])) {
                /* Refused start must not be published as a fresh reading of
                 * whatever the previous sensor left in sensor.raw. */
                temp_status[read_sensor] = (uint8_t)OW_PARAM;
                temp_raw[read_sensor] = (int16_t)0x8000;
                err_count++;
                last_error = (uint32_t)OW_PARAM;
                if (read_sensor == (uint32_t)(g_regs[REG_SELECTED] & 0x0Fu)) {
                    memset(sp_sel, 0xFF, sizeof(sp_sel));
                }
                read_dev++;
                read_sensor++;
                return;
            }
            read_started = 1;
            return;
        }
        {
            st = ds18b20_read_poll(&sensor);
            if (st == OW_BUSY) {
                return;
            }
            temp_status[read_sensor] = (uint8_t)st;
            if (st == OW_OK) {
                temp_raw[read_sensor] = sensor.raw;
                memcpy(scratchpad_cache[read_sensor], sensor.sp, 9u);
                scratchpad_valid |= (uint16_t)(1u << read_sensor);
                ok_count++;
            } else {
                temp_raw[read_sensor] = (int16_t)0x8000;
                memset(scratchpad_cache[read_sensor], 0xFF, 9u);
                scratchpad_valid &= (uint16_t)~(1u << read_sensor);
                err_count++;
                last_error = (uint32_t)st;
            }
            scratch_cache_meta();
            if ((st == OW_OK) &&
                (read_sensor == (uint32_t)(g_regs[REG_SELECTED] & 0x0Fu))) {
                memcpy(sp_sel, sensor.sp, 9u);
            }
            read_dev++;
            read_sensor++;
            read_started = 0;
        }
        break;

    case MGR_EEPROM: {
        uint32_t i;
        uint32_t found = 0;

        if (eeprom_started == 0u) {
            uint32_t t0 = NOW_CYCLES();
            uint32_t d;

            for (i = 0u; (i < device_count) && (i < DEV_MAX); i++) {
                if (roms[i][0] == OW_FAMILY_DS2431) {
                    found = 1;
                    break;
                }
            }
            if ((found == 0u) || ow_hal_busy()) {
                if (found == 0u) {
                    eeprom_status = 0xFFu;
                    pio_sample_phase = PIO_SAMPLE_RESET;
                    pio_sample_started = false;
                    manager_state = MGR_PIO_SAMPLE;
                }
                return;
            }
            if (!ds2431_read_start(&eeprom, roms[i], 0u, eeprom_data, 8u)) {
                eeprom_status = 0xFFu;
                pio_sample_phase = PIO_SAMPLE_RESET;
                pio_sample_started = false;
                manager_state = MGR_PIO_SAMPLE;
                return;
            }
            d = NOW_CYCLES() - t0;
            if (d > eep_start_max) {
                eep_start_max = d;
            }
            eeprom_started = 1;
            return;
        }
        {
            uint32_t t0 = NOW_CYCLES();
            uint32_t d;

            st = ds2431_read_poll(&eeprom);
            d = NOW_CYCLES() - t0;
            if (d > eep_poll_max) {
                eep_poll_max = d;
            }
        }
        if (st == OW_BUSY) {
            return;
        }
        eeprom_status = (uint8_t)st;
        eeprom_started = 0;
        pio_sample_phase = PIO_SAMPLE_RESET;
        pio_sample_started = false;
        manager_state = MGR_PIO_SAMPLE;
        break;
    }

    case MGR_EEPROM_WRITE: {
        uint32_t i;
        uint32_t found = 0;

        if (eeprom_write_started == 0u) {
            if (ow_hal_busy()) {
                return;
            }
            if (eeprom_write_block >= 16u) {
                eeprom_status = (uint8_t)OW_PARAM;
                eeprom_write_ok = 0u;
                g_regs[REG_CMD] = 0x81u;
                pio_sample_phase = PIO_SAMPLE_RESET;
                pio_sample_started = false;
                manager_state = MGR_PUBLISH;
                break;
            }
            for (i = 0u; (i < device_count) && (i < DEV_MAX); i++) {
                if (roms[i][0] == OW_FAMILY_DS2431) {
                    found = 1;
                    break;
                }
            }
            if (found == 0u) {
                eeprom_status = 0xFFu;
                eeprom_write_ok = 0u;
                g_regs[REG_CMD] = 0x81u;
                pio_sample_phase = PIO_SAMPLE_RESET;
                pio_sample_started = false;
                manager_state = MGR_PUBLISH;
                break;
            }
            if (!ds2431_write_start(&eeprom, roms[i],
                                    (uint16_t)(eeprom_write_block * 8u),
                                    eeprom_write_data)) {
                eeprom_status = (uint8_t)OW_PARAM;
                eeprom_write_ok = 0u;
                g_regs[REG_CMD] = 0x81u;
                pio_sample_phase = PIO_SAMPLE_RESET;
                pio_sample_started = false;
                manager_state = MGR_PUBLISH;
                break;
            }
            eeprom_write_started = 1u;
            return;
        }
        st = ds2431_write_poll(&eeprom);
        if (st == OW_BUSY) {
            return;
        }
        eeprom_status = (uint8_t)st;
        eeprom_write_ok = (st == OW_OK) ? 1u : 0u;
        g_regs[REG_CMD] = (st == OW_OK) ? 0x80u : 0x81u;
        eeprom_write_started = 0u;
        pio_sample_phase = PIO_SAMPLE_RESET;
        pio_sample_started = false;
        manager_state = MGR_PUBLISH;
        break;
    }

    case MGR_PIO_SAMPLE: {
        bool presence = false;
        uint32_t i;

        if (!pio_sample_started) {
            bool found = false;

            for (i = 0u; (i < device_count) && (i < DEV_MAX); i++) {
                if (roms[i][0] == OW_FAMILY_DS2413) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                pio_status = 0xFFu;
                pio_store_sample();
                manager_state = MGR_PUBLISH;
                break;
            }
            if (ow_hal_busy()) {
                return;
            }
            pio_sample_started = true;
            pio_sample_phase = PIO_SAMPLE_RESET;
        }

        switch (pio_sample_phase) {
        case PIO_SAMPLE_RESET:
            if (ow_hal_busy()) {
                return;
            }
            ow_hal_strong_pullup(false);
            ow_reset_start();
            pio_sample_phase = PIO_SAMPLE_RESET_WAIT;
            return;

        case PIO_SAMPLE_RESET_WAIT:
            st = ow_reset_poll(&presence);
            if (st == OW_BUSY) {
                return;
            }
            if ((st != OW_OK) || !presence) {
                pio_status = (st != OW_OK) ? (uint8_t)st
                                           : (uint8_t)OW_NO_PRESENCE;
                pio_store_sample();
                pio_sample_started = false;
                manager_state = MGR_PUBLISH;
                break;
            }
            {
                static const uint8_t cmd[2] = { 0xCCu, 0xF5u };

                if (!ow_write_start(cmd, 2u)) {
                    pio_status = (uint8_t)OW_PARAM;
                    pio_store_sample();
                    pio_sample_started = false;
                    manager_state = MGR_PUBLISH;
                    break;
                }
            }
            pio_sample_phase = PIO_SAMPLE_WRITE_WAIT;
            return;

        case PIO_SAMPLE_WRITE_WAIT:
            st = ow_write_poll();
            if (st == OW_BUSY) {
                return;
            }
            if (st != OW_OK) {
                pio_status = (uint8_t)st;
                pio_store_sample();
                pio_sample_started = false;
                manager_state = MGR_PUBLISH;
                break;
            }
            if (!ow_read_start(1u)) {
                pio_status = (uint8_t)OW_PARAM;
                pio_store_sample();
                pio_sample_started = false;
                manager_state = MGR_PUBLISH;
                break;
            }
            pio_sample_phase = PIO_SAMPLE_READ;
            return;

        case PIO_SAMPLE_READ:
            st = ow_read_poll(&pio_state);
            if (st == OW_BUSY) {
                return;
            }
            pio_status = (st == OW_OK) ? 0u : (uint8_t)st;
            pio_store_sample();
            pio_sample_started = false;
            manager_state = MGR_PUBLISH;
            break;

        default:
            pio_status = 0xFFu;
            pio_store_sample();
            pio_sample_started = false;
            manager_state = MGR_PUBLISH;
            break;
        }
        break;
    }

    case MGR_PIO: {
        uint8_t cmd[4];
        uint16_t n;
        bool presence = false;

        switch (pio_phase) {
        case PIO_RESET_ARM:
            if (ow_hal_busy()) {
                return;
            }
            g_regs[REG_CMD] = 0x40u;
            ow_hal_strong_pullup(false);
            ow_reset_start();
            pio_phase = PIO_RESET_WAIT;
            return;

        case PIO_RESET_WAIT:
            st = ow_reset_poll(&presence);
            if (st == OW_BUSY) {
                return;
            }
            if ((st != OW_OK) || !presence) {
                g_regs[REG_CMD] = 0x81u;
                goto pio_finish;
            }
            cmd[0] = 0xCCu;                /* single DS2413: Skip ROM */
            if (pio_mode == CMD_PIO_READ) {
                cmd[1] = 0xF5u;
                n = 2u;
            } else {
                uint8_t d = (uint8_t)((pio_write_value & 0x03u) | 0xFCu);
                cmd[1] = 0x5Au;
                cmd[2] = d;
                cmd[3] = (uint8_t)~d;
                n = 4u;
            }
            if (!ow_write_start(cmd, n)) {
                g_regs[REG_CMD] = 0x81u;
                goto pio_finish;
            }
            pio_phase = PIO_WRITE_WAIT;
            return;

        case PIO_WRITE_WAIT:
            st = ow_write_poll();
            if (st == OW_BUSY) {
                return;
            }
            if (st != OW_OK) {
                g_regs[REG_CMD] = 0x81u;
                goto pio_finish;
            }
            if (!ow_read_start(1u)) {
                g_regs[REG_CMD] = 0x81u;
                goto pio_finish;
            }
            pio_phase = PIO_READ_WAIT;
            return;

        case PIO_READ_WAIT:
            st = ow_read_poll(&pio_value);
            if (st == OW_BUSY) {
                return;
            }
            if (st != OW_OK) {
                g_regs[REG_CMD] = 0x81u;
                goto pio_finish;
            }
            raw_mb[REG_RAW_RX - REG_RAW_BASE] = pio_value;
            if ((pio_mode == CMD_PIO_WRITE) && (pio_value != 0xAAu)) {
                g_regs[REG_CMD] = 0x81u;
            } else {
                g_regs[REG_CMD] = 0x80u;
            }
            goto pio_finish;

        default:
            g_regs[REG_CMD] = 0x81u;
            goto pio_finish;
        }

pio_finish:
        pio_started = 0u;
        pio_phase = PIO_DONE;
        manager_state = MGR_WAIT;
        map_live[REG_FLAGS] &= (uint8_t)~FLAG_BUSY;
        ow_delay_start(200000u);
        break;
    }

    case MGR_PUBLISH:
        /* I2C bridge must not be in the middle of a transaction. */
        if (manager_i2c_busy()) {
            return;
        }
        publish_step();
        break;

    case MGR_WAIT:
        if (!ow_delay_poll()) {
            return;
        }
        wait_cycles++;
        if ((wait_cycles >= RESCAN_CYCLES) || (ds18b20_count == 0u)) {
            wait_cycles = 0u;
            search_started = 0u;
            search_done = 0u;
            rescan_auto = 1u;       /* keep the last readings while searching */
            manager_state = MGR_SEARCH;
            map_live[REG_FLAGS] |= FLAG_BUSY;
            break;
        }
        manager_state = (ds18b20_count != 0u) ? MGR_CONVERT : MGR_EEPROM;
        map_live[REG_FLAGS] |= FLAG_BUSY;
        break;

    default:
        manager_state = MGR_SEARCH;
        break;
    }
}

static void manager_stall_recover(void)
{
    ow_hal_cancel();
    ds18b20_init(&sensor, bus_parasite);
    ds2431_init(&eeprom);
    manager_state = MGR_SEARCH;
    search_started = 0u;
    search_done = 0u;
    power_started = 0u;
    convert_started = 0u;
    read_started = 0u;
    read_dev = 0u;
    read_sensor = 0u;
    eeprom_started = 0u;
    eeprom_write_started = 0u;
    eeprom_write_ok = 0u;
    pio_started = 0u;
    pio_phase = PIO_DONE;
    pio_sample_phase = PIO_SAMPLE_DONE;
    pio_sample_started = false;
    rescan_auto = 1u;
    roms_dirty = 1u;
    g_cmd = 0u;
    pause_requested = 0u;
    paused = 0u;
    if (raw_active != 0u) {
        raw_mb[REG_RAW_FLAGS - REG_RAW_BASE] = MB_FLAG_DONE | MB_FLAG_ERROR;
        raw_mb[REG_RAW_STATUS - REG_RAW_BASE] = (uint8_t)OW_TIMEOUT;
        raw_mb[REG_RAW_CTRL - REG_RAW_BASE] = 0u;
        raw_active = 0u;
        raw_phase = RAW_IDLE;
        raw_start_req = 0u;
        raw_search_started = false;
    raw_touch_started = false;
    raw_strong_on = false;
    raw_delay_started = false;
    }
    last_error = OW_TIMEOUT;
    err_count++;
    map_live[REG_FLAGS] |= FLAG_BUSY | FLAG_TEMP_ERROR;
}

static uint32_t mix32(uint32_t value)
{
    value ^= value >> 16;
    value *= 0x7FEB352Du;
    value ^= value >> 15;
    value *= 0x846CA68Bu;
    value ^= value >> 16;
    return value;
}

static uint32_t manager_progress_token(void)
{
    uint32_t token = manager_state ^ ((uint32_t)cycle << 3);

    token = mix32(token ^ ((uint32_t)sensor.phase << 8) ^
                  ((uint32_t)sensor.stage << 12) ^
                  ((uint32_t)search.phase << 16) ^
                  ((uint32_t)(uint8_t)search.bit << 20) ^
                  ((uint32_t)search_next_count << 24));
    token = mix32(token ^ ((uint32_t)eeprom.phase << 8) ^
                  ((uint32_t)eeprom.mode << 12) ^
                  ((uint32_t)pub_phase << 16) ^
                  ((uint32_t)pub_pos << 20) ^
                  ((uint32_t)read_dev << 24) ^
                  ((uint32_t)read_sensor << 28) ^
                  ((uint32_t)eeprom_write_started << 20) ^
                  ((uint32_t)eeprom_write_block << 24) ^
                  ((uint32_t)pio_phase << 8) ^
                  ((uint32_t)pio_started << 16) ^
                  ((uint32_t)pio_sample_phase << 24));
    token = mix32(token ^ (raw_active ? 1u : 0u) ^
                  ((uint32_t)raw_phase << 8) ^
                  ((uint32_t)raw_start_req << 16));
    return mix32(token ^ power_started ^ (convert_started << 1) ^
                 (read_started << 2) ^ (eeprom_started << 3) ^
                 (ow_hal_busy() ? 1u : 0u));
}

void manager_force_stall(void)
{
    if (ow_hal_busy()) {
        return;
    }
    ow_hal_wait(10000000u);
    manager_state = MGR_CONVERT;
    convert_started = 1u;
    map_live[REG_FLAGS] |= FLAG_BUSY;
    wd_init = false;
}

void manager_watchdog_set_scheduled(bool scheduled)
{
    wd_scheduled = scheduled;
}

bool manager_watchdog_poll(uint32_t now_ms)
{
    uint16_t cycle_now = (uint16_t)cycle;
    uint32_t token = manager_progress_token();

    if (!wd_init) {
        wd_init = true;
        wd_state = manager_state;
        wd_token = token;
        wd_progress_ms = now_ms;
        wd_stalled = false;
        return false;
    }
    if (!wd_scheduled || (paused != 0u)) {
        wd_progress_ms = now_ms;
        return false;
    }
    if ((manager_state != wd_state) || (token != wd_token)) {
        if (wd_reset_count != 0u) {
            wd_reset_count = 0u;
            event_log_set_reset_count(0u);
        }
        wd_state = manager_state;
        wd_token = token;
        wd_progress_ms = now_ms;
        wd_stalled = false;
        return false;
    }
    if (manager_state == MGR_WAIT) {
        if (!ow_hal_busy()) {
            wd_progress_ms = now_ms;
            return false;
        }
        /* The idle delay is only 200 ms; a 1-Wire pass still "active" after
         * this long is wedged and would hold MGR_WAIT forever. */
        if ((uint32_t)(now_ms - wd_progress_ms) < MGR_WAIT_STALL_MS) {
            return false;
        }
    } else if ((uint32_t)(now_ms - wd_progress_ms) < MGR_STALL_MS) {
        return false;
    }

    if (!wd_stalled) {
        ow_hal_debug_t hw;

        ow_hal_debug_snapshot(&hw);
        event_log_add(EVENT_MGR_STALL, (uint8_t)manager_state,
                      EVENT_REASON_TIMEOUT, 0u, cycle_now);
        event_log_add_ex(EVENT_MGR_STALL_DETAIL, (uint8_t)sensor.phase,
                         (uint8_t)hw.timer_status, (uint8_t)hw.timer_control,
                         (uint16_t)hw.timer_counter, (uint16_t)hw.timer_period);
        event_log_add_ex(EVENT_MGR_DMA_DETAIL, (uint8_t)hw.timer_repeat,
                         (uint8_t)hw.dma3_control, (uint8_t)hw.dma4_control,
                         (uint16_t)hw.dma3_remaining,
                         (uint16_t)hw.dma4_remaining);
        event_log_add_ex(EVENT_MGR_STATE_DETAIL,
                          (uint8_t)((ow_hal_busy() ? 1u : 0u) |
                                    (manager_started_flags() << 2)),
                          0u, manager_read_pos(),
                          (uint16_t)((uint16_t)manager_sensor_phase() |
                                     ((uint16_t)manager_sensor_stage() << 4) |
                                     ((uint16_t)manager_eeprom_phase() << 8) |
                                     ((uint16_t)manager_eeprom_mode() << 12)),
                          ow_hal_reprog_count());
        wd_stalled = true;
    }
    if ((wd_last_reset_ms != 0u) &&
        ((uint32_t)(now_ms - wd_last_reset_ms) < MGR_STALL_RESET_WINDOW)) {
        wd_reset_count++;
    } else {
        wd_reset_count = 1u;
    }
    wd_last_reset_ms = now_ms;
    event_log_set_reset_count(wd_reset_count);
    event_log_add(EVENT_MGR_RECOVER, (uint8_t)manager_state,
                  EVENT_REASON_TIMEOUT, 0u, cycle_now);

    if (wd_reset_count >= MGR_STALL_MAX_RESETS) {
        event_log_add(EVENT_SYSTEM_RESET, (uint8_t)manager_state,
                      EVENT_REASON_REPEAT, HEALTH_SW_RESET, cycle_now);
        return true;
    }
    manager_stall_recover();
    wd_state = manager_state;
    wd_token = manager_progress_token();
    wd_progress_ms = now_ms;
    wd_stalled = false;
    return false;
}











