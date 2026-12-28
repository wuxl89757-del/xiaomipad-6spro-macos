/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../ShengLinuxPolicy.h"
#include "../ShengLinuxHandoff.h"

static SHENG_LIVE_MEMORY_EVIDENCE e;
static SHENG_FDT_RANGES live, linux_dt;
static SHENG_EFI_REGION map[4];
static SHENG_POLICY_ERROR error;
static void reset(void) {
  memset(&e,0,sizeof e);
  memset(&live,0,sizeof live);
  memset(&linux_dt,0,sizeof linux_dt);
  e.Header=(SHENG_MEMORY_HEADER){SHENG_MEMORY_MAGIC,1,80,120,15,0x82000000,4096,
    0xa8000000,0x200000,0x8b8700000ULL,3,2,1,1,40,0};
  e.Regions[0]=(SHENG_MEMORY_REGION){0xb0000000,0x1000000,0,7,0,1,0};
  live.Banks[0]=(SHENG_RANGE){0x80000000,0x100000000ULL};
  live.Banks[1]=(SHENG_RANGE){0x880000000ULL,0xc00000000ULL};
  live.BankCount=2;
  live.Reserved[0]=(SHENG_RANGE){0xccd00000,0xccf80000};
  live.ReservedCount=1;
  map[0]=(SHENG_EFI_REGION){0xb0000000,0x100000,8,7};
}
static void evidence_tests(void) {
  reset();
  assert(sheng_evidence_valid(&e,120,1,0x82000000,&error));
  assert(!sheng_evidence_valid(&e,120,0,0x82000000,&error));
  assert(!sheng_evidence_valid(&e,120,2,0x82000000,&error));
  assert(!sheng_evidence_valid(&e,119,1,0x82000000,&error));
  assert(!sheng_evidence_valid(&e,120,1,0x82001000,&error));
  e.Header.Flags=9;
  assert(!sheng_evidence_valid(&e,120,1,0x82000000,&error));
  reset();
  e.Header.PreparedCount=128;
  assert(!sheng_evidence_valid(&e,sizeof e,1,0x82000000,&error));
  reset();
  e.Header.LiveFdtBytes=SHENG_U64_MAX;
  assert(!sheng_evidence_valid(&e,120,1,0x82000000,&error));
  reset();
  e.Regions[0].Length=SHENG_U64_MAX;
  assert(!sheng_evidence_valid(&e,120,1,0x82000000,&error));
}
static void map_tests(void) {
  static const UINT32 usable[]={1,2,3,4,7,9,14};
  UINTN i;
  reset();
  assert(sheng_check_map(&e,&live,&linux_dt,map,1,&error));
  for(i=0;i<sizeof usable/sizeof usable[0];i++) {
    map[0].Type=usable[i];
    assert(sheng_linux_usable(map[0].Type,8));
    assert(sheng_check_map(&e,&live,&linux_dt,map,1,&error));
    linux_dt.Reserved[0]=(SHENG_RANGE){map[0].Base,map[0].Base+4096};
    linux_dt.ReservedCount=1;
    assert(!sheng_check_map(&e,&live,&linux_dt,map,1,&error));
    assert(error.Code==ShengPolicyReservation);
    linux_dt.ReservedCount=0;
  }
  assert(!sheng_linux_usable(7,0));
  assert(!sheng_linux_usable(6,8));
  reset();
  map[1]=map[0];
  assert(!sheng_check_map(&e,&live,&linux_dt,map,2,&error));
  reset();
  map[0].Length=SHENG_U64_MAX;
  assert(!sheng_check_map(&e,&live,&linux_dt,map,1,&error));
  reset();
  map[0].Base=0x40000000;
  assert(!sheng_check_map(&e,&live,&linux_dt,map,1,&error));
  reset();
  map[0].Base=0xccd00000;
  map[0].Length=0x280000;
  e.Regions[0].Base=0xccd00000;
  e.Regions[0].Length=map[0].Length;
  live.ReservedCount=0;
  e.Header.ReservationCount=0;
  linux_dt.Reserved[0]=(SHENG_RANGE){0xccd00000,0xccf80000};
  linux_dt.ReservedCount=1;
  assert(!sheng_check_map(&e,&live,&linux_dt,map,1,&error));
  assert(error.Code==ShengPolicyReservation && error.Base==0xccd00000 && error.End==0xccf80000);
  e.Regions[0].MemoryType=0;
  e.Regions[0].ResourceType=5;
  map[0].Type=0;
  e.Header.PreparedCount=2;
  e.Header.TotalBytes=SHENG_MEMORY_HEADER_BYTES+e.Header.PreparedCount*SHENG_MEMORY_REGION_BYTES;
  e.Regions[1]=(SHENG_MEMORY_REGION){0xccf80000,0x100000,0,7,0,1,0};
  map[1]=(SHENG_EFI_REGION){0xccf80000,0x100000,8,7};
  assert(sheng_check_map(&e,&live,&linux_dt,map,2,&error));
  reset();
  map[0].Base=e.Header.PackedBase;
  e.Regions[0].Base=map[0].Base;
  assert(!sheng_check_map(&e,&live,&linux_dt,map,1,&error));
  reset();
  e.Regions[0].MemoryType=0;
  assert(!sheng_check_map(&e,&live,&linux_dt,map,1,&error));
}

