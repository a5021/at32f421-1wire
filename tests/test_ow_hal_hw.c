#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "at32f421.h"
#include "ow_config.h"
#include "ow_hal.h"
#include "test.h"

volatile tmr_type test_tmr1;
volatile dma_channel_type test_dma1_ch3;
volatile dma_channel_type test_dma1_ch4;
volatile crm_type test_crm;
volatile gpio_type test_gpioa;

static uint32_t apb2_hz = 120000000u;

uint32_t clock_apb2_hz(void)
{
    return apb2_hz;
}

#define OW_PIN_MASK (1u << 10)
#define C3EN (1u << 8)
#define C4EN (1u << 12)
#define C2DEN (1u << 10)
#define C4DEN (1u << 12)
#define CM2_PWMB ((1u << 3) | (7u << 4))
#define CM2_CAPTURE (CM2_PWMB | (2u << 8) | ((uint32_t)OW_C4DF << 12))

static void clear_hw(void)
{
    memset((void *)&test_tmr1, 0, sizeof(test_tmr1));
    memset((void *)&test_dma1_ch3, 0, sizeof(test_dma1_ch3));
    memset((void *)&test_dma1_ch4, 0, sizeof(test_dma1_ch4));
    memset((void *)&test_crm, 0, sizeof(test_crm));
    memset((void *)&test_gpioa, 0, sizeof(test_gpioa));
}

static void reset_hw(void)
{
    clear_hw();
    apb2_hz = 120000000u;
    ow_hal_init();
}

static void check_timer_armed(void)
{
    TF_CHECK(TMR1->ctrl1_bit.tmren);
    TF_CHECK(TMR1->ctrl1_bit.ocmen);
    TF_CHECK_EQ(C3EN, TMR1->cctrl & C3EN);
}

static void test_init(void)
{
    clear_hw();
    test_tmr1.ctrl1 = 0xFFFFFFFFu;
    test_tmr1.div = 0xFFFFFFFFu;
    test_gpioa.odt = 0xFFFFFFFFu;
    test_gpioa.omode = 0xFFFFFFFFu;
    test_gpioa.odrvr = 0xFFFFFFFFu;
    test_gpioa.pull = 0xFFFFFFFFu;
    test_gpioa.muxh = 0xFFFFFFFFu;
    test_gpioa.cfgr = 0xFFFFFFFFu;
    apb2_hz = 120000000u;

    ow_hal_init();

    TF_CHECK_EQ(1, test_crm.ahben_bit.gpioaen);
    TF_CHECK_EQ(1, test_crm.ahben_bit.dma1en);
    TF_CHECK_EQ(1, test_crm.apb2en_bit.tmr1en);
    TF_CHECK_EQ(0, test_tmr1.ctrl1);
    TF_CHECK_EQ(119, test_tmr1.div);
    TF_CHECK_EQ(0, test_tmr1.pr);
    TF_CHECK_EQ(0, test_tmr1.rpr);
    TF_CHECK_EQ(0, test_tmr1.c3dt);
    TF_CHECK_EQ(0, test_tmr1.c4dt);
    TF_CHECK_EQ(0, test_tmr1.c2dt);
    TF_CHECK_EQ(0, test_tmr1.ists);
    TF_CHECK_EQ(0, test_tmr1.iden);
    TF_CHECK_EQ(C3EN, test_tmr1.cctrl);
    TF_CHECK_EQ(CM2_PWMB, test_tmr1.cm2);
    TF_CHECK_EQ(1, test_tmr1.brk_bit.oen);
    TF_CHECK_EQ(1, test_tmr1.swevt);
    TF_CHECK(test_gpioa.odt & OW_PIN_MASK);
    TF_CHECK(test_gpioa.omode & OW_PIN_MASK);
    TF_CHECK_EQ(0, test_gpioa.odrvr & (3u << 20));
    TF_CHECK_EQ(1u << 20, test_gpioa.pull & (3u << 20));
    TF_CHECK_EQ(2u << 8, test_gpioa.muxh & (0xFu << 8));
    TF_CHECK_EQ(2u << 20, test_gpioa.cfgr & (3u << 20));
    TF_CHECK(!ow_hal_busy());
}

