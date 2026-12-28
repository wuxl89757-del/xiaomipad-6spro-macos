/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Bounded parsing/containment policy shared verbatim by DXE and native models. */
#include "ShengLinuxPolicy.h"
static UINT32 be32(const UINT8 *p) { return ((UINT32)p[0]<<24)|((UINT32)p[1]<<16)|((UINT32)p[2]<<8)|p[3];
}
static UINT64 be64(const UINT8 *p) { return ((UINT64)be32(p)<<32)|be32(p+4);
}
static UINT32 le32(const UINT8 *p) { return p[0]|((UINT32)p[1]<<8)|((UINT32)p[2]<<16)|((UINT32)p[3]<<24);
}
static UINT64 le64(const UINT8 *p) { return le32(p)|((UINT64)le32(p+4)<<32);
}
static int same(const void *a,const void *b,UINTN n) { const UINT8 *x=a,*y=b;
while(n--)if(*x++!=*y++)return 0;
return 1;
}
static void clear(void *p,UINTN n) { UINT8 *q=p;
while(n--)*q++=0;
}
static int bad(SHENG_POLICY_ERROR *e,UINT32 code,UINT32 index,UINT64 base,UINT64 end) {
  if(e){e->Code=code;
  e->Index=index;
  e->Base=base;
  e->End=end;
  e->Detail=0;
  }return 0;
}
static int bad_detail(SHENG_POLICY_ERROR *error, UINT32 code, UINT32 index, UINT64 base, UINT64 end, const char *detail) {
  bad(error, code, index, base, end);
  if(error)error->Detail=detail;
  return 0;
}
static int bad_fdt(SHENG_POLICY_ERROR *error, UINT32 depth, UINT64 offset, UINT64 value, const char *detail) {
  return bad_detail(error, ShengPolicyFdt, depth, offset, value, detail);
}
static int extent(UINT64 b,UINT64 n,SHENG_RANGE *r) { if(!n||n>SHENG_U64_MAX-b)return 0;
r->Base=b;
r->End=b+n;
return 1;
}
static int overlap(SHENG_RANGE a,SHENG_RANGE b) { return a.Base<b.End&&b.Base<a.End;
}
static int ascii(const UINT8 *p,UINTN n,const char *s) { UINTN i=0;
while(s[i]){if(i>=n||p[i]!=(UINT8)s[i])return 0;
i++;
}return i<n&&p[i]==0;
}
static int u16ascii(const UINT16 *p,UINTN n,const char *s) { UINTN i=0;
while(s[i]){if(i>=n||p[i]!=(UINT8)s[i])return 0;
i++;
}return i<n&&p[i]==0;
}
static int nonzero(const UINT8 *p,UINTN n) { UINT8 v=0;
while(n--)v|=*p++;
return v!=0;
}

int sheng_artifact_valid(const SHENG_LINUX_ARTIFACT *a) {
  static const char args[]="rdinit=/init ro console=tty0 loglevel=4 sheng.diag=1";
  return a&&a->Revision==1&&a->StructBytes==sizeof(*a)&&!a->Reserved&&
    a->ImageBytes==92420608ULL&&a->DtbBytes==144735ULL&&
    a->FatBytes>=a->ImageBytes+a->DtbBytes&&a->FatBytes<=1073741824ULL&&!(a->FatBytes&511)&&
    a->PackedBytes>=24&&a->PackedBytes<=199229440ULL&&
    a->PackedSpanBytes==((a->PackedBytes+4095)&~4095ULL)&&a->PackedSpanBytes<=268435456ULL&&
    nonzero(a->ImageSha256,32)&&nonzero(a->DtbSha256,32)&&nonzero(a->FatSha256,32)&&nonzero(a->PackedSha256,32)&&
    u16ascii(a->ImagePath,32,"\\boot\\Image")&&u16ascii(a->DtbPath,32,"\\boot\\sheng.dtb")&&
    u16ascii(a->CommandLine,128,args)&&a->CommandLineBytes==sizeof(args)*2;
}

