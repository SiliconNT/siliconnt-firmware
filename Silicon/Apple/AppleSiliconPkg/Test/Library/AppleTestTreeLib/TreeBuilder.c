/** @file
  Builds Apple device trees in memory (AppleTestTreeLib.h). A node is two
  counts, then its properties (32-byte name, 32-bit length, value padded to 4
  bytes), then its children.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/AppleTestTreeLib.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/PrintLib.h>

UINT8  gTestGuestMemory[2 * EFI_PAGE_SIZE] __attribute__ ((aligned (EFI_PAGE_SIZE)));

STATIC UINT8             mTree[131072];
STATIC UINTN             mUsed;
STATIC struct boot_args  mBootArgs;
STATIC APPLE_BOOT_INFO   mInfo;

STATIC
VOID
Node (
  IN UINT32  Properties,
  IN UINT32  Children
  )
{
  CopyMem (mTree + mUsed, &Properties, 4);
  CopyMem (mTree + mUsed + 4, &Children, 4);
  mUsed += 8;
}

STATIC
VOID
Prop (
  IN CONST CHAR8  *Key,
  IN CONST VOID   *Value,
  IN UINT32       Length
  )
{
  ZeroMem (mTree + mUsed, DT_KEY_LEN + 4 + ALIGN_VALUE (Length, 4));
  CopyMem (mTree + mUsed, Key, AsciiStrLen (Key));
  CopyMem (mTree + mUsed + DT_KEY_LEN, &Length, 4);
  CopyMem (mTree + mUsed + DT_KEY_LEN + 4, Value, Length);
  mUsed += DT_KEY_LEN + 4 + ALIGN_VALUE (Length, 4);
}

STATIC
VOID
Text (
  IN CONST CHAR8  *Key,
  IN CONST CHAR8  *Value
  )
{
  Prop (Key, Value, (UINT32)AsciiStrSize (Value));
}

STATIC
VOID
Number (
  IN CONST CHAR8  *Key,
  IN UINT32       Value
  )
{
  Prop (Key, &Value, sizeof (Value));
}

STATIC
CONST TEST_EDIT *
FindEdit (
  IN CONST TEST_MACHINE  *Machine,
  IN CONST CHAR8         *NodeName,
  IN CONST CHAR8         *Key
  )
{
  UINTN  Index;

  for (Index = 0; Index < Machine->EditCount; Index++) {
    if ((AsciiStrCmp (Machine->Edits[Index].Node, NodeName) == 0) && (AsciiStrCmp (Machine->Edits[Index].Key, Key) == 0)) {
      return &Machine->Edits[Index];
    }
  }

  return NULL;
}

/**
  The properties of a node after the edits: how many, or (Emit) into the tree.
**/
STATIC
UINT32
EditedProperties (
  IN CONST TEST_MACHINE   *Machine,
  IN CONST CHAR8          *NodeName,
  IN CONST TEST_PROPERTY  *Properties,
  IN UINTN                Count,
  IN BOOLEAN              Emit
  )
{
  UINT32           Total;
  UINTN            Index;
  UINTN            Other;
  CONST TEST_EDIT  *Edit;

  Total = 0;
  for (Index = 0; Index < Count; Index++) {
    Edit = FindEdit (Machine, NodeName, Properties[Index].Key);
    if ((Edit == NULL) || (Edit->Value != NULL)) {
      Total++;
      if (Emit) {
        Prop (
          Properties[Index].Key,
          (Edit != NULL) ? Edit->Value : Properties[Index].Value,
          (Edit != NULL) ? Edit->Length : Properties[Index].Length
          );
      }
    }
  }

  for (Index = 0; Index < Machine->EditCount; Index++) {
    Edit = &Machine->Edits[Index];
    for (Other = 0; Other < Count && AsciiStrCmp (Properties[Other].Key, Edit->Key) != 0; Other++) {
    }

    if ((AsciiStrCmp (Edit->Node, NodeName) == 0) && (AsciiStrCmp (Edit->Key, "name") != 0) && (Edit->Value != NULL) && (Other == Count)) {
      Total++;
      if (Emit) {
        Prop (Edit->Key, Edit->Value, Edit->Length);
      }
    }
  }

  return Total;
}

