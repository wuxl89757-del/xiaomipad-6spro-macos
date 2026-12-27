/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Native compile-time descriptor, not an externally parsed configuration. */
#ifndef SHENG_LINUX_ARTIFACT_H
#define SHENG_LINUX_ARTIFACT_H
#include "ShengLinuxTypes.h"
#define SHENG_LINUX_ARTIFACT_REVISION 1U
#define SHENG_LINUX_PATH_CHARS 32U
#define SHENG_LINUX_CMDLINE_CHARS 128U
typedef struct {
  UINT32 Revision;
  UINT32 StructBytes;
  UINT64 ImageBytes;
  UINT64 DtbBytes;
  UINT64 FatBytes;
  UINT64 PackedBytes;
  UINT64 PackedSpanBytes;
  UINT8 ImageSha256[32];
  UINT8 DtbSha256[32];
  UINT8 FatSha256[32];
  UINT8 PackedSha256[32];
  UINT16 ImagePath[SHENG_LINUX_PATH_CHARS];
  UINT16 DtbPath[SHENG_LINUX_PATH_CHARS];
  UINT16 CommandLine[SHENG_LINUX_CMDLINE_CHARS];
  UINT32 CommandLineBytes;
  UINT32 Reserved;
} SHENG_LINUX_ARTIFACT;
SHENG_ASSERT(sizeof(SHENG_LINUX_ARTIFACT)==568, "artifact descriptor ABI");
SHENG_ASSERT(SHENG_OFFSET(SHENG_LINUX_ARTIFACT,ImageSha256)==48, "hash offset");
SHENG_ASSERT(SHENG_OFFSET(SHENG_LINUX_ARTIFACT,ImagePath)==176, "path offset");
SHENG_ASSERT(SHENG_OFFSET(SHENG_LINUX_ARTIFACT,CommandLine)==304, "args offset");
SHENG_ASSERT(SHENG_OFFSET(SHENG_LINUX_ARTIFACT,CommandLineBytes)==560, "args size offset");
#endif
