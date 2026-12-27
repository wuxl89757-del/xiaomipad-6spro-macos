/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Versioned SEC -> DXE wire contract. Copy this and ShengLinuxTypes.h exactly. */
#ifndef SHENG_LINUX_MEMORY_EVIDENCE_H
#define SHENG_LINUX_MEMORY_EVIDENCE_H
#include "ShengLinuxTypes.h"
#define SHENG_LIVE_MEMORY_EVIDENCE_GUID \
  {0xf294fc92,0x2d0f,0x4bfe,{0x98,0x50,0x0d,0x3d,0x73,0x31,0x46,0x88}}
#define SHENG_MEMORY_MAGIC 0x314d4c53U
#define SHENG_MEMORY_REVISION 1U
#define SHENG_MEMORY_HEADER_BYTES 80U
#define SHENG_MEMORY_REGION_BYTES 40U
#define SHENG_MEMORY_MAX_REGIONS 127U
#define SHENG_MEMORY_LIVE_PREPARED 0x01U
#define SHENG_MEMORY_MAP_CONSUMED 0x02U
#define SHENG_MEMORY_MMU_OK 0x04U
#define SHENG_MEMORY_PACKED_MAILBOX 0x08U
#define SHENG_MEMORY_REQUIRED_FLAGS 0x0fU
#define SHENG_MEMORY_RESERVE_E7CB 0x01U
#define SHENG_MEMORY_RECLAIM_ABL_FREE 0x02U
typedef struct {
  UINT32 Magic;
  UINT16 Revision;
  UINT16 HeaderBytes;
  UINT32 TotalBytes;
  UINT32 Flags;
  UINT64 LiveFdtBase;
  UINT64 LiveFdtBytes;
  UINT64 PackedBase;
  UINT64 PackedSpanBytes;
  UINT64 Bank1LowEnd;
  UINT32 PolicyFlags;
  UINT32 BankCount;
  UINT32 ReservationCount;
  UINT32 PreparedCount;
  UINT32 DescriptorBytes;
  UINT32 Reserved;
} SHENG_MEMORY_HEADER;
typedef struct {
  UINT64 Base;
  UINT64 Length;
  UINT64 ResourceAttributes;
  UINT32 MemoryType;
  UINT32 ResourceType;
  UINT32 HobOption;
  UINT32 ArmAttributes;
} SHENG_MEMORY_REGION;
typedef struct {
  SHENG_MEMORY_HEADER Header;
  SHENG_MEMORY_REGION Regions[SHENG_MEMORY_MAX_REGIONS];
} SHENG_LIVE_MEMORY_EVIDENCE;
SHENG_ASSERT(sizeof(SHENG_MEMORY_HEADER)==80, "evidence header ABI");
SHENG_ASSERT(sizeof(SHENG_MEMORY_REGION)==40, "evidence region ABI");
SHENG_ASSERT(sizeof(SHENG_LIVE_MEMORY_EVIDENCE)==5160, "evidence bound");
SHENG_ASSERT(SHENG_OFFSET(SHENG_MEMORY_HEADER,LiveFdtBase)==16, "FDT offset");
SHENG_ASSERT(SHENG_OFFSET(SHENG_MEMORY_HEADER,PackedBase)==32, "packed offset");
SHENG_ASSERT(SHENG_OFFSET(SHENG_MEMORY_HEADER,Bank1LowEnd)==48, "ceiling offset");
SHENG_ASSERT(SHENG_OFFSET(SHENG_MEMORY_HEADER,PolicyFlags)==56, "policy offset");
SHENG_ASSERT(SHENG_OFFSET(SHENG_MEMORY_HEADER,PreparedCount)==68, "count offset");
SHENG_ASSERT(SHENG_OFFSET(SHENG_MEMORY_HEADER,DescriptorBytes)==72, "stride offset");
SHENG_ASSERT(SHENG_OFFSET(SHENG_MEMORY_REGION,MemoryType)==24, "type offset");
SHENG_ASSERT(SHENG_OFFSET(SHENG_MEMORY_REGION,ArmAttributes)==36, "ARM offset");
#endif
