/**
 * PrePi.c
 * 
 * Main implementation of SEC phase
 * 
 * PEI is not necessary in this implementation, so build up HOBs and jump right to DXE.
 * 
 * SPDX-License-Identifier: BSD-2-Clause-Patent
 * 
 */


#include "PrePi.h"
#include <Pi/PiBootMode.h>
#include <Pi/PiHob.h>
#include <PiDxe.h>
#include <PiPei.h>
#include <Library/ArmLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugAgentLib.h>
#include <Library/DebugLib.h>
#include <Library/HobLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/PeCoffLib.h>
#include <Library/PeCoffGetEntryPointLib.h>
#include <Library/PerformanceLib.h>
#include <Library/PrePiHobListPointerLib.h>
#include <Library/PrePiLib.h>
#include <Library/SerialPortLib.h>
#include <Library/AppleDTLib.h>

UINT32 InitializeUART(VOID);

VOID EFIAPI ProcessLibraryConstructorList(VOID);

//
// SiliconNT: keep a range the loader filled out of the hands of the DXE core.
// Type says what the operating system may do with it once it has taken over:
// boot services data may be reused, reserved memory must be left alone.
//
STATIC VOID ReserveLoaderRange(IN UINT64 Base, IN UINT64 Size, IN EFI_MEMORY_TYPE Type)
{
    UINT64 Start = Base & ~(UINT64)EFI_PAGE_MASK;
    UINT64 End   = ALIGN_VALUE(Base + Size, (UINT64)EFI_PAGE_SIZE);

    BuildMemoryAllocationHob(Start, End - Start, Type);
}

//
// SiliconNT: the boot disk image, if the loader put one into memory and named it
// in the device tree, also stays where it is. BootRamdiskHelperDxe registers that
// memory as a RAM disk; here it is only kept away from the DXE core's allocator.
//
// The range is reserved memory, not boot services data. Windows goes on using the
// disk after it has taken over: its loader finds the RAM disk node in the boot
// device path and hands the address to the kernel, which maps the memory as a
// disk. ACPI 6.6 section 5.2.26.2 asks for EFI reserved memory for a virtual disk
// range, and RamDiskDxe publishes the disk in the NFIT only when it finds it so.
//
// An entry that cannot be used stops the entry code, like a corrupt device tree.
// Going on would mean either handing the image's memory out as free memory or
// ending up in the UEFI Shell with the reason several hundred lines up the log.
//
STATIC VOID ReserveBootRamdisk(IN CONST APPLE_BOOT_INFO *Info)
{
    UINT64        Base;
    UINT64        Size;
    RETURN_STATUS Status;

    Status = AppleGetBootRamdisk(Info, &Base, &Size);
    if(Status == RETURN_NOT_FOUND) {
        DEBUG((EFI_D_INFO | EFI_D_LOAD, "No boot disk image: /chosen/memory-map has no RAMDisk entry\n"));
        return;
    }
    if(RETURN_ERROR(Status)) {
        DEBUG(
            (EFI_D_INFO | EFI_D_LOAD | EFI_D_ERROR,
            "PrePi: bad RAMDisk entry in /chosen/memory-map: base 0x%llx, size 0x%llx\n",
            Base, Size));
        DEBUG(
            (EFI_D_INFO | EFI_D_LOAD | EFI_D_ERROR,
            "It must be 16 bytes long, page aligned, not empty and inside memory (0x%llx, size 0x%llx); stopping here\n",
            Info->BootArgs->phys_base, Info->BootArgs->mem_size));
        CpuDeadLoop();
    }

    DEBUG((EFI_D_INFO | EFI_D_LOAD, "Boot disk image: 0x%llx (size 0x%llx)\n", Base, Size));
    ReserveLoaderRange(Base, Size, EfiReservedMemoryType);
}

