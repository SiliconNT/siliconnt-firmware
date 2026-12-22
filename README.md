# SiliconNT firmware

UEFI firmware and ACPI tables for Apple silicon Macs, part of SiliconNT: booting
unmodified ARM64 Windows on those machines. One image serves every machine the
project supports; how far each has been verified is in the SiliconNT repository
(`docs/ROADMAP.md`).

The firmware runs in EL1 on top of the SiliconNT EL2 layer (a fork of m1n1). The EL2
layer makes the machine look like one with a standard GICv3, so this firmware is
ordinary Project Mu with a thin platform layer. It never touches Apple's interrupt
controller. What it expects from the EL2 layer:

| What | Value |
|---|---|
| GIC Distributor | `0x50_0000_0000` |
| GIC Redistributors | `0x51_0000_0000`; the one of core number n at `+ n × 0x20000` |
| Timer | the virtual timer, INTID 27 |
| PSCI | `hvc #0` (only used by `ResetSystem`) |
| WFI | trapped by the EL2 layer |
| Serial port | the one m1n1 emulates, at the address of `/arm-io/uart0` in the device tree. A tree without that node (m1n1 without a host) means no serial port: the firmware writes to none and installs no DBG2 |
| Entry | start of the image, `x0` = address of the Apple boot arguments |
| The table of the cores | written into guest memory after the EL2 layer has started every core: version 2, the count n (the highest `cpu-id` plus 1), then n entries of two 32-bit values, the one at k bits 0-23 of `MPIDR_EL1` and bits 0-31 of `CLIDR_EL1` of the core whose `cpu-id` is k, both 0 when no core has that number. The item `CoreMPIDR` of `/chosen/memory-map` gives its address and size. Without it, or of another version, the firmware stops |

What differs between machines is read from the Apple device tree at boot, not built in:

| What | From |
|---|---|
| The cores: number, class (E, M or P), level 2 cache size, which one is the boot core | `/cpus` |
| The cores' MPIDRs and their levels of cache | the table of the cores, above |
| Address of the serial port | `/arm-io/uart0` |
| Range of the device registers | `ranges` of `/arm-io` |
| Number of the chip (the OEM revision of the ACPI tables) | `chip-id` of `/chosen` |
| The devices the DSDT describes | `/arm-io/ans` and `/arm-io/sart-ans`, the internal disk; `/arm-io/mtp`, `/arm-io/dart-mtp` and `/arm-io/dockchannel-mtp`, the keyboard and the trackpad; `/arm-io/smc` |
| Memory, framebuffer | the boot arguments |

MADT, PPTT, DSDT and, with a serial port, DBG2 are built from these at boot; GTDT and FADT are the same everywhere. There is no limit on the number of cores. The PPTT gives each core the levels of cache its `CLIDR_EL1` reports: the last level shared by its cluster, the levels below private.

The design is in the SiliconNT repository, in `docs/design/`; the evidence behind
each of these is in `docs/findings/`.

## Layout

| Path | What |
|---|---|
| `MU_BASECORE`, `Common/TIANO`, `Silicon/ARM/TIANO` | Microsoft's Project Mu repositories, unmodified submodules |
| `Silicon/Apple/AppleSiliconPkg` | Code common to Apple silicon machines, taken from NTASP (see its `README.md`) |
| `Platform/SiliconNTPkg` | The platform: build files, memory map, ACPI tables, the internal disk driver |
| `Platform/SiliconNTPkg/Library/PlatformBootManagerLib` | The platform's part of the boot manager: the consoles, the hotkeys and the text on the boot screen. Taken from the library of the same name in the `ArmPkg` of `Silicon/ARM/TIANO`, without PCI, USB, capsules and the progress bar |
| `Platform/SiliconNTPkg/Drivers/AnsBlockIoDxe/siliconnt-drivers` | SiliconNT's Windows drivers, a submodule. The internal disk driver is built on its disk controller core, `ans/core`, as it is there |

## Building

Only tried on Linux (Ubuntu 26.04 under WSL2) with clang 21.

```
sudo apt install clang lld llvm uuid-dev acpica-tools gcc-aarch64-linux-gnu
python3 -m venv .venv
.venv/bin/pip install -r pip-requirements.txt
./build.sh setup     # submodules
./build.sh update    # downloads Mu's prebuilt build tools
./build.sh           # builds
```

The image is `Build/SiliconNT-AARCH64/DEBUG_CLANGPDB/FV/SILICONNT_EFI.fd`.

## Tests

The host-based unit tests are written the way Project Mu writes them (UnitTestLib, one
HOST_APPLICATION module per test) and run with `stuart_ci_build`. `stuart_update`
downloads the tools they build with through NuGet, which on Linux runs on mono.

```
. .venv/bin/activate
stuart_update -c .pytool/CISettings.py -a X64 TOOL_CHAIN_TAG=GCC5
stuart_ci_build -c .pytool/CISettings.py -p SiliconNTPkg,AppleSiliconPkg -t NOOPT -a X64 TOOL_CHAIN_TAG=GCC5 -d HostUnitTestCompilerPlugin=run
```

The tests are under each package's `Test/`: in `SiliconNTPkg` the ACPI tables built
from a device tree, in `AppleSiliconPkg` the device tree reader. The results are in
`Build/<package>/HostTest/NOOPT_GCC5/X64/*.result.xml`.

## Licence

New files are BSD-2-Clause-Patent, like Project Mu. Files taken from other projects
keep their own notices; see `Silicon/Apple/AppleSiliconPkg/README.md`. The disk
controller core the internal disk driver is built on is MIT, from the
`siliconnt-drivers` submodule; part of it comes from m1n1 (see `ans/core/LICENSE.m1n1`
there).
