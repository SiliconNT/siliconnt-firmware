/** @file
  Host-based unit tests of what Library/AppleDTLib reads from the device tree: the
  tree of the M4 MacBook Pro (M4Tree.h) and a few others, built in memory, and
  what the functions make of them.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/AppleTestTreeLib.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UnitTestLib.h>

#define UNIT_TEST_NAME     "AppleDTLib Host Unit Tests"
#define UNIT_TEST_VERSION  "1.0"

/**
  The M4 MacBook Pro with Edits, built.
**/
STATIC
VOID
BuildM4 (
  IN CONST TEST_EDIT  *Edits,
  IN UINTN            EditCount
  )
{
  TEST_MACHINE  Machine;

  Machine           = gM4;
  Machine.Edits     = Edits;
  Machine.EditCount = EditCount;
  BuildMachine (&Machine);
}

#define BUILD_M4(...)                                      \
  do {                                                     \
    CONST TEST_EDIT  Edits[] = { __VA_ARGS__ };            \
    BuildM4 (Edits, ARRAY_SIZE (Edits));                   \
  } while (FALSE)

///
/// A machine and what is expected of it, as text
///
typedef struct {
  CONST TEST_MACHINE    *Machine;
  CONST CHAR8           *Expected;
} MACHINE_TEXT;

///
/// A function that reads a device, and the device it reads, as text
///
typedef struct {
  RETURN_STATUS    (*Get)(
    IN CONST APPLE_BOOT_INFO  *Info,
    OUT APPLE_DEVICE          *Device
    );
  CONST CHAR8      *Expected;
} DEVICE_TEXT;

