/** @file
  The properties of a device's _DSD, copied from the Apple device tree. See
  DeviceProperties.h.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "DeviceProperties.h"

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>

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

//
// What became of a property
//
typedef enum {
  Copied,
  SkippedValue,
  SkippedRoom
} COPY_OUTCOME;

// A value of the tree as a property but for the key. WordCount may be more than a package holds.
STATIC
COPY_OUTCOME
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
    return Copied;
  }

  if (Strings == 1) {
    Property->Kind        = DsdtString;
    Property->Strings     = (CONST CHAR8 *)Value;
    Property->StringCount = 1;
    return Copied;
  }

  if (Strings > 1) {
    Property->Kind        = DsdtPackage;
    Property->Strings     = (CONST CHAR8 *)Value;
    Property->StringCount = Strings;
    return Strings <= DSDT_MAX_ELEMENTS ? Copied : SkippedRoom;
  }

  if (Length == sizeof (UINT32)) {
    Property->Kind = DsdtInteger;
    CopyMem (&Property->Integer, Value, sizeof (UINT32));
    return Copied;
  }

  if (Length % sizeof (UINT32) == 0) {
    Property->Kind      = DsdtPackage;
    Property->Words     = Value;
    Property->WordCount = Length / sizeof (UINT32);
    return Copied;
  }

  return SkippedValue;
}

// "NodeName/Name", with Part not 0 "NodeName/Name+Part", in Text; NULL when there is no room
STATIC
CONST CHAR8 *
MakeKey (
  IN OUT DEVICE_PROPERTIES  *Properties,
  IN     CONST CHAR8        *NodeName,
  IN     CONST CHAR8        *Name,
  IN     UINTN              Part
  )
{
  UINTN  Start = Properties->TextUsed;

  if (AddText (Properties, NodeName) && AddText (Properties, "/") && AddText (Properties, Name) &&
      (Part == 0 || (AddText (Properties, "+") && AddNumber (Properties, Part))) &&
      EndText (Properties))
  {
    return Properties->Text + Start;
  }

  Properties->TextUsed = Start;
  return NULL;
}

//
// Adds a property whose list of words may be longer than a package; it is added
// whole or not at all
//
STATIC
COPY_OUTCOME
AddProperty (
  IN OUT DEVICE_PROPERTIES    *Properties,
  IN     CONST CHAR8          *NodeName,
  IN     CONST CHAR8          *Name,
  IN     CONST DSDT_PROPERTY  *Property
  )
{
  UINTN          Parts = Property->WordCount == 0 ? 1 : (Property->WordCount + DSDT_MAX_ELEMENTS - 1) / DSDT_MAX_ELEMENTS;
  UINTN          First = Properties->Count;
  UINTN          Part;
  DSDT_PROPERTY  *Added;

  if (Parts > DSDT_MAX_ELEMENTS - Properties->Count) {
    return SkippedRoom;
  }

  for (Part = 0; Part < Parts; Part++) {
    Added      = &Properties->Properties[Properties->Count];
    *Added     = *Property;
    Added->Key = MakeKey (Properties, NodeName, Name, Part);
    if (Added->Key == NULL) {
      Properties->Count = First;
      return SkippedRoom;
    }

    if (Parts > 1) {
      Added->Words    += Part * DSDT_MAX_ELEMENTS * sizeof (UINT32);
      Added->WordCount = MIN (DSDT_MAX_ELEMENTS, Property->WordCount - Part * DSDT_MAX_ELEMENTS);
    }

    Properties->Count++;
  }

  return Copied;
}

STATIC
VOID
ListSkipped (
  IN OUT DEVICE_PROPERTIES        *Properties,
  IN     CONST CHAR8              *NodeName,
  IN     CONST CHAR8              *Name,
  IN     UINTN                    Length,
  IN     PROPERTY_SKIPPED_REASON  Reason
  )
{
  SKIPPED_PROPERTY  *Skipped;

  if (Properties->SkippedCount < DEVICE_MAX_SKIPPED) {
    Skipped         = &Properties->Skipped[Properties->SkippedCount];
    Skipped->Key    = MakeKey (Properties, NodeName, Name, 0);
    Skipped->Length = Length;
    Skipped->Reason = Reason;
    if (Skipped->Key == NULL) {
      Skipped->Key = "(no room for the name)";
    }
  }

  Properties->SkippedCount++;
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
  COPY_WALK          *Walk       = a;
  DEVICE_PROPERTIES  *Properties = Walk->Properties;
  CONST CHAR8        *NodeName   = dt_prop (Node, "name", NULL);
  UINTN              TextUsed    = Properties->TextUsed;
  DSDT_PROPERTY      Property;
  COPY_OUTCOME       Outcome;

  if (IsIn (Key, mLeftOut, ARRAY_SIZE (mLeftOut)) || IsIn (Key, Walk->Excluded, Walk->ExcludedCount)) {
    return 0;
  }

  ZeroMem (&Property, sizeof (Property));
  Outcome = ReadValue (Value, Length, &Property);
  if (Outcome == Copied) {
    Outcome = AddProperty (Properties, NodeName, Key, &Property);
  }

  if (Outcome != Copied) {
    Properties->TextUsed = TextUsed;
    ListSkipped (Properties, NodeName, Key, Length, Outcome == SkippedValue ? PropertySkippedValue : PropertySkippedRoom);
  }

  return 0;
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
