/** @file
  Whether the DSDT describes the internal disk controller. See AnsNode.h.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "AnsNode.h"

#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>

//
// The properties that describe hardware, in the order they have in the _DSD. Left
// out, as SiliconNT docs/findings/0095, conclusion 4, has it: what is in _CRS ("reg",
// "interrupts"), what only has a meaning inside the tree ("name", "AAPL,phandle",
// "device_type", "role", "interrupt-parent"), the memory iBoot gave the coprocessor's
// firmware ("region-base", "region-size", "segment-names", "segment-ranges", "uuid"),
// and "nvme-secure-bar" and "sart-version", which DescribeAns() adds.
//
STATIC CONST PROPERTY_ROW  mAnsRows[] = {
  { "compatible",                      PropertyStrings  },
  { "iop-version",                     PropertyInteger  },
  { "iommu-parent",                    PropertyNodeName },   // the SART: it has no streams
  { "clock-gates",                     PropertyList     },
  { "clock-ids",                       PropertyList     },
  { "power-gates",                     PropertyList     },
  { "ignore-gating",                   PropertyPresent  },
  { "nvme-interrupt-idx",              PropertyInteger  },
  { "nvme-queue-entries",              PropertyInteger  },
  { "nvme-linear-sq",                  PropertyPresent  },
  { "nvme-num-sl",                     PropertyInteger  },
  { "namespaces",                      PropertyWords    },
  { "nand-debug",                      PropertyWords    },
  { "msp-bfh-params",                  PropertyWords    },
  { "tunable-table-bundle",            PropertyString   },
  { "afc-aiu-ans-dual-tunables",       PropertyList     },
  { "command-accelerator-tunables",    PropertyList     },
  { "storage-lane-common-tunables",    PropertyList     },
  { "ccu-security-interrupt-tunables", PropertyList     },
};

STATIC CONST PROPERTY_ROW  mAnsNubRows[] = {
  { "compatible",                PropertyStrings },
  { "pre-loaded",                PropertyInteger },
  { "running",                   PropertyInteger },
  { "power-managed",             PropertyInteger },
  { "shutdown-sleep",            PropertyPresent },
  { "quiesced",                  PropertyPresent },
  { "continuous-time",           PropertyPresent },
  { "no-hibernate-sleep",        PropertyPresent },
  { "cold-boot-after-hibernate", PropertyPresent },
  { "crashlog-non-fatal",        PropertyPresent },
};

STATIC CONST PROPERTY_ROW  mSartRows[] = {
  { "compatible",            PropertyStrings },
  { "sart-power-managed",    PropertyPresent },
  { "sart-power-reg-offset", PropertyInteger },
  { "power-canary-offset",   PropertyInteger },
};

STATIC CONST PROPERTY_NODE  mAnsProperties[] = {
  { "/arm-io/ans",             NULL, mAnsRows,    ARRAY_SIZE (mAnsRows)    },
  { "/arm-io/ans/iop-ans-nub", NULL, mAnsNubRows, ARRAY_SIZE (mAnsNubRows) },
  { "/arm-io/sart-ans",        NULL, mSartRows,   ARRAY_SIZE (mSartRows)   },
};

STATIC
BOOLEAN
AddRangePiece (
  IN OUT DSDT_ANS     *Node,
  IN     CONST CHAR8  *Block,
  IN     UINT32       Entry,
  IN     UINT64       First,
  IN     UINT64       Last
  )
{
  APPLE_DEVICE_RANGE  *Added;

  if (Node->RangeCount == ANS_MAX_RANGES) {
    return FALSE;
  }

  Added             = &Node->Ranges[Node->RangeCount++];
  Added->Block      = Block;
  Added->Entry      = Entry;
  Added->Range.Base = First;
  Added->Range.Size = Last - First + 1;
  Added->Kind       = AppleRangeOwn;
  return TRUE;
}

//
// The bytes of a range that no range of the node holds yet, in one piece or more.
// FALSE when there is no room for all of them. AppleDTLib hands out ranges that are
// not empty and do not wrap around the address space.
//
STATIC
BOOLEAN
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
      return AddRangePiece (Node, Range->Block, Range->Entry, First, Last);
    }

    if ((Held->Base > First) && !AddRangePiece (Node, Range->Block, Range->Entry, First, Held->Base - 1)) {
      return FALSE;
    }

    if (Held->Base + (Held->Size - 1) >= Last) {
      return TRUE;
    }

    First = Held->Base + Held->Size;
  }
}

//
// The ranges: the four the driver goes by, then what else there is
//
STATIC
BOOLEAN
TakeRanges (
  IN     CONST APPLE_ANS         *Device,
  IN     CONST APPLE_MMIO_RANGE  *Pmgr,
  IN     CONST APPLE_DEVICE      *Whole,
  IN OUT DSDT_ANS                *Node
  )
{
  APPLE_DEVICE_RANGE  *Ranges = Node->Ranges;
  UINTN               Index;

  Ranges[ANS_RANGE_NVME].Block        = "ans";
  Ranges[ANS_RANGE_NVME].Entry        = Device->NvmeEntry;
  Ranges[ANS_RANGE_NVME].Range        = Device->Nvme;
  Ranges[ANS_RANGE_COPROCESSOR].Block = "ans";
  Ranges[ANS_RANGE_COPROCESSOR].Entry = 0;
  Ranges[ANS_RANGE_COPROCESSOR].Range = Device->Coprocessor;
  Ranges[ANS_RANGE_SART].Block        = "sart-ans";
  Ranges[ANS_RANGE_SART].Entry        = 0;
  Ranges[ANS_RANGE_SART].Range        = Device->Sart;
  Ranges[ANS_RANGE_PMGR].Block        = "ans-pmgr";
  Ranges[ANS_RANGE_PMGR].Entry        = APPLE_DEVICE_NO_ENTRY;
  Ranges[ANS_RANGE_PMGR].Range        = *Pmgr;
  Node->RangeCount                    = ANS_RANGE_FIRST_OTHER;

  for (Index = 0; Index < Whole->RangeCount; Index++) {
    if ((Whole->Ranges[Index].Kind == AppleRangeOwn) && !AddRangeOnce (Node, &Whole->Ranges[Index])) {
      return FALSE;
    }
  }

  return TRUE;
}

//
// The lines: the two the driver goes by, then what else there is. The two are values
// of "interrupts" of /arm-io/ans, the first node of the device: AppleGetAns() has
// made sure they are there, and their place there is their place in Whole.
//
STATIC
VOID
TakeLines (
  IN     CONST APPLE_ANS     *Device,
  IN     CONST APPLE_DEVICE  *Whole,
  IN OUT DSDT_ANS            *Node
  )
{
  UINTN  Index;

  Node->Lines[ANS_LINE_NVME]    = Whole->Lines[Device->NvmeLine];
  Node->Lines[ANS_LINE_MAILBOX] = Whole->Lines[APPLE_ANS_MAILBOX_RECEIVE];
  Node->LineCount               = ANS_LINE_FIRST_OTHER;
  for (Index = 0; Index < Whole->LineCount; Index++) {
    if ((Index != Device->NvmeLine) && (Index != APPLE_ANS_MAILBOX_RECEIVE)) {
      Node->Lines[Node->LineCount++] = Whole->Lines[Index];
    }
  }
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

  Ans->Outcome = TakeRanges (&Ans->Device, &Pmgr, &Ans->Whole, &Ans->Node) ? AnsNodeMade : AnsNodeNoRoom;
  TakeLines (&Ans->Device, &Ans->Whole, &Ans->Node);
  for (Index = 0; Ans->Outcome == AnsNodeMade && Index < Ans->Node.LineCount; Index++) {
    if (RETURN_ERROR (AppleFindGicInterrupt (&Table, Ans->Node.Lines[Index].Aic, &Ans->Node.Gsiv[Index]))) {
      Ans->Outcome     = AnsNodeLineMissing;
      Ans->MissingLine = Ans->Node.Lines[Index];
    }
  }

  if (Ans->Outcome != AnsNodeMade) {
    ZeroMem (&Ans->Node, sizeof (Ans->Node));
    return;
  }

  Ans->Node.SecureBar   = Ans->Device.SecureBar;
  Ans->Node.SartVersion = SartVersion;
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
  CopyProperties (Tree, mAnsProperties, ARRAY_SIZE (mAnsProperties), Properties);

  Device->Dsdt.Name          = "ANS0";
  Device->Dsdt.Hid           = DSDT_ANS_HID;
  Device->Dsdt.Memory        = Device->Memory;
  Device->Dsdt.MemoryCount   = Ans->RangeCount;
  Device->Dsdt.Gsiv          = Ans->Gsiv;
  Device->Dsdt.GsivCount     = Ans->LineCount;
  Device->Dsdt.Properties    = Properties->Properties;
  Device->Dsdt.PropertyCount = Properties->Count;
}
