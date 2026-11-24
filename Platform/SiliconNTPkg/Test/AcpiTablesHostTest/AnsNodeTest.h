/** @file
  Part of AcpiTablesTest.c: the properties of the disk controller's node
  (Drivers/AcpiPlatformDxe/AnsNode.c, DeviceProperties.c). Included there once, after
  CoprocessorNodeTest.h, whose helpers it uses.

  AnsNode.asl is the node the M4 MacBook Pro must get. A case is a change to its device
  tree (AnsTree.h) and the change that makes to this node, line by line. What the
  firmware builds is written next to the ASL, for run.sh to compare. Of every case the
  Windows driver's own code (siliconnt-drivers, ans/dsd.c) reads the _DSD as Windows
  hands it over, and must find what it found before the properties were there.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "../../../../Silicon/Apple/AppleSiliconPkg/Test/AppleDTLibHostTest/AnsTree.h"

#include "../../Drivers/AnsBlockIoDxe/siliconnt-drivers/ans/dsd.c"

STATIC ANS_NODE   mAnsNode;
STATIC ANS_DEVICE mAnsDevice;
STATIC CHAR8      mAnsAsl[32768];

//
// What Windows returns for a _DSD: ACPI_EVAL_OUTPUT_BUFFER_V1 (acpiioct.h). Each
// argument has a type and the length of its data, two bytes each, and the data, at
// least four bytes.
//
STATIC UINT8 mDsd[65536];
STATIC UINTN mDsdSize;

STATIC VOID PutDsd(IN CONST VOID *Data, IN UINTN Size)
{
    memcpy(mDsd + mDsdSize, Data, Size);
    mDsdSize += Size;
}

STATIC VOID PutArgument(IN UINT16 Type, IN CONST VOID *Data, IN UINTN Size)
{
    UINT16 Header[2] = { Type, (UINT16)Size };

    PutDsd(Header, sizeof(Header));
    PutDsd(Data, Size);
    if(Size < 4) {
        PutDsd("\0\0\0\0", 4 - Size);
    }
}

// Begins a package: where its header is, for EndDsdPackage()
STATIC UINTN BeginDsdPackage(VOID)
{
    UINTN  Start = mDsdSize;
    UINT16 Header[2] = { ACPI_ARG_PACKAGE, 0 };

    PutDsd(Header, sizeof(Header));
    return Start;
}

STATIC VOID EndDsdPackage(IN UINTN Start)
{
    UINT16 Length = (UINT16)(mDsdSize - Start - 4);

    memcpy(mDsd + Start + 2, &Length, sizeof(Length));
    if(Length < 4) {
        PutDsd("\0\0\0\0", 4 - Length);
    }
}

STATIC VOID EvaluateDsd(IN CONST DSDT_DEVICE *Device)
{
    UINT32      Header[3] = { ACPI_OUTPUT_SIGNATURE, 0, 2 };
    UINTN       List;
    UINTN       Pair;
    UINTN       Value;
    UINTN       Index;
    UINTN       Element;
    CONST CHAR8 *String;

    mDsdSize = 0;
    PutDsd(Header, sizeof(Header));
    PutArgument(ACPI_ARG_BUFFER, device_properties_uuid, sizeof(device_properties_uuid));
    List = BeginDsdPackage();
    for(Index = 0; Index < Device->PropertyCount; Index++) {
        CONST DSDT_PROPERTY *Property = &Device->Properties[Index];

        Pair = BeginDsdPackage();
        PutArgument(ACPI_ARG_STRING, Property->Key, strlen(Property->Key) + 1);
        switch(Property->Kind) {
        case DsdtInteger:
            PutArgument(ACPI_ARG_INTEGER, &Property->Integer, 4);
            break;
        case DsdtString:
            PutArgument(ACPI_ARG_STRING, Property->Strings, strlen(Property->Strings) + 1);
            break;
        case DsdtPackage:
            Value  = BeginDsdPackage();
            String = Property->Strings;
            for(Element = 0; Element < Property->StringCount; Element++) {
                PutArgument(ACPI_ARG_STRING, String, strlen(String) + 1);
                String += strlen(String) + 1;
            }
            for(Element = 0; Element < Property->WordCount; Element++) {
                PutArgument(ACPI_ARG_INTEGER, Property->Words + 4 * Element, 4);
            }
            EndDsdPackage(Value);
            break;
        }
        EndDsdPackage(Pair);
    }
    EndDsdPackage(List);
    Header[1] = (UINT32)mDsdSize;
    memcpy(mDsd, Header, sizeof(Header));
}

STATIC VOID CheckAnsCase(IN CONST CHAR8 *Name, IN CONST TEST_MACHINE *Base, IN CONST TEST_EDIT *Edits, IN UINTN EditCount, IN CONST ASL_EDIT *Changes, IN UINTN ChangeCount, IN CONST CHAR8 *Skipped)
{
    STATIC CHAR8       Asl[262144];
    APPLE_CPU          Cpus[APPLE_MAX_CPUS];
    UINTN              CpuCount;
    UINT64             UartBase;
    UINT32             ChipId;
    TEST_MACHINE       Machine = *Base;
    CONST DSDT_DEVICE  *Devices[1] = { &mAnsDevice.Dsdt };
    struct ans_dsd     Read;
    UINTN              Size;
    UINTN              Used;
    UINTN              Index;
    CHAR8              Line[256];

    Machine.Edits     = Edits;
    Machine.EditCount = EditCount;
    snprintf(Line, sizeof(Line), "%s: the node, its resources and its first properties as on every tree", Name);
    if(!Expect(ReadMachine(&Machine, Cpus, &CpuCount, &UartBase, &ChipId), Line)) {
        return;
    }
    memset(&mAnsNode, 0x5a, sizeof(mAnsNode));
    memset(&mAnsDevice, 0x5a, sizeof(mAnsDevice));
    FindAnsNode(BuiltTree(), &mAnsNode);
    if(!Expect(mAnsNode.Outcome == AnsNodeMade && SameNode(&mAnsNode.Node, &mM4Node), Line)) {
        printf("      outcome %d\n", (int)mAnsNode.Outcome);
        PrintNode(&mAnsNode.Node);
        return;
    }
    DescribeAns(BuiltTree()->DeviceTree, &mAnsNode.Node, &mAnsDevice);

    snprintf(Line, sizeof(Line), "%s: what is skipped", Name);
    if(!Expect(strcmp(DumpSkipped(&mAnsDevice.Properties), Skipped != NULL ? Skipped : "") == 0, Line)) {
        printf("%s", DumpSkipped(&mAnsDevice.Properties));
    }

    EvaluateDsd(&mAnsDevice.Dsdt);
    snprintf(Line, sizeof(Line), "%s: the Windows driver reads the _DSD, %u bytes", Name, (unsigned)mDsdSize);
    Expect(ans_dsd_parse(mDsd, (UINT32)mDsdSize, &Read) == ANS_DSD_OK && Read.has_sart_version && Read.sart_version == 3 && Read.has_secure_bar && Read.secure_bar == 1, Line);

    memset(mTable, 0xa5, sizeof(mTable));
    Size = DsdtSize(Cpus, CpuCount, Devices, 1);
    snprintf(Line, sizeof(Line), "%s: the DSDT is built, %u bytes, nothing written beyond it", Name, (unsigned)Size);
    if(!Expect(Size < sizeof(mTable) && DsdtBuild(ChipId, CREATOR_REVISION, Cpus, CpuCount, Devices, 1, mTable) == RETURN_SUCCESS && mTable[Size] == 0xa5, Line)) {
        return;
    }
    WriteOutput(Name, "aml", mTable, Size);

    Used = snprintf(Asl, sizeof(Asl), "DefinitionBlock (\"\", \"DSDT\", 2, \"Apple \", \"APPLEEFI\", 0x%X) {\n  Scope (\\_SB) {\n", (unsigned)ChipId);
    for(Index = 0; Index < CpuCount; Index++) {
        Used += snprintf(Asl + Used, sizeof(Asl) - Used, "    Device (CPU%u) { Name (_HID, \"ACPI0007\") Name (_UID, %u) }\n", (unsigned)Cpus[Index].Number, (unsigned)Cpus[Index].Number);
    }
    if(!EditAsl(mAnsAsl, Changes, ChangeCount, Asl, &Used, sizeof(Asl))) {
        snprintf(Line, sizeof(Line), "%s: the changes of the ASL", Name);
        Expect(FALSE, Line);
    }
    Used += snprintf(Asl + Used, sizeof(Asl) - Used, "  }\n}\n");
    WriteOutput(Name, "asl", Asl, Used);
}

#define ANS_CASE(Name, ...)  CheckAnsCase(Name, &mM4MacBookProWholeAns, __VA_ARGS__)

// Every property of the node by itself left out of the tree: its line is not there, nothing else changes
STATIC VOID CheckEveryAnsPropertyLeftOut(VOID)
{
    CONST CHAR8 *At    = mAnsAsl;
    UINTN       Number = 0;

    while((At = strstr(At, "Package (2) { \"")) != NULL) {
        CHAR8 Key[128];
        CHAR8 Node[64];
        CHAR8 Match[160];
        CHAR8 Name[64];
        CHAR8 *Slash;

        At += sizeof("Package (2) { \"") - 1;
        memcpy(Key, At, strchr(At, '"') - At);
        Key[strchr(At, '"') - At] = 0;
        Slash = strchr(Key, '/');
        // The interrupt index also says which line is the controller's: CheckAnsValues()
        if(Slash == NULL || strcmp(Key, "ans/nvme-interrupt-idx") == 0) {
            continue;
        }
        memcpy(Node, Key, Slash - Key);
        Node[Slash - Key] = 0;
        snprintf(Match, sizeof(Match), "{ \"%s\",", Key);
        snprintf(Name, sizeof(Name), "ans-without-property-%02u", (unsigned)Number++);
        {
            CONST TEST_EDIT Edits[]  = { { Node, Slash + 1, NULL, 0 } };
            CONST ASL_EDIT  Change[] = { { Match, NULL } };

            printf("ok    %s is without %s\n", Name, Key);
            ANS_CASE(Name, Edits, 1, Change, 1, NULL);
        }
    }
    Expect(Number == 26, "the disk controller: 26 properties were left out, each by itself");
}

STATIC VOID CheckAnsValues(VOID)
{
    // The four lists of tunables and the two of gates are empty on the M4
    ANS_CASE("ans-lists",
             EDITS(EDIT_WORDS("ans", "clock-gates", 0x128, 2), EDIT_WORDS("ans", "power-gates", 0x10000001), EDIT_WORDS("ans", "afc-aiu-ans-dual-tunables", 1, 4, 0xff, 0, 5, 0),
                   EDIT_WORDS("ans", "command-accelerator-tunables", 2), EDIT_WORDS("ans", "storage-lane-common-tunables", 3), EDIT_WORDS("ans", "ccu-security-interrupt-tunables", 4)),
             ASL({ KEY("ans/clock-ids"), PROPERTY("ans/clock-gates", "Package () { 0x128, 2 }") "\n" PROPERTY("ans/clock-ids", "Package () { 0x15F, 0x15E, 0x160 }") "\n"
                   PROPERTY("ans/power-gates", "Package () { 0x10000001 }") },
                 { KEY("ans/tunable-table-bundle"), PROPERTY("ans/tunable-table-bundle", "\"pgibdglt\"") "\n"
                   PROPERTY("ans/afc-aiu-ans-dual-tunables", "Package () { 1, 4, 0xFF, 0, 5, 0 }") "\n" PROPERTY("ans/command-accelerator-tunables", "Package () { 2 }") "\n"
                   PROPERTY("ans/storage-lane-common-tunables", "Package () { 3 }") "\n" PROPERTY("ans/ccu-security-interrupt-tunables", "Package () { 4 }") }),
             NULL);
    ANS_CASE("ans-tunables-of-5-bytes", EDITS(EDIT_BYTES("ans", "command-accelerator-tunables", "\1\0\0\0\2")), NO_ASL, "ans/command-accelerator-tunables 5 value\n");

    // The SART is named, not numbered
    ANS_CASE("ans-iommu-parent-of-another-node", EDITS(EDIT_WORDS("ans", "iommu-parent", 0x109)), ASL({ KEY("ans/iommu-parent"), PROPERTY("ans/iommu-parent", "\"iop-ans-nub\"") }), NULL);
    ANS_CASE("ans-iommu-parent-of-no-node", EDITS(EDIT_WORDS("ans", "iommu-parent", 9999)), ASL({ KEY("ans/iommu-parent"), NULL }), "ans/iommu-parent 4 reference\n");
    ANS_CASE("ans-iommu-parent-of-8-bytes", EDITS(EDIT_WORDS("ans", "iommu-parent", 0x10a, 0x10a)), ASL({ KEY("ans/iommu-parent"), NULL }), "ans/iommu-parent 8 value\n");
    ANS_CASE("ans-iommu-parent-empty", EDITS(EDIT_BYTES("ans", "iommu-parent", "")), ASL({ KEY("ans/iommu-parent"), NULL }), "ans/iommu-parent 0 value\n");
    {
        // A node whose name is no string
        CONST TEST_PROPERTY Nameless[] = { TEST_WORDS ("AAPL,phandle", 0x200) };
        TEST_NODE           Nodes[ARRAY_SIZE(mAnsNodesOfM4MacBookPro) + 1];
        TEST_MACHINE        Machine = mM4MacBookProWholeAns;

        memcpy(Nodes, mAnsNodesOfM4MacBookPro, sizeof(mAnsNodesOfM4MacBookPro));
        Nodes[ARRAY_SIZE(mAnsNodesOfM4MacBookPro)] = (TEST_NODE) { 0, "\x80", Nameless, ARRAY_SIZE(Nameless) };
        Machine.ArmIoNodes                         = Nodes;
        Machine.ArmIoNodeCount                     = ARRAY_SIZE(Nodes);
        CheckAnsCase("ans-iommu-parent-of-a-node-without-a-name", &Machine, EDITS(EDIT_WORDS("ans", "iommu-parent", 0x200)), ASL({ KEY("ans/iommu-parent"), NULL }), "ans/iommu-parent 4 reference\n");
    }

    // One of each type with a value that does not fit it: skipped, and nothing else is
    ANS_CASE("ans-values-that-do-not-fit",
             EDITS(EDIT_WORDS("ans", "nvme-queue-entries", 64, 0), EDIT_WORDS("ans", "nvme-linear-sq", 1), EDIT_BYTES("ans", "namespaces", "\1\0\0\0\2\0"),
                   EDIT_BYTES("ans", "tunable-table-bundle", "pgibdglt"), EDIT_BYTES("iop-ans-nub", "compatible", "\0\0"), EDIT_BYTES("sart-ans", "power-canary-offset", "")),
             ASL({ KEY("ans/nvme-queue-entries"), NULL }, { KEY("ans/nvme-linear-sq"), NULL }, { KEY("ans/namespaces"), NULL }, { KEY("ans/tunable-table-bundle"), NULL },
                 { KEY("iop-ans-nub/compatible"), NULL }, { KEY("sart-ans/power-canary-offset"), NULL }),
             "ans/nvme-queue-entries 8 value\n" "ans/nvme-linear-sq 4 value\n" "ans/namespaces 6 value\n" "ans/tunable-table-bundle 8 value\n" "iop-ans-nub/compatible 2 value\n"
             "sart-ans/power-canary-offset 0 value\n");

    // More than a package holds
    {
        STATIC CHAR8    Lines[16384];
        UINT32          Value[300];
        CONST TEST_EDIT Edits[]  = { { "ans", "msp-bfh-params", Value, sizeof(Value) } };
        CONST ASL_EDIT  Change[] = { { KEY("ans/msp-bfh-params"), Lines } };
        UINTN           Index;

        for(Index = 0; Index < ARRAY_SIZE(Value); Index++) {
            Value[Index] = MadeUpWord(Index);
        }
        WordsLine(Lines, sizeof(Lines), "ans/msp-bfh-params", 0, 255);
        strcat(Lines, "\n");
        WordsLine(Lines + strlen(Lines), sizeof(Lines) - strlen(Lines), "ans/msp-bfh-params+1", 255, 45);
        ANS_CASE("ans-long-property", Edits, 1, Change, 1, NULL);
    }

    // Without the coprocessor's nub only its properties are missing
    ANS_CASE("ans-no-nub", EDITS(EDIT_NO_NODE("iop-ans-nub")),
             ASL({ KEY("iop-ans-nub/compatible"), NULL }, { KEY("iop-ans-nub/pre-loaded"), NULL }, { KEY("iop-ans-nub/running"), NULL }, { KEY("iop-ans-nub/power-managed"), NULL },
                 { KEY("iop-ans-nub/shutdown-sleep"), NULL }, { KEY("iop-ans-nub/quiesced"), NULL }, { KEY("iop-ans-nub/continuous-time"), NULL },
                 { KEY("iop-ans-nub/no-hibernate-sleep"), NULL }, { KEY("iop-ans-nub/cold-boot-after-hibernate"), NULL }, { KEY("iop-ans-nub/crashlog-non-fatal"), NULL }),
             NULL);

    // What the table does not name is not copied
    ANS_CASE("ans-unknown-property", EDITS(EDIT_WORDS("ans", "something-new", 1), EDIT_WORDS("sart-ans", "something-new", 1)), NO_ASL, NULL);
}

STATIC VOID CheckAnsProperties(VOID)
{
    ReadAsl("../AnsNode.asl", mAnsAsl, sizeof(mAnsAsl));

    ANS_CASE("ans-whole", NULL, 0, NO_ASL, NULL);
    Expect(mAnsDevice.Dsdt.PropertyCount == 31 && mDsdSize == 1813, "ans-whole: 31 properties, 1813 bytes as Windows hands the _DSD over");

    //
    // But for the properties the node is what it is without them: all up to the
    // properties, and the first four of these, byte for byte
    //
    {
        STATIC UINT8       Alone[65536];
        STATIC ANS_DEVICE  Device;
        CONST DSDT_DEVICE  *Devices[1] = { &Device.Dsdt };
        UINTN              AloneSize;
        UINTN              CrsCount;
        UINTN              WholeSize;
        CONST UINT8        *Crs;
        CONST UINT8        *WholeCrs;

        BuildMachine(&mM4MacBookPro);
        DescribeAns(BuiltTree()->DeviceTree, &mM4Node, &Device);
        Expect(Device.Dsdt.PropertyCount == 4 && strcmp(Device.Properties.Properties[0].Key, "memory-names") == 0 && strcmp(Device.Properties.Properties[1].Key, "interrupt-names") == 0 &&
               strcmp(Device.Properties.Properties[2].Key, "nvme-secure-bar") == 0 && strcmp(Device.Properties.Properties[3].Key, "sart-version") == 0,
               "a tree without the properties: the four of before");
        EvaluateDsd(&Device.Dsdt);
        Expect(mDsdSize == 366, "a tree without the properties: 366 bytes as Windows hands the _DSD over");
        AloneSize = DsdtSize(NULL, 0, Devices, 1);
        WholeSize = DsdtSize(NULL, 0, (CONST DSDT_DEVICE *[]){ &mAnsDevice.Dsdt }, 1);
        if(Expect(AloneSize <= sizeof(Alone) && DsdtBuild(0x8132, CREATOR_REVISION, NULL, 0, Devices, 1, Alone) == RETURN_SUCCESS && WholeSize <= sizeof(mTable) &&
                  DsdtBuild(0x8132, CREATOR_REVISION, NULL, 0, (CONST DSDT_DEVICE *[]){ &mAnsDevice.Dsdt }, 1, mTable) == RETURN_SUCCESS, "the node alone, without and with the properties")) {
            Crs      = FindDescriptors(Alone, AloneSize, 0x8a, 0x2b, &CrsCount);
            WholeCrs = FindDescriptors(mTable, WholeSize, 0x8a, 0x2b, &CrsCount);
            Expect(CrsCount == 15 && memcmp(Crs, WholeCrs, 15 * 46 + 5 * 9 + 2) == 0, "_CRS is the same, byte for byte");
            Expect(memmem(mTable, WholeSize, memmem(Alone, AloneSize, "memory-names", 12), Alone + AloneSize - (UINT8 *)memmem(Alone, AloneSize, "memory-names", 12)) != NULL,
                   "the properties of before are the same, byte for byte");
        }
    }

    CheckEveryAnsPropertyLeftOut();
    CheckAnsValues();
}