static void test_edge_cases(void)
{
    static volatile uint8_t dst[1];

    reset_hw();
    ow_hal_feed(0, 1u);
    TF_CHECK(!ow_hal_busy());
    TF_CHECK_EQ(C3EN, test_tmr1.cctrl);
    TF_CHECK_EQ(0, test_dma1_ch3.ctrl);

    reset_hw();
    ow_hal_feed((const uint8_t[]){ 1u, 0u }, 0u);
    TF_CHECK(!ow_hal_busy());
    TF_CHECK_EQ(0, test_dma1_ch3.ctrl);

    reset_hw();
    ow_hal_feed((const uint8_t[]){ 1u, 0u }, OW_MAX_SLOTS + 1u);
    TF_CHECK(!ow_hal_busy());
    TF_CHECK_EQ(0, test_dma1_ch3.ctrl);

    reset_hw();
    ow_hal_read(0, 1u);
    TF_CHECK(!ow_hal_busy());
    TF_CHECK_EQ(0, test_dma1_ch4.dtcnt);
    TF_CHECK_EQ(C3EN, test_tmr1.cctrl);

    reset_hw();
    ow_hal_read(dst, 0u);
    TF_CHECK(!ow_hal_busy());
    TF_CHECK_EQ(0, test_dma1_ch4.dtcnt);

    reset_hw();
    ow_hal_read(dst, OW_MAX_SLOTS + 1u);
    TF_CHECK(!ow_hal_busy());
    TF_CHECK_EQ(0, test_dma1_ch4.dtcnt);

    reset_hw();
    ow_hal_read_pair(0);
    TF_CHECK(!ow_hal_busy());
    TF_CHECK_EQ(0, test_dma1_ch4.dtcnt);

    reset_hw();
    TF_CHECK(ow_hal_done());
    TF_CHECK(!ow_hal_busy());

    test_dma1_ch4.dtcnt = 7u;
    TF_CHECK_EQ(0, ow_hal_captured(0u));
}

static void test_done_and_cancel(void)
{
    static volatile uint8_t dst[1];

    reset_hw();
    ow_hal_read(dst, 1u);
    test_tmr1.ists = 0u;
    TF_CHECK(!ow_hal_done());
    TF_CHECK(ow_hal_busy());
    TF_CHECK_EQ(0, test_tmr1.ists);
    test_tmr1.ists = 1u;
    TF_CHECK(ow_hal_done());
    TF_CHECK_EQ(0, test_tmr1.ists);
    TF_CHECK(!ow_hal_busy());
    TF_CHECK(ow_hal_done());

    reset_hw();
    ow_hal_strong_pullup(true);
    ow_hal_feed((const uint8_t[]){ 5u, 0u }, 1u);
    TF_CHECK(!(test_gpioa.omode & OW_PIN_MASK));
    TF_CHECK_EQ(0, test_tmr1.c3dt);
    TF_CHECK((test_tmr1.cctrl & C3EN) != 0);
    ow_hal_strong_pullup(false);
    TF_CHECK(!(test_gpioa.omode & OW_PIN_MASK));   /* release is deferred */
    TF_CHECK((test_tmr1.cctrl & C3EN) != 0);
    TF_CHECK(ow_hal_busy());
    test_tmr1.ists = 1u;
    TF_CHECK(ow_hal_done());
    TF_CHECK(test_gpioa.omode & OW_PIN_MASK);
    TF_CHECK_EQ(0, test_tmr1.cctrl & C3EN);

    reset_hw();
    ow_hal_feed((const uint8_t[]){ 5u, 0u }, 1u);
    ow_hal_cancel();
    TF_CHECK(!ow_hal_busy());
    TF_CHECK(test_gpioa.omode & OW_PIN_MASK);
    TF_CHECK_EQ(C3EN, test_tmr1.cctrl);
    TF_CHECK_EQ(0, test_tmr1.iden);
    TF_CHECK_EQ(0, test_dma1_ch3.ctrl);
}

