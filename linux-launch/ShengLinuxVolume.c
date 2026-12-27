/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Narrow derivative of core24d Volume.c read-only file access. See NOTICE.runtime. */
#include "ShengLinuxLaunch.h"
#include <Library/BaseCryptLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Guid/FileInfo.h>
#include <Protocol/SimpleFileSystem.h>
static CONST EFI_GUID ram_guid={0xa9c6827c,0x1bd8,0x410c,{0x88,0x5a,0xc4,0x65,0x00,0xf7,0xd8,0x36}};
#define IO_BYTES 65536U
typedef struct { EFI_FILE_PROTOCOL *File;
VOID *Sha;
VOID *Copy;
} FILE_STREAM;
static UINT64 file_read(void *opaque,UINTN *n,void *buffer) {
  FILE_STREAM *stream=opaque;
  return stream->File->Read(stream->File,n,buffer);
}
static int file_consume(void *opaque,const void *buffer,UINTN n,UINT64 position) {
  FILE_STREAM *stream=opaque;
  if(!Sha256Update(stream->Sha,buffer,n))return 0;
  if(stream->Copy)CopyMem((UINT8*)stream->Copy+(UINTN)position,buffer,n);
  return 1;
}
static EFI_STATUS hash_memory(CONST VOID *base,UINT64 bytes,CONST UINT8 expected[32]) {
  UINT8 digest[32];
  VOID *sha;
  UINTN n;
  CONST UINT8 *p=base;
  EFI_STATUS s=EFI_DEVICE_ERROR;
  sha=AllocatePool(Sha256GetContextSize());
  if(!sha)return EFI_OUT_OF_RESOURCES;
  if(!Sha256Init(sha))goto done;
  while(bytes){n=(UINTN)(bytes>IO_BYTES?IO_BYTES:bytes);
  if(!Sha256Update(sha,p,n))goto done;
  p+=n;
  bytes-=n;
  }
  if(Sha256Final(sha,digest))s=CompareMem(digest,expected,32)?EFI_CRC_ERROR:EFI_SUCCESS;
done:FreePool(sha);
return s;
}
EFI_STATUS ShengLinuxVolume(SHENG_LINUX_CONTEXT *c) {
  EFI_STATUS s;
  EFI_HANDLE *handles=NULL;
  UINTN count=0,i,matches=0;
  VOID *buffer=NULL,*sha=NULL;
  UINT8 digest[32];
  UINT64 pos;
  UINT32 media;
  s=hash_memory((CONST VOID*)(UINTN)c->PackedSource,c->Artifact->PackedBytes,c->Artifact->PackedSha256);
  if(EFI_ERROR(s))return s;
  s=gBS->LocateHandleBuffer(ByProtocol,&gEfiBlockIoProtocolGuid,NULL,&count,&handles);
  if(EFI_ERROR(s))return s;
  if(count>64){FreePool(handles);
  return EFI_COMPROMISED_DATA;
  }
  for(i=0;i<count;i++) {
    EFI_DEVICE_PATH_PROTOCOL *path=NULL;
    EFI_BLOCK_IO_PROTOCOL *block=NULL;
    if(EFI_ERROR(gBS->HandleProtocol(handles[i],&gEfiDevicePathProtocolGuid,(VOID**)&path))||
       !IsDevicePathValid(path,24)||!sheng_owned_path(path,GetDevicePathSize(path),(CONST UINT8*)&ram_guid))continue;
    if(!EFI_ERROR(gBS->HandleProtocol(handles[i],&gEfiBlockIoProtocolGuid,(VOID**)&block))){matches++;
    c->RamHandle=handles[i];
    c->Block=block;
    }
  }
  FreePool(handles);
  if(matches!=1)return EFI_NOT_FOUND;
  if(!c->Block||!c->Block->ReadBlocks||!c->Block->Media||!c->Block->Media->MediaPresent||!c->Block->Media->ReadOnly||
     c->Block->Media->RemovableMedia||c->Block->Media->LogicalPartition||c->Block->Media->BlockSize!=512||
     c->Block->Media->IoAlign!=1||c->Block->Media->WriteCaching||
     c->Block->Media->LastBlock>=SHENG_U64_MAX/512||
     (c->Block->Media->LastBlock+1)*512!=c->Artifact->FatBytes)return EFI_COMPROMISED_DATA;
  media=c->Block->Media->MediaId;
  buffer=AllocatePool(IO_BYTES);
  sha=AllocatePool(Sha256GetContextSize());
  if(!buffer||!sha){s=EFI_OUT_OF_RESOURCES;
  goto done;
  }
  if(!Sha256Init(sha)){s=EFI_DEVICE_ERROR;
  goto done;
  }
  for(pos=0;pos<c->Artifact->FatBytes;) {
    UINTN n=(UINTN)((c->Artifact->FatBytes-pos)>IO_BYTES?IO_BYTES:c->Artifact->FatBytes-pos);
    s=c->Block->ReadBlocks(c->Block,media,pos/512,n,buffer);
    if(EFI_ERROR(s))goto done;
    if(!Sha256Update(sha,buffer,n)){s=EFI_DEVICE_ERROR;
    goto done;
    }pos+=n;
  }
  if(!Sha256Final(sha,digest)){s=EFI_DEVICE_ERROR;
  goto done;
  }
  if(CompareMem(digest,c->Artifact->FatSha256,32)){s=EFI_CRC_ERROR;
  goto done;
  }
  for(i=0;i<3;i++) {
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs=NULL;
    s=gBS->HandleProtocol(c->RamHandle,&gEfiSimpleFileSystemProtocolGuid,(VOID**)&fs);
    if(!EFI_ERROR(s)&&fs&&fs->OpenVolume)break;
    s=gBS->ConnectController(c->RamHandle,NULL,NULL,FALSE);
    if(EFI_ERROR(s)&&s!=EFI_ALREADY_STARTED)goto done;
  }
  {EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs=NULL;
  s=gBS->HandleProtocol(c->RamHandle,&gEfiSimpleFileSystemProtocolGuid,(VOID**)&fs);
  if(!EFI_ERROR(s)&&(!fs||!fs->OpenVolume))s=EFI_UNSUPPORTED;
  }
done:if(buffer)FreePool(buffer);
if(sha)FreePool(sha);
return s;
}
EFI_STATUS ShengLinuxReadFile(SHENG_LINUX_CONTEXT *c,CONST UINT16 *path,UINT64 expected,CONST UINT8 sha_expected[32],VOID **copy) {
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs=NULL;
  EFI_FILE_PROTOCOL *root=NULL,*file=NULL;
  EFI_STATUS s;
  UINTN info_bytes=512;
  UINT64 info_storage[64];
  EFI_FILE_INFO *info=(EFI_FILE_INFO*)info_storage;
  FILE_STREAM stream;
  SHENG_STREAM_IO io;
  VOID *buffer=NULL,*sha=NULL,*data=NULL;
  UINT8 digest[32];
  if(copy)*copy=NULL;
  if(!path||!expected||expected>1073741824ULL)return EFI_INVALID_PARAMETER;
  s=gBS->HandleProtocol(c->RamHandle,&gEfiSimpleFileSystemProtocolGuid,(VOID**)&fs);
  if(EFI_ERROR(s))return s;
  if(!fs||!fs->OpenVolume)return EFI_UNSUPPORTED;
  s=fs->OpenVolume(fs,&root);
  if(EFI_ERROR(s))return s;
  if(!root||!root->Open||!root->Close){if(root&&root->Close)root->Close(root);
  return EFI_UNSUPPORTED;
  }
  s=root->Open(root,&file,(CHAR16*)path,EFI_FILE_MODE_READ,0);
  root->Close(root);
  root=NULL;
  if(EFI_ERROR(s))return s;
  if(!file||!file->GetInfo||!file->Read||!file->Close){if(file&&file->Close)file->Close(file);
  return EFI_UNSUPPORTED;
  }
  s=file->GetInfo(file,&gEfiFileInfoGuid,&info_bytes,info);
  if(EFI_ERROR(s))goto done;
  if(info_bytes<SIZE_OF_EFI_FILE_INFO+2||info_bytes>sizeof info_storage||info->Size<SIZE_OF_EFI_FILE_INFO+2||info->Size>info_bytes||info->FileSize!=expected||(info->Attribute&EFI_FILE_DIRECTORY)) {s=EFI_COMPROMISED_DATA;
  goto done;
  }
  buffer=AllocatePool(IO_BYTES);
  sha=AllocatePool(Sha256GetContextSize());
  if(copy)data=AllocatePool((UINTN)expected);
  if(!buffer||!sha||(copy&&!data)){s=EFI_OUT_OF_RESOURCES;
  goto done;
  }
  if(!Sha256Init(sha)){s=EFI_DEVICE_ERROR;
  goto done;
  }
  stream=(FILE_STREAM){file,sha,data};
  io=(SHENG_STREAM_IO){&stream,file_read,file_consume};
  s=(EFI_STATUS)sheng_fixed_stream(&io,expected,buffer,IO_BYTES);
  if(EFI_ERROR(s))goto done;
  if(!Sha256Final(sha,digest)){s=EFI_DEVICE_ERROR;
  goto done;
  }
  if(CompareMem(digest,sha_expected,32)){s=EFI_CRC_ERROR;
  goto done;
  }
  if(copy){*copy=data;
  data=NULL;
  }s=EFI_SUCCESS;
done:if(file)file->Close(file);
if(buffer)FreePool(buffer);
if(sha)FreePool(sha);
if(data)FreePool(data);
return s;
}
