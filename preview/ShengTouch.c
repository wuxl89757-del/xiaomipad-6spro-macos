/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* sheng NT36532E THP adapter: software reset only, bounded GENI SE-DMA mode-0 SPI.
 * All work is driven by the resident TPL_APPLICATION loop, never an event notify. */
#include "Internal.h"
#include "ShengTouch.h"
#include "ShengTouchDmaUefi.h"
#include "ShengTouchLogic.h"
#include "ShengTouchTiming.h"
#include "generated/ShengTouchFirmware.h"
#include <Library/MemoryAllocationLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>

STATIC_ASSERT(NVT_TRANSFER_LEN+8 == 64520, "Do not shrink upstream TX buffer");
STATIC_ASSERT(NVT_READ_MAX+2 == 8194 && NVT_THP_FRAME_LEN == 5417, "NT36532E protocol sizes changed");

enum touch_stage { TouchNew, TouchIdentify, TouchFirmware, TouchScan, TouchBaseline, TouchReady, TouchFailed };
/* All large buffers live in one Boot Services pool, including the core's 345600-byte startup matrix. */
struct touch_context {
    struct nvt_bus bus;
    struct nvt_chip chip;
    struct nvt_fw firmware;
    struct nvt_fw_info info;
    struct nvt_touch_core core;
    struct sheng_touch_filter filter;
    struct nvt_contact contacts[NVT_SLOTS];
    uint8_t tx[NVT_TRANSFER_LEN+8], rx[NVT_READ_MAX+2], frame[NVT_THP_FRAME_LEN];
    uint8_t peek[NVT_THP_PEEK_LEN], peek_after[NVT_THP_PEEK_LEN];
    int16_t matrix[NVT_NODES];
};

STATIC struct touch_context *mTouch;
STATIC enum touch_stage mStage;
STATIC SHENG_TOUCH_SERVICE mService;
STATIC BOOLEAN mBusy, mChanged;
STATIC EFI_ABSOLUTE_POINTER_STATE mState;
STATIC EFI_ABSOLUTE_POINTER_MODE mMode = { .AbsoluteMaxX=30479, .AbsoluteMaxY=20319 };
STATIC EFI_ABSOLUTE_POINTER_PROTOCOL mPointer;
STATIC CHAR16 mStatus[96] = L"DMA touch pending; keys active";
STATIC UINT64 mStartMs, mStageMs, mLastFreshMs, mWindowMs;
STATIC UINT64 mFrameUs;
STATIC UINT32 mWindowFrames, mFps, mBusErrors, mInvalid, mUnstable;
STATIC UINT32 mInitMs;
STATIC INT32 mFailure;
STATIC UINT32 mFailedStage, mDownloadStage, mAccepted;
STATIC SHENG_TOUCH_DIAGNOSTICS mDiagnostics;

STATIC UINT64 NowMs(VOID) { return GetTimeInNanoSecond(GetPerformanceCounter())/1000000U; }
STATIC UINT64 NowUs(VOID) { return GetTimeInNanoSecond(GetPerformanceCounter())/1000U; }

STATIC VOID ServiceKeys(VOID) { if (mService!=NULL) mService(); }
STATIC VOID SetStage(enum touch_stage Stage) { mStage=Stage; mStageMs=NowMs(); }

STATIC int BusTransfer(void *Ctx,const uint8_t *Tx,uint8_t *Rx,size_t Len)
{
    (VOID)Ctx;
    if ((mStage!=TouchReady && NowMs()-mStartMs>60000U))
        return NVT_ERR_TIMEOUT;
    if (!Tx || !Len || Len>NVT_TRANSFER_LEN+1U || (Rx && Len>NVT_READ_MAX+2U)) return NVT_ERR_PARAM;
    return ShengTouchDmaTransfer(Tx,Rx,Len);
}
STATIC void BusDelay(void *Ctx,unsigned Ms)
{
    (VOID)Ctx;
    /* The imported protocol's longest delay is bounded, but drain keys each ms. */
    for(unsigned i=0;i<Ms;++i) { ServiceKeys(); gBS->Stall(1000); }
}