static void fd_handoff_map_tests(void) {
  reset();
  live.Reserved[0]=(SHENG_RANGE){0xa7000000,0xa7400000};
  e.Header.PreparedCount=3;
  e.Header.TotalBytes=SHENG_MEMORY_HEADER_BYTES+e.Header.PreparedCount*SHENG_MEMORY_REGION_BYTES;
  e.Regions[0]=(SHENG_MEMORY_REGION){0xa7000000,0x100000,0,4,0,1,0};
  e.Regions[1]=(SHENG_MEMORY_REGION){0xa7100000,0x300000,0,4,0,1,0};
  e.Regions[2]=(SHENG_MEMORY_REGION){0xa7400000,0x200000,0,4,0,1,0};
  map[0]=(SHENG_EFI_REGION){0xa7000000,0x400000,8,4};
  map[1]=(SHENG_EFI_REGION){0xa7400000,0x200000,8,4};
  assert(!sheng_check_map(&e,&live,&linux_dt,map,2,&error));
  assert(error.Code==ShengPolicyReservation && error.Index==0);
  assert(error.Base==0xa7000000 && error.End==0xa7400000);
  for(UINTN i=0;i<2;i++) {
    e.Regions[i].ResourceType=5;
    e.Regions[i].MemoryType=0;
  }
  map[0].Type=0;
  assert(sheng_check_map(&e,&live,&linux_dt,map,2,&error));
  map[0].Type=4;
  assert(!sheng_check_map(&e,&live,&linux_dt,map,2,&error));
}

static void adjacent_bank_map_tests(void) {
  const UINT64 high_start=0x8c0000000ULL;
  const UINT64 split=0xa00000000ULL;
  const UINT64 high_end=0xc00000000ULL;

  reset();
  live.Banks[1].End=e.Header.Bank1LowEnd;
  live.Banks[2]=(SHENG_RANGE){split,high_end};
  live.Banks[3]=(SHENG_RANGE){high_start,split};
  e.Header.BankCount=live.BankCount=4;
  e.Header.PreparedCount=2;
  e.Header.TotalBytes=SHENG_MEMORY_HEADER_BYTES+e.Header.PreparedCount*SHENG_MEMORY_REGION_BYTES;
  e.Regions[0]=(SHENG_MEMORY_REGION){high_start,split-high_start,0,7,0,1,0};
  e.Regions[1]=(SHENG_MEMORY_REGION){split,high_end-split,0,7,0,1,0};
  map[0]=(SHENG_EFI_REGION){high_start,high_end-high_start,8,7};
  assert(sheng_check_map(&e,&live,&linux_dt,map,1,&error));

  live.Banks[3].End-=4096;
  assert(!sheng_check_map(&e,&live,&linux_dt,map,1,&error));
  assert(error.Code==ShengPolicyBank);
  assert(error.Detail && strcmp(error.Detail,"live DRAM banks")==0);
  assert(error.Base==split-4096 && error.End==high_end);
  live.Banks[3].End+=4096;

  e.Regions[0].Length-=4096;
  assert(!sheng_check_map(&e,&live,&linux_dt,map,1,&error));
  assert(error.Code==ShengPolicyBank);
  assert(error.Detail && strcmp(error.Detail,"SEC prepared RAM")==0);
  assert(error.Base==split-4096 && error.End==high_end);
  e.Regions[0].Length+=4096;

  live.Reserved[0]=(SHENG_RANGE){split-4096,split};
  assert(!sheng_check_map(&e,&live,&linux_dt,map,1,&error));
  assert(error.Code==ShengPolicyReservation);
}

