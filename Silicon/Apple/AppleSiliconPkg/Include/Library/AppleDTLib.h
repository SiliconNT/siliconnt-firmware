/*
 * pongoOS - https://checkra.in
 *
 * Copyright (C) 2019-2024 checkra1n team
 *
 * This file is part of pongoOS.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 */
#ifndef APPLEDTLIB_H
#define APPLEDTLIB_H

#include <stddef.h>
#include <stdint.h>


#define CMDLINE_LENGTH_RV1 256
#define CMDLINE_LENGTH_RV2 608
#define CMDLINE_LENGTH_RV3 1024

struct boot_video {
    UINT64 base;
    UINT64 display;
    UINT64 stride;
    UINT64 width;
    UINT64 height;
    UINT64 depth;
};

struct boot_args {
    UINT16 revision;
    UINT16 version;
    UINT64 virt_base;
    UINT64 phys_base;
    UINT64 mem_size;
    UINT64 top_of_kernel_data;
    struct boot_video video;
    UINT32 machine_type;
    VOID *devtree;
    UINT32 devtree_size;
    union {
        struct {
            char cmdline[CMDLINE_LENGTH_RV1];
            UINT64 boot_flags;
            UINT64 mem_size_actual;
        } rv1;
        struct {
            char cmdline[CMDLINE_LENGTH_RV2];
            UINT64 boot_flags;
            UINT64 mem_size_actual;
        } rv2;
        struct {
            char cmdline[CMDLINE_LENGTH_RV3];
            UINT64 boot_flags;
            UINT64 mem_size_actual;
        } rv3;
    };
};



#define DT_KEY_LEN 0x20

typedef struct
{
    uint32_t nprop;
    uint32_t nchld;
    char prop[];
} dt_node_t;

typedef struct
{
    char key[DT_KEY_LEN];
    uint32_t len;
    char val[];
} dt_prop_t;

int dt_check(void *mem, size_t size, size_t *offp) __asm__("_dt_check$64");
int dt_parse(dt_node_t *node, int depth, size_t *offp, int (*cb_node)(void*, dt_node_t*, int), void *cbn_arg, int (*cb_prop)(void*, dt_node_t*, int, const char*, void*, size_t), void *cbp_arg) __asm__("_dt_parse$64");
dt_node_t* dt_find(dt_node_t *node, const char *name);
void* dt_prop(dt_node_t *node, const char *key, size_t *lenp) __asm__("_dt_prop$64");


struct memmap
{
    uint64_t addr;
    uint64_t size;
};

dt_node_t* dt_node(dt_node_t *node, const char *name);
dt_node_t* dt_node_parent(dt_node_t *node);
dt_node_t* dt_get(const char *name);
void* dt_node_prop(dt_node_t *node, const char *prop, size_t *size);
void* dt_get_prop(const char *device, const char *prop, size_t *size) __asm__("_dt_get_prop$64");
uint32_t dt_node_u32(dt_node_t *node, const char *prop, uint32_t idx);
uint32_t dt_get_u32(const char *device, const char *prop, uint32_t idx);
uint64_t dt_node_u64(dt_node_t *node, const char *prop, uint32_t idx);
uint64_t dt_get_u64(const char *device, const char *prop, uint32_t idx);
int dt_node_reg(dt_node_t *node, uint32_t idx, uint64_t *paddr, uint64_t *psize);

//
// SiliconNT: where the loader left the boot arguments and the Apple device tree,
// and the address of the serial port, which the entry code reads from the device
// tree once (AppleGetUartBase) so that the serial port library of every later
// module finds it without reading the tree itself. UartBase is 0 when the tree
// names no serial port: the firmware then writes to no port and installs no
// DBG2.
// The entry code (PrePi) publishes this in a HOB, gAppleSiliconPkgBootInfoHobGuid;
// AppleGetBootInfo() returns the copy in the HOB.
//
typedef struct
{
    struct boot_args *BootArgs;
    dt_node_t        *DeviceTree;
    UINT32           DeviceTreeSize;
    UINT64           UartBase;
} APPLE_BOOT_INFO;

APPLE_BOOT_INFO* AppleGetBootInfo(VOID);

