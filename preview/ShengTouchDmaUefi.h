/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef SHENG_TOUCH_DMA_UEFI_H
#define SHENG_TOUCH_DMA_UEFI_H
#include "ShengTouch.h"
#include "ShengTouchDma.h"
int ShengTouchDmaStart(SHENG_TOUCH_SERVICE Service);
int ShengTouchDmaTransfer(const uint8_t *Tx,uint8_t *Rx,size_t Len);
BOOLEAN ShengTouchDmaStop(VOID);
CONST struct sheng_dma_diag *ShengTouchDmaDiagnostics(VOID);
#endif
