/** @file
  The SMBIOS tables of the machine the firmware runs on: firmware (Type 0), system
  (1), baseboard (2), chassis (3), processor (4), memory (16, 17, 19) and boot
  status (32), in the format of DSP0134. Each record is put together at boot from
  the Apple device tree, MIDR_EL1 and the PCDs the build sets (SiliconNT
  docs/design/firmware.md, "SMBIOS").

  A string the device tree does not have gets string number 0. A field with no
  verified source holds what DSP0134 gives for "unknown". The records have the
  fields of SMBIOS 3.3, the version Mu's SmbiosDxe puts in the entry point
  (PcdSmbiosVersion).

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <IndustryStandard/SmBios.h>
#include <Protocol/Smbios.h>

#include <Library/AppleDTLib.h>
#include <Library/ArmLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include "MachineUuid.h"

//
// The strings of one record, numbered from 1 in the order they are added. No
// record here has more than four.
//
typedef struct {
  CONST CHAR8    *Text[4];
  UINTN          Count;
} RECORD_STRINGS;

STATIC EFI_SMBIOS_PROTOCOL  *mSmbios;

/**
  Adds a string to the strings of a record.

  @return  The number of the string in the record, or 0 when Text is NULL: the
           field then has no string.
**/
STATIC
SMBIOS_TABLE_STRING
AddString (
  IN OUT RECORD_STRINGS  *Strings,
  IN     CONST CHAR8     *Text
  )
{
  if (Text == NULL) {
    return 0;
  }

  ASSERT (Strings->Count < ARRAY_SIZE (Strings->Text));
  Strings->Text[Strings->Count] = Text;
  Strings->Count++;
  return (SMBIOS_TABLE_STRING)Strings->Count;
}

/**
  Adds a record to the SMBIOS tables: Header->Length bytes from Header, then the
  strings, each ending with a zero, then one more zero (DSP0134 6.1.3).

  @param[in]  Header   The formatted part of the record.
  @param[in]  Strings  Its strings.
  @param[out] Handle   The handle of the record. Optional.
**/
STATIC
EFI_STATUS
AddRecord (
  IN  EFI_SMBIOS_TABLE_HEADER  *Header,
  IN  CONST RECORD_STRINGS     *Strings,
  OUT EFI_SMBIOS_HANDLE        *Handle  OPTIONAL
  )
{
  EFI_STATUS         Status;
  UINT8              *Record;
  UINT8              *End;
  UINTN              Size;
  UINTN              Index;
  EFI_SMBIOS_HANDLE  NewHandle;

  //
  // Two zeros at the end: a record without strings needs both, one with strings
  // only the first.
  //
  Size = Header->Length + 2;
  for (Index = 0; Index < Strings->Count; Index++) {
    Size += AsciiStrSize (Strings->Text[Index]);
  }

  Record = AllocateZeroPool (Size);
  if (Record == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  CopyMem (Record, Header, Header->Length);
  End = Record + Header->Length;
  for (Index = 0; Index < Strings->Count; Index++) {
    CopyMem (End, Strings->Text[Index], AsciiStrSize (Strings->Text[Index]));
    End += AsciiStrSize (Strings->Text[Index]);
  }

  NewHandle = SMBIOS_HANDLE_PI_RESERVED;
  Status    = mSmbios->Add (mSmbios, gImageHandle, &NewHandle, (EFI_SMBIOS_TABLE_HEADER *)Record);
  FreePool (Record);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "SmbiosInfoDxe: cannot add the table of type %u: %r\n", Header->Type, Status));
    return Status;
  }

  if (Handle != NULL) {
    *Handle = NewHandle;
  }

  return EFI_SUCCESS;
}

