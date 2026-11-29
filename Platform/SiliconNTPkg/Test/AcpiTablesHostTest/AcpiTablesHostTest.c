/** @file
  Host-based unit tests of the ACPI tables the firmware builds at boot (MADT,
  DBG2, DSDT): from a device tree the test builds, through Library/AppleDTLib, to
  the bytes Drivers/AcpiPlatformDxe produces.

  For the tree of the M4 MacBook Pro the MADT, the DBG2 and the DSDT of the cores
  must be the tables the firmware had as static tables before (commit 816ea14,
  kept in Static816ea14/), byte for byte. Every DSDT must be what the ASL compiler
  (iasl, on the PATH) makes of the ASL that describes it: the cores, and for the
  disk controller, MTP and SMC AnsNode.asl, MtpNode.asl and SmcNode.asl.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "M4Devices.h"

#include "../../Drivers/AcpiPlatformDxe/AcpiTableBuilder.h"
#include "../../Drivers/AcpiPlatformDxe/AmlWriter.h"
#include "../../Drivers/AcpiPlatformDxe/AnsNode.h"
#include "../../Drivers/AcpiPlatformDxe/CoprocessorNode.h"

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/PrintLib.h>
#include <Library/UnitTestLib.h>

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define UNIT_TEST_NAME     "ACPI Tables Host Unit Tests"
#define UNIT_TEST_VERSION  "1.0"

//
// What the EL2 layer emulates and what the platform description file sets
//
#define DISTRIBUTOR_BASE     0x5000000000ULL
#define REDISTRIBUTORS_BASE  0x5100000000ULL
#define CREATOR_REVISION     1

STATIC CHAR8             mWorkDirectory[] = "/tmp/AcpiTablesHostTest.XXXXXX";
STATIC UINT8             mTable[131072];
STATIC UINT8             mReference[131072];
STATIC CHAR8             mAsl[262144];
STATIC CHAR8             mNodesAsl[262144];
STATIC CHAR8             mNodeAsl[65536];
STATIC UINT8             mContent[0x100000];
STATIC UINT8             mPackage[0x100010];
STATIC ANS_NODE          mAns;
STATIC ANS_DEVICE        mAnsDevice;
STATIC COPROCESSOR_NODE  mMtp;
STATIC COPROCESSOR_NODE  mSmc;

/**
  Read the file Name, relative to Directory (NULL: this test's source directory),
  into Buffer and end it with a zero.

  @return The size of the file, 0 when it cannot be read.
**/
STATIC
UINTN
ReadFile (
  IN CONST CHAR8  *Directory,
  IN CONST CHAR8  *Name,
  OUT VOID        *Buffer,
  IN UINTN        Capacity
  )
{
  CHAR8  Path[1024];
  FILE   *File;
  UINTN  Size;

  AsciiSPrint (Path, sizeof (Path), "%a/%a", (Directory != NULL) ? Directory : ACPI_TABLES_HOST_TEST_DIR, Name);
  File = fopen (Path, "rb");
  if (File == NULL) {
    return 0;
  }

  Size = fread (Buffer, 1, Capacity - 1, File);
  fclose (File);
  ((UINT8 *)Buffer)[Size] = 0;
  return Size;
}

STATIC
BOOLEAN
WriteFile (
  IN CONST CHAR8  *Name,
  IN CONST VOID   *Data,
  IN UINTN        Size
  )
{
  CHAR8  Path[1024];
  FILE   *File;
  UINTN  Written;

  AsciiSPrint (Path, sizeof (Path), "%a/%a", mWorkDirectory, Name);
  File = fopen (Path, "wb");
  if (File == NULL) {
    return FALSE;
  }

  Written = fwrite (Data, 1, Size, File);
  return (fclose (File) == 0) && (Written == Size);
}

STATIC
VOID
RemoveFile (
  IN CONST CHAR8  *Name
  )
{
  CHAR8  Path[1024];

  AsciiSPrint (Path, sizeof (Path), "%a/%a", mWorkDirectory, Name);
  unlink (Path);
}