static void test_feed(void)
{
    static volatile uint8_t pulses[9];
    static const uint8_t one[2] = { 5u, 0u };
    uint16_t slots = 8u;
    uint32_t dma3_ctrl;

    reset_hw();

    pulses[0] = 5u;
    pulses[1] = 60u;
    pulses[2] = 5u;
    pulses[3] = 60u;
    pulses[4] = 5u;
    pulses[5] = 60u;
    pulses[6] = 5u;
    pulses[7] = 60u;
    pulses[8] = 0u;

    ow_hal_feed(one, 1u);
    TF_CHECK(ow_hal_busy());
    TF_CHECK_EQ(0, test_tmr1.rpr);
    TF_CHECK_EQ(OW_T_SLOT, test_tmr1.pr);
    TF_CHECK_EQ(CM2_PWMB, test_tmr1.cm2);
    TF_CHECK_EQ(0, test_tmr1.iden);
    TF_CHECK_EQ(0, test_dma1_ch3.ctrl);
    TF_CHECK_EQ(0, test_tmr1.c3dt);
    check_timer_armed();

    reset_hw();
    ow_hal_feed((const uint8_t *)pulses, slots);
    TF_CHECK(ow_hal_busy());
    TF_CHECK_EQ(slots - 1u, test_tmr1.rpr);
    TF_CHECK_EQ(OW_T_SLOT, test_tmr1.pr);
    TF_CHECK_EQ(pulses[0], test_tmr1.c3dt);
    TF_CHECK_EQ(OW_T_LOW1 + OW_T_LOW0, test_tmr1.c2dt);
    TF_CHECK_EQ(7u << 4, test_tmr1.cm2);
    TF_CHECK_EQ(C2DEN, test_tmr1.iden);
    TF_CHECK_EQ(C3EN, test_tmr1.cctrl);
    check_timer_armed();

    dma3_ctrl = (1u << 0) | (1u << 4) | (1u << 7) | (1u << 8) | (2u << 12);
    TF_CHECK_EQ((uint32_t)(uintptr_t)&test_tmr1.c3dt, test_dma1_ch3.paddr);
    TF_CHECK_EQ((uint32_t)(uintptr_t)&pulses[1], test_dma1_ch3.maddr);
    TF_CHECK_EQ(slots, test_dma1_ch3.dtcnt);
    TF_CHECK_EQ(slots, test_dma1_ch3.dtcnt_bit.cnt);
    TF_CHECK_EQ(dma3_ctrl, test_dma1_ch3.ctrl);
    TF_CHECK_EQ(0, pulses[slots]);
}

static void test_capture(void)
{
    static volatile uint8_t dst[9];
    uint32_t dma4_ctrl = (1u << 0) | (1u << 7) | (1u << 8) | (2u << 12);

    reset_hw();
    ow_hal_read(dst, 8u);

    TF_CHECK(ow_hal_busy());
    TF_CHECK_EQ(OW_T_SLOT, test_tmr1.pr);
    TF_CHECK_EQ(7, test_tmr1.rpr);
    TF_CHECK_EQ(0, test_tmr1.c3dt);
    TF_CHECK_EQ(CM2_CAPTURE, test_tmr1.cm2);
    TF_CHECK_EQ(C4DEN, test_tmr1.iden);
    TF_CHECK_EQ(C3EN | C4EN, test_tmr1.cctrl);
    TF_CHECK_EQ((uint32_t)(uintptr_t)&test_tmr1.c4dt, test_dma1_ch4.paddr);
    TF_CHECK_EQ((uint32_t)(uintptr_t)dst, test_dma1_ch4.maddr);
    TF_CHECK_EQ(8, test_dma1_ch4.dtcnt);
    TF_CHECK_EQ(dma4_ctrl, test_dma1_ch4.ctrl);
    check_timer_armed();

    test_dma1_ch4.dtcnt = 3u;
    TF_CHECK_EQ(5, ow_hal_captured(8u));
    test_dma1_ch4.dtcnt = 0u;
    TF_CHECK_EQ(8, ow_hal_captured(8u));
    test_dma1_ch4.dtcnt = 99u;
    TF_CHECK_EQ(0, ow_hal_captured(8u));
}

