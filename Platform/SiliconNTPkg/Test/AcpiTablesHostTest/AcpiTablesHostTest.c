/** @file
  Host-based unit tests of the ACPI tables the firmware builds at boot (MADT,
  PPTT, DBG2, DSDT): from a device tree the test builds, through
  Library/AppleDTLib, to what Drivers/AcpiPlatformDxe produces.

  For the tree of the M4 MacBook Pro the MADT and the DBG2 must be the tables the
  firmware had as static tables before (commit 816ea14), byte for byte, but for
  the efficiency class of the performance cores in the MADT; the DSDT of the
  cores must be what the ASL compiler made of its ASL, which is that of 816ea14
  with the cores named C000 to C009 (ExpectedAml.h). The DSDTs of the small cases
  must be what the ASL compiler made of their ASL (ExpectedAml.h). The nodes of the disk controller, MTP and SMC
  must hold the resources of the node the M4 MacBook Pro must get, written from
  the tree of run R46 by other means than the firmware's code (SiliconNT
  docs/findings/0086).

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "M4Devices.h"
#include "ExpectedAml.h"

#include "../../Drivers/AcpiPlatformDxe/AcpiTableBuilder.h"
#include "../../Drivers/AcpiPlatformDxe/AmlWriter.h"
#include "../../Drivers/AcpiPlatformDxe/AnsNode.h"
#include "../../Drivers/AcpiPlatformDxe/CoprocessorNode.h"

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UnitTestLib.h>

#define UNIT_TEST_NAME     "ACPI Tables Host Unit Tests"
#define UNIT_TEST_VERSION  "1.0"

//
// What the EL2 layer emulates and what the platform description file sets
//
#define DISTRIBUTOR_BASE     0x5000000000ULL
#define REDISTRIBUTORS_BASE  0x5100000000ULL
#define CREATOR_REVISION     1

//
// The memory reserved for MTP's driver, as AcpiPlatformDxe might find it
//
STATIC CONST APPLE_MMIO_RANGE  mMtpBuffers = { 0x10012340000ULL, SIZE_1MB };

STATIC UINT8             mTable[131072];
STATIC UINT8             mReference[131072];
STATIC UINT8             mContent[0x100000];
STATIC UINT8             mPackage[0x100010];
STATIC UINT32            mManyWords[300];
STATIC ANS_NODE          mAns;
STATIC ANS_DEVICE        mAnsDevice;
STATIC COPROCESSOR_NODE  mMtp;
STATIC COPROCESSOR_NODE  mSmc;

/**
  What the firmware reads from the tree of Machine: the cores, which the caller
  frees, the serial port as the entry code does (no uart0 is no port), the chip.
**/
STATIC
UNIT_TEST_STATUS
ReadMachine (
  IN CONST TEST_MACHINE  *Machine,
  OUT APPLE_CPU          **Cpus,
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

STATIC CONST UINT8  mDepOnSmc[] = {
  0x08, '_', 'D', 'E', 'P', 0x12, 0x06, 0x01, 'S', 'M', 'C', '0'
};

// How many times Needle is in Data
STATIC
UINTN
CountOf (
  IN CONST UINT8  *Data,
  IN UINTN        Size,
  IN CONST UINT8  *Needle,
  IN UINTN        NeedleSize
  )
{
  UINTN  Count = 0;
  UINTN  At;

  for (At = 0; At + NeedleSize <= Size; At++) {
    Count += CompareMem (Data + At, Needle, NeedleSize) == 0;
  }

  return Count;
}

/**
  The three nodes of a tree, all made; MTP0 depends on SMC0.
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
  DescribeMtpNode (Info, &mMtpBuffers, &mMtp);
  MtpStartsAfterSmc (&mMtp, &mSmc);
  return UNIT_TEST_PASSED;
}

/**
  The DSDT of the M4 MacBook Pro with its devices whole (M4Devices.h) and Edits,
  into Dsdt; nothing written beyond it.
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
  APPLE_CPU          *Cpus;
  UINTN              Count;
  UINT32             ChipId;
  UNIT_TEST_STATUS   Status;

  Machine                = gM4;
  Machine.ArmIoNodes     = mArmIoOfM4Whole;
  Machine.ArmIoNodeCount = ARRAY_SIZE (mArmIoOfM4Whole);
  Machine.Edits          = Edits;
  Machine.EditCount      = EditCount;
  Status                 = ReadMachine (&Machine, &Cpus, &Count, UartBase, &ChipId);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = FindNodes (BuiltTree ());
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Devices[0] = &mAnsDevice.Dsdt;
  Devices[1] = &mMtp.Dsdt;
  Devices[2] = &mSmc.Dsdt;
  *Size      = DsdtSize (Cpus, Count, Devices, ARRAY_SIZE (Devices));
  UT_ASSERT_TRUE (*Size < sizeof (mTable));
  SetMem (Dsdt, *Size + 1, 0xa5);
  DsdtBuild (ChipId, CREATOR_REVISION, Cpus, Count, Devices, ARRAY_SIZE (Devices), Dsdt);
  FreePool (Cpus);
  UT_ASSERT_EQUAL (Dsdt[*Size], 0xa5);
  return UNIT_TEST_PASSED;
}

/**
  The tables of the M4 MacBook Pro: the MADT, all 884 bytes, that of 816ea14 with
  efficiency class 2 for the performance cores; the DBG2, all 84 bytes, that of
  816ea14; the DSDT of the cores, all 331 bytes but the checksum (byte 9) and the
  creator (bytes 28-35), which the ASL compiler that made it filled in.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
StaticTables (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  APPLE_CPU         *Cpus;
  UINTN             Count;
  UINT64            UartBase;
  UINT32            ChipId;
  UNIT_TEST_STATUS  Status;

  Status = ReadMachine (&gM4, &Cpus, &Count, &UartBase, &ChipId);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);

  UT_ASSERT_EQUAL (MadtSize (Count), sizeof (mStaticMadt));
  UT_ASSERT_STATUS_EQUAL (MadtBuild (ChipId, CREATOR_REVISION, Cpus, Count, DISTRIBUTOR_BASE, REDISTRIBUTORS_BASE, mTable), RETURN_SUCCESS);
  UT_ASSERT_MEM_EQUAL (mTable, mStaticMadt, sizeof (mStaticMadt));

  UT_ASSERT_TRUE (Dbg2Wanted (UartBase));
  UT_ASSERT_EQUAL (Dbg2Size (), sizeof (mStaticDbg2));
  Dbg2Build (ChipId, CREATOR_REVISION, UartBase, mTable);
  UT_ASSERT_MEM_EQUAL (mTable, mStaticDbg2, sizeof (mStaticDbg2));

  UT_ASSERT_EQUAL (DsdtSize (Cpus, Count, NULL, 0), sizeof (mStaticDsdt));
  DsdtBuild (ChipId, CREATOR_REVISION, Cpus, Count, NULL, 0, mTable);
  FreePool (Cpus);
  UT_ASSERT_MEM_EQUAL (mTable, mStaticDsdt, 9);
  UT_ASSERT_MEM_EQUAL (mTable + 10, mStaticDsdt + 10, 18);
  UT_ASSERT_MEM_EQUAL (mTable + 36, mStaticDsdt + 36, sizeof (mStaticDsdt) - 36);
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
  APPLE_CPU                    *Cpus;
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
  Status = ReadMachine (Case->Machine, &Cpus, &Count, &UartBase, &ChipId);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  UT_ASSERT_STATUS_EQUAL (MadtBuild (ChipId, CREATOR_REVISION, Cpus, Count, DISTRIBUTOR_BASE, REDISTRIBUTORS_BASE, mTable), RETURN_SUCCESS);
  FreePool (Cpus);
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

/**
  One core of a class the firmware does not know: every core gets efficiency
  class 0.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
MadtUnknownClass (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  APPLE_CPU                   *Cpus;
  UINTN                       Count;
  UINT64                      UartBase;
  UINT32                      ChipId;
  EFI_ACPI_6_4_GIC_STRUCTURE  *Gicc;
  UINTN                       Index;
  UNIT_TEST_STATUS            Status;

  Status = ReadMachine (&gM4, &Cpus, &Count, &UartBase, &ChipId);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Cpus[0].Class = AppleCpuUnknown;
  UT_ASSERT_STATUS_EQUAL (MadtBuild (ChipId, CREATOR_REVISION, Cpus, Count, DISTRIBUTOR_BASE, REDISTRIBUTORS_BASE, mTable), RETURN_SUCCESS);
  FreePool (Cpus);
  Gicc = (VOID *)(mTable + sizeof (EFI_ACPI_6_4_MULTIPLE_APIC_DESCRIPTION_TABLE_HEADER));
  for (Index = 0; Index < Count; Index++) {
    UT_ASSERT_EQUAL (Gicc[Index].ProcessorPowerEfficiencyClass, 0);
  }

  return UNIT_TEST_PASSED;
}

///
/// A machine, and its PPTT: each structure in the order of the table, a node as
/// "N<flags> ^<parent> #<ACPI processor ID> <private resources>", a cache as
/// "C<flags> <cache type> <size> ><next level>"; flags and size in hex, the
/// other structures by their place in the table, from 0, -1 for none.
///
typedef struct {
  CONST TEST_MACHINE    *Machine;
  CONST CHAR8           *Expected;
} PPTT_CASE;

/**
  The place in Offsets of Offset, -1 if it is not there.
**/
STATIC
INT32
Place (
  IN CONST UINT32  *Offsets,
  IN UINTN         Count,
  IN UINT32        Offset
  )
{
  UINTN  Index;

  for (Index = 0; Index < Count; Index++) {
    if (Offsets[Index] == Offset) {
      return (INT32)Index;
    }
  }

  return -1;
}

STATIC
UNIT_TEST_STATUS
EFIAPI
PpttOfCores (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST PPTT_CASE                        *Case;
  APPLE_CPU                              *Cpus;
  UINTN                                  Count;
  UINT64                                 UartBase;
  UINT32                                 ChipId;
  EFI_ACPI_DESCRIPTION_HEADER            *Header;
  EFI_ACPI_6_4_PPTT_STRUCTURE_PROCESSOR  *Node;
  EFI_ACPI_6_4_PPTT_STRUCTURE_CACHE      *Cache;
  UINT32                                 *Resources;
  UINT32                                 Offsets[64];
  UINTN                                  Places;
  UINT32                                 Offset;
  CHAR8                                  Text[2048];
  UINTN                                  Used;
  UINTN                                  Index;
  UINTN                                  Resource;
  UNIT_TEST_STATUS                       Status;

  Case   = Context;
  Status = ReadMachine (Case->Machine, &Cpus, &Count, &UartBase, &ChipId);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  PpttBuild (ChipId, CREATOR_REVISION, Cpus, Count, mTable);
  Header = (VOID *)mTable;
  UT_ASSERT_EQUAL (Header->Length, PpttSize (Cpus, Count));
  FreePool (Cpus);
  UT_ASSERT_EQUAL (Header->Signature, EFI_ACPI_6_4_PROCESSOR_PROPERTIES_TOPOLOGY_TABLE_STRUCTURE_SIGNATURE);
  UT_ASSERT_EQUAL (Header->Revision, 3);
  UT_ASSERT_EQUAL (Header->OemRevision, ChipId);

  for (Places = 0, Offset = sizeof (*Header); Offset < Header->Length; Offset += mTable[Offset + 1]) {
    UT_ASSERT_TRUE (Places < ARRAY_SIZE (Offsets));
    Offsets[Places++] = Offset;
  }

  UT_ASSERT_EQUAL (Offset, Header->Length);

  for (Index = 0, Used = 0; Index < Places; Index++) {
    Node  = (VOID *)(mTable + Offsets[Index]);
    Cache = (VOID *)Node;
    if (Node->Type == EFI_ACPI_6_4_PPTT_TYPE_PROCESSOR) {
      UT_ASSERT_EQUAL (Node->Length, sizeof (*Node) + Node->NumberOfPrivateResources * sizeof (UINT32));
      Used += AsciiSPrint (
                Text + Used,
                sizeof (Text) - Used,
                "N%x ^%d #%u",
                ReadUnaligned32 ((UINT32 *)&Node->Flags),
                Place (Offsets, Places, Node->Parent),
                Node->AcpiProcessorId
                );
      Resources = (UINT32 *)(Node + 1);
      for (Resource = 0; Resource < Node->NumberOfPrivateResources; Resource++) {
        Used += AsciiSPrint (Text + Used, sizeof (Text) - Used, " %d", Place (Offsets, Places, Resources[Resource]));
      }
    } else {
      UT_ASSERT_EQUAL (Cache->Type, EFI_ACPI_6_4_PPTT_TYPE_CACHE);
      UT_ASSERT_EQUAL (Cache->Length, sizeof (*Cache));
      Used += AsciiSPrint (
                Text + Used,
                sizeof (Text) - Used,
                "C%x %u %x >%d",
                ReadUnaligned32 ((UINT32 *)&Cache->Flags),
                Cache->Attributes.CacheType,
                Cache->Size,
                Place (Offsets, Places, Cache->NextLevelOfCache)
                );
    }

    Used += AsciiSPrint (Text + Used, sizeof (Text) - Used, ", ");
  }

  UT_LOG_INFO ("%a\n", Text);
  UT_ASSERT_EQUAL (AsciiStrCmp (Text, Case->Expected), 0);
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
  Build the DSDT of these cores and devices into mTable, nothing written beyond
  it, and check it is Expected, which the ASL compiler made: all of it but the
  checksum (byte 9) and the creator (bytes 28-35), which iasl fills in.
**/
STATIC
UNIT_TEST_STATUS
DsdtIs (
  IN CONST UINT8              *Expected,
  IN UINTN                    ExpectedSize,
  IN CONST APPLE_CPU          *Cpus,
  IN UINTN                    CpuCount,
  IN CONST DSDT_DEVICE *CONST *Devices,
  IN UINTN                    DeviceCount
  )
{
  UINTN  Size;

  Size = DsdtSize (Cpus, CpuCount, Devices, DeviceCount);
  UT_ASSERT_EQUAL (Size, ExpectedSize);
  SetMem (mTable, Size + 1, 0xa5);
  DsdtBuild (0x8132, CREATOR_REVISION, Cpus, CpuCount, Devices, DeviceCount, mTable);
  UT_ASSERT_EQUAL (mTable[Size], 0xa5);
  UT_ASSERT_MEM_EQUAL (mTable, Expected, 9);
  UT_ASSERT_MEM_EQUAL (mTable + 10, Expected + 10, 18);
  UT_ASSERT_MEM_EQUAL (mTable + 36, Expected + 36, Size - 36);
  return UNIT_TEST_PASSED;
}

///
/// Cores by number, and their DSDT
///
typedef struct {
  UINTN           Count;
  CONST UINT32    *Numbers;     // NULL: 0 to Count - 1
  CONST UINT8     *Expected;
  UINTN           ExpectedSize;
} CORES_CASE;

/**
  The DSDT of cores alone: for each a Device (C<nnn>) { Name (_HID, "ACPI0007")
  Name (_UID, <n>) } in Scope (\_SB), nnn the number n in three hexadecimal
  digits. The scope with cores 2 and 3 is 63 bytes long, the most one length byte
  holds; one core more needs two.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
DsdtOfCores (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST CORES_CASE  *Case;
  APPLE_CPU         Cpus[36];     // as many as the largest case has
  UINTN             Index;

  Case = Context;
  ZeroMem (Cpus, sizeof (Cpus));
  for (Index = 0; Index < Case->Count; Index++) {
    Cpus[Index].Number = (Case->Numbers != NULL) ? Case->Numbers[Index] : (UINT32)Index;
  }

  return DsdtIs (Case->Expected, Case->ExpectedSize, Cpus, Case->Count, NULL, 0);
}

/**
  A device that holds every kind of property, as the ASL compiler writes each:

    Device (DEV0) {
      Name (_HID, "SLNT9999")
      Name (_UID, 0)
      Name (_CCA, 0)
      Name (_CRS, ResourceTemplate () {
        QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x1000, 0x1FFF, 0x0, 0x1000)
        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 40 }
      })
      Name (_DSD, Package () {
        ToUUID ("daffd814-6eba-4d8c-8a91-bc9bbf4aa301"),
        Package () {
          Package (2) { "zero", 0 }, Package (2) { "one", 1 }, Package (2) { "byte", 0xFF }, Package (2) { "word", 0x100 },
          Package (2) { "dword", 0xFFFFFFFF }, Package (2) { "string", "text" }, Package (2) { "empty-string", "" },
          Package (2) { "strings", Package () { "a", "bc" } },
          Package (2) { "words", Package () { 0, 1, 2, 0xFF, 0x100, 0xFFFF, 0x10000, 0xFFFFFFFF } },
          Package (2) { "bytes", Package () { 0, 1, 0xFF } },
        }
      })
    }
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

  return DsdtIs (mPropertyKindsAml, sizeof (mPropertyKindsAml), NULL, 0, Devices, 1);
}

/**
  A node as text: name and hardware ID; each register range as base+size; the
  GSIVs; how many properties.
**/
STATIC
VOID
NodeText (
  IN CONST DSDT_DEVICE  *Device,
  OUT CHAR8             *Text,
  IN UINTN              Room
  )
{
  UINTN  Used;
  UINTN  Index;

  Used = AsciiSPrint (Text, Room, "%.4a %a; ", Device->Name, Device->Hid);
  for (Index = 0; Index < Device->MemoryCount; Index++) {
    Used += AsciiSPrint (Text + Used, Room - Used, "%lx+%lx; ", Device->Memory[Index].Base, Device->Memory[Index].Size);
  }

  Used += AsciiSPrint (Text + Used, Room - Used, "GSIV");
  for (Index = 0; Index < Device->GsivCount; Index++) {
    Used += AsciiSPrint (Text + Used, Room - Used, " %u", Device->Gsiv[Index]);
  }

  AsciiSPrint (Text + Used, Room - Used, "; %u properties", Device->PropertyCount);
}

/**
  The node is Expected (NodeText).
**/
STATIC
UNIT_TEST_STATUS
NodeIs (
  IN CONST DSDT_DEVICE  *Device,
  IN CONST CHAR8        *Expected
  )
{
  CHAR8  Text[2048];

  NodeText (Device, Text, sizeof (Text));
  UT_LOG_INFO ("%a\n", Text);
  UT_ASSERT_EQUAL (AsciiStrCmp (Text, Expected), 0);
  return UNIT_TEST_PASSED;
}

/**
  The property Key of the node, NULL when it has none.
**/
STATIC
CONST DSDT_PROPERTY *
FindProperty (
  IN CONST DSDT_DEVICE  *Device,
  IN CONST CHAR8        *Key
  )
{
  UINTN  Index;

  for (Index = 0; Index < Device->PropertyCount; Index++) {
    if (AsciiStrCmp (Device->Properties[Index].Key, Key) == 0) {
      return &Device->Properties[Index];
    }
  }

  return NULL;
}

/**
  The property Key of the node is a package of strings only: Expected, the strings
  one after the other, each ended by a zero.
**/
STATIC
UNIT_TEST_STATUS
StringsAre (
  IN CONST DSDT_DEVICE  *Device,
  IN CONST CHAR8        *Key,
  IN CONST CHAR8        *Expected,
  IN UINTN              ExpectedSize,
  IN UINTN              ExpectedCount
  )
{
  CONST DSDT_PROPERTY  *Property;

  Property = FindProperty (Device, Key);
  UT_ASSERT_TRUE (Property != NULL);
  UT_ASSERT_EQUAL (Property->Kind, DsdtPackage);
  UT_ASSERT_EQUAL (Property->StringCount, ExpectedCount);
  UT_ASSERT_EQUAL (Property->WordCount + Property->ByteCount, 0);
  UT_ASSERT_MEM_EQUAL (Property->Strings, Expected, ExpectedSize);
  return UNIT_TEST_PASSED;
}

#define STRINGS_ARE(Device, Key, Expected, Count)  StringsAre (Device, Key, Expected, sizeof (Expected), Count)

//
// The three nodes the M4 MacBook Pro must get: their resources (the "memory"
// lines and "line" lines of the ASL in docs/findings/0086) and how many
// properties each has
//
#define M4_ANS_RANGES_0_TO_7 \
  "ANS0 SLNT0001; 481600000+88000; 481050000+4000; 485CC0000+60000; 483000000+1000000; 485B90000+C000; " \
  "485D47C00+4000; 485D60000+8000; 485D70000+8000; "
#define M4_ANS_RANGES_9_TO_14 \
  "485C00000+4000; 485C20000+4000; 485B00000+30000; 485C50000+C000; 485D44000+3C00; 380700538+4; " \
  "GSIV 255 254 257 256 258; "
#define M4_MTP \
  "MTP0 SLNT0002; 394600000+88000; 394050000+4000; 394800000+C000; 394810000+4000; 394B00000+1000; " \
  "394B14000+1000; 394B30000+1000; 394B34000+1000; 394B28000+1000; 394B2C000+1000; 394C00000+140000; " \
  "10012340000+100000; GSIV 287 286 289 288 284 285; 61 properties"
#define M4_SMC_RESOURCES \
  "SMC0 SLNT0003; 38C600000+88000; 38C050000+4000; 38C810000+100; 38DE00000+100000; GSIV 144 143 146 145; "

/**
  The M4 MacBook Pro as AcpiPlatformDxe describes it: the disk controller with its
  NVMe window behind "nvme-secure-bar" (ans-nvme), MTP with the stream of its DART
  and the memory reserved for its driver last (mtp-buffers), and SMC.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
NodesOfM4 (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  UINTN                Size;
  UINT64               UartBase;
  UNIT_TEST_STATUS     Status;
  CONST DSDT_PROPERTY  *SecureBar;
  CONST DSDT_PROPERTY  *Stream;

  Status = BuildM4Dsdt (NULL, 0, mTable, &Size, &UartBase);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = NodeIs (&mAnsDevice.Dsdt, M4_ANS_RANGES_0_TO_7 "4C5CC0000+60000; " M4_ANS_RANGES_9_TO_14 "37 properties");
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = NodeIs (&mMtp.Dsdt, M4_MTP);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = NodeIs (&mSmc.Dsdt, M4_SMC_RESOURCES "55 properties");
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  // Name (_DEP, Package () { SMC0 }) as iasl makes it, once: in MTP0
  UT_ASSERT_EQUAL (CountOf (mTable, Size, mDepOnSmc, sizeof (mDepOnSmc)), 1);
  Status = STRINGS_ARE (
             &mAnsDevice.Dsdt,
             "memory-names",
             "ans-0\0ans-1\0ans-3\0ans-4\0ans-5\0ans-6\0ans-7\0ans-8\0ans-nvme\0ans-10\0ans-11\0ans-12\0sart-ans-0\0sart-ans-1\0ans-pmgr",
             15
             );
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  SecureBar = FindProperty (&mAnsDevice.Dsdt, "nvme-secure-bar");
  UT_ASSERT_TRUE (SecureBar != NULL);
  UT_ASSERT_EQUAL (SecureBar->Kind, DsdtInteger);
  UT_ASSERT_EQUAL (SecureBar->Integer, 1);
  Status = STRINGS_ARE (
             &mMtp.Dsdt,
             "memory-names",
             "mtp-0\0mtp-1\0dart-mtp-0\0dart-mtp-1\0dockchannel-mtp-0\0dockchannel-mtp-1\0dockchannel-mtp-2\0"
             "dockchannel-mtp-3\0dockchannel-mtp-4\0dockchannel-mtp-5\0mtp-sram\0mtp-buffers",
             12
             );
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Stream =FindProperty (&mMtp.Dsdt, "mapper-mtp/reg");
  UT_ASSERT_TRUE (Stream != NULL);
  UT_ASSERT_EQUAL (Stream->Kind, DsdtInteger);
  UT_ASSERT_EQUAL (Stream->Integer, 0);
  return UNIT_TEST_PASSED;
}

/**
  Without "nvme-secure-bar" the NVMe window starts where entry 3 does, and holds
  entry 2 of sart-ans; entry 9 is its own.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
AnsWithoutSecureBar (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST TEST_EDIT   Edits[] = { EDIT_NO_PROPERTY ("ans", "nvme-secure-bar") };
  UINTN             Size;
  UINT64            UartBase;
  UNIT_TEST_STATUS  Status;

  Status = BuildM4Dsdt (Edits, ARRAY_SIZE (Edits), mTable, &Size, &UartBase);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = NodeIs (&mAnsDevice.Dsdt, M4_ANS_RANGES_0_TO_7 "4C5CC0000+10000; " M4_ANS_RANGES_9_TO_14 "36 properties");
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = STRINGS_ARE (
             &mAnsDevice.Dsdt,
             "memory-names",
             "ans-0\0ans-1\0ans-nvme\0ans-4\0ans-5\0ans-6\0ans-7\0ans-8\0ans-9\0ans-10\0ans-11\0ans-12\0sart-ans-0\0sart-ans-1\0ans-pmgr",
             15
             );
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  UT_ASSERT_TRUE (FindProperty (&mAnsDevice.Dsdt, "nvme-secure-bar") == NULL);
  return UNIT_TEST_PASSED;
}

/**
  Values the M4's tree has none of, added to SMC: several strings, more words than
  a package holds, a length that is not a multiple of 4. The strings are a package
  of strings; the words are split into a package of the first 255 and one of the
  other 45, named with "+1"; the odd length is a package of bytes. The words are
  made up: word n is n * 0x01234567 + n / 3.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
SmcValueShapes (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  CONST TEST_EDIT      Edits[] = {
    EDIT_BYTES ("smc", "x-strings", "a\0bc\0"),
    { "smc", "x-words", mManyWords, sizeof (mManyWords) },
    EDIT_BYTES ("smc", "x-odd", "\1\2\3\4\5"),
  };
  UINTN                Size;
  UINT64               UartBase;
  UINTN                Index;
  UNIT_TEST_STATUS     Status;
  CONST DSDT_PROPERTY  *Words;
  CONST DSDT_PROPERTY  *MoreWords;
  CONST DSDT_PROPERTY  *Odd;

  for (Index = 0; Index < ARRAY_SIZE (mManyWords); Index++) {
    mManyWords[Index] = (UINT32)(Index * 0x01234567 + Index / 3);
  }

  Status = BuildM4Dsdt (Edits, ARRAY_SIZE (Edits), mTable, &Size, &UartBase);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = NodeIs (&mSmc.Dsdt, M4_SMC_RESOURCES "59 properties");
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Status = STRINGS_ARE (&mSmc.Dsdt, "smc/x-strings", "a\0bc", 2);
  UT_ASSERT_EQUAL (Status, UNIT_TEST_PASSED);
  Words     = FindProperty (&mSmc.Dsdt, "smc/x-words");
  MoreWords = FindProperty (&mSmc.Dsdt, "smc/x-words+1");
  Odd       = FindProperty (&mSmc.Dsdt, "smc/x-odd");
  UT_ASSERT_TRUE (Words != NULL);
  UT_ASSERT_TRUE (MoreWords != NULL);
  UT_ASSERT_TRUE (Odd != NULL);
  UT_ASSERT_EQUAL (Words->WordCount, 255);
  UT_ASSERT_MEM_EQUAL (Words->Words, mManyWords, 255 * sizeof (UINT32));
  UT_ASSERT_EQUAL (MoreWords->WordCount, 45);
  UT_ASSERT_MEM_EQUAL (MoreWords->Words, &mManyWords[255], 45 * sizeof (UINT32));
  UT_ASSERT_EQUAL (Odd->StringCount + Odd->WordCount, 0);
  UT_ASSERT_EQUAL (Odd->ByteCount, 5);
  UT_ASSERT_MEM_EQUAL (Odd->Bytes, "\1\2\3\4\5", 5);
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

STATIC CONST MADT_CASE  mMadtOfM4OneCore = { &gM4OneCore, "6 10100 2, ", 7 };
STATIC CONST MADT_CASE  mMadtOfOther     = {
  &gOther, "2 10100 2, 3 10101 2, 4 10102 2, 5 10200 2, 6 10201 2, 7 10202 2, 0 0 0, 1 1 0, ", 8
};
STATIC CONST MADT_CASE  mMadtOfM1Ultra = {
  &gM1Ultra,
  "2 10100 2, 3 10101 2, 4 10102 2, 5 10103 2, 6 10200 2, 7 10201 2, 8 10202 2, 9 10203 2, "
  "10 800 0, 11 801 0, 12 10900 2, 13 10901 2, 14 10902 2, 15 10903 2, 16 10A00 2, 17 10A01 2, 18 10A02 2, 19 10A03 2, "
  "0 0 0, 1 1 0, ",
  20
};
STATIC CONST MADT_CASE  mMadtOfM5Ultra = {
  &gM5Ultra,
  "12 10200 2, 13 10201 2, 14 10202 2, 15 10203 2, 16 10204 2, 17 10205 2, 18 41000 1, 19 41001 1, 20 41002 1, 21 41003 1, 22 41004 1, 23 41005 1, "
  "24 41100 1, 25 41101 1, 26 41102 1, 27 41103 1, 28 41104 1, 29 41105 1, 30 11200 2, 31 11201 2, 32 11202 2, 33 11203 2, 34 11204 2, 35 11205 2, "
  "0 40000 1, 1 40001 1, 2 40002 1, 3 40003 1, 4 40004 1, 5 40005 1, 6 40100 1, 7 40101 1, 8 40102 1, 9 40103 1, 10 40104 1, 11 40105 1, ",
  36
};

//
// The chip; the private caches of the cores of two levels, level 1 instruction
// and data; then each cluster: its shared cache, its node, the leaf nodes of its
// cores. On the M4 this is the table run R120 checked.
//
#define PPTT_CHIP  "N1 ^-1 #0, C10 1 0 >-1, C10 0 0 >-1, "
STATIC CONST PPTT_CASE  mPpttOfM4 = {
  &gM4,
  PPTT_CHIP
  "C11 2 400000 >-1, N0 ^0 #0 3, NA ^4 #0 1 2, NA ^4 #1 1 2, NA ^4 #2 1 2, NA ^4 #3 1 2, NA ^4 #4 1 2, NA ^4 #5 1 2, "
  "C11 2 1000000 >-1, N0 ^0 #0 11, NA ^12 #6 1 2, NA ^12 #7 1 2, NA ^12 #8 1 2, NA ^12 #9 1 2, "
};
STATIC CONST PPTT_CASE  mPpttOfM1Ultra = {
  &gM1Ultra,
  PPTT_CHIP
  "C11 2 400000 >-1, N0 ^0 #0 3, NA ^4 #0 1 2, NA ^4 #1 1 2, "
  "C11 2 C00000 >-1, N0 ^0 #0 7, NA ^8 #2 1 2, NA ^8 #3 1 2, NA ^8 #4 1 2, NA ^8 #5 1 2, "
  "C11 2 C00000 >-1, N0 ^0 #0 13, NA ^14 #6 1 2, NA ^14 #7 1 2, NA ^14 #8 1 2, NA ^14 #9 1 2, "
  "C11 2 400000 >-1, N0 ^0 #0 19, NA ^20 #10 1 2, NA ^20 #11 1 2, "
  "C11 2 C00000 >-1, N0 ^0 #0 23, NA ^24 #12 1 2, NA ^24 #13 1 2, NA ^24 #14 1 2, NA ^24 #15 1 2, "
  "C11 2 C00000 >-1, N0 ^0 #0 29, NA ^30 #16 1 2, NA ^30 #17 1 2, NA ^30 #18 1 2, NA ^30 #19 1 2, "
};
//
// The M5 Ultra: the private caches of the P cores, of three levels, after those
// of the M cores: level 1 instruction and data, whose next level is the private
// level 2; the clusters' shared caches are level 2 for the M cores, level 3 for
// the P cores
//
STATIC CONST PPTT_CASE  mPpttOfM5Ultra = {
  &gM5Ultra,
  PPTT_CHIP
  "C10 1 0 >5, C10 0 0 >5, C10 2 0 >-1, "
  "C11 2 800000 >-1, N0 ^0 #0 6, NA ^7 #0 1 2, NA ^7 #1 1 2, NA ^7 #2 1 2, NA ^7 #3 1 2, NA ^7 #4 1 2, NA ^7 #5 1 2, "
  "C11 2 800000 >-1, N0 ^0 #0 14, NA ^15 #6 1 2, NA ^15 #7 1 2, NA ^15 #8 1 2, NA ^15 #9 1 2, NA ^15 #10 1 2, NA ^15 #11 1 2, "
  "C11 2 1000000 >-1, N0 ^0 #0 22, NA ^23 #12 3 4, NA ^23 #13 3 4, NA ^23 #14 3 4, NA ^23 #15 3 4, NA ^23 #16 3 4, NA ^23 #17 3 4, "
  "C11 2 800000 >-1, N0 ^0 #0 30, NA ^31 #18 1 2, NA ^31 #19 1 2, NA ^31 #20 1 2, NA ^31 #21 1 2, NA ^31 #22 1 2, NA ^31 #23 1 2, "
  "C11 2 800000 >-1, N0 ^0 #0 38, NA ^39 #24 1 2, NA ^39 #25 1 2, NA ^39 #26 1 2, NA ^39 #27 1 2, NA ^39 #28 1 2, NA ^39 #29 1 2, "
  "C11 2 1000000 >-1, N0 ^0 #0 46, NA ^47 #30 3 4, NA ^47 #31 3 4, NA ^47 #32 3 4, NA ^47 #33 3 4, NA ^47 #34 3 4, NA ^47 #35 3 4, "
};
STATIC CONST PPTT_CASE  mPpttOfOther = {
  &gOther,
  PPTT_CHIP
  "C10 2 0 >-1, N0 ^0 #0 3, NA ^4 #0 1 2, NA ^4 #1 1 2, "
  "C10 2 0 >-1, N0 ^0 #0 7, NA ^8 #2 1 2, NA ^8 #3 1 2, NA ^8 #4 1 2, "
  "C10 2 0 >-1, N0 ^0 #0 12, NA ^13 #5 1 2, NA ^13 #6 1 2, NA ^13 #7 1 2, "
};

STATIC CONST PKG_LENGTH_CASE  mPkgLengths[] = {
  { 0,       "\x01",             1 },
  { 63,      "\x41\x04",         2 },   // 65
  { 4094,    "\x81\x00\x01",     3 },   // 4097
  { 1048573, "\xc1\x00\x00\x01", 4 },   // 0x100001
};

STATIC CONST UINT32      mCores23[]  = { 2, 3 };
STATIC CONST UINT32      mCores012[] = { 0, 1, 2 };
STATIC CONST CORES_CASE  mCores23Case   = { ARRAY_SIZE (mCores23), mCores23, mCores23Aml, sizeof (mCores23Aml) };
STATIC CONST CORES_CASE  mCores012Case  = { ARRAY_SIZE (mCores012), mCores012, mCores012Aml, sizeof (mCores012Aml) };
STATIC CONST CORES_CASE  mCores0To35Case = { 36, NULL, mCores0To35Aml, sizeof (mCores0To35Aml) };

int
main (
  int   argc,
  char  *argv[]
  )
{
  UNIT_TEST_FRAMEWORK_HANDLE  Framework;
  UNIT_TEST_SUITE_HANDLE      Madt;
  UNIT_TEST_SUITE_HANDLE      Pptt;
  UNIT_TEST_SUITE_HANDLE      Aml;
  UNIT_TEST_SUITE_HANDLE      Dsdt;
  EFI_STATUS                  Status;
  UINTN                       Index;
  CHAR8                       Description[128];

  Status = InitUnitTestFramework (&Framework, UNIT_TEST_NAME, gEfiCallerBaseName, UNIT_TEST_VERSION);
  if (EFI_ERROR (Status)) {
    return 1;
  }

  CreateUnitTestSuite (&Madt, Framework, "MADT and DBG2", "AcpiTables.Madt", NULL, NULL);
  AddTestCase (Madt, "M4 MacBook Pro: MADT and DBG2 of 816ea14, the DSDT of the cores as iasl makes it", "StaticTables", StaticTables, NULL, NULL, NULL);
  AddTestCase (Madt, "M4 MacBook Pro on one core: core 6, Redistributors for 0 to 6", "MadtOfCores", MadtOfCores, NULL, NULL, (VOID *)&mMadtOfM4OneCore);
  AddTestCase (Madt, "Eight cores started on core 2: the boot core first, the numbers below it last", "MadtOfCores", MadtOfCores, NULL, NULL, (VOID *)&mMadtOfOther);
  AddTestCase (Madt, "M1 Ultra: twenty cores on two dies", "MadtOfCores", MadtOfCores, NULL, NULL, (VOID *)&mMadtOfM1Ultra);
  AddTestCase (Madt, "M5 Ultra: 36 cores on two dies, M cores and P cores", "MadtOfCores", MadtOfCores, NULL, NULL, (VOID *)&mMadtOfM5Ultra);
  AddTestCase (Madt, "A core of an unknown class: efficiency class 0 for all", "MadtUnknownClass", MadtUnknownClass, NULL, NULL, NULL);

  CreateUnitTestSuite (&Pptt, Framework, "PPTT", "AcpiTables.Pptt", NULL, NULL);
  AddTestCase (Pptt, "M4 MacBook Pro: six E cores, four P cores", "PpttOfCores", PpttOfCores, NULL, NULL, (VOID *)&mPpttOfM4);
  AddTestCase (Pptt, "M1 Ultra: six clusters on two dies", "PpttOfCores", PpttOfCores, NULL, NULL, (VOID *)&mPpttOfM1Ultra);
  AddTestCase (Pptt, "M5 Ultra: P cores with a private level 2 and a shared level 3", "PpttOfCores", PpttOfCores, NULL, NULL, (VOID *)&mPpttOfM5Ultra);
  AddTestCase (Pptt, "No l2-cache-size: level 2 caches without a size", "PpttOfCores", PpttOfCores, NULL, NULL, (VOID *)&mPpttOfOther);

  CreateUnitTestSuite (&Aml, Framework, "AML", "AcpiTables.Aml", NULL, NULL);
  for (Index = 0; Index < ARRAY_SIZE (mPkgLengths); Index++) {
    AsciiSPrint (Description, sizeof (Description), "Content of %u bytes, %u bytes of length before it", mPkgLengths[Index].ContentSize, mPkgLengths[Index].ExpectedSize);
    AddTestCase (Aml, Description, "PkgLength", PkgLength, NULL, NULL, (VOID *)&mPkgLengths[Index]);
  }

  CreateUnitTestSuite (&Dsdt, Framework, "DSDT", "AcpiTables.Dsdt", NULL, NULL);
  AddTestCase (Dsdt, "Cores 2 and 3, as iasl makes them", "DsdtOfCores", DsdtOfCores, NULL, NULL, (VOID *)&mCores23Case);
  AddTestCase (Dsdt, "Cores 0, 1 and 2, as iasl makes them", "DsdtOfCores", DsdtOfCores, NULL, NULL, (VOID *)&mCores012Case);
  AddTestCase (Dsdt, "Cores 0 to 35, as iasl makes them", "DsdtOfCores", DsdtOfCores, NULL, NULL, (VOID *)&mCores0To35Case);
  AddTestCase (Dsdt, "Every kind of property, as iasl makes it", "PropertyKinds", PropertyKinds, NULL, NULL, NULL);
  AddTestCase (Dsdt, "M4 MacBook Pro: the nodes of the disk controller, MTP and SMC", "NodesOfM4", NodesOfM4, NULL, NULL, NULL);
  AddTestCase (Dsdt, "Without nvme-secure-bar: the NVMe window is entry 3", "AnsWithoutSecureBar", AnsWithoutSecureBar, NULL, NULL, NULL);
  AddTestCase (Dsdt, "SMC with several strings, 300 words, 5 bytes", "SmcValueShapes", SmcValueShapes, NULL, NULL, NULL);
  AddTestCase (Dsdt, "The name of uart0 cleared: no DBG2, the DSDT byte for byte", "UartNameCleared", UartNameCleared, NULL, NULL, NULL);

  Status = RunAllTestSuites (Framework);
  FreeUnitTestFramework (Framework);
  return EFI_ERROR (Status) ? 1 : 0;
}
