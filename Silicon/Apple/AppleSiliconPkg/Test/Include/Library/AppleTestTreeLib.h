/** @file
  Apple device trees for the host-based unit tests that start from one: a builder
  of trees in memory, and the M4 MacBook Pro, the M1 Ultra and a few other
  machines to build.

  A machine:

  /device-tree              #address-cells 2, #size-cells 2, RootProperties
    /chosen                 chip-id, ChosenProperties
      /memory-map           AICToGIC, with a table of interrupt numbers;
                            CoreMPIDR, with the table of the cores
      ...                   ChosenNodes
    /cpus                   #address-cells 1, #size-cells 0
      /cpu<n> ...           cluster-type, cpu-id, state, device_type, reg,
                            l2-cache-size
    /arm-io                 #address-cells 2, #size-cells 2, ranges
      ...                   ArmIoNodes
    ...                     RootNodes

  A list of TEST_NODE is a list of trees: each node is followed by its children,
  whose Depth is one more. Edits change properties of /device-tree, of /chosen and
  of the nodes of the lists, /chosen/memory-map among them: a property is left
  out (Value NULL), or it has this value, added when the node has no such
  property. An edit of "name" changes the value only. Edits of /cpus/cpu<n> only
  add properties.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef APPLE_TEST_TREE_LIB_H_
#define APPLE_TEST_TREE_LIB_H_

#include <Uefi.h>
#include <Library/AppleDTLib.h>

typedef struct {
  UINT32         Number;          // "cpu-id"
  UINT32         Reg;
  UINT32         Mpidr;           // in the table of the cores, at Number
  UINT32         Clidr;           // in the same entry
  CONST CHAR8    *Class;          // "cluster-type"
  UINT32         L2CacheSize;     // "l2-cache-size"; 0: none
  CONST CHAR8    *State;
} TEST_CPU;

typedef struct {
  CONST CHAR8    *Key;
  CONST VOID     *Value;
  UINT32         Length;
} TEST_PROPERTY;

typedef struct {
  UINT32                 Depth;
  CONST CHAR8            *Name;
  CONST TEST_PROPERTY    *Properties;
  UINTN                  PropertyCount;
} TEST_NODE;

typedef struct {
  CONST CHAR8    *Node;
  CONST CHAR8    *Key;
  CONST VOID     *Value;
  UINT32         Length;
} TEST_EDIT;

#define TEST_WORDS(Key, ...)                   { Key, (CONST UINT32[]){ __VA_ARGS__ }, sizeof ((CONST UINT32[]){ __VA_ARGS__ }) }
#define TEST_TEXT(Key, Text)                   { Key, Text, sizeof (Text) }
#define TEST_PADDED_TEXT(Key, Text, Size)      { Key, (CONST CHAR8[Size]){ Text }, Size }    // zeros up to Size bytes
#define TEST_EMPTY(Key)                        { Key, "", 0 }
#define TEST_NODE_OF(Depth, Name, Properties)  { Depth, Name, Properties, ARRAY_SIZE (Properties) }

#define EDIT_NO_PROPERTY(Node, Key)   { Node, Key, NULL, 0 }
#define EDIT_WORDS(Node, Key, ...)    { Node, Key, (CONST UINT32[]){ __VA_ARGS__ }, sizeof ((CONST UINT32[]){ __VA_ARGS__ }) }
#define EDIT_BYTES(Node, Key, Bytes)  { Node, Key, Bytes, sizeof (Bytes) - 1 }      // a string literal, without its last zero

typedef struct {
  UINT32                 ChipId;
  CONST TEST_CPU         *Cpus;
  UINTN                  CpuCount;
  CONST UINT64           (*Ranges)[3];  // address on the bus, address for the CPU, size
  UINTN                  RangeCount;
  CONST UINT32           *AicToGic;     // the numbers of the table; NULL: no AICToGIC
  UINT32                 AicToGicCount;
  CONST TEST_NODE        *ArmIoNodes;
  UINTN                  ArmIoNodeCount;
  CONST TEST_PROPERTY    *ChosenProperties;
  UINTN                  ChosenPropertyCount;
  CONST TEST_NODE        *ChosenNodes;
  UINTN                  ChosenNodeCount;
  CONST TEST_PROPERTY    *RootProperties;
  UINTN                  RootPropertyCount;
  CONST TEST_NODE        *RootNodes;
  UINTN                  RootNodeCount;
  CONST TEST_EDIT        *Edits;
  UINTN                  EditCount;
} TEST_MACHINE;

///
/// Guest memory: two pages, the table of interrupt numbers, then the table of the
/// cores, as the loader puts them there. The table of the cores has an entry for
/// each number up to the highest of the cores, 0 for a number no core has.
///
#define TEST_CORE_MPIDR_PAGE  1
extern UINT8  gTestGuestMemory[2 * EFI_PAGE_SIZE];

/**
  Build the tree of Machine, in place of the tree built before.

  @param[in] Machine  The machine.
**/
VOID
BuildMachine (
  IN CONST TEST_MACHINE  *Machine
  );

/**
  The tree built last, as the functions under test take it. The boot arguments
  describe gTestGuestMemory as the memory.

  @return The boot information of the tree.
**/
CONST APPLE_BOOT_INFO *
BuiltTree (
  VOID
  );

//
// The M4 MacBook Pro (M4Tree.c): as m1n1 hands it to the firmware, with the table
// of interrupt numbers; the same with core 6 alone; the serial port and the power
// manager, with two of its "devices", 48 bytes each, the disk controller's at
// M4_PMGR_ANS_DEVICE, and its performance domains. And a made-up machine of
// another shape. The cores of the M1 Ultra and of the M5 Ultra, two dies each
// (UltraTree.c).
//
#define M4_PMGR_ANS_DEVICE  0

//
// CLIDR_EL1 of every core of the M4, bits 0-31, as they read it in run R120
// (SiliconNT docs/findings/0238, conclusion 18): separate level 1 instruction and
// data caches, a unified level 2 cache, no level 3. The other machines' cores of
// two levels have it too: no reading of theirs was at hand.
//
#define M4_CLIDR  0x80000023

extern CONST TEST_MACHINE   gM4;
extern CONST TEST_MACHINE   gM4OneCore;
extern CONST TEST_PROPERTY  gTreeUart0[1];
extern CONST TEST_PROPERTY  gTreePmgr[7];
extern CONST UINT8          gPmgrDevicesOfM4[2 * 48];
extern CONST TEST_MACHINE   gOther;
extern CONST TEST_MACHINE   gM1Ultra;
extern CONST TEST_MACHINE   gM5Ultra;

#endif // APPLE_TEST_TREE_LIB_H_
