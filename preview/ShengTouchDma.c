/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Modified from QcomGeniSpi d73c35ba: DMA-only/polled, monotonic deadlines,
 * exact-length completion, bounded reset-confirmed quiescence and configuration rollback.
 * This is a derivative, not the canonical imported source. See touch/DMA_ORIGIN.toml. */
#include "ShengTouchDma.h"

static const uint32_t config[SHENG_DMA_CONFIG_WORDS]={
    SE_IRQ_EN,SE_GSI_EVENT_EN,SE_GENI_M_IRQ_EN,SE_GENI_S_IRQ_EN,SE_GENI_CGC_CTRL,
    SE_DMA_GENERAL_CFG,GENI_OUTPUT_CTRL,GENI_FORCE_DEFAULT_REG,SE_GENI_DMA_MODE_EN,
    SE_SPI_LOOPBACK,SE_SPI_DEMUX_SEL,SE_SPI_CPHA,SE_SPI_CPOL,SE_SPI_DEMUX_OUTPUT_INV,
    SE_SPI_TRANS_CFG,SE_GENI_CLK_SEL,GENI_SER_M_CLK_CFG,SE_SPI_WORD_LEN,
    SE_GENI_TX_PACKING_CFG0,SE_GENI_TX_PACKING_CFG1,SE_GENI_RX_PACKING_CFG0,SE_GENI_RX_PACKING_CFG1,SE_GENI_BYTE_GRAN,
    SE_SPI_TX_TRANS_LEN,SE_SPI_RX_TRANS_LEN,SE_DMA_TX_PTR_L,SE_DMA_TX_PTR_H,SE_DMA_TX_ATTR,
    SE_DMA_RX_PTR_L,SE_DMA_RX_PTR_H,SE_DMA_RX_ATTR
};
static uint32_t rd(struct sheng_touch_dma *s,uint32_t r) { return s->io.rd(s->io.ctx,r); }
static void wr(struct sheng_touch_dma *s,uint32_t r,uint32_t v) { s->io.wr(s->io.ctx,r,v); }
static void tick(struct sheng_touch_dma *s,unsigned n)
{
    if (!(n&31U) && s->io.service) s->io.service(s->io.ctx);
    s->io.delay_us(s->io.ctx,1);
}
static void irq_clear(struct sheng_touch_dma *s)
{
    wr(s,SE_GENI_M_IRQ_CLEAR,0xffffffffU); wr(s,SE_GENI_S_IRQ_CLEAR,0xffffffffU);
    wr(s,SE_DMA_TX_IRQ_CLR,0xffffffffU); wr(s,SE_DMA_RX_IRQ_CLR,0xffffffffU);
}
static void enable_dma_irq(struct sheng_touch_dma *s,unsigned tx,uint32_t mask)
{
    uint32_t current=rd(s,tx?SHENG_DMA_TX_IRQ_EN:SHENG_DMA_RX_IRQ_EN);
    if(tx) s->tx_added|=mask&~current; else s->rx_added|=mask&~current;
    wr(s,tx?SE_DMA_TX_IRQ_EN_SET:SE_DMA_RX_IRQ_EN_SET,mask);
}
static int wait_command(struct sheng_touch_dma *s,uint32_t mask)
{
    uint64_t start=s->io.now_us(s->io.ctx);
    for(unsigned n=0;n<1000000U;++n) {
        uint32_t status=rd(s,SE_GENI_M_IRQ_STATUS),active=rd(s,SE_GENI_STATUS);
        s->diag.command_status|=status; s->diag.engine_status=active;
        if ((status&mask) && !(active&GENI_STATUS_M_ACTIVE)) {
            wr(s,SE_GENI_M_IRQ_CLEAR,status); return 1;
        }
        if(s->io.now_us(s->io.ctx)-start>=15000U) break;
        tick(s,n);
    }
    return 0;
}

