/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Source facts: pinned sheng MemoryMapLib f8cd5789; no producer state linked here. */
#include "ShengLinuxLaunch.h"
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
static CONST EFI_GUID memory_guid=SHENG_LIVE_MEMORY_EVIDENCE_GUID;
static CONST EFI_GUID entry_guid={0xdaee82e6,0x8090,0x4e72,{0xbf,0xb9,0x78,0xc1,0x3c,0xd4,0xe3,0x59}};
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
  for(hob=GetFirstGuidHob(&memory_guid);hob;hob=GetNextGuidHob(&memory_guid,GET_NEXT_HOB(hob))) {count++;
  found=hob;
  if(count>1)break;
  }
  if(found)bytes=GET_GUID_HOB_DATA_SIZE(found);
  if(count!=1||bytes<80||bytes>sizeof c->Evidence)return EFI_COMPROMISED_DATA;
  CopyMem(&c->Evidence,GET_GUID_HOB_DATA(found),bytes);
  for(hob=GetFirstGuidHob(&entry_guid);hob;hob=GetNextGuidHob(&entry_guid,GET_NEXT_HOB(hob))) {
    if(++xcount>1||GET_GUID_HOB_DATA_SIZE(hob)!=sizeof(UINT64))return EFI_COMPROMISED_DATA;
    CopyMem(&x0,GET_GUID_HOB_DATA(hob),sizeof x0);
  }
  if(xcount!=1||!sheng_evidence_valid(&c->Evidence,bytes,count,x0,&c->Diag->Policy))return EFI_COMPROMISED_DATA;
  if(!mapped_input(&c->Evidence,x0,c->Evidence.Header.LiveFdtBytes)||
     !mapped_input(&c->Evidence,c->Evidence.Header.PackedBase,c->Evidence.Header.PackedSpanBytes)||
     !mapped_input(&c->Evidence,0xa70ff000ULL,24))return EFI_NO_MAPPING;
  if(!sheng_parse_fdt((CONST VOID*)(UINTN)x0,(UINTN)c->Evidence.Header.LiveFdtBytes,1,&c->Live,&c->Diag->Policy))return EFI_COMPROMISED_DATA;
  /* Exact header size was already bounded before dereferencing the SEC-mapped FDT. */
  if(c->Live.TotalBytes!=c->Evidence.Header.LiveFdtBytes||c->Live.BankCount!=c->Evidence.Header.BankCount||c->Live.ReservedCount!=c->Evidence.Header.ReservationCount)return EFI_COMPROMISED_DATA;
  mailbox=(CONST UINT64*)(UINTN)0xa70ff000ULL;
  if(!sheng_check_mailbox(&c->Evidence.Header,c->Artifact,mailbox[0],mailbox[1],mailbox[2]))return EFI_COMPROMISED_DATA;
  c->PackedSource=mailbox[1];
  return ShengLinuxMemoryCheck(c);
}
EFI_STATUS ShengLinuxMemoryCheck(SHENG_LINUX_CONTEXT *c) {
  UINTN bytes=sizeof c->RawMap,key=0,stride=0,n,i;
  UINT32 version=0;
  EFI_STATUS s;
  CHAR16 line[128];
  s=gBS->GetMemoryMap(&bytes,(EFI_MEMORY_DESCRIPTOR*)c->RawMap,&key,&stride,&version);
  if(EFI_ERROR(s))return s;
  if(version!=EFI_MEMORY_DESCRIPTOR_VERSION||stride<sizeof(EFI_MEMORY_DESCRIPTOR)||stride>128||bytes%stride)return EFI_COMPROMISED_DATA;
  n=bytes/stride;
  if(!n||n>SHENG_LINUX_MAX_MAP)return EFI_BAD_BUFFER_SIZE;
  c->Diag->UsableBytes=0;
  for(i=0;i<n;i++) {
    EFI_MEMORY_DESCRIPTOR d;
    CopyMem(&d,(UINT8*)c->RawMap+i*stride,sizeof d);
    if(!d.NumberOfPages||d.NumberOfPages>SHENG_U64_MAX/4096)return EFI_COMPROMISED_DATA;
    c->Map[i]=(SHENG_EFI_REGION){d.PhysicalStart,d.NumberOfPages*4096,d.Attribute,d.Type};
    if(sheng_linux_usable(d.Type,d.Attribute)) {
      if(d.NumberOfPages*4096>SHENG_U64_MAX-c->Diag->UsableBytes)return EFI_COMPROMISED_DATA;
      c->Diag->UsableBytes+=d.NumberOfPages*4096;
    }
  }
  c->Diag->MapCount=(UINT32)n;
  if(!sheng_check_map(&c->Evidence,&c->Live,&c->Linux,c->Map,n,&c->Diag->Policy)) {
    UnicodeSPrint(line,sizeof line,L"map conflict %u 0x%lx..0x%lx",c->Diag->Policy.Code,c->Diag->Policy.Base,c->Diag->Policy.End);
    ShengLinuxNote(c,2,EFI_NO_MAPPING,line);
    return EFI_NO_MAPPING;
  }
  UnicodeSPrint(line,sizeof line,L"map %u banks %u reserved %u usable %lu",(UINT32)n,c->Live.BankCount,c->Live.ReservedCount,c->Diag->UsableBytes);
  ShengLinuxNote(c,2,EFI_SUCCESS,line);
  return EFI_SUCCESS;
}