//
// SiliconNT: the table of interrupt numbers m1n1 made at this boot (AppleDTLib.h,
// AppleGetAicToGic). Read here once to say in one line whether there is one, how
// many numbers it holds and its first and last pair; the code that describes
// devices to Windows reads it again. Its memory stays where the loader put it, as
// boot services data like the device tree: nothing needs it once Windows runs.
//
// A loader of an older build hands over no table, or one of another version.
// Without a table the firmware describes no device that needs an interrupt and
// boots as before.
//
STATIC VOID ReserveAicToGic(IN CONST APPLE_BOOT_INFO *Info)
{
    APPLE_AIC_TO_GIC Table;
    RETURN_STATUS    Status;

    Status = AppleGetAicToGic(Info, &Table);
    if(Status == RETURN_NOT_FOUND) {
        DEBUG((EFI_D_INFO | EFI_D_LOAD, "No AIC-to-GIC table: /chosen/memory-map has no AICToGIC entry\n"));
        return;
    }

    ReserveLoaderRange(Table.Base, Table.Size, EfiBootServicesData);

    if(RETURN_ERROR(Status)) {
        DEBUG(
            (EFI_D_INFO | EFI_D_LOAD | EFI_D_ERROR,
            "AIC-to-GIC table not used, going on without: base 0x%llx, version %u, not %u\n",
            Table.Base, Table.Version, APPLE_AIC_TO_GIC_VERSION));
        return;
    }
    DEBUG(
        (EFI_D_INFO | EFI_D_LOAD,
        "AIC-to-GIC table: 0x%llx, %u numbers, AIC %u is GIC %u ... AIC %u is GIC %u\n",
        Table.Base, Table.Count,
        Table.Aic[0], APPLE_AIC_TO_GIC_FIRST_GIC,
        Table.Aic[Table.Count - 1], APPLE_AIC_TO_GIC_FIRST_GIC + Table.Count - 1));
}

//
// SiliconNT: the table of the cores' MPIDRs the loader made at this boot
// (AppleDTLib.h, AppleGetCoreMpidr). MemoryPeim() has already read the cores
// through AppleGetCpus(), and the entry code has stopped there if the table
// could not be used. Its memory stays where the loader put it, as boot services
// data like the device tree: nothing needs it once Windows runs.
//
STATIC VOID ReserveCoreMpidr(IN CONST APPLE_BOOT_INFO *Info)
{
    APPLE_CORE_MPIDR Table;
    RETURN_STATUS    Status;

    Status = AppleGetCoreMpidr(Info, &Table);
    ASSERT_RETURN_ERROR(Status);

    ReserveLoaderRange(Table.Base, Table.Size, EfiBootServicesData);
    DEBUG((EFI_D_INFO | EFI_D_LOAD, "Table of MPIDRs: 0x%llx, %u cores\n", Table.Base, Table.Count));
}

//
// SiliconNT: the logo m1n1 copied from the screen (AppleDTLib.h, AppleGetBootLogo).
// Its memory stays where the loader put it, as boot services data like the table
// of interrupt numbers: the boot manager draws from it, and Windows gets a copy
// of its own.
//
// Without a logo the firmware boots as before, with text on the screen.
//
STATIC VOID ReserveBootLogo(IN CONST APPLE_BOOT_INFO *Info)
{
    APPLE_BOOT_LOGO Logo;
    RETURN_STATUS   Status;

    Status = AppleGetBootLogo(Info, &Logo);
    if(Status == RETURN_NOT_FOUND) {
        DEBUG((EFI_D_INFO | EFI_D_LOAD, "No logo: /chosen/memory-map has no BootLogo entry\n"));
        return;
    }

    ReserveLoaderRange(Logo.Base, Logo.Size, EfiBootServicesData);

    if(RETURN_ERROR(Status)) {
        DEBUG(
            (EFI_D_INFO | EFI_D_LOAD | EFI_D_ERROR,
            "Logo not used, going on without: base 0x%llx, size 0x%llx, version %u (this firmware reads %u), %u x %u pixels: %r\n",
            Logo.Base, Logo.Size, Logo.Header.Version, APPLE_BOOT_LOGO_VERSION,
            Logo.Header.Width, Logo.Header.Height, Status));
        return;
    }
    DEBUG(
        (EFI_D_INFO | EFI_D_LOAD,
        "Logo: 0x%llx, %u x %u pixels at %u, %u\n",
        Logo.Base, Logo.Header.Width, Logo.Header.Height, Logo.Header.X, Logo.Header.Y));
}

//
// SiliconNT: the file with the UEFI variables and the GUID of the partition it is
// on (AppleDTLib.h, AppleGetUefiVars). Their memory stays where the loader put it,
// as boot services data: the variable driver copies the variables into memory of
// its own, and nothing needs either once Windows runs.
//
// Without the file the firmware starts with no variables.
//
STATIC VOID ReserveUefiVars(IN CONST APPLE_BOOT_INFO *Info)
{
    UINT64 Base;
    UINT64 Size;

    if(RETURN_ERROR(AppleGetSiliconNTPartition(Info, &Base, &Size))) {
        DEBUG((EFI_D_INFO | EFI_D_LOAD, "Partition SILICONNT not known: /chosen/memory-map has no SiliconNTPartition entry\n"));
    } else {
        ReserveLoaderRange(Base, Size, EfiBootServicesData);
        DEBUG((EFI_D_INFO | EFI_D_LOAD, "Partition SILICONNT: %g\n", (EFI_GUID *)(UINTN)Base));
    }

    if(RETURN_ERROR(AppleGetUefiVars(Info, &Base, &Size))) {
        DEBUG((EFI_D_INFO | EFI_D_LOAD, "No variable file: /chosen/memory-map has no UEFIVars entry\n"));
    } else {
        ReserveLoaderRange(Base, Size, EfiBootServicesData);
        DEBUG((EFI_D_INFO | EFI_D_LOAD, "Variable file: 0x%llx (size 0x%llx)\n", Base, Size));
    }
}