int sheng_dma_quiesce(struct sheng_touch_dma *s)
{
    if (!s->initialized) return !s->inflight;
    wr(s,SE_IRQ_EN,0);
    if (!s->inflight && !(rd(s,SE_GENI_STATUS)&GENI_STATUS_M_ACTIVE)) return 1;
    s->diag.phase=7; ++s->diag.cancels;
    wr(s,SE_GENI_M_IRQ_CLEAR,0xffffffffU);
    wr(s,SE_GENI_M_CMD_CTRL_REG,GENI_M_CMD_CANCEL);
    if (!wait_command(s,GENI_M_CMD_CANCEL_DONE|GENI_M_CMD_DONE)) {
        s->diag.phase=8; ++s->diag.aborts;
        wr(s,SE_GENI_M_IRQ_CLEAR,0xffffffffU);
        wr(s,SE_GENI_M_CMD_CTRL_REG,GENI_M_CMD_ABORT);
        (void)wait_command(s,GENI_M_CMD_ABORT_DONE|GENI_M_CMD_DONE);
    }
    s->diag.phase=9; ++s->diag.resets;
    enable_dma_irq(s,1,GENI_DMA_RESET_DONE); enable_dma_irq(s,0,GENI_DMA_RESET_DONE);
    wr(s,SE_DMA_TX_IRQ_CLR,0xffffffffU); wr(s,SE_DMA_RX_IRQ_CLR,0xffffffffU);
    wr(s,SE_DMA_TX_FSM_RST,1); wr(s,SE_DMA_RX_FSM_RST,1);
    uint64_t start=s->io.now_us(s->io.ctx);
    for(unsigned n=0;n<1000000U;++n) {
        uint32_t tx=rd(s,SE_DMA_TX_IRQ_STAT),rx=rd(s,SE_DMA_RX_IRQ_STAT),active=rd(s,SE_GENI_STATUS);
        s->diag.engine_status=active;
        if((tx&GENI_DMA_RESET_DONE) && (rx&GENI_DMA_RESET_DONE) && !(active&GENI_STATUS_M_ACTIVE)) {
            wr(s,SE_DMA_TX_IRQ_CLR,tx); wr(s,SE_DMA_RX_IRQ_CLR,rx);
            s->inflight=0; s->uncertain=0; return 1;
        }
        if(s->io.now_us(s->io.ctx)-start>=15000U) break;
        tick(s,n);
    }
    s->uncertain=1; s->diag.retained=1; s->diag.phase=10;
    return 0;
}

int sheng_dma_restore(struct sheng_touch_dma *s)
{
    if(!s->initialized) return !s->inflight;
    if(!sheng_dma_quiesce(s)) return 0;
    irq_clear(s);
    /* Restore the exact DMA interrupt enables using source EN/SET/CLR semantics. */
    wr(s,SHENG_DMA_TX_IRQ_EN_CLR,s->tx_added);
    wr(s,SHENG_DMA_RX_IRQ_EN_CLR,s->rx_added);
    for(unsigned i=SHENG_DMA_CONFIG_WORDS;i>0;--i) wr(s,config[i-1],s->saved[i-1]);
    s->initialized=0; return 1;
}

