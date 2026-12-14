#include "test.h"
#include "manager.h"
#include "onewire.h"
#include "ow_hal_mock.h"

static const uint8_t ds18_rom[8] = {
    0x28, 0x7F, 0x1E, 0x5B, 0x16, 0x03, 0x00, 0xFE
};
static const uint8_t eep_rom[8] = {
    0x2D, 0xF8, 0x47, 0x60, 0x26, 0x00, 0x00, 0x69
};

static bool pump_until_state(uint8_t want)
{
    int guard = 50000;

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
    return (manager_cycle() == 0u);
}

static bool pause_manager(void)
{
    int guard = 50000;

    manager_command(4u);
    while (guard-- > 0) {
        manager_poll();
        if ((manager_state_reg() & 0x80u) != 0u) {
            return true;
        }
    }
    return false;
}

static bool pump_raw_done(void)
{
    int guard = 100000;

    while (guard-- > 0) {
        uint8_t flags = manager_raw_read(REG_RAW_FLAGS);

        if (((flags & MB_FLAG_BUSY) == 0u) && ((flags & MB_FLAG_DONE) != 0u)) {
            return true;
        }
        manager_poll();
    }
    return false;
}

static void raw_write(uint8_t addr, uint8_t value)
{
    manager_raw_write(addr, value);
}

static bool rom_present(const uint8_t *rom)
{
    const uint8_t *map = manager_map();

    for (uint32_t i = 0u; i < 16u; i++) {
        if (memcmp(&map[REG_ROMS + 8u * i], rom, 8u) == 0) {
            return true;
        }
    }
    return false;
}

static void test_raw_read_scratchpad(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, ds18_rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pause_manager());

    raw_write(REG_RAW_TX_LEN, 2u);
    raw_write(REG_RAW_RX_LEN, 9u);
    raw_write(REG_RAW_TX, 0xCCu);
    raw_write(REG_RAW_TX + 1u, 0xBEu);
    raw_write(REG_RAW_CTRL, MB_CTRL_START);
    TF_CHECK(pump_raw_done());

    TF_CHECK_EQ(OW_OK, manager_raw_read(REG_RAW_STATUS));
    TF_CHECK((manager_raw_read(REG_RAW_FLAGS) & MB_FLAG_PRESENCE) != 0u);
    TF_CHECK((manager_raw_read(REG_RAW_FLAGS) & MB_FLAG_ERROR) == 0u);
    for (uint32_t i = 0u; i < 9u; i++) {
        TF_CHECK_EQ(mock_dev(0)->sp18[i], manager_raw_read((uint8_t)(REG_RAW_RX + i)));
    }
}

static void test_raw_read_eeprom(void)
{
    static const uint8_t mem[8] = { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u };

    mock_reset();
    (void)mock_add(MOCK_DS2431, eep_rom);
    memcpy(mock_dev(0)->mem, mem, sizeof(mem));
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pause_manager());

    raw_write(REG_RAW_TX_LEN, 4u);
    raw_write(REG_RAW_RX_LEN, 8u);
    raw_write(REG_RAW_TX, 0xCCu);
    raw_write(REG_RAW_TX + 1u, 0xF0u);
    raw_write(REG_RAW_TX + 2u, 0x00u);
    raw_write(REG_RAW_TX + 3u, 0x00u);
    raw_write(REG_RAW_CTRL, MB_CTRL_START);
    TF_CHECK(pump_raw_done());

    TF_CHECK_EQ(OW_OK, manager_raw_read(REG_RAW_STATUS));
    for (uint32_t i = 0u; i < 8u; i++) {
        TF_CHECK_EQ(mem[i], manager_raw_read((uint8_t)(REG_RAW_RX + i)));
    }
}

static void test_raw_reset_no_presence(void)
{
    mock_reset();
    manager_init();
    mock_set_presence(false);
    mock_set_busy_ticks(0);
    TF_CHECK(pause_manager());

    raw_write(REG_RAW_CTRL, MB_CTRL_START | MB_CTRL_RESET_ONLY);
    TF_CHECK(pump_raw_done());

    TF_CHECK_EQ(OW_OK, manager_raw_read(REG_RAW_STATUS));
    TF_CHECK((manager_raw_read(REG_RAW_FLAGS) & MB_FLAG_NO_PRESENCE) != 0u);
    TF_CHECK((manager_raw_read(REG_RAW_FLAGS) & MB_FLAG_PRESENCE) == 0u);
}

static void test_raw_search(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, ds18_rom);
    (void)mock_add(MOCK_DS2431, eep_rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pause_manager());

    raw_write(REG_RAW_CTRL, MB_CTRL_START | MB_CTRL_SEARCH);
    TF_CHECK(pump_raw_done());

    TF_CHECK_EQ(OW_OK, manager_raw_read(REG_RAW_STATUS));
    TF_CHECK_EQ(2u, manager_map()[REG_DEVICES]);
    TF_CHECK_EQ(1u, manager_map()[REG_DS18B20]);
    TF_CHECK(rom_present(ds18_rom));
    TF_CHECK(rom_present(eep_rom));
}

