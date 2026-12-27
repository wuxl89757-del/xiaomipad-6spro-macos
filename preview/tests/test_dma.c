/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host MMIO/cache/resource models: no tablet or DMA hardware is accessed. */
#include "../ShengTouchDma.h"
#include "../ShengTouchResources.h"
#include "../ShengTouchTiming.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

_Alignas(4096) static uint8_t bounce[2*SHENG_DMA_HALF];
static uint8_t tx[SHENG_DMA_HALF],rx[SHENG_DMA_HALF];
struct sim {
    uint32_t se[1024]; uint64_t now;
    unsigned mode,no_cancel,no_abort,no_reset,tx_set,rx_set,tx_ops,rx_ops,services;
    char order[32]; unsigned order_n;
};
static void allowed(uint32_t r)
{
    static const uint32_t forbidden[]={0x700,0x780,0x800,0x804,0x80c,0x810,0x814,0x2008};
    for(unsigned i=0;i<sizeof(forbidden)/sizeof(forbidden[0]);++i) assert(r!=forbidden[i]);
    assert(r<4096 && !(r&3));
}
static void event(struct sim *m,char c) { if(m->order_n<sizeof(m->order)) m->order[m->order_n++]=c; }
static void maybe_run(struct sim *m)
{
    if((m->tx_ops&&!m->tx_set)||(m->rx_ops&&!m->rx_set)) return;
    if(m->mode==1) return;
    if(m->mode==2) { m->se[SE_DMA_TX_IRQ_STAT/4]|=GENI_DMA_AHB_ERR; return; }
    size_t n=m->tx_ops?m->se[SE_DMA_TX_LEN/4]:m->se[SE_DMA_RX_LEN/4];
    if(m->rx_ops) for(size_t i=0;i<n;++i) bounce[SHENG_DMA_HALF+i]=(uint8_t)((m->tx_ops?bounce[i]:0)^0x55U);
    if(m->tx_ops) { m->se[SE_DMA_TX_IRQ_STAT/4]|=GENI_DMA_DONE; m->se[SE_DMA_TX_LEN_IN/4]=(uint32_t)n; }
    if(m->rx_ops) { m->se[SE_DMA_RX_IRQ_STAT/4]|=GENI_DMA_DONE; m->se[SE_DMA_RX_LEN_IN/4]=(uint32_t)n; }
    if(m->mode==3) --m->se[SE_DMA_RX_LEN_IN/4];
    if(m->mode!=4) m->se[SE_GENI_STATUS/4]=0;
}
static uint32_t read_se(void *c,uint32_t r) { struct sim *m=c; allowed(r); return m->se[r/4]; }
static void write_se(void *c,uint32_t r,uint32_t v)
{
    struct sim *m=c; allowed(r);
    if(r==SE_GENI_M_IRQ_CLEAR) { m->se[SE_GENI_M_IRQ_STATUS/4]&=~v; return; }
    if(r==SE_GENI_S_IRQ_CLEAR) return;
    if(r==SE_DMA_TX_IRQ_CLR) { m->se[SE_DMA_TX_IRQ_STAT/4]&=~v; return; }
    if(r==SE_DMA_RX_IRQ_CLR) { m->se[SE_DMA_RX_IRQ_STAT/4]&=~v; return; }
    if(r==SE_DMA_TX_IRQ_EN_SET) { m->se[SHENG_DMA_TX_IRQ_EN/4]|=v; return; }
    if(r==SE_DMA_RX_IRQ_EN_SET) { m->se[SHENG_DMA_RX_IRQ_EN/4]|=v; return; }
    if(r==SHENG_DMA_TX_IRQ_EN_CLR) { m->se[SHENG_DMA_TX_IRQ_EN/4]&=~v; return; }
    if(r==SHENG_DMA_RX_IRQ_EN_CLR) { m->se[SHENG_DMA_RX_IRQ_EN/4]&=~v; return; }
    m->se[r/4]=v;
    if(r==SE_GENI_M_CMD0) {
        assert(m->se[SE_IRQ_EN/4]==0); m->tx_set=m->rx_set=0;
        m->tx_ops=((v>>GENI_M_OPCODE_SHIFT)&GENI_M_CMD_TX_ONLY)!=0;
        m->rx_ops=((v>>GENI_M_OPCODE_SHIFT)&GENI_M_CMD_RX_ONLY)!=0;
        m->se[SE_GENI_STATUS/4]=GENI_STATUS_M_ACTIVE;
    }
    if(r==SE_DMA_RX_LEN) { assert(m->se[SE_DMA_RX_PTR_L/4]==0x10010000U && !m->se[SE_DMA_RX_PTR_H/4]); event(m,'R'); m->rx_set=1; maybe_run(m); }
    if(r==SE_DMA_TX_LEN) { assert(m->se[SE_DMA_TX_PTR_L/4]==0x10000000U && !m->se[SE_DMA_TX_PTR_H/4]); event(m,'T'); m->tx_set=1; maybe_run(m); }
    if(r==SE_GENI_M_CMD_CTRL_REG) {
        if((v&GENI_M_CMD_CANCEL)&&!m->no_cancel) { m->se[SE_GENI_M_IRQ_STATUS/4]|=GENI_M_CMD_CANCEL_DONE; m->se[SE_GENI_STATUS/4]=0; }
        if((v&GENI_M_CMD_ABORT)&&!m->no_abort) { m->se[SE_GENI_M_IRQ_STATUS/4]|=GENI_M_CMD_ABORT_DONE; m->se[SE_GENI_STATUS/4]=0; }
    }
    if(!(m->no_reset&1U) && r==SE_DMA_TX_FSM_RST) m->se[SE_DMA_TX_IRQ_STAT/4]|=GENI_DMA_RESET_DONE;
    if(!(m->no_reset&2U) && r==SE_DMA_RX_FSM_RST) m->se[SE_DMA_RX_IRQ_STAT/4]|=GENI_DMA_RESET_DONE;
}
static uint64_t now_us(void *c) { return ((struct sim *)c)->now; }
static void delay_us(void *c,unsigned us) { ((struct sim *)c)->now+=us; }
static void keys(void *c) { ++((struct sim *)c)->services; }
static void clean(void *c,void *p,size_t n) { assert(p==bounce && n<=SHENG_DMA_HALF); event(c,'C'); }
static void prepare(void *c,void *p,size_t n) { assert(p==bounce+SHENG_DMA_HALF && n<=SHENG_DMA_HALF); event(c,'P'); }
static void invalidate(void *c,void *p,size_t n) { assert(p==bounce+SHENG_DMA_HALF && n<=SHENG_DMA_HALF); event(c,'I'); }
static void start(struct sim *m,struct sheng_touch_dma *s)
{
    memset(m,0,sizeof(*m)); memset(s,0,sizeof(*s));
    m->se[GENI_FW_REVISION_RO/4]=GENI_PROTO_SPI<<GENI_FW_PROTO_SHIFT;
    m->se[GENI_IF_DISABLE_RO/4]=GENI_FIFO_IF_DISABLE;
    m->se[SE_HW_PARAM_0/4]=32U<<24;
    m->se[SHENG_DMA_TX_IRQ_EN/4]=0x80; m->se[SHENG_DMA_RX_IRQ_EN/4]=0x40;
    struct sheng_dma_io io={m,read_se,write_se,now_us,delay_us,keys,clean,prepare,invalidate};
    assert(!sheng_dma_init(s,&io,bounce,bounce+SHENG_DMA_HALF,0x10000000U,0x10010000U,0x40010000,19200000U,0,19200000U));
}

