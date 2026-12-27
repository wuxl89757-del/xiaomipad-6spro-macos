/** @file
  Resident DXE smoke test for the imported picker on sheng GOP and key input.
  This module has no operating-system handoff and never leaves its preview loop.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "Internal.h"
#include "PreviewState.h"
#include "PreviewMessages.h"
#include "ShengTouch.h"
#include "ShengTouchLogic.h"
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/TimerLib.h>
#include <Protocol/SimpleTextIn.h>
#define SHENG_RENDER_COPY(Destination, Source, Bytes) CopyMem ((Destination), (Source), (Bytes))
#include "PreviewRender.h"
#include "PreviewRenderMessages.h"

STATIC UNIXNU_CONFIG              mConfig;
STATIC UNIXNU_UI                  mUi;
STATIC struct sheng_preview_state mState;
STATIC EFI_EVENT                  mProtocolWake;
STATIC BOOLEAN                    mInputError;
STATIC BOOLEAN                    mTouchWasDown;
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL *mPhysicalGop;
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL mRenderGop;
STATIC UINT32                     mPhysicalMode, mPhysicalWidth, mPhysicalHeight;
STATIC VOID                       *mFrame;
STATIC struct sheng_render_layout mFrameLayout;
STATIC struct sheng_render_schedule mDrawSchedule;
STATIC struct sheng_preview_state mPresentedState;
STATIC BOOLEAN                    mFrameAttempted, mOffscreenActive, mBltError, mLiveValid;
STATIC BOOLEAN                    mObservedHasInput, mObservedInputError;
STATIC CONST CHAR16               *mFrameStatus;
STATIC CHAR16                     mDrawnTouchStatus[96];

STATIC_ASSERT (SCAN_UP == 1 && SCAN_DOWN == 2 && SCAN_RIGHT == 3 && SCAN_LEFT == 4,
               "Preview key decoder must match UEFI scan codes");
STATIC_ASSERT (sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL) == SHENG_RENDER_PIXEL_BYTES,
               "Preview compositor requires four-byte GOP BLT pixels");

STATIC
VOID
HoldPreview (
  VOID
  )
{
  // Even an event-allocation or protocol failure must not return to another boot path.
  for (;;) {
    CpuPause ();
  }
}

STATIC
VOID
EFIAPI
ProtocolInstalled (
  IN EFI_EVENT Event,
  IN VOID      *Context
  )
{
  (VOID)Event;
  (VOID)Context;
  // A normal event is waitable; the EVT_NOTIFY_SIGNAL registration events are not.
  gBS->SignalEvent (mProtocolWake);
}

STATIC
VOID
ReleaseFrame (
  VOID
  )
{
  if (mFrame != NULL)
    FreePool (mFrame);
  mFrame = NULL;
  mOffscreenActive = FALSE;
}

STATIC
EFI_STATUS
EFIAPI
PreviewBlt (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL *This,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Buffer OPTIONAL,
  IN EFI_GRAPHICS_OUTPUT_BLT_OPERATION Operation,
  IN UINTN SourceX,
  IN UINTN SourceY,
  IN UINTN DestinationX,
  IN UINTN DestinationY,
  IN UINTN Width,
  IN UINTN Height,
  IN UINTN Delta
  )
{
  EFI_STATUS Status;
  if (This != &mRenderGop || mPhysicalGop == NULL) {
    mBltError = TRUE;
    return EFI_INVALID_PARAMETER;
  }
  if (!mOffscreenActive) {
    Status = mPhysicalGop->Blt (mPhysicalGop, Buffer, Operation, SourceX, SourceY,
                                DestinationX, DestinationY, Width, Height, Delta);
  } else {
    size_t SourceBytes;
    int Valid = 0;
    if (Operation == EfiBltVideoFill)
      Valid = sheng_render_fill (mFrame, mFrameLayout.bytes, &mFrameLayout, Buffer,
                                 DestinationX, DestinationY, Width, Height);
    else if (Operation == EfiBltBufferToVideo &&
             sheng_render_source_bytes (SourceX, SourceY, Width, Height, Delta, &SourceBytes))
      Valid = sheng_render_copy (mFrame, mFrameLayout.bytes, &mFrameLayout, Buffer, SourceBytes,
                                 Delta, SourceX, SourceY, DestinationX, DestinationY, Width, Height);
    Status = Valid ? EFI_SUCCESS : EFI_INVALID_PARAMETER;
  }
  if (EFI_ERROR (Status))
    mBltError = TRUE;
  return Status;
}

STATIC
BOOLEAN
LocateGraphics (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = NULL;
  EFI_STATUS Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  if (EFI_ERROR (Status) || Gop == NULL || Gop->Mode == NULL ||
      Gop->Mode->Info == NULL || Gop->Blt == NULL) {
    ReleaseFrame ();
    mPhysicalGop = NULL;
    mLiveValid = FALSE;
    mUi.Gop = NULL;
    return FALSE;
  }
  if (Gop != mPhysicalGop || Gop->Mode->Mode != mPhysicalMode ||
      Gop->Mode->Info->HorizontalResolution != mPhysicalWidth ||
      Gop->Mode->Info->VerticalResolution != mPhysicalHeight) {
    ReleaseFrame ();
    mPhysicalGop = Gop;
    mPhysicalMode = Gop->Mode->Mode;
    mPhysicalWidth = Gop->Mode->Info->HorizontalResolution;
    mPhysicalHeight = Gop->Mode->Info->VerticalResolution;
    mFrameAttempted = FALSE;
    mFrameStatus = NULL;
    mLiveValid = FALSE;
  }
  mRenderGop.Blt = PreviewBlt;
  mRenderGop.Mode = Gop->Mode;
  mUi.Gop      = &mRenderGop;
  mUi.Width    = Gop->Mode->Info->HorizontalResolution;
  mUi.Height   = Gop->Mode->Info->VerticalResolution;
  mUi.Portrait = mUi.Width < mUi.Height;
  // Use the mode already selected by sheng. Its physical scanline stride belongs to GOP;
  // the private BLT buffer is packed and is presented with its own explicit byte Delta.
  UniXNUUiPickerInit (&mConfig, &mUi);
  if (!UniXNUUiPickerIsActive (&mUi))
    return FALSE;
  if (!mFrameAttempted) {
    mFrameAttempted = TRUE;
    if (sheng_render_layout_make (mUi.Width, mUi.Height, 0, &mFrameLayout))
      mFrame = AllocatePool (mFrameLayout.bytes);
    if (mFrame == NULL)
      mFrameStatus = SHENG_RENDER_NO_BUFFER;
  }
  return TRUE;
}

STATIC
EFI_SIMPLE_TEXT_INPUT_PROTOCOL *
LocateInput (
  VOID
  )
{
  EFI_SIMPLE_TEXT_INPUT_PROTOCOL *Input = NULL;
  EFI_STATUS Status = gBS->LocateProtocol (&gEfiSimpleTextInProtocolGuid, NULL, (VOID **)&Input);
  if (EFI_ERROR (Status) || Input == NULL || Input->ReadKeyStroke == NULL || Input->WaitForKey == NULL)
    return NULL;
  return Input;
}

STATIC
VOID
DrawContents (
  IN BOOLEAN HasInput,
  IN BOOLEAN InputError,
  IN BOOLEAN FullFrame
  )
{
  CONST CHAR16 *Status;
  CHAR16 Combined[160];
  if (FullFrame) {
    UniXNUUiPickerDrawFrame (&mUi, &mConfig);
    for (UINTN Index = 0; Index < mUi.VisibleRows; ++Index)
      UniXNUUiPickerDrawEntry (&mUi, &mConfig, Index, Index == mState.selected);
  } else {
    // Allocation/presentation fallback: never expose another whole-screen erase.
    if (mState.selected != mPresentedState.selected) {
      UniXNUUiPickerDrawEntry (&mUi, &mConfig, mPresentedState.selected, FALSE);
      UniXNUUiPickerDrawEntry (&mUi, &mConfig, mState.selected, TRUE);
    }
    if (mState.lang != mPresentedState.lang)
      UniXNUUiPickerDrawEntry (&mUi, &mConfig, SHENG_PREVIEW_LANG_SLOT,
                               mState.selected == SHENG_PREVIEW_LANG_SLOT);
  }

  if (InputError)
    Status = SHENG_PREVIEW_INPUT_ERROR;
  else if (!HasInput)
    Status = SHENG_PREVIEW_NO_INPUT;
  else if (mState.acknowledged == 0U)
    Status = mState.lang ? SHENG_PREVIEW_MACOS_ZH : SHENG_PREVIEW_MACOS_EN;
  else if (mState.acknowledged == 1U)
    Status = mState.lang ? SHENG_PREVIEW_ANDROID_ZH : SHENG_PREVIEW_ANDROID_EN;
  else
    Status = mState.lang ? SHENG_PREVIEW_SELECT_ZH : SHENG_PREVIEW_SELECT_EN;

  if (mFrameStatus != NULL) {
    UnicodeSPrint (Combined, sizeof (Combined), L"%s / %s", Status, mFrameStatus);
    Status = Combined;
  }
  UniXNUUiPickerDrawStatus (&mUi, 0, Status);
  UniXNUUiPickerDrawStatus (&mUi, 1, ShengTouchStatus ());
  if (FullFrame)
    UniXNUUiPickerDrawStatus (&mUi, 2, SHENG_PREVIEW_NOTICE);
}

STATIC
BOOLEAN
DrawPreview (
  IN BOOLEAN HasInput,
  IN BOOLEAN InputError
  )
{
  mConfig.Lang = (UINT8)mState.lang;
  if (!LocateGraphics ())
    return FALSE;
  mBltError = FALSE;
  if (mFrame != NULL) {
    mOffscreenActive = TRUE;
    DrawContents (HasInput, InputError, TRUE);
    mOffscreenActive = FALSE;
    // Never present a partly composed frame or a frame made for a changed mode.
    if (mPhysicalGop->Mode == NULL || mPhysicalGop->Mode->Info == NULL ||
        mPhysicalGop->Mode->Mode != mPhysicalMode ||
        mPhysicalGop->Mode->Info->HorizontalResolution != mUi.Width ||
        mPhysicalGop->Mode->Info->VerticalResolution != mUi.Height)
      return FALSE;
    EFI_STATUS Status = mBltError ? EFI_INVALID_PARAMETER :
      mPhysicalGop->Blt (mPhysicalGop, mFrame, EfiBltBufferToVideo, 0, 0, 0, 0,
                         mUi.Width, mUi.Height, mFrameLayout.stride);
    if (!EFI_ERROR (Status)) {
      mLiveValid = TRUE;
      mPresentedState = mState;
      StrCpyS (mDrawnTouchStatus, ARRAY_SIZE (mDrawnTouchStatus), ShengTouchStatus ());
      return TRUE;
    }
    // Keep keyboard operation if a full-frame pool/presentation is unavailable.
    // Retry the offscreen path only after a GOP/mode change, avoiding allocation churn.
    ReleaseFrame ();
    mFrameStatus = SHENG_RENDER_DISPLAY_ERROR;
    mBltError = FALSE;
  }
  DrawContents (HasInput, InputError, !mLiveValid);
  // Even a failing GOP must not cause repeated full clears on retries.
  mLiveValid = TRUE;
  if (mBltError)
    return FALSE;
  mPresentedState = mState;
  StrCpyS (mDrawnTouchStatus, ARRAY_SIZE (mDrawnTouchStatus), ShengTouchStatus ());
  return TRUE;
}

STATIC
VOID
PresentPending (
  VOID
  )
{
  BOOLEAN HasInput = LocateInput () != NULL;
  if (HasInput != mObservedHasInput || mInputError != mObservedInputError)
    sheng_render_request (&mDrawSchedule, SHENG_RENDER_URGENT);
  mObservedHasInput = HasInput;
  mObservedInputError = mInputError;
  sheng_render_discard_unchanged_state (&mDrawSchedule, &mPresentedState, &mState);
  sheng_render_status_changed (&mDrawSchedule, StrCmp (mDrawnTouchStatus, ShengTouchStatus ()) != 0);
  UINT64 NowMs = GetTimeInNanoSecond (GetPerformanceCounter ()) / 1000000U;
  if (sheng_render_due (&mDrawSchedule, NowMs)) {
    BOOLEAN Success = DrawPreview (HasInput, mInputError);
    sheng_render_completed (&mDrawSchedule,
      GetTimeInNanoSecond (GetPerformanceCounter ()) / 1000000U, Success);
  }
}

STATIC
VOID
ServicePhysicalKeys (
  VOID
  )
{
  EFI_SIMPLE_TEXT_INPUT_PROTOCOL *Input = LocateInput ();
  if (Input == NULL)
    return;
  // Called with CS low by touch SPI. Only drain <=8 keys and change RAM here:
  // never draw, allocate, present, or re-enter touch from this callback.
  for (UINTN Count = 0; Count < 8; ++Count) {
    EFI_INPUT_KEY Key;
    EFI_STATUS Status = Input->ReadKeyStroke (Input, &Key);
    if (Status == EFI_NOT_READY)
      break;
    mInputError = EFI_ERROR (Status);
    if (mInputError)
      break;
    struct sheng_preview_state Previous = mState;
    sheng_preview_step (&mState, sheng_preview_decode_key (Key.ScanCode, Key.UnicodeChar));
    if (sheng_render_state_changed (&Previous, &mState))
      sheng_render_request (&mDrawSchedule, SHENG_RENDER_STATE);
  }
}

STATIC
BOOLEAN
ReadTouch (
  VOID
  )
{
  EFI_ABSOLUTE_POINTER_PROTOCOL *Pointer = ShengTouchPointer ();
  EFI_ABSOLUTE_POINTER_STATE State;
  if (Pointer == NULL) {
    mTouchWasDown = FALSE;
    return FALSE;
  }
  if (EFI_ERROR (Pointer->GetState (Pointer, &State)))
    return FALSE;
  BOOLEAN Down = (State.ActiveButtons & EFI_ABSP_TouchActive) != 0;
  BOOLEAN Press = Down && !mTouchWasDown;
  mTouchWasDown = Down;
  if (!Press || mUi.Gop == NULL)
    return FALSE;
  UINT32 X = picker_scale_coord (State.CurrentX, Pointer->Mode->AbsoluteMinX, Pointer->Mode->AbsoluteMaxX, mUi.Width);
  UINT32 Y = picker_scale_coord (State.CurrentY, Pointer->Mode->AbsoluteMinY, Pointer->Mode->AbsoluteMaxY, mUi.Height);
  return sheng_preview_tap (&mState, mUi.Width, mUi.Height, X, Y) != 0;
}

EFI_STATUS
EFIAPI
ShengPickerPreviewDxeEntry (
  IN EFI_HANDLE       ImageHandle,
  IN EFI_SYSTEM_TABLE *SystemTable
  )
{
  EFI_EVENT Events[3];
  EFI_EVENT TouchTimer = NULL;
  EFI_EVENT NotifyEvents[2];
  VOID *Registrations[2];
  EFI_GUID *Protocols[2] = { &gEfiGraphicsOutputProtocolGuid, &gEfiSimpleTextInProtocolGuid };
  EFI_STATUS Status;
  (VOID)ImageHandle;
  (VOID)SystemTable;

  ZeroMem (&mConfig, sizeof (mConfig));
  ZeroMem (&mUi, sizeof (mUi));
  sheng_preview_init (&mState);
  mConfig.Title = SHENG_PREVIEW_TITLE;
  mConfig.EntryCount = SHENG_PREVIEW_OS_COUNT;
  mConfig.Lang = 1;
  mConfig.Entries[0] = (UNIXNU_ENTRY){ "macos", L"macOS", UniXNUEntryBoot, UniXNUActionNone };
  mConfig.Entries[1] = (UNIXNU_ENTRY){ "android", L"Android", UniXNUEntryBoot, UniXNUActionNone };
  mUi.Mode = UniXNUUiGraphics;
  mUi.Theme = UniXNUThemePicker;
  StrCpyS (mUi.Notice, ARRAY_SIZE (mUi.Notice), SHENG_PREVIEW_NOTICE);
  sheng_render_request (&mDrawSchedule, SHENG_RENDER_URGENT);
  PresentPending ();

  Status = gBS->CreateEvent (0, TPL_APPLICATION, NULL, NULL, &mProtocolWake);
  if (EFI_ERROR (Status)) {
    mInputError = TRUE;
    sheng_render_request (&mDrawSchedule, SHENG_RENDER_URGENT);
    PresentPending ();
    HoldPreview ();
  }

  for (UINTN Index = 0; Index < ARRAY_SIZE (Protocols); ++Index) {
    Status = gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, ProtocolInstalled, NULL, &NotifyEvents[Index]);
    if (!EFI_ERROR (Status))
      Status = gBS->RegisterProtocolNotify (Protocols[Index], NotifyEvents[Index], &Registrations[Index]);
    if (EFI_ERROR (Status)) {
      mInputError = TRUE;
      sheng_render_request (&mDrawSchedule, SHENG_RENDER_URGENT);
      PresentPending ();
      HoldPreview ();
    }
  }

  // An ordinary timer only wakes WaitForEvent. All bus/firmware/frame work runs
  // below in the application loop, with keys serviced between bounded chunks.
  Status = gBS->CreateEvent (EVT_TIMER, TPL_APPLICATION, NULL, NULL, &TouchTimer);
  if (!EFI_ERROR (Status))
    Status = gBS->SetTimer (TouchTimer, TimerPeriodic, 100000U); // 10 ms, not a throughput promise.
  if (EFI_ERROR (Status)) {
    if (TouchTimer != NULL)
      gBS->CloseEvent (TouchTimer);
    TouchTimer = NULL;
    ShengTouchUnavailable ();
    sheng_render_request (&mDrawSchedule, SHENG_RENDER_URGENT);
  }
  PresentPending ();

  // This is deliberately the last APRIORI DXE. Protocol notifications and the key driver
  // run from Boot Services events; there is no BDS, console connection or OS launch here.
  for (;;) {
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL *Input = LocateInput ();
    UINTN EventCount = 1;
    UINTN Signalled;
    Events[0] = mProtocolWake;
    if (Input != NULL)
      Events[EventCount++] = Input->WaitForKey;
    UINTN TimerIndex = EventCount;
    if (TouchTimer != NULL)
      Events[EventCount++] = TouchTimer;
    Status = gBS->WaitForEvent (EventCount, Events, &Signalled);
    if (EFI_ERROR (Status)) {
      mInputError = TRUE;
      sheng_render_request (&mDrawSchedule, SHENG_RENDER_URGENT);
      PresentPending ();
      HoldPreview ();
    }
    if (Signalled == 0) {
      sheng_render_request (&mDrawSchedule, SHENG_RENDER_URGENT);
      PresentPending ();
      continue;
    }
    if (TouchTimer != NULL && Signalled == TimerIndex) {
      ServicePhysicalKeys ();
      ShengTouchStep (ServicePhysicalKeys);
      if (ReadTouch ())
        sheng_render_request (&mDrawSchedule, SHENG_RENDER_STATE);
      // TouchStep has returned and CS is high before any composition/presentation.
      PresentPending ();
    } else {
      ServicePhysicalKeys ();
      PresentPending ();
    }
  }
}