static void test_reset_done_cancel(void)
{
    reset_hw();
    ow_hal_reset();

    TF_CHECK(ow_hal_busy());
    TF_CHECK_EQ(OW_T_RESET_PERIOD, test_tmr1.pr);
    TF_CHECK_EQ(0, test_tmr1.rpr);
    TF_CHECK_EQ(CM2_CAPTURE, test_tmr1.cm2);
    TF_CHECK_EQ(2, test_dma1_ch4.dtcnt);
    TF_CHECK_EQ(C3EN | C4EN, test_tmr1.cctrl);
    check_timer_armed();

    test_tmr1.ists = 0u;
    TF_CHECK(!ow_hal_done());
    TF_CHECK(ow_hal_busy());
    test_tmr1.ists = 1u;
    TF_CHECK(ow_hal_done());
    TF_CHECK_EQ(0, test_tmr1.ists);
    TF_CHECK(!ow_hal_busy());
    TF_CHECK(ow_hal_done());

    ow_hal_cancel();
    TF_CHECK(!ow_hal_busy());
    TF_CHECK_EQ(C3EN, test_tmr1.cctrl);
    TF_CHECK(test_gpioa.omode & OW_PIN_MASK);
}

static void test_wait(void)
{
    reset_hw();
    ow_hal_wait(0u);
    TF_CHECK_EQ(0, test_tmr1.rpr);
    TF_CHECK_EQ(1, test_tmr1.pr);
    check_timer_armed();

    reset_hw();
    ow_hal_wait(65536u);
    TF_CHECK_EQ(1, test_tmr1.rpr);
    TF_CHECK_EQ(32768, test_tmr1.pr);

    reset_hw();
    ow_hal_wait(0xFFFFFFFFu);
    TF_CHECK_EQ(255, test_tmr1.rpr);
    TF_CHECK_EQ(65535, test_tmr1.pr);
    TF_CHECK_EQ(C3EN, test_tmr1.cctrl);
    TF_CHECK_EQ(0, test_tmr1.iden);
    TF_CHECK_EQ(0, test_dma1_ch3.ctrl);
    TF_CHECK_EQ(0, test_dma1_ch4.ctrl);
    TF_CHECK_EQ(0, test_tmr1.c3dt);
    TF_CHECK_EQ(CM2_PWMB, test_tmr1.cm2);
}

static void test_pullup_and_snapshot(void)
{
    static volatile uint8_t pair[2];
    ow_hal_debug_t snap;

    reset_hw();
    ow_hal_strong_pullup(true);
    TF_CHECK(test_gpioa.odt & OW_PIN_MASK);
    TF_CHECK(!(test_gpioa.omode & OW_PIN_MASK));
    TF_CHECK_EQ(0, test_tmr1.c3dt);
    TF_CHECK_EQ(C3EN, test_tmr1.cctrl & C3EN);

    ow_hal_read_pair(pair);
    ow_hal_strong_pullup(false);
    TF_CHECK(!(test_gpioa.omode & OW_PIN_MASK));   /* release is deferred */
    TF_CHECK_EQ(C3EN | C4EN, test_tmr1.cctrl);
    TF_CHECK(ow_hal_busy());
    test_tmr1.ists = 1u;
    TF_CHECK(ow_hal_done());
    TF_CHECK(test_gpioa.omode & OW_PIN_MASK);

    test_tmr1.ists = 0x12u;
    test_tmr1.ctrl1 = 0x34u;
    test_tmr1.cval = 7u;
    test_tmr1.pr = 8u;
    test_tmr1.rpr = 9u;
    test_dma1_ch3.ctrl = 0x10u;
    test_dma1_ch3.dtcnt = 11u;
    test_dma1_ch4.ctrl = 0x12u;
    test_dma1_ch4.dtcnt = 13u;
    ow_hal_debug_snapshot(&snap);
    TF_CHECK_EQ(0x12, snap.timer_status);
    TF_CHECK_EQ(0x34, snap.timer_control);
    TF_CHECK_EQ(7, snap.timer_counter);
    TF_CHECK_EQ(8, snap.timer_period);
    TF_CHECK_EQ(9, snap.timer_repeat);
    TF_CHECK_EQ(0x10, snap.dma3_control);
    TF_CHECK_EQ(11, snap.dma3_remaining);
    TF_CHECK_EQ(0x12, snap.dma4_control);
    TF_CHECK_EQ(13, snap.dma4_remaining);
}

