/** @file
  Builds the Processor Properties Topology Table (PPTT). See AcpiTableBuilder.h.

  The nodes and caches follow the design: docs/design/firmware.md, PPTT. How
  Windows reads them: SiliconNT docs/findings/0238.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "AcpiTableBuilder.h"

#include <Library/BaseMemoryLib.h>

//
// The cluster of a core: Aff1 of its MPIDR, which holds the number of the die
// as well as the number of the cluster on the die.
//
#define CLUSTER_OF(Cpu)  (((Cpu)->Mpidr >> 8) & 0xFF)

#define NODE_SIZE(ResourceCount)  (sizeof (EFI_ACPI_6_4_PPTT_STRUCTURE_PROCESSOR) + (ResourceCount) * sizeof (UINT32))
#define CACHE_SIZE                sizeof (EFI_ACPI_6_4_PPTT_STRUCTURE_CACHE)

//
// CLIDR_EL1, Ctype<n>, bits [3(n-1)+2:3(n-1)]: the type of the cache of level n,
// for n from 1 to 7. Above the first level with no cache there is none (Arm DDI
// 0487 M.d, D24.2.32).
//
#define CTYPE(Clidr, Level)  (((Clidr) >> (3 * ((Level) - 1))) & 0x7)
#define CTYPE_INSTRUCTION    1
#define CTYPE_DATA           2
#define CTYPE_SEPARATE       3
#define CLIDR_LEVELS         7

//
// Where the structures are: the chip; the private caches of each CLIDR_EL1 the
// cores have, in the order of the first core with it, each level after the one
// below it; then each cluster: its cache, its node, the leaf nodes of its cores.
// Each node comes after its parent. On the M4 this is the table run R120 checked
// (SiliconNT docs/findings/0240).
//
#define PRIVATE_CACHES_START  (sizeof (EFI_ACPI_6_4_PROCESSOR_PROPERTIES_TOPOLOGY_TABLE_HEADER) + NODE_SIZE (0))

/**
  The levels of cache CLIDR_EL1 reports.
**/
STATIC
UINT32
CacheLevels (
  IN UINT32  Clidr
  )
{
  UINT32  Level;

  for (Level = 1; Level <= CLIDR_LEVELS && CTYPE (Clidr, Level) != 0; Level++) {
  }

  return Level - 1;
}

/**
  How many caches level Level has: two if instruction and data are separate.
**/
STATIC
UINT32
CachesOfLevel (
  IN UINT32  Clidr,
  IN UINT32  Level
  )
{
  return (CTYPE (Clidr, Level) == CTYPE_SEPARATE) ? 2 : 1;
}

/**
  The bytes of the private caches of a core with this CLIDR_EL1: every level but
  the last, which its cluster shares.
**/
STATIC
UINTN
PrivateCachesSize (
  IN UINT32  Clidr
  )
{
  UINTN   Size = 0;
  UINT32  Level;

  for (Level = 1; Level < CacheLevels (Clidr); Level++) {
    Size += CachesOfLevel (Clidr, Level) * CACHE_SIZE;
  }

  return Size;
}

/**
  The private resources of the leaf node of a core with this CLIDR_EL1: the
  caches of level 1, unless level 1 is the shared one.
**/
STATIC
UINT32
LeafResourceCount (
  IN UINT32  Clidr
  )
{
  return (CacheLevels (Clidr) > 1) ? CachesOfLevel (Clidr, 1) : 0;
}

/**
  Whether Cpus[Index] is the first core of its cluster in Cpus.
**/
STATIC
BOOLEAN
FirstOfCluster (
  IN CONST APPLE_CPU  *Cpus,
  IN UINTN            Index
  )
{
  UINTN  Other;

  for (Other = 0; Other < Index; Other++) {
    if (CLUSTER_OF (&Cpus[Other]) == CLUSTER_OF (&Cpus[Index])) {
      return FALSE;
    }
  }

  return TRUE;
}

/**
  Whether Cpus[Index] is the first core with its CLIDR_EL1 in Cpus.
**/
STATIC
BOOLEAN
FirstOfClidr (
  IN CONST APPLE_CPU  *Cpus,
  IN UINTN            Index
  )
{
  UINTN  Other;

  for (Other = 0; Other < Index; Other++) {
    if (Cpus[Other].Clidr == Cpus[Index].Clidr) {
      return FALSE;
    }
  }

  return TRUE;
}

