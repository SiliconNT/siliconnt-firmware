/** @file
  Whether the DSDT describes MTP and SMC, and with what. See CoprocessorNode.h.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "CoprocessorNode.h"

#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>

//
// The nodes whose properties, and those of the nodes below them, are in the _DSD
//
STATIC CONST CHAR8 *CONST  mMtpPaths[] = { "/arm-io/mtp", "/arm-io/dart-mtp", "/arm-io/dockchannel-mtp" };
STATIC CONST CHAR8 *CONST  mSmcPaths[] = { "/arm-io/smc" };

//
// _CRS and the names of what is in it. Buffers: the memory reserved for MTP's
// driver, NULL for SMC.
//
STATIC
VOID
TakeResources (
  IN     CONST APPLE_MMIO_RANGE  *Buffers,
  IN OUT COPROCESSOR_NODE        *Node
  )
{
  DEVICE_PROPERTIES  *Properties = &Node->Properties;
  CONST CHAR8        *Names;
  UINTN              Count;
  UINTN              Index;
  BOOLEAN            Fit;

  Names = Properties->Text + Properties->TextUsed;
  Count = 0;
  Fit   = TRUE;
  for (Index = 0; Index < Node->Device.RangeCount; Index++) {
    if (Node->Device.Ranges[Index].Kind != AppleRangeOwn) {
      continue;
    }

    Node->Memory[Count++] = Node->Device.Ranges[Index].Range;
    Fit                   = Fit && AddName (Properties, Node->Device.Ranges[Index].Block, Node->Device.Ranges[Index].Entry);
  }

  if (Buffers != NULL) {
    Node->Memory[Count++] = *Buffers;
    Fit                   = Fit && AddName (Properties, "mtp-buffers", APPLE_DEVICE_NO_ENTRY);
  }

  Node->Dsdt.Memory      = Node->Memory;
  Node->Dsdt.MemoryCount = Count;
  Fit                    = Fit && AddNames (Properties, "memory-names", Names, Count);

  Names = Properties->Text + Properties->TextUsed;
  for (Index = 0; Index < Node->Device.LineCount; Index++) {
    Fit = Fit && AddName (Properties, Node->Device.Lines[Index].Block, Node->Device.Lines[Index].Entry);
  }

  Node->Dsdt.Gsiv      = Node->Gsiv;
  Node->Dsdt.GsivCount = Node->Device.LineCount;
  Fit                  = Fit && AddNames (Properties, "interrupt-names", Names, Node->Device.LineCount);

  //
  // The names are the first in Text, and there are at most APPLE_DEVICE_MAX_RANGES + 1
  // and APPLE_DEVICE_MAX_LINES of them, all shorter than 32 characters
  //
  ASSERT (Fit);
}

//
// Whether there is a node
//
STATIC
VOID
FindNode (
  IN  CONST APPLE_BOOT_INFO  *Info,
  IN  RETURN_STATUS          (*GetDevice)(IN CONST APPLE_BOOT_INFO *, OUT APPLE_DEVICE *),
  OUT COPROCESSOR_NODE       *Node
  )
{
  APPLE_AIC_TO_GIC  Table;
  UINTN             Index;

  ZeroMem (Node, sizeof (*Node));

  Node->Status = GetDevice (Info, &Node->Device);
  if (RETURN_ERROR (Node->Status)) {
    Node->Outcome = CoprocessorNodeNoDevice;
    return;
  }

  Node->Status = AppleGetAicToGic (Info, &Table);
  if (RETURN_ERROR (Node->Status)) {
    Node->Outcome = CoprocessorNodeNoTable;
    return;
  }

  for (Index = 0; Index < Node->Device.LineCount; Index++) {
    if (RETURN_ERROR (AppleFindGicInterrupt (&Table, Node->Device.Lines[Index].Aic, &Node->Gsiv[Index]))) {
      Node->Outcome     = CoprocessorNodeLineMissing;
      Node->MissingLine = Index;
      return;
    }
  }

  Node->Outcome = CoprocessorNodeMade;
}

//
// The node FindNode() made, filled in
//
STATIC
VOID
DescribeNode (
  IN     CONST APPLE_BOOT_INFO   *Info,
  IN     CONST CHAR8             *Name,
  IN     CONST CHAR8             *Hid,
  IN     CONST CHAR8 *CONST      *Paths,
  IN     UINTN                   PathCount,
  IN     CONST APPLE_MMIO_RANGE  *Buffers,
  IN OUT COPROCESSOR_NODE        *Node
  )
{
  Node->Dsdt.Name = Name;
  Node->Dsdt.Hid  = Hid;
  TakeResources (Buffers, Node);
  CopyProperties (Info->DeviceTree, Paths, PathCount, NULL, 0, &Node->Properties);
  Node->Dsdt.Properties    = Node->Properties.Properties;
  Node->Dsdt.PropertyCount = Node->Properties.Count;
}

typedef struct {
  UINT32       Phandle;
  dt_node_t    *Found;
} FIND_PHANDLE;

// Called for every node of the tree: stops at the one whose "AAPL,phandle" is Phandle
STATIC
int
FindPhandleWalkNode (
  void       *a,
  dt_node_t  *Node,
  int        Depth
  )
{
  FIND_PHANDLE  *Find = a;
  CONST UINT32  *Phandle;
  size_t        Length;

  Phandle = dt_prop (Node, "AAPL,phandle", &Length);
  if ((Phandle == NULL) || (Length != sizeof (UINT32)) || (*Phandle != Find->Phandle)) {
    return 0;
  }

  Find->Found = Node;
  return 1;
}

//
// "reg" of the node that "iommu-parent" of the node at Path names: the DART stream
// the device uses; Path is in the tree. Nothing when there is no such node.
//
STATIC
VOID
CopyIommuStream (
  IN     dt_node_t          *Tree,
  IN     CONST CHAR8        *Path,
  IN OUT DEVICE_PROPERTIES  *Properties
  )
{
  dt_node_t     *Device;
  CONST UINT32  *Parent;
  size_t        Length;
  FIND_PHANDLE  Find;

  Device = dt_find (Tree, Path);
  Parent = dt_prop (Device, "iommu-parent", &Length);
  if ((Parent == NULL) || (Length != sizeof (UINT32))) {
    return;
  }

  Find.Phandle = *Parent;
  Find.Found   = NULL;
  dt_parse (Tree, 0, NULL, &FindPhandleWalkNode, &Find, NULL, NULL);
  if (Find.Found != NULL) {
    CopyNodeProperty (Find.Found, "reg", Properties);
  }
}

VOID
FindMtpNode (
  IN  CONST APPLE_BOOT_INFO  *Info,
  OUT COPROCESSOR_NODE       *Node
  )
{
  FindNode (Info, AppleGetMtp, Node);
}

VOID
DescribeMtpNode (
  IN     CONST APPLE_BOOT_INFO   *Info,
  IN     CONST APPLE_MMIO_RANGE  *Buffers,
  IN OUT COPROCESSOR_NODE        *Node
  )
{
  DescribeNode (Info, "MTP0", DSDT_MTP_HID, mMtpPaths, ARRAY_SIZE (mMtpPaths), Buffers, Node);
  CopyIommuStream (Info->DeviceTree, mMtpPaths[0], &Node->Properties);
  Node->Dsdt.PropertyCount = Node->Properties.Count;
}

VOID
FindSmcNode (
  IN  CONST APPLE_BOOT_INFO  *Info,
  OUT COPROCESSOR_NODE       *Node
  )
{
  FindNode (Info, AppleGetSmc, Node);
  if (Node->Outcome == CoprocessorNodeMade) {
    DescribeNode (Info, "SMC0", DSDT_SMC_HID, mSmcPaths, ARRAY_SIZE (mSmcPaths), NULL, Node);
  }
}

VOID
MtpStartsAfterSmc (
  IN OUT COPROCESSOR_NODE        *Mtp,
  IN     CONST COPROCESSOR_NODE  *Smc
  )
{
  if ((Mtp->Outcome == CoprocessorNodeMade) && (Smc->Outcome == CoprocessorNodeMade)) {
    Mtp->Dsdt.DependsOn = Smc->Dsdt.Name;
  }
}
