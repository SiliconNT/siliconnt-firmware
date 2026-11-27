/**
 * Copyright (c) 2023, amarioguy (AppleWOA authors).
 *
 * Module Name:
 *     Gtdt.c
 *
 * Abstract:
 *     Generic Timer Description Table as SiliconNT presents it. It is the same on
 *     every machine; AcpiPlatformDxe installs a copy with the OEM revision set to
 *     the number of the chip.
 *
 * License:
 *     SPDX-License-Identifier: BSD-2-Clause-Patent OR MIT
 *
 * SiliconNT: derived from NT-for-ASi/apple_silicon_platforms_mu (861dcc490c56),
 * Silicon/Apple/T602XFamilyPkg/AcpiTables/GTDT.aslc. The watchdog entry was removed.
 *
 * The EL2 layer turns exactly one timer into a GIC interrupt: the virtual timer,
 * INTID 27 (SiliconNT docs/design/firmware.md). That is the "Virtual EL1 Timer GSIV" below
 * (ACPI 6.6 table 5.136). The other three numbers are the Mu defaults; the EL2 layer
 * never raises them. Which fields Windows reads, and what it requires of the flags,
 * is an open question (SiliconNT docs/findings/README.md, Q10).
 */

#include <Library/PcdLib.h>
#include <Library/AcpiLib.h>
#include <IndustryStandard/Acpi64.h>
#include <Acpi/AcpiHeader.h>

#include "StaticTables.h"

// No memory-mapped timer frames
#define SYSTEM_TIMER_BASE_ADDRESS  0xFFFFFFFFFFFFFFFF
#define CNT_READ_BASE_ADDRESS      0xFFFFFFFFFFFFFFFF

// Level triggered, active high, not always-on (all three flag bits clear)
#define GTDT_GTIMER_FLAGS  0

CONST EFI_ACPI_6_4_GENERIC_TIMER_DESCRIPTION_TABLE  gStaticGtdt = {
  __ACPI_HEADER (
    EFI_ACPI_6_4_GENERIC_TIMER_DESCRIPTION_TABLE_SIGNATURE,
    EFI_ACPI_6_4_GENERIC_TIMER_DESCRIPTION_TABLE,
    EFI_ACPI_6_4_GENERIC_TIMER_DESCRIPTION_TABLE_REVISION
    ),
  SYSTEM_TIMER_BASE_ADDRESS,                                // UINT64  CntControlBasePhysicalAddress
  EFI_ACPI_RESERVED_DWORD,                                  // UINT32  Reserved
  FixedPcdGet32 (PcdArmArchTimerSecIntrNum),                // UINT32  SecurePL1TimerGSIV
  GTDT_GTIMER_FLAGS,                                        // UINT32  SecurePL1TimerFlags
  FixedPcdGet32 (PcdArmArchTimerIntrNum),                   // UINT32  NonSecurePL1TimerGSIV
  GTDT_GTIMER_FLAGS,                                        // UINT32  NonSecurePL1TimerFlags
  FixedPcdGet32 (PcdArmArchTimerVirtIntrNum),               // UINT32  VirtualTimerGSIV
  GTDT_GTIMER_FLAGS,                                        // UINT32  VirtualTimerFlags
  FixedPcdGet32 (PcdArmArchTimerHypIntrNum),                // UINT32  NonSecurePL2TimerGSIV
  GTDT_GTIMER_FLAGS,                                        // UINT32  NonSecurePL2TimerFlags
  CNT_READ_BASE_ADDRESS,                                    // UINT64  CntReadBasePhysicalAddress
  0,                                                        // UINT32  PlatformTimerCount
  0,                                                        // UINT32  PlatformTimerOffset
  0,                                                        // UINT32  VirtualPL2TimerGSIV
  0                                                         // UINT32  VirtualPL2TimerFlags
};
