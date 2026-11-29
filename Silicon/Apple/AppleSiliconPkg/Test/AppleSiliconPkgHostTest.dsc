## @file
# AppleSiliconPkg DSC file used to build host-based unit tests.
#
# SPDX-License-Identifier: BSD-2-Clause-Patent
##

[Defines]
  PLATFORM_NAME           = AppleSiliconPkgHostTest
  PLATFORM_GUID           = 7D2E4A90-1B6C-4F38-8E5D-3A9C0B7F2E61
  PLATFORM_VERSION        = 0.1
  DSC_SPECIFICATION       = 0x00010005
  OUTPUT_DIRECTORY        = Build/AppleSiliconPkg/HostTest
  SUPPORTED_ARCHITECTURES = X64
  BUILD_TARGETS           = NOOPT
  SKUID_IDENTIFIER        = DEFAULT

!include UnitTestFrameworkPkg/UnitTestFrameworkPkgHost.dsc.inc

[LibraryClasses]
  AppleTestTreeLib|AppleSiliconPkg/Test/Library/AppleTestTreeLib/AppleTestTreeLib.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  HobLib|MdePkg/Test/Mock/Library/Stub/StubHobLib/StubHobLib.inf
  PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf

[Components]
  #
  # The tests use UnitTestLib, not GoogleTest: STATIC stays static, as in the
  # firmware (UnitTestFrameworkPkgHost.dsc.inc defines it away for GoogleTest).
  #
  AppleSiliconPkg/Test/AppleDTLibHostTest/AppleDTLibHostTest.inf {
    <BuildOptions>
      GCC:*_*_*_CC_FLAGS = -UGOOGLETEST_HOST_UNIT_TEST_BUILD
  }
  AppleSiliconPkg/Test/AppleUartSerialPortLibHostTest/AppleUartSerialPortLibHostTest.inf {
    <BuildOptions>
      GCC:*_*_*_CC_FLAGS = -UGOOGLETEST_HOST_UNIT_TEST_BUILD
  }