static void test_pullup_no_reprogram_while_active(void)
{
    reset_hw();
    ow_hal_feed((const uint8_t[]){ 5u, 0u }, 1u);
    TF_CHECK(ow_hal_busy());

    uint16_t swevt0 = test_tmr1.swevt;
    uint32_t ists0 = test_tmr1.ists;
    uint32_t cctrl0 = test_tmr1.cctrl;
    uint32_t ctrl10 = test_tmr1.ctrl1;
    uint32_t rpr0 = test_tmr1.rpr;
    uint32_t pr0 = test_tmr1.pr;
    uint32_t c3dt0 = test_tmr1.c3dt;

    ow_hal_strong_pullup(true);
    TF_CHECK_EQ(swevt0, test_tmr1.swevt);
    TF_CHECK_EQ(ists0, test_tmr1.ists);
    TF_CHECK_EQ(cctrl0, test_tmr1.cctrl);
    TF_CHECK_EQ(ctrl10, test_tmr1.ctrl1);
    TF_CHECK_EQ(rpr0, test_tmr1.rpr);
    TF_CHECK_EQ(pr0, test_tmr1.pr);
    TF_CHECK_EQ(c3dt0, test_tmr1.c3dt);
    TF_CHECK(ow_hal_busy());
}

static void test_feed_no_reprogram_while_active(void)
{
    reset_hw();
    ow_hal_feed((const uint8_t[]){ 5u, 0u }, 1u);
    TF_CHECK(ow_hal_busy());

    uint16_t swevt0 = test_tmr1.swevt;
    uint32_t rpr0 = test_tmr1.rpr;
    uint32_t pr0 = test_tmr1.pr;
    uint32_t c3dt0 = test_tmr1.c3dt;
    uint32_t cctrl0 = test_tmr1.cctrl;

    ow_hal_feed((const uint8_t[]){ 6u, 0u }, 1u);
    TF_CHECK_EQ(swevt0, test_tmr1.swevt);
    TF_CHECK_EQ(rpr0, test_tmr1.rpr);
    TF_CHECK_EQ(pr0, test_tmr1.pr);
    TF_CHECK_EQ(c3dt0, test_tmr1.c3dt);
    TF_CHECK_EQ(cctrl0, test_tmr1.cctrl);
    TF_CHECK(ow_hal_busy());
}

/* Minimal hardware contract model: every timer update event performs the DMA
 * transfer the peripherals promise and one-cycle mode stops at RPR == 0.  Host
 * pointers are wider than the 32-bit register fields, so the transfer source
 * and sink are supplied to the model instead of being read back from maddr. */
static const uint8_t *sim_src;
static uint8_t *sim_dst;
static uint32_t sim_i;

static void sim_update(void)
{
    if ((test_dma1_ch3.ctrl & 1u) != 0u) {
        test_tmr1.c3dt = sim_src[sim_i++];
        test_dma1_ch3.maddr += 2u;
        test_dma1_ch3.dtcnt--;
        if (test_dma1_ch3.dtcnt == 0u) {
            test_dma1_ch3.ctrl &= ~1u;
        }
    }
    if ((test_dma1_ch4.ctrl & 1u) != 0u) {
        sim_dst[sim_i++] = (uint8_t)test_tmr1.c4dt;
        test_dma1_ch4.maddr += 1u;
        test_dma1_ch4.dtcnt--;
        if (test_dma1_ch4.dtcnt == 0u) {
            test_dma1_ch4.ctrl &= ~1u;
        }
    }
    if (test_tmr1.rpr != 0u) {
        test_tmr1.rpr--;
    } else {
        test_tmr1.ctrl1_bit.tmren = 0u;
        test_tmr1.ists |= 1u;                   /* OVFIF */
    }
}

