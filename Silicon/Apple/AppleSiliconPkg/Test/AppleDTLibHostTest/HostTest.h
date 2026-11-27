/** @file
  What the host tests that start from an Apple device tree share: stand-ins for
  the firmware's libraries, Library/AppleDTLib itself, a builder of device trees
  and the checks.

  A test includes this file once.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef APPLE_DT_HOST_TEST_H_
#define APPLE_DT_HOST_TEST_H_

#include <Base.h>
#include <PiPei.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/HobLib.h>
#include <Library/AppleDTLib.h>

#include <stdio.h>
#include <string.h>

//
// What AppleDTLib.c takes from the firmware's libraries
//
EFI_GUID  gAppleSiliconPkgBootInfoHobGuid;

VOID *EFIAPI GetFirstGuidHob(IN CONST EFI_GUID *Guid)
{
    return NULL;
}

INTN EFIAPI AsciiStrCmp(IN CONST CHAR8 *First, IN CONST CHAR8 *Second)
{
    return strcmp(First, Second);
}

INTN EFIAPI AsciiStrnCmp(IN CONST CHAR8 *First, IN CONST CHAR8 *Second, IN UINTN Length)
{
    return strncmp(First, Second, Length);
}

UINTN EFIAPI AsciiStrnLenS(IN CONST CHAR8 *String, IN UINTN MaxSize)
{
    return strnlen(String, MaxSize);
}

CHAR8 *EFIAPI AsciiStrStr(IN CONST CHAR8 *String, IN CONST CHAR8 *SearchString)
{
    return (CHAR8 *)strstr(String, SearchString);
}

UINTN EFIAPI AsciiStrLen(IN CONST CHAR8 *String)
{
    return strlen(String);
}

VOID *EFIAPI CopyMem(OUT VOID *Destination, IN CONST VOID *Source, IN UINTN Length)
{
    return memmove(Destination, Source, Length);
}

VOID *EFIAPI ZeroMem(OUT VOID *Buffer, IN UINTN Length)
{
    return memset(Buffer, 0, Length);
}

//
// The library itself. Included, not compiled on its own: the firmware build
// declares the GUID above in a generated header.
//
#include "../../Library/AppleDTLib/AppleDTLib.c"

//
// Checks
//
STATIC UINTN  mChecks;
STATIC UINTN  mFailures;

STATIC BOOLEAN Expect(IN BOOLEAN Ok, IN CONST CHAR8 *What)
{
    mChecks++;
    printf("%s  %s\n", Ok ? "ok  " : "FAIL", What);
    if(!Ok) {
        mFailures++;
    }
    return Ok;
}

STATIC int Verdict(VOID)
{
    if(mFailures != 0) {
        printf("%u of %u check(s) failed\n", (unsigned)mFailures, (unsigned)mChecks);
        return 1;
    }
    printf("all %u checks passed\n", (unsigned)mChecks);
    return 0;
}

//
// The tree builder. A node is two counts, then its properties (32-byte name,
// 32-bit length, value padded to 4 bytes), then its children.
//
STATIC UINT8  mTree[131072];
STATIC UINTN  mUsed;

STATIC VOID Node(IN UINT32 Properties, IN UINT32 Children)
{
    memcpy(mTree + mUsed, &Properties, 4);
    memcpy(mTree + mUsed + 4, &Children, 4);
    mUsed += 8;
}

STATIC VOID Prop(IN CONST CHAR8 *Key, IN CONST VOID *Value, IN UINT32 Length)
{
    memset(mTree + mUsed, 0, DT_KEY_LEN + 4 + ((Length + 3) & ~3U));
    strcpy((CHAR8 *)mTree + mUsed, Key);
    memcpy(mTree + mUsed + DT_KEY_LEN, &Length, 4);
    memcpy(mTree + mUsed + DT_KEY_LEN + 4, Value, Length);
    mUsed += DT_KEY_LEN + 4 + ((Length + 3) & ~3U);
}

STATIC VOID Text(IN CONST CHAR8 *Key, IN CONST CHAR8 *Value)
{
    Prop(Key, Value, (UINT32)strlen(Value) + 1);
}

STATIC VOID Number(IN CONST CHAR8 *Key, IN UINT32 Value)
{
    Prop(Key, &Value, sizeof(Value));
}

//
// A machine:
//
// /device-tree              #address-cells 2, #size-cells 2
//   /chosen                 chip-id, ChosenProperties
//     /memory-map           AICToGIC, with a table of interrupt numbers
//     ...                   ChosenNodes
//   /cpus                   #address-cells 1, #size-cells 0
//     /cpu<n> ...           cluster-type, cpu-id, state, device_type, reg
//   /arm-io                 #address-cells 2, #size-cells 2, ranges
//     ...                   ArmIoNodes
//
// A list of TEST_NODE is a list of trees: each node is followed by its children,
// whose Depth is one more. Edits change properties of /chosen and of the nodes of
// the lists, /chosen/memory-map among them: a property is left out (Value NULL), or
// it has this value, added when the node has no such property. An edit of "name"
// changes the value only.
//
typedef struct
{
    UINT32      Number;         // "cpu-id"
    UINT32      Reg;
    CONST CHAR8 *Class;         // "cluster-type"
    CONST CHAR8 *State;
} TEST_CPU;

typedef struct
{
    CONST CHAR8 *Key;
    CONST VOID  *Value;
    UINT32      Length;
} TEST_PROPERTY;

typedef struct
{
    UINT32              Depth;
    CONST CHAR8         *Name;
    CONST TEST_PROPERTY *Properties;
    UINTN               PropertyCount;
} TEST_NODE;

typedef struct
{
    CONST CHAR8 *Node;
    CONST CHAR8 *Key;
    CONST VOID  *Value;
    UINT32      Length;
} TEST_EDIT;

#define TEST_WORDS(Key, ...)  { Key, (CONST UINT32[]){ __VA_ARGS__ }, sizeof((CONST UINT32[]){ __VA_ARGS__ }) }
#define TEST_TEXT(Key, Text)  { Key, Text, sizeof(Text) }
#define TEST_EMPTY(Key)       { Key, "", 0 }
#define TEST_NODE_OF(Depth, Name, Properties)  { Depth, Name, Properties, ARRAY_SIZE(Properties) }

#define EDIT_NO_PROPERTY(Node, Key)   { Node, Key, NULL, 0 }
#define EDIT_WORDS(Node, Key, ...)    { Node, Key, (CONST UINT32[]){ __VA_ARGS__ }, sizeof((CONST UINT32[]){ __VA_ARGS__ }) }
#define EDIT_BYTES(Node, Key, Bytes)  { Node, Key, Bytes, sizeof(Bytes) - 1 }   // a string literal, without its last zero

typedef struct
{
    UINT32              ChipId;
    CONST TEST_CPU      *Cpus;
    UINTN               CpuCount;
    CONST UINT64        (*Ranges)[3];   // address on the bus, address for the CPU, size
    UINTN               RangeCount;
    CONST UINT32        *AicToGic;      // the numbers of the table; NULL: no /chosen/memory-map
    UINT32              AicToGicCount;
    CONST TEST_NODE     *ArmIoNodes;
    UINTN               ArmIoNodeCount;
    CONST TEST_PROPERTY *ChosenProperties;
    UINTN               ChosenPropertyCount;
    CONST TEST_NODE     *ChosenNodes;
    UINTN               ChosenNodeCount;
    CONST TEST_EDIT     *Edits;
    UINTN               EditCount;
} TEST_MACHINE;

STATIC CONST TEST_EDIT *FindEdit(IN CONST TEST_MACHINE *Machine, IN CONST CHAR8 *NodeName, IN CONST CHAR8 *Key)
{
    UINTN Index;

    for(Index = 0; Index < Machine->EditCount; Index++) {
        if(strcmp(Machine->Edits[Index].Node, NodeName) == 0 && strcmp(Machine->Edits[Index].Key, Key) == 0) {
            return &Machine->Edits[Index];
        }
    }
    return NULL;
}

// The properties of a node after the edits: how many, or (Emit) into the tree
STATIC UINT32 EditedProperties(IN CONST TEST_MACHINE *Machine, IN CONST CHAR8 *NodeName, IN CONST TEST_PROPERTY *Properties, IN UINTN Count, IN BOOLEAN Emit)
{
    UINT32          Total = 0;
    UINTN           Index;
    UINTN           Other;
    CONST TEST_EDIT *Edit;

    for(Index = 0; Index < Count; Index++) {
        Edit = FindEdit(Machine, NodeName, Properties[Index].Key);
        if(Edit == NULL || Edit->Value != NULL) {
            Total++;
            if(Emit) {
                Prop(Properties[Index].Key, Edit != NULL ? Edit->Value : Properties[Index].Value, Edit != NULL ? Edit->Length : Properties[Index].Length);
            }
        }
    }
    for(Index = 0; Index < Machine->EditCount; Index++) {
        Edit = &Machine->Edits[Index];
        for(Other = 0; Other < Count && strcmp(Properties[Other].Key, Edit->Key) != 0; Other++) {
        }
        if(strcmp(Edit->Node, NodeName) == 0 && strcmp(Edit->Key, "name") != 0 && Edit->Value != NULL && Other == Count) {
            Total++;
            if(Emit) {
                Prop(Edit->Key, Edit->Value, Edit->Length);
            }
        }
    }
    return Total;
}

// Where the node at Index of Nodes and all below it ends
STATIC UINTN EndOfNode(IN CONST TEST_NODE *Nodes, IN UINTN Count, IN UINTN Index)
{
    UINTN End = Index + 1;

    while(End < Count && Nodes[End].Depth > Nodes[Index].Depth) {
        End++;
    }
    return End;
}

// The children of the same parent in [First, End)
STATIC UINT32 NodeCount(IN CONST TEST_NODE *Nodes, IN UINTN First, IN UINTN End)
{
    UINT32 Total = 0;

    for(; First < End; First = EndOfNode(Nodes, End, First)) {
        Total++;
    }
    return Total;
}

// The nodes of [First, End) and all below them; "name" first, as an edit may have it
STATIC VOID BuildNodes(IN CONST TEST_MACHINE *Machine, IN CONST TEST_NODE *Nodes, IN UINTN First, IN UINTN End)
{
    CONST TEST_EDIT *Name;
    UINTN           Next;

    for(; First < End; First = Next) {
        Next = EndOfNode(Nodes, End, First);
        Name = FindEdit(Machine, Nodes[First].Name, "name");
        Node(1 + EditedProperties(Machine, Nodes[First].Name, Nodes[First].Properties, Nodes[First].PropertyCount, FALSE), NodeCount(Nodes, First + 1, Next));
        if(Name != NULL) {
            Prop("name", Name->Value, Name->Length);
        } else {
            Text("name", Nodes[First].Name);
        }
        EditedProperties(Machine, Nodes[First].Name, Nodes[First].Properties, Nodes[First].PropertyCount, TRUE);
        BuildNodes(Machine, Nodes, First + 1, Next);
    }
}

//
// Guest memory: one page, which holds the table of interrupt numbers, as the loader
// puts it there
//
STATIC UINT8 mGuestMemory[EFI_PAGE_SIZE] __attribute__((aligned(EFI_PAGE_SIZE)));

STATIC VOID BuildMachine(IN CONST TEST_MACHINE *Machine)
{
    UINT32          *Table = (UINT32 *)mGuestMemory;
    UINT64          Entry[2] = { (UINT64)(UINTN)mGuestMemory, 8 + 4 * (UINT64)Machine->AicToGicCount };
    TEST_PROPERTY   MemoryMap[] = { { "AICToGIC", Entry, sizeof(Entry) } };
    CONST TEST_NODE MemoryMapNode[] = { TEST_NODE_OF (0, "memory-map", MemoryMap) };
    CHAR8           CpuName[16];
    UINTN           Index;

    if(Machine->AicToGic != NULL) {
        Table[0] = APPLE_AIC_TO_GIC_VERSION;
        Table[1] = Machine->AicToGicCount;
        memcpy(&Table[2], Machine->AicToGic, Machine->AicToGicCount * sizeof(UINT32));
    }

    mUsed = 0;
    Node(3, 3);
    Text("name", "device-tree");
    Number("#address-cells", 2);
    Number("#size-cells", 2);

      Node(2 + EditedProperties(Machine, "chosen", Machine->ChosenProperties, Machine->ChosenPropertyCount, FALSE),
           (Machine->AicToGic != NULL ? 1 : 0) + NodeCount(Machine->ChosenNodes, 0, Machine->ChosenNodeCount));
      Text("name", "chosen");
      Number("chip-id", Machine->ChipId);
      EditedProperties(Machine, "chosen", Machine->ChosenProperties, Machine->ChosenPropertyCount, TRUE);
      if(Machine->AicToGic != NULL) {
          BuildNodes(Machine, MemoryMapNode, 0, 1);
      }
      BuildNodes(Machine, Machine->ChosenNodes, 0, Machine->ChosenNodeCount);

      Node(3, (UINT32)Machine->CpuCount);
      Number("#address-cells", 1);
      Number("#size-cells", 0);
      Text("name", "cpus");
      for(Index = 0; Index < Machine->CpuCount; Index++) {
          Node(6, 0);
          Text("cluster-type", Machine->Cpus[Index].Class);
          Number("cpu-id", Machine->Cpus[Index].Number);
          snprintf(CpuName, sizeof(CpuName), "cpu%u", (unsigned)Machine->Cpus[Index].Number);
          Text("name", CpuName);
          Text("state", Machine->Cpus[Index].State);
          Text("device_type", "cpu");
          Number("reg", Machine->Cpus[Index].Reg);
      }

      Node(4, NodeCount(Machine->ArmIoNodes, 0, Machine->ArmIoNodeCount));
      Number("#address-cells", 2);
      Text("name", "arm-io");
      Prop("ranges", Machine->Ranges, (UINT32)(Machine->RangeCount * sizeof(Machine->Ranges[0])));
      Number("#size-cells", 2);
      BuildNodes(Machine, Machine->ArmIoNodes, 0, Machine->ArmIoNodeCount);
}

//
// The tree built last, as the functions under test take it. The boot arguments
// describe mGuestMemory as the memory.
//
STATIC CONST APPLE_BOOT_INFO *BuiltTree(VOID)
{
    STATIC struct boot_args mBootArgs;
    STATIC APPLE_BOOT_INFO  mInfo;

    mBootArgs.phys_base  = (UINT64)(UINTN)mGuestMemory;
    mBootArgs.mem_size   = sizeof(mGuestMemory);
    mInfo.BootArgs       = &mBootArgs;
    mInfo.DeviceTree     = (dt_node_t *)mTree;
    mInfo.DeviceTreeSize = (UINT32)mUsed;
    return &mInfo;
}

#endif // APPLE_DT_HOST_TEST_H_
