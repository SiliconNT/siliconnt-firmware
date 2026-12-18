/**
 * @file BootRamdiskHelperDxe.h
 * @author amarioguy (Arminder Singh)
 *
 * Boot RAMDisk Helper DXE Driver header file
 * @version 1.0
 * @date 2022-12-25
 *
 * @copyright Copyright (c) amarioguy (Arminder Singh), 2022.
 *
 */

#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/DebugLib.h>
#include <Library/AppleDTLib.h>
#include <Library/UefiBootManagerLib.h>
#include <Protocol/RamDisk.h>