/**
  The offset of the private caches of Cpus[Index] in the table: those of its
  CLIDR_EL1, which all cores with it share.
**/
STATIC
UINT32
PrivateCachesOf (
  IN CONST APPLE_CPU  *Cpus,
  IN UINTN            Index
  )
{
  UINTN  Offset = PRIVATE_CACHES_START;
  UINTN  Other;

  for (Other = 0; Cpus[Other].Clidr != Cpus[Index].Clidr; Other++) {
    if (FirstOfClidr (Cpus, Other)) {
      Offset += PrivateCachesSize (Cpus[Other].Clidr);
    }
  }

  return (UINT32)Offset;
}

UINTN
PpttSize (
  IN CONST APPLE_CPU  *Cpus,
  IN UINTN            CpuCount
  )
{
  UINTN  Size;
  UINTN  Index;

  Size = PRIVATE_CACHES_START;
  for (Index = 0; Index < CpuCount; Index++) {
    if (FirstOfClidr (Cpus, Index)) {
      Size += PrivateCachesSize (Cpus[Index].Clidr);
    }

    if (FirstOfCluster (Cpus, Index)) {
      Size += CACHE_SIZE + NODE_SIZE (1);
    }

    Size += NODE_SIZE (LeafResourceCount (Cpus[Index].Clidr));
  }

  return Size;
}

/**
  Append a processor node at *Used of Table, with ResourceCount private
  resources at Resources.

  @return The offset of the node in Table.
**/
STATIC
UINT32
AddNode (
  IN OUT UINT8                                        *Table,
  IN OUT UINT32                                       *Used,
  IN     EFI_ACPI_6_4_PPTT_STRUCTURE_PROCESSOR_FLAGS  Flags,
  IN     UINT32                                       Parent,
  IN     UINT32                                       AcpiProcessorId,
  IN     CONST UINT32                                 *Resources,
  IN     UINT32                                       ResourceCount
  )
{
  EFI_ACPI_6_4_PPTT_STRUCTURE_PROCESSOR  *Node;
  UINT32                                 Offset;

  Offset                         = *Used;
  Node                           = (VOID *)(Table + Offset);
  Node->Type                     = EFI_ACPI_6_4_PPTT_TYPE_PROCESSOR;
  Node->Length                   = (UINT8)NODE_SIZE (ResourceCount);
  Node->Flags                    = Flags;
  Node->Parent                   = Parent;
  Node->AcpiProcessorId          = AcpiProcessorId;
  Node->NumberOfPrivateResources = ResourceCount;
  CopyMem (Node + 1, Resources, ResourceCount * sizeof (UINT32));
  *Used += Node->Length;
  return Offset;
}

/**
  Append a cache at *Used of Table: its type, the cache of the next level, which
  is 0 for the last of a chain, and its size if Size is not 0. A chain does not
  go from one node to another: the shared cache hangs from the node of the cores
  that share it, not from the cache below it (ACPI 6.6, 5.2.31.2).
**/
STATIC
VOID
AddCache (
  IN OUT UINT8   *Table,
  IN OUT UINT32  *Used,
  IN     UINT8   CacheType,
  IN     UINT32  NextLevel,
  IN     UINT32  Size
  )
{
  EFI_ACPI_6_4_PPTT_STRUCTURE_CACHE  *Cache;

  Cache                       = (VOID *)(Table + *Used);
  Cache->Type                 = EFI_ACPI_6_4_PPTT_TYPE_CACHE;
  Cache->Length               = CACHE_SIZE;
  Cache->Flags.CacheTypeValid = EFI_ACPI_6_4_PPTT_CACHE_TYPE_VALID;
  Cache->NextLevelOfCache     = NextLevel;
  Cache->Attributes.CacheType = CacheType;
  if (Size != 0) {
    Cache->Flags.SizePropertyValid = EFI_ACPI_6_4_PPTT_CACHE_SIZE_VALID;
    Cache->Size                    = Size;
  }

  *Used += CACHE_SIZE;
}

