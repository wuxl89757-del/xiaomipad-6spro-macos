/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Strict SE-DMA derivative of QcomGeniSpi d73c35ba; original source/licence in touch/dma-source. */
#ifndef SHENG_TOUCH_DMA_H
#define SHENG_TOUCH_DMA_H
#include "touch/dma-source/GeniSpi.h"
#define SHENG_DMA_HALF 65536U
#define SHENG_DMA_ERR_ACTIVE (-16)
/* Hardware facts: sm8550-mainline87ac0f23 include/linux/soc/qcom/geni-se.h:128-145. */
#define SHENG_DMA_TX_IRQ_EN 0xc48U
#define SHENG_DMA_TX_IRQ_EN_CLR 0xc50U
#define SHENG_DMA_RX_IRQ_EN 0xd48U
#define SHENG_DMA_RX_IRQ_EN_CLR 0xd50U

struct sheng_dma_io {
    void *ctx;
    uint32_t (*rd)(void *,uint32_t);
    void (*wr)(void *,uint32_t,uint32_t); /* completed DSB before return */
    uint64_t (*now_us)(void *);
    void (*delay_us)(void *,unsigned);
    void (*service)(void *); /* keys only, no rendering or touch recursion */
    void (*clean)(void *,void *,size_t);
    void (*clean_inval)(void *,void *,size_t);
    void (*inval)(void *,void *,size_t);
};
struct sheng_dma_diag {
    uint32_t phase, hz, length, tx_in, rx_in, tx_status, rx_status, command_status, engine_status;
    uint32_t transfers, timeouts, errors, cancels, aborts, resets, retained;
    uint64_t elapsed_us;
};
#define SHENG_DMA_CONFIG_WORDS 31U
struct sheng_touch_dma {
    struct sheng_dma_io io;
    uint8_t *tx,*rx;
    uint64_t tx_phys,rx_phys;
    uint32_t saved[SHENG_DMA_CONFIG_WORDS], saved_tx_en, saved_rx_en,tx_added,rx_added;
    unsigned initialized, inflight, uncertain;
    struct sheng_dma_diag diag;
};
int sheng_dma_init(struct sheng_touch_dma *,const struct sheng_dma_io *,uint8_t *,uint8_t *,
                   uint64_t,uint64_t,uint32_t,uint32_t,unsigned,unsigned);
int sheng_dma_transfer(struct sheng_touch_dma *,const uint8_t *,uint8_t *,size_t);
/* Returns1 only after source DMA reset status + engine inactivity prove owned targets idle. */
int sheng_dma_quiesce(struct sheng_touch_dma *);
int sheng_dma_restore(struct sheng_touch_dma *);
#endif