int sheng_evidence_valid(const void *data,UINTN bytes,UINTN matches,UINT64 x0,SHENG_POLICY_ERROR *error) {
  const SHENG_LIVE_MEMORY_EVIDENCE *e=data;
  const SHENG_MEMORY_HEADER *h;
  UINTN i,j;
  SHENG_RANGE r,s;
  if(!data||((UINTN)data&7)||matches!=1||bytes<80)return bad(error,ShengPolicyEvidence,0,0,bytes);
  h=&e->Header;
  if(h->Magic!=SHENG_MEMORY_MAGIC||h->Revision!=1||h->HeaderBytes!=80||h->Flags!=15||h->Reserved||
     h->DescriptorBytes!=40||!h->PreparedCount||h->PreparedCount>127||
     h->TotalBytes!=80+h->PreparedCount*40||bytes!=h->TotalBytes||
     !h->BankCount||h->BankCount>128||h->ReservationCount>128||h->PolicyFlags>3)
    return bad(error,ShengPolicyEvidence,0,0,bytes);
  if(h->LiveFdtBase!=x0||(x0&3)||h->LiveFdtBytes<40||h->LiveFdtBytes>SHENG_LINUX_MAX_FDT||
     !extent(x0,h->LiveFdtBytes,&r)||!extent(h->PackedBase,h->PackedSpanBytes,&s)||
     ((h->PackedBase|h->PackedSpanBytes)&4095)||h->PackedSpanBytes>268439552ULL||overlap(r,s))
    return bad(error,ShengPolicyBounds,0,x0,h->LiveFdtBytes);
  if(!((h->Bank1LowEnd==0x8bb300000ULL&&!(h->PolicyFlags&1))||
       ((h->Bank1LowEnd==0x8b9d00000ULL||h->Bank1LowEnd==0x8b8700000ULL)&&(h->PolicyFlags&1))))
    return bad(error,ShengPolicyEvidence,0,h->Bank1LowEnd,h->PolicyFlags);
  for(i=0;i<h->PreparedCount;i++) {
    const SHENG_MEMORY_REGION *d=&e->Regions[i];
    if(!extent(d->Base,d->Length,&r)||((d->Base|d->Length)&4095)||d->MemoryType>14||d->ResourceType>6||d->HobOption>4)
      return bad(error,ShengPolicyBounds,(UINT32)i,d->Base,d->Length);
    for(j=0;j<i;j++) {
      if(!extent(e->Regions[j].Base,e->Regions[j].Length,&s)||overlap(r,s))
        return bad(error,ShengPolicyEvidence,(UINT32)i,r.Base,r.End);
    }
  }
  return 1;
}

int sheng_check_mailbox(const SHENG_MEMORY_HEADER *h,const SHENG_LINUX_ARTIFACT *a,UINT64 magic,UINT64 base,UINT64 span) {
  UINT64 end;
  if(magic!=0x314b44524e584e55ULL||!base||span!=a->PackedSpanBytes||span>SHENG_U64_MAX-base)return 0;
  end=base+span;
  if(end>SHENG_U64_MAX-4095)return 0;
  return h->PackedBase==(base&~4095ULL)&&h->PackedSpanBytes==((end+4095)&~4095ULL)-h->PackedBase&&a->PackedBytes<=span;
}

static int add_range(SHENG_RANGE *a,UINT32 *n,UINT64 base,UINT64 size) {
  if(!size)return 1;
  if(*n>=128||!extent(base,size,&a[*n]))return 0;
  (*n)++;
  return 1;
}
typedef struct {
  const UINT8 *Name,*Reg,*Size,*Compatible;
  UINT32 NameBytes,RegBytes,SizeBytes,CompatibleBytes;
  UINT32 AddressCells,SizeCells;
  int Enabled,ReservedRoot,ReservedChild,Memory,Reusable,NoMap,Children;
} NODE;