/**
  The firmware (Type 0): its vendor, version and release date, which the build
  sets from the commit of the firmware repository.
**/
STATIC
EFI_STATUS
AddFirmware (
  VOID
  )
{
  SMBIOS_TABLE_TYPE0  Record;
  RECORD_STRINGS      Strings;
  CHAR8               Vendor[FixedPcdGetSize (PcdFirmwareVendor) / sizeof (CHAR16)];
  CHAR8               Version[FixedPcdGetSize (PcdFirmwareVersionString) / sizeof (CHAR16)];
  CHAR8               Date[FixedPcdGetSize (PcdFirmwareReleaseDateString) / sizeof (CHAR16)];

  //
  // The PCDs hold UCS-2 and the text is ASCII, which SMBIOS takes as it is.
  //
  UnicodeStrToAsciiStrS (FixedPcdGetPtr (PcdFirmwareVendor), Vendor, sizeof (Vendor));
  UnicodeStrToAsciiStrS (FixedPcdGetPtr (PcdFirmwareVersionString), Version, sizeof (Version));
  UnicodeStrToAsciiStrS (FixedPcdGetPtr (PcdFirmwareReleaseDateString), Date, sizeof (Date));

  ZeroMem (&Record, sizeof (Record));
  ZeroMem (&Strings, sizeof (Strings));
  Record.Hdr.Type        = SMBIOS_TYPE_BIOS_INFORMATION;
  Record.Hdr.Length      = sizeof (Record);
  Record.Vendor          = AddString (&Strings, Vendor);
  Record.BiosVersion     = AddString (&Strings, Version);
  Record.BiosReleaseDate = AddString (&Strings, Date);

  //
  // BIOS Starting Address Segment stays 0: UEFI firmware has none. From 16 MiB on
  // the size of the image goes in Extended Firmware ROM Size, in MiB rounded up.
  //
  STATIC_ASSERT (FixedPcdGet32 (PcdFdSize) >= SIZE_16MB, "Firmware ROM Size is written for an image of 16 MiB or more");
  Record.BiosSize              = 0xFF;
  Record.ExtendedBiosSize.Size = (FixedPcdGet32 (PcdFdSize) + SIZE_1MB - 1) / SIZE_1MB;
  Record.ExtendedBiosSize.Unit = 0;

  //
  // Bits 3-0 of the characteristics are 0 and at least one of bits 31-4 is 1
  // (DSP0134 appendix A 4.1.5): the boot device can be selected. Extension byte
  // 1: ACPI. Extension byte 2: Enable Targeted Content Distribution, without which
  // mssmbios.sys copies no strings of Type 0, 1 and 2 into the registry, and UEFI.
  //
  Record.BiosCharacteristics.SelectableBootIsSupported = 1;
  Record.BIOSCharacteristicsExtensionBytes[0]          = BIT0;
  Record.BIOSCharacteristicsExtensionBytes[1]          = BIT2 | BIT3;

  //
  // No major and minor release, and no embedded controller firmware updated in the field.
  //
  Record.SystemBiosMajorRelease                 = 0xFF;
  Record.SystemBiosMinorRelease                 = 0xFF;
  Record.EmbeddedControllerFirmwareMajorRelease = 0xFF;
  Record.EmbeddedControllerFirmwareMinorRelease = 0xFF;

  return AddRecord (&Record.Hdr, &Strings, NULL);
}

/**
  The system (Type 1): maker, model, serial number, SKU and the UUID macOS
  reports.
**/
STATIC
EFI_STATUS
AddSystem (
  IN CONST APPLE_MACHINE_INFO  *Machine
  )
{
  EFI_STATUS          Status;
  SMBIOS_TABLE_TYPE1  Record;
  RECORD_STRINGS      Strings;
  CHAR8               *Sku;
  UINTN               ModelNumberLength;

  ZeroMem (&Record, sizeof (Record));
  ZeroMem (&Strings, sizeof (Strings));

  //
  // Without one of the two values the UUID stays all zero: the system has none
  // (DSP0134 7.2.1).
  //
  if ((Machine->UniqueChipId != 0) && (Machine->ChipId != 0)) {
    Status = MachineUuid (Machine->UniqueChipId, Machine->ChipId, &Record.Uuid);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "SmbiosInfoDxe: cannot work out the UUID of the machine: %r\n", Status));
      return Status;
    }
  }

  //
  // The SKU is "model-number" followed by "region-info": "MW2U3" and "CH/A" make
  // "MW2U3CH/A". Without one of them there is none.
  //
  Sku = NULL;
  if ((Machine->ModelNumber != NULL) && (Machine->RegionInfo != NULL)) {
    ModelNumberLength = AsciiStrLen (Machine->ModelNumber);
    Sku               = AllocatePool (ModelNumberLength + AsciiStrSize (Machine->RegionInfo));
    if (Sku == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }

    CopyMem (Sku, Machine->ModelNumber, ModelNumberLength);
    CopyMem (Sku + ModelNumberLength, Machine->RegionInfo, AsciiStrSize (Machine->RegionInfo));
  }

  Record.Hdr.Type     = SMBIOS_TYPE_SYSTEM_INFORMATION;
  Record.Hdr.Length   = sizeof (Record);
  Record.Manufacturer = AddString (&Strings, Machine->Manufacturer);
  Record.ProductName  = AddString (&Strings, Machine->Model);
  Record.SerialNumber = AddString (&Strings, Machine->SerialNumber);
  Record.SKUNumber    = AddString (&Strings, Sku);
  //
  // The device tree holds no reason for the power-up.
  //
  Record.WakeUpType = SystemWakeupTypeUnknown;

  Status = AddRecord (&Record.Hdr, &Strings, NULL);
  if (Sku != NULL) {
    FreePool (Sku);
  }

  return Status;
}

