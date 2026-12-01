#ifndef AT32F421_H
#define AT32F421_H

#include <stdint.h>

/* Minimal host mock for testing src/ow_hal.c register programming.
 * Only fields used by ow_hal.c are provided. */

typedef struct {
    uint32_t ctrl;
    uint32_t paddr;
    uint32_t maddr;
    union {
        uint32_t dtcnt;
        struct { uint32_t cnt; } dtcnt_bit;
    };
} dma_channel_type;

typedef struct {
    union {
        uint32_t ctrl1;
        struct { uint32_t tmren:1; uint32_t ovfen:1; uint32_t ovfs:1; uint32_t ocmen:1; } ctrl1_bit;
    };
    uint32_t div;
    uint32_t pr;
    uint32_t rpr;
    uint32_t cval;
    uint32_t c1dt;
    uint32_t c2dt;
    uint32_t c3dt;
    uint32_t c4dt;
    uint32_t cm1;
    uint32_t cm2;
    uint32_t cctrl;
    uint32_t ists;
    uint32_t iden;
    uint32_t swevt;
    union {
        uint32_t brk;
        struct { uint32_t oen:1; } brk_bit;
    };
} tmr_type;

typedef struct {
    struct { uint32_t gpioaen; uint32_t dma1en; } ahben_bit;
    struct { uint32_t tmr1en; } apb2en_bit;
} crm_type;

typedef struct {
    uint32_t odt;
    uint32_t omode;
    uint32_t odrvr;
    uint32_t pull;
    uint32_t muxh;
    uint32_t cfgr;
} gpio_type;

extern volatile tmr_type test_tmr1;
extern volatile dma_channel_type test_dma1_ch3;
extern volatile dma_channel_type test_dma1_ch4;
extern volatile crm_type test_crm;
extern volatile gpio_type test_gpioa;

#define TMR1 ((tmr_type *)&test_tmr1)
#define DMA1_CHANNEL3 ((dma_channel_type *)&test_dma1_ch3)
#define DMA1_CHANNEL4 ((dma_channel_type *)&test_dma1_ch4)
#define CRM ((crm_type *)&test_crm)
#define GPIOA ((gpio_type *)&test_gpioa)

#endif
