/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef SHENG_LINUX_LAUNCH_H
#define SHENG_LINUX_LAUNCH_H
#include <Uefi.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/BlockIo.h>
#include "ShengLinuxArtifact.h"
#include "ShengLinuxPolicy.h"
#include "ShengLinuxHandoff.h"
typedef struct {
  UINT32 Checkpoint;
  EFI_STATUS Status;
  SHENG_POLICY_ERROR Policy;
  UINT64 UsableBytes, LoadedBase, LoadedBytes;
  UINT32 MapCount, TreeRetained;
  UINT32 FirstFailureCheckpoint;
  EFI_STATUS FirstFailureStatus;
} SHENG_LINUX_DIAGNOSTICS;
typedef struct {
  EFI_HANDLE Parent, RamHandle, GopHandle;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
  EFI_BLOCK_IO_PROTOCOL *Block;
  CONST SHENG_LINUX_ARTIFACT *Artifact;
  SHENG_LINUX_DIAGNOSTICS *Diag;
  SHENG_LIVE_MEMORY_EVIDENCE Evidence;
  SHENG_FDT_RANGES Live, Linux;
  SHENG_EFI_REGION Map[SHENG_LINUX_MAX_MAP];
  UINT64 RawMap[SHENG_LINUX_MAX_MAP*128U/sizeof(UINT64)];
  UINT64 PackedSource;
  VOID *DtbFile, *OldFdt;
  EFI_PHYSICAL_ADDRESS Tree;
  UINTN TreePages;
  BOOLEAN TreeInstalled, HadOldFdt;
  BOOLEAN ConsoleReady;
} SHENG_LINUX_CONTEXT;
EFI_STATUS ShengLinuxConsole(SHENG_LINUX_CONTEXT *c, EFI_SYSTEM_TABLE *table);
EFI_STATUS ShengLinuxEarlyGop(SHENG_LINUX_CONTEXT *c);
EFI_STATUS ShengLinuxSystemTable(EFI_SYSTEM_TABLE *table);
EFI_STATUS ShengLinuxUpdateCrc(EFI_SYSTEM_TABLE *table);
VOID ShengLinuxNote(SHENG_LINUX_CONTEXT *c, UINT32 checkpoint, EFI_STATUS status, CONST CHAR16 *message);
VOID ShengLinuxFallback(SHENG_LINUX_CONTEXT *c, UINT32 checkpoint, EFI_STATUS status);
EFI_STATUS ShengLinuxMemoryStart(SHENG_LINUX_CONTEXT *c);
EFI_STATUS ShengLinuxMemoryCheck(SHENG_LINUX_CONTEXT *c);
EFI_STATUS ShengLinuxVolume(SHENG_LINUX_CONTEXT *c);
EFI_STATUS ShengLinuxReadFile(SHENG_LINUX_CONTEXT *c, CONST UINT16 *path, UINT64 expected,
                             CONST UINT8 sha[32], VOID **copy);
EFI_STATUS ShengLinuxTree(SHENG_LINUX_CONTEXT *c);
EFI_STATUS ShengLinuxLaunch(EFI_HANDLE ParentImage, CONST SHENG_LINUX_ARTIFACT *Artifact,
                            SHENG_LINUX_DIAGNOSTICS *Diagnostics);
#endif