int sheng_parse_fdt(const void *data,UINTN bytes,int live,SHENG_FDT_RANGES *out,SHENG_POLICY_ERROR *error) {
  const UINT8 *p=data;
  UINT32 total,off,sz,strings,stringsz,rs,rsend,at,token,n,nameoff,depth=0;
  NODE stack[32];
  int ended=0,root=0,resroot=0;
  UINTN i,j;
  UINT64 high=0;
  if(!p||!out||bytes<40||bytes>SHENG_LINUX_MAX_FDT)return bad(error,ShengPolicyFdt,0,0,bytes);
  clear(out,sizeof(*out));
  clear(stack,sizeof stack);
  total=be32(p+4);
  off=be32(p+8);
  strings=be32(p+12);
  rs=be32(p+16);
  stringsz=be32(p+32);
  sz=be32(p+36);
  if(be32(p)!=0xd00dfeedU||total<40||total>bytes||be32(p+20)!=17||be32(p+24)>17||
     off<40||(off&3)||off>total||sz>total-off||strings<40||strings>total||stringsz>total-strings||
     rs<40||(rs&7)||rs>total||overlap((SHENG_RANGE){off,(UINT64)off+sz},(SHENG_RANGE){strings,(UINT64)strings+stringsz}))
    return bad(error,ShengPolicyFdt,0,0,total);
  out->TotalBytes=total;
  rsend=rs;
  for(;;) {
    UINT64 base,size;
    if(rsend>total||total-rsend<16)return bad(error,ShengPolicyFdt,0,rs,rsend);
    base=be64(p+rsend);
    size=be64(p+rsend+8);
    rsend+=16;
    if(!base&&!size)break;
    if(!add_range(out->Reserved,&out->ReservedCount,base,size))return bad(error,ShengPolicyCount,0,base,size);
  }
  if(overlap((SHENG_RANGE){rs,rsend},(SHENG_RANGE){off,(UINT64)off+sz})||
     overlap((SHENG_RANGE){rs,rsend},(SHENG_RANGE){strings,(UINT64)strings+stringsz}))return bad(error,ShengPolicyFdt,0,rs,rsend);
  at=off;
  while(at<off+sz) {
    NODE *d;
    if(off+sz-at<4)return bad(error,ShengPolicyFdt,0,at,0);
    token=be32(p+at);
    at+=4;
    if(token==1) {
      UINT32 start=at;
      if(ended||depth==32)return bad(error,ShengPolicyFdt,depth,at,0);
      while(at<off+sz&&p[at])at++;
      if(at==off+sz)return bad(error,ShengPolicyFdt,depth,start,at);
      d=&stack[depth];
      clear(d,sizeof(*d));
      d->Name=p+start;
      d->NameBytes=at-start+1;
      d->AddressCells=2;
      d->SizeCells=1;
      d->Enabled=depth?stack[depth-1].Enabled:1;
      if(depth) {stack[depth-1].Children=1;
      d->AddressCells=stack[depth-1].AddressCells;
      d->SizeCells=stack[depth-1].SizeCells;
      }
      else {if(root++||p[start])return bad(error,ShengPolicyFdt,0,start,at);
      }
      d->ReservedRoot=depth==1&&ascii(d->Name,d->NameBytes,"reserved-memory");
      d->ReservedChild=depth>=2&&(stack[depth-1].ReservedRoot||(!live&&stack[depth-1].ReservedChild));
      d->Memory=depth==1&&(ascii(d->Name,d->NameBytes,"memory")||
        (d->NameBytes>7&&same(d->Name,"memory@",7)));
      depth++;
      at=(at+1+3)&~3U;
      if(at>off+sz)return bad(error,ShengPolicyFdt,0,at,0);
    } else if(token==3) {
      const UINT8 *name,*value;
      UINT32 value_offset;
      if(!depth||ended||off+sz-at<8)return bad_fdt(error,depth,at,0,"property header");
      d=&stack[depth-1];
      if(d->Children)return bad_fdt(error,depth,at,0,"property after child");
      n=be32(p+at);
      nameoff=be32(p+at+4);
      value_offset=at+8;
      if(n>off+sz-value_offset)return bad_fdt(error,depth,value_offset,n,"property value bounds");
      if(nameoff>=stringsz)return bad_fdt(error,depth,value_offset,nameoff,"property name offset");
      name=p+strings+nameoff;
      value=p+value_offset;
      for(i=nameoff;i<stringsz&&p[strings+i];i++){}
      if(i==stringsz)return bad_fdt(error,depth,nameoff,stringsz,"property name terminator");
      at=(value_offset+n+3)&~3U;
      if(at>off+sz)return bad_fdt(error,depth,value_offset,n,"property padding");
      /* Live FDT supplies the same memory nodes consumed by SEC. The
       * rest of the live tree only needs structurally valid tokens. */
      if(live&&depth!=1&&!d->Memory&&!d->ReservedRoot&&!d->ReservedChild)continue;
      if(ascii(name,stringsz-nameoff,"status")) {
        if(ascii(value,n,"disabled"))d->Enabled=0;
        else if(!ascii(value,n,"okay")&&!ascii(value,n,"ok"))return bad_fdt(error,depth,value_offset,n,"status");
      } else if(ascii(name,stringsz-nameoff,"#address-cells")) {if(n!=4)return bad_fdt(error,depth,value_offset,n,"#address-cells");
      d->AddressCells=be32(value);
      }
      else if(ascii(name,stringsz-nameoff,"#size-cells")) {if(n!=4)return bad_fdt(error,depth,value_offset,n,"#size-cells");
      d->SizeCells=be32(value);
      }
      else if(ascii(name,stringsz-nameoff,"reg")) {if(d->Reg)return bad_fdt(error,depth,value_offset,n,"duplicate reg");
      d->Reg=value;
      d->RegBytes=n;
      }
      else if(ascii(name,stringsz-nameoff,"size")) {d->Size=value;
      d->SizeBytes=n;
      }
      else if(ascii(name,stringsz-nameoff,"compatible")) {d->Compatible=value;
      d->CompatibleBytes=n;
      }
      else if(ascii(name,stringsz-nameoff,"reusable")) {if(n)return bad_fdt(error,depth,value_offset,n,"reusable");
      d->Reusable=1;
      }
      else if(ascii(name,stringsz-nameoff,"no-map")) {if(n)return bad_fdt(error,depth,value_offset,n,"no-map");
      d->NoMap=1;
      }
    } else if(token==2) {
      NODE *parent;
      if(!depth||ended)return bad(error,ShengPolicyFdt,0,at,0);
      d=&stack[--depth];
      parent=depth?&stack[depth-1]:0;
      if(!depth&&(d->AddressCells!=2||d->SizeCells!=2))return bad_fdt(error,0,at,0,"root cells");
      if(d->ReservedRoot) {resroot++;
      if(d->AddressCells!=2||d->SizeCells!=2)return bad_fdt(error,depth,at,0,"reserved-memory cells");
      }
      if(d->Enabled&&(d->Memory||d->ReservedChild)) {
        if(!parent||parent->AddressCells!=2||parent->SizeCells!=2)return bad_fdt(error,depth,at,0,"range parent cells");
        if(d->Reg) {
          if(d->RegBytes%16)return bad_fdt(error,depth,at,d->RegBytes,"reg cells");
          for(i=0;i<d->RegBytes;i+=16) {
            UINT64 b=be64(d->Reg+i),z=be64(d->Reg+i+8);
            if(!add_range(d->Memory?out->Banks:out->Reserved,d->Memory?&out->BankCount:&out->ReservedCount,b,z))
              return bad(error,ShengPolicyCount,depth,b,z);
          }
        } else if(d->ReservedChild&&d->Size) {
          if(live) {
            /* SEC counts assigned ranges. A size-only child requests a future
             * allocation, and alloc-ranges is a placement constraint. */
            if(!parent->ReservedRoot||d->SizeBytes!=8||!be64(d->Size)||(d->NoMap&&d->Reusable))
              return bad(error,ShengPolicyReservation,depth,at,d->SizeBytes);
          } else {
            if(!ascii(d->Name,d->NameBytes,"linux,cma")||!d->Reusable||d->NoMap||
               !ascii(d->Compatible,d->CompatibleBytes,"shared-dma-pool")||
               !((d->SizeBytes==8&&be64(d->Size))||(d->SizeBytes==4&&be32(d->Size))))
              return bad(error,ShengPolicyReservation,depth,at,0);
            out->DynamicCmaCount++;
          }
        }
      }
    } else if(token==9) {if(depth||!root||ended)return bad(error,ShengPolicyFdt,depth,at,0);
    ended=1;
    }
    else if(token!=4||ended)return bad(error,ShengPolicyFdt,depth,at,token);
  }
  if(!ended||!resroot||resroot>1||(live&&!out->BankCount))return bad(error,ShengPolicyFdt,0,0,0);
  for(i=0;i<out->BankCount;i++) {
    SHENG_RANGE r=out->Banks[i];
    if(live&&!((r.Base>=0x80000000ULL&&r.End<=0x100000000ULL)||(r.Base>=0x880000000ULL&&r.End<=0x1000000000ULL)))return bad(error,ShengPolicyBank,(UINT32)i,r.Base,r.End);
    if(r.Base>=0x880000000ULL)high+=r.End-r.Base;
    for(j=0;j<i;j++)if(overlap(r,out->Banks[j]))return bad(error,ShengPolicyBank,(UINT32)i,r.Base,r.End);
  }
  if(live&&high<0x40000000ULL)return bad(error,ShengPolicyBank,0,0,high);
  return 1;
}

