/** @file
  The properties of a device's _DSD, copied from the Apple device tree: every
  property of the device's nodes and of all the nodes below them, but those left
  out. What a property means is not looked at. How a value is written, and why
  so: SiliconNT docs/findings/0113.

  Left out are what is in _CRS ("reg", "interrupts"), what has a meaning only
  inside the tree ("name", "AAPL,phandle", "device_type", "role",
  "interrupt-parent", "interrupt-controller", "#address-cells", "#size-cells",
  "#interrupt-cells"), the memory iBoot gave a coprocessor's firmware
  ("region-base", "region-size", "segment-names", "segment-ranges", "uuid"), and
  what the caller names. SiliconNT docs/findings/0095.

  The key is "node/property". The type of a value is read off its shape:

    empty                                     the integer 1
    one or more strings, each of printable    a string; a package of strings
    characters, not empty, ended by a zero
    4 bytes                                   an integer
    more times 4 bytes                        a package of 32-bit integers
    anything else                             a package of its bytes, an integer each

  A phandle is an integer like any other. A package holds at most
  DSDT_MAX_ELEMENTS: a longer list of integers goes into several properties, the
  key of the second with "+1" at its end, of the third with "+2" and so on. A
  device has room for DSDT_MAX_ELEMENTS properties and DEVICE_TEXT_SIZE characters
  of keys and names.

  Nothing here calls a firmware service; Test/AcpiTablesHostTest compiles this code
  for the host.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef DEVICE_PROPERTIES_H_
#define DEVICE_PROPERTIES_H_

#include "AcpiTableBuilder.h"

#define DEVICE_TEXT_SIZE  16384

//
// The properties point into the tree and into Text, so the structure must not be
// copied. All 0 is an empty one.
//
typedef struct {
  DSDT_PROPERTY    Properties[DSDT_MAX_ELEMENTS];
  UINTN            Count;
  CHAR8            Text[DEVICE_TEXT_SIZE];
  UINTN            TextUsed;
} DEVICE_PROPERTIES;

/**
  Adds the properties of the nodes Paths names and of the nodes below them, in the
  order of the tree, but those left out and those Excluded names. A path that is
  not in the tree is passed over.
**/
VOID
CopyProperties (
  IN     dt_node_t           *Tree,
  IN     CONST CHAR8 *CONST  *Paths,
  IN     UINTN               PathCount,
  IN     CONST CHAR8 *CONST  *Excluded,
  IN     UINTN               ExcludedCount,
  IN OUT DEVICE_PROPERTIES   *Properties
  );

/**
  Adds the property Name of Node, with the key and the value CopyProperties()
  would give it, even one CopyProperties() leaves out. Nothing when Node has no
  such property.
**/
VOID
CopyNodeProperty (
  IN     dt_node_t          *Node,
  IN     CONST CHAR8        *Name,
  IN OUT DEVICE_PROPERTIES  *Properties
  );

/**
  For a package of names: AddName() adds "Block-Entry", or "Block" with
  APPLE_DEVICE_NO_ENTRY, to Text, one after the other; AddNames() makes the property
  of the Count names that start at First, what Text + TextUsed was before. FALSE
  when there is no room.
**/
BOOLEAN
AddName (
  IN OUT DEVICE_PROPERTIES  *Properties,
  IN     CONST CHAR8        *Block,
  IN     UINT32             Entry
  );

BOOLEAN
AddNames (
  IN OUT DEVICE_PROPERTIES  *Properties,
  IN     CONST CHAR8        *Key,
  IN     CONST CHAR8        *First,
  IN     UINTN              Count
  );

#endif // DEVICE_PROPERTIES_H_