//
// SiliconNT: what the firmware needs to know about the machine it runs on. All of
// it is read from the device tree at boot; none of it is a build-time value. The
// functions below read Info->DeviceTree only and work before the HOB exists.
//
// They share these results:
//
// RETURN_SUCCESS            The outputs are valid.
// RETURN_NOT_FOUND          The node or the property is not in the tree.
// RETURN_INVALID_PARAMETER  It is there and cannot be used. Where a function
//                           says nothing more, that is a property of the wrong
//                           length or a number of cells other than 1 or 2.
//

//
// One core, from a child of /cpus that has a "cpu-id" property.
//
typedef enum
{
    AppleCpuEfficiency,     // "cluster-type" is "E"
    AppleCpuM,              // "cluster-type" is "M": faster than E, slower than P (XNU xnu-12377.121.6, bsd/kern/kern_mib.c)
    AppleCpuPerformance,    // "cluster-type" is "P"
    AppleCpuUnknown         // any other "cluster-type", or none
} APPLE_CPU_CLASS;

typedef struct
{
    UINT32          Number;         // "cpu-id": the number m1n1 and the EL2 layer know the core by
    UINT64          Mpidr;          // from the loader's table of the cores (AppleGetCoreMpidr): bits 0-23 of the core's MPIDR_EL1
    UINT32          Clidr;          // from the same table: bits 0-31 of the core's CLIDR_EL1
    APPLE_CPU_CLASS Class;
    UINT32          L2CacheSize;    // "l2-cache-size" in bytes, shared by the core's cluster; 0 when the tree does not give it
    BOOLEAN         Boot;           // "state" is "running": the core the firmware runs on
} APPLE_CPU;

//
// The cores, in the order of the tree, in a list allocated from the pool: the
// caller frees *Cpus. There is no upper limit on their number: the list has room
// for as many cores as the loader's table has entries.
//
// MPIDR_EL1 and CLIDR_EL1 are not in the tree. Each core's come from the table
// the loader hands over (AppleGetCoreMpidr), at the core's number. A class the
// firmware does not know is no error: the core is listed as AppleCpuUnknown.
//
// RETURN_NOT_FOUND also when /cpus has no core, or there is no table of the cores.
// RETURN_INCOMPATIBLE_VERSION when the table is not of APPLE_CORE_MPIDR_VERSION.
// RETURN_INVALID_PARAMETER also when: the "CoreMPIDR" property is not 16 bytes
// long; a core has no "state", a number another core has, or one the table has
// no entry for; or when not exactly one core is running.
// RETURN_OUT_OF_RESOURCES when there is no memory for the list.
// *Cpus is NULL and *Count 0 unless RETURN_SUCCESS.
//
RETURN_STATUS AppleGetCpus(IN CONST APPLE_BOOT_INFO *Info, OUT APPLE_CPU **Cpus, OUT UINTN *Count);

//
// The address of the serial port: the first "reg" entry of /arm-io/uart0, taken
// through "ranges" of /arm-io the way m1n1 does it (an address no range covers
// stays as it is). The EL2 layer emulates the port at this address.
//
// RETURN_NOT_FOUND only when the tree has no /arm-io/uart0: the machine has no
// serial port. m1n1 hands over such a tree when no host is attached: it clears
// the value of the node's "name", which keeps its length and so the size of the
// tree. RETURN_INVALID_PARAMETER whenever the node is there and its address
// cannot be worked out, whatever is missing; also for an address of 0, which
// APPLE_BOOT_INFO uses for "no serial port".
//
RETURN_STATUS AppleGetUartBase(IN CONST APPLE_BOOT_INFO *Info, OUT UINT64 *Base);

//
// The device registers: from the lowest address of "ranges" of /arm-io to the
// end of the highest range.
//
// RETURN_NOT_FOUND also when "ranges" is empty.
//
RETURN_STATUS AppleGetMmioSpan(IN CONST APPLE_BOOT_INFO *Info, OUT UINT64 *Base, OUT UINT64 *Size);

//
// The number of the chip, "chip-id" of /chosen: 0x8132 on the M4.
//
RETURN_STATUS AppleGetChipId(IN CONST APPLE_BOOT_INFO *Info, OUT UINT32 *ChipId);