static uint32_t smmu_regs[0xd0000/4];
static unsigned smmu_writes,ignore_cbar;
static uint32_t smmu_read(void *c,unsigned r) { (void)c; assert(r<sizeof(smmu_regs)); return smmu_regs[r/4]; }
static void smmu_write(void *c,unsigned r,uint32_t v) { (void)c; assert(r<sizeof(smmu_regs)); ++smmu_writes; if(ignore_cbar && r==0x101c) return; smmu_regs[r/4]=v; }
static void reset_smmu(void)
{
    memset(smmu_regs,0,sizeof(smmu_regs)); smmu_regs[0x20/4]=(1U<<30)|4U;
    smmu_regs[0x24/4]=8; smmu_regs[0x28/4]=0x1222; smmu_writes=0; ignore_cbar=0;
}
struct free_sim { struct sim *mmio; struct sheng_touch_dma *dma; unsigned freed; };
static int free_pages(void *c)
{
    struct free_sim *f=c;
    assert(!f->dma->inflight && !f->dma->uncertain && !(f->mmio->se[SE_GENI_STATUS/4]&1U));
    ++f->freed; return 1;
}
static struct {
    uint32_t gcc[0x60000/4],pin[4][2],active;
    uint64_t now;
    unsigned services;
} board_model;
static uint32_t board_read(void *c,enum sheng_touch_region region,uint32_t r)
{
    (void)c;
    if(region==ShengGcc) { assert(r<sizeof(board_model.gcc)); return board_model.gcc[r/4]; }
    if(region==ShengWrapper) { assert(r==4); return 0x40010000; }
    if(region==ShengSe) { assert(r==SE_GENI_STATUS); return board_model.active; }
    assert(r/TB_GPIO_STRIDE>=44 && r/TB_GPIO_STRIDE<=47 && r%TB_GPIO_STRIDE<=4);
    return board_model.pin[r/TB_GPIO_STRIDE-44][(r%TB_GPIO_STRIDE)/4];
}
static void board_write(void *c,enum sheng_touch_region region,uint32_t r,uint32_t v)
{
    (void)c;
    if(region==ShengGcc) { assert(r==TB_GCC_VOTE_ENABLE || r==TB_GCC_GPLL0_ENABLE); board_model.gcc[r/4]=v; return; }
    assert(region==ShengTlmm && r/TB_GPIO_STRIDE>=44 && r/TB_GPIO_STRIDE<=47 && r%TB_GPIO_STRIDE<=4);
    board_model.pin[r/TB_GPIO_STRIDE-44][(r%TB_GPIO_STRIDE)/4]=v;
}
static uint64_t board_now(void *c) { (void)c; return board_model.now; }
static void board_delay(void *c,unsigned us) { (void)c; board_model.now+=us; }
static void board_keys(void *c) { (void)c; ++board_model.services; }
static void board_reset(void)
{
    memset(&board_model,0,sizeof(board_model));
    board_model.gcc[TB_GCC_GPLL0_MODE/4]=1U<<31;
    board_model.gcc[TB_GCC_GPLL0_ENABLE/4]=0x80;
    board_model.gcc[TB_GCC_VOTE_ENABLE/4]=TB_VOTE_WRAP1_CORE|16U;
    board_model.gcc[TB_HALT_M_AHB/4]=TB_CBCR_CLK_OFF|2U; /* hardware-gated branch is usable */
    for(unsigned p=0;p<4;++p) { board_model.pin[p][0]=0x31d5+p*16; board_model.pin[p][1]=p&1U?2U:0U; }
}
static void expect_timing(uint64_t guard,uint64_t bus,const char *expected)
{
    uint16_t text[96]; char actual[96];
    size_t count=sheng_touch_timing_text(text,sizeof(text)/sizeof(text[0]),guard,bus);
    assert(count<sizeof(actual) && !text[count]);
    for(size_t i=0;i<=count;++i) { assert(text[i]<128); actual[i]=(char)text[i]; }
    assert(!strcmp(actual,expected));
}

