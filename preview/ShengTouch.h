/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef SHENG_TOUCH_H
#define SHENG_TOUCH_H
#include <Uefi.h>
#include <Protocol/AbsolutePointer.h>

typedef VOID (*SHENG_TOUCH_SERVICE)(VOID);
/* Call only at TPL_APPLICATION. Step performs at most one startup stage or one
 * fresh THP frame. Service drains keys during bounded SPI/delay work; never reenter Step. */
VOID ShengTouchStep(SHENG_TOUCH_SERVICE Service);
EFI_ABSOLUTE_POINTER_PROTOCOL *ShengTouchPointer(VOID);
CONST CHAR16 *ShengTouchStatus(VOID);
VOID ShengTouchRelease(VOID);
VOID ShengTouchUnavailable(VOID);
#endif
