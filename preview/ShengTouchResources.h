/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Board lifecycle around the exact target57c1065 callback SMMU planner and clock/pin helpers. */
#ifndef SHENG_TOUCH_RESOURCES_H
#define SHENG_TOUCH_RESOURCES_H
#include "touch/target/TouchBoard.h"
#include "touch/dma-source/SmmuBypass.h"
#include "ShengTouchDma.h"

struct sheng_smmu_owner {
    struct smmu_plan plan;
    uint32_t smr,s2cr,sctlr,cbar,cba2r;
    unsigned count,claimed;
};
static inline int sheng_smmu_claim(struct sheng_smmu_owner *o,const struct smmu_io *io,uint64_t pa,uint64_t bytes)
{
    o->plan=smmu_plan_bypass(io,TB_QUP_SMMU_SID,pa,bytes);
    if(o->plan.error) return 0;
    unsigned bank=o->plan.bank,slot=o->plan.slot;
    o->count=io->rd(io->ctx,0x20)&255U; if(o->count>128) o->count=128;
    o->smr=io->rd(io->ctx,0x800+slot*4); o->s2cr=io->rd(io->ctx,0xc00+slot*4);
    o->sctlr=io->rd(io->ctx,(o->plan.pages+bank)*4096U);
    o->cbar=io->rd(io->ctx,0x1000+bank*4); o->cba2r=io->rd(io->ctx,0x1800+bank*4);
    o->claimed=1; /* Also roll back a partial configuration/readback failure. */
    return smmu_configure_bypass(io,&o->plan,TB_QUP_SMMU_SID)==0;
}
static inline int sheng_smmu_release(struct sheng_smmu_owner *o,const struct smmu_io *io,int idle)
{
    if(!o->claimed) return 1;
    if(!idle) return 0;
    unsigned slot=o->plan.slot,bank=o->plan.bank;
    if(!o->plan.reuse) {
        uint32_t smr=io->rd(io->ctx,0x800+slot*4),s2cr=io->rd(io->ctx,0xc00+slot*4);
        if((smr!=o->smr && smr!=(0x80000000U|TB_QUP_SMMU_SID)) || (s2cr!=o->s2cr && s2cr!=bank)) return 0;
        io->wr(io->ctx,0x800+slot*4,0); /* Remove own valid stream before changing its context. */
        io->wr(io->ctx,0xc00+slot*4,o->s2cr); io->wr(io->ctx,0x800+slot*4,o->smr);
        if(io->rd(io->ctx,0x800+slot*4)!=o->smr || io->rd(io->ctx,0xc00+slot*4)!=o->s2cr) return 0;
    }
    if(!o->plan.bank_ready) {
        unsigned shared=0;
        for(unsigned i=0;i<o->count;++i) {
            uint32_t smr=io->rd(io->ctx,0x800+i*4),s2cr=io->rd(io->ctx,0xc00+i*4);
            if((smr&0x80000000U) && ((s2cr>>16)&3U)==0 && (s2cr&255U)==bank) shared=1;
        }
        /* An arriving client may now share this ready bank. Never disable it. */
        if(!shared) {
            unsigned cb=(o->plan.pages+bank)*4096U;
            uint32_t a=io->rd(io->ctx,cb),b=io->rd(io->ctx,0x1000+bank*4),c=io->rd(io->ctx,0x1800+bank*4);
            if((a!=0 && a!=o->sctlr) || (b!=0x10000U && b!=o->cbar) || (c!=1U && c!=o->cba2r)) return 0;
            io->wr(io->ctx,cb,o->sctlr); io->wr(io->ctx,0x1800+bank*4,o->cba2r); io->wr(io->ctx,0x1000+bank*4,o->cbar);
            if(io->rd(io->ctx,cb)!=o->sctlr || io->rd(io->ctx,0x1800+bank*4)!=o->cba2r || io->rd(io->ctx,0x1000+bank*4)!=o->cbar) return 0;
        }
    }
    o->claimed=0; return 1;
}

