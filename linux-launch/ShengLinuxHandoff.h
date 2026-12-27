/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef SHENG_LINUX_HANDOFF_H
#define SHENG_LINUX_HANDOFF_H
#include "ShengLinuxTypes.h"
#define SHENG_EFI_ERROR_BIT ((UINT64)1 << 63)
#define SHENG_EFI_BAD_STATE (SHENG_EFI_ERROR_BIT | 2U)
typedef struct {
  void *Context;
  UINT64 (*Load)(void *, void **);
  UINT64 (*Options)(void *, void *);
  UINT64 (*FinalGate)(void *, void *);
  UINT64 (*Start)(void *, void *, void **);
  UINT64 (*Unload)(void *, void *);
  UINT64 (*Restore)(void *);
  void (*FreeTree)(void *);
  void (*FreeExit)(void *, void *);
} SHENG_HANDOFF_IO;
typedef struct {
  UINT64 Result, UnloadStatus, RestoreStatus;
  UINT32 Stage, TreeRetained;
} SHENG_HANDOFF_RESULT;
UINT64 sheng_handoff(const SHENG_HANDOFF_IO *io, SHENG_HANDOFF_RESULT *result);
#endif