STATIC VOID Publish(CONST struct sheng_touch_report *Report)
{
    mState.CurrentX=Report->x; mState.CurrentY=Report->y; mState.CurrentZ=0;
    mState.ActiveButtons=Report->down?EFI_ABSP_TouchActive:0;
    mChanged=TRUE;
    if (mPointer.WaitForInput!=NULL) gBS->SignalEvent(mPointer.WaitForInput);
}

VOID ShengTouchRelease(VOID)
{
    (VOID)ShengTouchDmaStop();
    mState.ActiveButtons=0; mChanged=FALSE;
    if (mPointer.WaitForInput!=NULL) { gBS->CloseEvent(mPointer.WaitForInput); mPointer.WaitForInput=NULL; }
    if (mTouch!=NULL) { FreePool(mTouch); mTouch=NULL; }
}

STATIC VOID Fail(INT32 Rc)
{
    mFailure=Rc;
    /* Capture stage/download diagnostics before freeing the large buffers. */
    mFailedStage=(UINT32)mStage;
    mDownloadStage=mTouch!=NULL?mTouch->chip.dl_stage:0;
    if (mTouch!=NULL) {
        mDiagnostics.baseline=mTouch->core.startup_count; mDiagnostics.have_reference=mTouch->core.have_reference;
        mDiagnostics.idle=mTouch->filter.idle_seen;
    }
    ShengTouchRelease(); SetStage(TouchFailed);
    UnicodeSPrint(mStatus,sizeof(mStatus),L"DMA failed %u/%u (%d); keys",mFailedStage,mDownloadStage,mFailure);
}

VOID ShengTouchUnavailable(VOID) { Fail(-12); }