//
// What the SMBIOS tables say about the machine, all read in one go; the values
// on the M4 MacBook Pro in the comments. A text points into the tree and ends
// with a zero.
//
// Unlike the functions above, AppleGetMachineInfo() returns nothing: a text the
// tree does not have, or has empty, is NULL, and a number it does not have is 0.
// A property that is there and cannot be used counts as missing and is reported
// on the debug output: a number of the wrong length, a text without a zero at its
// end, steps of a length that is not a multiple of 8.
//
// The highest frequency comes from the power manager, /arm-io/pmgr (SiliconNT
// docs/findings/0223). Its "perf-domains" has an entry of 28 bytes for each
// performance domain: byte 0 is the N of the domain's "voltage-statesN-sram",
// bytes 12-27 the name. The domains of the cores are those whose name starts
// with "ECPU" or "PCPU": on the M4 "ECPU" for the efficiency cores and "PCPU"
// for the performance cores. A chip with more clusters may number them, the way
// m1n1 names those clusters "ECPU0", "PCPU0", "PCPU1" and so on (src/cpufreq.c).
// "voltage-statesN-sram" lists the steps, 8 bytes each, the frequency in kHz in
// the first 4; the last step is the highest.
//
typedef struct
{
    // the root node
    CONST CHAR8 *Manufacturer;          // "manufacturer": "Apple Inc."
    CONST CHAR8 *Model;                 // "model": "Mac16,1"
    CONST CHAR8 *SerialNumber;          // "serial-number"
    CONST CHAR8 *ModelNumber;           // "model-number": "MW2U3"
    CONST CHAR8 *RegionInfo;            // "region-info": "CH/A"
    CONST CHAR8 *TargetType;            // "target-type": "J604"
    CONST CHAR8 *BoardSerialNumber;     // "mlb-serial-number"
    // /chosen
    UINT32      ChipId;                 // "chip-id": 0x8132
    UINT64      UniqueChipId;           // "unique-chip-id", the ECID
    UINT64      DramBase;               // "dram-base": 1 TiB
    UINT64      DramSize;               // "dram-size": 16 GiB
    CONST CHAR8 *DramType;              // "dram-type": "LPDDR5"
    CONST CHAR8 *DramVendor;            // "dram-vendor": "Micron"
    // /product
    CONST CHAR8 *SocName;               // "product-soc-name": "Apple M4"
    // the power manager and the SMC
    UINT32      CpuMaxKhz;              // the largest last step of the domains of the cores: 4464000
    BOOLEAN     HasLidSensor;           // "has_lid_open_sensor" of /arm-io/smc/iop-smc-nub/smc-pmu is not 0
} APPLE_MACHINE_INFO;

VOID AppleGetMachineInfo(IN CONST APPLE_BOOT_INFO *Info, OUT APPLE_MACHINE_INFO *Machine);

//
// SiliconNT: the boot disk. The loader may put a disk image into memory; it
// then describes it in the "RAMDisk" property of /chosen/memory-map: base and
// size, two 64-bit values, like that node's "DeviceTree" and "BootArgs".
//
// RETURN_SUCCESS            *Base and *Size describe the image.
// RETURN_NOT_FOUND          There is no such property: no boot disk.
// RETURN_INVALID_PARAMETER  The property is there and cannot be used: it is not
//                           16 bytes long, the size is 0, base or size is not a
//                           multiple of the page size, or the range is not
//                           inside the memory the boot arguments describe.
//                           *Base and *Size hold what the property says, or 0
//                           if it is not 16 bytes long.
//
RETURN_STATUS AppleGetBootRamdisk(IN CONST APPLE_BOOT_INFO *Info, OUT UINT64 *Base, OUT UINT64 *Size);

