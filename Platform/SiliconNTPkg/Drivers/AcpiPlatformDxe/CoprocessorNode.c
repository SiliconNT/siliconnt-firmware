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
// _CRS and the names of what is in it
//
STATIC
VOID
TakeResources (
  IN OUT COPROCESSOR_NODE  *Node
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
  // The names are the first in Text, and there are at most APPLE_DEVICE_MAX_RANGES
  // and APPLE_DEVICE_MAX_LINES of them, all shorter than 32 characters
  //
  ASSERT (Fit);
}

STATIC
VOID
FindNode (
  IN  CONST APPLE_BOOT_INFO  *Info,
  IN  RETURN_STATUS          (*GetDevice)(IN CONST APPLE_BOOT_INFO *, OUT APPLE_DEVICE *),
  IN  CONST CHAR8            *Name,
  IN  CONST CHAR8            *Hid,
  IN  CONST CHAR8 *CONST     *Paths,
  IN  UINTN                  PathCount,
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

  Node->Outcome   = CoprocessorNodeMade;
  Node->Dsdt.Name = Name;
  Node->Dsdt.Hid  = Hid;
  TakeResources (Node);
  CopyProperties (Info->DeviceTree, Paths, PathCount, NULL, 0, &Node->Properties);
  Node->Dsdt.Properties    = Node->Properties.Properties;
  Node->Dsdt.PropertyCount = Node->Properties.Count;
}

VOID
FindMtpNode (
  IN  CONST APPLE_BOOT_INFO  *Info,
  OUT COPROCESSOR_NODE       *Node
  )
{
  FindNode (Info, AppleGetMtp, "MTP0", DSDT_MTP_HID, mMtpPaths, ARRAY_SIZE (mMtpPaths), Node);
}

VOID
FindSmcNode (
  IN  CONST APPLE_BOOT_INFO  *Info,
  OUT COPROCESSOR_NODE       *Node
  )
{
  FindNode (Info, AppleGetSmc, "SMC0", DSDT_SMC_HID, mSmcPaths, ARRAY_SIZE (mSmcPaths), Node);
}