int main(void)
{
    /* The visible formatter must not substitute a tiny final peek for the guarded
     * acquisition. A later/failure-page bus duration changes only the bus value. */
    expect_timing(22345,67,"DMA guard 22345 us bus 67 us");
    expect_timing(22345,9,"DMA guard 22345 us bus 9 us");
    expect_timing(67,22345,"DMA guard 67 us bus 22345 us");
    expect_timing(UINT64_MAX,UINT64_MAX,"DMA guard 18446744073709551615 us bus 18446744073709551615 us");
    { uint16_t short_text[4]={0xffff,0xffff,0xffff,0xbeef};
      assert(sheng_touch_timing_text(short_text,3,22345,67)==2 && !short_text[2] && short_text[3]==0xbeef);
      assert(!sheng_touch_timing_text(short_text,0,1,2)); }
    struct sim m; struct sheng_touch_dma s;
    for(unsigned i=0;i<sizeof(tx);++i) tx[i]=(uint8_t)(i*13U);
    start(&m,&s); assert(s.diag.hz==19200000U);
    assert(!sheng_dma_transfer(&s,tx,rx,sizeof(tx)));
    for(unsigned i=0;i<sizeof(rx);++i) assert(rx[i]==(uint8_t)(tx[i]^0x55U));
    assert(m.order_n==5 && !memcmp(m.order,"CPRTI",5));
    assert(s.diag.tx_in==sizeof(tx) && s.diag.rx_in==sizeof(rx) && !s.inflight);
    assert(!sheng_dma_transfer(&s,tx,NULL,64513));
    assert(!sheng_dma_transfer(&s,NULL,rx,8194));
    assert(sheng_dma_transfer(&s,tx,rx,SHENG_DMA_HALF+1U)==GENI_ERR_PARAM);
    assert(sheng_dma_restore(&s));
    assert(m.se[SHENG_DMA_TX_IRQ_EN/4]==0x80 && m.se[SHENG_DMA_RX_IRQ_EN/4]==0x40);
    for(unsigned mode=1;mode<=4;++mode) {
        start(&m,&s); m.mode=mode; memset(rx,0xa5,sizeof(rx));
        int rc=sheng_dma_transfer(&s,tx,rx,100);
        assert(rc==(mode==2||mode==3?GENI_ERR_IO:GENI_ERR_TIMEOUT));
        assert(!s.inflight && !s.uncertain && s.diag.resets==1);
        if(mode==1 || mode==4) assert(m.services>0);
        assert(rx[0]==0xa5 && sheng_dma_restore(&s));
    }
    start(&m,&s); m.mode=1; m.no_cancel=1;
    assert(sheng_dma_transfer(&s,tx,rx,4)==GENI_ERR_TIMEOUT && s.diag.aborts==1 && !s.inflight);
    start(&m,&s); m.mode=1; m.no_cancel=m.no_abort=m.no_reset=1;
    assert(sheng_dma_transfer(&s,tx,rx,4)==GENI_ERR_TIMEOUT && s.uncertain && s.diag.retained);
    { struct free_sim f={&m,&s,0}; struct sheng_board_owner b={0}; struct sheng_smmu_owner o={0};
      assert(!sheng_dma_release_resources(&s,&o,NULL,&b,NULL,free_pages,&f)); assert(!f.freed && s.inflight); }
    /* Missing reset acknowledgement forbids reuse/free even if cancel stopped M. */
    for(unsigned missing=1;missing<=3;++missing) {
        start(&m,&s); m.mode=1; m.no_reset=missing;
        assert(sheng_dma_transfer(&s,tx,rx,4)==GENI_ERR_TIMEOUT && s.uncertain);
        assert(!sheng_dma_restore(&s));
    }
    start(&m,&s);
    { struct free_sim f={&m,&s,0}; struct sheng_board_owner b={0}; struct sheng_smmu_owner o={0};
      assert(sheng_dma_release_resources(&s,&o,NULL,&b,NULL,free_pages,&f) && f.freed==1); }

    struct smmu_io io={NULL,smmu_read,smmu_write}; struct sheng_smmu_owner owner={0};
    reset_smmu(); assert(sheng_smmu_claim(&owner,&io,0x10000000,2*SHENG_DMA_HALF));
    assert(smmu_regs[0x800/4]==(0x80000000U|TB_QUP_SMMU_SID));
    { unsigned n=smmu_writes; assert(!sheng_smmu_release(&owner,&io,0) && n==smmu_writes); }
    assert(sheng_smmu_release(&owner,&io,1)); assert(!smmu_regs[0x800/4] && !smmu_regs[0x101c/4] && !smmu_regs[0x181c/4]);
    reset_smmu(); memset(&owner,0,sizeof(owner)); smmu_regs[0x800/4]=0x80000000U|TB_QUP_SMMU_SID; smmu_regs[0xc00/4]=2;
    assert(!sheng_smmu_claim(&owner,&io,0x10000000,2*SHENG_DMA_HALF) && !smmu_writes);
    reset_smmu(); memset(&owner,0,sizeof(owner)); smmu_regs[0x804/4]=0x800000bbU; smmu_regs[0xc04/4]=7;
    smmu_regs[0x101c/4]=0x10000; smmu_regs[0x181c/4]=1;
    assert(sheng_smmu_claim(&owner,&io,0x10000000,2*SHENG_DMA_HALF));
    assert(sheng_smmu_release(&owner,&io,1) && smmu_regs[0x804/4]==0x800000bbU && smmu_regs[0x101c/4]==0x10000);
    reset_smmu(); memset(&owner,0,sizeof(owner)); ignore_cbar=1;
    assert(!sheng_smmu_claim(&owner,&io,0x10000000,2*SHENG_DMA_HALF));
    ignore_cbar=0; assert(sheng_smmu_release(&owner,&io,1) && !smmu_regs[0x181c/4]);
    reset_smmu(); memset(&owner,0,sizeof(owner)); assert(!sheng_smmu_claim(&owner,&io,1ULL<<40,SHENG_DMA_HALF));
    reset_smmu(); memset(&owner,0,sizeof(owner)); assert(sheng_smmu_claim(&owner,&io,0x10000000,2*SHENG_DMA_HALF));
    smmu_regs[0x804/4]=0x800000bbU; smmu_regs[0xc04/4]=7; /* newly sharing bank */
    assert(sheng_smmu_release(&owner,&io,1) && smmu_regs[0x101c/4]==0x10000U);
    struct sheng_board_io bio={NULL,board_read,board_write,board_now,board_delay,board_keys};
    struct sheng_board_owner b={0}; uint32_t saved_pins[4][2];
    board_reset(); memcpy(saved_pins,board_model.pin,sizeof(saved_pins));
    assert(sheng_board_claim(&b,&bio) && b.choice.actual_hz==19200000U);
    for(unsigned p=0;p<4;++p) assert(board_model.pin[p][0]==((saved_pins[p][0]&~0x3ffU)|tb_pin_cfg(1,2)));
    board_model.gcc[TB_GCC_VOTE_ENABLE/4]|=1U<<28;
    board_model.gcc[TB_GCC_GPLL0_ENABLE/4]|=16U;
    assert(!sheng_board_release(&b,&bio,0));
    assert(sheng_board_release(&b,&bio,1) && !memcmp(saved_pins,board_model.pin,sizeof(saved_pins)));
    assert(board_model.gcc[TB_GCC_VOTE_ENABLE/4]==(TB_VOTE_WRAP1_CORE|16U|(1U<<28)));
    assert(board_model.gcc[TB_GCC_GPLL0_ENABLE/4]==0x90U);
    board_reset(); memset(&b,0,sizeof(b)); board_model.gcc[TB_GCC_GPLL0_MODE/4]=0;
    assert(!sheng_board_claim(&b,&bio) && !b.pin_claimed && board_model.services>0 && board_model.now<=100000U);
    assert(sheng_board_release(&b,&bio,1));
    board_reset(); memset(&b,0,sizeof(b)); board_model.active=1;
    assert(!sheng_board_claim(&b,&bio) && b.inherited_active && !b.pin_claimed);
    assert(!sheng_board_release(&b,&bio,1));
    /* Refuse an inherited active command/protocol mismatch before changing SE config. */
    start(&m,&s); assert(sheng_dma_restore(&s));
    { struct sheng_dma_io callbacks=s.io;
      m.se[SE_GENI_STATUS/4]=1;
      assert(sheng_dma_init(&s,&callbacks,bounce,bounce+SHENG_DMA_HALF,0x10000000U,0x10010000U,0x40010000,19200000U,0,19200000U)==SHENG_DMA_ERR_ACTIVE);
      m.se[SE_GENI_STATUS/4]=0; m.se[GENI_FW_REVISION_RO/4]=0;
      assert(sheng_dma_init(&s,&callbacks,bounce,bounce+SHENG_DMA_HALF,0x10000000U,0x10010000U,0x40010000,19200000U,0,19200000U)==GENI_ERR_PROTO);
    }
    puts("PASS: DMA-only forbidden-register/cache/RX-before-TX/max/length/deadline/AHB/reset/no-free-active, SMMU conflict/shared/rollback and target clock/pin ownership models; no hardware");
    return 0;
}