//
// SiliconNT: the interrupt numbers. Windows knows GIC interrupt numbers only; the
// devices are wired to Apple's interrupt controller, the AIC. At every boot m1n1
// collects the AIC numbers of all nodes of its device tree whose
// "interrupt-parent" is the AIC, sorts them and drops duplicates; the k-th of
// them (counting from 0) is GIC interrupt 32 + k. The EL2 layer forwards the AIC
// line under that GIC number. The loader puts the same table into guest memory
// and names it in the "AICToGIC" property of /chosen/memory-map: base and size
// in bytes, two 64-bit values, like "RAMDisk".
//
// The table, version 1, little-endian:
//
//   offset 0  version, 32 bits: 1
//   offset 4  count n, 32 bits
//   offset 8  n AIC numbers of 32 bits ("die * lines per die + line"),
//             strictly ascending; the k-th is GIC interrupt 32 + k
//
// The size the property gives is that of the table, 8 + 4 * n bytes. The base is
// the start of a page.
//
// A loader of an older build hands over no table. The firmware then knows the
// GIC number of no device and describes none that needs an interrupt.
//
#define APPLE_AIC_TO_GIC_VERSION    1
#define APPLE_AIC_TO_GIC_FIRST_GIC  32      // the first shared peripheral interrupt (SPI)

typedef struct
{
    UINT64       Base;      // what the property says
    UINT64       Size;
    UINT32       Version;   // what the table says
    UINT32       Count;
    CONST UINT32 *Aic;      // the Count AIC numbers; NULL unless RETURN_SUCCESS
} APPLE_AIC_TO_GIC;

//
// Reads the table. Table->Aic points into the memory the loader filled; the
// entry code keeps that memory as boot services data.
//
// RETURN_SUCCESS              *Table is the table.
// RETURN_NOT_FOUND            There is no "AICToGIC" property of 16 bytes: no
//                             table. *Table is all 0.
// RETURN_INCOMPATIBLE_VERSION The version is not APPLE_AIC_TO_GIC_VERSION.
//                             *Table holds Base, Size and Version.
//
// With any status but RETURN_SUCCESS the caller goes on as if there were no table.
//
RETURN_STATUS AppleGetAicToGic(IN CONST APPLE_BOOT_INFO *Info, OUT APPLE_AIC_TO_GIC *Table);

//
// The GIC interrupt number of an AIC number, from a table AppleGetAicToGic()
// returned RETURN_SUCCESS for. RETURN_NOT_FOUND when the number is not in the
// table; *Gic is then 0. Nothing is guessed: a device whose number is not in the
// table is not described to Windows.
//
RETURN_STATUS AppleFindGicInterrupt(IN CONST APPLE_AIC_TO_GIC *Table, IN UINT32 Aic, OUT UINT32 *Gic);

//
// SiliconNT: the MPIDR and the CLIDR of each core. The device tree has neither,
// and the firmware runs on one core only. m1n1 starts all cores before the guest
// runs; each core reads its own MPIDR_EL1 and CLIDR_EL1, and m1n1 keeps bits 0-23
// of the first, Aff2, Aff1 and Aff0 (Aff3 is 0 on Apple's chips), and bits 0-31
// of the second, where the types of all cache levels are. After that the loader
// puts the values into guest memory and names the table in the "CoreMPIDR"
// property of /chosen/memory-map: base and size in bytes, two 64-bit values, like
// "AICToGIC".
//
// The table, version 2, little-endian:
//
//   offset 0  version, 32 bits: 2
//   offset 4  count n, 32 bits: the highest "cpu-id" of the tree, plus 1
//   offset 8  n entries of two 32-bit values, MPIDR then CLIDR, that of core 0
//             first: the k-th is that of the core whose "cpu-id" is k, both 0
//             when no core has the number k
//
// The size the property gives is that of the table, 8 + 8 * n bytes. The base is
// the start of a page.
//
#define APPLE_CORE_MPIDR_VERSION    2

typedef struct
{
    UINT32 Mpidr;
    UINT32 Clidr;
} APPLE_CORE_MPIDR_ENTRY;

typedef struct
{
    UINT64                       Base;      // what the property says
    UINT64                       Size;
    UINT32                       Version;   // what the table says
    UINT32                       Count;
    CONST APPLE_CORE_MPIDR_ENTRY *Entry;    // the Count entries; NULL unless RETURN_SUCCESS
} APPLE_CORE_MPIDR;