/* Build an actual flattened tree in bounded storage, not a second parser. */
static UINT8 fdt[4096], strings[512];
static UINTN at, st;
static void be32(UINT8 *p,UINT32 n){p[0]=(UINT8)(n>>24);
p[1]=(UINT8)(n>>16);
p[2]=(UINT8)(n>>8);
p[3]=(UINT8)n;
}
static void be64(UINT8 *p,UINT64 n){be32(p,(UINT32)(n>>32));
be32(p+4,(UINT32)n);
}
static void word(UINT32 n){be32(fdt+at,n);
at+=4;
}
static void node(const char *s){UINTN n=strlen(s)+1;
word(1);
memcpy(fdt+at,s,n);
at=(at+n+3)&~(UINTN)3;
}
static void prop(const char *name,const void *p,UINT32 n){UINT32 o=(UINT32)st;
UINTN z=strlen(name)+1;
  memcpy(strings+st,name,z);
  st+=z;
  word(3);
  word(n);
  word(o);
  memcpy(fdt+at,p,n);
  at=(at+n+3)&~(UINTN)3;
  }
enum fdt_reservation {
  FixedReservation,
  MainlineCma,
  LiveDynamic,
  LiveWrongSizeCells,
  LiveZeroSize,
  LiveIncompatibleFlags,
  LiveVendorMetadata,
  LiveVendorBadOffset,
  LiveReservedBadStatus,
  LiveNestedReservedMetadata
};
static UINTN tree(enum fdt_reservation reservation, int bad_cells) {
  UINT8 cells[4],reg[32];
  UINTN structure, structbytes;
  int live_dynamic = reservation >= LiveDynamic;
  memset(fdt,0,sizeof fdt);
  memset(strings,0,sizeof strings);
  at=56;
  st=0;
  if(live_dynamic) {
    be64(fdt+40, 0x81000000);
    be64(fdt+48, 0x40000);
    at+=16;
  }
  structure=at;
  node("");
  be32(cells,bad_cells?1:2);
  prop("#address-cells",cells,4);
  prop("#size-cells",cells,4);
  node("memory@80000000");
  be64(reg,0x80000000);
  be64(reg+8,0x80000000);
  be64(reg+16,0x880000000ULL);
  be64(reg+24,0x40000000);
  prop("reg",reg,32);
  word(2);
  node("reserved-memory");
  be32(cells,2);
  prop("#address-cells",cells,4);
  prop("#size-cells",cells,4);
  if(reservation!=MainlineCma) {
    node("rmtfs-region@ccd00000");
    be64(reg,0xccd00000);
    be64(reg+8,0x280000);
    prop("reg",reg,16);
    prop("no-map",reg,0);
    if(reservation==LiveReservedBadStatus)prop("status","enabled",8);
    if(reservation==LiveNestedReservedMetadata) {
      be32(cells,1);
      prop("#address-cells",cells,4);
      prop("#size-cells",cells,4);
      node("consumer@10");
      be32(reg,0x10);
      be32(reg+4,0x20);
      prop("reg",reg,8);
      word(2);
    }
    word(2);
  }
  if(reservation==MainlineCma) {
    node("linux,cma");
    be64(reg,0x1000000);
    prop("size",reg,8);
    prop("compatible","shared-dma-pool",16);
    prop("reusable",reg,0);
    word(2);
  }
  if(live_dynamic) {
    UINT32 size_bytes = reservation==LiveWrongSizeCells ? 4 : 8;
    node("vendor-dma-pool");
    be64(reg,reservation==LiveZeroSize ? 0 : 0x800000);
    prop("size",reg+8-size_bytes,size_bytes);
    be64(reg,0xb0000000);
    be64(reg+8,0x1000000);
    prop("alloc-ranges",reg,16);
    prop("no-map",reg,0);
    if(reservation==LiveIncompatibleFlags)prop("reusable",reg,0);
    word(2);
  }
  word(2);
  if(reservation==LiveVendorMetadata||reservation==LiveVendorBadOffset) {
    UINTN status_token;
    node("soc");
    node("vendor@1000");
    status_token=at;
    prop("status","enabled",8);
    if(reservation==LiveVendorBadOffset)be32(fdt+status_token+8,0xffffffffU);
    be64(reg,2);
    prop("#size-cells",reg,8);
    prop("no-map",reg,8);
    word(2);
    word(2);
  }
  word(2);
  word(9);
  structbytes=at-structure;
  memcpy(fdt+at,strings,st);
  be32(fdt,0xd00dfeed);
  be32(fdt+4,(UINT32)(at+st));
  be32(fdt+8,(UINT32)structure);
  be32(fdt+12,(UINT32)at);
  be32(fdt+16,40);
  be32(fdt+20,17);
  be32(fdt+24,16);
  be32(fdt+32,(UINT32)st);
  be32(fdt+36,(UINT32)structbytes);
  return at+st;
}
static void fdt_tests(void) {
  UINTN n=tree(FixedReservation,0);
  assert(sheng_parse_fdt(fdt,n,0,&linux_dt,&error));
  assert(linux_dt.ReservedCount==1 && linux_dt.Reserved[0].Base==0xccd00000);
  assert(sheng_parse_fdt(fdt,n,1,&live,&error));
  assert(live.BankCount==2);
  assert(!sheng_parse_fdt(fdt,n-1,0,&linux_dt,&error));
  n=tree(MainlineCma,0);
  assert(sheng_parse_fdt(fdt,n,0,&linux_dt,&error));
  assert(linux_dt.DynamicCmaCount==1 && linux_dt.ReservedCount==0);
  n=tree(FixedReservation,1);
  assert(!sheng_parse_fdt(fdt,n,0,&linux_dt,&error));
  n=tree(FixedReservation,0);
  be32(fdt+36,0xffffffff);
  assert(!sheng_parse_fdt(fdt,n,0,&linux_dt,&error));
  n=tree(FixedReservation,0);
  be64(fdt+40,SHENG_U64_MAX-4);
  be64(fdt+48,32);
  assert(!sheng_parse_fdt(fdt,n,0,&linux_dt,&error));
  n=tree(FixedReservation,0);
  fdt[56]=0xff;
  assert(!sheng_parse_fdt(fdt,n,0,&linux_dt,&error));
  /* Reservation-table capacity is exercised in the actual byte parser. */
  n=tree(FixedReservation,0);
  { UINT32 old_strings=((UINT32)fdt[12]<<24)|((UINT32)fdt[13]<<16)|((UINT32)fdt[14]<<8)|fdt[15];UINTN i;
    memmove(fdt+56+129*16,fdt+56,n-56);
    memset(fdt+40,0,129*16+16);
    for(i=0;i<129;i++){be64(fdt+40+i*16,0x100000+i*4096);be64(fdt+48+i*16,4096);}
    be32(fdt+8,56+129*16);be32(fdt+12,old_strings+129*16);be32(fdt+4,(UINT32)(n+129*16));
    assert(!sheng_parse_fdt(fdt,n+129*16,0,&linux_dt,&error));assert(error.Code==ShengPolicyCount);
  }
}
static void fdt_live_request_tests(void) {
  static const enum fdt_reservation malformed[] = {LiveWrongSizeCells, LiveZeroSize, LiveIncompatibleFlags};
  UINTN n;
  reset();
  n=tree(LiveDynamic,0);
  assert(sheng_parse_fdt(fdt,n,1,&live,&error));
  assert(live.ReservedCount==2 && live.DynamicCmaCount==0);
  assert(live.Reserved[0].Base==0x81000000 && live.Reserved[0].End==0x81040000);
  assert(live.Reserved[1].Base==0xccd00000 && live.Reserved[1].End==0xccf80000);
  e.Header.ReservationCount=live.ReservedCount;
  /* The EFI region is inside alloc-ranges, which does not assign that memory. */
  assert(sheng_check_map(&e,&live,&linux_dt,map,1,&error));
  for(UINTN i=0;i<live.ReservedCount;i++) {
    map[0].Base=live.Reserved[i].Base;
    e.Regions[0].Base=map[0].Base;
    assert(!sheng_check_map(&e,&live,&linux_dt,map,1,&error));
    assert(error.Code==ShengPolicyReservation);
  }
  assert(!sheng_parse_fdt(fdt,n,0,&linux_dt,&error));
  assert(error.Code==ShengPolicyReservation);
  for(UINTN i=0;i<sizeof malformed/sizeof malformed[0];i++) {
    n=tree(malformed[i],0);
    assert(!sheng_parse_fdt(fdt,n,1,&live,&error));
    assert(error.Code==ShengPolicyReservation);
  }
}
static void fdt_live_metadata_tests(void) {
  UINTN n=tree(LiveVendorMetadata,0);
  assert(sheng_parse_fdt(fdt,n,1,&live,&error));
  assert(live.BankCount==2 && live.ReservedCount==2);
  n=tree(LiveNestedReservedMetadata,0);
  assert(sheng_parse_fdt(fdt,n,1,&live,&error));
  assert(live.ReservedCount==2 && live.Reserved[1].Base==0xccd00000);
  n=tree(LiveVendorBadOffset,0);
  assert(!sheng_parse_fdt(fdt,n,1,&live,&error));
  assert(error.Code==ShengPolicyFdt);
  assert(error.Detail && strcmp(error.Detail,"property name offset")==0);
  n=tree(LiveReservedBadStatus,0);
  assert(!sheng_parse_fdt(fdt,n,1,&live,&error));
  assert(error.Code==ShengPolicyFdt);
  assert(error.Detail && strcmp(error.Detail,"status")==0);
}
static int phase,free_tree,freed_exit,loads,starts,unloads,no_child;
static UINT64 fail_load,fail_options,fail_gate,fail_unload,fail_restore;
static UINT64 load(void*c,void**h){(void)c;
assert(phase++==0);
loads++;
*h=no_child?NULL:(void*)1;
return fail_load;
}
static UINT64 options(void*c,void*h){(void)c;
assert(h==(void*)1);
assert(phase++==1);
return fail_options;
}
static UINT64 gate(void*c,void*h){(void)c;
(void)h;
assert(phase++==2);
return fail_gate;
}
static UINT64 start(void*c,void*h,void**x){(void)c;
(void)h;
assert(phase++==3);
starts++;
*x=(void*)2;
return SHENG_EFI_ERROR_BIT|21;
}
static UINT64 unload(void*c,void*h){(void)c;
(void)h;
unloads++;
return fail_unload;
}
static UINT64 restore(void*c){(void)c;
return fail_restore;
}
static void freetree(void*c){(void)c;
free_tree++;
}static void freeexit(void*c,void*x){(void)c;
assert(x==(void*)2);
freed_exit++;
}
static void bootreset(void){phase=free_tree=freed_exit=loads=starts=unloads=0;
no_child=0;
fail_load=fail_options=fail_gate=fail_unload=fail_restore=0;
}
static void handoff_tests(void){
  SHENG_HANDOFF_IO io={0,load,options,gate,start,unload,restore,freetree,freeexit};
  SHENG_HANDOFF_RESULT r;
  bootreset();
  assert(sheng_handoff(&io,&r)==(SHENG_EFI_ERROR_BIT|21));
  assert(loads==1&&starts==1&&unloads==1&&free_tree==1&&freed_exit==1);
  bootreset();
  fail_load=SHENG_EFI_ERROR_BIT|26;
  assert(sheng_handoff(&io,&r)==fail_load);
  assert(!starts&&unloads==1&&free_tree==1);
  bootreset();
  no_child=1;
  assert(sheng_handoff(&io,&r)==SHENG_EFI_BAD_STATE);
  assert(!starts&&!unloads&&free_tree==1);
  bootreset();
  fail_options=SHENG_EFI_BAD_STATE;
  assert(sheng_handoff(&io,&r)==fail_options);
  assert(!starts&&unloads==1);
  bootreset();
  fail_gate=SHENG_EFI_BAD_STATE;
  assert(sheng_handoff(&io,&r)==fail_gate);
  assert(!starts&&unloads==1);
  bootreset();
  fail_restore=SHENG_EFI_BAD_STATE;
  sheng_handoff(&io,&r);
  assert(!free_tree&&r.TreeRetained);
  bootreset();
  fail_unload=SHENG_EFI_BAD_STATE;
  sheng_handoff(&io,&r);
  assert(!free_tree&&r.TreeRetained);
}
static UINT64 read_error;
static UINTN read_left,consumed;
static int short_read,trailing,consume_fail;
static UINT64 read_model(void *c,UINTN *n,void *buffer) {
  UINTN want=*n;
  (void)c;
  if(read_error)return read_error;
  if(read_left) {*n=want>read_left?read_left:want;
  if(short_read&&*n)(*n)--;
  read_left-=*n;
  memset(buffer,0x5a,*n);
  }
  else *n=trailing?1:0;
  return 0;
}
static int consume_model(void*c,const void*b,UINTN n,UINT64 pos){(void)c;
assert(pos==consumed);
assert(((const UINT8*)b)[0]==0x5a);
consumed+=n;
return !consume_fail;
}
static void stream_tests(void) {
  UINT8 buffer[4];
  SHENG_STREAM_IO io={0,read_model,consume_model};
  read_left=10;
  consumed=0;
  assert(!sheng_fixed_stream(&io,10,buffer,4));
  assert(consumed==10&&!read_left);
  read_left=10;
  consumed=0;
  short_read=1;
  assert(sheng_fixed_stream(&io,10,buffer,4)==(SHENG_EFI_ERROR_BIT|31));
  short_read=0;
  read_left=10;
  consumed=0;
  trailing=1;
  assert(sheng_fixed_stream(&io,10,buffer,4)==(SHENG_EFI_ERROR_BIT|33));
  trailing=0;
  read_error=SHENG_EFI_ERROR_BIT|7;
  assert(sheng_fixed_stream(&io,10,buffer,4)==read_error);
  read_error=0;
  read_left=10;
  consumed=0;
  consume_fail=1;
  assert(sheng_fixed_stream(&io,10,buffer,4)==(SHENG_EFI_ERROR_BIT|7));
  consume_fail=0;
}
static void interfaces_tests(void) {
  UINT8 path[24]={1,4,20,0},guid[16]={0},header[40]={0};
  SHENG_LINUX_ARTIFACT a;
  UINTN i;
  const char *image="\\boot\\Image",*dtb="\\boot\\sheng.dtb",*args="rdinit=/init ro console=tty0 loglevel=4 sheng.diag=1";
  path[20]=0x7f;
  path[21]=0xff;
  path[22]=4;
  assert(sheng_owned_path(path,24,guid));
  path[4]=1;
  assert(!sheng_owned_path(path,24,guid));
  path[4]=0;
  assert(!sheng_owned_path(path,23,guid));
  memset(&a,0,sizeof a);
  a.Revision=1;
  a.StructBytes=sizeof a;
  a.ImageBytes=92420608;
  a.DtbBytes=144735;
  a.FatBytes=134217728;
  a.PackedBytes=1024;
  a.PackedSpanBytes=4096;
  memset(a.ImageSha256,1,32);
  memset(a.DtbSha256,1,32);
  memset(a.FatSha256,1,32);
  memset(a.PackedSha256,1,32);
  for(i=0;image[i];i++)a.ImagePath[i]=(UINT8)image[i];
  for(i=0;dtb[i];i++)a.DtbPath[i]=(UINT8)dtb[i];
  for(i=0;args[i];i++)a.CommandLine[i]=(UINT8)args[i];
  a.CommandLineBytes=(UINT32)((i+1)*2);
  assert(sheng_artifact_valid(&a));
  a.CommandLineBytes-=2;
  assert(!sheng_artifact_valid(&a));
  a.CommandLineBytes+=2;
  reset();
  e.Header.PackedBase=0xa8000000;
  e.Header.PackedSpanBytes=8192;
  assert(sheng_check_mailbox(&e.Header,&a,0x314b44524e584e55ULL,0xa8000150,4096));
  assert(!sheng_check_mailbox(&e.Header,&a,0x314b44524e584e55ULL,0xa8000150,8192));
  /* A real UEFI header checksum with CRC field zeroed during calculation. */
  header[0]=0x44;
  header[12]=40;
  {UINT32 crc=sheng_crc32(header,40);
  header[16]=(UINT8)crc;
  header[17]=(UINT8)(crc>>8);
  header[18]=(UINT8)(crc>>16);
  header[19]=(UINT8)(crc>>24);
  }
  assert(sheng_table_crc(header,40,0x44,24));
  header[30]=1;
  assert(!sheng_table_crc(header,40,0x44,24));
}
int main(int argc,char **argv){
  evidence_tests();
  map_tests();
  fd_handoff_map_tests();
  adjacent_bank_map_tests();
  fdt_tests();
  fdt_live_request_tests();
  fdt_live_metadata_tests();
  handoff_tests();
  stream_tests();
  interfaces_tests();
  if(argc==2){FILE *f=fopen(argv[1],"rb");
  UINT8 *actual=malloc(SHENG_LINUX_MAX_FDT);
  size_t n;
  assert(f&&actual);
  n=fread(actual,1,SHENG_LINUX_MAX_FDT,f);
  assert(!ferror(f)&&feof(f));
  fclose(f);
    assert(sheng_parse_fdt(actual,n,0,&linux_dt,&error));
    assert(linux_dt.DynamicCmaCount==1);
    assert(linux_dt.ReservedCount>0);
    free(actual);
    puts("PASS actual matching mainline DTB production-parser gate");
    }
  puts("PASS runtime evidence/FDT/map/rmtfs/CMA, fixed stream/table/path and one-shot cleanup models");
  return 0;
}