/**
  The chassis (Type 3) and the baseboard in it (Type 2).
**/
STATIC
EFI_STATUS
AddChassisAndBoard (
  IN CONST APPLE_MACHINE_INFO  *Machine
  )
{
  EFI_STATUS          Status;
  SMBIOS_TABLE_TYPE3  Chassis;
  SMBIOS_TABLE_TYPE2  Board;
  RECORD_STRINGS      Strings;
  EFI_SMBIOS_HANDLE   ChassisHandle;

  ZeroMem (&Chassis, sizeof (Chassis));
  ZeroMem (&Strings, sizeof (Strings));
  Chassis.Hdr.Type = SMBIOS_TYPE_SYSTEM_ENCLOSURE;
  //
  // No contained elements: the byte after their count and record length is SKU
  // Number, which is 0, no string, and the last field of SMBIOS 3.3.
  //
  Chassis.Hdr.Length   = OFFSET_OF (SMBIOS_TABLE_TYPE3, ContainedElements) + sizeof (SMBIOS_TABLE_STRING);
  Chassis.Manufacturer = AddString (&Strings, Machine->Manufacturer);
  //
  // A lid sensor makes it a laptop. Without one the device tree says nothing about
  // the case.
  //
  Chassis.Type             = Machine->HasLidSensor ? MiscChassisTypeLapTop : MiscChassisTypeUnknown;
  Chassis.BootupState      = ChassisStateUnknown;
  Chassis.PowerSupplyState = ChassisStateUnknown;
  Chassis.ThermalState     = ChassisStateUnknown;
  Chassis.SecurityStatus   = ChassisSecurityStatusUnknown;
  Status                   = AddRecord (&Chassis.Hdr, &Strings, &ChassisHandle);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ZeroMem (&Board, sizeof (Board));
  ZeroMem (&Strings, sizeof (Strings));
  Board.Hdr.Type = SMBIOS_TYPE_BASEBOARD_INFORMATION;
  //
  // No contained objects: the record ends before their handles.
  //
  Board.Hdr.Length              = OFFSET_OF (SMBIOS_TABLE_TYPE2, ContainedObjectHandles);
  Board.Manufacturer            = AddString (&Strings, Machine->Manufacturer);
  Board.ProductName             = AddString (&Strings, Machine->TargetType);
  Board.SerialNumber            = AddString (&Strings, Machine->BoardSerialNumber);
  Board.FeatureFlag.Motherboard = 1;
  Board.ChassisHandle           = ChassisHandle;
  Board.BoardType               = BaseBoardTypeMotherBoard;
  return AddRecord (&Board.Hdr, &Strings, NULL);
}

