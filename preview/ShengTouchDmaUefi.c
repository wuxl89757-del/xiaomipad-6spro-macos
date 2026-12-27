/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* UEFI board/resource adaptation of target57c1065 TouchProbe.cpp, TouchBoard.h and SmmuBypass.h.
 * No IOKit, GIC registration, panel reset, IRQ pin or power-management command. */
#include "Internal.h"
#include "ShengTouchDmaUefi.h"
#include "ShengTouchResources.h"
#include <Library/CacheMaintenanceLib.h>
#include <Library/IoLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>

STATIC struct sheng_touch_dma mDma;
STATIC struct sheng_board_owner mBoard;
STATIC struct sheng_smmu_owner mSmmu;
STATIC SHENG_TOUCH_SERVICE mKeyService;
STATIC EFI_PHYSICAL_ADDRESS mBounce;
STATIC BOOLEAN mPages, mTried;
#define BOUNCE_PAGES ((2U*SHENG_DMA_HALF)/EFI_PAGE_SIZE)

STATIC VOID Barrier(VOID) { __asm__ __volatile__("dsb sy" ::: "memory"); }
STATIC uint64_t TimeUs(void *Ctx) { (VOID)Ctx; return GetTimeInNanoSecond(GetPerformanceCounter())/1000U; }
STATIC void DelayUs(void *Ctx,unsigned Us) { (VOID)Ctx; gBS->Stall(Us); }
STATIC void Keys(void *Ctx) { (VOID)Ctx; if(mKeyService!=NULL) mKeyService(); }
STATIC uint32_t SeRead(void *Ctx,uint32_t Reg) { (VOID)Ctx; return MmioRead32((UINTN)TB_SE_BASE+Reg); }
STATIC void SeWrite(void *Ctx,uint32_t Reg,uint32_t Value) { (VOID)Ctx; MmioWrite32((UINTN)TB_SE_BASE+Reg,Value); Barrier(); }
STATIC uint32_t SmmuRead(void *Ctx,unsigned Reg) { (VOID)Ctx; return MmioRead32((UINTN)TB_APPS_SMMU_BASE+Reg); }
STATIC void SmmuWrite(void *Ctx,unsigned Reg,uint32_t Value) { (VOID)Ctx; MmioWrite32((UINTN)TB_APPS_SMMU_BASE+Reg,Value); Barrier(); }
STATIC uint32_t BoardRead(void *Ctx,enum sheng_touch_region Region,uint32_t Reg)
{
    STATIC CONST UINTN Base[]={TB_GCC_BASE,TB_TLMM_BASE,TB_SE_BASE,TB_QUP_WRAPPER_BASE};
    (VOID)Ctx; return MmioRead32(Base[Region]+Reg);
}
STATIC void BoardWrite(void *Ctx,enum sheng_touch_region Region,uint32_t Reg,uint32_t Value)
{
    STATIC CONST UINTN Base[]={TB_GCC_BASE,TB_TLMM_BASE,TB_SE_BASE,TB_QUP_WRAPPER_BASE};
    (VOID)Ctx; MmioWrite32(Base[Region]+Reg,Value); Barrier();
}
STATIC void Clean(void *Ctx,void *Address,size_t Bytes) { (VOID)Ctx; WriteBackDataCacheRange(Address,Bytes); Barrier(); }
STATIC void CleanInval(void *Ctx,void *Address,size_t Bytes) { (VOID)Ctx; WriteBackInvalidateDataCacheRange(Address,Bytes); Barrier(); }
STATIC void Inval(void *Ctx,void *Address,size_t Bytes) { (VOID)Ctx; InvalidateDataCacheRange(Address,Bytes); Barrier(); }
STATIC CONST struct sheng_board_io mBoardIo={NULL,BoardRead,BoardWrite,TimeUs,DelayUs,Keys};
STATIC CONST struct smmu_io mSmmuIo={NULL,SmmuRead,SmmuWrite};
STATIC CONST struct sheng_dma_io mSeIo={NULL,SeRead,SeWrite,TimeUs,DelayUs,Keys,Clean,CleanInval,Inval};

STATIC int FreeBounce(void *Ctx)
{
    (VOID)Ctx;
    if(mPages) {
        EFI_STATUS Status=gBS->FreePages(mBounce,BOUNCE_PAGES);
        if(EFI_ERROR(Status)) return 0;
        mPages=FALSE;
    }
    return 1;
}
BOOLEAN ShengTouchDmaStop(VOID)
{
    /* The bounce region is separate from the protocol/core pool. An uncertain
     * master retains these pages AND its clocks/pins/SMMU mapping for the session. */
    return sheng_dma_release_resources(&mDma,&mSmmu,&mSmmuIo,&mBoard,&mBoardIo,FreeBounce,NULL)!=0;
}

int ShengTouchDmaStart(SHENG_TOUCH_SERVICE Service)
{
    if(mTried) return GENI_ERR_PARAM;
    mTried=TRUE; mKeyService=Service; mDma.diag.phase=1;
    /* These GCC pages must have been mapped NS_DEVICE by the audited staging profile. */
    if(!sheng_board_claim(&mBoard,&mBoardIo)) { (VOID)ShengTouchDmaStop(); return GENI_ERR_TIMEOUT; }
    mDma.diag.phase=2;
    mBounce=0xffffffffULL;
    EFI_STATUS Status=gBS->AllocatePages(AllocateMaxAddress,EfiBootServicesData,BOUNCE_PAGES,&mBounce);
    if(EFI_ERROR(Status)) { (VOID)ShengTouchDmaStop(); return -12; }
    mPages=TRUE;
    /* Firmware page allocation supplies the physical extent; this identity-mapped
     * CPU pointer is derived from that allocation, never a pool-pointer DMA cast. */
    uint8_t *Tx=(uint8_t *)(UINTN)mBounce,*Rx=Tx+SHENG_DMA_HALF;
    ZeroMem(Tx,2U*SHENG_DMA_HALF); CleanInval(NULL,Tx,2U*SHENG_DMA_HALF);
    mDma.diag.phase=3;
    if(!sheng_smmu_claim(&mSmmu,&mSmmuIo,mBounce,2U*SHENG_DMA_HALF)) {
        (VOID)ShengTouchDmaStop(); return GENI_ERR_IO;
    }
    int Rc=sheng_dma_init(&mDma,&mSeIo,Tx,Rx,mBounce,mBounce+SHENG_DMA_HALF,mBoard.version,
        (uint32_t)mBoard.choice.sclk_hz,mBoard.choice.level,TB_SPI_MAX_HZ);
    if(Rc==SHENG_DMA_ERR_ACTIVE) mBoard.inherited_active=1;
    if(Rc) (VOID)ShengTouchDmaStop();
    return Rc;
}

int ShengTouchDmaTransfer(const uint8_t *Tx,uint8_t *Rx,size_t Len)
{ return sheng_dma_transfer(&mDma,Tx,Rx,Len); }
CONST struct sheng_dma_diag *ShengTouchDmaDiagnostics(VOID) { return &mDma.diag; }