/**
  Where the node at Index of Nodes and all below it ends.
**/
STATIC
UINTN
EndOfNode (
  IN CONST TEST_NODE  *Nodes,
  IN UINTN            Count,
  IN UINTN            Index
  )
{
  UINTN  End;

  End = Index + 1;
  while (End < Count && Nodes[End].Depth > Nodes[Index].Depth) {
    End++;
  }

  return End;
}

/**
  The children of the same parent in [First, End).
**/
STATIC
UINT32
NodeCount (
  IN CONST TEST_NODE  *Nodes,
  IN UINTN            First,
  IN UINTN            End
  )
{
  UINT32  Total;

  Total = 0;
  for ( ; First < End; First = EndOfNode (Nodes, End, First)) {
    Total++;
  }

  return Total;
}

/**
  The nodes of [First, End) and all below them; "name" first, as an edit may
  have it.
**/
STATIC
VOID
BuildNodes (
  IN CONST TEST_MACHINE  *Machine,
  IN CONST TEST_NODE     *Nodes,
  IN UINTN               First,
  IN UINTN               End
  )
{
  CONST TEST_EDIT  *Name;
  UINTN            Next;

  for ( ; First < End; First = Next) {
    Next = EndOfNode (Nodes, End, First);
    Name = FindEdit (Machine, Nodes[First].Name, "name");
    Node (
      1 + EditedProperties (Machine, Nodes[First].Name, Nodes[First].Properties, Nodes[First].PropertyCount, FALSE),
      NodeCount (Nodes, First + 1, Next)
      );
    if (Name != NULL) {
      Prop ("name", Name->Value, Name->Length);
    } else {
      Text ("name", Nodes[First].Name);
    }

    EditedProperties (Machine, Nodes[First].Name, Nodes[First].Properties, Nodes[First].PropertyCount, TRUE);
    BuildNodes (Machine, Nodes, First + 1, Next);
  }
}

