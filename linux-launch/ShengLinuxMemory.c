/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Source facts: pinned sheng MemoryMapLib f8cd5789; no producer state linked here. */
#include "ShengLinuxLaunch.h"
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
static CONST EFI_GUID memory_guid=SHENG_LIVE_MEMORY_EVIDENCE_GUID;
static CONST EFI_GUID entry_guid={0xdaee82e6,0x8090,0x4e72,{0xbf,0xb9,0x78,0xc1,0x3c,0xd4,0xe3,0x59}};

static EFI_STATUS memory_stop(SHENG_LINUX_CONTEXT *c, UINT32 checkpoint, EFI_STATUS status, CONST CHAR16 *message) {
  ShengLinuxNote(c, checkpoint, status, message);
  return status;
}

static EFI_STATUS policy_stop(SHENG_LINUX_CONTEXT *c, CONST CHAR16 *message) {
  CONST SHENG_POLICY_ERROR *error = &c->Diag->Policy;
  CHAR16 line[120];
  UnicodeSPrint(line, sizeof line, L"%s%a%a code=%u idx=%u a=%lx b=%lx", message,
                error->Detail ? " " : "", error->Detail ? error->Detail : "",
                error->Code, error->Index, error->Base, error->End);
  return memory_stop(c, 1, EFI_COMPROMISED_DATA, line);
}

