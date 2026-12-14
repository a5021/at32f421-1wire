#include "test.h"
#include "aux_regs.h"
#include "event_log.h"
#include "fw_version.h"
#include "i2c_hw.h"
#include "i2c_hw_mock.h"
#include "i2c_slave.h"
#include "manager.h"
#include "ow_hal_mock.h"
#include "rtc.h"
#include "rtc_hw_mock.h"

#define STS1_ADDRF      0x00000002u
#define STS1_STOPF      0x00000010u
#define STS1_STARTF     0x00000001u
#define STS1_RDBF       0x00000040u
#define STS1_TDBE       0x00000080u
#define STS1_BUSERR     0x00000100u
#define STS1_ARLOST     0x00000200u
#define STS1_ACKFAIL    0x00000400u
#define STS1_OUF        0x00000800u
#define STS2_DIRF       0x00000004u
#define STS2_BUSYF      0x00000002u

static void reset_all(void)
{
    mock_reset();
    i2c_hw_mock_reset();
    manager_init();
    i2c_slave_init(i2c_hw_reset_cause());
    i2c_slave_set_cycles_per_us(120u);
}

static void start_read(void)
{
    i2c_hw_mock_set_status(STS1_ADDRF, STS2_DIRF, 0x00000003u);
    i2c_slave_poll();
}

static void start_write(void)
{
    i2c_hw_mock_set_status(STS1_ADDRF, 0u, 0x00000003u);
    i2c_slave_poll();
}

static void write_register(uint8_t addr, uint8_t value)
{
    i2c_hw_mock_set_dt(addr);
    i2c_hw_mock_set_status(STS1_RDBF, 0u, 0x00000003u);
    i2c_slave_poll();
    i2c_hw_mock_set_dt(value);
    i2c_hw_mock_set_status(STS1_RDBF, 0u, 0x00000003u);
    i2c_slave_poll();
}

static void stop_frame(void)
{
    i2c_hw_mock_set_status(STS1_STOPF, 0u, 0x00000003u);
    i2c_slave_poll();
}

static void fault_unlock(void)
{
    i2c_hw_mock_set_cycles(0u);
    start_write();
    write_register(REG_FAULT, FAULT_UNLOCK_KEY);
    stop_frame();
}

static void fault_fire(uint8_t code)
{
    start_write();
    write_register(REG_FAULT, code);
    stop_frame();
}

/* A one-byte write frame sets the read pointer back to 0 without consuming a
 * pending one-shot fault (those are only spent on transmitted bytes). */
static void reset_reg_ptr(void)
{
    start_write();
    i2c_hw_mock_set_dt(0u);
    i2c_hw_mock_set_status(STS1_RDBF, 0u, 0x00000003u);
    i2c_slave_poll();
    stop_frame();
}

static void test_stop_address_order(void)
{
    reset_all();
    start_write();
    write_register(REG_SELECTED, 3u);

    i2c_hw_mock_reset();
    i2c_hw_mock_set_status(STS1_STOPF | STS1_ADDRF, STS2_DIRF, 0x00000003u);
    i2c_slave_poll();

    TF_CHECK(i2c_slave_busy());
    TF_CHECK_EQ(2u, i2c_slave_reg_byte(REG_FRAMES));
    TF_CHECK_EQ(0u, g_regs[REG_SELECTED]);
    TF_CHECK_EQ(6u, i2c_mock_event_count);
    TF_CHECK_EQ(MOCK_EVT_STS1, i2c_hw_mock_event(0).type);
    TF_CHECK_EQ(MOCK_EVT_STS1, i2c_hw_mock_event(1).type);
    TF_CHECK_EQ(MOCK_EVT_STOP_REARM, i2c_hw_mock_event(2).type);
    TF_CHECK_EQ(MOCK_EVT_STS1, i2c_hw_mock_event(3).type);
    TF_CHECK_EQ(MOCK_EVT_STS2, i2c_hw_mock_event(4).type);
    TF_CHECK_EQ(MOCK_EVT_DT_WRITE, i2c_hw_mock_event(5).type);
}

static void test_repeated_start(void)
{
    reset_all();
    start_read();

    i2c_hw_mock_set_status(STS1_STARTF, 0u, 0x00000003u);
    i2c_slave_poll();
    i2c_slave_poll();
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_DIAG_START));
    TF_CHECK(i2c_slave_busy());
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_ABORT));

    i2c_hw_mock_set_status(STS1_ADDRF, STS2_DIRF, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK_EQ(2u, i2c_slave_reg_byte(REG_FRAMES));
    TF_CHECK(i2c_slave_busy());
}