//
// Reads the table. Table->Entry points into the memory the loader filled; the
// entry code keeps that memory as boot services data.
//
// RETURN_SUCCESS              *Table is the table.
// RETURN_NOT_FOUND            There is no "CoreMPIDR" property: a loader of an
//                             older build. *Table is all 0.
// RETURN_INVALID_PARAMETER    The property is not 16 bytes long. *Table is all 0.
// RETURN_INCOMPATIBLE_VERSION The version is not APPLE_CORE_MPIDR_VERSION.
//                             *Table holds Base, Size and Version.
//
RETURN_STATUS AppleGetCoreMpidr(IN CONST APPLE_BOOT_INFO *Info, OUT APPLE_CORE_MPIDR *Table);

//
// SiliconNT: the logo. iBoot draws the machine's logo on the screen before it
// starts m1n1. m1n1 copies it from the screen: the smallest rectangle that holds
// every pixel that is not black. The loader puts the copy into guest memory and
// names it in the "BootLogo" property of /chosen/memory-map: base and size in
// bytes, two 64-bit values, like "AICToGIC". The firmware draws it where it was
// and describes it to Windows, so the same picture stays in the same place
// (SiliconNT docs/design/display.md).
//
// The copy, version 1, little-endian:
//
//   offset 0   version, 32 bits: 1
//   offset 4   x of its top left corner on the screen, 32 bits
//   offset 8   y of its top left corner on the screen, 32 bits
//   offset 12  width in pixels, 32 bits
//   offset 16  height in pixels, 32 bits
//   offset 20  width * height pixels, row after row from the top: blue, green,
//              red and 0, a byte each (EFI_GRAPHICS_OUTPUT_BLT_PIXEL)
//
// The size the property gives is 20 + 4 * width * height bytes.
//
// A loader of an older build, or a screen that was black, hands over no logo.
//
#define APPLE_BOOT_LOGO_VERSION  1

// What the copy starts with; the pixels follow
typedef struct
{
    UINT32 Version;
    UINT32 X;
    UINT32 Y;
    UINT32 Width;
    UINT32 Height;
} APPLE_BOOT_LOGO_HEADER;

typedef struct
{
    UINT64                 Base;    // what the property says
    UINT64                 Size;
    APPLE_BOOT_LOGO_HEADER Header;  // what the copy says
    CONST UINT32           *Pixels; // NULL unless RETURN_SUCCESS
} APPLE_BOOT_LOGO;

//
// Reads the logo. Logo->Pixels points into the memory the loader filled; the
// entry code keeps that memory as boot services data.
//
// RETURN_SUCCESS              *Logo is the logo.
// RETURN_NOT_FOUND            There is no "BootLogo" property of 16 bytes: no
//                             logo. *Logo is all 0.
// RETURN_INCOMPATIBLE_VERSION The version is not APPLE_BOOT_LOGO_VERSION. *Logo
//                             holds Base, Size and Header.
// RETURN_BAD_BUFFER_SIZE      The size is not what width and height give. *Logo
//                             holds Base, Size and Header.
//
// With any status but RETURN_SUCCESS the caller goes on as if there were no logo.
//
RETURN_STATUS AppleGetBootLogo(IN CONST APPLE_BOOT_INFO *Info, OUT APPLE_BOOT_LOGO *Logo);

//
// SiliconNT: what the loader hands over for the UEFI variables, which are kept in
// a file on the partition SILICONNT (SiliconNT docs/design/firmware.md). Two
// properties of /chosen/memory-map, each base and size in bytes, two 64-bit
// values, like "AICToGIC"; each base is the start of a page:
//
//   "UEFIVars"            the content of the file, both slots
//                         (siliconnt-drivers, uefivar/core/uefivar.h). A slot the
//                         loader could not read is all 0. Not there without the
//                         file, or when neither slot could be read
//   "SiliconNTPartition"  the 16 bytes the GPT has as the unique GUID of the
//                         partition, an EFI_GUID. Not there when the loader was
//                         not told the partition
//
// The entry code keeps both as boot services data.
//
// RETURN_SUCCESS              *Base and *Size are what the property says.
// RETURN_NOT_FOUND            There is no such property. *Base and *Size are 0.
// RETURN_INVALID_PARAMETER    It is not 16 bytes long. *Base and *Size are 0.
//
RETURN_STATUS AppleGetUefiVars(IN CONST APPLE_BOOT_INFO *Info, OUT UINT64 *Base, OUT UINT64 *Size);
RETURN_STATUS AppleGetSiliconNTPartition(IN CONST APPLE_BOOT_INFO *Info, OUT UINT64 *Base, OUT UINT64 *Size);

