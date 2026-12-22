/** @file
  The variable store VariableRuntimeDxe works on (SiliconNT docs/design/firmware.md).

  The loader has read the variable file into memory. The constructor takes the
  newest valid slot of it, puts its variables into runtime memory and tells the
  driver through PcdEmuVariableNvStoreReserved to go on from there. Without a file,
  or without a valid slot, the store is empty.

  When the driver has put its services into the runtime services table, the
  hand-over variable that tells Windows where the store is gets written.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>

#include <Library/AppleDTLib.h>
#include <Library/DebugLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/Variable.h>

#include "FillVariableStore.h"
#include "../../Drivers/AnsBlockIoDxe/siliconnt-drivers/uefivar/core/uefivar.h"

STATIC
VOID
EFIAPI
WriteHandoff (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_GUID                Guid = UEFIVAR_HANDOFF_GUID;
  struct uefivar_handoff  Handoff;
  VOID                    *Interface;
  EFI_STATUS              Status;

  // The event is also signaled when it is made, before there are services
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiVariableArchProtocolGuid, NULL, &Interface))) {
    return;
  }

  gBS->CloseEvent (Event);

  Handoff.address = PcdGet64 (PcdEmuVariableNvStoreReserved);
  Handoff.size    = PcdGet32 (PcdVariableStoreSize);
  Status          = gRT->SetVariable (UEFIVAR_HANDOFF_NAME, &Guid, UEFIVAR_HANDOFF_ATTRIBUTES, sizeof (Handoff), &Handoff);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "Variables: Windows will not find the store, %s cannot be written: %r\n", UEFIVAR_HANDOFF_NAME, Status));
  }
}

EFI_STATUS
EFIAPI
VariableStoreLibConstructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_PHYSICAL_ADDRESS  Store;
  UINT64                File;
  UINT64                FileSize;
  CONST UINT8           *Body;
  UINT32                BodyLength;
  struct uefivar_next   Next;
  UINTN                 Count;
  VOID                  *Registration;
  EFI_STATUS            Status;

  Status = gBS->AllocatePages (
                  AllocateAnyPages,
                  EfiRuntimeServicesData,
                  EFI_SIZE_TO_PAGES (PcdGet32 (PcdVariableStoreSize)),
                  &Store
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Body       = NULL;
  BodyLength = 0;
  if (RETURN_ERROR (AppleGetUefiVars (AppleGetBootInfo (), &File, &FileSize))) {
    DEBUG ((DEBUG_INFO, "Variables: the loader handed over no file\n"));
  } else {
    ASSERT (FileSize == UEFIVAR_FILE_SIZE);
    Body = uefivar_select ((CONST VOID *)(UINTN)File, &BodyLength, &Next);
    if (Body == NULL) {
      DEBUG ((DEBUG_ERROR, "Variables: neither slot of the file is valid\n"));
    } else {
      DEBUG ((DEBUG_INFO, "Variables: slot %u of the file, number %lu\n", 1 - Next.slot, Next.seq - 1));
    }
  }

  Count = FillVariableStore ((VOID *)(UINTN)Store, PcdGet32 (PcdVariableStoreSize), Body, BodyLength);
  DEBUG ((DEBUG_INFO, "Variables: store at 0x%lx, %u variables\n", Store, (UINT32)Count));

  Status = PcdSet64S (PcdEmuVariableNvStoreReserved, Store);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  EfiCreateProtocolNotifyEvent (&gEfiVariableArchProtocolGuid, TPL_CALLBACK, WriteHandoff, NULL, &Registration);
  return EFI_SUCCESS;
}