enum sheng_touch_region { ShengGcc,ShengTlmm,ShengSe,ShengWrapper };
struct sheng_board_io {
    void *ctx;
    uint32_t (*rd)(void *,enum sheng_touch_region,uint32_t);
    void (*wr)(void *,enum sheng_touch_region,uint32_t,uint32_t);
    uint64_t (*now_us)(void *);
    void (*delay_us)(void *,unsigned);
    void (*service)(void *);
};
struct sheng_board_owner {
    uint32_t votes_added,gpll_added,pins[4],outputs[4];
    unsigned clocks,pin_claimed,inherited_active;
    uint32_t version;
    struct tb_clock_choice choice;
};
static inline int sheng_board_wait(const struct sheng_board_io *io,unsigned pll)
{
    uint64_t start=io->now_us(io->ctx);
    for(unsigned n=0;n<(pll?10000U:2000U);++n) {
        int ready;
        if(pll) ready=(io->rd(io->ctx,ShengGcc,TB_GCC_GPLL0_MODE)&(1U<<31))!=0;
        else {
            uint32_t a=io->rd(io->ctx,ShengGcc,TB_HALT_M_AHB),b=io->rd(io->ctx,ShengGcc,TB_HALT_S_AHB);
            ready=(!(a&TB_CBCR_CLK_OFF)||(a&2U)) && (!(b&TB_CBCR_CLK_OFF)||(b&2U)) &&
                !(io->rd(io->ctx,ShengGcc,TB_HALT_CORE)&TB_CBCR_CLK_OFF) &&
                !(io->rd(io->ctx,ShengGcc,TB_HALT_CORE_2X)&TB_CBCR_CLK_OFF) &&
                !(io->rd(io->ctx,ShengGcc,TB_HALT_S4)&TB_CBCR_CLK_OFF);
        }
        if(ready) return 1;
        if(io->now_us(io->ctx)-start>=(pll?100000U:20000U)) break;
        if(io->service) io->service(io->ctx);
        io->delay_us(io->ctx,10);
    }
    return 0;
}
static inline int sheng_board_claim(struct sheng_board_owner *o,const struct sheng_board_io *io)
{
    uint32_t g=io->rd(io->ctx,ShengGcc,TB_GCC_GPLL0_ENABLE),v=io->rd(io->ctx,ShengGcc,TB_GCC_VOTE_ENABLE);
    o->gpll_added=1U&~g; o->votes_added=TB_VOTE_ALL&~v; o->clocks=1;
    io->wr(io->ctx,ShengGcc,TB_GCC_GPLL0_ENABLE,g|1U);
    if(!sheng_board_wait(io,1)) return 0;
    io->wr(io->ctx,ShengGcc,TB_GCC_VOTE_ENABLE,v|TB_VOTE_ALL);
    if(!sheng_board_wait(io,0)) return 0;
    /* Do not change pinmux or cancel a command inherited from another owner. */
    if(io->rd(io->ctx,ShengSe,0x40)&1U) { o->inherited_active=1; return 0; }
    o->version=io->rd(io->ctx,ShengWrapper,4);
    unsigned os=(o->version>>28)==1 && ((o->version>>16)&0xfffU)==0?2U:1U;
    uint64_t rates[TB_DFS_LEVELS];
    for(unsigned l=0;l<TB_DFS_LEVELS;++l) rates[l]=tb_dfs_level_hz(
        io->rd(io->ctx,ShengGcc,TB_S4_RCG+TB_RCG_PERF_CFG(l)),
        io->rd(io->ctx,ShengGcc,TB_S4_RCG+TB_RCG_PERF_M(l)),
        io->rd(io->ctx,ShengGcc,TB_S4_RCG+TB_RCG_PERF_N(l)));
    if(tb_choose_clock(rates,TB_DFS_LEVELS,os,TB_SPI_MAX_HZ,&o->choice)) return 0;
    static const unsigned pins[4]={TB_GPIO_SPI_MISO,TB_GPIO_SPI_MOSI,TB_GPIO_SPI_CLK,TB_GPIO_SPI_CS};
    for(unsigned p=0;p<4;++p) {
        o->pins[p]=io->rd(io->ctx,ShengTlmm,tb_tlmm_ctl(pins[p]));
        o->outputs[p]=io->rd(io->ctx,ShengTlmm,tb_tlmm_io(pins[p]))&2U;
    }
    o->pin_claimed=1;
    for(unsigned p=0;p<4;++p) io->wr(io->ctx,ShengTlmm,tb_tlmm_ctl(pins[p]),
        (o->pins[p]&~0x3ffU)|tb_pin_cfg(TB_FUNC_QUP1_SE4,TB_DRIVE_6MA));
    return 1;
}
static inline int sheng_board_release(struct sheng_board_owner *o,const struct sheng_board_io *io,int idle)
{
    if(!idle || o->inherited_active) return 0;
    static const unsigned pins[4]={TB_GPIO_SPI_MISO,TB_GPIO_SPI_MOSI,TB_GPIO_SPI_CLK,TB_GPIO_SPI_CS};
    if(o->pin_claimed) {
        for(unsigned p=0;p<4;++p) {
            io->wr(io->ctx,ShengTlmm,tb_tlmm_io(pins[p]),o->outputs[p]);
            io->wr(io->ctx,ShengTlmm,tb_tlmm_ctl(pins[p]),o->pins[p]);
        }
        o->pin_claimed=0;
    }
    if(o->clocks) {
        io->wr(io->ctx,ShengGcc,TB_GCC_VOTE_ENABLE,io->rd(io->ctx,ShengGcc,TB_GCC_VOTE_ENABLE)&~o->votes_added);
        io->wr(io->ctx,ShengGcc,TB_GCC_GPLL0_ENABLE,io->rd(io->ctx,ShengGcc,TB_GCC_GPLL0_ENABLE)&~o->gpll_added);
        o->clocks=0;
    }
    return 1;
}

/* Shared production/model cleanup gate. Never call the page deallocator while
 * the master, mapping ownership or inherited engine state remains uncertain. */
static inline int sheng_dma_release_resources(struct sheng_touch_dma *dma,
    struct sheng_smmu_owner *smmu,const struct smmu_io *smmu_io,
    struct sheng_board_owner *board,const struct sheng_board_io *board_io,
    int (*free_pages)(void *),void *ctx)
{
    if(board->inherited_active || !sheng_dma_restore(dma) || !sheng_smmu_release(smmu,smmu_io,1) ||
       !sheng_board_release(board,board_io,1) || (free_pages && !free_pages(ctx))) {
        dma->diag.retained=1; return 0;
    }
    dma->diag.retained=0; return 1;
}
#endif