static void test_raw_strong_pullup(void)
{
    int strong_on = 0;
    int strong_off = 0;

    mock_reset();
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(pause_manager());

    raw_write(REG_RAW_PULLUP_L, 5u);
    raw_write(REG_RAW_PULLUP_H, 0u);
    raw_write(REG_RAW_CTRL, MB_CTRL_START | MB_CTRL_PULLUP_ONLY | MB_CTRL_STRONG);
    TF_CHECK(pump_raw_done());

    TF_CHECK_EQ(OW_OK, manager_raw_read(REG_RAW_STATUS));
    for (int i = 0; i < mock_event_count(); i++) {
        const mock_event_t *ev = &mock_events()[i];

        if (ev->kind == MOCK_EV_STRONG) {
            if (ev->a != 0u) {
                strong_on++;
            } else {
                strong_off++;
            }
        }
    }
    TF_CHECK(strong_on > 0);
    TF_CHECK(strong_off > 0);
    TF_CHECK_EQ(5000, mock_last_wait_us());
}

static void test_eeprom_write_command(void)
{
	static const uint8_t data[8] = {
		0xA5u, 0x5Au, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u
	};

	mock_reset();
	(void)mock_add(MOCK_DS18B20, ds18_rom);
	(void)mock_add(MOCK_DS2431, eep_rom);
	manager_init();
	mock_set_busy_ticks(0);
	TF_CHECK(wait_clean_cycle());

	for (uint32_t i = 0u; i < 8u; i++)
		manager_raw_write((uint8_t)(REG_RAW_TX + i), data[i]);
	manager_raw_write(REG_RAW_TX + 8u, 0u);   /* block 0 */
	manager_command(CMD_EEPROM_WRITE);

	for (int guard = 0; guard < 50000; guard++) {
		manager_poll();
		if (manager_map()[REG_FLAGS] & FLAG_EEPROM_WRITE)
			break;
	}
	TF_CHECK((manager_map()[REG_FLAGS] & FLAG_EEPROM_WRITE) != 0u);
	TF_CHECK_EQ(OW_OK, manager_map()[REG_EEPROM_STATUS]);
	TF_CHECK_MEM(data, mock_dev(1)->mem, 8u);
}

static void test_raw_write_then_read(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, ds18_rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pause_manager());

    /* reset + skip ROM + read scratchpad, but with the reset done separately
     * and the byte sequence continued through NO_RESET. */
    raw_write(REG_RAW_CTRL, MB_CTRL_START | MB_CTRL_RESET_ONLY);
    TF_CHECK(pump_raw_done());
    TF_CHECK((manager_raw_read(REG_RAW_FLAGS) & MB_FLAG_PRESENCE) != 0u);

    raw_write(REG_RAW_TX_LEN, 2u);
    raw_write(REG_RAW_RX_LEN, 9u);
    raw_write(REG_RAW_TX, 0xCCu);
    raw_write(REG_RAW_TX + 1u, 0xBEu);
    raw_write(REG_RAW_CTRL, MB_CTRL_START | MB_CTRL_NO_RESET);
    TF_CHECK(pump_raw_done());

    TF_CHECK_EQ(OW_OK, manager_raw_read(REG_RAW_STATUS));
    for (uint32_t i = 0u; i < 9u; i++) {
        TF_CHECK_EQ(mock_dev(0)->sp18[i], manager_raw_read((uint8_t)(REG_RAW_RX + i)));
    }
}

static void test_raw_no_reset_strong(void)
{
    int strong_on = 0;
    int strong_off = 0;

    mock_reset();
    (void)mock_add(MOCK_DS18B20, ds18_rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pause_manager());

    raw_write(REG_RAW_TX_LEN, 1u);
    raw_write(REG_RAW_TX, 0x44u);
    raw_write(REG_RAW_PULLUP_L, 5u);
    raw_write(REG_RAW_PULLUP_H, 0u);
    raw_write(REG_RAW_CTRL, MB_CTRL_START | MB_CTRL_NO_RESET | MB_CTRL_STRONG);
    TF_CHECK(pump_raw_done());

    TF_CHECK_EQ(OW_OK, manager_raw_read(REG_RAW_STATUS));
    for (int i = 0; i < mock_event_count(); i++) {
        const mock_event_t *ev = &mock_events()[i];

        if (ev->kind == MOCK_EV_STRONG) {
            if (ev->a != 0u) {
                strong_on++;
            } else {
                strong_off++;
            }
        }
    }
    TF_CHECK(strong_on > 0);
    TF_CHECK(strong_off > 0);
    TF_CHECK_EQ(5000, mock_last_wait_us());
}

static void test_raw_paused_no_service_delay(void)
{
    mock_reset();
    (void)mock_add(MOCK_DS18B20, ds18_rom);
    manager_init();
    mock_set_busy_ticks(0);
    TF_CHECK(wait_clean_cycle());
    TF_CHECK(pause_manager());

    for (int round = 0; round < 2; round++) {
        int before = mock_event_count();

        raw_write(REG_RAW_CTRL, MB_CTRL_START | MB_CTRL_RESET_ONLY);
        TF_CHECK(pump_raw_done());
        TF_CHECK_EQ(OW_OK, manager_raw_read(REG_RAW_STATUS));

        for (int i = before; i < mock_event_count(); i++) {
            const mock_event_t *ev = &mock_events()[i];

            if (ev->kind == MOCK_EV_WAIT) {
                TF_CHECK(ev->a != 200000u);
            }
        }
    }
}

void test_raw_run(void)
{
    test_raw_read_scratchpad();
    test_raw_read_eeprom();
    test_raw_reset_no_presence();
    test_raw_search();
    test_raw_strong_pullup();
    test_raw_write_then_read();
    test_eeprom_write_command();
    test_raw_paused_no_service_delay();
    test_raw_no_reset_strong();
}
