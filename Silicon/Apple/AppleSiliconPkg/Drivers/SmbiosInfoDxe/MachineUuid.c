/** @file
  The UUID of the machine: the one macOS reports, so that Windows reports the same
  (SiliconNT docs/design/firmware.md, "SMBIOS"). SHA-1 comes from BaseCryptLib.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/BaseCryptLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>

#include "MachineUuid.h"

//
// The namespace XNU hashes first: A6DD4CCB-B5E8-4AF5-ACDD-B6DC6A0542B8.
//
STATIC CONST UINT8  mNamespace[] = {
  0xA6, 0xDD, 0x4C, 0xCB, 0xB5, 0xE8, 0x4A, 0xF5, 0xAC, 0xDD, 0xB6, 0xDC, 0x6A, 0x05, 0x42, 0xB8
};

EFI_STATUS
MachineUuid (
  IN  UINT64  UniqueChipId,
  IN  UINT32  ChipId,
  OUT GUID    *Uuid
  )
{
  VOID     *Context;
  BOOLEAN  Hashed;
  UINT8    Digest[SHA1_DIGEST_SIZE];

  Context = AllocatePool (Sha1GetContextSize ());
  if (Context == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  //
  // The two values go in as the tree holds them, which is little-endian: the
  // byte order of the processor.
  //
  Hashed = Sha1Init (Context) &&
           Sha1Update (Context, mNamespace, sizeof (mNamespace)) &&
           Sha1Update (Context, &UniqueChipId, sizeof (UniqueChipId)) &&
           Sha1Update (Context, &ChipId, sizeof (ChipId)) &&
           Sha1Final (Context, Digest);
  FreePool (Context);
  if (!Hashed) {
    return EFI_DEVICE_ERROR;
  }

  //
  // Version 5 (name-based, SHA-1) and the variant of RFC 4122, as XNU sets them.
  //
  Digest[6] = (Digest[6] & 0x0F) | 0x50;
  Digest[8] = (Digest[8] & 0x3F) | 0x80;

  //
  // XNU prints the bytes of the digest in their order. SMBIOS stores the first
  // three fields of a UUID little-endian (DSP0134 7.2.1), as a GUID holds them.
  //
  CopyMem (Uuid, Digest, sizeof (*Uuid));
  Uuid->Data1 = SwapBytes32 (Uuid->Data1);
  Uuid->Data2 = SwapBytes16 (Uuid->Data2);
  Uuid->Data3 = SwapBytes16 (Uuid->Data3);
  return EFI_SUCCESS;
}