//
// SiliconNT: the internal disk controller (ANS), the node /arm-io/ans, and the
// SART that filters its DMA, /arm-io/sart-ans (the paths m1n1 takes, src/nvme.c).
// What a driver of the controller has to be told: three register ranges and two
// interrupt lines; AppleGetAnsSartVersion() and AppleGetAnsPmgr() below read the
// rest.
//
// The registers, each taken through "ranges" of /arm-io like AppleGetUartBase():
//   Nvme         The NVMe and NVMMU registers. With "nvme-secure-bar" (M4) the
//                window starts where "reg" entry 9 does, without it where entry 3
//                does; it is as long as entry 3 either way. Entry 9 says 0x10000,
//                which does not reach all the registers a driver uses; entry 3
//                says 0x60000, as much as Linux describes on the M4.
//   Coprocessor  The coprocessor's control registers and its mailbox: "reg"
//                entry 0.
//   Sart         "reg" entry 0 of /arm-io/sart-ans.
//
// The interrupts, AIC numbers from "interrupts" of /arm-io/ans:
//   NvmeAic      The controller's line: the entry "nvme-interrupt-idx" names,
//                NvmeLine.
//   MailboxAic   The mailbox line "a message has come in": entry 2. In every
//                coprocessor node of the M4's tree the four mailbox lines come
//                first, as n+1, n, n+3, n+2; Linux calls n+3 "recv-not-empty".
//
typedef struct
{
    UINT64 Base;
    UINT64 Size;
} APPLE_MMIO_RANGE;

typedef struct
{
    APPLE_MMIO_RANGE Nvme;
    APPLE_MMIO_RANGE Coprocessor;
    APPLE_MMIO_RANGE Sart;
    UINT32           NvmeAic;
    UINT32           MailboxAic;
    BOOLEAN          SecureBar;     // "nvme-secure-bar" is there
    UINT32           NvmeEntry;     // which entry of "reg" Nvme starts at, from 0
    UINT32           NvmeLine;      // which value of "interrupts" NvmeAic is, from 0
} APPLE_ANS;

#define APPLE_ANS_MAILBOX_LINES    4   // the first values of "interrupts"
#define APPLE_ANS_MAILBOX_RECEIVE  2   // the one of "a message has come in"

//
// Reads the controller. With any status but RETURN_SUCCESS, *Ans is all 0 and
// no disk controller is described.
//
// RETURN_NOT_FOUND also when there is no /arm-io/ans or no /arm-io/sart-ans,
// when one of them has no "reg", or /arm-io/ans has no "interrupts" or no
// "nvme-interrupt-idx".
// RETURN_INVALID_PARAMETER also when a "reg" has no entry where one is read,
// "interrupts" is not a whole number of 32-bit values, or "nvme-interrupt-idx"
// names a mailbox line or a value past the last.
//
RETURN_STATUS AppleGetAns(IN CONST APPLE_BOOT_INFO *Info, OUT APPLE_ANS *Ans);

//
// SiliconNT: the version of the SART of the disk controller, which says how its
// registers are laid out (SiliconNT docs/findings/0071):
// "sart-version" of /arm-io/sart-ans, or 0 when that is missing and the node is
// compatible with "sart,t8015" (m1n1 v1.9.9, src/sart.c, sart_init()). The value
// is passed on as the tree has it: the driver refuses a version it does not know.
// With any status but RETURN_SUCCESS, *Version is 0 and no disk controller is
// described.
//
// RETURN_NOT_FOUND          No /arm-io/sart-ans; or no "sart-version" and not
//                           compatible with "sart,t8015".
// RETURN_INVALID_PARAMETER  "sart-version" is not one 32-bit value.
//
RETURN_STATUS AppleGetAnsSartVersion(IN CONST APPLE_BOOT_INFO *Info, OUT UINT32 *Version);

