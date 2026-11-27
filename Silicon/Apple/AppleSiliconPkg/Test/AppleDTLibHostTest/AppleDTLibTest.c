/** @file
  Host test of what Library/AppleDTLib reads from the device tree: builds the tree
  of the M4 MacBook Pro (M4Tree.h) and a few others in memory and checks what the
  functions make of them. Run it with ./run.sh.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "M4Tree.h"

// The M4 MacBook Pro with Edits, built
STATIC VOID BuildM4(IN CONST TEST_EDIT *Edits, IN UINTN EditCount)
{
    TEST_MACHINE Machine = mM4;

    Machine.Edits     = Edits;
    Machine.EditCount = EditCount;
    BuildMachine(&Machine);
}

#define BUILD_M4(...) \
    do { \
        CONST TEST_EDIT Edits[] = { __VA_ARGS__ }; \
        BuildM4(Edits, ARRAY_SIZE(Edits)); \
    } while(0)

//
// The cores: number, MPIDR, performance class, boot core, one character each
//
STATIC VOID CheckCpus(IN CONST CHAR8 *What, IN CONST TEST_MACHINE *Machine, IN CONST CHAR8 *Expected)
{
    APPLE_CPU     Cpus[APPLE_MAX_CPUS];
    UINTN         Count = 0;
    UINTN         Index;
    CHAR8         Text[1024] = "";
    UINTN         Used = 0;
    RETURN_STATUS Status;

    BuildMachine(Machine);
    Status = AppleGetCpus(BuiltTree(), Cpus, &Count);
    for(Index = 0; Index < Count; Index++) {
        Used += snprintf(Text + Used, sizeof(Text) - Used, "%u %llx %c%s ", (unsigned)Cpus[Index].Number, (unsigned long long)Cpus[Index].Mpidr,
                         Cpus[Index].Class == AppleCpuPerformance ? 'P' : 'E', Cpus[Index].Boot ? " boot" : "");
    }
    if(!Expect(Status == RETURN_SUCCESS && strcmp(Text, Expected) == 0, What)) {
        printf("      status 0x%llx: %s\n", (unsigned long long)Status, Text);
    }
}

STATIC VOID CheckMachine(VOID)
{
    UINT64 Base;
    UINT64 Size;
    UINT32 ChipId;

    BuildMachine(&mM4);
    Expect(dt_check(mTree, mUsed, NULL) == 0, "the tree the test builds is one dt_check() takes");
    CheckCpus("M4 MacBook Pro: ten cores, boot core 6", &mM4,
              "0 0 E 1 1 E 2 2 E 3 3 E 4 4 E 5 5 E 6 10100 P boot 7 10101 P 8 10102 P 9 10103 P ");
    CheckCpus("M4 MacBook Pro with core 6 alone", &mM4OneCore, "6 10100 P boot ");
    CheckCpus("eight cores, two performance clusters, boot core 2", &mOther,
              "0 0 E 1 1 E 2 10100 P boot 3 10101 P 4 10102 P 5 10200 P 6 10201 P 7 10202 P ");

    BuildMachine(&mM4);
    Expect(AppleGetUartBase(BuiltTree(), &Base) == RETURN_SUCCESS && Base == 0x3ad200000ULL, "M4 MacBook Pro: uart0 at 0x3_ad20_0000");
    Expect(AppleGetMmioSpan(BuiltTree(), &Base, &Size) == RETURN_SUCCESS && Base == 0x200000000ULL && Size == 0x1cc0000000ULL - 0x200000000ULL,
           "M4 MacBook Pro: device registers 0x2_0000_0000 .. 0x1c_c000_0000");
    Expect(AppleGetChipId(BuiltTree(), &ChipId) == RETURN_SUCCESS && ChipId == 0x8132, "M4 MacBook Pro: chip 0x8132");

    BuildMachine(&mOther);
    Expect(AppleGetUartBase(BuiltTree(), &Base) == RETURN_SUCCESS && Base == 0x2b9200000ULL, "uart0 in the second range");
    Expect(AppleGetMmioSpan(BuiltTree(), &Base, &Size) == RETURN_SUCCESS && Base == 0x0c0000000ULL && Size == 0x5a0000000ULL - 0x0c0000000ULL,
           "lowest and highest range in any order; an empty range does not count");

    // As m1n1 hands the tree over without a host: the value of "name" all zero, its length kept
    BUILD_M4(EDIT_BYTES("uart0", "name", "\0\0\0\0\0\0"));
    Expect(AppleGetUartBase(BuiltTree(), &Base) == RETURN_NOT_FOUND && Base == 0, "the name of uart0 cleared: no serial port");
}

STATIC VOID CheckMemoryMap(VOID)
{
    APPLE_AIC_TO_GIC Table;
    UINT32           Gic;
    UINT64           Base;
    UINT64           Size;
    UINT64           Ramdisk[2] = { (UINT64)(UINTN)mGuestMemory, EFI_PAGE_SIZE };
    CONST TEST_EDIT  Edits[] = { { "memory-map", "RAMDisk", Ramdisk, sizeof(Ramdisk) } };

    BuildMachine(&mM4);
    Expect(AppleGetAicToGic(BuiltTree(), &Table) == RETURN_SUCCESS && Table.Count == 397 && Table.Aic == (CONST UINT32 *)(mGuestMemory + 8),
           "M4 MacBook Pro: the table of 397 interrupt numbers");
    Expect(AppleFindGicInterrupt(&Table, 0, &Gic) == RETURN_SUCCESS && Gic == 32, "AIC 0 is GIC 32");
    Expect(AppleFindGicInterrupt(&Table, 1006, &Gic) == RETURN_SUCCESS && Gic == 257, "AIC 1006 is GIC 257");
    Expect(AppleFindGicInterrupt(&Table, 1505, &Gic) == RETURN_SUCCESS && Gic == 428, "AIC 1505, the last, is GIC 428");
    Expect(AppleFindGicInterrupt(&Table, 1007, &Gic) == RETURN_NOT_FOUND && Gic == 0, "AIC 1007 is not in the table");
    ((UINT32 *)mGuestMemory)[0] = 2;
    Expect(AppleGetAicToGic(BuiltTree(), &Table) == RETURN_INCOMPATIBLE_VERSION && Table.Version == 2 && Table.Aic == NULL, "a table of version 2 is not read");

    BuildMachine(&mOther);
    Expect(AppleGetAicToGic(BuiltTree(), &Table) == RETURN_NOT_FOUND && Table.Aic == NULL, "no /chosen/memory-map: no table");

    BuildM4(NULL, 0);
    Expect(AppleGetBootRamdisk(BuiltTree(), &Base, &Size) == RETURN_NOT_FOUND, "no RAMDisk: no boot disk");
    BuildM4(Edits, ARRAY_SIZE(Edits));
    Expect(AppleGetBootRamdisk(BuiltTree(), &Base, &Size) == RETURN_SUCCESS && Base == Ramdisk[0] && Size == Ramdisk[1], "a boot disk of one page");
}

//
// What AppleGetAns() hands back for the M4 MacBook Pro: entry 9 of "reg" with the
// length of entry 3, entry 0, entry 0 of sart-ans, all moved by 0x2_0000_0000 (the
// first range of /arm-io); AIC 1018 (value 4) and AIC 1006 (value 2)
//
STATIC VOID CheckAns(VOID)
{
    APPLE_ANS        Ans;
    APPLE_MMIO_RANGE Pmgr;
    UINT32           Version;
    UINT8            Devices[sizeof(mPmgrDevicesOfM4)];
    UINT32           GroupAndOffset = (5U << 24) | 0x38;

    BuildMachine(&mM4);
    Expect(AppleGetAns(BuiltTree(), &Ans) == RETURN_SUCCESS && Ans.Nvme.Base == 0x4c5cc0000ULL && Ans.Nvme.Size == 0x60000 &&
           Ans.Coprocessor.Base == 0x481600000ULL && Ans.Coprocessor.Size == 0x88000 && Ans.Sart.Base == 0x485c50000ULL && Ans.Sart.Size == 0xc000 &&
           Ans.NvmeAic == 1018 && Ans.MailboxAic == 1006 && Ans.SecureBar && Ans.NvmeEntry == 9 && Ans.NvmeLine == 4,
           "M4 MacBook Pro: the disk controller");
    Expect(AppleGetAnsPmgr(BuiltTree(), &Ans, &Pmgr) == RETURN_SUCCESS && Pmgr.Base == 0x380700538ULL && Pmgr.Size == 4,
           "M4 MacBook Pro: its register in the power manager, \"reg\" entry 0 + 0x500 + 7 * 8");
    Expect(AppleGetAnsSartVersion(BuiltTree(), &Version) == RETURN_SUCCESS && Version == 3, "M4 MacBook Pro: SART version 3");

    BUILD_M4(EDIT_NO_PROPERTY("ans", "nvme-secure-bar"));
    Expect(AppleGetAns(BuiltTree(), &Ans) == RETURN_SUCCESS && Ans.Nvme.Base == 0x485cc0000ULL && Ans.Nvme.Size == 0x60000 && !Ans.SecureBar && Ans.NvmeEntry == 3,
           "without \"nvme-secure-bar\": the NVMe window is entry 3");

    BUILD_M4(EDIT_WORDS("ans", "clock-gates", 0x10000094));
    Expect(AppleGetAns(BuiltTree(), &Ans) == RETURN_SUCCESS && AppleGetAnsPmgr(BuiltTree(), &Ans, &Pmgr) == RETURN_SUCCESS && Pmgr.Base == 0x380700538ULL + 0x2000000000ULL,
           "\"clock-gates\" names die 1");

    // "ps-groups" instead of "ps-regs": group 5 and 0x38 into it in the entry's 32 bits at byte 16
    memcpy(Devices, mPmgrDevicesOfM4, sizeof(Devices));
    memset(Devices + M4_PMGR_ANS_DEVICE * 48 + 10, 0, 2);
    memcpy(Devices + M4_PMGR_ANS_DEVICE * 48 + 16, &GroupAndOffset, 4);
    {
        CONST TEST_EDIT Edits[] = {
            EDIT_NO_PROPERTY("pmgr", "ps-regs"), { "pmgr", "ps-groups", mTreePmgr[1].Value, mTreePmgr[1].Length }, { "pmgr", "devices", Devices, sizeof(Devices) },
        };

        BuildM4(Edits, ARRAY_SIZE(Edits));
        Expect(AppleGetAns(BuiltTree(), &Ans) == RETURN_SUCCESS && AppleGetAnsPmgr(BuiltTree(), &Ans, &Pmgr) == RETURN_SUCCESS && Pmgr.Base == 0x380700538ULL,
               "\"ps-groups\": the same register");
    }

    // The first SART has no "sart-version": m1n1 v1.9.9, src/sart.c, sart_init()
    BUILD_M4(EDIT_NO_PROPERTY("sart-ans", "sart-version"), EDIT_BYTES("sart-ans", "compatible", "sart,t8015\0"));
    Expect(AppleGetAnsSartVersion(BuiltTree(), &Version) == RETURN_SUCCESS && Version == 0, "\"sart,t8015\" without \"sart-version\": version 0");
}

//
// A device as text: a line for each range, then for each interrupt line
//
STATIC VOID CheckDevice(IN CONST CHAR8 *What, IN RETURN_STATUS (*Get)(IN CONST APPLE_BOOT_INFO *, OUT APPLE_DEVICE *), IN CONST CHAR8 *Expected)
{
    STATIC CONST CHAR8 *Kinds[] = { "", " (power manager)", " (empty)" };
    APPLE_DEVICE       Device;
    CHAR8              Text[4096] = "";
    UINTN              Used = 0;
    UINTN              Index;
    RETURN_STATUS      Status;

    BuildMachine(&mM4);
    Status = Get(BuiltTree(), &Device);
    for(Index = 0; Index < Device.RangeCount; Index++) {
        CONST APPLE_DEVICE_RANGE *Range = &Device.Ranges[Index];

        Used += snprintf(Text + Used, sizeof(Text) - Used, "%s", Range->Block);
        if(Range->Entry != APPLE_DEVICE_NO_ENTRY) {
            Used += snprintf(Text + Used, sizeof(Text) - Used, "-%u", (unsigned)Range->Entry);
        }
        Used += snprintf(Text + Used, sizeof(Text) - Used, " %llx+%llx%s\n", (unsigned long long)Range->Range.Base, (unsigned long long)Range->Range.Size, Kinds[Range->Kind]);
    }
    for(Index = 0; Index < Device.LineCount; Index++) {
        Used += snprintf(Text + Used, sizeof(Text) - Used, "%s-%u AIC %u\n", Device.Lines[Index].Block, (unsigned)Device.Lines[Index].Entry, (unsigned)Device.Lines[Index].Aic);
    }
    if(!Expect(Status == RETURN_SUCCESS && strcmp(Text, Expected) == 0, What)) {
        printf("      status 0x%llx\n%s", (unsigned long long)Status, Text);
    }
}

//
// The "reg" entries moved by 0x2_0000_0000 (the first range of /arm-io); dart-mtp-2
// is in the power manager, ans-2 is empty; the SRAM of MTP is region-id-91 (SiliconNT
// docs/findings/0095)
//
STATIC VOID CheckDevices(VOID)
{
    CheckDevice("M4 MacBook Pro: MTP", AppleGetMtp,
                "mtp-0 394600000+88000\n" "mtp-1 394050000+4000\n" "dart-mtp-0 394800000+c000\n" "dart-mtp-1 394810000+4000\n"
                "dart-mtp-2 3882a4000+4000 (power manager)\n" "dockchannel-mtp-0 394b00000+1000\n" "dockchannel-mtp-1 394b14000+1000\n"
                "dockchannel-mtp-2 394b30000+1000\n" "dockchannel-mtp-3 394b34000+1000\n" "dockchannel-mtp-4 394b28000+1000\n"
                "dockchannel-mtp-5 394b2c000+1000\n" "mtp-sram 394c00000+140000\n"
                "mtp-0 AIC 1114\n" "mtp-1 AIC 1113\n" "mtp-2 AIC 1116\n" "mtp-3 AIC 1115\n" "dart-mtp-0 AIC 1091\n" "dockchannel-mtp-0 AIC 1093\n");
    CheckDevice("M4 MacBook Pro: SMC", AppleGetSmc,
                "smc-0 38c600000+88000\n" "smc-1 38c050000+4000\n" "smc-2 38c810000+100\n" "smc-region 38de00000+100000\n"
                "smc-0 AIC 562\n" "smc-1 AIC 561\n" "smc-2 AIC 564\n" "smc-3 AIC 563\n");
    CheckDevice("M4 MacBook Pro: the disk controller", AppleGetAnsDevice,
                "ans-0 481600000+88000\n" "ans-1 481050000+4000\n" "ans-2 200000000+0 (empty)\n" "ans-3 485cc0000+60000\n"
                "ans-4 483000000+1000000\n" "ans-5 485b90000+c000\n" "ans-6 485d47c00+4000\n" "ans-7 485d60000+8000\n"
                "ans-8 485d70000+8000\n" "ans-9 4c5cc0000+10000\n" "ans-10 485c00000+4000\n" "ans-11 485c20000+4000\n"
                "ans-12 485b00000+30000\n" "sart-ans-0 485c50000+c000\n" "sart-ans-1 485d44000+4000\n" "sart-ans-2 485cc0000+4000\n"
                "ans-0 AIC 1004\n" "ans-1 AIC 1003\n" "ans-2 AIC 1006\n" "ans-3 AIC 1005\n" "ans-4 AIC 1018\n");
}

int main(void)
{
    CheckMachine();
    CheckMemoryMap();
    CheckAns();
    CheckDevices();
    return Verdict();
}
