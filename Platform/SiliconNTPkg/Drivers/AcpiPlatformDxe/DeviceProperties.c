/** @file
  The properties of a device's _DSD, copied from the Apple device tree. See
  DeviceProperties.h.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "DeviceProperties.h"

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>

//
// What is left out of every device
//
STATIC CONST CHAR8 *CONST  mLeftOut[] = {
  "reg",
  "interrupts",
  "name",
  "AAPL,phandle",
  "device_type",
  "role",
  "interrupt-parent",
  "interrupt-controller",
  "#address-cells",
  "#size-cells",
  "#interrupt-cells",
  "region-base",
  "region-size",
  "segment-names",
  "segment-ranges",
  "uuid",
};

//
// Text: each of these adds to what is there and returns FALSE, with part of it
// added, when there is no room for all. Nothing is ended by a zero but by EndText().
//

STATIC
BOOLEAN
AddText (
  IN OUT DEVICE_PROPERTIES  *Properties,
  IN     CONST CHAR8        *Text
  )
{
  for ( ; *Text != 0; Text++) {
    if (Properties->TextUsed == DEVICE_TEXT_SIZE) {
      return FALSE;
    }

    Properties->Text[Properties->TextUsed++] = *Text;
  }

  return TRUE;
}

STATIC
BOOLEAN
AddNumber (
  IN OUT DEVICE_PROPERTIES  *Properties,
  IN     UINTN              Number
  )
{
  CHAR8  Digit[2] = { (CHAR8)('0' + Number % 10), 0 };

  return (Number < 10 || AddNumber (Properties, Number / 10)) && AddText (Properties, Digit);
}

STATIC
BOOLEAN
EndText (
  IN OUT DEVICE_PROPERTIES  *Properties
  )
{
  if (Properties->TextUsed == DEVICE_TEXT_SIZE) {
    return FALSE;
  }

  Properties->Text[Properties->TextUsed++] = 0;
  return TRUE;
}

BOOLEAN
AddName (
  IN OUT DEVICE_PROPERTIES  *Properties,
  IN     CONST CHAR8        *Block,
  IN     UINT32             Entry
  )
{
  return AddText (Properties, Block) &&
         (Entry == APPLE_DEVICE_NO_ENTRY || (AddText (Properties, "-") && AddNumber (Properties, Entry))) &&
         EndText (Properties);
}

BOOLEAN
AddNames (
  IN OUT DEVICE_PROPERTIES  *Properties,
  IN     CONST CHAR8        *Key,
  IN     CONST CHAR8        *First,
  IN     UINTN              Count
  )
{
  DSDT_PROPERTY  *Added = &Properties->Properties[Properties->Count];

  if (Properties->Count == DSDT_MAX_ELEMENTS || Count > DSDT_MAX_ELEMENTS) {
    return FALSE;
  }

  ZeroMem (Added, sizeof (*Added));
  Added->Key         = Key;
  Added->Kind        = DsdtPackage;
  Added->Strings     = First;
  Added->StringCount = Count;
  Properties->Count++;
  return TRUE;
}

//
// How many strings a value is: each of printable characters, not empty and ended
// by a zero. 0 when it is not that.
//
STATIC
UINTN
CountStrings (
  IN CONST UINT8  *Value,
  IN UINTN        Length
  )
{
  UINTN  Count;
  UINTN  Index;

  if ((Length == 0) || (Value[Length - 1] != 0)) {
    return 0;
  }

  Count = 0;
  for (Index = 0; Index < Length; Index++) {
    if (Value[Index] == 0) {
      if ((Index == 0) || (Value[Index - 1] == 0)) {
        return 0;
      }

      Count++;
    } else if ((Value[Index] < 0x20) || (Value[Index] > 0x7E)) {
      return 0;
    }
  }

  return Count;
}

// A value of the tree as a property but for the key. WordCount and ByteCount may be more than a package holds.
STATIC
VOID
ReadValue (
  IN  CONST UINT8    *Value,
  IN  UINTN          Length,
  OUT DSDT_PROPERTY  *Property
  )
{
  UINTN  Strings = CountStrings (Value, Length);

  if (Length == 0) {
    Property->Kind    = DsdtInteger;
    Property->Integer = 1;
  } else if (Strings == 1) {
    Property->Kind        = DsdtString;
    Property->Strings     = (CONST CHAR8 *)Value;
    Property->StringCount = 1;
  } else if (Strings > 1) {
    ASSERT (Strings <= DSDT_MAX_ELEMENTS);
    Property->Kind        = DsdtPackage;
    Property->Strings     = (CONST CHAR8 *)Value;
    Property->StringCount = Strings;
  } else if (Length == sizeof (UINT32)) {
    Property->Kind = DsdtInteger;
    CopyMem (&Property->Integer, Value, sizeof (UINT32));
  } else if (Length % sizeof (UINT32) == 0) {
    Property->Kind      = DsdtPackage;
    Property->Words     = Value;
    Property->WordCount = Length / sizeof (UINT32);
  } else {
    Property->Kind      = DsdtPackage;
    Property->Bytes     = Value;
    Property->ByteCount = Length;
  }
}

// "NodeName/Name", with Part not 0 "NodeName/Name+Part", in Text
STATIC
CONST CHAR8 *
MakeKey (
  IN OUT DEVICE_PROPERTIES  *Properties,
  IN     CONST CHAR8        *NodeName,
  IN     CONST CHAR8        *Name,
  IN     UINTN              Part
  )
{
  UINTN    Start = Properties->TextUsed;
  BOOLEAN  Fit;

  Fit = AddText (Properties, NodeName) && AddText (Properties, "/") && AddText (Properties, Name) &&
        (Part == 0 || (AddText (Properties, "+") && AddNumber (Properties, Part))) &&
        EndText (Properties);
  ASSERT (Fit);
  return Properties->Text + Start;
}

//
// Adds a property whose list of integers may be longer than a package, in as many
// properties as it takes
//
STATIC
VOID
AddProperty (
  IN OUT DEVICE_PROPERTIES    *Properties,
  IN     CONST CHAR8          *NodeName,
  IN     CONST CHAR8          *Name,
  IN     CONST DSDT_PROPERTY  *Property
  )
{
  UINTN          Integers = Property->WordCount + Property->ByteCount;   // one of the two is 0
  UINTN          Parts    = Integers == 0 ? 1 : (Integers + DSDT_MAX_ELEMENTS - 1) / DSDT_MAX_ELEMENTS;
  UINTN          Part;
  UINTN          First;
  DSDT_PROPERTY  *Added;

  ASSERT (Parts <= DSDT_MAX_ELEMENTS - Properties->Count);
  for (Part = 0; Part < Parts; Part++) {
    Added      = &Properties->Properties[Properties->Count++];
    *Added     = *Property;
    Added->Key = MakeKey (Properties, NodeName, Name, Part);
    First      = Part * DSDT_MAX_ELEMENTS;
    if (Property->WordCount != 0) {
      Added->Words    += First * sizeof (UINT32);
      Added->WordCount = MIN (DSDT_MAX_ELEMENTS, Property->WordCount - First);
    } else if (Property->ByteCount != 0) {
      Added->Bytes    += First;
      Added->ByteCount = MIN (DSDT_MAX_ELEMENTS, Property->ByteCount - First);
    }
  }
}

STATIC
BOOLEAN
IsIn (
  IN CONST CHAR8         *Name,
  IN CONST CHAR8 *CONST  *List,
  IN UINTN               Count
  )
{
  UINTN  Index;

  for (Index = 0; Index < Count; Index++) {
    if (AsciiStrnCmp (Name, List[Index], DT_KEY_LEN) == 0) {
      return TRUE;
    }
  }

  return FALSE;
}

typedef struct {
  CONST CHAR8 *CONST    *Excluded;
  UINTN                 ExcludedCount;
  DEVICE_PROPERTIES     *Properties;
} COPY_WALK;

// Called for every property of a node and of the nodes below it
STATIC
int
CopyWalkProperty (
  void        *a,
  dt_node_t   *Node,
  int         Depth,
  const char  *Key,
  void        *Value,
  size_t      Length
  )
{
  COPY_WALK  *Walk = a;

  if (IsIn (Key, mLeftOut, ARRAY_SIZE (mLeftOut)) || IsIn (Key, Walk->Excluded, Walk->ExcludedCount)) {
    return 0;
  }

  CopyNodeProperty (Node, Key, Walk->Properties);
  return 0;
}

VOID
CopyNodeProperty (
  IN     dt_node_t          *Node,
  IN     CONST CHAR8        *Name,
  IN OUT DEVICE_PROPERTIES  *Properties
  )
{
  CONST UINT8    *Value;
  size_t         Length;
  DSDT_PROPERTY  Property;

  Value = dt_prop (Node, Name, &Length);
  if (Value == NULL) {
    return;
  }

  ZeroMem (&Property, sizeof (Property));
  ReadValue (Value, Length, &Property);
  AddProperty (Properties, dt_prop (Node, "name", NULL), Name, &Property);
}

VOID
CopyProperties (
  IN     dt_node_t           *Tree,
  IN     CONST CHAR8 *CONST  *Paths,
  IN     UINTN               PathCount,
  IN     CONST CHAR8 *CONST  *Excluded,
  IN     UINTN               ExcludedCount,
  IN OUT DEVICE_PROPERTIES   *Properties
  )
{
  COPY_WALK  Walk = { Excluded, ExcludedCount, Properties };
  dt_node_t  *Node;
  UINTN      Index;

  for (Index = 0; Index < PathCount; Index++) {
    Node = dt_find (Tree, Paths[Index]);
    if (Node != NULL) {
      dt_parse (Node, 0, NULL, NULL, NULL, &CopyWalkProperty, &Walk);
    }
  }
}