//
// SiliconNT: the boot arguments and the Apple device tree stay where the loader
// put them. Tell everything that runs later where they are, and where the serial
// port is, 0 when there is none (AppleGetBootInfo() in AppleDTLib reads this HOB;
// so do the serial port libraries of the DXE phase).
//
// Called before MemoryPeim(), which reads the device registers and the cores
// from the device tree through this HOB.
//
STATIC VOID PublishBootInfo(IN struct boot_args *BootArgs, OUT APPLE_BOOT_INFO *Info)
{
    RETURN_STATUS Status;

    Info->BootArgs       = BootArgs;
    Info->DeviceTree     = (dt_node_t *)((UINTN)BootArgs->devtree - BootArgs->virt_base + BootArgs->phys_base);
    Info->DeviceTreeSize = BootArgs->devtree_size;

    // EarlySetup() has read the same tree with the same result, or it would have stopped
    Status = AppleGetUartBase(Info, &Info->UartBase);
    if(RETURN_ERROR(Status) && Status != RETURN_NOT_FOUND) {
        DEBUG((EFI_D_INFO | EFI_D_LOAD | EFI_D_ERROR, "PrePi: /arm-io/uart0 of the device tree cannot be read any more; stopping here\n"));
        CpuDeadLoop();
    }

    DEBUG(
        (EFI_D_INFO | EFI_D_LOAD,
        "Boot arguments: 0x%p, device tree: 0x%p (size 0x%x), serial port: 0x%llx\n",
        Info->BootArgs, Info->DeviceTree, Info->DeviceTreeSize, Info->UartBase));

    BuildGuidDataHob(&gAppleSiliconPkgBootInfoHobGuid, Info, sizeof(*Info));
}

//
// SiliconNT: reserve the boot arguments, the device tree, the table of interrupt
// numbers, the table of MPIDRs, the logo, what belongs to the UEFI variables and
// the boot disk image.
//
STATIC VOID ReserveLoaderRanges(IN CONST APPLE_BOOT_INFO *Info)
{
    ReserveLoaderRange((UINTN)Info->BootArgs, sizeof(struct boot_args), EfiBootServicesData);
    ReserveLoaderRange((UINTN)Info->DeviceTree, Info->DeviceTreeSize, EfiBootServicesData);
    ReserveAicToGic(Info);
    ReserveCoreMpidr(Info);
    ReserveBootLogo(Info);
    ReserveUefiVars(Info);
    ReserveBootRamdisk(Info);
}