/**
  The tree the test builds is one dt_check() takes.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
TreeIsValid (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  BuildMachine (&gM4);
  UT_ASSERT_EQUAL (dt_check (BuiltTree ()->DeviceTree, BuiltTree ()->DeviceTreeSize, NULL), 0);
  return UNIT_TEST_PASSED;
}

/**
  The cores of a machine: number, MPIDR, CLIDR, class, L2 cache size, boot core.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
Cpus (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST MACHINE_TEXT  *Case;
  APPLE_CPU           *List;
  UINTN               Count;
  UINTN               Index;
  CHAR8               Text[2048];
  UINTN               Used;

  Case = Context;
  BuildMachine (Case->Machine);
  UT_ASSERT_STATUS_EQUAL (AppleGetCpus (BuiltTree (), &List, &Count), RETURN_SUCCESS);
  for (Index = 0, Used = 0; Index < Count; Index++) {
    Used += AsciiSPrint (
              Text + Used,
              sizeof (Text) - Used,
              "%u %lx %x %c %x%a ",
              List[Index].Number,
              List[Index].Mpidr,
              List[Index].Clidr,
              "EMP?"[List[Index].Class],
              List[Index].L2CacheSize,
              List[Index].Boot ? " boot" : ""
              );
  }

  FreePool (List);
  UT_LOG_INFO ("%a\n", Text);
  UT_ASSERT_EQUAL (AsciiStrCmp (Text, Case->Expected), 0);
  return UNIT_TEST_PASSED;
}

/**
  The serial port, the device registers and the chip of the M4 MacBook Pro.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
M4Machine (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  UINT64  Base;
  UINT64  Size;
  UINT32  ChipId;

  BuildMachine (&gM4);
  // uart0 at 0x3_ad20_0000
  UT_ASSERT_STATUS_EQUAL (AppleGetUartBase (BuiltTree (), &Base), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Base, 0x3ad200000);
  // device registers 0x2_0000_0000 .. 0x1c_c000_0000
  UT_ASSERT_STATUS_EQUAL (AppleGetMmioSpan (BuiltTree (), &Base, &Size), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Base, 0x200000000);
  UT_ASSERT_EQUAL (Size, 0x1cc0000000 - 0x200000000);
  // chip 0x8132
  UT_ASSERT_STATUS_EQUAL (AppleGetChipId (BuiltTree (), &ChipId), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (ChipId, 0x8132);
  return UNIT_TEST_PASSED;
}

/**
  The other machine: uart0 in the second range; the lowest and highest range in
  any order, an empty range not counted.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
OtherMachine (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  UINT64  Base;
  UINT64  Size;

  BuildMachine (&gOther);
  UT_ASSERT_STATUS_EQUAL (AppleGetUartBase (BuiltTree (), &Base), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Base, 0x2b9200000);
  UT_ASSERT_STATUS_EQUAL (AppleGetMmioSpan (BuiltTree (), &Base, &Size), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Base, 0x0c0000000);
  UT_ASSERT_EQUAL (Size, 0x5a0000000 - 0x0c0000000);
  return UNIT_TEST_PASSED;
}

/**
  As m1n1 hands the tree over without a host: the value of "name" of uart0 all
  zero, its length kept. There is no serial port.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
UartNameCleared (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  UINT64  Base;

  BUILD_M4 (EDIT_BYTES ("uart0", "name", "\0\0\0\0\0\0"));
  UT_ASSERT_STATUS_EQUAL (AppleGetUartBase (BuiltTree (), &Base), RETURN_NOT_FOUND);
  UT_ASSERT_EQUAL (Base, 0);
  return UNIT_TEST_PASSED;
}

/**
  What the SMBIOS tables say about a machine, as text in the order of
  APPLE_MACHINE_INFO; a missing text prints as "<null string>".
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
MachineInfo (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST MACHINE_TEXT  *Case;
  APPLE_MACHINE_INFO  Info;
  CHAR8               Text[512];

  Case = Context;
  BuildMachine (Case->Machine);
  AppleGetMachineInfo (BuiltTree (), &Info);
  AsciiSPrint (
    Text,
    sizeof (Text),
    "%a; %a; %a; %a; %a; %a; %a; %x; %lx; %lx; %lx; %a; %a; %a; %u; %u",
    Info.Manufacturer,
    Info.Model,
    Info.SerialNumber,
    Info.ModelNumber,
    Info.RegionInfo,
    Info.TargetType,
    Info.BoardSerialNumber,
    Info.ChipId,
    Info.UniqueChipId,
    Info.DramBase,
    Info.DramSize,
    Info.DramType,
    Info.DramVendor,
    Info.SocName,
    Info.CpuMaxKhz,
    Info.HasLidSensor
    );
  UT_LOG_INFO ("%a\n", Text);
  UT_ASSERT_EQUAL (AsciiStrCmp (Text, Case->Expected), 0);
  return UNIT_TEST_PASSED;
}

/**
  The table of 397 interrupt numbers of the M4 MacBook Pro, and what it maps.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
AicToGic (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  APPLE_AIC_TO_GIC  Table;
  UINT32            Gic;

  BuildMachine (&gM4);
  UT_ASSERT_STATUS_EQUAL (AppleGetAicToGic (BuiltTree (), &Table), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Table.Count, 397);
  UT_ASSERT_EQUAL ((UINTN)Table.Aic, (UINTN)(gTestGuestMemory + 8));
  UT_ASSERT_STATUS_EQUAL (AppleFindGicInterrupt (&Table, 0, &Gic), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Gic, 32);
  UT_ASSERT_STATUS_EQUAL (AppleFindGicInterrupt (&Table, 1006, &Gic), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Gic, 257);
  // the last
  UT_ASSERT_STATUS_EQUAL (AppleFindGicInterrupt (&Table, 1505, &Gic), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Gic, 428);
  // not in the table
  UT_ASSERT_STATUS_EQUAL (AppleFindGicInterrupt (&Table, 1007, &Gic), RETURN_NOT_FOUND);
  UT_ASSERT_EQUAL (Gic, 0);
  return UNIT_TEST_PASSED;
}

/**
  A table of version 2 is not read.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
AicToGicVersion2 (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  APPLE_AIC_TO_GIC  Table;

  BuildMachine (&gM4);
  ((UINT32 *)gTestGuestMemory)[0] = 2;
  UT_ASSERT_STATUS_EQUAL (AppleGetAicToGic (BuiltTree (), &Table), RETURN_INCOMPATIBLE_VERSION);
  UT_ASSERT_EQUAL (Table.Version, 2);
  UT_ASSERT_EQUAL ((UINTN)Table.Aic, (UINTN)NULL);
  return UNIT_TEST_PASSED;
}

/**
  No "AICToGIC" in /chosen/memory-map: no table.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
NoAicToGic (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  APPLE_AIC_TO_GIC  Table;

  BuildMachine (&gOther);
  UT_ASSERT_STATUS_EQUAL (AppleGetAicToGic (BuiltTree (), &Table), RETURN_NOT_FOUND);
  UT_ASSERT_EQUAL ((UINTN)Table.Aic, (UINTN)NULL);
  return UNIT_TEST_PASSED;
}

/**
  The boot disk: none without "RAMDisk", one page with it.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
BootRamdisk (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  UINT64  Base;
  UINT64  Size;
  UINT64  Ramdisk[2];

  Ramdisk[0] = (UINT64)(UINTN)gTestGuestMemory;
  Ramdisk[1] = EFI_PAGE_SIZE;
  BuildM4 (NULL, 0);
  UT_ASSERT_STATUS_EQUAL (AppleGetBootRamdisk (BuiltTree (), &Base, &Size), RETURN_NOT_FOUND);
  BUILD_M4 ({ "memory-map", "RAMDisk", Ramdisk, sizeof (Ramdisk) });
  UT_ASSERT_STATUS_EQUAL (AppleGetBootRamdisk (BuiltTree (), &Base, &Size), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Base, Ramdisk[0]);
  UT_ASSERT_EQUAL (Size, Ramdisk[1]);
  return UNIT_TEST_PASSED;
}

/**
  The disk controller of the M4 MacBook Pro: entry 9 of "reg" with the length of
  entry 3, entry 0, entry 0 of sart-ans, all moved by 0x2_0000_0000 (the first
  range of /arm-io); AIC 1018 (value 4) and AIC 1006 (value 2). Its register in
  the power manager, "reg" entry 0 + 0x500 + 7 * 8. SART version 3.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
Ans (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  APPLE_ANS         Found;
  APPLE_MMIO_RANGE  Pmgr;
  UINT32            Version;

  BuildMachine (&gM4);
  UT_ASSERT_STATUS_EQUAL (AppleGetAns (BuiltTree (), &Found), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Found.Nvme.Base, 0x4c5cc0000);
  UT_ASSERT_EQUAL (Found.Nvme.Size, 0x60000);
  UT_ASSERT_EQUAL (Found.Coprocessor.Base, 0x481600000);
  UT_ASSERT_EQUAL (Found.Coprocessor.Size, 0x88000);
  UT_ASSERT_EQUAL (Found.Sart.Base, 0x485c50000);
  UT_ASSERT_EQUAL (Found.Sart.Size, 0xc000);
  UT_ASSERT_EQUAL (Found.NvmeAic, 1018);
  UT_ASSERT_EQUAL (Found.MailboxAic, 1006);
  UT_ASSERT_TRUE (Found.SecureBar);
  UT_ASSERT_EQUAL (Found.NvmeEntry, 9);
  UT_ASSERT_EQUAL (Found.NvmeLine, 4);
  UT_ASSERT_STATUS_EQUAL (AppleGetAnsPmgr (BuiltTree (), &Found, &Pmgr), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Pmgr.Base, 0x380700538);
  UT_ASSERT_EQUAL (Pmgr.Size, 4);
  UT_ASSERT_STATUS_EQUAL (AppleGetAnsSartVersion (BuiltTree (), &Version), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Version, 3);
  return UNIT_TEST_PASSED;
}

/**
  Without "nvme-secure-bar" the NVMe window is entry 3.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
AnsNoSecureBar (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  APPLE_ANS  Found;

  BUILD_M4 (EDIT_NO_PROPERTY ("ans", "nvme-secure-bar"));
  UT_ASSERT_STATUS_EQUAL (AppleGetAns (BuiltTree (), &Found), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Found.Nvme.Base, 0x485cc0000);
  UT_ASSERT_EQUAL (Found.Nvme.Size, 0x60000);
  UT_ASSERT_FALSE (Found.SecureBar);
  UT_ASSERT_EQUAL (Found.NvmeEntry, 3);
  return UNIT_TEST_PASSED;
}

/**
  "clock-gates" names die 1 and "die-stride" of the power manager is
  0x40_0000_0000, as on the M5 Pro, Max and Ultra.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
AnsClockGates (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  APPLE_ANS         Found;
  APPLE_MMIO_RANGE  Pmgr;

  BUILD_M4 (EDIT_WORDS ("ans", "clock-gates", 0x10000094), EDIT_WORDS ("pmgr", "die-stride", 0, 0x40));
  UT_ASSERT_STATUS_EQUAL (AppleGetAns (BuiltTree (), &Found), RETURN_SUCCESS);
  UT_ASSERT_STATUS_EQUAL (AppleGetAnsPmgr (BuiltTree (), &Found, &Pmgr), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Pmgr.Base, 0x380700538 + 0x4000000000);
  return UNIT_TEST_PASSED;
}

/**
  "clock-gates" names die 1 and the power manager has no "die-stride", as on the
  M1 Ultra: the distance is how far "cpu-impl-reg" of core 2, first on die 1, is
  from that of core 0, in the same place on die 0. The values are the M1 Ultra's
  (macOS 27.2.1, DeviceTree.j375dap).
**/
STATIC CONST TEST_CPU  mCpusOfTwoDies[] = {
  { 0, 0x000, 0x00000, M4_CLIDR, "E", 0, "waiting" }, { 1, 0x100, 0x10100, M4_CLIDR, "P", 0, "running" },
  { 2, 0x800, 0x00800, M4_CLIDR, "E", 0, "waiting" },
};

