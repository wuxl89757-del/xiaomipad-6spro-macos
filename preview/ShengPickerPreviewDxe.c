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
#include <Library/UefiBootServicesTableLib.h>
#include <Library/TimerLib.h>
#include <Protocol/SimpleTextIn.h>

STATIC UNIXNU_CONFIG              mConfig;
STATIC UNIXNU_UI                  mUi;
STATIC struct sheng_preview_state mState;
STATIC EFI_EVENT                  mProtocolWake;
STATIC BOOLEAN                    mInputError;
STATIC BOOLEAN                    mTouchWasDown;

STATIC_ASSERT (SCAN_UP == 1 && SCAN_DOWN == 2 && SCAN_RIGHT == 3 && SCAN_LEFT == 4,
               "Preview key decoder must match UEFI scan codes");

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
BOOLEAN
LocateGraphics (
  VOID
  )
{
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop = NULL;
  EFI_STATUS Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  if (EFI_ERROR (Status) || Gop == NULL || Gop->Mode == NULL ||
      Gop->Mode->Info == NULL || Gop->Blt == NULL) {
    mUi.Gop = NULL;
    return FALSE;
  }

  mUi.Gop      = Gop;
  mUi.Width    = Gop->Mode->Info->HorizontalResolution;
  mUi.Height   = Gop->Mode->Info->VerticalResolution;
  mUi.Portrait = mUi.Width < mUi.Height;
  // Use the mode already selected by sheng. Never program a framebuffer or display register.
  UniXNUUiPickerInit (&mConfig, &mUi);
  return UniXNUUiPickerIsActive (&mUi);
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
DrawPreview (
  IN BOOLEAN HasInput,
  IN BOOLEAN InputError
  )
{
  CONST CHAR16 *Status;
  mConfig.Lang = (UINT8)mState.lang;
  if (!LocateGraphics ())
    return; // No usable GOP: remain resident and wait, never continue booting.

  UniXNUUiPickerDrawFrame (&mUi, &mConfig);
  for (UINTN Index = 0; Index < mUi.VisibleRows; ++Index)
    UniXNUUiPickerDrawEntry (&mUi, &mConfig, Index, Index == mState.selected);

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

  UniXNUUiPickerDrawStatus (&mUi, 0, Status);
  UniXNUUiPickerDrawStatus (&mUi, 1, ShengTouchStatus ());
  // The notice band is redrawn on every frame and never replaced by an OS acknowledgement.
  UniXNUUiPickerDrawStatus (&mUi, 2, SHENG_PREVIEW_NOTICE);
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
  // Bounded drain, also called from normal-TPL SPI work. It never polls touch.
  for (UINTN Count = 0; Count < 8; ++Count) {
    EFI_INPUT_KEY Key;
    EFI_STATUS Status = Input->ReadKeyStroke (Input, &Key);
    if (Status == EFI_NOT_READY)
      break;
    mInputError = EFI_ERROR (Status);
    if (mInputError)
      break;
    if (sheng_preview_step (&mState, sheng_preview_decode_key (Key.ScanCode, Key.UnicodeChar)))
      DrawPreview (TRUE, FALSE);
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
  UINT64 LastDrawMs = 0;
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
  DrawPreview (LocateInput () != NULL, FALSE);

  Status = gBS->CreateEvent (0, TPL_APPLICATION, NULL, NULL, &mProtocolWake);
  if (EFI_ERROR (Status)) {
    DrawPreview (FALSE, TRUE);
    HoldPreview ();
  }

  for (UINTN Index = 0; Index < ARRAY_SIZE (Protocols); ++Index) {
    Status = gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, ProtocolInstalled, NULL, &NotifyEvents[Index]);
    if (!EFI_ERROR (Status))
      Status = gBS->RegisterProtocolNotify (Protocols[Index], NotifyEvents[Index], &Registrations[Index]);
    if (EFI_ERROR (Status)) {
      DrawPreview (FALSE, TRUE);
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
  }
  DrawPreview (LocateInput () != NULL, mInputError);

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
      DrawPreview (Input != NULL, TRUE);
      HoldPreview ();
    }
    if (Signalled == 0) {
      DrawPreview (Input != NULL, mInputError);
      continue;
    }
    if (TouchTimer != NULL && Signalled == TimerIndex) {
      CHAR16 Previous[96];
      StrCpyS (Previous, ARRAY_SIZE (Previous), ShengTouchStatus ());
      ServicePhysicalKeys ();
      ShengTouchStep (ServicePhysicalKeys);
      BOOLEAN Changed = ReadTouch ();
      UINT64 NowMs = GetTimeInNanoSecond (GetPerformanceCounter ()) / 1000000U;
      if (Changed || StrCmp (Previous, ShengTouchStatus ()) != 0 || NowMs - LastDrawMs >= 1000U) {
        DrawPreview (LocateInput () != NULL, mInputError);
        LastDrawMs = NowMs;
      }
    } else {
      ServicePhysicalKeys ();
      if (mInputError)
        DrawPreview (Input != NULL, TRUE);
    }
  }
}
