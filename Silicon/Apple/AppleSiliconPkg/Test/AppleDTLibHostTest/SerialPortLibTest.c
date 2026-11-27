/** @file
  Host test of Library/AppleUartSerialPortLib without a serial port: the device
  tree has no /arm-io/uart0, as when m1n1 runs the guest without a host.

  SerialPortInitialize() must succeed: the debug library of every module and the
  status code handler ASSERT on anything else. SerialPortSetAttributes() must
  answer RETURN_DEVICE_ERROR, on which SerialDxe does not start. Nothing may touch
  a register.

  Run it with ./run.sh.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "HostTest.h"

#include <Library/IoLib.h>
#include <Library/SerialPortLib.h>

//
// What AppleUartSerialPortLib.c takes from the firmware: the address of the port
// (AppleUartBase.h), the registers, the interrupt mask (ArmLib.h, which run.sh
// keeps out)
//
STATIC UINTN  mAccesses;    // reads and writes of a register

UINT64 AppleUartBase(VOID)
{
    return 0;
}

UINT32 EFIAPI MmioRead32(IN UINTN Address)
{
    mAccesses++;
    return MAX_UINT32;
}

UINT32 EFIAPI MmioWrite32(IN UINTN Address, IN UINT32 Value)
{
    mAccesses++;
    return Value;
}

VOID EFIAPI ArmDisableInterrupts(VOID)
{
}

VOID EFIAPI ArmEnableInterrupts(VOID)
{
}

#include "../../Library/AppleUartSerialPortLib/AppleUartSerialPortLib.c"

int main(void)
{
    STATIC UINT8       Text[] = { 'a', 'b', 'c' };
    UINT8              Byte;
    // The attributes SerialDxe asks for when it starts: its defaults
    UINT64             BaudRate         = 115200;
    UINT32             ReceiveFifoDepth = 1;
    UINT32             Timeout          = 1000000;
    EFI_PARITY_TYPE    Parity           = NoParity;
    UINT8              DataBits         = 8;
    EFI_STOP_BITS_TYPE StopBits         = OneStopBit;

    Expect(SerialPortInitialize() == RETURN_SUCCESS, "no port: SerialPortInitialize() succeeds, so no debug library ASSERTs");
    Expect(SerialPortSetAttributes(&BaudRate, &ReceiveFifoDepth, &Timeout, &Parity, &DataBits, &StopBits) == RETURN_DEVICE_ERROR,
           "no port: SerialPortSetAttributes() answers a device error, so SerialDxe does not start");
    Expect(SerialPortWrite(Text, sizeof(Text)) == 0, "no port: SerialPortWrite() writes nothing and says so");
    Expect(SerialPortRead(&Byte, 1) == 0 && !SerialPortPoll() && SerialPortFlush() == 0, "no port: nothing to read, nothing to flush");
    Expect(mAccesses == 0, "no port: no register is touched");
    return Verdict();
}
