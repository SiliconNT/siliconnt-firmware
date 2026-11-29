/** @file
  Host-based unit tests of Library/AppleUartSerialPortLib without a serial port:
  the device tree has no /arm-io/uart0, as when m1n1 runs the guest without a
  host.

  SerialPortInitialize() must succeed: the debug library of every module and the
  status code handler ASSERT on anything else. SerialPortSetAttributes() must
  answer RETURN_DEVICE_ERROR, on which SerialDxe does not start. Nothing may
  touch a register.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/AppleUartSerialPortLib.h>
#include <Library/ArmLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/SerialPortLib.h>
#include <Library/UnitTestLib.h>

#include "../../Library/AppleUartSerialPortLib/AppleUartBase.h"

#define UNIT_TEST_NAME     "AppleUartSerialPortLib Host Unit Tests"
#define UNIT_TEST_VERSION  "1.0"

//
// What AppleUartSerialPortLib.c takes from the firmware: the address of the port
// (AppleUartBase.h), the registers, the interrupt mask
//
STATIC UINTN  mAccesses;    // reads and writes of a register

UINT64
AppleUartBase (
  VOID
  )
{
  return 0;
}

UINT32
EFIAPI
MmioRead32 (
  IN UINTN  Address
  )
{
  mAccesses++;
  return MAX_UINT32;
}

UINT32
EFIAPI
MmioWrite32 (
  IN UINTN   Address,
  IN UINT32  Value
  )
{
  mAccesses++;
  return Value;
}

VOID
EFIAPI
ArmDisableInterrupts (
  VOID
  )
{
}

VOID
EFIAPI
ArmEnableInterrupts (
  VOID
  )
{
}

/**
  Without a port: SerialPortInitialize() succeeds, so no debug library ASSERTs;
  SerialPortSetAttributes() with the defaults SerialDxe asks for when it starts
  answers a device error, so SerialDxe does not start; nothing is written, read
  or flushed; no register is touched.
**/
STATIC
UNIT_TEST_STATUS
EFIAPI
NoPort (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  STATIC UINT8        Text[] = { 'a', 'b', 'c' };
  UINT8               Byte;
  UINT64              BaudRate;
  UINT32              ReceiveFifoDepth;
  UINT32              Timeout;
  EFI_PARITY_TYPE     Parity;
  UINT8               DataBits;
  EFI_STOP_BITS_TYPE  StopBits;

  BaudRate         = 115200;
  ReceiveFifoDepth = 1;
  Timeout          = 1000000;
  Parity           = NoParity;
  DataBits         = 8;
  StopBits         = OneStopBit;
  UT_ASSERT_STATUS_EQUAL (SerialPortInitialize (), RETURN_SUCCESS);
  UT_ASSERT_STATUS_EQUAL (
    SerialPortSetAttributes (&BaudRate, &ReceiveFifoDepth, &Timeout, &Parity, &DataBits, &StopBits),
    RETURN_DEVICE_ERROR
    );
  UT_ASSERT_EQUAL (SerialPortWrite (Text, sizeof (Text)), 0);
  UT_ASSERT_EQUAL (SerialPortRead (&Byte, 1), 0);
  UT_ASSERT_FALSE (SerialPortPoll ());
  UT_ASSERT_EQUAL (SerialPortFlush (), 0);
  UT_ASSERT_EQUAL (mAccesses, 0);
  return UNIT_TEST_PASSED;
}

int
main (
  int   argc,
  char  *argv[]
  )
{
  UNIT_TEST_FRAMEWORK_HANDLE  Framework;
  UNIT_TEST_SUITE_HANDLE      Suite;
  EFI_STATUS                  Status;

  Status = InitUnitTestFramework (&Framework, UNIT_TEST_NAME, gEfiCallerBaseName, UNIT_TEST_VERSION);
  if (EFI_ERROR (Status)) {
    return 1;
  }

  CreateUnitTestSuite (&Suite, Framework, "No serial port", "AppleUartSerialPortLib.NoPort", NULL, NULL);
  AddTestCase (Suite, "No port: nothing set up, attributes refused, no register touched", "NoPort", NoPort, NULL, NULL, NULL);
  Status = RunAllTestSuites (Framework);
  FreeUnitTestFramework (Framework);
  return EFI_ERROR (Status) ? 1 : 0;
}
