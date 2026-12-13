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

UINTN
PpttSize (
  IN CONST APPLE_CPU  *Cpus,
  IN UINTN            CpuCount
  )
{
  UINTN  Size;
  UINTN  Index;

  Size = sizeof (EFI_ACPI_6_4_PROCESSOR_PROPERTIES_TOPOLOGY_TABLE_HEADER) + NODE_SIZE (0) + 2 * CACHE_SIZE;
  for (Index = 0; Index < CpuCount; Index++) {
    if (FirstOfCluster (Cpus, Index)) {
      Size += CACHE_SIZE + NODE_SIZE (1);
    }

    Size += NODE_SIZE (2);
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
  Append a cache at *Used of Table: only its type, and its size if Size is not
  0. It is the last level of its chain: a shared cache hangs from the node of
  the cores that share it, not from the cache below it (ACPI 6.6, 5.2.31.2).

  @return The offset of the cache in Table.
**/
STATIC
UINT32
AddCache (
  IN OUT UINT8   *Table,
  IN OUT UINT32  *Used,
  IN     UINT8   CacheType,
  IN     UINT32  Size
  )
{
  EFI_ACPI_6_4_PPTT_STRUCTURE_CACHE  *Cache;
  UINT32                             Offset;

  Offset                        = *Used;
  Cache                         = (VOID *)(Table + Offset);
  Cache->Type                   = EFI_ACPI_6_4_PPTT_TYPE_CACHE;
  Cache->Length                 = CACHE_SIZE;
  Cache->Flags.CacheTypeValid   = EFI_ACPI_6_4_PPTT_CACHE_TYPE_VALID;
  Cache->Attributes.CacheType   = CacheType;
  if (Size != 0) {
    Cache->Flags.SizePropertyValid = EFI_ACPI_6_4_PPTT_CACHE_SIZE_VALID;
    Cache->Size                    = Size;
  }

  *Used += CACHE_SIZE;
  return Offset;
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
  UINT32                                             Level1[2];
  UINT32                                             Level2;
  UINT32                                             ClusterNode;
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

  //
  // The chip, then the level 1 caches all cores have, then each cluster: its
  // level 2 cache, its node, the nodes of its cores. Each node comes after its
  // parent.
  //
  Chip      = AddNode (Table, &Used, Package, 0, 0, NULL, 0);
  Level1[0] = AddCache (Table, &Used, EFI_ACPI_6_4_CACHE_ATTRIBUTES_CACHE_TYPE_INSTRUCTION, 0);
  Level1[1] = AddCache (Table, &Used, EFI_ACPI_6_4_CACHE_ATTRIBUTES_CACHE_TYPE_DATA, 0);

  for (Index = 0; Index < CpuCount; Index++) {
    if (!FirstOfCluster (Cpus, Index)) {
      continue;
    }

    Level2      = AddCache (Table, &Used, EFI_ACPI_6_4_CACHE_ATTRIBUTES_CACHE_TYPE_UNIFIED, Cpus[Index].L2CacheSize);
    ClusterNode = AddNode (Table, &Used, Cluster, Chip, 0, &Level2, 1);
    for (Member = Index; Member < CpuCount; Member++) {
      if (CLUSTER_OF (&Cpus[Member]) == CLUSTER_OF (&Cpus[Index])) {
        AddNode (Table, &Used, Core, ClusterNode, Cpus[Member].Number, Level1, ARRAY_SIZE (Level1));
      }
    }
  }
}
