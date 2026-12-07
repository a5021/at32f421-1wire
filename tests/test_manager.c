#include "test.h"
#include "event_log.h"
#include "ow_hal_mock.h"
#include "manager.h"
#include "onewire.h"
#include "ds18b20.h"

static const uint8_t rom[8] = {
    0x28, 0x7F, 0x1E, 0x5B, 0x16, 0x03, 0x00, 0xFE
};

static const uint8_t eep_rom[8] = {
    0x2D, 0xF8, 0x47, 0x60, 0x26, 0x00, 0x00, 0x69
};

/* Strong replacement for the weak stub in manager.c so the publish gate can
 * be exercised. */
static bool i2c_busy_stub;

bool manager_i2c_busy(void)
{
    return i2c_busy_stub;
}

/* Independent map CRC-16/CCITT-FALSE over the same skip ranges the firmware
 * and the RP2040 tester use.  It is written from the protocol spec, so a bug
 * in manager.c's table or ranges shows up as a mismatch. */
static bool crc_skip_byte(uint32_t i)
{
    return (i == REG_FLAGS) || (i == REG_SEQ) || (i == REG_BANK) ||
           ((i >= REG_FRAMES) && (i <= REG_SPEED)) ||
           ((i >= REG_CMD) && (i <= REG_DIAG_REASON)) ||
           ((i >= REG_DIAG_GATE) && (i <= REG_DIAG_GATE_POS)) ||
           ((i >= REG_DIAG_START) && (i <= REG_DIAG_BUS)) ||
           ((i >= REG_DIAG_EARLY_NACK) && (i <= REG_DIAG_EARLY_NACK_POS)) ||
           ((i >= REG_DIAG_ABORT) && (i <= REG_DIAG_NACK_POS)) ||
           ((i >= REG_DIAG_OW_STATE) && (i <= REG_DIAG_MGR)) ||
           ((i >= REG_RTC_UNIX) && (i <= REG_LOG_DATA + 2u)) ||
           ((i >= REG_MAX_STEP) && (i <= REG_EEP_POLL));
}

