/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "ShengLinuxHandoff.h"
UINT64 sheng_handoff(const SHENG_HANDOFF_IO *io,SHENG_HANDOFF_RESULT *r) {
  void *child=0,*exit_data=0;
  UINT64 status;
  if(!io||!r||!io->Load||!io->Options||!io->FinalGate||!io->Start||!io->Unload||!io->Restore||!io->FreeTree||!io->FreeExit)return SHENG_EFI_BAD_STATE;
  r->Result=r->UnloadStatus=r->RestoreStatus=0;
  r->Stage=7;
  r->TreeRetained=0;
  status=io->Load(io->Context,&child);
  if(!(status&SHENG_EFI_ERROR_BIT)) {
    if(!child)status=SHENG_EFI_BAD_STATE;
    else {r->Stage=8;
    status=io->Options(io->Context,child);
    }
    if(!(status&SHENG_EFI_ERROR_BIT))status=io->FinalGate(io->Context,child);
    if(!(status&SHENG_EFI_ERROR_BIT)){r->Stage=9;
    status=io->Start(io->Context,child,&exit_data);
    }
  }
  r->Result=status;
  if(exit_data)io->FreeExit(io->Context,exit_data);
  if(child)r->UnloadStatus=io->Unload(io->Context,child);
  r->RestoreStatus=io->Restore(io->Context);
  if(!(r->UnloadStatus&SHENG_EFI_ERROR_BIT)&&!(r->RestoreStatus&SHENG_EFI_ERROR_BIT))io->FreeTree(io->Context);
  else r->TreeRetained=1;
  return status;
}