int sheng_dma_init(struct sheng_touch_dma *s,const struct sheng_dma_io *io,uint8_t *tx,uint8_t *rx,
                   uint64_t txpa,uint64_t rxpa,uint32_t version,uint32_t source_hz,unsigned level,unsigned requested)
{
    if(!io || !io->rd || !io->wr || !io->now_us || !io->delay_us || !io->clean || !io->clean_inval || !io->inval ||
       !tx || !rx || !txpa || rxpa!=txpa+SHENG_DMA_HALF || (txpa&4095U) || !source_hz ||
       !requested || requested>19200000U || level>7) return GENI_ERR_PARAM;
    s->io=*io; s->tx=tx; s->rx=rx; s->tx_phys=txpa; s->rx_phys=rxpa; s->diag.phase=4;
    if(rd(s,SE_GENI_STATUS)&GENI_STATUS_M_ACTIVE) return SHENG_DMA_ERR_ACTIVE;
    if(((rd(s,GENI_FW_REVISION_RO)>>GENI_FW_PROTO_SHIFT)&255U)!=GENI_PROTO_SPI) return GENI_ERR_PROTO;
    if(((rd(s,SE_HW_PARAM_0)>>24)&63U)!=32U) return GENI_ERR_NODEV;
    unsigned os=(version>>28)==1 && ((version>>16)&0xfffU)==0?2U:1U;
    uint64_t denom=(uint64_t)os*requested;
    uint32_t div=(uint32_t)(((uint64_t)source_hz+denom-1)/denom);
    if(!div || div>GENI_CLK_DIV_MAX) return GENI_ERR_PARAM;
    s->diag.hz=source_hz/(os*div);
    for(unsigned i=0;i<SHENG_DMA_CONFIG_WORDS;++i) s->saved[i]=rd(s,config[i]);
    s->saved_tx_en=rd(s,SHENG_DMA_TX_IRQ_EN); s->saved_rx_en=rd(s,SHENG_DMA_RX_IRQ_EN);
    s->tx_added=0; s->rx_added=0;
    s->initialized=1;
    wr(s,SE_IRQ_EN,0); wr(s,SE_GSI_EVENT_EN,0); irq_clear(s);
    wr(s,SE_GENI_M_IRQ_EN,0x7eU); wr(s,SE_GENI_S_IRQ_EN,0);
    wr(s,SE_GENI_CGC_CTRL,rd(s,SE_GENI_CGC_CTRL)|GENI_DEFAULT_CGC_EN);
    wr(s,SE_DMA_GENERAL_CFG,rd(s,SE_DMA_GENERAL_CFG)|15U);
    wr(s,GENI_OUTPUT_CTRL,GENI_DEFAULT_IO_OUTPUT_CTRL); wr(s,GENI_FORCE_DEFAULT_REG,GENI_FORCE_DEFAULT);
    wr(s,SE_GENI_DMA_MODE_EN,rd(s,SE_GENI_DMA_MODE_EN)|GENI_DMA_MODE_EN);
    wr(s,SE_SPI_LOOPBACK,0); wr(s,SE_SPI_DEMUX_SEL,0); wr(s,SE_SPI_CPHA,0); wr(s,SE_SPI_CPOL,0);
    wr(s,SE_SPI_DEMUX_OUTPUT_INV,0); wr(s,SE_SPI_TRANS_CFG,rd(s,SE_SPI_TRANS_CFG)&~GENI_CS_TOGGLE);
    /* Exact source packing for 8-bit MSB-first, four bytes per32-bit word. */
    wr(s,SE_GENI_TX_PACKING_CFG0,522494U); wr(s,SE_GENI_TX_PACKING_CFG1,1048318U);
    wr(s,SE_GENI_RX_PACKING_CFG0,522494U); wr(s,SE_GENI_RX_PACKING_CFG1,1048318U);
    wr(s,SE_GENI_BYTE_GRAN,0); wr(s,SE_SPI_WORD_LEN,8U-GENI_WORD_LEN_MIN);
    wr(s,SE_GENI_CLK_SEL,level); wr(s,GENI_SER_M_CLK_CFG,(div<<GENI_CLK_DIV_SHIFT)|GENI_SER_CLK_EN);
    s->diag.phase=5; return 0;
}

