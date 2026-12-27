/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef SHENG_TOUCH_H
#define SHENG_TOUCH_H
#include <Uefi.h>
#include <Protocol/AbsolutePointer.h>

typedef VOID (*SHENG_TOUCH_SERVICE)(VOID);
typedef struct {
    UINT32 stage,failed_stage,accepted,unstable,invalid,baseline,have_reference,idle;
    INT32 result;
    UINT32 peeks,full_reads,bus_failures,duplicates,auxiliary,other_type,type2,type4,frame_us,init_ms;
} SHENG_TOUCH_DIAGNOSTICS;
/* Call only at TPL_APPLICATION. Step performs at most one startup stage or one
 * fresh THP frame. Service drains keys during bounded SPI/delay work; never reenter Step. */
VOID ShengTouchStep(SHENG_TOUCH_SERVICE Service);
EFI_ABSOLUTE_POINTER_PROTOCOL *ShengTouchPointer(VOID);
CONST CHAR16 *ShengTouchStatus(VOID);
CONST SHENG_TOUCH_DIAGNOSTICS *ShengTouchDiagnostics(VOID);
VOID ShengTouchRelease(VOID);
VOID ShengTouchUnavailable(VOID);
#endif