static void test_deferred_events(void)
{
    reset_all();
    event_log_clear();
    start_read();
    i2c_hw_mock_set_status(STS1_BUSERR, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK_EQ(0u, event_log_count());
    aux_regs_poll();
    TF_CHECK_EQ(1u, event_log_count());

    start_read();
    i2c_hw_mock_set_status(STS1_BUSERR, 0u, 0x00000003u);
    i2c_slave_poll();
    aux_regs_poll();
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(2u, event_log_byte(32u + EVENT_LOG_CRITICAL_CAPACITY *
                                      EVENT_LOG_RECORD_SIZE + 14u));
}

static void test_clear_log_pending(void)
{
    reset_all();
    event_log_clear();
    start_read();
    i2c_hw_mock_set_status(STS1_BUSERR, 0u, 0x00000003u);
    i2c_slave_poll();
    manager_command(CMD_CLEAR_LOG);
    aux_regs_poll();
    TF_CHECK_EQ(0u, event_log_count());
}

static void test_stretch_model(void)
{
    reset_all();
    start_read();
    i2c_hw_mock_reset();
    i2c_hw_mock_set_status(STS1_TDBE, STS2_DIRF, 0x00000003u);
    TF_CHECK((i2c_mock_gpio & 0x00000001u) == 0u);
    TF_CHECK(i2c_slave_busy());
    i2c_slave_poll();
    TF_CHECK((i2c_mock_gpio & 0x00000001u) != 0u);
    TF_CHECK((i2c_mock_sts1 & STS1_TDBE) == 0u);
    TF_CHECK_EQ(1u, i2c_hw_mock_count(MOCK_EVT_DT_WRITE));

    reset_all();
    start_write();
    i2c_hw_mock_set_dt(REG_MAGIC);
    i2c_hw_mock_set_status(STS1_RDBF, 0u, 0x00000003u);
    TF_CHECK((i2c_mock_gpio & 0x00000001u) == 0u);
    i2c_slave_poll();
    TF_CHECK((i2c_mock_gpio & 0x00000001u) != 0u);
    TF_CHECK((i2c_mock_sts1 & STS1_RDBF) == 0u);

    reset_all();
    start_read();
    i2c_hw_mock_reset();
    i2c_hw_mock_set_status(STS1_BUSERR | STS1_TDBE, STS2_DIRF,
                           0x00000003u);
    i2c_slave_poll();
    TF_CHECK(!i2c_slave_busy());
    TF_CHECK_EQ(1u, i2c_hw_mock_count(MOCK_EVT_ABORT));
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_DT_WRITE));
    TF_CHECK_EQ(0x00000003u, i2c_mock_gpio);
}

static void test_nack_lifetime(void)
{
    reset_all();
    start_read();

    i2c_hw_mock_set_status(STS1_ACKFAIL, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK(i2c_slave_busy());
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_ABORT));
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_DIAG_EARLY_NACK));
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_DIAG_NACK_POS));

    stop_frame();
    TF_CHECK(!i2c_slave_busy());
}

static void test_early_and_final_nack_positions(void)
{
    reset_all();
    start_read();
    for (int i = 0; i < 128; i++) {
        i2c_hw_mock_set_status(STS1_TDBE, STS2_DIRF, 0x00000003u);
        i2c_slave_poll();
    }
    i2c_hw_mock_set_status(STS1_ACKFAIL, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_DIAG_EARLY_NACK));
    TF_CHECK_EQ(129u, i2c_slave_reg_byte(REG_DIAG_EARLY_NACK_POS));
    TF_CHECK_EQ(129u, i2c_slave_reg_byte(REG_DIAG_NACK_POS));

    reset_all();
    start_read();
    for (int i = 0; i < 255; i++) {
        i2c_hw_mock_set_status(STS1_TDBE, STS2_DIRF, 0x00000003u);
        i2c_slave_poll();
    }
    i2c_hw_mock_set_status(STS1_ACKFAIL, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_DIAG_EARLY_NACK));
}

static void test_stop_gate(void)
{
    reset_all();
    start_read();

    i2c_hw_mock_set_status(STS1_STOPF, 0u, 0u);
    i2c_slave_poll();
    TF_CHECK(i2c_slave_busy());
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_DIAG_GATE));
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_DIAG_GATE_POS));

    stop_frame();
    TF_CHECK(!i2c_slave_busy());
}