int sheng_dma_transfer(struct sheng_touch_dma *s,const uint8_t *tx,uint8_t *rx,size_t len)
{
    if(!s->initialized || s->uncertain || s->inflight || !len || len>SHENG_DMA_HALF || (!tx&&!rx)) return GENI_ERR_PARAM;
    s->diag.phase=6; s->diag.length=(uint32_t)len; s->diag.tx_status=0; s->diag.rx_status=0; s->diag.command_status=0;
    ++s->diag.transfers;
    if(tx) { for(size_t i=0;i<len;++i) { s->tx[i]=tx[i]; if(!(i&4095U) && s->io.service) s->io.service(s->io.ctx); } s->io.clean(s->io.ctx,s->tx,len); }
    if(rx) { for(size_t i=0;i<len;++i) { s->rx[i]=0x5a; if(!(i&4095U) && s->io.service) s->io.service(s->io.ctx); } s->io.clean_inval(s->io.ctx,s->rx,len); }
    uint32_t cmd=(tx?GENI_M_CMD_TX_ONLY:0U)|(rx?GENI_M_CMD_RX_ONLY:0U);
    if(tx) wr(s,SE_SPI_TX_TRANS_LEN,(uint32_t)len);
    if(rx) wr(s,SE_SPI_RX_TRANS_LEN,(uint32_t)len);
    irq_clear(s); s->inflight=1;
    wr(s,SE_GENI_M_CMD0,cmd<<GENI_M_OPCODE_SHIFT);
    if(rx) {
        enable_dma_irq(s,0,GENI_DMA_DONE|GENI_DMA_EOT|GENI_DMA_AHB_ERR|GENI_DMA_RESET_DONE);
        wr(s,SE_DMA_RX_PTR_L,(uint32_t)s->rx_phys); wr(s,SE_DMA_RX_PTR_H,(uint32_t)(s->rx_phys>>32));
        wr(s,SE_DMA_RX_ATTR,0); wr(s,SE_DMA_RX_LEN,(uint32_t)len);
    }
    if(tx) {
        enable_dma_irq(s,1,GENI_DMA_DONE|GENI_DMA_EOT|GENI_DMA_AHB_ERR|GENI_DMA_RESET_DONE);
        wr(s,SE_DMA_TX_PTR_L,(uint32_t)s->tx_phys); wr(s,SE_DMA_TX_PTR_H,(uint32_t)(s->tx_phys>>32));
        wr(s,SE_DMA_TX_ATTR,GENI_DMA_TX_ATTR_EOT_BUF); wr(s,SE_DMA_TX_LEN,(uint32_t)len);
    }
    uint64_t start=s->io.now_us(s->io.ctx),budget=((uint64_t)len*8000000U+s->diag.hz-1)/s->diag.hz+15000U;
    unsigned td=!tx,rdone=!rx;
    int result=GENI_ERR_TIMEOUT;
    for(unsigned n=0;n<2000000U;++n) {
        uint32_t ts=rd(s,SE_DMA_TX_IRQ_STAT),rs=rd(s,SE_DMA_RX_IRQ_STAT),ms=rd(s,SE_GENI_M_IRQ_STATUS);
        s->diag.tx_status|=ts; s->diag.rx_status|=rs; s->diag.command_status|=ms;
        if(ts) wr(s,SE_DMA_TX_IRQ_CLR,ts);
        if(rs) wr(s,SE_DMA_RX_IRQ_CLR,rs);
        if(ms) wr(s,SE_GENI_M_IRQ_CLEAR,ms);
        if(((ts|rs)&GENI_DMA_AHB_ERR) || (ms&GENI_M_ERRORS)) { result=GENI_ERR_IO; ++s->diag.errors; break; }
        if(ts&GENI_DMA_DONE) td=1;
        if(rs&GENI_DMA_DONE) rdone=1;
        s->diag.tx_in=tx?rd(s,SE_DMA_TX_LEN_IN):0; s->diag.rx_in=rx?rd(s,SE_DMA_RX_LEN_IN):0;
        s->diag.engine_status=rd(s,SE_GENI_STATUS);
        if(td && rdone && !(s->diag.engine_status&GENI_STATUS_M_ACTIVE)) {
            result=(!tx || s->diag.tx_in==len) && (!rx || s->diag.rx_in==len)?0:GENI_ERR_IO;
            if(result) ++s->diag.errors;
            break;
        }
        if(s->io.now_us(s->io.ctx)-start>=budget) break;
        tick(s,n);
    }
    s->diag.elapsed_us=s->io.now_us(s->io.ctx)-start;
    if(!result) {
        s->inflight=0;
        if(rx) { s->io.inval(s->io.ctx,s->rx,len); for(size_t i=0;i<len;++i) rx[i]=s->rx[i]; }
        return 0;
    }
    if(result==GENI_ERR_TIMEOUT) ++s->diag.timeouts;
    (void)sheng_dma_quiesce(s);
    return result;
}