static uint16_t map_crc(const uint8_t *map)
{
    uint16_t crc = 0xFFFFu;

    for (uint32_t i = 0u; i < 256u; i++) {
        if (crc_skip_byte(i)) {
            continue;
        }
        crc ^= (uint16_t)((uint16_t)map[i] << 8);
        for (int b = 0; b < 8; b++) {
            crc = ((crc & 0x8000u) != 0u)
                  ? (uint16_t)((uint16_t)(crc << 1) ^ 0x1021u)
                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static bool map_crc_ok(void)
{
    uint16_t crc = map_crc(manager_map());

    return (manager_map()[REG_MAP_CRC_L] == (uint8_t)(crc & 0xFFu)) &&
           (manager_map()[REG_MAP_CRC_H] == (uint8_t)(crc >> 8));
}

static bool pump_until_cycle(uint16_t want)
{
    int guard = 20000;

    while (guard-- > 0) {
        manager_poll();
        if (manager_cycle() == want) {
            return true;
        }
    }
    return false;
}

/* The test binary runs suites back to back and manager_init() keeps the cycle
 * and sequence counters, so each scenario resets the cycle through CMD 3. */
static bool wait_clean_cycle(void);

static bool pump_until_state(uint8_t want)
{
    int guard = 20000;

    while (guard-- > 0) {
        manager_poll();
        if ((manager_state_reg() & 0x0Fu) == want) {
            return true;
        }
    }
    return false;
}

static bool wait_clean_cycle(void)
{
    manager_command(5u);
    if (!pump_until_state(MGR_WAIT)) {
        return false;
    }
    manager_command(3u);
    manager_poll();
    return (manager_cycle() == 0u) && ((manager_state_reg() & 0x80u) == 0u);
}

static uint32_t event_sequence(void)
{
    return (uint32_t)event_log_byte(16u) |
           ((uint32_t)event_log_byte(17u) << 8) |
           ((uint32_t)event_log_byte(18u) << 16) |
           ((uint32_t)event_log_byte(19u) << 24);
}

static int mock_reset_count(void)
{
    int n = 0;
    int count = mock_event_count();
    const mock_event_t *events = mock_events();

    for (int i = 0; i < count; i++) {
        if (events[i].kind == MOCK_EV_RESET) {
            n++;
        }
    }
    return n;
}

static int mock_strong_true_count(void)
{
    int n = 0;
    int count = mock_event_count();
    const mock_event_t *events = mock_events();

    for (int i = 0; i < count; i++) {
        if ((events[i].kind == MOCK_EV_STRONG) && (events[i].a != 0u)) {
            n++;
        }
    }
    return n;
}

static void test_natural_cycle(void)
{
    uint8_t seq0;

    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());

    seq0 = manager_map()[REG_SEQ];
    manager_poll();
    TF_CHECK_EQ(MGR_CONVERT, manager_state_reg() & 0x0Fu);
    TF_CHECK((manager_map()[REG_FLAGS] & FLAG_BUSY) != 0u);
    TF_CHECK(pump_until_cycle(1u));

    TF_CHECK_EQ((uint8_t)(seq0 + 2u), manager_map()[REG_SEQ]);
    TF_CHECK_EQ(0x50u, manager_map()[REG_TEMP]);
    TF_CHECK_EQ(0x05u, manager_map()[REG_TEMP + 1u]);
    TF_CHECK_EQ(0x00u, manager_map()[REG_TEMP_STATUS]);
    TF_CHECK(map_crc_ok());
    TF_CHECK(!manager_publish_busy());
    TF_CHECK_EQ(0u, manager_crc_ffff_count());

    /* Leaving WAIT starts the next conversion without a rescan. */
    manager_poll();
    TF_CHECK_EQ(MGR_CONVERT, manager_state_reg() & 0x0Fu);
    TF_CHECK((manager_map()[REG_FLAGS] & FLAG_BUSY) != 0u);

    TF_CHECK(pump_until_cycle(2u));
    TF_CHECK_EQ((uint8_t)(seq0 + 4u), manager_map()[REG_SEQ]);
    TF_CHECK_EQ(0x50u, manager_map()[REG_TEMP]);
    TF_CHECK(map_crc_ok());
}

static void test_cycle_pause_resume(void)
{
    uint8_t seq0;

    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    seq0 = manager_map()[REG_SEQ];

    manager_command(4u);
    manager_poll();
    TF_CHECK((manager_state_reg() & 0x80u) != 0u);
    TF_CHECK_EQ(MGR_WAIT, manager_state_reg() & 0x0Fu);

    /* A paused cycle must not publish: sequence and cycle stay frozen. */
    for (int i = 0; i < 10; i++) {
        manager_poll();
    }
    TF_CHECK_EQ(0u, manager_cycle());
    TF_CHECK_EQ(seq0, manager_map()[REG_SEQ]);
    TF_CHECK((manager_state_reg() & 0x80u) != 0u);

    manager_command(5u);
    manager_poll();
    TF_CHECK((manager_state_reg() & 0x80u) == 0u);
    TF_CHECK_EQ(MGR_CONVERT, manager_state_reg() & 0x0Fu);

    /* Asking for pause mid-cycle does not cut the conversion; the pause takes
     * effect only after the snapshot was published. */
    manager_command(4u);
    TF_CHECK(pump_until_cycle(1u));
    TF_CHECK((manager_state_reg() & 0x80u) == 0u);
    manager_poll();
    TF_CHECK((manager_state_reg() & 0x80u) != 0u);
    TF_CHECK_EQ(1u, manager_cycle());
    TF_CHECK_EQ((uint8_t)(seq0 + 2u), manager_map()[REG_SEQ]);

    manager_command(5u);
    manager_poll();
    TF_CHECK((manager_state_reg() & 0x80u) == 0u);
}

static void test_eeprom_cycle(void)
{
    static const uint8_t mem[8] = { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u };

    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    (void)mock_add(MOCK_DS2431, eep_rom);
    memcpy(mock_dev(1)->mem, mem, sizeof(mem));
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pump_until_cycle(1u));

    TF_CHECK_EQ(0u, manager_map()[REG_EEPROM_STATUS]);
    TF_CHECK((manager_map()[REG_FLAGS] & FLAG_EEPROM_OK) != 0u);
    TF_CHECK_MEM(mem, &manager_map()[REG_EEPROM], 8u);

    /* CMD 2 rereads the EEPROM without rescanning the bus. */
    mock_dev(1)->mem[0] = 0xEEu;
    manager_command(2u);
    manager_poll();
    TF_CHECK_EQ(MGR_EEPROM, manager_state_reg() & 0x0Fu);
    TF_CHECK((manager_map()[REG_FLAGS] & FLAG_BUSY) != 0u);
    TF_CHECK(pump_until_cycle(2u));
    TF_CHECK_EQ(0xEEu, manager_map()[REG_EEPROM]);

    /* No DS2431: the map must say so instead of keeping stale data. */
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pump_until_cycle(1u));
    TF_CHECK_EQ(0xFFu, manager_map()[REG_EEPROM_STATUS]);
    TF_CHECK((manager_map()[REG_FLAGS] & FLAG_EEPROM_OK) == 0u);
}

