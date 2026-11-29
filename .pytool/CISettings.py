# @file
# Settings for stuart_update and stuart_ci_build: the host-based unit tests of
# SiliconNTPkg and AppleSiliconPkg, which each package's .ci.yaml names. Run with
#   stuart_update -c .pytool/CISettings.py -a X64 TOOL_CHAIN_TAG=GCC5
#   stuart_ci_build -c .pytool/CISettings.py -p SiliconNTPkg,AppleSiliconPkg \
#     -t NOOPT -a X64 TOOL_CHAIN_TAG=GCC5 -d HostUnitTestCompilerPlugin=run
#
# SPDX-License-Identifier: BSD-2-Clause-Patent
##
import os

from edk2toolext.invocables.edk2_ci_build import CiBuildSettingsManager
from edk2toolext.invocables.edk2_update import UpdateSettingsManager

WORKSPACE_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class Settings(CiBuildSettingsManager, UpdateSettingsManager):
    def GetPackagesSupported(self):
        return ("SiliconNTPkg", "AppleSiliconPkg")

    def GetArchitecturesSupported(self):
        return ("X64",)

    def GetTargetsSupported(self):
        return ("NOOPT",)

    def SetPackages(self, list_of_requested_packages):
        self.ActualPackages = list_of_requested_packages

    def SetArchitectures(self, list_of_requested_architectures):
        self.ActualArchitectures = list_of_requested_architectures

    def SetTargets(self, list_of_requested_target):
        self.ActualTargets = list_of_requested_target

    def GetActiveScopes(self):
        # cibuild: the CI plugins (it also brings iasl and uncrustify, which the
        # tests do not use); edk2-build: nasm, for BaseLib on X64;
        # host-based-test: the plugin that runs the tests
        return ("cibuild", "edk2-build", "host-based-test")

    def GetWorkspaceRoot(self):
        return WORKSPACE_ROOT

    def GetPackagesPath(self):
        return ("Platform", "Silicon/Apple", "MU_BASECORE", "Common/TIANO", "Silicon/ARM/TIANO")

    def GetDependencies(self):
        return []

    def GetName(self):
        return "SiliconNT"
