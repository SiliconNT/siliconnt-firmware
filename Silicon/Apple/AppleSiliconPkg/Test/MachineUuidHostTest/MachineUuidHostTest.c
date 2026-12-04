/** @file
  Host-based unit test of MachineUuid() (Drivers/SmbiosInfoDxe): the version and
  variant bits and the byte order. SHA-1 stands in and returns a made-up digest.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "../../Drivers/SmbiosInfoDxe/MachineUuid.h"

#include <Library/BaseCryptLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/UnitTestLib.h>

STATIC CONST UINT8  mDigest[SHA1_DIGEST_SIZE] = {
  0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0xF6, 0x07, 0xC8, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13
};

// Version 5 in byte 6, variant 10b in byte 8, the first three fields reversed
STATIC CONST UINT8  mUuid[sizeof (GUID)] = {
  0x03, 0x02, 0x01, 0x00, 0x05, 0x04, 0x07, 0x56, 0x88, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F
};

UINTN EFIAPI Sha1GetContextSize (VOID) { return 1; }
BOOLEAN EFIAPI Sha1Init (OUT VOID *Sha1Context) { return TRUE; }
BOOLEAN EFIAPI Sha1Update (IN OUT VOID *Sha1Context, IN CONST VOID *Data, IN UINTN DataSize) { return TRUE; }

BOOLEAN EFIAPI
Sha1Final (IN OUT VOID *Sha1Context, OUT UINT8 *HashValue) {
  CopyMem (HashValue, mDigest, sizeof (mDigest));
  return TRUE;
}

STATIC UNIT_TEST_STATUS EFIAPI
Uuid (IN UNIT_TEST_CONTEXT Context) {
  GUID  Uuid;

  UT_ASSERT_NOT_EFI_ERROR (MachineUuid (0x0123456789ABCDEF, 0x1234, &Uuid));
  UT_ASSERT_MEM_EQUAL (&Uuid, mUuid, sizeof (mUuid));
  return UNIT_TEST_PASSED;
}

int
main (int argc, char *argv[]) {
  UNIT_TEST_FRAMEWORK_HANDLE  Framework;
  UNIT_TEST_SUITE_HANDLE      Suite;
  EFI_STATUS                  Status;

  Status = InitUnitTestFramework (&Framework, "MachineUuid Host Unit Test", gEfiCallerBaseName, "1.0");
  if (EFI_ERROR (Status)) {
    return 1;
  }

  CreateUnitTestSuite (&Suite, Framework, "The UUID of the machine", "SmbiosInfoDxe.Uuid", NULL, NULL);
  AddTestCase (Suite, "Version and variant bits, byte order", "Uuid", Uuid, NULL, NULL, NULL);
  Status = RunAllTestSuites (Framework);
  FreeUnitTestFramework (Framework);
  return EFI_ERROR (Status) ? 1 : 0;
}