static void test_selection_and_scratchpad(void)
{
    uint8_t seq0;

    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pump_until_cycle(1u));
    seq0 = manager_map()[REG_SEQ];

    TF_CHECK_EQ(0x50u, manager_map()[REG_SCRATCH]);
    TF_CHECK_EQ(0x05u, manager_map()[REG_SCRATCH + 1u]);

    /* Reach the commit step, then change the selection: the half-built
     * snapshot must be rebuilt so scratchpad and REG_SELECTED agree. */
    manager_poll();
    TF_CHECK_EQ(MGR_CONVERT, manager_state_reg() & 0x0Fu);
    TF_CHECK(pump_until_state(MGR_PUBLISH));
    for (int i = 0; i < 12; i++) {
        manager_poll();
    }
    TF_CHECK(manager_publish_busy());
    TF_CHECK_EQ(1u, manager_cycle());

    manager_select(1u);
    manager_poll();
    TF_CHECK_EQ(MGR_PUBLISH, manager_state_reg() & 0x0Fu);
    TF_CHECK_EQ(1u, manager_cycle());

    for (int i = 0; i < 13; i++) {
        manager_poll();
    }
    TF_CHECK_EQ(MGR_WAIT, manager_state_reg() & 0x0Fu);
    TF_CHECK_EQ(2u, manager_cycle());
    TF_CHECK_EQ((uint8_t)(seq0 + 2u), manager_map()[REG_SEQ]);
    TF_CHECK_EQ(1u, manager_map()[REG_SELECTED]);
    for (uint32_t i = 0u; i < 9u; i++) {
        TF_CHECK_EQ(0xFFu, manager_map()[REG_SCRATCH + i]);
    }
    TF_CHECK(map_crc_ok());

    /* Back to a valid index: the scratchpad returns after the next read. */
    manager_select(0u);
    TF_CHECK(pump_until_cycle(3u));
    TF_CHECK_EQ(0x50u, manager_map()[REG_SCRATCH]);
    TF_CHECK(map_crc_ok());
}