static void test_buserr_precedes_tdbe(void)
{
    reset_all();
    start_read();
    i2c_hw_mock_reset();

    i2c_hw_mock_set_status(STS1_BUSERR | STS1_TDBE, STS2_DIRF, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK(!i2c_slave_busy());
    TF_CHECK_EQ(1u, i2c_hw_mock_count(MOCK_EVT_ABORT));
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_DT_WRITE));
    TF_CHECK_EQ(1u, i2c_hw_mock_count(MOCK_EVT_CLEAR_FLAGS));
    TF_CHECK_EQ(1u, g_i2c_err_bus);
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_ERR_BUS));
    TF_CHECK_EQ(HEALTH_BUSERR, i2c_slave_reg_byte(REG_HEALTH));
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_DIAG_BUS));
}

static void test_arlost_precedes_rdbf(void)
{
    reset_all();
    start_write();
    i2c_hw_mock_reset();

    i2c_hw_mock_set_status(STS1_ARLOST | STS1_RDBF, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK(!i2c_slave_busy());
    TF_CHECK_EQ(1u, i2c_hw_mock_count(MOCK_EVT_ABORT));
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_DT_READ));
    TF_CHECK_EQ(1u, g_i2c_err_arl);
    TF_CHECK_EQ(HEALTH_ARLOST, i2c_slave_reg_byte(REG_HEALTH));
}

static void test_ouf_position_and_priority(void)
{
    reset_all();
    start_read();
    i2c_hw_mock_reset();

    i2c_hw_mock_set_status(STS1_OUF | STS1_TDBE, STS2_DIRF, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK(!i2c_slave_busy());
    TF_CHECK_EQ(1u, i2c_hw_mock_count(MOCK_EVT_ABORT));
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_DT_WRITE));
    TF_CHECK_EQ(1u, g_i2c_err_ouf);
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_DIAG_REASON));
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_OUF_POS));
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_OUF_PTR));
    TF_CHECK_EQ(HEALTH_OUF, i2c_slave_reg_byte(REG_HEALTH));
}

static void test_register_write_policy(void)
{
    uint8_t before;

    reset_all();
    before = i2c_slave_reg_byte(REG_TEMP);
    start_write();
    write_register(REG_TEMP, 0x55u);
    stop_frame();
    TF_CHECK_EQ(before, i2c_slave_reg_byte(REG_TEMP));

    reset_all();
    start_write();
    write_register(REG_SELECTED, 0xFFu);
    TF_CHECK_EQ(0u, g_regs[REG_SELECTED]);
    i2c_slave_dispatch_pending();
    TF_CHECK_EQ(0u, g_regs[REG_SELECTED]);
    stop_frame();
    TF_CHECK_EQ(0u, g_regs[REG_SELECTED]);
    i2c_slave_dispatch_pending();
    TF_CHECK_EQ(15u, g_regs[REG_SELECTED]);
}

static void test_speed_defer_and_gates(void)
{
    reset_all();
    i2c_hw_mock_set_cycles(1000u);
    start_write();
    write_register(REG_SPEED, 1u);
    stop_frame();
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_APPLY_SPEED));

    i2c_hw_mock_set_cycles(7001u);
    i2c_hw_mock_set_status(0u, STS2_BUSYF, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_APPLY_SPEED));

    i2c_hw_mock_set_status(0u, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK_EQ(1u, i2c_hw_mock_count(MOCK_EVT_APPLY_SPEED));
    TF_CHECK_EQ(400000u, i2c_mock_speed_hz);
    TF_CHECK_EQ(1u, g_i2c_speed);
}

static void test_abort_cancels_speed(void)
{
    reset_all();
    i2c_hw_mock_set_cycles(1000u);
    start_write();
    write_register(REG_SPEED, 1u);
    i2c_hw_mock_set_status(STS1_BUSERR, 0u, 0x00000003u);
    i2c_slave_poll();
    i2c_hw_mock_set_cycles(10000u);
    i2c_hw_mock_set_status(0u, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_APPLY_SPEED));
    TF_CHECK(!i2c_slave_busy());
}

static void test_clear_command(void)
{
    reset_all();
    start_read();
    i2c_hw_mock_set_status(STS1_BUSERR, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_HEALTH));

    start_write();
    write_register(REG_CMD, 3u);
    stop_frame();
    i2c_slave_dispatch_pending();
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_FRAMES));
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_HEALTH));
    TF_CHECK_EQ(0u, g_i2c_err_bus);
}

