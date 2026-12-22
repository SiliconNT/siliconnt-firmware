/** @file
  The variables of the variable file, moved into a new variable store.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef FILL_VARIABLE_STORE_H_
#define FILL_VARIABLE_STORE_H_

#include <Uefi.h>

/**
  Makes a variable store in the format of Mu's VariableRuntimeDxe in the StoreSize
  bytes at Store and puts the valid variables of Body into it, in their order. The
  hand-over variable of uefivar.h is left out: the firmware makes a new one at
  every boot. What follows the last variable is 0xFF, the free space of a store.

  Body is what uefivar_select() found, BodyLength its length; 0 gives an empty
  store. The Size in the header of Body is not used: it is that of the store Body
  was copied from.

  Returns the number of variables put into the store.
**/
UINTN
FillVariableStore (
  OUT VOID         *Store,
  IN  UINT32       StoreSize,
  IN  CONST UINT8  *Body,
  IN  UINT32       BodyLength
  );

#endif