static uint16_t scratch_bank_crc(void)
{
    uint16_t crc = 0xFFFFu;

    for (uint32_t i = 0u; i < REG_SCRATCH_BANK_SIZE; i++) {
        crc ^= (uint16_t)((uint16_t)manager_scratch_read((uint8_t)i) << 8);
        for (int b = 0; b < 8; b++) {
            crc = ((crc & 0x8000u) != 0u)
                  ? (uint16_t)((uint16_t)(crc << 1) ^ 0x1021u)
                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static void test_scratchpad_bank(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pump_until_cycle(1u));

    TF_CHECK_EQ(0x50u, manager_scratch_read(0));
    TF_CHECK_EQ(0x05u, manager_scratch_read(1));
    TF_CHECK_EQ(0x4Bu, manager_scratch_read(2));   /* TH */
    TF_CHECK_EQ(0x46u, manager_scratch_read(3));   /* TL */
    TF_CHECK_EQ(0x7Fu, manager_scratch_read(4));   /* config */

    TF_CHECK_EQ(0x01u, manager_scratch_read(REG_SCRATCH_BANK_VALID_L));
    TF_CHECK_EQ(0x00u, manager_scratch_read(REG_SCRATCH_BANK_VALID_H));

    {
        uint16_t crc = scratch_bank_crc();

        TF_CHECK_EQ((uint8_t)(crc & 0xFFu),
                    manager_scratch_read(REG_SCRATCH_BANK_CRC_L));
        TF_CHECK_EQ((uint8_t)(crc >> 8),
                    manager_scratch_read(REG_SCRATCH_BANK_CRC_H));
    }
}

static void test_clear_counters_command(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pump_until_cycle(1u));
    TF_CHECK_EQ(1u, manager_cycle());

    manager_command(3u);
    manager_poll();
    TF_CHECK_EQ(0u, manager_cycle());
    TF_CHECK_EQ(MGR_WAIT, manager_state_reg() & 0x0Fu);
}

static void test_read_crc_error_cycle(void)
{
    mock_reset();
    {
        mock_dev_t *dev = mock_add(MOCK_DS18B20, rom);

        dev->sp_crc_bad = true;
    }
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pump_until_cycle(1u));

    TF_CHECK_EQ(0x00u, manager_map()[REG_TEMP]);
    TF_CHECK_EQ(0x80u, manager_map()[REG_TEMP + 1u]);
    TF_CHECK_EQ((uint8_t)OW_CRC_ERROR, manager_map()[REG_TEMP_STATUS]);
    TF_CHECK_EQ((uint8_t)OW_CRC_ERROR, manager_map()[REG_ERROR]);
    TF_CHECK((manager_map()[REG_FLAGS] & FLAG_TEMP_ERROR) != 0u);
    TF_CHECK((manager_map()[REG_FLAGS] & FLAG_SNAPSHOT) != 0u);
    TF_CHECK(map_crc_ok());
}

static void test_convert_failure_cycle(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    manager_command(1u);
    TF_CHECK(pump_until_state(MGR_CONVERT));

    /* The part vanishes between Read Power Supply and Convert T. */
    mock_set_presence(false);
    TF_CHECK(pump_until_cycle(1u));

    TF_CHECK_EQ(0x00u, manager_map()[REG_TEMP]);
    TF_CHECK_EQ(0x80u, manager_map()[REG_TEMP + 1u]);
    TF_CHECK_EQ(0xFFu, manager_map()[REG_TEMP_STATUS]);
    TF_CHECK_EQ((uint8_t)OW_NO_PRESENCE, manager_map()[REG_ERROR]);
    TF_CHECK((manager_map()[REG_FLAGS] & FLAG_TEMP_ERROR) != 0u);
    mock_set_presence(true);
}

static void test_power_supply_failure_fallback(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    manager_command(1u);
    TF_CHECK(pump_until_state(MGR_POWER));

    /* A short read makes Read Power Supply fail; the manager must assume
     * parasite power and carry on.  The scratchpad read then fails too. */
    mock_set_read_shortfall(8);
    TF_CHECK(pump_until_cycle(1u));
    mock_set_read_shortfall(0);

    TF_CHECK((manager_map()[REG_FLAGS] & FLAG_BUS_PARASITE) != 0u);
    TF_CHECK((manager_map()[REG_FLAGS] & FLAG_TEMP_ERROR) != 0u);
    TF_CHECK_EQ((uint8_t)OW_BUS_ERROR, manager_map()[REG_TEMP_STATUS]);
    TF_CHECK_EQ(0x80u, manager_map()[REG_TEMP + 1u]);
    TF_CHECK(map_crc_ok());
}

