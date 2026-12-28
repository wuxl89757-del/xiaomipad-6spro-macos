/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef SHENG_LINUX_POLICY_H
#define SHENG_LINUX_POLICY_H
#include "ShengLinuxMemoryEvidence.h"
#include "ShengLinuxArtifact.h"
#define SHENG_LINUX_MAX_RANGES 128U
#define SHENG_LINUX_MAX_MAP 1024U
#define SHENG_LINUX_MAX_FDT (4U*1024U*1024U)
typedef struct { UINT64 Base, End; } SHENG_RANGE;
typedef struct {
  SHENG_RANGE Banks[SHENG_LINUX_MAX_RANGES];
  SHENG_RANGE Reserved[SHENG_LINUX_MAX_RANGES];
  UINT32 BankCount, ReservedCount, DynamicCmaCount;
  UINT32 TotalBytes;
} SHENG_FDT_RANGES;
typedef struct { UINT64 Base, Length, Attributes; UINT32 Type; } SHENG_EFI_REGION;
typedef struct {
  UINT32 Code, Index;
  UINT64 Base, End;
  const char *Detail;
} SHENG_POLICY_ERROR;
enum { ShengPolicyOk, ShengPolicyBounds, ShengPolicyEvidence, ShengPolicyFdt,
       ShengPolicyCount, ShengPolicyBank, ShengPolicyReservation, ShengPolicyMap,
       ShengPolicyArtifact, ShengPolicyDevicePath, ShengPolicyTable };
int sheng_artifact_valid(const SHENG_LINUX_ARTIFACT *a);
int sheng_evidence_valid(const void *data, UINTN bytes, UINTN matches,
                         UINT64 x0, SHENG_POLICY_ERROR *error);
int sheng_parse_fdt(const void *data, UINTN bytes, int live,
                    SHENG_FDT_RANGES *out, SHENG_POLICY_ERROR *error);
int sheng_check_map(const SHENG_LIVE_MEMORY_EVIDENCE *e,
                    const SHENG_FDT_RANGES *live, const SHENG_FDT_RANGES *linux_dt,
                    const SHENG_EFI_REGION *map, UINTN count, SHENG_POLICY_ERROR *error);
int sheng_check_mailbox(const SHENG_MEMORY_HEADER *h, const SHENG_LINUX_ARTIFACT *a,
                        UINT64 magic, UINT64 base, UINT64 span);
int sheng_owned_path(const void *bytes, UINTN size, const UINT8 guid[16]);
int sheng_linux_usable(UINT32 type, UINT64 attributes);
UINT32 sheng_crc32(const void *data, UINTN bytes);
int sheng_table_crc(const void *data, UINTN capacity, UINT64 signature,
                     UINT32 minimum);
typedef struct {
  void *Context;
  UINT64 (*Read)(void *, UINTN *, void *);
  int (*Consume)(void *, const void *, UINTN, UINT64);
} SHENG_STREAM_IO;
UINT64 sheng_fixed_stream(const SHENG_STREAM_IO *io, UINT64 expected, void *buffer,
                          UINTN capacity);
#endif
