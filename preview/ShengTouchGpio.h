/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Conservative adaptation of donor TouchSpiTiming.h exchange/begin/end primitives.
 * Each edge completes before its explicit half-cycle delay; no SM8750 queued-write assumption.
 * Target pin indices follow the canonical sheng TouchBoard.h, not donor GPIO constants. */
#ifndef SHENG_TOUCH_GPIO_H
#define SHENG_TOUCH_GPIO_H
#include "touch/upstream/NvtProtocol.h"
#include "touch/target/TouchBoard.h"

#define SHENG_TOUCH_SPI_HZ 2000000U
#define SHENG_TOUCH_XFER_TIMEOUT_MS 2500U
#define SHENG_TOUCH_GPIO_CONFIG_MASK ((15U<<2)|(1U<<9))

struct sheng_touch_gpio_io {
    void *ctx;
    uint32_t (*read)(void *ctx,unsigned pin,unsigned reg);
    void (*write)(void *ctx,unsigned pin,unsigned reg,uint32_t value);
    void (*barrier)(void *ctx);
    void (*half_cycle)(void *ctx);
    void (*delay_us)(void *ctx,unsigned us);
    uint64_t (*millis)(void *ctx);
    void (*service)(void *ctx);
};
struct sheng_touch_gpio {
    struct sheng_touch_gpio_io io;
    uint32_t saved_control[4], saved_output[4];
    unsigned claimed;
};

static inline void sheng_gpio_set(struct sheng_touch_gpio *s,unsigned pin,unsigned high)
{ s->io.write(s->io.ctx,pin,1,high?2U:0U); }
static inline void sheng_gpio_pace(struct sheng_touch_gpio *s)
{ s->io.barrier(s->io.ctx); s->io.half_cycle(s->io.ctx); }

static inline void sheng_gpio_claim(struct sheng_touch_gpio *s)
{
    if (s->claimed) return;
    for(unsigned p=0;p<4;++p) {
        s->saved_control[p]=s->io.read(s->io.ctx,p,0);
        s->saved_output[p]=s->io.read(s->io.ctx,p,1)&2U;
    }
    /* Preload CS high and mode-0 CLK low before enabling outputs. Preserve pulls,
     * drive strength, ownership and reserved fields; only mux and OE are ours. */
    sheng_gpio_set(s,3,1); sheng_gpio_set(s,2,0); sheng_gpio_set(s,1,0);
    s->io.barrier(s->io.ctx);
    for(unsigned p=4;p>0;--p) {
        unsigned pin=p-1;
        s->io.write(s->io.ctx,pin,0,(s->saved_control[pin]&~SHENG_TOUCH_GPIO_CONFIG_MASK)|(pin?1U<<9:0));
    }
    s->io.barrier(s->io.ctx); s->claimed=1;
}

static inline void sheng_gpio_restore(struct sheng_touch_gpio *s)
{
    if (!s->claimed) return;
    sheng_gpio_set(s,2,0); sheng_gpio_set(s,3,1); s->io.barrier(s->io.ctx);
    for(unsigned p=0;p<4;++p) {
        /* Disable this GPIO output before restoring the previous latch and mux. */
        s->io.write(s->io.ctx,p,0,s->io.read(s->io.ctx,p,0)&~(1U<<9));
        s->io.write(s->io.ctx,p,1,s->saved_output[p]);
        s->io.write(s->io.ctx,p,0,s->saved_control[p]);
    }
    s->io.barrier(s->io.ctx); s->claimed=0;
}

static inline int sheng_gpio_xfer(struct sheng_touch_gpio *s,const uint8_t *tx,uint8_t *rx,size_t len)
{
    if (!s->claimed || !tx || !len || len>NVT_TRANSFER_LEN+1U || (rx && len>NVT_READ_MAX+2U))
        return NVT_ERR_PARAM;
    uint64_t start=s->io.millis(s->io.ctx);
    int rc=0;
    sheng_gpio_set(s,2,0); sheng_gpio_set(s,3,0);
    s->io.barrier(s->io.ctx); s->io.delay_us(s->io.ctx,2);
    for(size_t n=0;n<len;++n) {
        if ((n&127U)==0) {
            if (s->io.service) s->io.service(s->io.ctx);
            if (s->io.millis(s->io.ctx)-start>SHENG_TOUCH_XFER_TIMEOUT_MS) { rc=NVT_ERR_TIMEOUT; break; }
        }
        uint8_t in=0,byte=tx[n];
        for(unsigned b=0;b<8;++b) {
            sheng_gpio_set(s,1,(byte&0x80U)!=0); sheng_gpio_pace(s);
            sheng_gpio_set(s,2,1); sheng_gpio_pace(s);
            if (rx) in=(uint8_t)((in<<1)|(s->io.read(s->io.ctx,0,1)&1U));
            sheng_gpio_set(s,2,0); byte=(uint8_t)(byte<<1);
        }
        if (rx) rx[n]=in;
    }
    sheng_gpio_pace(s); sheng_gpio_set(s,3,1);
    s->io.barrier(s->io.ctx); s->io.delay_us(s->io.ctx,2);
    return rc;
}
#endif
