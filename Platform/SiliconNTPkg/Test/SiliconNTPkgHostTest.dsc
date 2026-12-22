## @file
# SiliconNTPkg DSC file used to build host-based unit tests.
#
# SPDX-License-Identifier: BSD-2-Clause-Patent
##

[Defines]
  PLATFORM_NAME           = SiliconNTPkgHostTest
  PLATFORM_GUID           = 6E3F5B0A-2C41-4C8E-9D2F-7A1B3C5D8E90
  PLATFORM_VERSION        = 0.1
  DSC_SPECIFICATION       = 0x00010005
  OUTPUT_DIRECTORY        = Build/SiliconNTPkg/HostTest
  SUPPORTED_ARCHITECTURES = X64
  BUILD_TARGETS           = NOOPT
  SKUID_IDENTIFIER        = DEFAULT

!include UnitTestFrameworkPkg/UnitTestFrameworkPkgHost.dsc.inc

[LibraryClasses]
  AppleDTLib|AppleSiliconPkg/Library/AppleDTLib/AppleDTLib.inf
  AppleTestTreeLib|AppleSiliconPkg/Test/Library/AppleTestTreeLib/AppleTestTreeLib.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  HobLib|MdePkg/Test/Mock/Library/Stub/StubHobLib/StubHobLib.inf
  PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf

[Components]
  SiliconNTPkg/Test/AcpiTablesHostTest/AcpiTablesHostTest.inf
  SiliconNTPkg/Test/VariableStoreHostTest/VariableStoreHostTest.inf
