/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "ShengLinuxLaunch.h"
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include "generated/ShengLinuxArtifact.h"
EFI_STATUS EFIAPI ShengLinuxLaunchDxeEntry(EFI_HANDLE ImageHandle,EFI_SYSTEM_TABLE *SystemTable) {
  STATIC SHENG_LINUX_DIAGNOSTICS diagnostics;
  EFI_STATUS status;
  (VOID)SystemTable;
  status=ShengLinuxLaunch(ImageHandle,&mShengLinuxArtifact,&diagnostics);
  DEBUG((DEBUG_ERROR,"SHENGLINUX terminal returned status %r; manual power exit\n",status));
  /* This profile deliberately has no BDS. Do not return into dispatcher/BDS,
   * unload our image or retry after uncertain child/FDT cleanup. The precise
   * error remains on the screen. Hardware long-power exit remains available. */
  CpuDeadLoop();
  return status;
}