STATIC
UNIT_TEST_STATUS
EFIAPI
AnsDieFromCores (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST TEST_EDIT   Edits[] = {
    EDIT_WORDS ("ans",  "clock-gates",  0x10000094),
    EDIT_WORDS ("cpu0", "cpu-impl-reg", 0x10050000, 0x02, 0x9008, 0),
    EDIT_WORDS ("cpu2", "cpu-impl-reg", 0x10050000, 0x22, 0x9008, 0),
    EDIT_WORDS ("cpu2", "die-id",       1),
  };
  TEST_MACHINE      Machine;
  APPLE_ANS         Found;
  APPLE_MMIO_RANGE  Pmgr;

  Machine           = gM4;
  Machine.Cpus      = mCpusOfTwoDies;
  Machine.CpuCount  = ARRAY_SIZE (mCpusOfTwoDies);
  Machine.Edits     = Edits;
  Machine.EditCount = ARRAY_SIZE (Edits);
  BuildMachine (&Machine);
  UT_ASSERT_STATUS_EQUAL (AppleGetAns (BuiltTree (), &Found), RETURN_SUCCESS);
  UT_ASSERT_STATUS_EQUAL (AppleGetAnsPmgr (BuiltTree (), &Found, &Pmgr), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Pmgr.Base, 0x380700538 + 0x2000000000);
  return UNIT_TEST_PASSED;
}