/**
  What the firmware reads from the tree of Machine: the cores, the serial port as
  the entry code does (no uart0 is no port), the chip.
**/
STATIC
UNIT_TEST_STATUS
ReadMachine (
  IN CONST TEST_MACHINE  *Machine,
  OUT APPLE_CPU          *Cpus,
  OUT UINTN              *Count,
  OUT UINT64             *UartBase,
  OUT UINT32             *ChipId
  )
{
  RETURN_STATUS  Uart;

  BuildMachine (Machine);
  UT_ASSERT_STATUS_EQUAL (AppleGetCpus (BuiltTree (), Cpus, Count), RETURN_SUCCESS);
  Uart = AppleGetUartBase (BuiltTree (), UartBase);
  UT_ASSERT_TRUE (Uart == RETURN_SUCCESS || Uart == RETURN_NOT_FOUND);
  UT_ASSERT_STATUS_EQUAL (AppleGetChipId (BuiltTree (), ChipId), RETURN_SUCCESS);
  return UNIT_TEST_PASSED;
}

/**
  The three nodes of a tree, all made.
**/
STATIC
UNIT_TEST_STATUS
FindNodes (
  IN CONST APPLE_BOOT_INFO  *Info
  )
{
  FindAnsNode (Info, &mAns);
  FindMtpNode (Info, &mMtp);
  FindSmcNode (Info, &mSmc);
  UT_ASSERT_EQUAL (mAns.Outcome, AnsNodeMade);
  UT_ASSERT_EQUAL (mMtp.Outcome, CoprocessorNodeMade);
  UT_ASSERT_EQUAL (mSmc.Outcome, CoprocessorNodeMade);
  DescribeAns (Info->DeviceTree, &mAns.Node, &mAnsDevice);
  return UNIT_TEST_PASSED;
}

/**
  The M4 MacBook Pro with its devices whole (M4Devices.h) and Edits.
**/
STATIC
TEST_MACHINE
M4Whole (
  IN CONST TEST_EDIT  *Edits,
  IN UINTN            EditCount
  )
{
  TEST_MACHINE  Machine;

  Machine                = gM4;
  Machine.ArmIoNodes     = mArmIoOfM4Whole;
  Machine.ArmIoNodeCount = ARRAY_SIZE (mArmIoOfM4Whole);
  Machine.Edits          = Edits;
  Machine.EditCount      = EditCount;
  return Machine;
}