static void test_publish_waits_for_i2c(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pump_until_state(MGR_PUBLISH));

    /* An I2C transaction in flight freezes the publish without losing it. */
    i2c_busy_stub = true;
    for (int i = 0; i < 8; i++) {
        manager_poll();
    }
    TF_CHECK_EQ(MGR_PUBLISH, manager_state_reg() & 0x0Fu);
    TF_CHECK_EQ(0u, manager_cycle());
    TF_CHECK(!manager_publish_busy());

    i2c_busy_stub = false;
    TF_CHECK(pump_until_cycle(1u));
}

static void test_unknown_state_recovers(void)
{
    mock_reset();
    manager_init();
    manager_set_state_for_test(77u);
    manager_poll();
    TF_CHECK_EQ(MGR_SEARCH, manager_state_reg() & 0x0Fu);
}

static void test_wait_delay_defers(void)
{
    mock_reset();
    manager_init();
    manager_set_state_for_test(MGR_WAIT);
    mock_set_busy_ticks(1);
    ow_delay_start(1u);
    manager_poll();
    TF_CHECK_EQ(MGR_WAIT, manager_state_reg() & 0x0Fu);

    mock_set_busy_ticks(0);
    manager_poll();
    TF_CHECK((manager_state_reg() & 0x0Fu) != MGR_WAIT);
}

static void test_busy_guards_defer(void)
{
    uint16_t target;

    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    target = (uint16_t)(manager_cycle() + 1u);

    /* A start while the engine is busy must be retried, not dropped. */
    manager_set_state_for_test(MGR_POWER);
    mock_set_active(true);
    manager_poll();
    TF_CHECK_EQ(MGR_POWER, manager_state_reg() & 0x0Fu);
    mock_set_active(false);

    manager_poll();                     /* arms Read Power Supply */
    TF_CHECK(pump_until_state(MGR_CONVERT));
    mock_set_active(true);
    manager_poll();                     /* Convert T waits for the bus */
    TF_CHECK_EQ(MGR_CONVERT, manager_state_reg() & 0x0Fu);
    mock_set_active(false);

    TF_CHECK(pump_until_cycle(target));
}

static void test_watchdog_idle_wait(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    event_log_clear();
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(!manager_watchdog_poll(0u));

    TF_CHECK(pump_until_state(MGR_WAIT));
    TF_CHECK(!manager_watchdog_poll(1000u));
    TF_CHECK(!manager_watchdog_poll(5000u));
    TF_CHECK_EQ(0u, event_log_reset_count());
}

static void test_watchdog_progress_clears_count(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    event_log_clear();
    manager_init();
    manager_command(5u);
    manager_watchdog_set_scheduled(true);

    /* A busy bus makes the forced stall a no-op. */
    mock_set_active(true);
    manager_force_stall();
    TF_CHECK_EQ(MGR_SEARCH, manager_state_reg() & 0x0Fu);
    mock_set_active(false);

    manager_force_stall();
    TF_CHECK(!manager_watchdog_poll(0u));
    TF_CHECK(!manager_watchdog_poll(2000u));
    TF_CHECK_EQ(1u, event_log_reset_count());
    TF_CHECK_EQ(MGR_SEARCH, manager_state_reg() & 0x0Fu);

    /* After a recovery, real progress clears the persistent reset counter. */
    manager_poll();
    TF_CHECK(!manager_watchdog_poll(2100u));
    TF_CHECK_EQ(0u, event_log_reset_count());
}

