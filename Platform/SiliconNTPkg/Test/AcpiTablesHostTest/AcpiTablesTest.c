/** @file
  Host test of the ACPI tables the firmware builds at boot (MADT, DBG2, DSDT):
  from a device tree the test builds, through Library/AppleDTLib, to the bytes
  Drivers/AcpiPlatformDxe produces.

  For the tree of the M4 MacBook Pro the MADT, the DBG2 and the DSDT of the cores
  must be the tables the firmware had as static tables before (commit 816ea14, kept
  in Static816ea14/), byte for byte. Its DSDT with the disk controller, MTP and SMC
  must be what the ASL compiler makes of the cores and AnsNode.asl, MtpNode.asl and
  SmcNode.asl. Every DSDT is written out next to the ASL that describes it, for
  run.sh to compare with what the ASL compiler makes of that ASL.

  Usage: AcpiTablesTest <directory of the static tables> <directory to write to>
         [<device tree> <ASL of its MTP and SMC nodes>].
  Run it with ./run.sh.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "M4Devices.h"

#include "../../Drivers/AcpiPlatformDxe/AmlWriter.c"
#include "../../Drivers/AcpiPlatformDxe/AcpiTableBuilder.c"
#include "../../Drivers/AcpiPlatformDxe/DeviceProperties.c"
#include "../../Drivers/AcpiPlatformDxe/AnsNode.c"
#include "../../Drivers/AcpiPlatformDxe/CoprocessorNode.c"

#include <stdlib.h>

//
// What the EL2 layer emulates and what the platform description file sets
//
#define DISTRIBUTOR_BASE     0x5000000000ULL
#define REDISTRIBUTORS_BASE  0x5100000000ULL
#define CREATOR_REVISION     1

STATIC CONST CHAR8 *mStaticDirectory;
STATIC CONST CHAR8 *mOutputDirectory;
STATIC UINT8       mTable[131072];

// A file next to the static tables, ended by a zero; its size
STATIC UINTN ReadStatic(IN CONST CHAR8 *FileName, OUT VOID *Buffer, IN UINTN Capacity)
{
    CHAR8 Path[1024];
    FILE  *File;
    UINTN Size;

    snprintf(Path, sizeof(Path), "%s/%s", mStaticDirectory, FileName);
    File = fopen(Path, "rb");
    if(File == NULL) {
        printf("cannot open %s\n", Path);
        exit(2);
    }
    Size = fread(Buffer, 1, Capacity - 1, File);
    ((UINT8 *)Buffer)[Size] = 0;
    fclose(File);
    return Size;
}

STATIC VOID WriteOutput(IN CONST CHAR8 *Name, IN CONST CHAR8 *Extension, IN CONST VOID *Data, IN UINTN Size)
{
    CHAR8 Path[1024];
    FILE  *File;

    snprintf(Path, sizeof(Path), "%s/%s.%s", mOutputDirectory, Name, Extension);
    File = fopen(Path, "wb");
    if(File == NULL || fwrite(Data, 1, Size, File) != Size || fclose(File) != 0) {
        printf("cannot write %s\n", Path);
        exit(2);
    }
}

// What the firmware reads from the tree of Machine: the serial port as the entry code does, no uart0 being no port
STATIC BOOLEAN ReadMachine(IN CONST TEST_MACHINE *Machine, OUT APPLE_CPU *Cpus, OUT UINTN *Count, OUT UINT64 *UartBase, OUT UINT32 *ChipId)
{
    RETURN_STATUS Uart;

    BuildMachine(Machine);
    Uart = AppleGetUartBase(BuiltTree(), UartBase);
    return AppleGetCpus(BuiltTree(), Cpus, Count) == RETURN_SUCCESS && (Uart == RETURN_SUCCESS || Uart == RETURN_NOT_FOUND) &&
           AppleGetChipId(BuiltTree(), ChipId) == RETURN_SUCCESS;
}

// The M4 MacBook Pro with its devices whole (M4Devices.h) and Edits
STATIC TEST_MACHINE M4Whole(IN CONST TEST_EDIT *Edits, IN UINTN EditCount)
{
    TEST_MACHINE Machine = mM4;

    Machine.ArmIoNodes     = mArmIoOfM4Whole;
    Machine.ArmIoNodeCount = ARRAY_SIZE(mArmIoOfM4Whole);
    Machine.Edits          = Edits;
    Machine.EditCount      = EditCount;
    return Machine;
}

//
// The static tables of 816ea14. The static DSDT came out of the ASL compiler, which
// signs a table with its own creator ID and revision (bytes 28-35) and fills in the
// checksum (byte 9).
//
STATIC VOID CheckAgainstStatic(VOID)
{
    APPLE_CPU Cpus[APPLE_MAX_CPUS];
    UINTN     Count;
    UINT64    UartBase;
    UINT32    ChipId;
    UINT8     Static[4096];
    UINTN     Size;

    if(!Expect(ReadMachine(&mM4, Cpus, &Count, &UartBase, &ChipId), "M4 MacBook Pro: the tree is read")) {
        return;
    }
    Size = ReadStatic("Madt.acpi", Static, sizeof(Static));
    Expect(Size == MadtSize(Count) && MadtBuild(ChipId, CREATOR_REVISION, Cpus, Count, DISTRIBUTOR_BASE, REDISTRIBUTORS_BASE, mTable) == RETURN_SUCCESS &&
           memcmp(mTable, Static, Size) == 0, "M4 MacBook Pro: the MADT is the static one of 816ea14, all 884 bytes");
    Size = ReadStatic("Dbg2.acpi", Static, sizeof(Static));
    Dbg2Build(ChipId, CREATOR_REVISION, UartBase, mTable);
    Expect(Dbg2Wanted(UartBase) && Size == Dbg2Size() && memcmp(mTable, Static, Size) == 0, "M4 MacBook Pro: the DBG2 is the static one of 816ea14, all 84 bytes");
    Size = ReadStatic("Dsdt.aml", Static, sizeof(Static));
    Expect(Size == DsdtSize(Cpus, Count, NULL, 0) && DsdtBuild(ChipId, CREATOR_REVISION, Cpus, Count, NULL, 0, mTable) == RETURN_SUCCESS &&
           memcmp(mTable, Static, 9) == 0 && memcmp(mTable + 10, Static + 10, 18) == 0 && memcmp(mTable + 36, Static + 36, Size - 36) == 0,
           "M4 MacBook Pro: the DSDT of the cores is the static one of 816ea14, all 331 bytes but checksum and creator");
}

//
// The MADT of other cores: each GICC as "number MPIDR efficiency-class", the boot
// core first; the length of the range of Redistributors
//
STATIC VOID CheckMadt(IN CONST CHAR8 *What, IN CONST TEST_MACHINE *Machine, IN CONST CHAR8 *Expected, IN UINT32 ExpectedRedistributors)
{
    APPLE_CPU                   Cpus[APPLE_MAX_CPUS];
    UINTN                       Count;
    UINT64                      UartBase;
    UINT32                      ChipId;
    EFI_ACPI_6_4_GIC_STRUCTURE  *Gicc = (VOID *)(mTable + sizeof(EFI_ACPI_6_4_MULTIPLE_APIC_DESCRIPTION_TABLE_HEADER));
    EFI_ACPI_6_4_GICR_STRUCTURE *Gicr;
    CHAR8                       Text[1024] = "";
    UINTN                       Used = 0;
    UINTN                       Index;

    if(!ReadMachine(Machine, Cpus, &Count, &UartBase, &ChipId) ||
       MadtBuild(ChipId, CREATOR_REVISION, Cpus, Count, DISTRIBUTOR_BASE, REDISTRIBUTORS_BASE, mTable) != RETURN_SUCCESS) {
        Expect(FALSE, What);
        return;
    }
    for(Index = 0; Index < Count; Index++) {
        Used += snprintf(Text + Used, sizeof(Text) - Used, "%u %llx %u, ", (unsigned)Gicc[Index].AcpiProcessorUid, (unsigned long long)Gicc[Index].MPIDR,
                         (unsigned)Gicc[Index].ProcessorPowerEfficiencyClass);
    }
    Gicr = (VOID *)((UINT8 *)&Gicc[Count] + sizeof(EFI_ACPI_6_4_GIC_DISTRIBUTOR_STRUCTURE));
    if(!Expect(strcmp(Text, Expected) == 0 && Gicr->DiscoveryRangeBaseAddress == REDISTRIBUTORS_BASE && Gicr->DiscoveryRangeLength == 0x20000 * ExpectedRedistributors &&
               ((EFI_ACPI_DESCRIPTION_HEADER *)mTable)->Length == MadtSize(Count), What)) {
        printf("      %s%u Redistributors\n", Text, (unsigned)(Gicr->DiscoveryRangeLength / 0x20000));
    }
}

//
// The DSDT of these cores and devices, written to <Name>.aml, and its ASL, the cores
// and DevicesAsl, to <Name>.asl, for run.sh to compare
//
STATIC UINTN WriteDsdt(IN CONST CHAR8 *Name, IN CONST APPLE_CPU *Cpus, IN UINTN CpuCount, IN CONST DSDT_DEVICE *CONST *Devices, IN UINTN DeviceCount, IN CONST CHAR8 *DevicesAsl)
{
    STATIC CONST CHAR8 Suffix[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    STATIC CHAR8       Asl[262144];
    UINTN              Size = DsdtSize(Cpus, CpuCount, Devices, DeviceCount);
    UINTN              Used;
    UINTN              Index;
    CHAR8              Line[256];

    memset(mTable, 0xa5, sizeof(mTable));
    snprintf(Line, sizeof(Line), "%s: the DSDT is built, %u bytes, nothing written beyond it", Name, (unsigned)Size);
    if(!Expect(Size < sizeof(mTable) && DsdtBuild(0x8132, CREATOR_REVISION, Cpus, CpuCount, Devices, DeviceCount, mTable) == RETURN_SUCCESS && mTable[Size] == 0xa5, Line)) {
        return 0;
    }
    WriteOutput(Name, "aml", mTable, Size);
    Used = snprintf(Asl, sizeof(Asl), "DefinitionBlock (\"\", \"DSDT\", 2, \"Apple \", \"APPLEEFI\", 0x8132) {\n  Scope (\\_SB) {\n");
    for(Index = 0; Index < CpuCount; Index++) {
        Used += snprintf(Asl + Used, sizeof(Asl) - Used, "    Device (CPU%c) { Name (_HID, \"ACPI0007\") Name (_UID, %u) }\n", Suffix[Cpus[Index].Number], (unsigned)Cpus[Index].Number);
    }
    Used += snprintf(Asl + Used, sizeof(Asl) - Used, "%s  }\n}\n", DevicesAsl);
    WriteOutput(Name, "asl", Asl, Used);
    return Size;
}

// The scope with cores 2 and 3 is 63 bytes long, the most one length byte holds; one core more needs two
STATIC VOID CheckCores(VOID)
{
    STATIC CONST UINT32 Numbers[][32] = { { 2, 3 }, { 0, 1, 2 } };
    STATIC CONST UINTN  Counts[]      = { 2, 3, 32 };
    STATIC CONST CHAR8  *Names[]      = { "cores-2-3", "cores-0-1-2", "cores-0-to-31" };
    APPLE_CPU           Cpus[APPLE_MAX_CPUS];
    UINTN               Case;
    UINTN               Index;

    memset(Cpus, 0, sizeof(Cpus));
    for(Case = 0; Case < ARRAY_SIZE(Names); Case++) {
        for(Index = 0; Index < Counts[Case]; Index++) {
            Cpus[Index].Number = Case < ARRAY_SIZE(Numbers) ? Numbers[Case][Index] : (UINT32)Index;
        }
        WriteDsdt(Names[Case], Cpus, Counts[Case], NULL, 0, "");
    }
}

//
// A package's length before its content of ContentSize bytes, the opcode excepted
// (ACPI 6.6, 20.2.4): bits 6-7 of the lead byte the number of bytes that follow;
// with none, bits 0-5 the length, else bits 0-3 its low four bits and each byte that
// follows the next eight. The length counts these bytes too.
//
STATIC VOID CheckPkgLength(IN UINTN ContentSize, IN CONST CHAR8 *Expected, IN UINTN ExpectedSize)
{
    STATIC UINT8 Content[0x100000];
    STATIC UINT8 Buffer[0x100010];
    AML_WRITER   Writer = { Buffer, 0 };
    UINTN        Start  = AmlBegin(&Writer);
    CHAR8        Line[128];

    AmlPutBytes(&Writer, Content, ContentSize);
    AmlEnd(&Writer, Start);
    snprintf(Line, sizeof(Line), "AML: content of %u bytes, %u bytes of length before it", (unsigned)ContentSize, (unsigned)ExpectedSize);
    Expect(Writer.Used == ExpectedSize + ContentSize && memcmp(Buffer, Expected, ExpectedSize) == 0, Line);
}

// A device that holds every kind of property, as the ASL compiler writes each
STATIC VOID CheckPropertyKinds(VOID)
{
    STATIC CONST APPLE_MMIO_RANGE Memory[] = { { 0x1000, 0x1000 } };
    STATIC CONST UINT32           Gsiv[]   = { 40 };
    STATIC CONST UINT32           Words[]  = { 0, 1, 2, 0xff, 0x100, 0xffff, 0x10000, 0xffffffff };
    STATIC CONST DSDT_PROPERTY    Kinds[]  = {
        { "zero", DsdtInteger, 0 }, { "one", DsdtInteger, 1 }, { "byte", DsdtInteger, 0xff }, { "word", DsdtInteger, 0x100 },
        { "dword", DsdtInteger, 0xffffffff }, { "string", DsdtString, 0, "text", 1 }, { "empty-string", DsdtString, 0, "", 1 },
        { "strings", DsdtPackage, 0, "a\0bc", 2 }, { "words", DsdtPackage, 0, NULL, 0, (CONST UINT8 *)Words, ARRAY_SIZE(Words) },
    };
    STATIC CONST DSDT_DEVICE      Device     = { "DEV0", "SLNT9999", Memory, 1, Gsiv, 1, Kinds, ARRAY_SIZE(Kinds) };
    CONST DSDT_DEVICE             *Devices[] = { &Device };

    WriteDsdt("property-kinds", NULL, 0, Devices, 1,
              "    Device (DEV0) {\n"
              "      Name (_HID, \"SLNT9999\")\n"
              "      Name (_UID, 0)\n"
              "      Name (_CCA, 0)\n"
              "      Name (_CRS, ResourceTemplate () {\n"
              "        QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, 0x1000, 0x1FFF, 0x0, 0x1000)\n"
              "        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 40 }\n"
              "      })\n"
              "      Name (_DSD, Package () {\n"
              "        ToUUID (\"daffd814-6eba-4d8c-8a91-bc9bbf4aa301\"),\n"
              "        Package () {\n"
              "          Package (2) { \"zero\", 0 }, Package (2) { \"one\", 1 }, Package (2) { \"byte\", 0xFF }, Package (2) { \"word\", 0x100 },\n"
              "          Package (2) { \"dword\", 0xFFFFFFFF }, Package (2) { \"string\", \"text\" }, Package (2) { \"empty-string\", \"\" },\n"
              "          Package (2) { \"strings\", Package () { \"a\", \"bc\" } },\n"
              "          Package (2) { \"words\", Package () { 0, 1, 2, 0xFF, 0x100, 0xFFFF, 0x10000, 0xFFFFFFFF } },\n"
              "        }\n"
              "      })\n"
              "    }\n");
}

//
// The ASL of a node with Changes: a line that holds Match, the only one that does,
// becomes Line, or goes with Line NULL. Appended to Out.
//
typedef struct
{
    CONST CHAR8 *Match;
    CONST CHAR8 *Line;
} ASL_CHANGE;

STATIC BOOLEAN ChangeAsl(IN CONST CHAR8 *Asl, IN CONST ASL_CHANGE *Changes, IN UINTN Count, IN OUT CHAR8 *Out, IN UINTN Room)
{
    UINTN       Used    = strlen(Out);
    UINTN       Matches = 0;
    CONST CHAR8 *End;
    CONST CHAR8 *Put;
    UINTN       Index;
    CHAR8       Text[8192];

    for(; *Asl != 0; Asl = End + 1) {
        End = strchr(Asl, '\n');
        memcpy(Text, Asl, End + 1 - Asl);
        Text[End + 1 - Asl] = 0;
        Put = Text;
        for(Index = 0; Index < Count; Index++) {
            if(strstr(Text, Changes[Index].Match) != NULL) {
                Matches++;
                Put = Changes[Index].Line;
            }
        }
        if(Put == Text) {
            Used += snprintf(Out + Used, Room - Used, "%s", Text);
        } else if(Put != NULL) {
            Used += snprintf(Out + Used, Room - Used, "%s\n", Put);
        }
    }
    return Matches == Count;
}

//
// The properties that were skipped: the key, the length in the tree
//
STATIC VOID AddSkipped(IN OUT CHAR8 *Text, IN UINTN Room, IN CONST DEVICE_PROPERTIES *Properties)
{
    UINTN Index;

    for(Index = 0; Index < Properties->SkippedCount && Index < DEVICE_MAX_SKIPPED; Index++) {
        snprintf(Text + strlen(Text), Room - strlen(Text), "%s %u\n", Properties->Skipped[Index].Key, (unsigned)Properties->Skipped[Index].Length);
    }
}

STATIC ANS_NODE         mAns;
STATIC ANS_DEVICE       mAnsDevice;
STATIC COPROCESSOR_NODE mMtp;
STATIC COPROCESSOR_NODE mSmc;

// The three nodes of a tree; TRUE when all are made
STATIC BOOLEAN FindNodes(IN CONST APPLE_BOOT_INFO *Info)
{
    FindAnsNode(Info, &mAns);
    FindMtpNode(Info, &mMtp);
    FindSmcNode(Info, &mSmc);
    if(mAns.Outcome == AnsNodeMade) {
        DescribeAns(Info->DeviceTree, &mAns.Node, &mAnsDevice);
    }
    return mAns.Outcome == AnsNodeMade && mMtp.Outcome == CoprocessorNodeMade && mSmc.Outcome == CoprocessorNodeMade;
}

//
// The M4 MacBook Pro with Edits as AcpiPlatformDxe describes it: the cores, the disk
// controller, MTP and SMC, against AnsNode.asl, MtpNode.asl and SmcNode.asl with
// these changes. Skipped: the properties that are not copied, a line each.
//
STATIC UINTN CheckM4(IN CONST CHAR8 *Name, IN CONST TEST_EDIT *Edits, IN UINTN EditCount, IN CONST ASL_CHANGE *AnsChanges, IN UINTN AnsCount,
                     IN CONST ASL_CHANGE *SmcChanges, IN UINTN SmcCount, IN CONST CHAR8 *Skipped)
{
    STATIC CHAR8       Nodes[262144];
    STATIC CHAR8       Asl[65536];
    CHAR8              Found[1024] = "";
    TEST_MACHINE       Machine = M4Whole(Edits, EditCount);
    CONST DSDT_DEVICE  *Devices[] = { &mAnsDevice.Dsdt, &mMtp.Dsdt, &mSmc.Dsdt };
    APPLE_CPU          Cpus[APPLE_MAX_CPUS];
    UINTN              Count;
    UINT64             UartBase;
    UINT32             ChipId;
    CHAR8              Line[256];
    BOOLEAN            Ok;

    snprintf(Line, sizeof(Line), "%s: the three nodes are made", Name);
    if(!Expect(ReadMachine(&Machine, Cpus, &Count, &UartBase, &ChipId) && FindNodes(BuiltTree()), Line)) {
        printf("      outcomes %d %d %d\n", (int)mAns.Outcome, (int)mMtp.Outcome, (int)mSmc.Outcome);
        return 0;
    }
    AddSkipped(Found, sizeof(Found), &mAnsDevice.Properties);
    AddSkipped(Found, sizeof(Found), &mMtp.Properties);
    AddSkipped(Found, sizeof(Found), &mSmc.Properties);
    snprintf(Line, sizeof(Line), "%s: what is skipped", Name);
    if(!Expect(strcmp(Found, Skipped) == 0, Line)) {
        printf("%s", Found);
    }

    Nodes[0] = 0;
    ReadStatic("../AnsNode.asl", Asl, sizeof(Asl));
    Ok = ChangeAsl(Asl, AnsChanges, AnsCount, Nodes, sizeof(Nodes));
    ReadStatic("../MtpNode.asl", Asl, sizeof(Asl));
    Ok = ChangeAsl(Asl, NULL, 0, Nodes, sizeof(Nodes)) && Ok;
    ReadStatic("../SmcNode.asl", Asl, sizeof(Asl));
    Ok = ChangeAsl(Asl, SmcChanges, SmcCount, Nodes, sizeof(Nodes)) && Ok;
    snprintf(Line, sizeof(Line), "%s: each change of the ASL matches one line", Name);
    Expect(Ok, Line);
    return WriteDsdt(Name, Cpus, Count, Devices, ARRAY_SIZE(Devices), Nodes);
}

#define QWORD(Base, Last, Size) \
    "            QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0x0, " Base ", " Last ", 0x0, " Size ")"
#define PROPERTY(Key, Value)  "                Package (2) { \"" Key "\", " Value " },"

// Words of a made-up value, and the line of ASL of Count of them from First
STATIC UINT32 MadeUpWord(IN UINTN Index)
{
    return (UINT32)(Index * 0x01234567 + Index / 3);
}

STATIC VOID AddWordsLine(IN OUT CHAR8 *Text, IN UINTN Room, IN CONST CHAR8 *Key, IN UINTN First, IN UINTN Count)
{
    UINTN Index;

    snprintf(Text + strlen(Text), Room - strlen(Text), "\n                Package (2) { \"%s\", Package () {", Key);
    for(Index = First; Index < First + Count; Index++) {
        snprintf(Text + strlen(Text), Room - strlen(Text), "%s0x%X", Index != First ? ", " : " ", (unsigned)MadeUpWord(Index));
    }
    snprintf(Text + strlen(Text), Room - strlen(Text), " } },");
}

STATIC VOID CheckNodes(VOID)
{
    STATIC UINT8      Dsdt[sizeof(mTable)];
    STATIC CHAR8      Lines[16384] = PROPERTY("smc/timers-reg-index", "2") "\n" PROPERTY("smc/x-strings", "Package () { \"a\", \"bc\" }");
    STATIC UINT32     Words[300];
    UINTN             Size;
    UINTN             Index;
    APPLE_CPU         Cpus[APPLE_MAX_CPUS];
    UINTN             Count;
    UINT64            UartBase;
    UINT32            ChipId;
    TEST_MACHINE      Machine;

    Size = CheckM4("m4-macbook-pro", NULL, 0, NULL, 0, NULL, 0, "");
    memcpy(Dsdt, mTable, sizeof(Dsdt));

    // The NVMe window starts where entry 3 does, and holds entry 2 of sart-ans; entry 9 is its own
    {
        CONST TEST_EDIT  Edits[]   = { EDIT_NO_PROPERTY("ans", "nvme-secure-bar") };
        CONST ASL_CHANGE Changes[] = {
            { "// memory ans-3", QWORD("0x485CC0000", "0x485D1FFFF", "0x60000") },
            { "// memory ans-nvme", QWORD("0x4C5CC0000", "0x4C5CCFFFF", "0x10000") },
            { "\"memory-names\"", PROPERTY("memory-names", "Package () { \"ans-0\", \"ans-1\", \"ans-nvme\", \"ans-4\", \"ans-5\", \"ans-6\", \"ans-7\", "
                                           "\"ans-8\", \"ans-9\", \"ans-10\", \"ans-11\", \"ans-12\", \"sart-ans-0\", \"sart-ans-1\", \"ans-pmgr\" }") },
            { "\"nvme-secure-bar\"", NULL },
        };

        CheckM4("m4-macbook-pro-no-secure-bar", Edits, ARRAY_SIZE(Edits), Changes, ARRAY_SIZE(Changes), NULL, 0, "");
    }

    // Values the M4's tree has none of: several strings, more words than a package holds, neither
    for(Index = 0; Index < ARRAY_SIZE(Words); Index++) {
        Words[Index] = MadeUpWord(Index);
    }
    AddWordsLine(Lines, sizeof(Lines), "smc/x-words", 0, 255);
    AddWordsLine(Lines, sizeof(Lines), "smc/x-words+1", 255, 45);
    {
        CONST TEST_EDIT  Edits[]   = { EDIT_BYTES("smc", "x-strings", "a\0bc\0"), { "smc", "x-words", Words, sizeof(Words) }, EDIT_BYTES("smc", "x-odd", "\1\2\3\4\5") };
        CONST ASL_CHANGE Changes[] = { { "\"smc/timers-reg-index\"", Lines } };

        CheckM4("m4-macbook-pro-value-shapes", Edits, ARRAY_SIZE(Edits), NULL, 0, Changes, ARRAY_SIZE(Changes), "smc/x-odd 5\n");
    }

    // As m1n1 hands the tree over without a host: no serial port, no DBG2, the same DSDT
    {
        CONST TEST_EDIT Edits[] = { EDIT_BYTES("uart0", "name", "\0\0\0\0\0\0") };

        Machine = M4Whole(Edits, ARRAY_SIZE(Edits));
        Expect(ReadMachine(&Machine, Cpus, &Count, &UartBase, &ChipId) && UartBase == 0 && !Dbg2Wanted(UartBase) && FindNodes(BuiltTree()) &&
               DsdtBuild(ChipId, CREATOR_REVISION, Cpus, Count, (CONST DSDT_DEVICE *[]){ &mAnsDevice.Dsdt, &mMtp.Dsdt, &mSmc.Dsdt }, 3, mTable) == RETURN_SUCCESS &&
               Size != 0 && memcmp(mTable, Dsdt, Size) == 0, "the name of uart0 cleared: no DBG2, the DSDT byte for byte");
    }
}

//
// A whole device tree, the one iBoot handed over on a machine, and the ASL of its MTP
// and SMC nodes made from it by other means. Neither is in this repository. The
// table of interrupt numbers is put in as the loader does it.
//
STATIC VOID CheckRealTree(IN CONST CHAR8 *TreeFile, IN CONST CHAR8 *AslFile)
{
    STATIC UINT8       Tree[2 * 1024 * 1024] __attribute__((aligned(8)));
    STATIC CHAR8       Asl[262144];
    CONST DSDT_DEVICE  *Devices[] = { &mAnsDevice.Dsdt, &mMtp.Dsdt, &mSmc.Dsdt };
    APPLE_BOOT_INFO    Info;
    FILE               *File;
    UINTN              Size;
    UINT8              *Reserved;
    UINT64             Entry[2] = { (UINT64)(UINTN)mGuestMemory, 8 + 4 * ARRAY_SIZE(mAicToGicOfM4MacBookPro) };

    BuildMachine(&mM4);
    Info     = *BuiltTree();
    File     = fopen(TreeFile, "rb");
    Size     = File != NULL ? fread(Tree, 1, sizeof(Tree), File) : 0;
    if(File != NULL) {
        fclose(File);
    }
    Info.DeviceTree     = (dt_node_t *)Tree;
    Info.DeviceTreeSize = (UINT32)Size;
    Reserved = Size != 0 ? dt_prop(dt_find(Info.DeviceTree, "/chosen/memory-map"), "MemoryMapReserved-0", NULL) : NULL;
    if(!Expect(Reserved != NULL && dt_check(Tree, Size, NULL) == 0, "whole tree: it is a device tree with room for AICToGIC")) {
        return;
    }
    memset(Reserved - 4 - DT_KEY_LEN, 0, DT_KEY_LEN);
    strcpy((CHAR8 *)Reserved - 4 - DT_KEY_LEN, "AICToGIC");
    memcpy(Reserved, Entry, sizeof(Entry));

    if(!Expect(FindNodes(&Info) && mAnsDevice.Properties.SkippedCount == 0 && mMtp.Properties.SkippedCount == 0 && mSmc.Properties.SkippedCount == 0,
               "whole tree: the three nodes, nothing skipped")) {
        return;
    }
    Size = ReadStatic("../AnsNode.asl", Asl, sizeof(Asl));
    File = fopen(AslFile, "rb");
    Asl[Size + (File != NULL ? fread(Asl + Size, 1, sizeof(Asl) - Size - 1, File) : 0)] = 0;
    if(File != NULL) {
        fclose(File);
    }
    WriteDsdt("whole-tree", NULL, 0, Devices, ARRAY_SIZE(Devices), Asl);
}

int main(int argc, char **argv)
{
    if(argc != 3 && argc != 5) {
        printf("usage: %s <directory of the static tables> <directory to write to> [<device tree> <ASL of its MTP and SMC nodes>]\n", argv[0]);
        return 2;
    }
    mStaticDirectory = argv[1];
    mOutputDirectory = argv[2];

    CheckAgainstStatic();
    CheckMadt("M4 MacBook Pro on one core: core 6, Redistributors for 0 to 6", &mM4OneCore, "6 10100 1, ", 7);
    CheckMadt("eight cores started on core 2: the boot core first, the numbers below it last", &mOther,
              "2 10100 1, 3 10101 1, 4 10102 1, 5 10200 1, 6 10201 1, 7 10202 1, 0 0 0, 1 1 0, ", 8);

    CheckPkgLength(0, "\x01", 1);
    CheckPkgLength(63, "\x41\x04", 2);              // 65
    CheckPkgLength(4094, "\x81\x00\x01", 3);        // 4097
    CheckPkgLength(1048573, "\xc1\x00\x00\x01", 4); // 0x100001
    CheckCores();
    CheckPropertyKinds();

    CheckNodes();
    if(argc == 5) {
        CheckRealTree(argv[3], argv[4]);
    }
    return Verdict();
}