//
// SiliconNT: the controller's register in the power manager, the one a driver
// resets the controller with (SiliconNT docs/findings/0071). Four
// bytes. Only its address: nothing here reads or writes it. Found the way m1n1
// v1.9.9 finds it for pmgr_reset() (src/pmgr.c, src/pmgr.h, src/nvme.c):
//
//   The power manager is /arm-io/pmgr, or /arm-io/pmgr-child when /arm-io/pmgr is
//   compatible with "pmgr2,arch". Its "devices" is a table of 48-byte entries;
//   the controller's entry is the first one named "ANS", or else "ANS2" (16 bytes, the
//   name at byte 32), without the flag "virtual" (0x10 in byte 0). Its register
//   group is entry psreg_idx (byte 11) of "ps-regs", three 32-bit values each: an
//   entry of the power manager's "reg" and an offset into it. The register is
//
//     that "reg" entry (through "ranges" of /arm-io) + the offset
//       + die * the distance between dies + addr_offset (byte 10) * 8
//
//   Without "ps-regs" the table is "ps-groups", the group is the high 8 bits of
//   the 32-bit value at byte 16 of the entry and the last term its low 24 bits.
//   The die is bits 28-31 of the first value of "clock-gates" of /arm-io/ans;
//   when that is empty or missing, Ans->Nvme.Base divided by the distance between
//   dies. The distance is the 64-bit "die-stride" of the power manager. Without
//   it, a core on die n ("die-id" of /cpus/cpu<k>) and the core in the same place
//   on die 0 (bits 0-10 of "reg") are found, and the distance is how far apart
//   the first values of their "cpu-impl-reg" are, divided by n; 0 when no core is
//   off die 0.
//
// Ans is what AppleGetAns() read. With any status but RETURN_SUCCESS, *Pmgr is
// all 0 and no disk controller is described.
//
// RETURN_NOT_FOUND          No power manager node; it has no "reg", no "devices",
//                           or neither "ps-regs" nor "ps-groups" with a value; no
//                           entry named "ANS" or "ANS2". Without "die-stride": no
//                           /cpus; no core on die 0 in the place of the first core
//                           off die 0; one of the two has no "reg" or no
//                           "cpu-impl-reg".
// RETURN_INVALID_PARAMETER  "devices", "ps-regs" or "clock-gates" is not a whole
//                           number of entries; the entry's group is not in the
//                           table, or names an entry past the end of "reg";
//                           "die-stride" is not 64 bits; "die-id" or "reg" of a
//                           core is not 32 bits, "cpu-impl-reg" shorter than 64.
//
RETURN_STATUS AppleGetAnsPmgr(IN CONST APPLE_BOOT_INFO *Info, IN CONST APPLE_ANS *Ans, OUT APPLE_MMIO_RANGE *Pmgr);

//
// SiliconNT: a coprocessor and the hardware that belongs to it, whole: every
// register range and every interrupt line of one or more children of /arm-io, and
// the coprocessor's SRAM (SiliconNT docs/findings/0095). Nothing is picked out,
// merged or cut: which of it a driver uses is the driver's business.
//
// Ranges  The nodes one after the other, each in the order of its "reg", every
//         entry taken through "ranges" of /arm-io like AppleGetUartBase(); the SRAM
//         last. A range that overlaps an entry of "reg" of the power manager
//         (/arm-io/pmgr, and /arm-io/pmgr-child where there is one) is marked: it
//         is not the device's own. So is an entry of "reg" of size 0: it describes
//         no register (SiliconNT docs/findings/0095).
// Lines   AIC numbers, in the same order of nodes, each in the order of "interrupts".
//
// The strings point to constants of the library.
//
#define APPLE_DEVICE_MAX_RANGES  64
#define APPLE_DEVICE_MAX_LINES   64
#define APPLE_DEVICE_NO_ENTRY    MAX_UINT32

typedef enum
{
    AppleRangeOwn,          // the device's own registers
    AppleRangePowerManager, // overlaps the registers of the power manager
    AppleRangeEmpty         // an entry of "reg" of size 0
} APPLE_DEVICE_RANGE_KIND;