static void test_fault_commit(void)
{
    reset_all();
    start_write();
    write_register(REG_FAULT, FAULT_BIT_FLIP);
    stop_frame();
    start_write();
    i2c_hw_mock_set_dt(0u);
    i2c_hw_mock_set_status(STS1_RDBF, 0u, 0x00000003u);
    i2c_slave_poll();
    stop_frame();
    i2c_hw_mock_reset();
    start_read();
    TF_CHECK_EQ(0x5Au, i2c_hw_mock_event(i2c_mock_event_count - 1u).a);

    reset_all();
    i2c_hw_mock_set_cycles(0u);
    start_write();
    write_register(REG_FAULT, FAULT_UNLOCK_KEY);
    stop_frame();
    start_write();
    write_register(REG_FAULT, FAULT_BIT_FLIP);
    stop_frame();
    start_write();
    i2c_hw_mock_set_dt(0u);
    i2c_hw_mock_set_status(STS1_RDBF, 0u, 0x00000003u);
    i2c_slave_poll();
    stop_frame();
    i2c_hw_mock_reset();
    start_read();
    TF_CHECK_EQ(0x5Bu, i2c_hw_mock_event(i2c_mock_event_count - 1u).a);

    reset_all();
    i2c_hw_mock_set_cycles(0u);
    start_write();
    write_register(REG_FAULT, FAULT_UNLOCK_KEY);
    stop_frame();
    i2c_hw_mock_set_cycles(FAULT_UNLOCK_WINDOW_US * 120u + 1u);
    start_write();
    write_register(REG_FAULT, FAULT_BIT_FLIP);
    stop_frame();
    start_write();
    i2c_hw_mock_set_dt(0u);
    i2c_hw_mock_set_status(STS1_RDBF, 0u, 0x00000003u);
    i2c_slave_poll();
    stop_frame();
    i2c_hw_mock_reset();
    start_read();
    TF_CHECK_EQ(0x5Au, i2c_hw_mock_event(i2c_mock_event_count - 1u).a);
}

static void test_fault_abort(void)
{
    reset_all();
    i2c_hw_mock_set_cycles(0u);
    start_write();
    write_register(REG_FAULT, FAULT_UNLOCK_KEY);
    stop_frame();
    start_write();
    write_register(REG_FAULT, FAULT_ABORT);
    stop_frame();

    i2c_hw_mock_reset();
    start_read();
    TF_CHECK(!i2c_slave_busy());
    TF_CHECK_EQ(1u, i2c_hw_mock_count(MOCK_EVT_ABORT));
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_DT_WRITE));
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_DIAG_ABORT));
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_DIAG_ABORT_POS));
}

static void test_fault_frame_counters(void)
{
    uint32_t base;

    reset_all();
    base = i2c_slave_reg_byte(REG_FRAMES);
    fault_unlock();
    fault_fire(FAULT_EXTRA_FRAME);
    TF_CHECK_EQ((uint8_t)(base + 3u), i2c_slave_reg_byte(REG_FRAMES));
    start_read();
    TF_CHECK_EQ((uint8_t)(base + 4u), i2c_slave_reg_byte(REG_FRAMES));

    reset_all();
    base = i2c_slave_reg_byte(REG_FRAMES);
    fault_unlock();
    fault_fire(FAULT_DROP_FRAME);
    TF_CHECK_EQ((uint8_t)(base + 2u), i2c_slave_reg_byte(REG_FRAMES));
    start_read();
    TF_CHECK_EQ((uint8_t)(base + 2u), i2c_slave_reg_byte(REG_FRAMES));
}

static void test_fault_skip_byte(void)
{
    reset_all();
    fault_unlock();
    fault_fire(FAULT_SKIP_BYTE);
    reset_reg_ptr();
    i2c_hw_mock_reset();
    start_read();
    TF_CHECK_EQ(MOCK_EVT_DT_WRITE, i2c_hw_mock_event(i2c_mock_event_count - 1u).type);
    TF_CHECK_EQ(0x08u, i2c_hw_mock_event(i2c_mock_event_count - 1u).a);
}

static void test_fault_current_clear(void)
{
    reset_all();
    fault_unlock();
    fault_fire(FAULT_CURRENT);
    mock_reset();
    start_read();
    stop_frame();

    start_write();
    write_register(REG_CMD, 3u);
    stop_frame();
    i2c_slave_dispatch_pending();

    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_HEALTH));
    TF_CHECK(!mock_strong());
}