int sheng_linux_usable(UINT32 type,UINT64 attributes) {
  return (attributes&8)&&(type==1||type==2||type==3||type==4||type==7||type==9||type==14);
}
static UINT64 bank_coverage_end(const SHENG_FDT_RANGES *live, SHENG_RANGE range) {
  UINT64 cursor=range.Base;
  /* An EFI descriptor can span adjacent live FDT bank entries. Require
   * continuous coverage, regardless of the order of the bank entries. */
  while(cursor<range.End) {
    UINT64 next=cursor;
    for(UINTN i=0;i<live->BankCount;i++) {
      const SHENG_RANGE *bank=&live->Banks[i];
      if(bank->Base<=cursor&&bank->End>next)next=bank->End;
    }
    if(next==cursor)break;
    cursor=next;
  }
  return cursor;
}
static UINT64 source_coverage_end(const SHENG_LIVE_MEMORY_EVIDENCE *e,SHENG_RANGE r) {
  UINT64 at=r.Base;
  UINTN i;
  while(at<r.End) {
    UINT64 end=at;
    for(i=0;i<e->Header.PreparedCount;i++) {
      const SHENG_MEMORY_REGION *d=&e->Regions[i];
      SHENG_RANGE s;
      if(d->ResourceType==0&&sheng_linux_usable(d->MemoryType,8)&&extent(d->Base,d->Length,&s)&&s.Base<=at&&s.End>end)end=s.End;
    }
    if(end==at)break;
    at=end;
  }
  return at;
}
int sheng_check_map(const SHENG_LIVE_MEMORY_EVIDENCE *e,const SHENG_FDT_RANGES *live,const SHENG_FDT_RANGES *linux_dt,
                    const SHENG_EFI_REGION *map,UINTN count,SHENG_POLICY_ERROR *error) {
  SHENG_RANGE r,s,cuts[7];
  UINTN i,j;
  UINTN cut_count=0;
  if(!e||!live||!linux_dt||!map||!count||count>1024||!live->BankCount||live->BankCount>128||
     live->ReservedCount>128||linux_dt->ReservedCount>128||!e->Header.PreparedCount||e->Header.PreparedCount>127||
     live->BankCount!=e->Header.BankCount||live->ReservedCount!=e->Header.ReservationCount)
    return bad(error,ShengPolicyCount,0,0,count);
  cuts[cut_count++]=(SHENG_RANGE){0xd0000000,0xd0010000};
  cuts[cut_count++]=(SHENG_RANGE){0xd4d00000,0xd8000000};
  cuts[cut_count++]=(SHENG_RANGE){0xf3800000,0xff800000};
  cuts[cut_count++]=(SHENG_RANGE){e->Header.Bank1LowEnd,0x8c0000000ULL};
  if(e->Header.PolicyFlags&1)cuts[cut_count++]=(SHENG_RANGE){0xe7cb0000,0xf3800000};
  if(!extent(e->Header.LiveFdtBase,e->Header.LiveFdtBytes,&cuts[cut_count++])||
     !extent(e->Header.PackedBase,e->Header.PackedSpanBytes,&cuts[cut_count++]))return bad(error,ShengPolicyBounds,0,0,0);
  for(i=cut_count-2;i<cut_count;i++) {
    UINT64 covered=bank_coverage_end(live,cuts[i]);
    if(covered<cuts[i].End)return bad_detail(error,ShengPolicyBank,0,covered,cuts[i].End,"boot input DRAM banks");
  }
  for(i=0;i<count;i++) {
    UINT64 covered;
    if(!extent(map[i].Base,map[i].Length,&r)||((map[i].Base|map[i].Length)&4095)||map[i].Type>14)return bad(error,ShengPolicyMap,(UINT32)i,map[i].Base,map[i].Length);
    for(j=0;j<i;j++) {if(!extent(map[j].Base,map[j].Length,&s)||overlap(r,s))return bad(error,ShengPolicyMap,(UINT32)i,r.Base,r.End);
    }
    if(!sheng_linux_usable(map[i].Type,map[i].Attributes))continue;
    covered=bank_coverage_end(live,r);
    if(covered<r.End)return bad_detail(error,ShengPolicyBank,(UINT32)i,covered,r.End,"live DRAM banks");
    covered=source_coverage_end(e,r);
    if(covered<r.End)return bad_detail(error,ShengPolicyBank,(UINT32)i,covered,r.End,"SEC prepared RAM");
    for(j=0;j<live->ReservedCount;j++)if(overlap(r,live->Reserved[j]))return bad(error,ShengPolicyReservation,(UINT32)i,live->Reserved[j].Base,live->Reserved[j].End);
    for(j=0;j<linux_dt->ReservedCount;j++)if(overlap(r,linux_dt->Reserved[j]))return bad(error,ShengPolicyReservation,(UINT32)i,linux_dt->Reserved[j].Base,linux_dt->Reserved[j].End);
    for(j=0;j<cut_count;j++)if(overlap(r,cuts[j]))return bad(error,ShengPolicyReservation,(UINT32)i,cuts[j].Base,cuts[j].End);
  }
  return 1;
}
int sheng_owned_path(const void *bytes,UINTN size,const UINT8 guid[16]) {
  const UINT8 *p=bytes;
  return p&&size==24&&p[0]==1&&p[1]==4&&p[2]==20&&!p[3]&&same(p+4,guid,16)&&p[20]==0x7f&&p[21]==0xff&&p[22]==4&&!p[23];
}
UINT32 sheng_crc32(const void *data,UINTN bytes) {
  const UINT8 *p=data;
  UINT32 c=0xffffffffU;
  UINTN i;
  while(bytes--){c^=*p++;
  for(i=0;i<8;i++)c=(c>>1)^((c&1)?0xedb88320U:0);
  }return ~c;
}
int sheng_table_crc(const void *data,UINTN capacity,UINT64 signature,UINT32 minimum) {
  const UINT8 *p=data;
  UINT32 n,expected,c=0xffffffffU,b;
  UINTN i,j;
  if(!p||capacity<24||le64(p)!=signature)return 0;
  n=le32(p+12);
  expected=le32(p+16);
  if(n<minimum||n>capacity||le32(p+20))return 0;
  for(i=0;i<n;i++){b=(i>=16&&i<20)?0:p[i];
  c^=b;
  for(j=0;j<8;j++)c=(c>>1)^((c&1)?0xedb88320U:0);
  }
  return ~c==expected;
}
UINT64 sheng_fixed_stream(const SHENG_STREAM_IO *io,UINT64 expected,void *buffer,UINTN capacity) {
  UINT64 position=0,status;
  UINTN n,want;
  if(!io||!io->Read||!io->Consume||!buffer||!capacity||!expected)return ((UINT64)1<<63)|2;
  while(position<expected) {
    want=(UINTN)((expected-position)>capacity?capacity:expected-position);
    n=want;
    status=io->Read(io->Context,&n,buffer);
    if(status&((UINT64)1<<63))return status;
    if(n!=want)return ((UINT64)1<<63)|31;
    /* EFI_END_OF_FILE */
    if(!io->Consume(io->Context,buffer,n,position))return ((UINT64)1<<63)|7;
    position+=n;
  }
  n=1;
  status=io->Read(io->Context,&n,buffer);
  if(status&((UINT64)1<<63))return status;
  return n?(((UINT64)1<<63)|33):0;
  /* EFI_COMPROMISED_DATA for trailing bytes */
}