void test_manager_run(void)
{
    /* A command latched while the manager is waiting and the delay has
     * elapsed must be accepted and move the machine to MGR_SEARCH. */
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    manager_set_state_for_test(MGR_WAIT);
    mock_set_busy_ticks(1);
    ow_delay_start(200000u);
    TF_CHECK(!ow_delay_poll());
    mock_set_busy_ticks(0);
    TF_CHECK(ow_delay_poll());

    manager_command(1u);
    manager_poll();

    TF_CHECK(manager_map()[REG_FLAGS] & FLAG_BUSY);
    TF_CHECK(!(manager_map()[REG_FLAGS] & FLAG_SNAPSHOT));

    /* A command latched while the manager is busy must be ignored. */
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    manager_set_state_for_test(MGR_CONVERT);
    manager_command(2u);
    manager_poll();

    /* Still converting: BUSY flag must not have been set by the command. */
    TF_CHECK(!(manager_map()[REG_FLAGS] & FLAG_BUSY));

    /* The command is consumed: a second poll must not re-trigger it. */
    manager_poll();
    TF_CHECK(!(manager_map()[REG_FLAGS] & FLAG_BUSY));

    /* Idle passes must search again, otherwise a sensor plugged in after boot
     * stays invisible until the host sends a manual rescan. */
    mock_reset();
    manager_init();
    manager_set_state_for_test(MGR_WAIT);
    mock_set_busy_ticks(0);
    ow_delay_start(1u);
    manager_poll();
    TF_CHECK((manager_state_reg() & 0x0Fu) == MGR_SEARCH);

    /* A rescan that loses presence after finding devices must keep the last
     * good ROM list. OW_END means enumeration completed; OW_NO_PRESENCE is a
     * failed pass. */
    mock_reset();
    {
        static const uint8_t rom2[8] = {
            0x2D, 0xF8, 0x47, 0x60, 0x26, 0x00, 0x00, 0x69
        };
        uint8_t old_map[256];

        (void)mock_add(MOCK_DS18B20, rom);
        (void)mock_add(MOCK_DS2431, rom2);
        manager_init();
        mock_set_busy_ticks(0);
        TF_CHECK(pump_until_state(MGR_WAIT));
        TF_CHECK(manager_map()[REG_FLAGS] & FLAG_SNAPSHOT);
        memcpy(old_map, manager_map(), sizeof(old_map));
        TF_CHECK_EQ(2, old_map[REG_DEVICES]);

        mock_set_presence_drop_at_reset(mock_reset_count() + 2);
        ow_delay_start(1u);
        manager_command(1u);
        manager_poll();
        TF_CHECK_EQ(MGR_SEARCH, manager_state_reg() & 0x0Fu);
        TF_CHECK(pump_until_state(MGR_WAIT));
        TF_CHECK(manager_map()[REG_FLAGS] & FLAG_SEARCH_ERROR);
        TF_CHECK_EQ(old_map[REG_DEVICES], manager_map()[REG_DEVICES]);
        TF_CHECK_MEM(&old_map[REG_ROMS], &manager_map()[REG_ROMS], 16u);
    }

    /* External power is detected with Read Power Supply, so conversion must
     * not engage the PA10 strong pull-up. */
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    mock_dev(0)->parasite = false;
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(pump_until_state(MGR_WAIT));
    TF_CHECK(!(manager_map()[REG_FLAGS] & FLAG_BUS_PARASITE));
    TF_CHECK_EQ(0, mock_strong_true_count());

    /* A parasite-powered bus keeps the strong pull-up and publishes the mode. */
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(pump_until_state(MGR_WAIT));
    TF_CHECK(manager_map()[REG_FLAGS] & FLAG_BUS_PARASITE);
    TF_CHECK(mock_strong_true_count() > 0);

    /* No DS18B20 means no parasite-power flag. */
    mock_reset();
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(pump_until_state(MGR_WAIT));
    TF_CHECK(!(manager_map()[REG_FLAGS] & FLAG_BUS_PARASITE));

    /* Search progresses inside MGR_SEARCH without a cycle increment. The
     * watchdog must follow that internal progress and must not restart it. */
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    event_log_clear();
    for (uint32_t now = 0u; now < 3000u; now += 100u) {
        manager_poll();
        TF_CHECK(!manager_watchdog_poll(now));
        TF_CHECK_EQ(0u, event_log_reset_count());
    }

    /* Continuous I2C traffic prevents manager scheduling and must pause the
     * stall timer rather than trigger a false recovery. */
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    event_log_clear();
    manager_init();
    manager_force_stall();
    TF_CHECK(!manager_watchdog_poll(0u));
    manager_watchdog_set_scheduled(false);
    TF_CHECK(!manager_watchdog_poll(3000u));
    TF_CHECK_EQ(MGR_CONVERT, manager_state_reg() & 0x0Fu);
    TF_CHECK_EQ(0u, event_log_reset_count());
    manager_watchdog_set_scheduled(true);
    TF_CHECK(!manager_watchdog_poll(5001u));
    TF_CHECK_EQ(MGR_SEARCH, manager_state_reg() & 0x0Fu);

    /* A stalled conversion is logged and softly recovered after 2 s. */
    mock_reset();
    (void)mock_add(MOCK_DS18B20, rom);
    manager_init();
    event_log_clear();
    manager_force_stall();
    TF_CHECK(mock_busy());
    TF_CHECK(!manager_watchdog_poll(0u));
    TF_CHECK(!manager_watchdog_poll(1999u));
    TF_CHECK_EQ(MGR_CONVERT, manager_state_reg() & 0x0Fu);
    TF_CHECK(!manager_watchdog_poll(2000u));
    TF_CHECK_EQ(MGR_SEARCH, manager_state_reg() & 0x0Fu);
    TF_CHECK(!mock_busy());
    TF_CHECK_EQ(5u, event_log_count());
    TF_CHECK_EQ(5u, event_sequence());
    TF_CHECK_EQ(EVENT_MGR_STALL_DETAIL,
                event_log_byte(32u + EVENT_LOG_RECORD_SIZE + 8u));
    TF_CHECK_EQ(EVENT_MGR_DMA_DETAIL,
                event_log_byte(32u + 2u * EVENT_LOG_RECORD_SIZE + 8u));
    TF_CHECK_EQ(EVENT_MGR_STATE_DETAIL,
                event_log_byte(32u + 3u * EVENT_LOG_RECORD_SIZE + 8u));
    TF_CHECK_EQ(1u, event_log_reset_count());

    /* Repeated stalls request a system reset on the third attempt. */
    manager_force_stall();
    TF_CHECK(!manager_watchdog_poll(4000u));
    TF_CHECK(!manager_watchdog_poll(6000u));
    TF_CHECK_EQ(2u, event_log_reset_count());
    manager_force_stall();
    TF_CHECK(!manager_watchdog_poll(8000u));
    TF_CHECK(manager_watchdog_poll(10000u));
    TF_CHECK_EQ(3u, event_log_reset_count());
    manager_command(CMD_CLEAR_LOG);
    TF_CHECK_EQ(0u, event_log_reset_count());
    TF_CHECK_EQ(0u, event_log_count());

    test_natural_cycle();
    test_cycle_pause_resume();
    test_eeprom_cycle();
    test_selection_and_scratchpad();
    test_scratchpad_bank();
    test_clear_counters_command();
    test_read_crc_error_cycle();
    test_convert_failure_cycle();
    test_power_supply_failure_fallback();
    test_publish_waits_for_i2c();
    test_unknown_state_recovers();
    test_wait_delay_defers();
    test_busy_guards_defer();
    test_watchdog_idle_wait();
    test_watchdog_progress_clears_count();
}