static void test_fault_current_abort_releases(void)
{
    reset_all();
    fault_unlock();
    fault_fire(FAULT_CURRENT);
    mock_reset();
    start_read();
    TF_CHECK_EQ(1u, mock_events()[mock_event_count() - 1].a);

    i2c_hw_mock_set_status(STS1_BUSERR, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK_EQ(MOCK_EV_STRONG, mock_events()[mock_event_count() - 1].kind);
    TF_CHECK_EQ(0u, mock_events()[mock_event_count() - 1].a);
}

static void test_i2c_fault_event(void)
{
    reset_all();
    event_log_clear();
    i2c_hw_mock_set_status(STS1_ADDRF | STS1_BUSERR, STS2_DIRF,
                           0x00000003u);
    i2c_slave_poll();
    TF_CHECK((i2c_slave_reg_byte(REG_HEALTH) & HEALTH_BUSERR) != 0u);
    aux_regs_poll();
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(EVENT_I2C_FAULT,
                event_log_byte(32u + EVENT_LOG_CRITICAL_CAPACITY *
                               EVENT_LOG_RECORD_SIZE + 8u));
}

static void test_i2c_arlost_event(void)
{
    reset_all();
    event_log_clear();
    i2c_hw_mock_set_status(STS1_ADDRF | STS1_ARLOST, STS2_DIRF,
                           0x00000003u);
    i2c_slave_poll();
    TF_CHECK((i2c_slave_reg_byte(REG_HEALTH) & HEALTH_ARLOST) != 0u);
    aux_regs_poll();
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(EVENT_I2C_FAULT,
                event_log_byte(32u + EVENT_LOG_CRITICAL_CAPACITY *
                               EVENT_LOG_RECORD_SIZE + 8u));
}

static void test_i2c_ouf_event(void)
{
    reset_all();
    event_log_clear();
    i2c_hw_mock_set_status(STS1_OUF, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK((i2c_slave_reg_byte(REG_HEALTH) & HEALTH_OUF) != 0u);
    aux_regs_poll();
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(EVENT_I2C_FAULT,
                event_log_byte(32u + EVENT_LOG_CRITICAL_CAPACITY *
                               EVENT_LOG_RECORD_SIZE + 8u));
}

static void test_diag_abort(void)
{
    int i;

    reset_all();
    start_read();
    for (i = 0; i < 16; i++) {
        i2c_hw_mock_set_status(STS1_TDBE, STS2_DIRF, 0x00000003u);
        i2c_slave_poll();
    }
    TF_CHECK(i2c_slave_busy());
    TF_CHECK_EQ(17u, i2c_hw_mock_count(MOCK_EVT_DT_WRITE));

    i2c_hw_mock_set_status(STS1_STOPF, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK_EQ(1u, i2c_slave_reg_byte(REG_DIAG_CRC_FFFF));
    TF_CHECK_EQ(17u, i2c_slave_reg_byte(REG_DIAG_BUSY));
}

static void test_fault_current(void)
{
    int strong = 0;

    reset_all();
    fault_unlock();
    fault_fire(FAULT_CURRENT);
    mock_reset();
    start_read();
    for (int i = 0; i < mock_event_count(); i++) {
        const mock_event_t *ev = &mock_events()[i];

        if (ev->kind == MOCK_EV_STRONG) {
            strong++;
            TF_CHECK_EQ(1u, ev->a);
        }
    }
    TF_CHECK_EQ(1, strong);
    stop_frame();
    TF_CHECK_EQ(MOCK_EV_STRONG, mock_events()[mock_event_count() - 1].kind);
    TF_CHECK_EQ(0u, mock_events()[mock_event_count() - 1].a);
}

static void test_fault_edges(void)
{
    int feeds = 0;

    reset_all();
    fault_unlock();
    fault_fire(FAULT_EDGES);
    mock_reset();
    start_read();
    for (int i = 0; i < mock_event_count(); i++) {
        const mock_event_t *ev = &mock_events()[i];

        if (ev->kind == MOCK_EV_FEED) {
            feeds++;
            TF_CHECK_EQ(64u, ev->a);
        }
    }
    TF_CHECK_EQ(1, feeds);
}

static void test_fault_stall_delay(void)
{
    int delays = 0;

    reset_all();
    fault_unlock();
    fault_fire(FAULT_STALL);
    i2c_hw_mock_reset();
    start_read();
    for (int i = 0; i < 64; i++) {
        i2c_hw_mock_set_status(STS1_TDBE, STS2_DIRF, 0x00000003u);
        i2c_slave_poll();
    }
    for (uint32_t i = 0; i < i2c_mock_event_count; i++) {
        if (i2c_hw_mock_event(i).type == MOCK_EVT_DELAY_US) {
            delays++;
            TF_CHECK_EQ(20u, i2c_hw_mock_event(i).a);
        }
    }
    TF_CHECK_EQ(1, delays);
}

static void test_fault_mgr_stall(void)
{
    reset_all();
    fault_unlock();
    fault_fire(FAULT_MGR_STALL);
    TF_CHECK_EQ(MGR_CONVERT, i2c_slave_reg_byte(REG_MGR) & 0x0Fu);
    TF_CHECK(mock_busy());
}

static void test_fault_system_reset(void)
{
    reset_all();
    event_log_clear();
    fault_unlock();
    fault_fire(FAULT_SYSTEM_RESET);
    TF_CHECK(i2c_slave_reset_pending());
    TF_CHECK(!i2c_slave_reset_pending());
    TF_CHECK_EQ(1u, event_log_count());
    TF_CHECK_EQ(EVENT_SYSTEM_RESET, event_log_byte(32u + 8u));
}

static void test_clear_stats_command(void)
{
    reset_all();
    i2c_slave_note_manager_poll(2400u, 5u);
    TF_CHECK_EQ(20u, i2c_slave_reg_byte(REG_MAX_STEP));
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_MAX_STEP_H));
    TF_CHECK_EQ(5u, i2c_slave_reg_byte(REG_MAX_STATE));

    start_write();
    write_register(REG_CMD, 7u);
    stop_frame();
    i2c_slave_dispatch_pending();
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_MAX_STEP));
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_MAX_STEP_H));
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_MAX_STATE));
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_STALL));
}

