/** @file
  Whether the DSDT describes the internal disk controller. See AnsNode.h.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "AnsNode.h"

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>

STATIC CONST CHAR8 *CONST  mAnsPaths[] = { "/arm-io/ans", "/arm-io/sart-ans" };

//
// DescribeAns() adds these two itself
//
STATIC CONST CHAR8 *CONST  mAnsExcluded[] = { "nvme-secure-bar", "sart-version" };

STATIC
VOID
AddRangePiece (
  IN OUT DSDT_ANS     *Node,
  IN     CONST CHAR8  *Block,
  IN     UINT32       Entry,
  IN     UINT64       First,
  IN     UINT64       Last
  )
{
  APPLE_DEVICE_RANGE  *Added;

  ASSERT (Node->RangeCount < ANS_MAX_RANGES);
  Added             = &Node->Ranges[Node->RangeCount++];
  Added->Block      = Block;
  Added->Entry      = Entry;
  Added->Range.Base = First;
  Added->Range.Size = Last - First + 1;
  Added->Kind       = AppleRangeOwn;
}

//
// The bytes of a range that no range of the node holds yet, in one piece or more
//
STATIC
VOID
AddRangeOnce (
  IN OUT DSDT_ANS                  *Node,
  IN     CONST APPLE_DEVICE_RANGE  *Range
  )
{
  UINTN                   Listed = Node->RangeCount;
  UINT64                  First  = Range->Range.Base;
  UINT64                  Last   = First + (Range->Range.Size - 1);
  CONST APPLE_MMIO_RANGE  *Other;
  CONST APPLE_MMIO_RANGE  *Held;
  UINTN                   Index;

  for ( ; ;) {
    //
    // The lowest of the ranges that hold something of First to Last
    //
    Held = NULL;
    for (Index = 0; Index < Listed; Index++) {
      Other = &Node->Ranges[Index].Range;
      if ((Other->Base <= Last) && (Other->Base + (Other->Size - 1) >= First) && ((Held == NULL) || (Other->Base < Held->Base))) {
        Held = Other;
      }
    }

    if (Held == NULL) {
      AddRangePiece (Node, Range->Block, Range->Entry, First, Last);
      return;
    }

    if (Held->Base > First) {
      AddRangePiece (Node, Range->Block, Range->Entry, First, Held->Base - 1);
    }

    if (Held->Base + (Held->Size - 1) >= Last) {
      return;
    }

    First = Held->Base + Held->Size;
  }
}

//
// The ranges of the tree in its order, the NVMe window in the place of the entry it
// starts at, then the register in the power manager
//
STATIC
VOID
TakeRanges (
  IN     CONST APPLE_ANS         *Device,
  IN     CONST APPLE_MMIO_RANGE  *Pmgr,
  IN     CONST APPLE_DEVICE      *Whole,
  IN OUT DSDT_ANS                *Node
  )
{
  CONST APPLE_DEVICE_RANGE  *Range;
  APPLE_DEVICE_RANGE        Window;
  APPLE_DEVICE_RANGE        Register;
  UINTN                     Index;

  Window.Block   = "ans-nvme";
  Window.Entry   = APPLE_DEVICE_NO_ENTRY;
  Window.Range   = Device->Nvme;
  Window.Kind    = AppleRangeOwn;
  Register.Block = "ans-pmgr";
  Register.Entry = APPLE_DEVICE_NO_ENTRY;
  Register.Range = *Pmgr;
  Register.Kind  = AppleRangeOwn;

  for (Index = 0; Index < Whole->RangeCount; Index++) {
    Range = &Whole->Ranges[Index];
    if ((AsciiStrCmp (Range->Block, "ans") == 0) && (Range->Entry == Device->NvmeEntry)) {
      Range = &Window;
    }

    if (Range->Kind == AppleRangeOwn) {
      AddRangeOnce (Node, Range);
    }
  }

  AddRangeOnce (Node, &Register);
}

VOID
FindAnsNode (
  IN  CONST APPLE_BOOT_INFO  *Info,
  OUT ANS_NODE               *Ans
  )
{
  UINT32            SartVersion;
  APPLE_MMIO_RANGE  Pmgr;
  APPLE_AIC_TO_GIC  Table;
  UINTN             Index;

  ZeroMem (Ans, sizeof (*Ans));

  Ans->Status = AppleGetAns (Info, &Ans->Device);
  if (RETURN_ERROR (Ans->Status)) {
    Ans->Outcome = AnsNodeNoDevice;
    return;
  }

  Ans->Status = AppleGetAnsSartVersion (Info, &SartVersion);
  if (RETURN_ERROR (Ans->Status)) {
    Ans->Outcome = AnsNodeNoSartVersion;
    return;
  }

  Ans->Status = AppleGetAnsPmgr (Info, &Ans->Device, &Pmgr);
  if (RETURN_ERROR (Ans->Status)) {
    Ans->Outcome = AnsNodeNoPmgr;
    return;
  }

  Ans->Status = AppleGetAnsDevice (Info, &Ans->Whole);
  if (RETURN_ERROR (Ans->Status)) {
    Ans->Outcome = AnsNodeNotWhole;
    return;
  }

  Ans->Status = AppleGetAicToGic (Info, &Table);
  if (RETURN_ERROR (Ans->Status)) {
    Ans->Outcome = AnsNodeNoTable;
    return;
  }

  for (Index = 0; Index < Ans->Whole.LineCount; Index++) {
    if (RETURN_ERROR (AppleFindGicInterrupt (&Table, Ans->Whole.Lines[Index].Aic, &Ans->Node.Gsiv[Index]))) {
      ZeroMem (&Ans->Node, sizeof (Ans->Node));
      Ans->Outcome     = AnsNodeLineMissing;
      Ans->MissingLine = Ans->Whole.Lines[Index];
      return;
    }

    Ans->Node.Lines[Index] = Ans->Whole.Lines[Index];
  }

  Ans->Outcome          = AnsNodeMade;
  Ans->Node.LineCount   = Ans->Whole.LineCount;
  Ans->Node.SecureBar   = Ans->Device.SecureBar;
  Ans->Node.SartVersion = SartVersion;
  TakeRanges (&Ans->Device, &Pmgr, &Ans->Whole, &Ans->Node);
}

STATIC
VOID
AddInteger (
  IN OUT DEVICE_PROPERTIES  *Properties,
  IN     CONST CHAR8        *Key,
  IN     UINT32             Value
  )
{
  DSDT_PROPERTY  *Added = &Properties->Properties[Properties->Count++];

  Added->Key     = Key;
  Added->Kind    = DsdtInteger;
  Added->Integer = Value;
}

VOID
DescribeAns (
  IN  dt_node_t       *Tree,
  IN  CONST DSDT_ANS  *Ans,
  OUT ANS_DEVICE      *Device
  )
{
  DEVICE_PROPERTIES  *Properties = &Device->Properties;
  CONST CHAR8        *Names;
  UINTN              Index;
  BOOLEAN            Fit;

  ZeroMem (Device, sizeof (*Device));

  Fit   = TRUE;
  Names = Properties->Text + Properties->TextUsed;
  for (Index = 0; Index < Ans->RangeCount; Index++) {
    Device->Memory[Index] = Ans->Ranges[Index].Range;
    Fit                   = Fit && AddName (Properties, Ans->Ranges[Index].Block, Ans->Ranges[Index].Entry);
  }

  Fit   = Fit && AddNames (Properties, "memory-names", Names, Ans->RangeCount);
  Names = Properties->Text + Properties->TextUsed;
  for (Index = 0; Index < Ans->LineCount; Index++) {
    Fit = Fit && AddName (Properties, Ans->Lines[Index].Block, Ans->Lines[Index].Entry);
  }

  Fit = Fit && AddNames (Properties, "interrupt-names", Names, Ans->LineCount);

  //
  // At most ANS_MAX_RANGES and APPLE_DEVICE_MAX_LINES names, all shorter than 32
  // characters
  //
  ASSERT (Fit);

  if (Ans->SecureBar) {
    AddInteger (Properties, "nvme-secure-bar", 1);
  }

  AddInteger (Properties, "sart-version", Ans->SartVersion);
  CopyProperties (Tree, mAnsPaths, ARRAY_SIZE (mAnsPaths), mAnsExcluded, ARRAY_SIZE (mAnsExcluded), Properties);

  Device->Dsdt.Name          = "ANS0";
  Device->Dsdt.Hid           = DSDT_ANS_HID;
  Device->Dsdt.Memory        = Device->Memory;
  Device->Dsdt.MemoryCount   = Ans->RangeCount;
  Device->Dsdt.Gsiv          = Ans->Gsiv;
  Device->Dsdt.GsivCount     = Ans->LineCount;
  Device->Dsdt.Properties    = Properties->Properties;
  Device->Dsdt.PropertyCount = Properties->Count;
}
