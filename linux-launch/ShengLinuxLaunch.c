/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Fixed Linux-only derivative of core24d Boot.c/Inject.c; see NOTICE.runtime. */
#include "ShengLinuxLaunch.h"
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Guid/Fdt.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/Security.h>
#include <Protocol/Security2.h>
static SHENG_LINUX_CONTEXT context;

EFI_STATUS ShengLinuxTree(SHENG_LINUX_CONTEXT *c) {
  EFI_STATUS s;
  UINTN i,matches=0;
  if(!sheng_parse_fdt(c->DtbFile,(UINTN)c->Artifact->DtbBytes,0,&c->Linux,&c->Diag->Policy))return EFI_COMPROMISED_DATA;
  if(c->Linux.TotalBytes!=c->Artifact->DtbBytes)return EFI_COMPROMISED_DATA;
  s=ShengLinuxMemoryCheck(c);
  if(EFI_ERROR(s))return s;
  for(i=0;i<gST->NumberOfTableEntries;i++)if(CompareGuid(&gST->ConfigurationTable[i].VendorGuid,&gFdtTableGuid)) {
    matches++;
    c->HadOldFdt=TRUE;
    c->OldFdt=gST->ConfigurationTable[i].VendorTable;
  }
  if(matches>1)return EFI_COMPROMISED_DATA;
  c->TreePages=EFI_SIZE_TO_PAGES((UINTN)c->Artifact->DtbBytes);
  s=gBS->AllocatePages(AllocateAnyPages,EfiACPIReclaimMemory,c->TreePages,&c->Tree);
  if(EFI_ERROR(s)){c->Tree=0;
  c->TreePages=0;
  return s;
  }
  ZeroMem((VOID*)(UINTN)c->Tree,EFI_PAGES_TO_SIZE(c->TreePages));
  CopyMem((VOID*)(UINTN)c->Tree,c->DtbFile,(UINTN)c->Artifact->DtbBytes);
  s=gBS->InstallConfigurationTable(&gFdtTableGuid,(VOID*)(UINTN)c->Tree);
  if(EFI_ERROR(s)){gBS->FreePages(c->Tree,c->TreePages);
  c->Tree=0;
  c->TreePages=0;
  return s;
  }
  c->TreeInstalled=TRUE;
  return ShengLinuxUpdateCrc(gST);
}
static UINT64 load_image(void *opaque,void **child) {
  SHENG_LINUX_CONTEXT *c=opaque;
  EFI_DEVICE_PATH_PROTOCOL *path;
  EFI_STATUS s;
  EFI_SECURITY_ARCH_PROTOCOL *security=NULL;
  EFI_SECURITY2_ARCH_PROTOCOL *security2=NULL;
  s=gBS->LocateProtocol(&gEfiSecurityArchProtocolGuid,NULL,(VOID**)&security);
  if(EFI_ERROR(s))return s;
  s=gBS->LocateProtocol(&gEfiSecurity2ArchProtocolGuid,NULL,(VOID**)&security2);
  if(EFI_ERROR(s))return s;
  if(!security||!security->FileAuthenticationState||!security2||!security2->FileAuthentication)return EFI_SECURITY_VIOLATION;
  path=FileDevicePath(c->RamHandle,(CHAR16*)c->Artifact->ImagePath);
  if(!path)return EFI_OUT_OF_RESOURCES;
  *child=NULL;
  s=gBS->LoadImage(FALSE,c->Parent,path,NULL,0,(EFI_HANDLE*)child);
  FreePool(path);
  ShengLinuxNote(c,7,s,L"LoadImage verified file path");
  return s;
}
static int loaded_path(CONST EFI_DEVICE_PATH_PROTOCOL *path,CONST UINT16 *expected) {
  UINTN n=0,bytes;
  CONST FILEPATH_DEVICE_PATH *file=(CONST FILEPATH_DEVICE_PATH*)path;
  while(n<32&&expected[n])n++;
  if(n==32)return 0;
  bytes=4+(n+1)*2;
  if(!path||!IsDevicePathValid(path,256)||GetDevicePathSize(path)!=bytes+4||
     DevicePathType(path)!=MEDIA_DEVICE_PATH||DevicePathSubType(path)!=MEDIA_FILEPATH_DP||DevicePathNodeLength(path)!=bytes)return 0;
  return CompareMem(file->PathName,expected,(n+1)*2)==0&&IsDevicePathEnd(NextDevicePathNode(path));
}
static UINT64 set_options(void *opaque,void *child) {
  SHENG_LINUX_CONTEXT *c=opaque;
  EFI_LOADED_IMAGE_PROTOCOL *loaded=NULL;
  EFI_STATUS s;
  UINT64 base;
  s=gBS->HandleProtocol(child,&gEfiLoadedImageProtocolGuid,(VOID**)&loaded);
  if(EFI_ERROR(s))return s;
  if(!loaded||loaded->SystemTable!=gST||loaded->DeviceHandle!=c->RamHandle||
     !loaded_path(loaded->FilePath,c->Artifact->ImagePath)||!loaded->ImageBase||loaded->ImageSize!=93061120ULL||
     loaded->ImageCodeType!=EfiLoaderCode||loaded->ImageDataType!=EfiLoaderData)return EFI_COMPROMISED_DATA;
  base=(UINT64)(UINTN)loaded->ImageBase;
  if((base&65535)||base>SHENG_U64_MAX-loaded->ImageSize)return EFI_NO_MAPPING;
  loaded->LoadOptions=(VOID*)c->Artifact->CommandLine;
  loaded->LoadOptionsSize=c->Artifact->CommandLineBytes;
  c->Diag->LoadedBase=base;
  c->Diag->LoadedBytes=loaded->ImageSize;
  {CHAR16 line[112];
  UnicodeSPrint(line,sizeof line,L"loaded 0x%lx + %lu; fixed UTF16 options",base,loaded->ImageSize);
  ShengLinuxNote(c,8,EFI_SUCCESS,line);
  }
  return EFI_SUCCESS;
}
static UINT64 final_gate(void *opaque,void *child) {
  SHENG_LINUX_CONTEXT *c=opaque;
  EFI_STATUS s;
  (VOID)child;
  s=ShengLinuxMemoryCheck(c);
  if(EFI_ERROR(s))return s;
  s=ShengLinuxSystemTable(gST);
  if(EFI_ERROR(s))return s;
  if(!gST->ConOut||!gST->ConOut->OutputString||gST->ConsoleOutHandle!=c->GopHandle||
     gST->ConOut!=gST->StdErr||gST->StandardErrorHandle!=c->GopHandle||!gST->FirmwareVendor||
     !c->TreeInstalled)return EFI_COMPROMISED_DATA;
  return EFI_SUCCESS;
}
static UINT64 start_image(void *opaque,void *child,void **exit_data) {
  SHENG_LINUX_CONTEXT *c=opaque;
  UINTN bytes=0;
  EFI_STATUS s;
  CHAR16 line[96];
  ShengLinuxNote(c,9,EFI_SUCCESS,L"StartImage once; Linux entry unconfirmed");
  s=gBS->StartImage(child,&bytes,(CHAR16**)exit_data);
  UnicodeSPrint(line,sizeof line,L"StartImage returned; ExitData %lu bytes",(UINT64)bytes);
  ShengLinuxNote(c,10,s,line);
  if(*exit_data&&bytes>=2&&bytes<=4096&&!(bytes&1)) {
    CHAR16 bounded[81];
    UINTN i,n=bytes/2;
    if(n>80)n=80;
    for(i=0;i<n;i++){CHAR16 ch=((CHAR16*)*exit_data)[i];
    if(!ch)break;
    bounded[i]=(ch>=32&&ch<127)?ch:L'?';
    }bounded[i]=0;
    ShengLinuxNote(c,10,s,bounded);
  }
  return s;
}
static UINT64 unload_image(void *opaque,void *child) {(VOID)opaque;
return gBS->UnloadImage(child);
}
static UINT64 restore_tree(void *opaque) {
  SHENG_LINUX_CONTEXT *c=opaque;
  EFI_STATUS s;
  if(!c->TreeInstalled)return EFI_SUCCESS;
  s=gBS->InstallConfigurationTable(&gFdtTableGuid,c->HadOldFdt?c->OldFdt:NULL);
  if(EFI_ERROR(s))return s;
  c->TreeInstalled=FALSE;
  return ShengLinuxUpdateCrc(gST);
}
static void free_tree(void *opaque) {
  SHENG_LINUX_CONTEXT *c=opaque;
  if(c->Tree&&!c->TreeInstalled) {
    EFI_STATUS s=gBS->FreePages(c->Tree,c->TreePages);
    if(EFI_ERROR(s)){c->Diag->TreeRetained=1;
    ShengLinuxNote(c,10,s,L"DTB FreePages failed; allocation retained");
    }
    else {c->Tree=0;
    c->TreePages=0;
    }
  }
}
static void free_exit(void *opaque,void *data) {(VOID)opaque;
FreePool(data);
}

