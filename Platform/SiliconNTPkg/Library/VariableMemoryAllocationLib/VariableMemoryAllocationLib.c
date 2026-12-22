/** @file
  MemoryAllocationLib for VariableRuntimeDxe alone.

  When the variable store is full, the driver tidies it up through a buffer from
  AllocatePool(), also after ExitBootServices(), when there are no boot services
  to allocate from. This library then gives it memory set aside at boot. The driver
  has one such buffer at a time and allocates nothing else at that stage, so there
  is one block, and FreePool() has nothing to do.

  Before ExitBootServices() everything comes from the boot services, as in
  UefiMemoryAllocationLib. Only the functions the driver and its libraries call
  are here.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>

#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeLib.h>

//
// The driver asks for what the tidied store will hold with the new variable in it,
// and one byte. More than this never fits into the store.
//
#define RUNTIME_BLOCK_SIZE  (PcdGet32 (PcdVariableStoreSize) + PcdGet32 (PcdMaxVariableSize))

STATIC VOID  *mRuntimeBlock;

STATIC
VOID
EFIAPI
ConvertRuntimeBlock (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EfiConvertPointer (0, &mRuntimeBlock);
}

STATIC
VOID *
Allocate (
  IN EFI_MEMORY_TYPE  Type,
  IN UINTN            Size
  )
{
  VOID  *Buffer;

  if (EfiAtRuntime ()) {
    return Size <= RUNTIME_BLOCK_SIZE ? mRuntimeBlock : NULL;
  }

  return EFI_ERROR (gBS->AllocatePool (Type, Size, &Buffer)) ? NULL : Buffer;
}

EFI_STATUS
EFIAPI
VariableMemoryAllocationLibConstructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_EVENT  Event;

  mRuntimeBlock = Allocate (EfiRuntimeServicesData, RUNTIME_BLOCK_SIZE);
  if (mRuntimeBlock == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  return gBS->CreateEvent (EVT_SIGNAL_VIRTUAL_ADDRESS_CHANGE, TPL_NOTIFY, ConvertRuntimeBlock, NULL, &Event);
}

VOID *
EFIAPI
AllocatePool (
  IN UINTN  AllocationSize
  )
{
  return Allocate (EfiBootServicesData, AllocationSize);
}

VOID *
EFIAPI
AllocateRuntimePool (
  IN UINTN  AllocationSize
  )
{
  return Allocate (EfiRuntimeServicesData, AllocationSize);
}

VOID *
EFIAPI
AllocateZeroPool (
  IN UINTN  AllocationSize
  )
{
  VOID  *Buffer;

  Buffer = AllocatePool (AllocationSize);
  return Buffer == NULL ? NULL : ZeroMem (Buffer, AllocationSize);
}

VOID *
EFIAPI
AllocateRuntimeZeroPool (
  IN UINTN  AllocationSize
  )
{
  VOID  *Buffer;

  Buffer = AllocateRuntimePool (AllocationSize);
  return Buffer == NULL ? NULL : ZeroMem (Buffer, AllocationSize);
}

VOID *
EFIAPI
AllocateCopyPool (
  IN UINTN       AllocationSize,
  IN CONST VOID  *Buffer
  )
{
  VOID  *Copy;

  Copy = AllocatePool (AllocationSize);
  return Copy == NULL ? NULL : CopyMem (Copy, Buffer, AllocationSize);
}

VOID *
EFIAPI
AllocateRuntimeCopyPool (
  IN UINTN       AllocationSize,
  IN CONST VOID  *Buffer
  )
{
  VOID  *Copy;

  Copy = AllocateRuntimePool (AllocationSize);
  return Copy == NULL ? NULL : CopyMem (Copy, Buffer, AllocationSize);
}

VOID
EFIAPI
FreePool (
  IN VOID  *Buffer
  )
{
  EFI_STATUS  Status;

  if (!EfiAtRuntime ()) {
    Status = gBS->FreePool (Buffer);
    ASSERT_EFI_ERROR (Status);
  }
}

STATIC
VOID *
Reallocate (
  IN EFI_MEMORY_TYPE  Type,
  IN UINTN            OldSize,
  IN UINTN            NewSize,
  IN VOID             *OldBuffer  OPTIONAL
  )
{
  VOID  *Buffer;

  Buffer = Allocate (Type, NewSize);
  if ((Buffer != NULL) && (OldBuffer != NULL)) {
    CopyMem (Buffer, OldBuffer, MIN (OldSize, NewSize));
    FreePool (OldBuffer);
  }

  return Buffer;
}

VOID *
EFIAPI
ReallocatePool (
  IN UINTN  OldSize,
  IN UINTN  NewSize,
  IN VOID   *OldBuffer  OPTIONAL
  )
{
  return Reallocate (EfiBootServicesData, OldSize, NewSize, OldBuffer);
}

VOID *
EFIAPI
ReallocateRuntimePool (
  IN UINTN  OldSize,
  IN UINTN  NewSize,
  IN VOID   *OldBuffer  OPTIONAL
  )
{
  return Reallocate (EfiRuntimeServicesData, OldSize, NewSize, OldBuffer);
}
