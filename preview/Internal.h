/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Renderer-only compatibility surface. This is not the UniXNU boot manager. */
#ifndef SHENG_PREVIEW_INTERNAL_H
#define SHENG_PREVIEW_INTERNAL_H

#include <Uefi.h>
#include <Protocol/GraphicsOutput.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/PrintLib.h>

typedef enum { UniXNUEntryBoot, UniXNUEntryAction } UNIXNU_ENTRY_TYPE;
typedef enum {
  UniXNUActionNone, UniXNUActionReset, UniXNUActionShutdown,
  UniXNUActionFastboot, UniXNUActionTools, UniXNUActionExit
} UNIXNU_ACTION;
typedef enum { UniXNUUiGraphics } UNIXNU_UI_MODE;
typedef enum { UniXNUThemePicker } UNIXNU_UI_THEME;

typedef struct {
  CONST CHAR8        *Id;
  CONST CHAR16       *Title;
  UNIXNU_ENTRY_TYPE  Type;
  UNIXNU_ACTION      Action;
} UNIXNU_ENTRY;

typedef struct {
  CONST CHAR16  *Title;
  UNIXNU_ENTRY  Entries[2];
  UINTN         EntryCount;
  UINT8         Lang;
  UINTN         FallbackTimeout;
  CHAR8         Error[1];
  CHAR8         Notice[1];
} UNIXNU_CONFIG;

typedef struct {
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *Gop;
  UNIXNU_UI_MODE                Mode;
  UNIXNU_UI_THEME               Theme;
  UINT32                       Width;
  UINT32                       Height;
  BOOLEAN                      Portrait;
  UINTN                        VisibleRows;
  CHAR16                       Notice[160];
} UNIXNU_UI;

VOID UniXNUUiPickerInit (IN UNIXNU_CONFIG *Config, OUT UNIXNU_UI *Ui);
BOOLEAN UniXNUUiPickerIsActive (IN CONST UNIXNU_UI *Ui);
VOID UniXNUUiPickerDrawFrame (IN UNIXNU_UI *Ui, IN UNIXNU_CONFIG *Config);
VOID UniXNUUiPickerDrawEntry (IN UNIXNU_UI *Ui, IN UNIXNU_CONFIG *Config, IN UINTN Index, IN BOOLEAN Selected);
VOID UniXNUUiPickerDrawStatus (IN UNIXNU_UI *Ui, IN UINTN Line, IN CONST CHAR16 *Text);

#endif