VOID
BuildMachine (
  IN CONST TEST_MACHINE  *Machine
  )
{
  UINT32           *Table;
  UINT32           *Cores;
  UINT64           AicEntry[2];
  UINT64           MpidrEntry[2];
  TEST_PROPERTY    MemoryMap[2];
  UINT32           MemoryMapCount;
  TEST_NODE        MemoryMapNode[1];
  CHAR8            CpuName[16];
  UINTN            Index;

  ZeroMem (gTestGuestMemory, sizeof (gTestGuestMemory));
  MemoryMapCount = 0;
  if (Machine->AicToGic != NULL) {
    Table       = (UINT32 *)gTestGuestMemory;
    Table[0]    = APPLE_AIC_TO_GIC_VERSION;
    Table[1]    = Machine->AicToGicCount;
    CopyMem (&Table[2], Machine->AicToGic, Machine->AicToGicCount * sizeof (UINT32));
    AicEntry[0] = (UINT64)(UINTN)Table;
    AicEntry[1] = 8 + 4 * (UINT64)Table[1];
    MemoryMap[MemoryMapCount++] = (TEST_PROPERTY){ "AICToGIC", AicEntry, sizeof (AicEntry) };
  }

  Cores    = (UINT32 *)(gTestGuestMemory + TEST_CORE_MPIDR_PAGE * EFI_PAGE_SIZE);
  Cores[0] = APPLE_CORE_MPIDR_VERSION;
  for (Index = 0; Index < Machine->CpuCount; Index++) {
    Cores[2 + 2 * Machine->Cpus[Index].Number] = Machine->Cpus[Index].Mpidr;
    Cores[3 + 2 * Machine->Cpus[Index].Number] = Machine->Cpus[Index].Clidr;
    Cores[1]                                   = MAX (Cores[1], Machine->Cpus[Index].Number + 1);
  }

  MpidrEntry[0]               = (UINT64)(UINTN)Cores;
  MpidrEntry[1]               = 8 + 8 * (UINT64)Cores[1];
  MemoryMap[MemoryMapCount++] = (TEST_PROPERTY){ "CoreMPIDR", MpidrEntry, sizeof (MpidrEntry) };
  MemoryMapNode[0]            = (TEST_NODE){ 0, "memory-map", MemoryMap, MemoryMapCount };

  mUsed = 0;
  Node (
    3 + EditedProperties (Machine, "device-tree", Machine->RootProperties, Machine->RootPropertyCount, FALSE),
    3 + NodeCount (Machine->RootNodes, 0, Machine->RootNodeCount)
    );
  Text ("name", "device-tree");
  Number ("#address-cells", 2);
  Number ("#size-cells", 2);
  EditedProperties (Machine, "device-tree", Machine->RootProperties, Machine->RootPropertyCount, TRUE);

  Node (
    2 + EditedProperties (Machine, "chosen", Machine->ChosenProperties, Machine->ChosenPropertyCount, FALSE),
    1 + NodeCount (Machine->ChosenNodes, 0, Machine->ChosenNodeCount)
    );
  Text ("name", "chosen");
  Number ("chip-id", Machine->ChipId);
  EditedProperties (Machine, "chosen", Machine->ChosenProperties, Machine->ChosenPropertyCount, TRUE);
  BuildNodes (Machine, MemoryMapNode, 0, 1);
  BuildNodes (Machine, Machine->ChosenNodes, 0, Machine->ChosenNodeCount);

  Node (3, (UINT32)Machine->CpuCount);
  Number ("#address-cells", 1);
  Number ("#size-cells", 0);
  Text ("name", "cpus");
  for (Index = 0; Index < Machine->CpuCount; Index++) {
    AsciiSPrint (CpuName, sizeof (CpuName), "cpu%u", Machine->Cpus[Index].Number);
    Node (((Machine->Cpus[Index].L2CacheSize != 0) ? 7 : 6) + EditedProperties (Machine, CpuName, NULL, 0, FALSE), 0);
    Text ("cluster-type", Machine->Cpus[Index].Class);
    Number ("cpu-id", Machine->Cpus[Index].Number);
    Text ("name", CpuName);
    Text ("state", Machine->Cpus[Index].State);
    Text ("device_type", "cpu");
    Number ("reg", Machine->Cpus[Index].Reg);
    if (Machine->Cpus[Index].L2CacheSize != 0) {
      Number ("l2-cache-size", Machine->Cpus[Index].L2CacheSize);
    }
    EditedProperties (Machine, CpuName, NULL, 0, TRUE);
  }

  Node (4, NodeCount (Machine->ArmIoNodes, 0, Machine->ArmIoNodeCount));
  Number ("#address-cells", 2);
  Text ("name", "arm-io");
  Prop ("ranges", Machine->Ranges, (UINT32)(Machine->RangeCount * sizeof (Machine->Ranges[0])));
  Number ("#size-cells", 2);
  BuildNodes (Machine, Machine->ArmIoNodes, 0, Machine->ArmIoNodeCount);

  BuildNodes (Machine, Machine->RootNodes, 0, Machine->RootNodeCount);
}

CONST APPLE_BOOT_INFO *
BuiltTree (
  VOID
  )
{
  mBootArgs.phys_base  = (UINT64)(UINTN)gTestGuestMemory;
  mBootArgs.mem_size   = sizeof (gTestGuestMemory);
  mInfo.BootArgs       = &mBootArgs;
  mInfo.DeviceTree     = (dt_node_t *)mTree;
  mInfo.DeviceTreeSize = (UINT32)mUsed;
  return &mInfo;
}
