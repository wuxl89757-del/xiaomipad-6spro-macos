/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Runtime vendor publication follows the narrow convention of UniXNU donor
 * 8ba1bacd firmware/boot-manager/UniXNULaunchDxe.c:103-114. See NOTICE.runtime. */
#include "ShengLinuxLaunch.h"
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PrintLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/SimpleTextOut.h>

EFI_STATUS ShengLinuxUpdateCrc(EFI_SYSTEM_TABLE *t) {
  EFI_STATUS s;
  t->Hdr.CRC32=0;
  s=gBS->CalculateCrc32(t,t->Hdr.HeaderSize,&t->Hdr.CRC32);
  if(EFI_ERROR(s))return s;
  return sheng_table_crc(t,sizeof(*t),EFI_SYSTEM_TABLE_SIGNATURE,sizeof(*t))?EFI_SUCCESS:EFI_CRC_ERROR;
}
EFI_STATUS ShengLinuxSystemTable(EFI_SYSTEM_TABLE *t) {
  EFI_BOOT_SERVICES *b;
  EFI_RUNTIME_SERVICES *r;
  if(!t||!sheng_table_crc(t,sizeof(*t),EFI_SYSTEM_TABLE_SIGNATURE,sizeof(*t)))return EFI_CRC_ERROR;
  b=t->BootServices;
  r=t->RuntimeServices;
  if(!b||b!=gBS||!r||!sheng_table_crc(b,sizeof(*b),EFI_BOOT_SERVICES_SIGNATURE,sizeof(*b))||
     !sheng_table_crc(r,sizeof(*r),EFI_RUNTIME_SERVICES_SIGNATURE,sizeof(*r)))return EFI_CRC_ERROR;
  if(!b->AllocatePool||!b->FreePool||!b->AllocatePages||!b->FreePages||!b->GetMemoryMap||!b->HandleProtocol||
     !b->LocateHandleBuffer||!b->LocateProtocol||!b->ConnectController||!b->InstallConfigurationTable||
     !b->CalculateCrc32||!b->LoadImage||!b->StartImage||!b->UnloadImage||
     !r->GetVariable||!r->SetVariable||!r->GetTime||!r->SetVirtualAddressMap||!r->ConvertPointer||!r->ResetSystem)
    return EFI_UNSUPPORTED;
  if(t->NumberOfTableEntries>1024||(!t->ConfigurationTable&&t->NumberOfTableEntries))return EFI_COMPROMISED_DATA;
  return EFI_SUCCESS;
}
static EFI_STATUS target_gop(SHENG_LINUX_CONTEXT *c) {
  EFI_HANDLE *handles=NULL;
  UINTN count=0,i,matches=0;
  EFI_STATUS s;
  s=gBS->LocateHandleBuffer(ByProtocol,&gEfiGraphicsOutputProtocolGuid,NULL,&count,&handles);
  if(EFI_ERROR(s))return s;
  if(count>64){FreePool(handles);
  return EFI_COMPROMISED_DATA;
  }
  for(i=0;i<count;i++) {
    EFI_DEVICE_PATH_PROTOCOL *path=NULL;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *g=NULL;
    if(EFI_ERROR(gBS->HandleProtocol(handles[i],&gEfiDevicePathProtocolGuid,(VOID**)&path))||
       !IsDevicePathValid(path,24)||!sheng_owned_path(path,GetDevicePathSize(path),(CONST UINT8*)&gEfiGraphicsOutputProtocolGuid))continue;
    if(!EFI_ERROR(gBS->HandleProtocol(handles[i],&gEfiGraphicsOutputProtocolGuid,(VOID**)&g))){matches++;
    c->GopHandle=handles[i];
    c->Gop=g;
    }
  }
  FreePool(handles);
  return matches==1?EFI_SUCCESS:EFI_NOT_FOUND;
}
EFI_STATUS ShengLinuxEarlyGop(SHENG_LINUX_CONTEXT *c) {
  /* A bad ST/RT must still be a stop. Use only a separately validated BS to
   * obtain the existing GOP for the bounded error-only display. */
  if(!gBS||!sheng_table_crc(gBS,sizeof(*gBS),EFI_BOOT_SERVICES_SIGNATURE,sizeof(*gBS))||
     !gBS->LocateHandleBuffer||!gBS->HandleProtocol||!gBS->FreePool)return EFI_CRC_ERROR;
  return target_gop(c);
}
EFI_STATUS ShengLinuxConsole(SHENG_LINUX_CONTEXT *c,EFI_SYSTEM_TABLE *t) {
  EFI_STATUS s;
  EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE mode;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION info;
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *out=NULL;
  UINTN cols,rows,vendor_chars;
  CONST CHAR16 *vendor;
  s=target_gop(c);
  if(EFI_ERROR(s))return s;
  if(!c->Gop->Mode||!c->Gop->Mode->Info||!c->Gop->Blt||!c->Gop->QueryMode||!c->Gop->SetMode||
     c->Gop->Mode->MaxMode!=1||c->Gop->Mode->Mode!=0||!c->Gop->Mode->FrameBufferBase||
     !c->Gop->Mode->FrameBufferSize)return EFI_UNSUPPORTED;
  CopyMem(&mode,c->Gop->Mode,sizeof mode);
  CopyMem(&info,mode.Info,sizeof info);
  s=gBS->ConnectController(c->GopHandle,NULL,NULL,FALSE);
  if(EFI_ERROR(s)&&s!=EFI_ALREADY_STARTED)return s;
  s=gBS->HandleProtocol(c->GopHandle,&gEfiSimpleTextOutProtocolGuid,(VOID**)&out);
  if(EFI_ERROR(s))return s;
  if(c->Gop->Mode->Mode!=mode.Mode||c->Gop->Mode->MaxMode!=mode.MaxMode||
     c->Gop->Mode->FrameBufferBase!=mode.FrameBufferBase||c->Gop->Mode->FrameBufferSize!=mode.FrameBufferSize||
     c->Gop->Mode->SizeOfInfo!=mode.SizeOfInfo||CompareMem(c->Gop->Mode->Info,&info,sizeof info))return EFI_DEVICE_ERROR;
  if(!out||!out->Mode||!out->Reset||!out->OutputString||!out->TestString||!out->QueryMode||!out->SetMode||
     !out->SetAttribute||!out->ClearScreen||!out->SetCursorPosition||!out->EnableCursor||
     out->Mode->MaxMode<=0||out->Mode->Mode<0||out->Mode->Mode>=out->Mode->MaxMode)return EFI_UNSUPPORTED;
  s=out->QueryMode(out,(UINTN)out->Mode->Mode,&cols,&rows);
  if(EFI_ERROR(s)||!cols||!rows)return EFI_DEVICE_ERROR;
  t->ConsoleOutHandle=c->GopHandle;
  t->ConOut=out;
  t->StandardErrorHandle=c->GopHandle;
  t->StdErr=out;
  if(!t->FirmwareVendor) {
    vendor=PcdGetPtr(PcdFirmwareVendor);
    if(!vendor)return EFI_COMPROMISED_DATA;
    for(vendor_chars=0;vendor_chars<128&&vendor[vendor_chars];vendor_chars++){}
    if(!vendor_chars||vendor_chars==128)return EFI_COMPROMISED_DATA;
    t->FirmwareVendor=AllocateRuntimeCopyPool((vendor_chars+1)*sizeof(CHAR16),vendor);
    if(!t->FirmwareVendor)return EFI_OUT_OF_RESOURCES;
  } else {
    for(vendor_chars=0;vendor_chars<128&&t->FirmwareVendor[vendor_chars];vendor_chars++){}
    if(!vendor_chars||vendor_chars==128)return EFI_COMPROMISED_DATA;
  }
  s=ShengLinuxUpdateCrc(t);
  if(EFI_ERROR(s))return s;
  s=out->OutputString(out,L"Sheng RAM Linux bridge\r\n");
  if(EFI_ERROR(s))return s;
  s=ShengLinuxSystemTable(t);
  if(!EFI_ERROR(s))c->ConsoleReady=TRUE;
  return s;
}