static void test_recovery_policy(void)
{
    reset_all();
    start_read();
    i2c_hw_mock_set_status(0u, 0u, 0u);
    i2c_slave_recover(300u);
    TF_CHECK(i2c_slave_busy());
    TF_CHECK_EQ(0u, i2c_hw_mock_count(MOCK_EVT_RECOVER));
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_HEALTH));

    reset_all();
    start_read();
    i2c_hw_mock_set_status(0u, 0u, 0x00000003u);
    i2c_slave_recover(300u);
    TF_CHECK_EQ(1u, i2c_hw_mock_count(MOCK_EVT_RECOVER));
    TF_CHECK_EQ(1u, i2c_hw_mock_event(i2c_mock_event_count - 1u).b);

    reset_all();
    i2c_hw_mock_set_status(0u, 0u, 0x00000001u);
    i2c_slave_health_poll(110u);
    i2c_slave_health_poll(120u);
    TF_CHECK_EQ(1u, i2c_hw_mock_count(MOCK_EVT_RECOVER));
    TF_CHECK_EQ(HEALTH_SDA_STUCK | HEALTH_RECOVERED,
                i2c_slave_reg_byte(REG_HEALTH));

    i2c_hw_mock_set_recover_result(false);
    i2c_hw_mock_set_status(0u, 0u, 0x00000001u);
    i2c_slave_health_poll(220u);
    i2c_slave_health_poll(230u);
    TF_CHECK_EQ(2u, i2c_hw_mock_count(MOCK_EVT_RECOVER));
    TF_CHECK((i2c_slave_reg_byte(REG_HEALTH) & HEALTH_RECOVERY_FAILED) != 0u);
}

static void test_rtc_dispatch(void)
{
    static const uint32_t epoch = 1700000000u;

    reset_all();
    rtc_hw_mock_reset();
    rtc_init();
    start_write();
    i2c_hw_mock_set_dt(REG_RTC_UNIX);
    i2c_hw_mock_set_status(STS1_RDBF, 0u, 0x00000003u);
    i2c_slave_poll();
    for (uint32_t i = 0u; i < 4u; i++) {
        i2c_hw_mock_set_dt((uint8_t)(epoch >> (8u * i)));
        i2c_hw_mock_set_status(STS1_RDBF, 0u, 0x00000003u);
        i2c_slave_poll();
    }
    stop_frame();
    TF_CHECK_EQ(0u, rtc_status());
    i2c_slave_dispatch_pending();
    aux_regs_dispatch_pending();
    TF_CHECK((rtc_status() & RTC_STATUS_SET) != 0u);
    TF_CHECK_EQ((uint8_t)epoch, i2c_slave_reg_byte(REG_RTC_UNIX));
    rtc_hw_mock_advance(1000u);
    rtc_poll(1000u);
    TF_CHECK_EQ((uint8_t)(epoch >> 8), i2c_slave_reg_byte(REG_RTC_UNIX + 1u));
    TF_CHECK_EQ((uint8_t)(epoch >> 16), i2c_slave_reg_byte(REG_RTC_UNIX + 2u));
    TF_CHECK_EQ((uint8_t)(epoch >> 24), i2c_slave_reg_byte(REG_RTC_UNIX + 3u));
}

