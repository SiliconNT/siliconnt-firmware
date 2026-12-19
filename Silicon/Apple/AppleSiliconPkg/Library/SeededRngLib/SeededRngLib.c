/** @file
  RngLib for RngDxe: an HMAC_DRBG seeded once with "random-seed" of /chosen,
  which iBoot puts into the device tree at every boot (SiliconNT
  docs/design/firmware.md, the section on random numbers).

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/Rng.h>
#include <Library/AppleDTLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/RngLib.h>

#include "HmacDrbg.h"

STATIC HMAC_DRBG  mDrbg;

/**
  Seeds the DRBG with all of "random-seed", 64 or 256 bytes depending on the
  macOS boot loader, then clears the seed in the tree: the tree is boot services
  data, which Windows takes over at ExitBootServices. Without a seed the DRBG
  stays unseeded and every function of the library fails, so RngDxe installs no
  protocol.
**/
EFI_STATUS
EFIAPI
SeededRngLibConstructor (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  dt_node_t  *Chosen;
  UINT8      *Seed;
  size_t     Length;

  Length = 0;
  Chosen = dt_find (AppleGetBootInfo ()->DeviceTree, "/chosen");
  Seed   = (Chosen == NULL) ? NULL : dt_prop (Chosen, "random-seed", &Length);
  if ((Seed == NULL) || (Length < HMAC_DRBG_MIN_ENTROPY)) {
    DEBUG ((DEBUG_ERROR, "%a: no \"random-seed\" of %d bytes or more in /chosen\n", __func__, HMAC_DRBG_MIN_ENTROPY));
    return EFI_SUCCESS;
  }

  HmacDrbgInstantiate (&mDrbg, Seed, Length);
  ZeroMem (Seed, Length);
  return EFI_SUCCESS;
}

BOOLEAN
EFIAPI
GetRandomNumber16 (
  OUT UINT16  *Rand
  )
{
  ASSERT (Rand != NULL);
  return HmacDrbgGenerate (&mDrbg, (UINT8 *)Rand, sizeof (*Rand));
}

BOOLEAN
EFIAPI
GetRandomNumber32 (
  OUT UINT32  *Rand
  )
{
  ASSERT (Rand != NULL);
  return HmacDrbgGenerate (&mDrbg, (UINT8 *)Rand, sizeof (*Rand));
}

BOOLEAN
EFIAPI
GetRandomNumber64 (
  OUT UINT64  *Rand
  )
{
  ASSERT (Rand != NULL);
  return HmacDrbgGenerate (&mDrbg, (UINT8 *)Rand, sizeof (*Rand));
}

BOOLEAN
EFIAPI
GetRandomNumber128 (
  OUT UINT64  *Rand
  )
{
  ASSERT (Rand != NULL);
  return HmacDrbgGenerate (&mDrbg, (UINT8 *)Rand, 2 * sizeof (*Rand));
}

EFI_STATUS
EFIAPI
GetRngGuid (
  GUID  *RngGuid
  )
{
  if (RngGuid == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (mDrbg.ReseedCounter == 0) {
    return EFI_UNSUPPORTED;
  }

  CopyGuid (RngGuid, &gEfiRngAlgorithmSp80090Hmac256Guid);
  return EFI_SUCCESS;
}