EFI_STATUS ShengLinuxLaunch(EFI_HANDLE parent,CONST SHENG_LINUX_ARTIFACT *artifact,SHENG_LINUX_DIAGNOSTICS *diag) {
  STATIC BOOLEAN attempted=FALSE;
  SHENG_LINUX_CONTEXT *c=&context;
  EFI_STATUS s;
  SHENG_HANDOFF_RESULT result;
  SHENG_HANDOFF_IO io;
  if(!diag)return EFI_INVALID_PARAMETER;
  if(attempted)return EFI_ALREADY_STARTED;
  attempted=TRUE;
  ZeroMem(diag,sizeof(*diag));
  ZeroMem(c,sizeof(*c));
  c->Parent=parent;
  c->Artifact=artifact;
  c->Diag=diag;
  s=ShengLinuxSystemTable(gST);
  if(EFI_ERROR(s)){ShengLinuxEarlyGop(c);
  ShengLinuxNote(c,0,s,L"system table");
  return s;
  }
  s=ShengLinuxConsole(c,gST);
  if(EFI_ERROR(s)){ShengLinuxNote(c,0,s,L"genuine GOP text console");
  ShengLinuxFallback(c,0,s);
  return s;
  }
  ShengLinuxNote(c,0,EFI_SUCCESS,L"console / vendor / CRC; touch absent");
  if(!sheng_artifact_valid(artifact)){s=EFI_INVALID_PARAMETER;
  ShengLinuxNote(c,1,s,L"compiled artifact contract");
  return s;
  }
  s=ShengLinuxMemoryStart(c);
  if(EFI_ERROR(s))return s;
  ShengLinuxNote(c,1,EFI_SUCCESS,L"SEC live evidence / x0 / map");
  s=ShengLinuxVolume(c);
  ShengLinuxNote(c,4,s,L"owned read-only RAM / packed + FAT SHA256");
  if(EFI_ERROR(s))return s;
  s=ShengLinuxReadFile(c,artifact->ImagePath,artifact->ImageBytes,artifact->ImageSha256,NULL);
  ShengLinuxNote(c,5,s,L"raw EFI Image SHA256");
  if(EFI_ERROR(s))return s;
  s=ShengLinuxReadFile(c,artifact->DtbPath,artifact->DtbBytes,artifact->DtbSha256,&c->DtbFile);
  ShengLinuxNote(c,5,s,L"matching mainline DTB SHA256");
  if(EFI_ERROR(s))return s;
  s=ShengLinuxTree(c);
  FreePool(c->DtbFile);
  c->DtbFile=NULL;
  ShengLinuxNote(c,6,s,L"DTB reservations / configuration table");
  if(EFI_ERROR(s)) {
    EFI_STATUS restore=(EFI_STATUS)restore_tree(c);
    if(!EFI_ERROR(restore))free_tree(c);
    else {diag->TreeRetained=1;
    ShengLinuxNote(c,10,restore,L"FDT restore failed; pages retained");
    }
    return s;
  }
  io=(SHENG_HANDOFF_IO){c,load_image,set_options,final_gate,start_image,unload_image,restore_tree,free_tree,free_exit};
  s=(EFI_STATUS)sheng_handoff(&io,&result);
  diag->TreeRetained|=result.TreeRetained;
  if(EFI_ERROR(s)&&result.Stage<9)ShengLinuxNote(c,result.Stage,s,L"handoff stopped before StartImage");
  if(result.TreeRetained)ShengLinuxNote(c,10,EFI_ERROR((EFI_STATUS)result.RestoreStatus)?(EFI_STATUS)result.RestoreStatus:(EFI_STATUS)result.UnloadStatus,L"cleanup uncertain; DTB pages retained");
  else ShengLinuxNote(c,10,s,L"returned; child unloaded / FDT restored");
  return s;
}