static void test_reset_cause(void)
{
    reset_all();
    i2c_hw_mock_set_reset_cause(HEALTH_WDT_RESET | HEALTH_SW_RESET);
    i2c_slave_init(i2c_hw_reset_cause());
    TF_CHECK_EQ(HEALTH_WDT_RESET | HEALTH_SW_RESET,
                i2c_slave_reg_byte(REG_HEALTH));
    TF_CHECK_EQ(0u, i2c_hw_reset_cause());
}

static void test_bank2_scratch(void)
{
    reset_all();

    /* Empty cache: all bytes 0xFF and no valid bits. */
    start_write();
    write_register(REG_BANK, REG_BANK_SCRATCH);
    stop_frame();
    TF_CHECK_EQ(0xFFu, i2c_slave_reg_byte(0x00u));
    TF_CHECK_EQ(0x00u, i2c_slave_reg_byte(REG_SCRATCH_BANK_VALID_L));
    TF_CHECK_EQ(0x00u, i2c_slave_reg_byte(REG_SCRATCH_BANK_VALID_H));

    /* Bank 2 is read-only: a write must not change the cache. */
    start_write();
    write_register(0x00u, 0x12u);
    stop_frame();
    TF_CHECK_EQ(0xFFu, i2c_slave_reg_byte(0x00u));

    /* Switching back restores the normal map. */
    start_write();
    write_register(REG_BANK, REG_BANK_MAP);
    stop_frame();
    TF_CHECK_EQ(REG_MAGIC_VALUE, i2c_slave_reg_byte(REG_MAGIC));
}

static void test_bank3_info(void)
{
    reset_all();

    start_write();
    write_register(REG_BANK, REG_BANK_INFO);
    stop_frame();
    TF_CHECK_EQ(REG_INFO_MAGIC_VALUE, i2c_slave_reg_byte(REG_INFO_MAGIC));
    TF_CHECK_EQ(REG_INFO_VERSION_VALUE, i2c_slave_reg_byte(REG_INFO_VERSION));
    TF_CHECK_EQ(AT32_BRIDGE_ID_AT32F421,
                i2c_slave_reg_byte(REG_INFO_BRIDGE_ID));
    TF_CHECK_EQ(FW_VERSION_MAJOR, i2c_slave_reg_byte(REG_INFO_FW_MAJOR));
    TF_CHECK_EQ(FW_VERSION_MINOR, i2c_slave_reg_byte(REG_INFO_FW_MINOR));
    TF_CHECK_EQ(FW_VERSION_PATCH, i2c_slave_reg_byte(REG_INFO_FW_PATCH));
    TF_CHECK_EQ(DEV_MAX, i2c_slave_reg_byte(REG_INFO_DEV_MAX));
    TF_CHECK_EQ(REG_RAW_TX_MAX, i2c_slave_reg_byte(REG_INFO_RAW_TX_MAX));
    TF_CHECK_EQ(REG_RAW_RX_MAX, i2c_slave_reg_byte(REG_INFO_RAW_RX_MAX));
    TF_CHECK_EQ(BRIDGE_MAP_VERSION,
                i2c_slave_reg_byte(REG_INFO_MAP_VERSION));
    TF_CHECK((i2c_slave_reg_byte(REG_INFO_CAPS) & 0x01u) != 0u);

    /* Bank 3 is read-only. */
    start_write();
    write_register(REG_INFO_MAGIC, 0x00u);
    stop_frame();
    TF_CHECK_EQ(REG_INFO_MAGIC_VALUE, i2c_slave_reg_byte(REG_INFO_MAGIC));

    /* Bytes past the info page read as 0xFF. */
    TF_CHECK_EQ(0xFFu, i2c_slave_reg_byte(REG_INFO_SIZE));

    /* The main map is still reachable after switching back. */
    start_write();
    write_register(REG_BANK, REG_BANK_MAP);
    stop_frame();
    TF_CHECK_EQ(REG_MAGIC_VALUE, i2c_slave_reg_byte(REG_MAGIC));
}

