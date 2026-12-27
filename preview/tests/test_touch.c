/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "../ShengTouchLogic.h"
#include "../ShengTouchGpio.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct nvt_touch_core core;
static struct nvt_touch_core saved_core;
static uint8_t frame[NVT_THP_FRAME_LEN];
static int16_t matrix[NVT_NODES];
static struct nvt_contact contacts[NVT_SLOTS];

static void assert_unchanged_snapshot(const struct sheng_touch_filter *filter,
                                      const struct sheng_touch_filter *saved_filter,
                                      const struct sheng_touch_report *report,
                                      const struct sheng_touch_report *saved_report)
{
    assert(!memcmp(filter,saved_filter,sizeof(*filter)));
    assert(!memcmp(&core,&saved_core,sizeof(core)));
    assert(!memcmp(report,saved_report,sizeof(*report)));
}

static void make_frame(unsigned counter, unsigned type, unsigned aux)
{
    uint8_t *h = frame + NVT_THP_HEADER_LEN;
    memset(frame, 0, sizeof(frame));
    h[2]=(uint8_t)counter; h[3]=(uint8_t)(counter>>8); h[24]=(uint8_t)type;
    h[4]=0x34; h[5]=0x12; h[12]=0xcb; h[13]=0xed;
    h[8]=0x4e; h[9]=0x54; h[10]=0x50; h[11]=0x31;
    h[16]=0xb1; h[17]=0xab; h[18]=0xaf; h[19]=0xce;
    h[NVT_THP_DATA_TYPE]=(uint8_t)aux;
    for (unsigned i=0; i<NVT_NODES; ++i) {
        frame[NVT_THP_MATRIX_OFFSET+i*2]=0x10;
        frame[NVT_THP_MATRIX_OFFSET+i*2+1]=0x27;
    }
}

/* Test convenience only: production must supply separately acquired peeks. */
static int accept_stable_frame(struct sheng_touch_filter *filter, struct nvt_touch_core *state,
                                const uint8_t *sample, int16_t *values,
                                struct nvt_contact *out, struct sheng_touch_report *report)
{
    uint8_t before[NVT_THP_PEEK_LEN],after[NVT_THP_PEEK_LEN];
    memcpy(before,sample+NVT_THP_HEADER_LEN,sizeof(before));
    memcpy(after,before,sizeof(after));
    return (int)sheng_touch_snapshot(filter,state,before,sample,after,values,out,report).changed;
}

struct model {
    uint32_t reg[4][2], saved[4][2];
    unsigned selected, rising, falling, samples, barriers, paced, service, bits;
    uint8_t tx, rx;
    uint64_t ms;
    int abort;
};
static uint32_t read_reg(void *ctx, unsigned pin, unsigned reg)
{
    struct model *m=ctx;
    if (pin==0 && reg==1 && m->selected) {
        assert(m->reg[2][1]==2); ++m->samples;
        return (m->rx>>(7-((m->samples-1)%8)))&1U;
    }
    return m->reg[pin][reg];
}
static void write_reg(void *ctx, unsigned pin, unsigned reg, uint32_t value)
{
    struct model *m=ctx;
    if (reg==1 && pin==3) m->selected=value==0;
    if (reg==1 && pin==2 && m->selected) {
        if (value==2) { assert(m->reg[2][1]==0); ++m->rising;
            m->tx=(uint8_t)((m->tx<<1)|((m->reg[1][1]>>1)&1U)); ++m->bits; }
        else if (m->reg[2][1]==2) ++m->falling;
    }
    m->reg[pin][reg]=value;
}
static void barrier(void *ctx) { ++((struct model *)ctx)->barriers; }
static void half(void *ctx) { ++((struct model *)ctx)->paced; }
static void delay_us(void *ctx, unsigned us) { (void)ctx; (void)us; }
static uint64_t millis(void *ctx) { struct model *m=ctx; if(m->abort) m->ms+=10; return m->ms; }
static void service(void *ctx) { ++((struct model *)ctx)->service; }