STATIC EFI_STATUS EFIAPI GetState(EFI_ABSOLUTE_POINTER_PROTOCOL *This,EFI_ABSOLUTE_POINTER_STATE *State)
{
    (VOID)This;
    if (State==NULL) return EFI_INVALID_PARAMETER;
    if (!mChanged) return EFI_NOT_READY;
    *State=mState; mChanged=FALSE;
    if (mPointer.WaitForInput!=NULL) (VOID)gBS->CheckEvent(mPointer.WaitForInput);
    return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI Reset(EFI_ABSOLUTE_POINTER_PROTOCOL *This,BOOLEAN Extended)
{
    (VOID)This; (VOID)Extended;
    /* Protocol reset only clears pending input. No SPI or hardware reset in GetState/Reset. */
    mChanged=FALSE;
    if (mPointer.WaitForInput!=NULL) (VOID)gBS->CheckEvent(mPointer.WaitForInput);
    return mStage==TouchReady?EFI_SUCCESS:EFI_NOT_READY;
}

EFI_ABSOLUTE_POINTER_PROTOCOL *ShengTouchPointer(VOID)
{ return mStage==TouchReady?&mPointer:NULL; }
CONST CHAR16 *ShengTouchStatus(VOID) { return mStatus; }
CONST SHENG_TOUCH_DIAGNOSTICS *ShengTouchDiagnostics(VOID) { return &mDiagnostics; }
STATIC VOID UpdateDiagnostics(VOID)
{
    CONST struct sheng_dma_diag *D=ShengTouchDmaDiagnostics();
    mDiagnostics.stage=(UINT32)mStage; mDiagnostics.failed_stage=mFailedStage; mDiagnostics.result=mFailure;
    mDiagnostics.accepted=mAccepted; mDiagnostics.unstable=mUnstable; mDiagnostics.invalid=mInvalid;
    mDiagnostics.frame_us=(UINT32)mFrameUs; mDiagnostics.init_ms=mInitMs;
    if(mTouch!=NULL) {
        mDiagnostics.baseline=mTouch->core.startup_count; mDiagnostics.have_reference=mTouch->core.have_reference;
        mDiagnostics.idle=mTouch->filter.idle_seen;
    }
    /* Rotate compact RAM-only diagnostic pages; the compositor updates only this band. */
    switch ((UINT32)(NowMs()/2000U)%5U) {
    case 0:
        UnicodeSPrint(mStatus,sizeof(mStatus),L"DMA S%u D%u E%d P%u R%u",mStage==TouchFailed?mFailedStage:(UINT32)mStage,mDownloadStage,mFailure,D->phase,D->retained); break;
    case 1:
        UnicodeSPrint(mStatus,sizeof(mStatus),L"DMA %u Hz %u/%u/%u",D->hz,D->length,D->tx_in,D->rx_in); break;
    case 2:
        UnicodeSPrint(mStatus,sizeof(mStatus),L"DMA A%u U%u B%u base%u H%u I%u",mAccepted,mUnstable,mInvalid,mDiagnostics.baseline,mDiagnostics.have_reference,mDiagnostics.idle); break;
    case 3:
        UnicodeSPrint(mStatus,sizeof(mStatus),L"DMA T%u E%u C%u X%u %u fps",D->transfers,D->errors+D->timeouts,D->cancels,D->aborts,mFps); break;
    default:
        sheng_touch_timing_text(mStatus,ARRAY_SIZE(mStatus),mFrameUs,D->elapsed_us); break;
    }
}

VOID ShengTouchStep(SHENG_TOUCH_SERVICE Service)
{
    int Rc=0;
    struct sheng_touch_report Report;
    if (mBusy) return;
    if (mStage==TouchFailed) { UpdateDiagnostics(); return; }
    mBusy=TRUE; mService=Service;
    if (mStage==TouchNew) {
        mStartMs=NowMs();
        mTouch=AllocateZeroPool(sizeof(*mTouch));
        if (mTouch==NULL) { Fail(-12); goto Done; }
        mTouch->bus=(struct nvt_bus){mTouch,BusTransfer,BusDelay};
        mTouch->chip.bus=&mTouch->bus; mTouch->chip.scratch=mTouch->tx; mTouch->chip.rxbuf=mTouch->rx;
        /* Source default reset retry count stays 10; there is no GPIO controller reset. */
        Rc=nvt_fw_parse(&mTouch->firmware,mShengTouchFirmware,SHENG_TOUCH_FIRMWARE_SIZE);
        if (Rc) { Fail(Rc); goto Done; }
        Rc=ShengTouchDmaStart(ServiceKeys);
        if (Rc) { Fail(Rc); goto Done; }
        SetStage(TouchIdentify);
        StrCpyS(mStatus,ARRAY_SIZE(mStatus),L"Touch identify; keys active");
    } else if (mStage==TouchIdentify) {
        Rc=nvt_identify(&mTouch->chip);
        if (Rc) { Fail(Rc); goto Done; }
        /* Refuse a different controller/map rather than retargeting the donor protocol. */
        if (!mTouch->chip.cascade || mTouch->chip.map->event_buf!=0x11c400U) { Fail(NVT_ERR_CHIP); goto Done; }
        SetStage(TouchFirmware);
        StrCpyS(mStatus,ARRAY_SIZE(mStatus),L"Touch firmware; keys active");
    } else if (mStage==TouchFirmware) {
        Rc=nvt_download_firmware(&mTouch->chip,&mTouch->firmware);
        if (Rc) { Fail(Rc); goto Done; }
        SetStage(TouchScan);
        StrCpyS(mStatus,ARRAY_SIZE(mStatus),L"Touch scan start; keys active");
    } else if (mStage==TouchScan) {
        Rc=nvt_start_scanning(&mTouch->chip,&mTouch->info);
        /* Firmware info must be consistent; an unknown block is not a successful initialization. */
        if (Rc || mTouch->info.defaulted || !mTouch->info.fw_ver || mTouch->info.x_num!=60 || mTouch->info.y_num!=40) {
            Fail(Rc?Rc:NVT_ERR_FW); goto Done;
        }
        nvt_touch_reset(&mTouch->core);
        mLastFreshMs=NowMs(); SetStage(TouchBaseline);
        StrCpyS(mStatus,ARRAY_SIZE(mStatus),L"Touch baseline: hands off; keys active");
    } else {
        UINT64 Start=NowUs();
        BOOLEAN ReadFull=FALSE;
        ++mDiagnostics.peeks;
        Rc=nvt_peek_frame_header(&mTouch->chip,mTouch->peek);
        if (!Rc && sheng_touch_new_header(&mTouch->filter,mTouch->peek)) {
            ReadFull=TRUE; ++mDiagnostics.full_reads;
            Rc=nvt_read_frame(&mTouch->chip,mTouch->frame);
            if (!Rc) Rc=nvt_peek_frame_header(&mTouch->chip,mTouch->peek_after);
            if (!Rc) {
                struct sheng_touch_snapshot_result Result=sheng_touch_snapshot(&mTouch->filter,&mTouch->core,
                    mTouch->peek,mTouch->frame,mTouch->peek_after,mTouch->matrix,mTouch->contacts,&Report);
                if (Result.accepted) {
                    mLastFreshMs=NowMs(); ++mWindowFrames; ++mAccepted;
                    if(nvt_frame_type(mTouch->frame)==2) ++mDiagnostics.type2; else ++mDiagnostics.type4;
                } else if (Result.unstable) ++mUnstable;
                else ++mInvalid;
                if (mStage==TouchReady && Result.changed) Publish(&Report);
            }
        } else if (!Rc) {
            if(!nvt_peek_valid(mTouch->peek)) ++mInvalid;
            else if(mTouch->filter.counter_seen && mTouch->filter.counter==nvt_peek_counter(mTouch->peek)) ++mDiagnostics.duplicates;
            else if(nvt_peek_data_type(mTouch->peek)==NVT_DATA_TYPE_AUX) ++mDiagnostics.auxiliary;
            else ++mDiagnostics.other_type;
        }
        if (ReadFull) mFrameUs=NowUs()-Start;
        if (Rc) { ++mBusErrors; ++mDiagnostics.bus_failures; } else mBusErrors=0;
        if (mBusErrors>=5) { Fail(Rc); goto Done; }
        if (mStage==TouchBaseline && mTouch->core.have_reference && mTouch->filter.idle_seen) {
            mPointer.Reset=Reset; mPointer.GetState=GetState; mPointer.Mode=&mMode;
            EFI_STATUS Status=gBS->CreateEvent(0,TPL_APPLICATION,NULL,NULL,&mPointer.WaitForInput);
            if (EFI_ERROR(Status)) { Fail(-12); goto Done; }
            mInitMs=(UINT32)(NowMs()-mStartMs);
            mWindowMs=NowMs(); mWindowFrames=0; SetStage(TouchReady);
            StrCpyS(mStatus,ARRAY_SIZE(mStatus),L"Touch ready; keys active");
        } else if (mStage==TouchBaseline && NowMs()-mStageMs>15000U) {
            Fail(NVT_ERR_TIMEOUT); goto Done;
        }
        if (mStage==TouchReady) {
            UINT64 Now=NowMs();
            if (Now-mLastFreshMs>500U && mTouch->filter.last.down) {
                /* A stale stream only releases/cancels; it never synthesizes a press. */
                mTouch->filter.last.down=0; mTouch->filter.idle_seen=0; Publish(&mTouch->filter.last);
            }
            if (Now-mLastFreshMs>3000U) { Fail(NVT_ERR_TIMEOUT); goto Done; }
            if (Now-mWindowMs>=1000U) {
                mFps=(UINT32)((UINT64)mWindowFrames*1000U/(Now-mWindowMs));
                mWindowFrames=0; mWindowMs=Now;
                UnicodeSPrint(mStatus,sizeof(mStatus),L"Touch %u ms %u fps %u ms %u bad %u unstable",mInitMs,mFps,(UINT32)(mFrameUs/1000U),mInvalid,mUnstable);
            }
        } else {
            if ((mTouch->core.startup_count&7U)==0)
                UnicodeSPrint(mStatus,sizeof(mStatus),L"Touch baseline %u/%u %u unstable",mTouch->core.startup_count,(UINT32)NVT_STARTUP_FRAMES,mUnstable);
        }
    }
Done:
    UpdateDiagnostics();
    mService=NULL; mBusy=FALSE;
}