/**
  The processor (Type 4): one, holding every core of /cpus.

  @param[in] Machine    What the device tree says about the machine.
  @param[in] CoreCount  The number of cores in /cpus.
**/
STATIC
EFI_STATUS
AddProcessor (
  IN CONST APPLE_MACHINE_INFO  *Machine,
  IN UINTN                     CoreCount
  )
{
  SMBIOS_TABLE_TYPE4  Record;
  RECORD_STRINGS      Strings;
  UINT32              Midr;

  ZeroMem (&Record, sizeof (Record));
  ZeroMem (&Strings, sizeof (Strings));
  Record.Hdr.Type = SMBIOS_TYPE_PROCESSOR_INFORMATION;
  //
  // SMBIOS 3.3 ends with Thread Count 2.
  //
  Record.Hdr.Length            = OFFSET_OF (SMBIOS_TABLE_TYPE4, ThreadEnabled);
  Record.Socket                = AddString (&Strings, "SoC");
  Record.ProcessorType         = CentralProcessor;
  Record.ProcessorManufacturer = AddString (&Strings, Machine->Manufacturer);
  Record.ProcessorVersion      = AddString (&Strings, Machine->SocName);

  //
  // Without the Arm64 SoC ID characteristic the first DWORD of Processor ID is
  // MIDR_EL1, here of the boot core, and the second 0 (DSP0134 7.5.3.3).
  //
  Midr = (UINT32)ArmReadMidr ();
  CopyMem (&Record.ProcessorId, &Midr, sizeof (Midr));

  //
  // The family the way Mu's SmbiosGetProcessorFamily2() reads MIDR_EL1: an
  // Architecture field of 8 or more is Armv8, lower values older ones.
  //
  Record.ProcessorFamily  = ProcessorFamilyIndicatorFamily2;
  Record.ProcessorFamily2 = (((Midr >> 16) & 0xF) < 8) ? ProcessorFamilyARM : ProcessorFamilyARMv8;

  //
  // The highest step of the cores, from kHz to MHz; 0 when the device tree has
  // none. The tree holds no current speed and no external clock: they stay 0.
  //
  Record.MaxSpeed = (UINT16)(Machine->CpuMaxKhz / 1000);

  //
  // Socket populated, processor enabled. Upgrade: none, the processor is part of
  // the SoC. No Type 7: the caches are inside the processor (DSP0134 appendix A
  // 4.5.1).
  //
  Record.Status           = 0x41;
  Record.ProcessorUpgrade = ProcessorUpgradeNone;
  Record.L1CacheHandle    = 0xFFFF;
  Record.L2CacheHandle    = 0xFFFF;
  Record.L3CacheHandle    = 0xFFFF;

  //
  // One thread a core.
  //
  Record.CoreCount         = (UINT8)CoreCount;
  Record.EnabledCoreCount  = (UINT8)CoreCount;
  Record.ThreadCount       = (UINT8)CoreCount;
  Record.CoreCount2        = (UINT16)CoreCount;
  Record.EnabledCoreCount2 = (UINT16)CoreCount;
  Record.ThreadCount2      = (UINT16)CoreCount;

  //
  // 64-bit capable (AArch64), multi-core, execute protection (the execute-never
  // bits of Armv8-A), enhanced virtualization (the cores have EL2, where the EL2
  // layer runs) and power/performance control (the performance domains of the
  // cores have several steps).
  //
  Record.ProcessorCharacteristics = BIT2 | BIT3 | BIT5 | BIT6 | BIT7;

  return AddRecord (&Record.Hdr, &Strings, NULL);
}