static int mapped_input(CONST SHENG_LIVE_MEMORY_EVIDENCE *e,UINT64 base,UINT64 bytes) {
  UINT64 at=base,end;
  UINTN i;
  if(!bytes||bytes>SHENG_U64_MAX-base)return 0;
  end=base+bytes;
  while(at<end) {
    UINT64 next=at;
    for(i=0;i<e->Header.PreparedCount;i++) {
      CONST SHENG_MEMORY_REGION *d=&e->Regions[i];
      /* HobOnlyNoCacheSetting is the sole pinned MemoryPeim MMU skip (3). */
      if(d->HobOption!=3&&d->Base<=at&&d->Length<=SHENG_U64_MAX-d->Base&&d->Base+d->Length>next)next=d->Base+d->Length;
    }
    if(next==at)return 0;
    at=next;
  }
  return 1;
}
EFI_STATUS ShengLinuxMemoryStart(SHENG_LINUX_CONTEXT *c) {
  VOID *hob,*found=NULL;
  UINTN count=0,bytes=0,xcount=0;
  UINT64 x0=0;
  CONST UINT64 *mailbox;
  CONST SHENG_MEMORY_HEADER *header = &c->Evidence.Header;
  CHAR16 line[104];
  for(hob=GetFirstGuidHob(&memory_guid);hob;hob=GetNextGuidHob(&memory_guid,GET_NEXT_HOB(hob))) {count++;
  found=hob;
  if(count>1)break;
  }
  if(found)bytes=GET_GUID_HOB_DATA_SIZE(found);
  if(count!=1||bytes<80||bytes>sizeof c->Evidence) {
    UnicodeSPrint(line, sizeof line, L"SEC HOB count=%u bytes=%u", (UINT32)count, (UINT32)bytes);
    return memory_stop(c, 1, EFI_COMPROMISED_DATA, line);
  }
  CopyMem(&c->Evidence,GET_GUID_HOB_DATA(found),bytes);
  for(hob=GetFirstGuidHob(&entry_guid);hob;hob=GetNextGuidHob(&entry_guid,GET_NEXT_HOB(hob))) {
    UINTN entry_bytes = GET_GUID_HOB_DATA_SIZE(hob);
    if(++xcount>1||entry_bytes!=sizeof(UINT64)) {
      UnicodeSPrint(line, sizeof line, L"x0 HOB count=%u bytes=%u", (UINT32)xcount, (UINT32)entry_bytes);
      return memory_stop(c, 1, EFI_COMPROMISED_DATA, line);
    }
    CopyMem(&x0,GET_GUID_HOB_DATA(hob),sizeof x0);
  }
  if(xcount!=1)return memory_stop(c, 1, EFI_COMPROMISED_DATA, L"x0 HOB missing");
  if(!sheng_evidence_valid(&c->Evidence,bytes,count,x0,&c->Diag->Policy)) {
    UnicodeSPrint(line, sizeof line, L"SEC HOB magic=%x rev=%u flags=%x bytes=%u map=%u",
                  header->Magic, (UINT32)header->Revision, header->Flags, header->TotalBytes, header->PreparedCount);
    ShengLinuxNote(c, 1, EFI_COMPROMISED_DATA, line);
    return policy_stop(c, L"SEC HOB policy");
  }
  if(!mapped_input(&c->Evidence,x0,header->LiveFdtBytes))
    return memory_stop(c, 1, EFI_NO_MAPPING, L"live FDT is outside the SEC MMU map");
  if(!mapped_input(&c->Evidence,header->PackedBase,header->PackedSpanBytes))
    return memory_stop(c, 1, EFI_NO_MAPPING, L"packed FAT is outside the SEC MMU map");
  if(!mapped_input(&c->Evidence,0xa70ff000ULL,24))
    return memory_stop(c, 1, EFI_NO_MAPPING, L"mailbox is outside the SEC MMU map");
  if(!sheng_parse_fdt((CONST VOID*)(UINTN)x0,(UINTN)header->LiveFdtBytes,1,&c->Live,&c->Diag->Policy))
    return policy_stop(c, L"live FDT parser");
  /* Exact header size was already bounded before dereferencing the SEC-mapped FDT. */
  if(c->Live.TotalBytes!=header->LiveFdtBytes||c->Live.BankCount!=header->BankCount||c->Live.ReservedCount!=header->ReservationCount) {
    UnicodeSPrint(line, sizeof line, L"FDT DXE/SEC bytes=%u/%lu banks=%u/%u res=%u/%u",
                  c->Live.TotalBytes, header->LiveFdtBytes, c->Live.BankCount, header->BankCount,
                  c->Live.ReservedCount, header->ReservationCount);
    return memory_stop(c, 1, EFI_COMPROMISED_DATA, line);
  }
  mailbox=(CONST UINT64*)(UINTN)0xa70ff000ULL;
  if(!sheng_check_mailbox(header,c->Artifact,mailbox[0],mailbox[1],mailbox[2])) {
    UnicodeSPrint(line, sizeof line, L"mailbox base=%lx span=%lx want=%lx", mailbox[1], mailbox[2], c->Artifact->PackedSpanBytes);
    return memory_stop(c, 1, EFI_COMPROMISED_DATA, line);
  }
  c->PackedSource=mailbox[1];
  return ShengLinuxMemoryCheck(c);
}
EFI_STATUS ShengLinuxMemoryCheck(SHENG_LINUX_CONTEXT *c) {
  UINTN bytes=sizeof c->RawMap,key=0,stride=0,n,i;
  UINT32 version=0;
  EFI_STATUS s;
  CHAR16 line[128];
  s=gBS->GetMemoryMap(&bytes,(EFI_MEMORY_DESCRIPTOR*)c->RawMap,&key,&stride,&version);
  if(EFI_ERROR(s))return memory_stop(c, 2, s, L"GetMemoryMap");
  if(version!=EFI_MEMORY_DESCRIPTOR_VERSION||stride<sizeof(EFI_MEMORY_DESCRIPTOR)||stride>128||bytes%stride)
    return memory_stop(c, 2, EFI_COMPROMISED_DATA, L"EFI memory descriptor geometry");
  n=bytes/stride;
  if(!n||n>SHENG_LINUX_MAX_MAP)return memory_stop(c, 2, EFI_BAD_BUFFER_SIZE, L"EFI memory descriptor count");
  c->Diag->UsableBytes=0;
  for(i=0;i<n;i++) {
    EFI_MEMORY_DESCRIPTOR d;
    CopyMem(&d,(UINT8*)c->RawMap+i*stride,sizeof d);
    if(!d.NumberOfPages||d.NumberOfPages>SHENG_U64_MAX/4096)
      return memory_stop(c, 2, EFI_COMPROMISED_DATA, L"EFI memory descriptor page count");
    c->Map[i]=(SHENG_EFI_REGION){d.PhysicalStart,d.NumberOfPages*4096,d.Attribute,d.Type};
    if(sheng_linux_usable(d.Type,d.Attribute)) {
      if(d.NumberOfPages*4096>SHENG_U64_MAX-c->Diag->UsableBytes)
        return memory_stop(c, 2, EFI_COMPROMISED_DATA, L"EFI usable byte count overflow");
      c->Diag->UsableBytes+=d.NumberOfPages*4096;
    }
  }
  c->Diag->MapCount=(UINT32)n;
  if(!sheng_check_map(&c->Evidence,&c->Live,&c->Linux,c->Map,n,&c->Diag->Policy)) {
    CONST SHENG_POLICY_ERROR *error=&c->Diag->Policy;
    UnicodeSPrint(line,sizeof line,L"map conflict %u%a%a idx=%u 0x%lx..0x%lx",error->Code,
                  error->Detail ? " " : "",error->Detail ? error->Detail : "",error->Index,error->Base,error->End);
    return memory_stop(c,2,EFI_NO_MAPPING,line);
  }
  UnicodeSPrint(line,sizeof line,L"map %u banks %u reserved %u usable %lu",(UINT32)n,c->Live.BankCount,c->Live.ReservedCount,c->Diag->UsableBytes);
  ShengLinuxNote(c,2,EFI_SUCCESS,line);
  return EFI_SUCCESS;
}
