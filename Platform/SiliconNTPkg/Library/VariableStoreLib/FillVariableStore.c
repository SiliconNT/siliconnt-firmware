/** @file
  The variables of the variable file, moved into a new variable store. See
  FillVariableStore.h.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "FillVariableStore.h"

#include <Guid/VariableFormat.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>

#include "../../Drivers/AnsBlockIoDxe/siliconnt-drivers/uefivar/core/uefivar.h"

STATIC CONST EFI_GUID  mHandoffGuid   = UEFIVAR_HANDOFF_GUID;
STATIC CONST CHAR16    mHandoffName[] = UEFIVAR_HANDOFF_NAME;

// The bytes from the start of Variable to that of the next one
STATIC
UINT32
SpanOf (
  IN CONST AUTHENTICATED_VARIABLE_HEADER  *Variable
  )
{
  return (UINT32)HEADER_ALIGN (sizeof (*Variable) + Variable->NameSize + Variable->DataSize);
}

STATIC
BOOLEAN
HasName (
  IN CONST AUTHENTICATED_VARIABLE_HEADER  *Variable,
  IN CONST EFI_GUID                       *Guid,
  IN CONST VOID                           *Name,
  IN UINT32                               NameSize
  )
{
  return Variable->NameSize == NameSize &&
         CompareGuid (&Variable->VendorGuid, Guid) &&
         CompareMem (Variable + 1, Name, NameSize) == 0;
}

/**
  Whether the variable at Offset of Body is the current one of its name. While a
  variable is replaced, the old one is marked as in transition, the new one is
  added at the end, and the old one is deleted. Body may be a copy made in the
  middle of that: the old one counts until the new one is there.
**/
STATIC
BOOLEAN
IsCurrent (
  IN CONST UINT8  *Body,
  IN UINT32       BodyLength,
  IN UINT32       Offset
  )
{
  CONST AUTHENTICATED_VARIABLE_HEADER  *Variable;
  CONST AUTHENTICATED_VARIABLE_HEADER  *Later;

  Variable = (CONST AUTHENTICATED_VARIABLE_HEADER *)(Body + Offset);
  if ((Variable->State != VAR_ADDED) && (Variable->State != (VAR_IN_DELETED_TRANSITION & VAR_ADDED))) {
    return FALSE;
  }

  for (Offset += SpanOf (Variable); Offset < BodyLength; Offset += SpanOf (Later)) {
    Later = (CONST AUTHENTICATED_VARIABLE_HEADER *)(Body + Offset);
    if ((Later->State == VAR_ADDED) && HasName (Later, &Variable->VendorGuid, Variable + 1, Variable->NameSize)) {
      return FALSE;
    }
  }

  return TRUE;
}

UINTN
FillVariableStore (
  OUT VOID         *Store,
  IN  UINT32       StoreSize,
  IN  CONST UINT8  *Body,
  IN  UINT32       BodyLength
  )
{
  VARIABLE_STORE_HEADER                *Header;
  CONST AUTHENTICATED_VARIABLE_HEADER  *Variable;
  UINT32                               Offset;
  UINT32                               Span;
  UINT32                               Used;
  UINTN                                Count;

  SetMem (Store, StoreSize, 0xff);
  Header = Store;
  CopyGuid (&Header->Signature, &gEfiAuthenticatedVariableGuid);
  Header->Size      = StoreSize;
  Header->Format    = VARIABLE_STORE_FORMATTED;
  Header->State     = VARIABLE_STORE_HEALTHY;
  Header->Reserved  = 0;
  Header->Reserved1 = 0;

  Used  = sizeof (*Header);
  Count = 0;
  for (Offset = sizeof (*Header); Offset < BodyLength; Offset += Span) {
    Variable = (CONST AUTHENTICATED_VARIABLE_HEADER *)(Body + Offset);
    Span     = SpanOf (Variable);
    if (!IsCurrent (Body, BodyLength, Offset) ||
        HasName (Variable, &mHandoffGuid, mHandoffName, sizeof (mHandoffName)))
    {
      continue;
    }

    // The file may come from a firmware with a larger store
    if (Span > StoreSize - Used) {
      DEBUG ((DEBUG_ERROR, "Variables: no room for %g:%s, left out\n", &Variable->VendorGuid, Variable + 1));
      continue;
    }

    CopyMem ((UINT8 *)Store + Used, Variable, Span);
    ((AUTHENTICATED_VARIABLE_HEADER *)((UINT8 *)Store + Used))->State = VAR_ADDED;
    Used += Span;
    Count++;
  }

  return Count;
}