/**
  The tables of the M4 MacBook Pro are the static ones of 816ea14: the MADT, all
  884 bytes; the DBG2, all 84 bytes; the DSDT of the cores, all 331 bytes but the
  checksum (byte 9) and the creator (bytes 28-35), which the ASL compiler that
  made it fills in.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
StaticTables (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  APPLE_CPU         Cpus[APPLE_MAX_CPUS];
  UINTN             Count;
  UINT64            UartBase;
  UINT32            ChipId;
  UINTN             Size;
  UNIT_TEST_STATUS  Status;

  Status = ReadMachine (&gM4, Cpus, &Count, &UartBase, &ChipId);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);

  Size = ReadFile (NULL, "Static816ea14/Madt.acpi", mReference, sizeof (mReference));
  UT_ASSERT_EQUAL (Size, 884);
  UT_ASSERT_EQUAL (MadtSize (Count), Size);
  UT_ASSERT_STATUS_EQUAL (MadtBuild (ChipId, CREATOR_REVISION, Cpus, Count, DISTRIBUTOR_BASE, REDISTRIBUTORS_BASE, mTable), RETURN_SUCCESS);
  UT_ASSERT_MEM_EQUAL (mTable, mReference, Size);

  Size = ReadFile (NULL, "Static816ea14/Dbg2.acpi", mReference, sizeof (mReference));
  UT_ASSERT_EQUAL (Size, 84);
  UT_ASSERT_TRUE (Dbg2Wanted (UartBase));
  UT_ASSERT_EQUAL (Dbg2Size (), Size);
  Dbg2Build (ChipId, CREATOR_REVISION, UartBase, mTable);
  UT_ASSERT_MEM_EQUAL (mTable, mReference, Size);

  Size = ReadFile (NULL, "Static816ea14/Dsdt.aml", mReference, sizeof (mReference));
  UT_ASSERT_EQUAL (Size, 331);
  UT_ASSERT_EQUAL (DsdtSize (Cpus, Count, NULL, 0), Size);
  UT_ASSERT_STATUS_EQUAL (DsdtBuild (ChipId, CREATOR_REVISION, Cpus, Count, NULL, 0, mTable), RETURN_SUCCESS);
  UT_ASSERT_MEM_EQUAL (mTable, mReference, 9);
  UT_ASSERT_MEM_EQUAL (mTable + 10, mReference + 10, 18);
  UT_ASSERT_MEM_EQUAL (mTable + 36, mReference + 36, Size - 36);
  return UNIT_TEST_PASSED;
}

///
/// A machine, and its MADT: each GICC as "number MPIDR efficiency-class", the
/// boot core first; the number of Redistributors
///
typedef struct {
  CONST TEST_MACHINE    *Machine;
  CONST CHAR8           *Expected;
  UINT32                Redistributors;
} MADT_CASE;

STATIC
UNIT_TEST_STATUS
EFIAPI
MadtOfCores (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST MADT_CASE              *Case;
  APPLE_CPU                    Cpus[APPLE_MAX_CPUS];
  UINTN                        Count;
  UINT64                       UartBase;
  UINT32                       ChipId;
  EFI_ACPI_6_4_GIC_STRUCTURE   *Gicc;
  EFI_ACPI_6_4_GICR_STRUCTURE  *Gicr;
  CHAR8                        Text[1024];
  UINTN                        Used;
  UINTN                        Index;
  UNIT_TEST_STATUS             Status;

  Case   = Context;
  Status = ReadMachine (Case->Machine, Cpus, &Count, &UartBase, &ChipId);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  UT_ASSERT_STATUS_EQUAL (MadtBuild (ChipId, CREATOR_REVISION, Cpus, Count, DISTRIBUTOR_BASE, REDISTRIBUTORS_BASE, mTable), RETURN_SUCCESS);
  Gicc = (VOID *)(mTable + sizeof (EFI_ACPI_6_4_MULTIPLE_APIC_DESCRIPTION_TABLE_HEADER));
  for (Index = 0, Used = 0; Index < Count; Index++) {
    Used += AsciiSPrint (
              Text + Used,
              sizeof (Text) - Used,
              "%u %lx %u, ",
              Gicc[Index].AcpiProcessorUid,
              Gicc[Index].MPIDR,
              Gicc[Index].ProcessorPowerEfficiencyClass
              );
  }

  UT_LOG_INFO ("%a\n", Text);
  UT_ASSERT_EQUAL (AsciiStrCmp (Text, Case->Expected), 0);
  Gicr = (VOID *)((UINT8 *)&Gicc[Count] + sizeof (EFI_ACPI_6_4_GIC_DISTRIBUTOR_STRUCTURE));
  UT_ASSERT_EQUAL (Gicr->DiscoveryRangeBaseAddress, REDISTRIBUTORS_BASE);
  UT_ASSERT_EQUAL (Gicr->DiscoveryRangeLength, 0x20000 * Case->Redistributors);
  UT_ASSERT_EQUAL (((EFI_ACPI_DESCRIPTION_HEADER *)mTable)->Length, MadtSize (Count));
  return UNIT_TEST_PASSED;
}

///
/// A package's length before its content of ContentSize bytes, the opcode
/// excepted (ACPI 6.6, 20.2.4): bits 6-7 of the lead byte the number of bytes
/// that follow; with none, bits 0-5 the length, else bits 0-3 its low four bits
/// and each byte that follows the next eight. The length counts these bytes too.
///
typedef struct {
  UINTN          ContentSize;
  CONST CHAR8    *Expected;
  UINTN          ExpectedSize;
} PKG_LENGTH_CASE;

STATIC
UNIT_TEST_STATUS
EFIAPI
PkgLength (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST PKG_LENGTH_CASE  *Case;
  AML_WRITER             Writer;
  UINTN                  Start;

  Case          = Context;
  Writer.Buffer = mPackage;
  Writer.Used   = 0;
  Start         = AmlBegin (&Writer);
  AmlPutBytes (&Writer, mContent, Case->ContentSize);
  AmlEnd (&Writer, Start);
  UT_ASSERT_EQUAL (Writer.Used, Case->ExpectedSize + Case->ContentSize);
  UT_ASSERT_MEM_EQUAL (mPackage, Case->Expected, Case->ExpectedSize);
  return UNIT_TEST_PASSED;
}

/**
  Build the DSDT of these cores and devices into mTable, and check it is what the
  ASL compiler makes of its ASL: the cores and DevicesAsl. iasl signs a table with
  its own creator ID and revision (bytes 28-35) and fills in the checksum (byte 9).
**/
STATIC
UNIT_TEST_STATUS
DsdtIsAsl (
  IN CONST CHAR8              *Name,
  IN CONST APPLE_CPU          *Cpus,
  IN UINTN                    CpuCount,
  IN CONST DSDT_DEVICE *CONST *Devices,
  IN UINTN                    DeviceCount,
  IN CONST CHAR8              *DevicesAsl
  )
{
  STATIC CONST CHAR8  Suffix[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
  UINTN               Size;
  UINTN               Used;
  UINTN               Index;
  CHAR8               File[256];
  CHAR8               Command[1024];

  // The DSDT is built, nothing written beyond it
  Size = DsdtSize (Cpus, CpuCount, Devices, DeviceCount);
  UT_ASSERT_TRUE (Size < sizeof (mTable));
  SetMem (mTable, sizeof (mTable), 0xa5);
  UT_ASSERT_STATUS_EQUAL (DsdtBuild (0x8132, CREATOR_REVISION, Cpus, CpuCount, Devices, DeviceCount, mTable), RETURN_SUCCESS);
  UT_ASSERT_EQUAL (mTable[Size], 0xa5);

  Used = AsciiSPrint (mAsl, sizeof (mAsl), "DefinitionBlock (\"\", \"DSDT\", 2, \"Apple \", \"APPLEEFI\", 0x8132) {\n  Scope (\\_SB) {\n");
  for (Index = 0; Index < CpuCount; Index++) {
    Used += AsciiSPrint (
              mAsl + Used,
              sizeof (mAsl) - Used,
              "    Device (CPU%c) { Name (_HID, \"ACPI0007\") Name (_UID, %u) }\n",
              Suffix[Cpus[Index].Number],
              Cpus[Index].Number
              );
  }

  Used += AsciiSPrint (mAsl + Used, sizeof (mAsl) - Used, "%a  }\n}\n", DevicesAsl);
  AsciiSPrint (File, sizeof (File), "%a.asl", Name);
  UT_ASSERT_TRUE (WriteFile (File, mAsl, Used));
  AsciiSPrint (Command, sizeof (Command), "iasl -p %a/%a %a/%a > %a/iasl.log 2>&1", mWorkDirectory, Name, mWorkDirectory, File, mWorkDirectory);
  if (system (Command) != 0) {
    UT_LOG_ERROR ("iasl does not compile %a/%a, see %a/iasl.log\n", mWorkDirectory, File, mWorkDirectory);
    UT_ASSERT_TRUE (FALSE);
  }

  AsciiSPrint (File, sizeof (File), "%a.aml", Name);
  UT_ASSERT_EQUAL (ReadFile (mWorkDirectory, File, mReference, sizeof (mReference)), Size);
  UT_ASSERT_MEM_EQUAL (mTable, mReference, 9);
  UT_ASSERT_MEM_EQUAL (mTable + 10, mReference + 10, 18);
  UT_ASSERT_MEM_EQUAL (mTable + 36, mReference + 36, Size - 36);

  // Matched: the files go; on a failure they stay in mWorkDirectory to be looked at
  RemoveFile (File);
  AsciiSPrint (File, sizeof (File), "%a.asl", Name);
  RemoveFile (File);
  RemoveFile ("iasl.log");
  return UNIT_TEST_PASSED;
}

///
/// Cores by number
///
typedef struct {
  CONST CHAR8     *Name;
  UINTN           Count;
  CONST UINT32    *Numbers;     // NULL: 0 to Count - 1
} CORES_CASE;

/**
  The DSDT of cores alone. The scope with cores 2 and 3 is 63 bytes long, the
  most one length byte holds; one core more needs two.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
DsdtOfCores (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST CORES_CASE  *Case;
  APPLE_CPU         Cpus[APPLE_MAX_CPUS];
  UINTN             Index;

  Case = Context;
  ZeroMem (Cpus, sizeof (Cpus));
  for (Index = 0; Index < Case->Count; Index++) {
    Cpus[Index].Number = (Case->Numbers != NULL) ? Case->Numbers[Index] : (UINT32)Index;
  }

  return DsdtIsAsl (Case->Name, Cpus, Case->Count, NULL, 0, "");
}

/**
  A device that holds every kind of property, as the ASL compiler writes each.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
PropertyKinds (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  STATIC CONST APPLE_MMIO_RANGE  Memory[] = {
    { 0x1000, 0x1000 }
  };
  STATIC CONST UINT32            Gsiv[]  = { 40 };
  STATIC CONST UINT32            Words[] = { 0, 1, 2, 0xff, 0x100, 0xffff, 0x10000, 0xffffffff };
  STATIC CONST UINT8             Bytes[] = { 0, 1, 0xff };
  CONST DSDT_PROPERTY            Kinds[] = {
    { "zero",         DsdtInteger, 0          },
    { "one",          DsdtInteger, 1          },
    { "byte",         DsdtInteger, 0xff       },
    { "word",         DsdtInteger, 0x100      },
    { "dword",        DsdtInteger, 0xffffffff },
    { "string",       DsdtString,  0, "text",  1 },
    { "empty-string", DsdtString,  0, "",      1 },
    { "strings",      DsdtPackage, 0, "a\0bc", 2 },
    { "words",        DsdtPackage, 0, NULL,    0, (CONST UINT8 *)Words, ARRAY_SIZE (Words) },
    { "bytes",        DsdtPackage, 0, NULL,    0, NULL, 0, Bytes, ARRAY_SIZE (Bytes) },
  };
  CONST DSDT_DEVICE              Device     = { "DEV0", "SLNT9999", Memory, 1, Gsiv, 1, Kinds, ARRAY_SIZE (Kinds) };
  CONST DSDT_DEVICE              *Devices[] = { &Device };

  return DsdtIsAsl (
           "property-kinds",
           NULL,
           0,
           Devices,
           1,
           "    Device (DEV0) {\n"
           "      Name (_HID, \"SLNT9999\")\n"
           "      Name (_UID, 0)\n"
           "      Name (_CCA, 0)\n"
           "      Name (_CRS, ResourceTemplate () {\n"
           "        QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x1000, 0x1FFF, 0x0, 0x1000)\n"
           "        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 40 }\n"
           "      })\n"
           "      Name (_DSD, Package () {\n"
           "        ToUUID (\"daffd814-6eba-4d8c-8a91-bc9bbf4aa301\"),\n"
           "        Package () {\n"
           "          Package (2) { \"zero\", 0 }, Package (2) { \"one\", 1 }, Package (2) { \"byte\", 0xFF }, Package (2) { \"word\", 0x100 },\n"
           "          Package (2) { \"dword\", 0xFFFFFFFF }, Package (2) { \"string\", \"text\" }, Package (2) { \"empty-string\", \"\" },\n"
           "          Package (2) { \"strings\", Package () { \"a\", \"bc\" } },\n"
           "          Package (2) { \"words\", Package () { 0, 1, 2, 0xFF, 0x100, 0xFFFF, 0x10000, 0xFFFFFFFF } },\n"
           "          Package (2) { \"bytes\", Package () { 0, 1, 0xFF } },\n"
           "        }\n"
           "      })\n"
           "    }\n"
           );
}

///
/// A change of the ASL of a node: the line that holds Match, the only one that
/// does, becomes Line, or goes with Line NULL
///
typedef struct {
  CONST CHAR8    *Match;
  CONST CHAR8    *Line;
} ASL_CHANGE;

/**
  Append the ASL of node file Name to mNodesAsl, with Changes made; every change
  matches one line.
**/
STATIC
UNIT_TEST_STATUS
AppendNodeAsl (
  IN CONST CHAR8       *Name,
  IN CONST ASL_CHANGE  *Changes,
  IN UINTN             Count
  )
{
  UINTN        Used;
  UINTN        Matches;
  CONST CHAR8  *Line;
  CONST CHAR8  *End;
  CONST CHAR8  *Put;
  UINTN        Index;

  UT_ASSERT_NOT_EQUAL (ReadFile (NULL, Name, mNodeAsl, sizeof (mNodeAsl)), 0);
  Used    = AsciiStrLen (mNodesAsl);
  Matches = 0;
  for (Line = mNodeAsl; *Line != 0; Line = End + 1) {
    End = AsciiStrStr (Line, "\n");
    Put = Line;
    for (Index = 0; Index < Count; Index++) {
      CHAR8  Text[8192];

      AsciiStrnCpyS (Text, sizeof (Text), Line, End - Line);
      if (AsciiStrStr (Text, Changes[Index].Match) != NULL) {
        Matches++;
        Put = Changes[Index].Line;
      }
    }

    if (Put == Line) {
      Used += AsciiSPrint (mNodesAsl + Used, sizeof (mNodesAsl) - Used, "%.*a\n", End - Line, Line);
    } else if (Put != NULL) {
      Used += AsciiSPrint (mNodesAsl + Used, sizeof (mNodesAsl) - Used, "%a\n", Put);
    }
  }

  UT_ASSERT_EQUAL (Matches, Count);
  return UNIT_TEST_PASSED;
}

///
/// The M4 MacBook Pro with Edits, and the changes these make to AnsNode.asl and
/// SmcNode.asl
///
typedef struct {
  CONST CHAR8         *Name;
  CONST TEST_EDIT     *Edits;
  UINTN               EditCount;
  CONST ASL_CHANGE    *AnsChanges;
  UINTN               AnsCount;
  CONST ASL_CHANGE    *SmcChanges;
  UINTN               SmcCount;
} M4_CASE;

/**
  The M4 MacBook Pro as AcpiPlatformDxe describes it: the cores, the disk
  controller, MTP and SMC, against AnsNode.asl, MtpNode.asl and SmcNode.asl with
  the changes of the case.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
DsdtOfM4 (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST M4_CASE      *Case;
  TEST_MACHINE       Machine;
  CONST DSDT_DEVICE  *Devices[3];
  APPLE_CPU          Cpus[APPLE_MAX_CPUS];
  UINTN              Count;
  UINT64             UartBase;
  UINT32             ChipId;
  UNIT_TEST_STATUS   Status;

  Case    = Context;
  Machine = M4Whole (Case->Edits, Case->EditCount);
  Status  = ReadMachine (&Machine, Cpus, &Count, &UartBase, &ChipId);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = FindNodes (BuiltTree ());
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  mNodesAsl[0] = 0;
  Status       = AppendNodeAsl ("AnsNode.asl", Case->AnsChanges, Case->AnsCount);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = AppendNodeAsl ("MtpNode.asl", NULL, 0);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = AppendNodeAsl ("SmcNode.asl", Case->SmcChanges, Case->SmcCount);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Devices[0] = &mAnsDevice.Dsdt;
  Devices[1] = &mMtp.Dsdt;
  Devices[2] = &mSmc.Dsdt;
  return DsdtIsAsl (Case->Name, Cpus, Count, Devices, ARRAY_SIZE (Devices), mNodesAsl);
}

/**
  The DSDT of the M4 MacBook Pro with its devices whole and Edits, into Dsdt.
**/
STATIC
UNIT_TEST_STATUS
BuildM4Dsdt (
  IN CONST TEST_EDIT  *Edits,
  IN UINTN            EditCount,
  OUT UINT8           *Dsdt,
  OUT UINTN           *Size,
  OUT UINT64          *UartBase
  )
{
  TEST_MACHINE       Machine;
  CONST DSDT_DEVICE  *Devices[3];
  APPLE_CPU          Cpus[APPLE_MAX_CPUS];
  UINTN              Count;
  UINT32             ChipId;
  UNIT_TEST_STATUS   Status;

  Machine = M4Whole (Edits, EditCount);
  Status  = ReadMachine (&Machine, Cpus, &Count, UartBase, &ChipId);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = FindNodes (BuiltTree ());
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Devices[0] = &mAnsDevice.Dsdt;
  Devices[1] = &mMtp.Dsdt;
  Devices[2] = &mSmc.Dsdt;
  *Size      = DsdtSize (Cpus, Count, Devices, ARRAY_SIZE (Devices));
  UT_ASSERT_STATUS_EQUAL (DsdtBuild (ChipId, CREATOR_REVISION, Cpus, Count, Devices, ARRAY_SIZE (Devices), Dsdt), RETURN_SUCCESS);
  return UNIT_TEST_PASSED;
}

/**
  As m1n1 hands the tree over without a host, the name of uart0 cleared: no
  serial port, no DBG2, the same DSDT byte for byte.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
UartNameCleared (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST TEST_EDIT   Edits[] = { EDIT_BYTES ("uart0", "name", "\0\0\0\0\0\0") };
  UINTN             WholeSize;
  UINTN             Size;
  UINT64            UartBase;
  UNIT_TEST_STATUS  Status;

  Status = BuildM4Dsdt (NULL, 0, mReference, &WholeSize, &UartBase);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = BuildM4Dsdt (Edits, ARRAY_SIZE (Edits), mTable, &Size, &UartBase);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  UT_ASSERT_EQUAL (UartBase, 0);
  UT_ASSERT_FALSE (Dbg2Wanted (UartBase));
  UT_ASSERT_EQUAL (Size, WholeSize);
  UT_ASSERT_MEM_EQUAL (mTable, mReference, Size);
  return UNIT_TEST_PASSED;
}

STATIC CONST MADT_CASE  mMadtOfM4OneCore = { &gM4OneCore, "6 10100 1, ", 7 };
STATIC CONST MADT_CASE  mMadtOfOther     = {
  &gOther, "2 10100 1, 3 10101 1, 4 10102 1, 5 10200 1, 6 10201 1, 7 10202 1, 0 0 0, 1 1 0, ", 8
};

STATIC CONST PKG_LENGTH_CASE  mPkgLengths[] = {
  { 0,       "\x01",             1 },
  { 63,      "\x41\x04",         2 },   // 65
  { 4094,    "\x81\x00\x01",     3 },   // 4097
  { 1048573, "\xc1\x00\x00\x01", 4 },   // 0x100001
};

STATIC CONST UINT32      mCores23[]  = { 2, 3 };
STATIC CONST UINT32      mCores012[] = { 0, 1, 2 };
STATIC CONST CORES_CASE  mCores[]    = {
  { "cores-2-3",     ARRAY_SIZE (mCores23),  mCores23  },
  { "cores-0-1-2",   ARRAY_SIZE (mCores012), mCores012 },
  { "cores-0-to-31", 32,                     NULL      },
};

#define QWORD(Base, Last, Size) \
  "            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, " Base ", " Last ", 0x0, " Size ")"
#define PROPERTY(Key, Value)  "                Package (2) { \"" Key "\", " Value " },"

//
// The NVMe window starts where entry 3 does, and holds entry 2 of sart-ans; entry 9
// is its own
//
STATIC CONST TEST_EDIT   mNoSecureBarEdits[]   = { EDIT_NO_PROPERTY ("ans", "nvme-secure-bar") };
STATIC CONST ASL_CHANGE  mNoSecureBarChanges[] = {
  { "// memory ans-3",    QWORD ("0x485CC0000", "0x485D1FFFF", "0x60000") },
  { "// memory ans-nvme", QWORD ("0x4C5CC0000", "0x4C5CCFFFF", "0x10000") },
  { "\"memory-names\"",   PROPERTY (
                            "memory-names",
                            "Package () { \"ans-0\", \"ans-1\", \"ans-nvme\", \"ans-4\", \"ans-5\", \"ans-6\", \"ans-7\", "
                            "\"ans-8\", \"ans-9\", \"ans-10\", \"ans-11\", \"ans-12\", \"sart-ans-0\", \"sart-ans-1\", \"ans-pmgr\" }"
                            ) },
  { "\"nvme-secure-bar\"", NULL                                           },
};

//
// Values the M4's tree has none of: several strings, more words than a package
// holds (255 in the first, 45 in a second with "+1"), a length that is not a
// multiple of 4, which is a package of bytes. The words are made up: word n is
// n * 0x01234567 + n / 3.
//
STATIC UINT32            mManyWords[300];
STATIC CHAR8             mValueShapesLine[16384];
STATIC CONST TEST_EDIT   mValueShapesEdits[] = {
  EDIT_BYTES ("smc", "x-strings", "a\0bc\0"),
  { "smc", "x-words", mManyWords, sizeof (mManyWords) },
  EDIT_BYTES ("smc", "x-odd", "\1\2\3\4\5"),
};
STATIC CONST ASL_CHANGE  mValueShapesChanges[] = {
  { "\"smc/timers-reg-index\"", mValueShapesLine }
};

STATIC CONST M4_CASE  mM4Cases[] = {
  { "m4-macbook-pro",               NULL,              0,                               NULL,                0,                                 NULL,                0                                 },
  { "m4-macbook-pro-no-secure-bar", mNoSecureBarEdits, ARRAY_SIZE (mNoSecureBarEdits), mNoSecureBarChanges, ARRAY_SIZE (mNoSecureBarChanges), NULL,                0                                 },
  { "m4-macbook-pro-value-shapes",  mValueShapesEdits, ARRAY_SIZE (mValueShapesEdits), NULL,                0,                                 mValueShapesChanges, ARRAY_SIZE (mValueShapesChanges) },
};

/**
  The made-up words, and the line of ASL that replaces "smc/timers-reg-index":
  that property, then the made-up ones.
**/
STATIC
VOID
MakeValueShapes (
  VOID
  )
{
  UINTN  Index;
  UINTN  Used;

  for (Index = 0; Index < ARRAY_SIZE (mManyWords); Index++) {
    mManyWords[Index] = (UINT32)(Index * 0x01234567 + Index / 3);
  }

  Used = AsciiSPrint (
           mValueShapesLine,
           sizeof (mValueShapesLine),
           "%a\n%a",
           PROPERTY ("smc/timers-reg-index", "2"),
           PROPERTY ("smc/x-strings", "Package () { \"a\", \"bc\" }")
           );
  for (Index = 0; Index < ARRAY_SIZE (mManyWords); Index++) {
    if ((Index == 0) || (Index == 255)) {
      Used += AsciiSPrint (
                mValueShapesLine + Used,
                sizeof (mValueShapesLine) - Used,
                "%a\n                Package (2) { \"smc/x-words%a\", Package () { 0x%X",
                (Index == 0) ? "" : " } },",
                (Index == 0) ? "" : "+1",
                mManyWords[Index]
                );
    } else {
      Used += AsciiSPrint (mValueShapesLine + Used, sizeof (mValueShapesLine) - Used, ", 0x%X", mManyWords[Index]);
    }
  }

  AsciiSPrint (mValueShapesLine + Used, sizeof (mValueShapesLine) - Used, " } },\n%a", PROPERTY ("smc/x-odd", "Package () { 1, 2, 3, 4, 5 }"));
}

int
main (
  int   argc,
  char  *argv[]
  )
{
  UNIT_TEST_FRAMEWORK_HANDLE  Framework;
  UNIT_TEST_SUITE_HANDLE      Madt;
  UNIT_TEST_SUITE_HANDLE      Aml;
  UNIT_TEST_SUITE_HANDLE      Dsdt;
  EFI_STATUS                  Status;
  UINTN                       Index;
  CHAR8                       Description[128];

  if (mkdtemp (mWorkDirectory) == NULL) {
    return 1;
  }

  MakeValueShapes ();
  Status = InitUnitTestFramework (&Framework, UNIT_TEST_NAME, gEfiCallerBaseName, UNIT_TEST_VERSION);
  if (EFI_ERROR (Status)) {
    return 1;
  }

  CreateUnitTestSuite (&Madt, Framework, "MADT and DBG2", "AcpiTables.Madt", NULL, NULL);
  AddTestCase (Madt, "M4 MacBook Pro: MADT, DBG2 and the DSDT of the cores are the static ones of 816ea14", "StaticTables", StaticTables, NULL, NULL, NULL);
  AddTestCase (Madt, "M4 MacBook Pro on one core: core 6, Redistributors for 0 to 6", "MadtOfCores", MadtOfCores, NULL, NULL, (VOID *)&mMadtOfM4OneCore);
  AddTestCase (Madt, "Eight cores started on core 2: the boot core first, the numbers below it last", "MadtOfCores", MadtOfCores, NULL, NULL, (VOID *)&mMadtOfOther);

  CreateUnitTestSuite (&Aml, Framework, "AML", "AcpiTables.Aml", NULL, NULL);
  for (Index = 0; Index < ARRAY_SIZE (mPkgLengths); Index++) {
    AsciiSPrint (Description, sizeof (Description), "Content of %u bytes, %u bytes of length before it", mPkgLengths[Index].ContentSize, mPkgLengths[Index].ExpectedSize);
    AddTestCase (Aml, Description, "PkgLength", PkgLength, NULL, NULL, (VOID *)&mPkgLengths[Index]);
  }

  CreateUnitTestSuite (&Dsdt, Framework, "DSDT, against iasl", "AcpiTables.Dsdt", NULL, NULL);
  for (Index = 0; Index < ARRAY_SIZE (mCores); Index++) {
    AddTestCase (Dsdt, (CHAR8 *)mCores[Index].Name, "DsdtOfCores", DsdtOfCores, NULL, NULL, (VOID *)&mCores[Index]);
  }

  AddTestCase (Dsdt, "property-kinds", "PropertyKinds", PropertyKinds, NULL, NULL, NULL);
  for (Index = 0; Index < ARRAY_SIZE (mM4Cases); Index++) {
    AddTestCase (Dsdt, (CHAR8 *)mM4Cases[Index].Name, "DsdtOfM4", DsdtOfM4, NULL, NULL, (VOID *)&mM4Cases[Index]);
  }

  AddTestCase (Dsdt, "The name of uart0 cleared: no DBG2, the DSDT byte for byte", "UartNameCleared", UartNameCleared, NULL, NULL, NULL);

  Status = RunAllTestSuites (Framework);
  FreeUnitTestFramework (Framework);
  rmdir (mWorkDirectory);       // fails, and keeps the files, when a DSDT did not match
  return EFI_ERROR (Status) ? 1 : 0;
}