static void test_frame_timeout_and_stats(void)
{
    reset_all();
    i2c_slave_health_poll(0u);
    start_read();
    TF_CHECK(!i2c_slave_recovery_due(1000u));
    TF_CHECK(!i2c_slave_recovery_due(1001u));
    TF_CHECK(!i2c_slave_recovery_due(1010u));
    TF_CHECK(i2c_slave_recovery_due(1011u));

    i2c_hw_mock_set_status(0u, 0u, 0u);
    TF_CHECK(!i2c_slave_recovery_due(1011u));
    i2c_hw_mock_set_status(0u, 0u, 0x00000001u);
    TF_CHECK(!i2c_slave_recovery_due(1011u));
    i2c_hw_mock_set_status(STS1_TDBE, 0u, 0x00000002u);
    TF_CHECK(!i2c_slave_recovery_due(1011u));
    TF_CHECK(i2c_slave_recovery_due(1021u));
    i2c_hw_mock_set_status(STS1_STARTF, 0u, 0x00000003u);
    TF_CHECK(!i2c_slave_recovery_due(1021u));

    i2c_slave_note_manager_poll(1200u, 4u);
    i2c_slave_note_manager_poll(600u, 2u);
    TF_CHECK_EQ(10u, i2c_slave_reg_byte(REG_MAX_STEP));
    TF_CHECK_EQ(0u, i2c_slave_reg_byte(REG_MAX_STEP_H));
    TF_CHECK_EQ(4u, i2c_slave_reg_byte(REG_MAX_STATE));
}

/* Deterministic pseudo-random frame stream.  The slave must survive any
 * interleaving of address, data, STOP and error flags, keep the speed latch
 * in range, and still retire a clean STOP afterwards. */
static uint32_t fuzz_next(uint32_t *state)
{
    uint32_t x = *state;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void test_random_frames(void)
{
    static const uint32_t flags[] = {
        0u, STS1_ADDRF, STS1_ADDRF | STS2_DIRF, STS1_RDBF, STS1_TDBE,
        STS1_STOPF, STS1_STARTF, STS1_BUSERR, STS1_ARLOST, STS1_OUF,
        STS1_ACKFAIL, STS1_RDBF | STS1_TDBE,
    };
    uint32_t state = 0x1BADB002u;
    uint32_t bad_speed = 0u;

    reset_all();
    for (uint32_t i = 0u; i < 3000u; i++) {
        uint32_t r = fuzz_next(&state);
        uint32_t sts1 = flags[r % (sizeof(flags) / sizeof(flags[0]))];

        i2c_hw_mock_set_cycles(1000u + (r % 5000u));
        i2c_hw_mock_set_dt((uint8_t)(r >> 16));
        i2c_hw_mock_set_status(sts1, ((r >> 8) & 1u) ? STS2_DIRF : 0u,
                               (r >> 24) & 3u);
        i2c_slave_poll();

        if (g_regs[REG_SPEED] > 1u) {
            bad_speed++;
        }
        /* Every address must answer without faulting. */
        (void)i2c_slave_reg_byte((uint16_t)(r & 0xFFu));
        (void)i2c_slave_reg_byte(0xFFu);
    }
    TF_CHECK_EQ(0u, bad_speed);

    /* A clean STOP on a released bus always retires the frame. */
    i2c_hw_mock_set_cycles(9000u);
    i2c_hw_mock_set_status(STS1_ADDRF | STS2_DIRF, 0u, 0x00000003u);
    i2c_slave_poll();
    i2c_hw_mock_set_status(STS1_STOPF, 0u, 0x00000003u);
    i2c_slave_poll();
    TF_CHECK(!i2c_slave_busy());
    TF_CHECK(g_regs[REG_SPEED] <= 1u);
}

void test_i2c_slave_run(void)
{
    test_stop_address_order();
    test_repeated_start();
    test_deferred_events();
    test_clear_log_pending();
    test_stretch_model();
    test_nack_lifetime();
    test_early_and_final_nack_positions();
    test_stop_gate();
    test_buserr_precedes_tdbe();
    test_arlost_precedes_rdbf();
    test_ouf_position_and_priority();
    test_register_write_policy();
    test_speed_defer_and_gates();
    test_abort_cancels_speed();
    test_clear_command();
    test_fault_commit();
    test_fault_abort();
    test_fault_frame_counters();
    test_fault_skip_byte();
    test_fault_current();
    test_fault_current_clear();
    test_fault_current_abort_releases();
    test_i2c_fault_event();
    test_i2c_arlost_event();
    test_i2c_ouf_event();
    test_diag_abort();
    test_fault_edges();
    test_fault_stall_delay();
    test_fault_mgr_stall();
    test_fault_system_reset();
    test_clear_stats_command();
    test_recovery_policy();
    test_rtc_dispatch();
    test_reset_cause();
    test_frame_timeout_and_stats();
    test_bank2_scratch();
    test_bank3_info();
    test_random_frames();
}
