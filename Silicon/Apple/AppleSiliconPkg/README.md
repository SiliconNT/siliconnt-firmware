# AppleSiliconPkg

Everything in this directory was taken from
[NT-for-ASi/apple_silicon_platforms_mu](https://github.com/NT-for-ASi/apple_silicon_platforms_mu)
at commit `861dcc490c564bd362197fdd7c30fcf4f7cafd15`, directory
`Silicon/Apple/AppleSiliconPkg`. `LICENSE` is that repository's licence file. Each
file keeps the notice it had; some had none. The one exception is `Test/`, which is new here: `Test/AppleDTLibHostTest/run.sh`
compiles the device tree reader for the host and checks it against device trees it
builds. The comment at the top of `run.sh` says which file tests what.

That repository is not an upstream of this one: updates are not followed.

| Here | What | Changed |
|---|---|---|
| `PrePi/` | Entry from m1n1, hand-off blocks, jump to the DXE core | The boot arguments address is taken from `x0` instead of `x4`. The entry code sets a stack before its first call into C and enables FP/SIMD access before the stack clearing loop. The boot arguments and the device tree stay where the loader put them: `Main()` reserves both and publishes their addresses, and that of the serial port, in a HOB (`gAppleSiliconPkgBootInfoHobGuid`). `Main()` also reserves the boot disk image and the table of interrupt numbers the loader left in memory. `EarlySetup()` reads the address of the serial port from the device tree. The non-relocating entry file was not taken. `LzmaDecompressLib` removed from the module's library list |
| `Library/AppleDTLib/` | Apple device tree reader (from pongoOS) | `dt_get()` and `dt_node_parent()` take the device tree address from that HOB instead of a fixed PCD. Added: `AppleGetBootInfo()` and the functions after it in `Include/Library/AppleDTLib.h`, which read what the firmware needs to know about the machine. How `AppleGetAnsPmgr()` finds the controller's register in the power manager is written after [m1n1](https://github.com/AsahiLinux/m1n1) v1.9.9, commit `809541515659` (`src/pmgr.c`, `src/pmgr.h`, `src/nvme.c`; MIT, Copyright The Asahi Linux Contributors); the comment above it in `AppleDTLib.c` carries that notice |
| `Library/AppleUartSerialPortLib/` | Samsung-style serial port | `SerialPortWrite()` returns the number of bytes written; it returned 0, which `SerialDxe` takes for a timeout. The library only writes: `SerialPortPoll()` always answers "no data" and `SerialPortRead()` reads nothing, neither touches the port. The receive direction of this port belongs to the Windows kernel debugger. The address of the port is read from the device tree at boot. The library has three flavours that differ in how they learn it: the entry code is told (`AppleUartSerialPortLibSec.inf`), the DXE core looks it up in the boot information HOB (`AppleUartSerialPortLibDxeCore.inf`), every later module takes it from that HOB in a constructor (`AppleUartSerialPortLibDxe.inf`). While a module does not know the address, and on a machine without a serial port, it writes nothing. Without a port `SerialPortInitialize()` succeeds (the debug library and the status code handler ASSERT on anything else) and `SerialPortSetAttributes()` answers a device error, on which `SerialDxe` does not start |
| `Library/PlatformPeiLib/` | Publishes the firmware volume | — |
| `Drivers/SimpleFbDxe/` | Framebuffer left by iBoot and m1n1 | The boot arguments address comes from `AppleGetBootInfo()` instead of a fixed PCD |
| `Drivers/BootRamdiskHelperDxe/` | Registers the boot disk image as a RAM disk | The image is no longer a file embedded in the firmware volume and copied to the heap when `PcdInitializeRamdisk` is set. The driver takes base and size from the device tree (`AppleGetBootRamdisk()`) and registers that memory where it is. Without a `RAMDisk` entry it prints one line and registers nothing. Library, protocol and GUID lists cut down to what is used |
| `Drivers/SmbiosInfoDxe/` | SMBIOS tables | The Mu version library and two unused package references removed, with the two calls that wrote the version and date into string literals. The processor record (type 4) carries the number of cores the device tree lists |
| `AppleSiliconFdfRules.fdf.inc` | Image build rules | — |
| `AppleSiliconPkg.dec` | Package declaration | Cut down to what the files above use. `PcdAdtPointer`, `PcdBootArgsPointer` and `PcdSecPhaseStackBase` removed, the HOB GUID added. `PcdInitializeRamdisk` and `gAppleSiliconPkgEmbeddedRamdiskGuid` removed with the embedded ramdisk. It declares no PCD for the address of the serial port or for the number of cores: both are read from the device tree at boot |

Line endings were converted to LF.

Also derived from the same commit, outside this directory:

| File | From |
|---|---|
| `Platform/SiliconNTPkg/Library/MemoryInitPeiLib/` | `Silicon/Apple/T602XFamilyPkg/Library/MemoryInitPeiLib/` |
| `Platform/SiliconNTPkg/Drivers/AcpiPlatformDxe/AcpiTableBuilder.c` (the layout of the MADT), `Gtdt.c` | `Silicon/Apple/T602XFamilyPkg/AcpiTables/` |
| `Platform/SiliconNTPkg/Drivers/AcpiPlatformDxe/Fadt.c`, `AcpiTableBuilder.c` (the layout of the DBG2) | `Platform/MacBookProEarly2023Pkg/AcpiTables/` |
| `Platform/SiliconNTPkg/Include/Acpi/AcpiHeader.h` | `Silicon/Apple/AppleSiliconPkg/Include/Acpi/AcpiHeader.h` |
| `Platform/SiliconNTPkg/SiliconNT.dsc`, `.fdf`, `PlatformBuild.py` | `Silicon/Apple/AppleSiliconPkg/AppleSiliconPkg.dsc.inc`, `Platform/MacBookProEarly2023Pkg/` |