/**
  The memory: an array on the system board (Type 16) with one device (Type 17),
  mapped at one range (Type 19). All three describe the whole DRAM, "dram-base"
  and "dram-size" of /chosen, including what m1n1 and the EL2 layer take.

  Macs have far less memory than the 2 TiB and 4 TiB from which Type 16 and Type 19
  need their extended fields.
**/
STATIC
EFI_STATUS
AddMemory (
  IN CONST APPLE_MACHINE_INFO  *Machine
  )
{
  EFI_STATUS           Status;
  SMBIOS_TABLE_TYPE16  Array;
  SMBIOS_TABLE_TYPE17  Device;
  SMBIOS_TABLE_TYPE19  Range;
  RECORD_STRINGS       Strings;
  EFI_SMBIOS_HANDLE    ArrayHandle;
  UINT64               SizeInMb;

  ZeroMem (&Array, sizeof (Array));
  ZeroMem (&Strings, sizeof (Strings));
  Array.Hdr.Type                     = SMBIOS_TYPE_PHYSICAL_MEMORY_ARRAY;
  Array.Hdr.Length                   = sizeof (Array);
  Array.Location                     = MemoryArrayLocationSystemBoard;
  Array.Use                          = MemoryArrayUseSystemMemory;
  Array.MemoryErrorCorrection        = MemoryErrorCorrectionUnknown;
  Array.MaximumCapacity              = (UINT32)(Machine->DramSize / SIZE_1KB);
  Array.MemoryErrorInformationHandle = 0xFFFE;
  Array.NumberOfMemoryDevices        = 1;
  Status                             = AddRecord (&Array.Hdr, &Strings, &ArrayHandle);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ZeroMem (&Device, sizeof (Device));
  Device.Hdr.Type = SMBIOS_TYPE_MEMORY_DEVICE;
  //
  // SMBIOS 3.3 ends with Extended Configured Memory Speed.
  //
  Device.Hdr.Length                   = OFFSET_OF (SMBIOS_TABLE_TYPE17, Pmic0ManufacturerID);
  Device.MemoryArrayHandle            = ArrayHandle;
  Device.MemoryErrorInformationHandle = 0xFFFE;
  Device.TotalWidth                   = 0xFFFF;
  Device.DataWidth                    = 0xFFFF;
  //
  // In MiB; from 32 GiB - 1 MiB on in Extended Size (DSP0134 7.18.5).
  //
  SizeInMb = Machine->DramSize / SIZE_1MB;
  if (SizeInMb < 0x7FFF) {
    Device.Size = (UINT16)SizeInMb;
  } else {
    Device.Size         = 0x7FFF;
    Device.ExtendedSize = (UINT32)SizeInMb;
  }

  Device.FormFactor    = MemoryFormFactorUnknown;
  Device.DeviceLocator = AddString (&Strings, "DRAM");
  Device.MemoryType    = ((Machine->DramType != NULL) && (AsciiStrCmp (Machine->DramType, "LPDDR5") == 0))
                         ? MemoryTypeLpddr5 : MemoryTypeUnknown;
  Device.TypeDetail.Unknown = 1;
  Device.Manufacturer       = AddString (&Strings, Machine->DramVendor);
  //
  // DRAM, all of it volatile: no non-volatile, cache or logical part.
  //
  Device.MemoryTechnology                                   = MemoryTechnologyDram;
  Device.MemoryOperatingModeCapability.Bits.VolatileMemory = 1;
  Device.VolatileSize                                       = Machine->DramSize;
  Status                                                    = AddRecord (&Device.Hdr, &Strings, NULL);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  ZeroMem (&Range, sizeof (Range));
  ZeroMem (&Strings, sizeof (Strings));
  Range.Hdr.Type          = SMBIOS_TYPE_MEMORY_ARRAY_MAPPED_ADDRESS;
  Range.Hdr.Length        = sizeof (Range);
  Range.StartingAddress   = (UINT32)(Machine->DramBase / SIZE_1KB);
  Range.EndingAddress     = (UINT32)((Machine->DramBase + Machine->DramSize) / SIZE_1KB - 1);
  Range.MemoryArrayHandle = ArrayHandle;
  Range.PartitionWidth    = 1;
  return AddRecord (&Range.Hdr, &Strings, NULL);
}

/**
  The boot status (Type 32): no error found.
**/
STATIC
EFI_STATUS
AddBootStatus (
  VOID
  )
{
  SMBIOS_TABLE_TYPE32  Record;
  RECORD_STRINGS       Strings;

  ZeroMem (&Record, sizeof (Record));
  ZeroMem (&Strings, sizeof (Strings));
  Record.Hdr.Type   = SMBIOS_TYPE_SYSTEM_BOOT_INFORMATION;
  Record.Hdr.Length = sizeof (Record);
  Record.BootStatus = BootInformationStatusNoError;
  return AddRecord (&Record.Hdr, &Strings, NULL);
}

EFI_STATUS
EFIAPI
SmBiosTableDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS          Status;
  APPLE_BOOT_INFO     *Info;
  APPLE_MACHINE_INFO  Machine;
  APPLE_CPU           Cpus[APPLE_MAX_CPUS];
  UINTN               CpuCount;

  //
  // The dependency expression waits for the protocol.
  //
  Status = gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&mSmbios);
  ASSERT_EFI_ERROR (Status);

  //
  // The entry code has stopped already on a tree that does not list the cores
  // (MemoryInitPeiLib), so a failure here is not expected.
  //
  Info   = AppleGetBootInfo ();
  Status = AppleGetCpus (Info, Cpus, &CpuCount);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "SmbiosInfoDxe: cannot read the cores from /cpus in the device tree: %r. No SMBIOS tables.\n", Status));
    return EFI_DEVICE_ERROR;
  }

  AppleGetMachineInfo (Info, &Machine);

  Status = AddFirmware ();
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = AddSystem (&Machine);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = AddChassisAndBoard (&Machine);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = AddProcessor (&Machine, CpuCount);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = AddMemory (&Machine);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  return AddBootStatus ();
}
