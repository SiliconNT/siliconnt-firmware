/** @file
  Builds the ACPI tables whose contents depend on the machine: MADT, PPTT, DBG2
  and DSDT.

  Nothing here calls a firmware service: each function turns its arguments into
  the bytes of one table, in a buffer of the caller. Test/AcpiTablesHostTest
  compiles this code for the host.

  Every function takes the two header fields that are not the same on every
  machine and build: the OEM revision, which is the number of the chip, and the
  creator revision. The checksum of a table is left 0: the ACPI table protocol
  fills it in when the table is installed.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef ACPI_TABLE_BUILDER_H_
#define ACPI_TABLE_BUILDER_H_

#include <Base.h>
#include <IndustryStandard/Acpi64.h>
#include <Library/AppleDTLib.h>

// The OEM ID of the tables, except the DSDT
extern CONST UINT8  gAcpiOemId[6];

/**
  The header of a table of Length bytes, with the OEM table ID and the creator ID
  all tables have.
**/
VOID
FillHeader (
  OUT EFI_ACPI_DESCRIPTION_HEADER  *Header,
  IN  UINT32                       Signature,
  IN  UINTN                        Length,
  IN  UINT8                        Revision,
  IN  CONST UINT8                  *OemId,
  IN  UINT32                       OemRevision,
  IN  UINT32                       CreatorRevision
  );

/**
  Multiple APIC Description Table: one GICC structure per core, the Distributor,
  one Redistributor discovery range, which reaches from RedistributorsBase to the
  Redistributor of the core with the highest number (EmulatedGic.h).

  The cores are listed in the order of their numbers, starting with the boot core
  and wrapping around: ACPI wants the boot core first. The ACPI processor UID of a
  core is its number.

  The efficiency class is 0 for E cores, 1 for M cores and 2 for P cores. If any
  core is of a class the firmware does not know, all cores get 0: there is no
  telling where that class belongs, and with one value for all Windows treats
  the cores as of one kind.

  @retval RETURN_SUCCESS            Table holds MadtSize (CpuCount) bytes.
  @retval RETURN_INVALID_PARAMETER  There are no cores, or not exactly one of them
                                    is the boot core.
**/
UINTN
MadtSize (
  IN UINTN  CpuCount
  );

RETURN_STATUS
MadtBuild (
  IN  UINT32                     OemRevision,
  IN  UINT32                     CreatorRevision,
  IN  CONST APPLE_CPU            *Cpus,
  IN  UINTN                      CpuCount,
  IN  UINT64                     DistributorBase,
  IN  UINT64                     RedistributorsBase,
  OUT VOID                       *Table
  );

/**
  Processor Properties Topology Table, revision 3 (Pptt.c): a node for the chip,
  which is the one physical package; under it a node for each cluster, with the
  cache the cluster shares; under each cluster a leaf node for each of its cores.

  The cores of a cluster are those whose MPIDRs have the same Aff1. Aff1 holds the
  number of the die as well, so the clusters of different dies differ; there is no
  node for a die. The ACPI processor ID of a leaf node is the number of the core,
  as in the MADT.

  The levels of cache of a core are those its CLIDR_EL1 reports. The last level is
  the one its cluster shares: a unified cache on the cluster node, with the
  L2CacheSize of the first core of the cluster when that is not 0. The levels
  below are the core's own: a chain from the leaf node, level 1 first, each cache
  instruction, data or unified as CLIDR_EL1 says, the last private level's next
  level 0. Cores with the same CLIDR_EL1 share one set of private caches. A cache
  gives only its type, and the shared one its size; Windows reads the rest from
  CCSIDR_EL1.

  Cpus are the cores MadtBuild () takes.
**/
UINTN
PpttSize (
  IN CONST APPLE_CPU  *Cpus,
  IN UINTN            CpuCount
  );

VOID
PpttBuild (
  IN  UINT32           OemRevision,
  IN  UINT32           CreatorRevision,
  IN  CONST APPLE_CPU  *Cpus,
  IN  UINTN            CpuCount,
  OUT VOID             *Table
  );