int main(void)
{
    assert(TB_TLMM_BASE==0x0f100000ULL && TB_GPIO_SPI_MISO==44 && TB_GPIO_SPI_MOSI==45);
    assert(TB_GPIO_SPI_CLK==46 && TB_GPIO_SPI_CS==47 && TB_GPIO_IRQ==25);
    assert(TB_SPI_MODE==0 && TB_SPI_MAX_HZ==19200000U && SHENG_TOUCH_SPI_HZ<=TB_SPI_MAX_HZ);
    struct sheng_touch_filter filter={0}; struct sheng_touch_report report={0};
    struct nvt_contact c={.x=0,.y=0};
    /* Baseline (-1), startup-held fingers, and multi-touch cannot press a menu. */
    assert(!sheng_touch_result(&filter,-1,&c,&report));
    assert(!sheng_touch_result(&filter,1,&c,&report));
    assert(!sheng_touch_result(&filter,0,&c,&report));
    assert(sheng_touch_result(&filter,1,&c,&report) && report.down);
    assert(report.x==0 && report.y==20319);
    assert(!sheng_touch_result(&filter,1,&c,&report));
    assert(sheng_touch_result(&filter,0,&c,&report) && !report.down);
    c.x=30479; c.y=20319;
    assert(sheng_touch_result(&filter,1,&c,&report) && report.x==30479 && report.y==0);
    assert(sheng_touch_result(&filter,2,&c,&report) && !report.down);
    assert(!sheng_touch_result(&filter,1,&c,&report));
    /* Every corner follows target landscape, never Android's portrait axis swap. */
    for (unsigned i=0; i<4; ++i) {
        uint32_t x,y; int rawx=(i&1)?30479:0, rawy=(i&2)?20319:0;
        assert(sheng_touch_coordinates(rawx,rawy,3048,2032,&x,&y));
        assert(x==((i&1)?3047U:0U)); assert(y==((i&2)?0U:2031U));
    }
    { uint32_t x,y; assert(!sheng_touch_coordinates(-1,0,3048,2032,&x,&y)); }
    /* Baseline frame, duplicate, invalid marker, auxiliary/unknown types and bad matrices cannot activate. */
    memset(&filter,0,sizeof(filter)); nvt_touch_reset(&core);
    /* Regression: individually valid headers and an in-range matrix do not make
     * a stable snapshot when a source-defined identity field changes during read. */
    { uint8_t before[NVT_THP_PEEK_LEN],after[NVT_THP_PEEK_LEN];
      struct sheng_touch_filter saved_filter=filter;
      struct sheng_touch_report saved_report=report;
      int16_t saved_matrix[NVT_NODES]; struct nvt_contact saved_contacts[NVT_SLOTS];
      memcpy(&saved_core,&core,sizeof(core));
      memcpy(saved_matrix,matrix,sizeof(matrix)); memcpy(saved_contacts,contacts,sizeof(contacts));
      for(unsigned change=0;change<7;++change) {
        make_frame(40,2,0); memcpy(before,frame+NVT_THP_HEADER_LEN,sizeof(before));
        memcpy(after,before,sizeof(after));
        if(change==0) ++after[2];
        if(change==1) ++before[2];
        if(change==2) after[24]=4;
        if(change==3) after[NVT_THP_DATA_TYPE]=1;
        if(change==4) { after[4]^=1; after[12]^=1; }
        if(change==5) { after[8]^=1; after[16]^=1; }
        if(change==6) ++frame[NVT_THP_HEADER_LEN+2];
        assert(nvt_peek_valid(before) && nvt_frame_header_valid(frame) && nvt_peek_valid(after));
        struct sheng_touch_snapshot_result result=sheng_touch_snapshot(&filter,&core,before,frame,after,matrix,contacts,&report);
        assert(result.unstable && !result.accepted && !result.changed);
        assert_unchanged_snapshot(&filter,&saved_filter,&report,&saved_report);
        assert(!memcmp(matrix,saved_matrix,sizeof(matrix)) && !memcmp(contacts,saved_contacts,sizeof(contacts)));
      }
      for(unsigned invalid=0;invalid<3;++invalid) {
        make_frame(40,2,0); memcpy(before,frame+NVT_THP_HEADER_LEN,sizeof(before));
        memcpy(after,before,sizeof(after));
        if(invalid==0) before[17]^=1;
        if(invalid==1) frame[NVT_THP_HEADER_LEN+17]^=1;
        if(invalid==2) after[17]^=1;
        struct sheng_touch_snapshot_result result=sheng_touch_snapshot(&filter,&core,before,frame,after,matrix,contacts,&report);
        assert(!result.unstable && !result.accepted && !result.changed);
        assert_unchanged_snapshot(&filter,&saved_filter,&report,&saved_report);
        assert(!memcmp(matrix,saved_matrix,sizeof(matrix)) && !memcmp(contacts,saved_contacts,sizeof(contacts)));
      }
    }
    make_frame(65535,2,0);
    assert(accept_stable_frame(&filter,&core,frame,matrix,contacts,&report)==0);
    assert(core.have_reference);
    { uint8_t before[NVT_THP_PEEK_LEN],after[NVT_THP_PEEK_LEN];
      struct sheng_touch_filter saved_filter=filter;
      struct sheng_touch_report saved_report=report;
      memcpy(before,frame+NVT_THP_HEADER_LEN,sizeof(before)); memcpy(after,before,sizeof(after));
      memcpy(&saved_core,&core,sizeof(core));
      struct sheng_touch_snapshot_result result=sheng_touch_snapshot(&filter,&core,before,frame,after,matrix,contacts,&report);
      assert(!result.accepted && !result.changed && !result.unstable);
      assert_unchanged_snapshot(&filter,&saved_filter,&report,&saved_report);
    }
    assert(!sheng_touch_new_header(&filter,frame+NVT_THP_HEADER_LEN));
    make_frame(0,4,0); assert(sheng_touch_new_header(&filter,frame+NVT_THP_HEADER_LEN));
    assert(!accept_stable_frame(&filter,&core,frame,matrix,contacts,&report)); assert(filter.idle_seen);
    make_frame(1,4,0);
    for (unsigned row=19;row<=21;++row) for(unsigned col=29;col<=31;++col) {
        unsigned at=NVT_THP_MATRIX_OFFSET+(row*NVT_COLUMNS+col)*2;
        unsigned value=(row==20 && col==30)?10800U:10400U;
        frame[at]=(uint8_t)value; frame[at+1]=(uint8_t)(value>>8);
    }
    assert(accept_stable_frame(&filter,&core,frame,matrix,contacts,&report) && report.down);
    assert(!accept_stable_frame(&filter,&core,frame,matrix,contacts,&report)); /* same press cannot repeat */
    make_frame(2,4,0);
    assert(accept_stable_frame(&filter,&core,frame,matrix,contacts,&report) && !report.down);
    make_frame(1,4,NVT_DATA_TYPE_AUX); assert(!sheng_touch_new_header(&filter,frame+NVT_THP_HEADER_LEN));
    assert(!accept_stable_frame(&filter,&core,frame,matrix,contacts,&report));
    make_frame(2,3,0); assert(!sheng_touch_new_header(&filter,frame+NVT_THP_HEADER_LEN));
    make_frame(3,4,0); frame[NVT_THP_HEADER_LEN+17]^=1;
    assert(!accept_stable_frame(&filter,&core,frame,matrix,contacts,&report));
    make_frame(4,4,0); frame[NVT_THP_MATRIX_OFFSET+1]=0xff;
    assert(!accept_stable_frame(&filter,&core,frame,matrix,contacts,&report));
    /* Touch uses the renderer's hit-test/resolve helpers and keys stay usable. */
    { struct sheng_preview_state s; struct picker_layout l;
      sheng_preview_init(&s); assert(picker_compute_layout(3048,2032,2,0,&l));
      assert(sheng_preview_tap(&s,3048,2032,l.slots[1].x+20,l.slots[1].y+20));
      assert(s.selected==1 && s.acknowledged==SHENG_PREVIEW_NO_ACK);
      assert(sheng_preview_tap(&s,3048,2032,l.slots[1].x+20,l.slots[1].y+20)); assert(s.acknowledged==1);
      assert(sheng_preview_step(&s,SHENG_PREVIEW_NEXT)); assert(s.selected==2);
      assert(sheng_preview_step(&s,SHENG_PREVIEW_ACTIVATE)); assert(s.lang==0);
      assert(!sheng_preview_tap(&s,3048,2032,0,0)); }
    /* Mode-0 model: one CS interval, MSB first, sample high, eight edge pairs per byte. */
    { struct model m={0}; struct sheng_touch_gpio spi={0}; uint8_t tx=0xa6,rx=0;
      for(unsigned p=0;p<4;++p) { m.reg[p][0]=0x3d5U+p*16U; m.reg[p][1]=p&1U?2:0; }
      memcpy(m.saved,m.reg,sizeof(m.saved)); m.rx=0x69;
      spi.io=(struct sheng_touch_gpio_io){&m,read_reg,write_reg,barrier,half,delay_us,millis,service};
      sheng_gpio_claim(&spi); assert(spi.claimed);
      for(unsigned p=0;p<4;++p) assert((m.reg[p][0]&~0x23cU)==(m.saved[p][0]&~0x23cU));
      assert(!sheng_gpio_xfer(&spi,&tx,&rx,1)); assert(rx==0x69 && m.tx==tx);
      assert(m.rising==8 && m.falling==8 && m.samples==8 && !m.selected);
      assert(m.paced>=16 && m.barriers>=16);
      { static uint8_t big[NVT_TRANSFER_LEN+1], input[NVT_READ_MAX+2];
        unsigned rises=m.rising,samples=m.samples;
        assert(!sheng_gpio_xfer(&spi,big,NULL,sizeof(big)));
        assert(m.rising-rises==8U*sizeof(big) && m.samples==samples);
        assert(!sheng_gpio_xfer(&spi,big,input,sizeof(input)));
        assert(m.samples-samples==8U*sizeof(input) && input[0]==0x69 && input[sizeof(input)-1]==0x69);
        assert(m.service>0); }
      assert(sheng_gpio_xfer(&spi,&tx,NULL,NVT_TRANSFER_LEN+2)==NVT_ERR_PARAM);
      assert(sheng_gpio_xfer(&spi,&tx,&rx,NVT_READ_MAX+3)==NVT_ERR_PARAM);
      m.abort=1; m.ms=0; assert(sheng_gpio_xfer(&spi,&tx,NULL,1)==0);
      m.ms=SHENG_TOUCH_XFER_TIMEOUT_MS+1; /* deadline is relative, force many-byte timeout */
      { static uint8_t big[NVT_TRANSFER_LEN+1]; assert(sheng_gpio_xfer(&spi,big,NULL,sizeof(big))==NVT_ERR_TIMEOUT); }
      assert(!m.selected && m.reg[2][1]==0);
      sheng_gpio_restore(&spi); assert(!spi.claimed);
      assert(!memcmp(m.reg,m.saved,sizeof(m.saved))); }
    puts("PASS: touch filtering, baseline, guarded snapshots, freshness, corners, key parity, GPIO mode0/CS/RX/bounds/restoration (model only)");
    return 0;
}