static void test_multislot_pass_shape(void)
{
    static uint8_t pulses[5] = { 60u, 5u, 60u, 5u, 0u };

    reset_hw();
    ow_hal_feed(pulses, 4u);

    TF_CHECK(ow_hal_busy());
    TF_CHECK(!ow_hal_done());
    TF_CHECK_EQ(3u, test_tmr1.rpr);             /* slots - 1 updates */
    TF_CHECK_EQ(OW_T_SLOT, test_tmr1.pr);
    TF_CHECK_EQ(pulses[0], test_tmr1.c3dt);
    TF_CHECK_EQ(4u, test_dma1_ch3.dtcnt);
    TF_CHECK_EQ((uint32_t)(uintptr_t)&pulses[1], test_dma1_ch3.maddr);
    TF_CHECK_EQ((uint32_t)(uintptr_t)&test_tmr1.c3dt, test_dma1_ch3.paddr);
    TF_CHECK(test_dma1_ch3.ctrl & (1u << 4));   /* memory to peripheral */
    TF_CHECK(test_dma1_ch3.ctrl & (1u << 7));   /* memory increment */
    TF_CHECK(!(test_dma1_ch3.ctrl & (1u << 6)));/* no peripheral increment */

    sim_src = &pulses[1];
    sim_i = 0u;
    sim_update();
    TF_CHECK_EQ(pulses[1], test_tmr1.c3dt);
    TF_CHECK(!ow_hal_done());
    sim_update();
    TF_CHECK_EQ(pulses[2], test_tmr1.c3dt);
    sim_update();
    TF_CHECK_EQ(pulses[3], test_tmr1.c3dt);
    TF_CHECK(!ow_hal_done());
    sim_update();
    /* The last transfer releases the line with the terminator, then the
     * one-cycle event stops the timer and raises OVFIF. */
    TF_CHECK_EQ(0u, test_tmr1.c3dt);
    TF_CHECK_EQ(0u, test_dma1_ch3.dtcnt);
    TF_CHECK_EQ(0u, test_tmr1.ctrl1_bit.tmren);
    TF_CHECK(ow_hal_done());
    TF_CHECK(!ow_hal_busy());
}

static void test_capture_pass_shape(void)
{
    static uint8_t dst[16];

    reset_hw();
    ow_hal_read(dst, 16u);

    TF_CHECK_EQ(15u, test_tmr1.rpr);            /* 16 slots - 1 */
    TF_CHECK_EQ(OW_T_SLOT, test_tmr1.pr);
    TF_CHECK_EQ(16u, test_dma1_ch4.dtcnt);
    TF_CHECK_EQ((uint32_t)(uintptr_t)dst, test_dma1_ch4.maddr);
    TF_CHECK_EQ((uint32_t)(uintptr_t)&test_tmr1.c4dt, test_dma1_ch4.paddr);
    TF_CHECK(!(test_dma1_ch4.ctrl & (1u << 4)));/* peripheral to memory */

    sim_dst = (uint8_t *)dst;
    sim_i = 0u;
    for (uint32_t i = 0u; i < 16u; i++) {
        test_tmr1.c4dt = (i & 1u) ? 0x7Fu : 0x03u;
        sim_update();
    }
    TF_CHECK_EQ(0x03u, dst[0]);
    TF_CHECK_EQ(0x7Fu, dst[1]);
    TF_CHECK_EQ(0x7Fu, dst[15]);
    TF_CHECK(ow_hal_done());
    TF_CHECK(!ow_hal_busy());
}

int main(void)
{
    TF_RUN(test_init);
    TF_RUN(test_edge_cases);
    TF_RUN(test_feed);
    TF_RUN(test_capture);
    TF_RUN(test_reset_done_cancel);
    TF_RUN(test_done_and_cancel);
    TF_RUN(test_wait);
    TF_RUN(test_pullup_and_snapshot);
    TF_RUN(test_pullup_no_reprogram_while_active);
    TF_RUN(test_feed_no_reprogram_while_active);
    TF_RUN(test_multislot_pass_shape);
    TF_RUN(test_capture_pass_shape);
    return tf_summary();
}
