#!/usr/bin/env python3
"""Anchored, bridge-only firmware profile and same-SEC-instance evidence hooks.
SPDX-License-Identifier: BSD-2-Clause-Patent
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
from prepare_linux_payload import require, file_sha

ROOT=Path(__file__).resolve().parents[1]
BOARD='Platforms/Xiaomi/shengPkg'
MEMORY=BOARD+'/Library/MemoryMapLib'
PLATFORM=BOARD+'/Library/PlatformSecLib'
SEC_SOURCE='Silicon/Silicium/SiliciumPkg/Sec/Sec.c'
INIT_SOURCE='Silicon/Silicium/SiliciumPkg/Library/MemoryInitPeiLib/MemoryInitPei.c'
DSCS=[BOARD+'/sheng.dsc','Silicon/Qualcomm/KailuaPkg/KailuaPkg.dsc.inc',
      'Silicon/Qualcomm/QcomPkg/QcomPkg.dsc.inc','Silicon/Silicium/SiliciumPkg/SiliciumPkg.dsc.inc']
SEC='SiliciumPkg/Sec/Sec.inf'
SECURITY='MdeModulePkg/Universal/SecurityStubDxe/SecurityStubDxe.inf'
LAUNCH='shengPkg/ShengLinuxLaunch/ShengLinuxLaunchDxe.inf'
MODULES=[
 'MdeModulePkg/Core/Dxe/DxeMain.inf','MdeModulePkg/Universal/PCD/Dxe/Pcd.inf',
 'MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf','ArmPkg/Drivers/CpuDxe/CpuDxe.inf',
 'ArmPkg/Drivers/ArmGicDxe/ArmGicDxe.inf','EmbeddedPkg/MetronomeDxe/MetronomeDxe.inf',
 'ArmPkg/Drivers/TimerDxe/TimerDxe.inf','MdeModulePkg/Universal/DevicePathDxe/DevicePathDxe.inf',SECURITY,
 'SiliciumPkg/Drivers/SimpleFbDxe/SimpleFbDxe.inf','MdeModulePkg/Universal/HiiDatabaseDxe/HiiDatabaseDxe.inf',
 'MdeModulePkg/Universal/Console/GraphicsConsoleDxe/GraphicsConsoleDxe.inf',
 'UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.inf',
 'MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf',
 'MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf','FatPkg/EnhancedFatDxe/Fat.inf',LAUNCH]


def replace(text,old,new,label):
    require(text.count(old)==1,'staging anchor differs: '+label)
    return text.replace(old,new)


def strip_components(text):
    output=[];skip=False
    for line in text.splitlines(keepends=True):
        if line.lstrip().startswith('['):skip=line.strip().lower().startswith('[components')
        if not skip:output.append(line)
    return ''.join(output)


def component_paths(text):
    values=[];active=False
    for line in text.splitlines():
        if line.lstrip().startswith('['):active=line.strip().lower().startswith('[components')
        if active:
            match=re.match(r'\s*([^#\s|{}]+\.inf)(?:\s*\{|\s*$)',line)
            if match:values.append(match[1])
    return values


def security_override(text):
    start=text.index('  '+SECURITY+' {');end=text.index('\n  }',start)+len('\n  }')
    block=text[start:end]
    require('!if $(ENABLE_SECUREBOOT) == 1' in block and 'NULL|SecurityPkg/Library/DxeImageVerificationLib/DxeImageVerificationLib.inf' in block,'inherited image verifier override missing')
    return block


def components(security):
    output='\n[Components]\n  '+SEC+' {\n    <LibraryClasses>\n      NULL|MdeModulePkg/Library/LzmaCustomDecompressLib/LzmaCustomDecompressLib.inf\n  }\n'
    for path in MODULES:
        if path==SECURITY:output+=security+'\n'
        elif path=='MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf':
            output+='  '+path+' {\n    <LibraryClasses>\n      DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf\n      ReportStatusCodeLib|MdePkg/Library/BaseReportStatusCodeLibNull/BaseReportStatusCodeLibNull.inf\n  }\n'
        else:output+='  '+path+'\n'
    return output


def fdf():
    attributes='''FvAlignment = 8
ERASE_POLARITY = 1
MEMORY_MAPPED = TRUE
STICKY_WRITE = TRUE
LOCK_CAP = TRUE
LOCK_STATUS = TRUE
WRITE_DISABLED_CAP = TRUE
WRITE_ENABLED_CAP = TRUE
WRITE_STATUS = TRUE
WRITE_LOCK_CAP = TRUE
WRITE_LOCK_STATUS = TRUE
READ_DISABLED_CAP = TRUE
READ_ENABLED_CAP = TRUE
READ_STATUS = TRUE
READ_LOCK_CAP = TRUE
READ_LOCK_STATUS = TRUE
'''
    infs=''.join('  INF '+path+'\n' for path in MODULES)
    return '''# Isolated fixed Linux bridge. SPDX-License-Identifier: BSD-2-Clause-Patent
[FD.SILICIUM_UEFI]
BaseAddress = $(FD_BASE)|gArmTokenSpaceGuid.PcdFdBaseAddress
Size = $(FD_SIZE)|gArmTokenSpaceGuid.PcdFdSize
ErasePolarity = 1
BlockSize = 0x1000
NumBlocks = $(FD_BLOCKS)
0x00000000|$(FD_SIZE)
gArmTokenSpaceGuid.PcdFvBaseAddress|gArmTokenSpaceGuid.PcdFvSize
FV = FVMAIN_COMPACT
[FV.FvMain]
FvNameGuid = CD8D4C84-20AD-4073-8A28-3400FAE05941
BlockSize = 0x1000
NumBlocks = 0
'''+attributes+'\nAPRIORI DXE {\n'+infs+'}\n'+infs+'''
[FV.FVMAIN_COMPACT]
'''+attributes+'''
  INF SiliciumPkg/Sec/Sec.inf
  FILE FV_IMAGE = 9E21FD93-9C72-4c15-8C4B-E77F1DB2D792 {
    SECTION GUIDED EE4E5898-3914-4259-9D6E-DC7BD79403CF PROCESSING_REQUIRED = TRUE {
      SECTION FV_IMAGE = FVMAIN
    }
  }
!include SiliciumPkg/Common.fdf.inc
'''


EVIDENCE_GETTER=r'''
// Bridge-only evidence. These statics and the MMU consumer are linked into SEC.
VOID
ShengMarkPreparedMemoryConsumed (CONST EFI_MEMORY_REGION_DESCRIPTOR *Descriptors, UINT8 Count)
{
  mShengConsumed = mPreparedCount != 0 && mPreparedCount <= SHENG_MEMORY_MAX_REGIONS &&
                   Descriptors == mPrepared && Count == mPreparedCount;
}

BOOLEAN
ShengGetPreparedMemoryEvidence (OUT SHENG_LIVE_MEMORY_EVIDENCE *Evidence)
{
  if (Evidence == NULL || !mShengConsumed || !mShengPackedMailbox || mPreparedCount == 0 ||
      mPreparedCount > SHENG_MEMORY_MAX_REGIONS || mShengEvidence.Flags !=
      (SHENG_MEMORY_LIVE_PREPARED | SHENG_MEMORY_PACKED_MAILBOX)) { return FALSE; }
  ZeroMem (Evidence, sizeof (*Evidence));
  Evidence->Header = mShengEvidence;
  for (UINTN I = 0; I < mPreparedCount; I++) {
    CONST EFI_MEMORY_REGION_DESCRIPTOR *D = &mPrepared[I];
    if (D->Length == 0 || D->Address > MAX_UINT64 - D->Length) { return FALSE; }
    Evidence->Regions[I].Base = D->Address;
    Evidence->Regions[I].Length = D->Length;
    Evidence->Regions[I].ResourceAttributes = (UINT64)D->ResourceAttribute;
    Evidence->Regions[I].MemoryType = (UINT32)D->MemoryType;
    Evidence->Regions[I].ResourceType = (UINT32)D->ResourceType;
    Evidence->Regions[I].HobOption = (UINT32)D->HobOption;
    Evidence->Regions[I].ArmAttributes = (UINT32)D->ArmAttributes;
  }
  return TRUE;
}
'''

PUBLISHER=r'''
// HOB services exist only after SEC InitializeMemory/MemoryPeim succeeded.
VOID
ShengPublishLiveMemoryEvidence (VOID)
{
  STATIC SHENG_LIVE_MEMORY_EVIDENCE Evidence;
  STATIC CONST EFI_GUID Guid = SHENG_LIVE_MEMORY_EVIDENCE_GUID;
  if (!ShengGetPreparedMemoryEvidence (&Evidence)) {
    DEBUG ((DEBUG_ERROR, "LINUX: no consumed live packed memory evidence\n"));
    return;
  }
  Evidence.Header.Flags |= SHENG_MEMORY_MAP_CONSUMED | SHENG_MEMORY_MMU_OK;
  if (BuildGuidDataHob (&Guid, &Evidence, Evidence.Header.TotalBytes) == NULL) {
    DEBUG ((DEBUG_ERROR, "LINUX: memory evidence HOB allocation failed\n"));
  }
}
'''


def patch_memory(text):
    text=replace(text,'#include "ShengMemoryMap.h"\n','#include "ShengMemoryMap.h"\n#include "ShengLinuxMemoryEvidence.h"\n','memory wire header')
    text=replace(text,'''  {"FD Reserved", 0xA7000000, 0x00100000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK},
  {"UEFI FD", 0xA7100000, 0x00300000, AddMem, SYS_MEM, SYS_MEM_CAP, BsData, WRITE_BACK},
''','''  // Keep the ABL handoff and UEFI FD mapped while reserving their pages in the EFI memory map.
  {"FD Reserved", 0xA7000000, 0x00100000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},
  {"UEFI FD", 0xA7100000, 0x00300000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK},
''','ABL handoff and firmware reservations')
    # The pinned mainline DTB assigns this range to RMTFS even if ABL disabled MPSS.
    text=replace(text,'      (MpssDisabled && D.Address == 0xccd00000 && AsciiStrCmp (D.Name, "rmtfs-region@ccd00000") == 0) ||\n',
                 '','keep the fixed mainline RMTFS reservation')
    text=replace(text,'STATIC UINTN mPreparedCount;','STATIC UINTN mPreparedCount;\nSTATIC BOOLEAN mShengPackedMailbox, mShengConsumed;\nSTATIC SHENG_MEMORY_HEADER mShengEvidence;','memory state')
    text=replace(text,'  mPreparedCount = 0;\n','  mPreparedCount = 0;\n  mShengPackedMailbox = FALSE;\n  mShengConsumed = FALSE;\n  ZeroMem (&mShengEvidence, sizeof (mShengEvidence));\n','prepare reset')
    old='    Range->Base = Mailbox[1];\n    Range->End = Mailbox[1] + Mailbox[2];\n    return Range->Base < Range->End && Range->End <= MAX_UINT64 - SHENG_PAGE_MASK;'
    new='    Range->Base = Mailbox[1];\n    Range->End = Mailbox[1] + Mailbox[2];\n    mShengPackedMailbox = Range->Base < Range->End && Range->End <= MAX_UINT64 - SHENG_PAGE_MASK;\n    return mShengPackedMailbox;'
    text=replace(text,old,new,'mailbox path observation')
    text=replace(text,'  UINT64 HighBankBytes = 0;','  UINTN EvidenceBankCount = FreeCount;\n  UINT64 HighBankBytes = 0;','original bank count')
    text=replace(text,'  mPreparedCount = Count;','''  mPreparedCount = Count;
  if (mShengPackedMailbox && Count != 0 && Count <= SHENG_MEMORY_MAX_REGIONS) {
    mShengEvidence.Magic = SHENG_MEMORY_MAGIC;
    mShengEvidence.Revision = SHENG_MEMORY_REVISION;
    mShengEvidence.HeaderBytes = SHENG_MEMORY_HEADER_BYTES;
    mShengEvidence.TotalBytes = SHENG_MEMORY_HEADER_BYTES + (UINT32)Count * SHENG_MEMORY_REGION_BYTES;
    mShengEvidence.Flags = SHENG_MEMORY_LIVE_PREPARED | SHENG_MEMORY_PACKED_MAILBOX;
    mShengEvidence.LiveFdtBase = (UINT64)(UINTN)Fdt;
    mShengEvidence.LiveFdtBytes = Total;
    // Inputs[0] is the existing page-rounded reservation, not the raw mailbox length.
    mShengEvidence.PackedBase = Inputs[0].Base;
    mShengEvidence.PackedSpanBytes = Inputs[0].End - Inputs[0].Base;
    mShengEvidence.Bank1LowEnd = SHENG_BANK1_LOW_END;
    mShengEvidence.PolicyFlags = (SHENG_RESERVE_E7CB_GAP ? SHENG_MEMORY_RESERVE_E7CB : 0) |
                                 (SHENG_RECLAIM_ABL_FREE ? SHENG_MEMORY_RECLAIM_ABL_FREE : 0);
    mShengEvidence.BankCount = (UINT32)EvidenceBankCount;
    mShengEvidence.ReservationCount = (UINT32)ReservedCount;
    mShengEvidence.PreparedCount = (UINT32)Count;
    mShengEvidence.DescriptorBytes = SHENG_MEMORY_REGION_BYTES;
  }''','completed prepare snapshot')
    return text+EVIDENCE_GETTER


def stage(uefi,core,launcher,generated,lock):
    uefi,core,launcher,generated=map(Path,(uefi,core,launcher,generated))
    for root,anchors in ((uefi,lock['source_anchors']),(core,lock['core_anchors'])):
        for name,digest in anchors.items():
            path=root/name
            require(path.is_file() and hashlib.sha256(path.read_text(encoding='utf-8').encode()).hexdigest()==digest,'source anchor differs: '+name)
    require((launcher/'ShengLinuxLaunchDxe.inf').is_file() and generated.is_file(),'fixed launcher/generated metadata missing')
    for name,digest in lock['shared_abi_sha256'].items():
        require((launcher/name).is_file() and file_sha(launcher/name)==digest,'frozen shared ABI differs: '+name)
    for path in launcher.glob('ShengLinux*'):
        if path.is_file() and path.suffix in ('.c','.h','.inf'):
            code=re.sub(r'/\*.*?\*/|//[^\n]*','',path.read_text(),flags=re.S)
            require(not re.search(r'\b(?:SetVariable|WriteBlocks|ResetSystem|ExitBootServices)\s*\(',code),'forbidden launcher API in '+path.name)
    destination=uefi/BOARD/'ShengLinuxLaunch'
    require(not destination.exists(),'use a fresh bridge checkout')
    edits={}
    policy=security_override((uefi/DSCS[-1]).read_text())
    for name in DSCS:
        text=strip_components((uefi/name).read_text())
        if name==DSCS[0]:
            text=replace(text,'  UniXNULib|UniXNUPkg/Library/UniXNULib/UniXNULib.inf\n','','unused generic boot library')
            text+='\n[Packages]\n  MsCorePkg/MsCorePkg.dec\n  MsGraphicsPkg/MsGraphicsPkg.dec\n'+components(policy)
        edits[name]=text
    edits[BOARD+'/sheng.fdf']=fdf()
    edits[MEMORY+'/MemoryMapLib.c']=patch_memory((uefi/MEMORY/'MemoryMapLib.c').read_text())
    mem_header=(uefi/MEMORY/'ShengMemoryMap.h').read_text()
    pos=mem_header.rfind('#endif');require(pos>=0,'memory header guard anchor differs')
    edits[MEMORY+'/ShengMemoryMap.h']=mem_header[:pos]+'''#include "ShengLinuxMemoryEvidence.h"
BOOLEAN ShengGetPreparedMemoryEvidence (OUT SHENG_LIVE_MEMORY_EVIDENCE *Evidence);
'''+mem_header[pos:]
    inf=(uefi/MEMORY/'MemoryMapLib.inf').read_text()
    edits[MEMORY+'/MemoryMapLib.inf']=replace(inf,'  ShengMemoryMap.h\n','  ShengMemoryMap.h\n  ShengLinuxMemoryEvidence.h\n  ShengLinuxTypes.h\n','memory INF headers')
    platform=(uefi/PLATFORM/'PlatformSec.c').read_text()
    edits[PLATFORM+'/PlatformSec.c']=replace(platform,'#include <Library/PlatformSecLib.h>','#include <Library/PlatformSecLib.h>\n#include <Library/HobLib.h>\n#include <Library/DebugLib.h>','publisher includes')+PUBLISHER
    edits[PLATFORM+'/PlatformSecLib.inf']=(uefi/PLATFORM/'PlatformSecLib.inf').read_text()+'  HobLib\n  DebugLib\n'
    sec=(uefi/SEC_SOURCE).read_text()
    sec=replace(sec,'extern UINT64  gSecEntryArg0;','extern UINT64  gSecEntryArg0;\nextern VOID ShengPublishLiveMemoryEvidence (VOID);','SEC publisher declaration')
    edits[SEC_SOURCE]=replace(sec,'  DEBUG ((EFI_D_WARN, "SEC: memory HOBs done\\n"));','  ShengPublishLiveMemoryEvidence ();\n\n  DEBUG ((EFI_D_WARN, "SEC: memory HOBs done\\n"));','post InitializeMemory publisher')
    init=(uefi/INIT_SOURCE).read_text()
    init=replace(init,'#include <Library/MemoryMapLib.h>','#include <Library/MemoryMapLib.h>\nextern VOID ShengMarkPreparedMemoryConsumed (CONST EFI_MEMORY_REGION_DESCRIPTOR *Descriptors, UINT8 Count);','same-instance consumer declaration')
    edits[INIT_SOURCE]=replace(init,'  // Build Memory Type Info HOB','  ShengMarkPreparedMemoryConsumed (MemoryDescriptor, MemoryDescriptorCount);\n\n  // Build Memory Type Info HOB','actual MMU consumption')
    # All validation/anchor transformations finish before any upstream mutation.
    for name,text in edits.items():(uefi/name).write_text(text,encoding='utf-8',newline='\n')
    for name in ('ShengLinuxMemoryEvidence.h','ShengLinuxTypes.h'):
        shutil.copyfile(launcher/name,uefi/MEMORY/name)
    destination.mkdir()
    for path in launcher.glob('ShengLinux*'):
        if path.is_file() and path.suffix in ('.c','.h','.inf'):shutil.copyfile(path,destination/path.name)
    (destination/'generated').mkdir();shutil.copyfile(generated,destination/'generated/ShengLinuxArtifact.h')
    report=audit(uefi,core,launcher,lock)
    report['staged_source_sha256']={name:file_sha(uefi/name) for name in edits}
    report['evidence_abi']['copied_header_sha256']={name:file_sha(uefi/MEMORY/name) for name in ('ShengLinuxMemoryEvidence.h','ShengLinuxTypes.h')}
    report['generated_artifact_header_sha256']=file_sha(generated)
    report['launcher_source_sha256']={path.name:file_sha(path) for path in destination.glob('ShengLinux*') if path.is_file()}
    return report


def audit(uefi,core,launcher,lock):
    actual=[]
    for name in DSCS:actual+=component_paths((uefi/name).read_text())
    require(actual==[SEC,*MODULES],'bridge component whitelist differs')
    text=(uefi/BOARD/'sheng.fdf').read_text()
    require(re.findall(r'^\s*INF\s+(\S+)',text,re.M)==[*MODULES,*MODULES,SEC],'bridge FDF/APRIORI order differs')
    root=(uefi/DSCS[0]).read_text();require(hashlib.sha256(security_override(root).encode()).hexdigest()==lock['security_override_sha256'],'security component override was changed')
    # Existing mapping/security PCD sections are unchanged above Components;
    # normal BaseCryptLib/OpenSSL selections are not substituted.
    inherited=(uefi/DSCS[-1]).read_text()
    for mapping in ('BaseCryptLib|OpensslPkg/Library/BaseCryptLib/BaseCryptLib.inf','OpensslLib|OpensslPkg/Library/OpensslLib/OpensslLib.inf'):
        require(mapping in inherited,'normal security library mapping missing')
    return {'schema':1,'profile':lock['profile'],'dxe_modules':MODULES,'sec_module':SEC,
            'evidence_abi':{'guid':'F294FC92-2D0F-4BFE-9850-0D3D73314688','magic':0x314d4c53,'revision':1,'header_bytes':80,'region_bytes':40,'max_regions':127,'required_flags':15},
            'security':{'enable_secureboot':1,'conditional_override':security_override(root),'normal_crypto_mappings_preserved':True},
            'firmware_revision':lock['sources']['firmware']['commit'],'core_revision':lock['core']['commit'],
            'no_picker_nvt_dma':True,'hardware_tested':False}


def inventory(uefi,core):
    roots=[uefi,uefi/'Platforms/Xiaomi',uefi/'Mu_Basecore',uefi/'Common/Mu',uefi/'Common/Mu_OEM_Sample',uefi/'Silicon/Qualcomm',uefi/'Silicon/Silicium',core/'package']
    output=[]
    for name in (SEC,*MODULES):
        candidates=[root/name for root in roots if (root/name).is_file()]
        require(len(candidates)==1,'module INF resolution differs: '+name)
        path=candidates[0];text=path.read_text()
        guid=re.search(r'^\s*FILE_GUID\s*=\s*([0-9A-Fa-f-]{36})\s*$',text,re.M)
        kind=re.search(r'^\s*MODULE_TYPE\s*=\s*(\S+)\s*$',text,re.M)
        require(guid and kind,'module metadata missing: '+name)
        output.append({'path':name,'guid':guid[1].upper(),'module_type':kind[1],'inf_sha256':file_sha(path)})
    return output


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('uefi','core','launcher','generated','report'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--lock',type=Path,default=ROOT/'input-lock.json')
    args=parser.parse_args();lock=json.loads(args.lock.read_text())
    report=stage(args.uefi,args.core,args.launcher,args.generated,lock)
    report['module_inventory']=inventory(args.uefi,args.core)
    args.report.parent.mkdir(parents=True,exist_ok=True);args.report.write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print('Staged fixed Linux bridge:',len(MODULES),'DXE + SEC; same-instance live-memory evidence only.')