VOID Main(IN VOID *StackBase, IN UINTN StackSize, IN VOID *BootArgsPtr, IN UINT64 UefiMemoryBase)
{
    EFI_HOB_HANDOFF_INFO_TABLE  *HobList;
    EFI_STATUS Status;
    APPLE_BOOT_INFO BootInfo;

    UINTN UefiMemoryLength = FixedPcdGet32(PcdSystemMemoryUefiRegionSize);

    DEBUG(
      (EFI_D_INFO | EFI_D_LOAD,
       "UEFI Memory Base = 0x%llx, Size = 0x%llx, Stack Base = 0x%p, Stack "
       "Size = 0x%llx\n",
       UefiMemoryBase, UefiMemoryLength, StackBase, StackSize));

    DEBUG((EFI_D_INFO | EFI_D_LOAD, "Setting up DXE Hand-Off Blocks.\n"));

    HobList = HobConstructor(
        (VOID *)UefiMemoryBase,
        UefiMemoryLength,
        (VOID *)UefiMemoryBase,
        StackBase
    );

    PrePeiSetHobList(HobList);

    PublishBootInfo((struct boot_args *)BootArgsPtr, &BootInfo);

    //set up memory HOBs
    DEBUG((EFI_D_INFO | EFI_D_LOAD, "Invalidating data cache.\n"));

    InvalidateDataCacheRange((VOID *)(UINTN)PcdGet64(PcdFdBaseAddress), PcdGet32(PcdFdSize));    

    DEBUG(
        (EFI_D_INFO | EFI_D_LOAD, 
        "Beginning memory hand off block setup.\n"));
    Status = MemoryPeim(UefiMemoryBase, UefiMemoryLength);
    if(EFI_ERROR(Status))
    {
        DEBUG(
            (DEBUG_ERROR | DEBUG_INFO | DEBUG_LOAD,
            "PrePi: Memory setup failed! Status: 0x%llx \n",
            Status)
            );
        DEBUG(
            (DEBUG_ERROR | DEBUG_INFO | DEBUG_LOAD,
            "Looping forever, check serial log for failure point\n")
            );
        DEBUG(
            (DEBUG_ERROR | DEBUG_INFO | DEBUG_LOAD,
            "Issue reboot command through hypervisor shell, JTAG interface, or send VDM command to reboot\n")
            );
        CpuDeadLoop();
    }

    ReserveLoaderRanges(&BootInfo);

    //set up stack and CPU HOBs
    DEBUG((EFI_D_INFO | EFI_D_LOAD, "Building up Stack/CPU HOBs\n"));
    DEBUG((EFI_D_INFO | EFI_D_LOAD, "Stack Base: 0x%llx, Stack Size: 0x%llx\n", (UINT64)StackBase, StackSize));
    BuildStackHob((UINT64)StackBase, StackSize);
    BuildCpuHob(ArmGetPhysicalAddressBits(), PcdGet8(PcdPrePiCpuIoSize));

    DEBUG((EFI_D_INFO | EFI_D_LOAD, "Setting boot mode to default settings...\n"));
    SetBootMode(BOOT_WITH_DEFAULT_SETTINGS);

    DEBUG((EFI_D_INFO | EFI_D_LOAD, "Starting PlatformPeim\n"));
    Status = PlatformPeim();
    ASSERT_EFI_ERROR(Status);

    // SEC phase needs to run library constructors by hand.
    ProcessLibraryConstructorList();

    // Assume the FV that contains the PI (our code) also contains a compressed
    // FV.
    DEBUG((DEBUG_INFO, "Decompressing FV...\n"));
    Status = DecompressFirstFv();
    ASSERT_EFI_ERROR(Status);

    // Load the DXE Core and transfer control to it
    DEBUG(
        (EFI_D_INFO | EFI_D_LOAD,
        "Loading DXE Core now\n")
        );
    Status = LoadDxeCoreFromFv(NULL, 0);
    ASSERT_EFI_ERROR(Status);
    
    //if we reach here, something has *seriously* gone wrong
    CpuDeadLoop();
}

VOID CEntryPoint(IN VOID *StackBase, IN UINTN StackSize, IN VOID *BootArgsPtr, IN UINT64 UefiMemoryBase)
{
    Main(StackBase, StackSize, BootArgsPtr, UefiMemoryBase);
    //DXE Core should not return, if it does, something is *very* wrong
    ASSERT(FALSE);
}


UINT32 InitializeUART(VOID)
{
    SerialPortInitialize();
    DEBUG(
        (EFI_D_INFO | EFI_D_LOAD, 
        "Apple Silicon Project Mu Firmware (arm64/arm64e)\n")
        );
    DEBUG((EFI_D_INFO | EFI_D_LOAD, "If you can see this message, UART works\n"));
    DEBUG((EFI_D_INFO | EFI_D_LOAD, "FD Base Address - 0x%llx\n", PcdGet64(PcdFdBaseAddress)));
    DEBUG((EFI_D_INFO | EFI_D_LOAD, "FV Base Address - 0x%llx\n", PcdGet64(PcdFvBaseAddress)));
    return EFI_SUCCESS;
}

//borrowed from ArmVirtPkg/PrePi/PrePi.c
VOID
RelocatePeCoffImage (
  IN  EFI_PEI_FV_HANDLE         FwVolHeader,
  IN  PE_COFF_LOADER_READ_FILE  ImageRead
  )
{
  EFI_PEI_FILE_HANDLE           FileHandle;
  VOID                          *SectionData;
  PE_COFF_LOADER_IMAGE_CONTEXT  ImageContext;
  EFI_STATUS                    Status;

  FileHandle = NULL;
  Status     = FfsFindNextFile (
                 EFI_FV_FILETYPE_SECURITY_CORE,
                 FwVolHeader,
                 &FileHandle
                 );
  ASSERT_EFI_ERROR (Status);

  Status = FfsFindSectionData (EFI_SECTION_PE32, FileHandle, &SectionData);
  if (EFI_ERROR (Status)) {
    Status = FfsFindSectionData (EFI_SECTION_TE, FileHandle, &SectionData);
  }

  ASSERT_EFI_ERROR (Status);

  ZeroMem (&ImageContext, sizeof ImageContext);

  ImageContext.Handle    = (EFI_HANDLE)SectionData;
  ImageContext.ImageRead = ImageRead;
  PeCoffLoaderGetImageInfo (&ImageContext);

  if (ImageContext.ImageAddress != (UINTN)SectionData) {
    ImageContext.ImageAddress = (UINTN)SectionData;
    PeCoffLoaderRelocateImage (&ImageContext);
  }
}