/**
  Append the private caches of a core with this CLIDR_EL1, level 1 first. Each
  cache's next level is the cache of the level above on its side, instruction or
  data, and 0 for the last private level.
**/
STATIC
VOID
AddPrivateCaches (
  IN OUT UINT8   *Table,
  IN OUT UINT32  *Used,
  IN     UINT32  Clidr
  )
{
  UINT32  Levels = CacheLevels (Clidr);
  UINT32  Level;
  UINT32  Next;
  UINT32  Side;

  for (Level = 1; Level < Levels; Level++) {
    Next = 0;
    if (Level + 1 < Levels) {
      Next = *Used + CachesOfLevel (Clidr, Level) * CACHE_SIZE;
    }

    switch (CTYPE (Clidr, Level)) {
      case CTYPE_SEPARATE:
        for (Side = 0; Side < 2; Side++) {
          AddCache (
            Table,
            Used,
            (Side == 0) ? EFI_ACPI_6_4_CACHE_ATTRIBUTES_CACHE_TYPE_INSTRUCTION : EFI_ACPI_6_4_CACHE_ATTRIBUTES_CACHE_TYPE_DATA,
            (Next != 0 && CachesOfLevel (Clidr, Level + 1) == 2) ? Next + Side * CACHE_SIZE : Next,
            0
            );
        }

        break;
      case CTYPE_INSTRUCTION:
        AddCache (Table, Used, EFI_ACPI_6_4_CACHE_ATTRIBUTES_CACHE_TYPE_INSTRUCTION, Next, 0);
        break;
      case CTYPE_DATA:
        AddCache (Table, Used, EFI_ACPI_6_4_CACHE_ATTRIBUTES_CACHE_TYPE_DATA, Next, 0);
        break;
      default:
        AddCache (Table, Used, EFI_ACPI_6_4_CACHE_ATTRIBUTES_CACHE_TYPE_UNIFIED, Next, 0);
        break;
    }
  }
}

VOID
PpttBuild (
  IN  UINT32           OemRevision,
  IN  UINT32           CreatorRevision,
  IN  CONST APPLE_CPU  *Cpus,
  IN  UINTN            CpuCount,
  OUT VOID             *Table
  )
{
  CONST EFI_ACPI_6_4_PPTT_STRUCTURE_PROCESSOR_FLAGS  Package = { .PhysicalPackage = EFI_ACPI_6_4_PPTT_PACKAGE_PHYSICAL };
  CONST EFI_ACPI_6_4_PPTT_STRUCTURE_PROCESSOR_FLAGS  Cluster = { 0 };
  CONST EFI_ACPI_6_4_PPTT_STRUCTURE_PROCESSOR_FLAGS  Core    = {
    .AcpiProcessorIdValid = EFI_ACPI_6_4_PPTT_PROCESSOR_ID_VALID,
    .NodeIsALeaf          = EFI_ACPI_6_4_PPTT_NODE_IS_LEAF
  };
  UINTN                                              Size;
  UINT32                                             Used;
  UINT32                                             Chip;
  UINT32                                             Shared;
  UINT32                                             ClusterNode;
  UINT32                                             Level1[2];
  UINTN                                              Index;
  UINTN                                              Member;

  Size = PpttSize (Cpus, CpuCount);
  ZeroMem (Table, Size);
  FillHeader (
    Table,
    EFI_ACPI_6_4_PROCESSOR_PROPERTIES_TOPOLOGY_TABLE_STRUCTURE_SIGNATURE,
    Size,
    EFI_ACPI_6_4_PROCESSOR_PROPERTIES_TOPOLOGY_TABLE_REVISION,
    gAcpiOemId,
    OemRevision,
    CreatorRevision
    );
  Used = sizeof (EFI_ACPI_6_4_PROCESSOR_PROPERTIES_TOPOLOGY_TABLE_HEADER);

  Chip = AddNode (Table, &Used, Package, 0, 0, NULL, 0);
  for (Index = 0; Index < CpuCount; Index++) {
    if (FirstOfClidr (Cpus, Index)) {
      AddPrivateCaches (Table, &Used, Cpus[Index].Clidr);
    }
  }

  for (Index = 0; Index < CpuCount; Index++) {
    if (!FirstOfCluster (Cpus, Index)) {
      continue;
    }

    Shared = Used;
    AddCache (Table, &Used, EFI_ACPI_6_4_CACHE_ATTRIBUTES_CACHE_TYPE_UNIFIED, 0, Cpus[Index].L2CacheSize);
    ClusterNode = AddNode (Table, &Used, Cluster, Chip, 0, &Shared, 1);
    for (Member = Index; Member < CpuCount; Member++) {
      if (CLUSTER_OF (&Cpus[Member]) == CLUSTER_OF (&Cpus[Index])) {
        Level1[0] = PrivateCachesOf (Cpus, Member);
        Level1[1] = Level1[0] + CACHE_SIZE;
        AddNode (Table, &Used, Core, ClusterNode, Cpus[Member].Number, Level1, LeafResourceCount (Cpus[Member].Clidr));
      }
    }
  }
}
