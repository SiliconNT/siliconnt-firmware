/** @file
  Stand-in for MdePkg's Library/ArmLib.h in the host-based unit test of
  AppleUartSerialPortLib: that header refuses every processor but ARM's, and the
  library calls the two functions below, which the test provides. The module's
  own directory comes first in the include path, so the library gets this file.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef ARM_LIB_H_
#define ARM_LIB_H_

VOID
EFIAPI
ArmDisableInterrupts (
  VOID
  );

VOID
EFIAPI
ArmEnableInterrupts (
  VOID
  );

#endif // ARM_LIB_H_
