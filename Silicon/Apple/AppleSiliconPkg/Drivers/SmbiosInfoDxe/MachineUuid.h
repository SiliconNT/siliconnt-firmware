/** @file
  The UUID of the machine in the System Information (Type 1) table.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef MACHINE_UUID_H_
#define MACHINE_UUID_H_

#include <Uefi/UefiBaseType.h>

/**
  The UUID macOS reports for the machine, in the byte order SMBIOS stores it.

  XNU works it out from "unique-chip-id" and "chip-id" of /chosen (xnu-12377.121.6,
  iokit/Kernel/IOPlatformExpert.cpp, generatePlatformUUID()): the first 16 bytes
  of the SHA-1 digest of its namespace and the two values, marked as a UUID of
  version 5.

  @param[in]  UniqueChipId  "unique-chip-id", the ECID.
  @param[in]  ChipId        "chip-id".
  @param[out] Uuid          The UUID.

  @retval EFI_SUCCESS           Uuid holds the UUID.
  @retval EFI_OUT_OF_RESOURCES  There is no memory for SHA-1.
  @retval EFI_DEVICE_ERROR      SHA-1 failed.
**/
EFI_STATUS
MachineUuid (
  IN  UINT64  UniqueChipId,
  IN  UINT32  ChipId,
  OUT GUID    *Uuid
  );

#endif