/**
  "ps-groups" instead of "ps-regs": group 5 and 0x38 into it, in the entry's 32
  bits at byte 16. The same register.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
AnsPsGroups (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  UINT8             Devices[sizeof (gPmgrDevicesOfM4)];
  UINT32            GroupAndOffset;
  APPLE_ANS         Found;
  APPLE_MMIO_RANGE  Pmgr;

  GroupAndOffset = (5U << 24) | 0x38;
  CopyMem (Devices, gPmgrDevicesOfM4, sizeof (Devices));
  ZeroMem (Devices + M4_PMGR_ANS_DEVICE * 48 + 10, 2);
  CopyMem (Devices + M4_PMGR_ANS_DEVICE * 48 + 16, &GroupAndOffset, 4);
  BUILD_M4 (
    EDIT_NO_PROPERTY ("pmgr", "ps-regs"),
    { "pmgr", "ps-groups", gTreePmgr[1].Value, gTreePmgr[1].Length },
    { "pmgr", "devices", Devices, sizeof (Devices) }
    );
  UT_ASSERT_STATUS_EQUAL (AppleGetAns (BuiltTree (), &Found), RETURN_SUCCESS);
  UT_ASSERT_STATUS_EQUAL (AppleGetAnsPmgr (BuiltTree (), &Found, &Pmgr), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Pmgr.Base, 0x380700538);
  return UNIT_TEST_PASSED;
}

/**
  "sart,t8015" without "sart-version" is version 0: the first SART has no
  "sart-version" (m1n1 v1.9.9, src/sart.c, sart_init()).
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
SartT8015 (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  UINT32  Version;

  BUILD_M4 (EDIT_NO_PROPERTY ("sart-ans", "sart-version"), EDIT_BYTES ("sart-ans", "compatible", "sart,t8015\0"));
  UT_ASSERT_STATUS_EQUAL (AppleGetAnsSartVersion (BuiltTree (), &Version), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (Version, 0);
  return UNIT_TEST_PASSED;
}

/**
  A device of the M4 MacBook Pro as text: a line for each range, then for each
  interrupt line.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
Device (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  STATIC CONST CHAR8        *Kinds[] = { "", " (power manager)", " (empty)" };
  CONST DEVICE_TEXT         *Case;
  APPLE_DEVICE              Found;
  CONST APPLE_DEVICE_RANGE  *Range;
  CHAR8                     Text[4096];
  UINTN                     Used;
  UINTN                     Index;

  Case = Context;
  BuildMachine (&gM4);
  UT_ASSERT_STATUS_EQUAL (Case->Get (BuiltTree (), &Found), RETURN_SUCCESS);
  for (Index = 0, Used = 0; Index < Found.RangeCount; Index++) {
    Range = &Found.Ranges[Index];
    Used += AsciiSPrint (Text + Used, sizeof (Text) - Used, "%a", Range->Block);
    if (Range->Entry != APPLE_DEVICE_NO_ENTRY) {
      Used += AsciiSPrint (Text + Used, sizeof (Text) - Used, "-%u", Range->Entry);
    }

    Used += AsciiSPrint (Text + Used, sizeof (Text) - Used, " %lx+%lx%a; ", Range->Range.Base, Range->Range.Size, Kinds[Range->Kind]);
  }

  for (Index = 0; Index < Found.LineCount; Index++) {
    Used += AsciiSPrint (Text + Used, sizeof (Text) - Used, "%a-%u AIC %u; ", Found.Lines[Index].Block, Found.Lines[Index].Entry, Found.Lines[Index].Aic);
  }

  UT_LOG_INFO ("%a", Text);
  UT_ASSERT_EQUAL (AsciiStrCmp (Text, Case->Expected), 0);
  return UNIT_TEST_PASSED;
}

STATIC CONST MACHINE_TEXT  mCpusOfM4Text = {
  &gM4,
  "0 0 80000023 E 400000 1 1 80000023 E 400000 2 2 80000023 E 400000 3 3 80000023 E 400000 4 4 80000023 E 400000 5 5 80000023 E 400000 "
  "6 10100 80000023 P 1000000 boot 7 10101 80000023 P 1000000 8 10102 80000023 P 1000000 9 10103 80000023 P 1000000 "
};
STATIC CONST MACHINE_TEXT  mCpusOfM4OneCoreText = { &gM4OneCore, "6 10100 80000023 P 1000000 boot " };
STATIC CONST MACHINE_TEXT  mCpusOfOtherText     = {
  &gOther, "0 0 80000023 E 0 1 1 80000023 E 0 2 10100 80000023 P 0 boot 3 10101 80000023 P 0 4 10102 80000023 P 0 5 10200 80000023 P 0 6 10201 80000023 P 0 7 10202 80000023 P 0 "
};
STATIC CONST MACHINE_TEXT  mCpusOfM1UltraText = {
  &gM1Ultra,
  "0 0 80000023 E 400000 1 1 80000023 E 400000 2 10100 80000023 P C00000 boot 3 10101 80000023 P C00000 4 10102 80000023 P C00000 5 10103 80000023 P C00000 "
  "6 10200 80000023 P C00000 7 10201 80000023 P C00000 8 10202 80000023 P C00000 9 10203 80000023 P C00000 "
  "10 800 80000023 E 400000 11 801 80000023 E 400000 12 10900 80000023 P C00000 13 10901 80000023 P C00000 14 10902 80000023 P C00000 15 10903 80000023 P C00000 "
  "16 10A00 80000023 P C00000 17 10A01 80000023 P C00000 18 10A02 80000023 P C00000 19 10A03 80000023 P C00000 "
};
STATIC CONST MACHINE_TEXT  mCpusOfM5UltraText = {
  &gM5Ultra,
  "0 40000 80000023 M 800000 1 40001 80000023 M 800000 2 40002 80000023 M 800000 3 40003 80000023 M 800000 4 40004 80000023 M 800000 5 40005 80000023 M 800000 "
  "6 40100 80000023 M 800000 7 40101 80000023 M 800000 8 40102 80000023 M 800000 9 40103 80000023 M 800000 10 40104 80000023 M 800000 11 40105 80000023 M 800000 "
  "12 10200 80000123 P 1000000 boot 13 10201 80000123 P 1000000 14 10202 80000123 P 1000000 15 10203 80000123 P 1000000 16 10204 80000123 P 1000000 17 10205 80000123 P 1000000 "
  "18 41000 80000023 M 800000 19 41001 80000023 M 800000 20 41002 80000023 M 800000 21 41003 80000023 M 800000 22 41004 80000023 M 800000 23 41005 80000023 M 800000 "
  "24 41100 80000023 M 800000 25 41101 80000023 M 800000 26 41102 80000023 M 800000 27 41103 80000023 M 800000 28 41104 80000023 M 800000 29 41105 80000023 M 800000 "
  "30 11200 80000123 P 1000000 31 11201 80000123 P 1000000 32 11202 80000123 P 1000000 33 11203 80000123 P 1000000 34 11204 80000123 P 1000000 35 11205 80000123 P 1000000 "
};

//
// The highest step is that of PCPU, the fourth domain, whose steps are in
// "voltage-states5-sram"; on the other machine that of PCPU1, not that of SOC
//
STATIC CONST MACHINE_TEXT  mInfoOfM4Text = {
  &gM4,
  "Apple Inc.; Mac16,1; SERIAL0123; MW2U3; CH/A; J604; MLBSERIAL012345678; "
  "8132; 123456789ABCD; 10000000000; 400000000; LPDDR5; Micron; Apple M4; 4464000; 1"
};
STATIC CONST MACHINE_TEXT  mInfoOfOtherText = {
  &gOther,
  "<null string>; <null string>; <null string>; <null string>; <null string>; <null string>; <null string>; "
  "6000; 0; 0; 0; <null string>; <null string>; <null string>; 3500000; 0"
};

//
// The "reg" entries moved by 0x2_0000_0000 (the first range of /arm-io); dart-mtp-2
// is in the power manager, ans-2 is empty; the SRAM of MTP is region-id-91
// (SiliconNT docs/findings/0095)
//
STATIC CONST DEVICE_TEXT  mMtpText = {
  AppleGetMtp,
  "mtp-0 394600000+88000; " "mtp-1 394050000+4000; " "dart-mtp-0 394800000+C000; " "dart-mtp-1 394810000+4000; "
  "dart-mtp-2 3882A4000+4000 (power manager); " "dockchannel-mtp-0 394B00000+1000; " "dockchannel-mtp-1 394B14000+1000; "
  "dockchannel-mtp-2 394B30000+1000; " "dockchannel-mtp-3 394B34000+1000; " "dockchannel-mtp-4 394B28000+1000; "
  "dockchannel-mtp-5 394B2C000+1000; " "mtp-sram 394C00000+140000; "
  "mtp-0 AIC 1114; " "mtp-1 AIC 1113; " "mtp-2 AIC 1116; " "mtp-3 AIC 1115; " "dart-mtp-0 AIC 1091; " "dockchannel-mtp-0 AIC 1093; "
};
STATIC CONST DEVICE_TEXT  mSmcText = {
  AppleGetSmc,
  "smc-0 38C600000+88000; " "smc-1 38C050000+4000; " "smc-2 38C810000+100; " "smc-region 38DE00000+100000; "
  "smc-0 AIC 562; " "smc-1 AIC 561; " "smc-2 AIC 564; " "smc-3 AIC 563; "
};
STATIC CONST DEVICE_TEXT  mAnsText = {
  AppleGetAnsDevice,
  "ans-0 481600000+88000; " "ans-1 481050000+4000; " "ans-2 200000000+0 (empty); " "ans-3 485CC0000+60000; "
  "ans-4 483000000+1000000; " "ans-5 485B90000+C000; " "ans-6 485D47C00+4000; " "ans-7 485D60000+8000; "
  "ans-8 485D70000+8000; " "ans-9 4C5CC0000+10000; " "ans-10 485C00000+4000; " "ans-11 485C20000+4000; "
  "ans-12 485B00000+30000; " "sart-ans-0 485C50000+C000; " "sart-ans-1 485D44000+4000; " "sart-ans-2 485CC0000+4000; "
  "ans-0 AIC 1004; " "ans-1 AIC 1003; " "ans-2 AIC 1006; " "ans-3 AIC 1005; " "ans-4 AIC 1018; "
};

int
main (
  int   argc,
  char  *argv[]
  )
{
  UNIT_TEST_FRAMEWORK_HANDLE  Framework;
  UNIT_TEST_SUITE_HANDLE      Machine;
  UNIT_TEST_SUITE_HANDLE      MemoryMap;
  UNIT_TEST_SUITE_HANDLE      Devices;
  EFI_STATUS                  Status;

  Status = InitUnitTestFramework (&Framework, UNIT_TEST_NAME, gEfiCallerBaseName, UNIT_TEST_VERSION);
  if (EFI_ERROR (Status)) {
    return 1;
  }

  CreateUnitTestSuite (&Machine, Framework, "The machine", "AppleDTLib.Machine", NULL, NULL);
  AddTestCase (Machine, "The tree the test builds is one dt_check() takes", "TreeIsValid", TreeIsValid, NULL, NULL, NULL);
  AddTestCase (Machine, "M4 MacBook Pro: ten cores, boot core 6", "Cpus", Cpus, NULL, NULL, (VOID *)&mCpusOfM4Text);
  AddTestCase (Machine, "M4 MacBook Pro with core 6 alone", "Cpus", Cpus, NULL, NULL, (VOID *)&mCpusOfM4OneCoreText);
  AddTestCase (Machine, "Eight cores, two performance clusters, boot core 2", "Cpus", Cpus, NULL, NULL, (VOID *)&mCpusOfOtherText);
  AddTestCase (Machine, "M1 Ultra: twenty cores on two dies", "Cpus", Cpus, NULL, NULL, (VOID *)&mCpusOfM1UltraText);
  AddTestCase (Machine, "M5 Ultra: 36 cores on two dies, P cores with three levels of cache", "Cpus", Cpus, NULL, NULL, (VOID *)&mCpusOfM5UltraText);
  AddTestCase (Machine, "M4 MacBook Pro: serial port, device registers, chip", "M4Machine", M4Machine, NULL, NULL, NULL);
  AddTestCase (Machine, "Serial port in the second range; ranges in any order", "OtherMachine", OtherMachine, NULL, NULL, NULL);
  AddTestCase (Machine, "The name of uart0 cleared: no serial port", "UartNameCleared", UartNameCleared, NULL, NULL, NULL);
  AddTestCase (Machine, "M4 MacBook Pro: what SMBIOS says about it", "MachineInfo", MachineInfo, NULL, NULL, (VOID *)&mInfoOfM4Text);
  AddTestCase (Machine, "Three clusters: the highest step of their domains; the rest missing", "MachineInfo", MachineInfo, NULL, NULL, (VOID *)&mInfoOfOtherText);

  CreateUnitTestSuite (&MemoryMap, Framework, "The memory map", "AppleDTLib.MemoryMap", NULL, NULL);
  AddTestCase (MemoryMap, "M4 MacBook Pro: the table of 397 interrupt numbers", "AicToGic", AicToGic, NULL, NULL, NULL);
  AddTestCase (MemoryMap, "A table of version 2 is not read", "AicToGicVersion2", AicToGicVersion2, NULL, NULL, NULL);
  AddTestCase (MemoryMap, "No AICToGIC: no table", "NoAicToGic", NoAicToGic, NULL, NULL, NULL);
  AddTestCase (MemoryMap, "No RAMDisk: no boot disk; a boot disk of one page", "BootRamdisk", BootRamdisk, NULL, NULL, NULL);

  CreateUnitTestSuite (&Devices, Framework, "Devices", "AppleDTLib.Devices", NULL, NULL);
  AddTestCase (Devices, "M4 MacBook Pro: the disk controller, its power manager register, SART 3", "Ans", Ans, NULL, NULL, NULL);
  AddTestCase (Devices, "Without 'nvme-secure-bar': the NVMe window is entry 3", "AnsNoSecureBar", AnsNoSecureBar, NULL, NULL, NULL);
  AddTestCase (Devices, "'clock-gates' names die 1; 'die-stride'", "AnsClockGates", AnsClockGates, NULL, NULL, NULL);
  AddTestCase (Devices, "'clock-gates' names die 1; no 'die-stride': from the cores", "AnsDieFromCores", AnsDieFromCores, NULL, NULL, NULL);
  AddTestCase (Devices, "'ps-groups': the same register", "AnsPsGroups", AnsPsGroups, NULL, NULL, NULL);
  AddTestCase (Devices, "'sart,t8015' without 'sart-version': version 0", "SartT8015", SartT8015, NULL, NULL, NULL);
  AddTestCase (Devices, "M4 MacBook Pro: MTP", "Device", Device, NULL, NULL, (VOID *)&mMtpText);
  AddTestCase (Devices, "M4 MacBook Pro: SMC", "Device", Device, NULL, NULL, (VOID *)&mSmcText);
  AddTestCase (Devices, "M4 MacBook Pro: the disk controller", "Device", Device, NULL, NULL, (VOID *)&mAnsText);

  Status = RunAllTestSuites (Framework);
  FreeUnitTestFramework (Framework);
  return EFI_ERROR (Status) ? 1 : 0;
}