/* Small original 5x7 hexadecimal checkpoint alphabet; GOP fallback only.
 * It does not substitute for SimpleTextOutput and cannot permit a launch. */
static CONST UINT8 hexfont[16][7]={
 {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},{30,1,1,14,1,1,30},
 {2,6,10,18,31,2,2},{31,16,16,30,1,1,30},{14,16,16,30,17,17,14},{31,1,2,4,8,8,8},
 {14,17,17,14,17,17,14},{14,17,17,15,1,1,14},{14,17,17,31,17,17,17},{30,17,17,30,17,17,30},
 {14,17,16,16,16,17,14},{30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16}};
VOID ShengLinuxFallback(SHENG_LINUX_CONTEXT *c,UINT32 checkpoint,EFI_STATUS status) {
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL black={0,0,0,0},white={255,255,255,0};
  UINT8 digits[18];
  UINTN i,row,col;
  if(!c->Gop||!c->Gop->Blt||!c->Gop->Mode||!c->Gop->Mode->Info||c->Gop->Mode->Info->HorizontalResolution<400||c->Gop->Mode->Info->VerticalResolution<100)return;
  digits[0]=(UINT8)((checkpoint>>4)&15);
  digits[1]=(UINT8)(checkpoint&15);
  for(i=0;i<16;i++)digits[i+2]=(UINT8)(((UINT64)status>>((15-i)*4))&15);
  c->Gop->Blt(c->Gop,&black,EfiBltVideoFill,0,0,16,16,360,40,0);
  /* Leading L, then two hex checkpoint digits and sixteen status digits. */
  c->Gop->Blt(c->Gop,&white,EfiBltVideoFill,0,0,4,20,3,21,0);
  c->Gop->Blt(c->Gop,&white,EfiBltVideoFill,0,0,4,38,12,3,0);
  for(i=0;i<18;i++)for(row=0;row<7;row++)for(col=0;col<5;col++)if(hexfont[digits[i]][row]&(1U<<(4-col)))
    c->Gop->Blt(c->Gop,&white,EfiBltVideoFill,0,0,20+i*19+(i>1?10:0)+col*3,20+row*3,3,3,0);
}
VOID ShengLinuxNote(SHENG_LINUX_CONTEXT *c,UINT32 checkpoint,EFI_STATUS status,CONST CHAR16 *message) {
  CHAR16 line[160];
  c->Diag->Checkpoint=checkpoint;
  c->Diag->Status=status;
  if(EFI_ERROR(status)&&!EFI_ERROR(c->Diag->FirstFailureStatus)) {
    c->Diag->FirstFailureCheckpoint=checkpoint;
    c->Diag->FirstFailureStatus=status;
  }
  UnicodeSPrint(line,sizeof line,L"L%u %s: %r [0x%lx]\r\n",checkpoint,message,status,(UINT64)status);
  DEBUG((DEBUG_ERROR,"SHENGLINUX L%u: %r (%s)\n",checkpoint,status,message));
  if(c->ConsoleReady)gST->ConOut->OutputString(gST->ConOut,line);
  else ShengLinuxFallback(c,checkpoint,status);
}