/**
  Whether the firmware installs a DBG2: only when there is a serial port, at
  UartBase. UartBase is 0 when the device tree has no /arm-io/uart0, as when m1n1
  runs the guest without a host. Then there is no port for the Windows kernel
  debugger; without a DBG2, Windows' loader finds no debug device, loads kd.dll
  instead and touches no device (SiliconNT docs/findings/0068).
**/
BOOLEAN
Dbg2Wanted (
  IN UINT64  UartBase
  );

/**
  Debug Port Table 2: the serial port at UartBase, the one the EL2 layer emulates,
  for the Windows kernel debugger.
**/
UINTN
Dbg2Size (
  VOID
  );

VOID
Dbg2Build (
  IN  UINT32                     OemRevision,
  IN  UINT32                     CreatorRevision,
  IN  UINT64                     UartBase,
  OUT VOID                       *Table
  );

/**
  A property of a device: Package (2) { Key, value } in its _DSD. Which fields hold
  the value depends on Kind:
    DsdtInteger  Integer.
    DsdtString   Strings is the string.
    DsdtPackage  A package of StringCount strings, then WordCount integers, then
                 ByteCount integers. The strings are at Strings one after the
                 other, each ended by a zero; the first integers at Words, 32 bits
                 each, little-endian, not necessarily aligned; the others at Bytes,
                 8 bits each.
  The strings, Key too, are of the characters 0x01-0x7F.
**/
typedef enum {
  DsdtInteger,
  DsdtString,
  DsdtPackage
} DSDT_VALUE_KIND;

typedef struct {
  CONST CHAR8        *Key;
  DSDT_VALUE_KIND    Kind;
  UINT32             Integer;
  CONST CHAR8        *Strings;
  UINTN              StringCount;
  CONST UINT8        *Words;
  UINTN              WordCount;
  CONST UINT8        *Bytes;
  UINTN              ByteCount;
} DSDT_PROPERTY;

// The most elements of a package, and so the most properties of a device
#define DSDT_MAX_ELEMENTS  255

/**
  A device the DSDT describes: Name, four characters; its hardware ID; _UID 0; _CCA
  0, its DMA is not coherent; its register ranges and after them its GIC interrupt
  numbers (GSIVs) in _CRS, in this order; its properties in _DSD, in this order.
  DependsOn, when not NULL, is the Name of another device of the DSDT: _DEP names
  it, and the operating system starts that device first.
**/
typedef struct {
  CONST CHAR8               *Name;
  CONST CHAR8               *Hid;
  CONST APPLE_MMIO_RANGE    *Memory;
  UINTN                     MemoryCount;
  CONST UINT32              *Gsiv;
  UINTN                     GsivCount;
  CONST DSDT_PROPERTY       *Properties;
  UINTN                     PropertyCount;
  CONST CHAR8               *DependsOn;
} DSDT_DEVICE;

/**
  Differentiated System Description Table: a processor device for each core, in
  the order of Cpus, then the devices, in the order of Devices. The _UID of a
  processor device is the number of the core; its name is "C" and the number in
  three hexadecimal digits, as Project Mu's DynamicTablesPkg names them: core 0
  is C000.
**/
UINTN
DsdtSize (
  IN CONST APPLE_CPU    *Cpus,
  IN UINTN              CpuCount,
  IN CONST DSDT_DEVICE  *CONST *Devices,
  IN UINTN              DeviceCount
  );

VOID
DsdtBuild (
  IN  UINT32             OemRevision,
  IN  UINT32             CreatorRevision,
  IN  CONST APPLE_CPU    *Cpus,
  IN  UINTN              CpuCount,
  IN  CONST DSDT_DEVICE  *CONST *Devices,
  IN  UINTN              DeviceCount,
  OUT VOID               *Table
  );

#endif // ACPI_TABLE_BUILDER_H_