typedef struct
{
    CONST CHAR8             *Block; // the node it is from, or with APPLE_DEVICE_NO_ENTRY what it is
    UINT32                  Entry;  // which entry of "reg", from 0
    APPLE_MMIO_RANGE        Range;
    APPLE_DEVICE_RANGE_KIND Kind;
} APPLE_DEVICE_RANGE;

typedef struct
{
    CONST CHAR8 *Block;             // the node it is from
    UINT32      Entry;              // which value of "interrupts", from 0
    UINT32      Aic;
} APPLE_DEVICE_LINE;

typedef struct
{
    APPLE_DEVICE_RANGE Ranges[APPLE_DEVICE_MAX_RANGES];
    UINTN              RangeCount;
    APPLE_DEVICE_LINE  Lines[APPLE_DEVICE_MAX_LINES];
    UINTN              LineCount;
    RETURN_STATUS      SramStatus;      // RETURN_SUCCESS: the SRAM is the last of Ranges
    CONST CHAR8        *FailedNode;     // what could not be read: the path of the node...
    CONST CHAR8        *FailedProperty; // ...and the property; NULL: the node itself
} APPLE_DEVICE;

//
// MTP, the coprocessor of the keyboard and the trackpad: /arm-io/mtp, the DART of
// its memory accesses, /arm-io/dart-mtp, and its DockChannel,
// /arm-io/dockchannel-mtp. The SRAM, "mtp-sram", is the region of
// /chosen/carveout-memory-map ("region-id-...", base and size, two 64-bit values)
// that holds the start of the first segment of MTP's firmware (the first 64-bit
// value of "segment-ranges" of /arm-io/mtp, entries of 32 bytes) and does not
// overlap the DRAM ("dram-base" and "dram-size" of /chosen).
//
// With any status but RETURN_SUCCESS all of *Device but FailedNode and
// FailedProperty is 0 and the device is not described.
//
// RETURN_NOT_FOUND          One of the nodes, its "reg" or its "interrupts" is
//                           missing; or what AppleGetUartBase() needs of /arm-io.
// RETURN_INVALID_PARAMETER  A "reg" is not one or more whole entries; an
//                           "interrupts" is not one or more 32-bit values.
// RETURN_UNSUPPORTED        More ranges or lines than there is room for.
//
// Device->SramStatus when the device is read and the SRAM is not:
// RETURN_NOT_FOUND          "segment-ranges", the memory map, a region as above,
//                           "dram-base" or "dram-size" is missing.
// RETURN_INVALID_PARAMETER  "segment-ranges", "dram-base" or "dram-size" is there
//                           and of the wrong length.
// RETURN_UNSUPPORTED        No room for it in Ranges.
//
RETURN_STATUS AppleGetMtp(IN CONST APPLE_BOOT_INFO *Info, OUT APPLE_DEVICE *Device);

//
// SMC, the system management controller: /arm-io/smc. The SRAM, "smc-region", is
// what "region-base" and "region-size" of /arm-io/smc/iop-smc-nub say, 64-bit
// values, an address of the CPU.
//
// The statuses are those of AppleGetMtp(). SramStatus: RETURN_NOT_FOUND without the
// node or one of the two properties, RETURN_INVALID_PARAMETER when one is not 8
// bytes long, RETURN_UNSUPPORTED as above.
//
RETURN_STATUS AppleGetSmc(IN CONST APPLE_BOOT_INFO *Info, OUT APPLE_DEVICE *Device);

//
// The internal disk controller, whole: /arm-io/ans and the SART of its DMA,
// /arm-io/sart-ans. AppleGetAns() picks out of it what a driver must be told.
// /arm-io/sart-ans has no "interrupts" on the M4; it need not have any. There is
// no SRAM: SramStatus is RETURN_NOT_FOUND.
//
// The statuses are those of AppleGetMtp().
//
RETURN_STATUS AppleGetAnsDevice(IN CONST APPLE_BOOT_INFO *Info, OUT APPLE_DEVICE *Device);

#endif /* APPLEDTLIB_H */
