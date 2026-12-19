/** @file
 The M4 MacBook Pro (Apple T8132) as its device tree has it, reduced to what
 Library/AppleDTLib reads: the cores, "ranges" of /arm-io, the serial port, the
 power manager, the disk controller, MTP and SMC, the memory map of the
 coprocessors, what the SMBIOS tables say about the machine. Taken from the tree
 iBoot handed over in SiliconNT's run R46 (SiliconNT docs/findings/0086, 0095);
 what the SMBIOS tables say from the tree macOS showed in run R108 (SiliconNT
 docs/findings/0223), with made-up serial numbers and ECID, as the real ones name
 the one machine; "l2-cache-size" from the tree of run R111. Addresses in "reg"
 are addresses on the bus. The MPIDRs are those the ten cores read in run R50
 (SiliconNT docs/lab/R50-all-cores-probe-plan/judge-1.txt, line 3), bits 0-23.

 SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/AppleTestTreeLib.h>

//
// Ten cores, 0-5 efficiency cores with 4 MiB of L2 cache, 6-9 performance cores
// with 16 MiB, started on core 6
//
STATIC CONST TEST_CPU mCpusOfM4[] = {
  { 0, 0x000, 0x00000, M4_CLIDR, "E", 0x400000,  "waiting" }, { 1, 0x001, 0x00001, M4_CLIDR, "E", 0x400000,  "waiting" },
  { 2, 0x002, 0x00002, M4_CLIDR, "E", 0x400000,  "waiting" }, { 3, 0x003, 0x00003, M4_CLIDR, "E", 0x400000,  "waiting" },
  { 4, 0x004, 0x00004, M4_CLIDR, "E", 0x400000,  "waiting" }, { 5, 0x005, 0x00005, M4_CLIDR, "E", 0x400000,  "waiting" },
  { 6, 0x100, 0x10100, M4_CLIDR, "P", 0x1000000, "running" }, { 7, 0x101, 0x10101, M4_CLIDR, "P", 0x1000000, "waiting" },
  { 8, 0x102, 0x10102, M4_CLIDR, "P", 0x1000000, "waiting" }, { 9, 0x103, 0x10103, M4_CLIDR, "P", 0x1000000, "waiting" },
};

STATIC CONST UINT64 mRangesOfM4[][3] = {
  { 0x0000000000ULL, 0x0200000000ULL, 0x3a0000000ULL }, { 0x0400000000ULL, 0x0400000000ULL, 0x004074000ULL },
  { 0x0408000000ULL, 0x0408000000ULL, 0x004074000ULL }, { 0x0410000000ULL, 0x0410000000ULL, 0x004074000ULL },
  { 0x0418000000ULL, 0x0418000000ULL, 0x004074000ULL }, { 0x0800000000ULL, 0x0800000000ULL, 0x200000000ULL },
  { 0x0c00000000ULL, 0x0c00000000ULL, 0x200000000ULL }, { 0x1000000000ULL, 0x1000000000ULL, 0x200000000ULL },
  { 0x1400000000ULL, 0x1400000000ULL, 0x200000000ULL }, { 0x0a00000000ULL, 0x0a00000000ULL, 0x080000000ULL },
  { 0x0e00000000ULL, 0x0e00000000ULL, 0x080000000ULL }, { 0x1200000000ULL, 0x1200000000ULL, 0x080000000ULL },
  { 0x1600000000ULL, 0x1600000000ULL, 0x080000000ULL }, { 0x1c50000000ULL, 0x1c50000000ULL, 0x010000000ULL },
  { 0x1c60000000ULL, 0x1c60000000ULL, 0x010000000ULL }, { 0x1c70000000ULL, 0x1c70000000ULL, 0x010000000ULL },
  { 0x1c80000000ULL, 0x1c80000000ULL, 0x010000000ULL }, { 0x0404000000ULL, 0x0404000000ULL, 0x000074000ULL },
  { 0x040c000000ULL, 0x040c000000ULL, 0x000074000ULL }, { 0x0414000000ULL, 0x0414000000ULL, 0x000074000ULL },
  { 0x041c000000ULL, 0x041c000000ULL, 0x000074000ULL }, { 0x0490000000ULL, 0x0490000000ULL, 0x007060000ULL },
  { 0x1cb0000000ULL, 0x1cb0000000ULL, 0x010000000ULL }, { 0x0bc0000000ULL, 0x0bc0000000ULL, 0x020000000ULL },
  { 0x0b80000000ULL, 0x0b80000000ULL, 0x040000000ULL }, { 0x0ac0000000ULL, 0x0ac0000000ULL, 0x020000000ULL },
  { 0x0a80000000ULL, 0x0a80000000ULL, 0x040000000ULL },
};

//
// The table of interrupt numbers m1n1 makes from the tree (src/hv/hv_layout.c,
// hv_aicmap() of SiliconNT/m1n1 622c9313): every value of "interrupts" that goes
// to the AIC, sorted, each once. 397 numbers, as the firmware printed in run R33.
//
STATIC CONST UINT32 mAicToGicOfM4MacBookPro[] = {
  0, 22, 23, 77, 88, 91, 94, 97, 100, 103, 116, 119, 122, 125, 133, 134,
  135, 136, 137, 138, 139, 140, 141, 142, 143, 144, 145, 215, 256, 257, 266, 268,
  277, 301, 303, 304, 305, 306, 307, 308, 309, 316, 320, 322, 324, 327, 330, 333,
  336, 339, 342, 345, 352, 369, 370, 371, 372, 382, 387, 389, 390, 391, 392, 393,
  396, 397, 398, 399, 400, 401, 402, 403, 404, 405, 407, 423, 424, 425, 426, 427,
  428, 429, 433, 434, 435, 436, 457, 461, 465, 475, 478, 496, 499, 500, 501, 502,
  503, 504, 505, 507, 513, 518, 520, 522, 552, 553, 554, 555, 556, 557, 558, 561,
  562, 563, 564, 566, 567, 568, 569, 570, 571, 572, 573, 574, 575, 576, 577, 578,
  579, 580, 581, 582, 583, 584, 585, 586, 587, 588, 589, 590, 591, 592, 593, 594,
  595, 596, 597, 604, 612, 629, 630, 642, 653, 654, 655, 656, 667, 669, 670, 671,
  672, 676, 677, 678, 681, 688, 731, 732, 733, 734, 739, 741, 743, 744, 748, 749,
  750, 760, 803, 804, 805, 806, 813, 815, 817, 818, 822, 823, 824, 834, 877, 878,
  879, 880, 881, 892, 893, 894, 895, 932, 945, 948, 949, 955, 963, 964, 965, 966,
  967, 970, 975, 976, 977, 978, 990, 992, 993, 994, 995, 996, 997, 999, 1003, 1004,
  1005, 1006, 1018, 1019, 1020, 1022, 1023, 1040, 1041, 1042, 1046, 1056, 1058, 1060, 1061, 1062,
  1063, 1064, 1065, 1066, 1071, 1072, 1074, 1078, 1079, 1080, 1081, 1083, 1091, 1093, 1113, 1114,
  1115, 1116, 1146, 1147, 1184, 1231, 1232, 1233, 1240, 1249, 1250, 1251, 1267, 1268, 1269, 1270,
  1271, 1272, 1273, 1279, 1280, 1281, 1282, 1283, 1287, 1288, 1289, 1290, 1291, 1292, 1293, 1294,
  1295, 1296, 1297, 1298, 1299, 1300, 1301, 1302, 1303, 1304, 1305, 1306, 1307, 1308, 1309, 1310,
  1311, 1312, 1314, 1316, 1317, 1318, 1319, 1329, 1330, 1331, 1332, 1333, 1334, 1335, 1341, 1342,
  1343, 1344, 1345, 1349, 1350, 1351, 1352, 1353, 1354, 1355, 1356, 1357, 1358, 1359, 1360, 1361,
  1362, 1363, 1364, 1365, 1366, 1367, 1368, 1369, 1370, 1371, 1372, 1373, 1374, 1376, 1378, 1379,
  1380, 1381, 1453, 1454, 1455, 1456, 1457, 1458, 1459, 1465, 1466, 1467, 1468, 1469, 1473, 1474,
  1475, 1476, 1477, 1478, 1479, 1480, 1481, 1482, 1483, 1484, 1485, 1486, 1487, 1488, 1489, 1490,
  1491, 1492, 1493, 1494, 1495, 1496, 1497, 1498, 1500, 1502, 1503, 1504, 1505,
};

CONST TEST_PROPERTY gTreeUart0[] = {
  TEST_WORDS ("reg", 0xAD200000, 1, 0x4000, 0),
};

//
// The power manager: the first two of its 49 "reg" entries, the first six of the 16
// entries of "ps-regs", two of the 393 entries of "devices": 147 (ANS: flags 0x20,
// addr_offset 7, psreg_idx 5) and 325 (ANS-V, flags 0x10, virtual); the first four
// of the 12 entries of "perf-domains", and the steps of the two domains of the
// cores, ECPU (1) and PCPU (5)
//
CONST UINT8 gPmgrDevicesOfM4[2 * 48] = {
  0x20, 0x00, 0x00, 0x00, 0x86, 0x00, 0x00, 0x00, 0x41, 0x02, 0x07, 0x05, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x94, 0x00, 0x00, 0x00, 0x00, 0x00,
  'A', 'N', 'S', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x10, 0x00, 0x00, 0x00, 0x94, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7b, 0x01, 0x00, 0x00, 0x00, 0x00,
  'A', 'N', 'S', '-', 'V', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

STATIC CONST UINT8 mPerfDomainsOfM4[4 * 28] = {
  0x00, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x01, 0x00, 0x00,
  'S', 'O', 'C', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x01, 0x01, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  'E', 'C', 'P', 'U', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x02, 0x04, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x01, 0x00, 0x00,
  'D', 'C', 'S', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x05, 0x01, 0x01, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  'P', 'C', 'P', 'U', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

CONST TEST_PROPERTY gTreePmgr[] = {
  TEST_TEXT ("compatible", "pmgr1,t8132"),
  TEST_WORDS ("ps-regs",
    0, 0, 0xFFF, 0, 0x100, 0x3887FF9E, 0, 0x200, 0x7FFFE760,
    0, 0x300, 0xFFFFC003, 0, 0x400, 0x7DFFFFFF, 0, 0x500, 0x1F7C0),
  TEST_WORDS ("reg", 0x80700000, 1, 0xCC000, 0, 0x88280000, 1, 0x80000, 0),
  { "devices", gPmgrDevicesOfM4, sizeof (gPmgrDevicesOfM4) },
  TEST_WORDS ("voltage-states5-sram",
    912000, 790, 1260000, 790, 1512000, 790, 1800000, 820, 2088000, 845,
    2352000, 865, 2616000, 890, 2868000, 910, 3096000, 945, 3300000, 980,
    3468000, 985, 3624000, 1000, 3756000, 1030, 3876000, 1050, 3936000, 1050,
    3984000, 1050, 4044000, 1050, 4104000, 1050, 4416000, 1115, 4464000, 1115),
  TEST_WORDS ("voltage-states1-sram",
    900000, 790, 1080000, 790, 1476000, 795, 1860000, 840,
    2172000, 885, 2496000, 930, 2808000, 1005, 2892000, 1005),
  { "perf-domains", mPerfDomainsOfM4, sizeof (mPerfDomainsOfM4) },
};

STATIC CONST TEST_PROPERTY mReadAns[] = {
  TEST_WORDS ("nvme-interrupt-idx", 4),
  TEST_EMPTY ("clock-gates"),
  TEST_WORDS ("interrupts", 0x3EC, 0x3EB, 0x3EE, 0x3ED, 0x3FA),
  TEST_EMPTY ("nvme-secure-bar"),
  TEST_WORDS ("reg",
    0x81600000, 2, 0x88000, 0, 0x81050000, 2, 0x4000, 0, 0, 0, 0, 0, 0x85CC0000, 2, 0x60000, 0,
    0x83000000, 2, 0x1000000, 0, 0x85B90000, 2, 0xC000, 0, 0x85D47C00, 2, 0x4000, 0, 0x85D60000, 2, 0x8000, 0,
    0x85D70000, 2, 0x8000, 0, 0xC5CC0000, 2, 0x10000, 0, 0x85C00000, 2, 0x4000, 0, 0x85C20000, 2, 0x4000, 0,
    0x85B00000, 2, 0x30000, 0),
};

STATIC CONST TEST_PROPERTY mReadSartAns[] = {
  TEST_WORDS ("sart-version", 3),
  TEST_TEXT ("compatible", "sart,coastguard"),
  TEST_WORDS ("reg", 0x85C50000, 2, 0xC000, 0, 0x85D44000, 2, 0x4000, 0, 0x85CC0000, 2, 0x4000, 0),
};

STATIC CONST TEST_PROPERTY mReadSmc[] = {
  TEST_WORDS ("reg", 0x8C600000, 1, 0x88000, 0, 0x8C050000, 1, 0x4000, 0, 0x8C810000, 1, 0x100, 0),
  TEST_WORDS ("interrupts", 0x232, 0x231, 0x234, 0x233),
};

STATIC CONST TEST_PROPERTY mReadIopSmcNub[] = {
  TEST_WORDS ("region-base", 0x8DE00000, 3),
  TEST_WORDS ("region-size", 0x100000, 0),
};

STATIC CONST TEST_PROPERTY mReadSmcPmu[] = {
  TEST_WORDS ("has_lid_open_sensor", 1),
};

STATIC CONST TEST_PROPERTY mReadDockchannelMtp[] = {
  TEST_WORDS ("interrupts", 0x445),
  TEST_WORDS ("reg",
    0x94B00000, 1, 0x1000, 0, 0x94B14000, 1, 0x1000, 0, 0x94B30000, 1, 0x1000, 0,
    0x94B34000, 1, 0x1000, 0, 0x94B28000, 1, 0x1000, 0, 0x94B2C000, 1, 0x1000, 0),
};

STATIC CONST TEST_PROPERTY mReadMtp[] = {
  TEST_WORDS ("interrupts", 0x45A, 0x459, 0x45C, 0x45B),
  TEST_WORDS ("reg", 0x94600000, 1, 0x88000, 0, 0x94050000, 1, 0x4000, 0),
  TEST_WORDS ("segment-ranges",
    0x94C00000, 3, 0x1000000, 0, 0x94C00000, 3, 0x5F000, 3,
    0x94C5F000, 3, 0x105F000, 0, 0x94C5F000, 3, 0x6C000, 2,
    0x4D58000, 0x100, 0x10CB000, 0, 0x4D58000, 0x100, 0x3000, 0xA),
};

STATIC CONST TEST_PROPERTY mReadDartMtp[] = {
  TEST_WORDS ("interrupts", 0x443),
  TEST_WORDS ("reg", 0x94800000, 1, 0xC000, 0, 0x94810000, 1, 0x4000, 0, 0x882A4000, 1, 0x4000, 0),
};

STATIC CONST TEST_NODE mArmIoOfM4[] = {
  TEST_NODE_OF (0, "uart0", gTreeUart0),
  TEST_NODE_OF (0, "pmgr", gTreePmgr),
  TEST_NODE_OF (0, "ans", mReadAns),
  TEST_NODE_OF (0, "sart-ans", mReadSartAns),
  TEST_NODE_OF (0, "smc", mReadSmc),
  TEST_NODE_OF (1, "iop-smc-nub", mReadIopSmcNub),
  TEST_NODE_OF (2, "smc-pmu", mReadSmcPmu),
  TEST_NODE_OF (0, "dockchannel-mtp", mReadDockchannelMtp),
  TEST_NODE_OF (0, "mtp", mReadMtp),
  TEST_NODE_OF (0, "dart-mtp", mReadDartMtp),
};

//
// /chosen: the ECID, the DRAM, and four of the 79 regions of the memory map of the
// coprocessors: one in DRAM that holds most of it (24), the SRAM of AOP (31), of MTP
// (91) and of PMP (32)
//
STATIC CONST TEST_PROPERTY mChosenOfM4[] = {
  TEST_WORDS ("unique-chip-id", 0x6789ABCD, 0x00012345),
  TEST_WORDS ("dram-size", 0, 4),
  TEST_TEXT ("dram-type", "LPDDR5"),
  TEST_WORDS ("dram-base", 0, 0x100),
  TEST_PADDED_TEXT ("dram-vendor", "Micron", 16),
};

STATIC CONST TEST_PROPERTY mTreeCarveoutMemoryMap[] = {
  TEST_WORDS ("region-id-24", 0x02E70000, 0x100, 0xD87A0000, 3),
  TEST_WORDS ("region-id-31", 0x90C00000, 3, 0x2F0000, 0),
  TEST_WORDS ("region-id-91", 0x94C00000, 3, 0x140000, 0),
  TEST_WORDS ("region-id-32", 0x80500000, 3, 0xC0000, 0),
};

STATIC CONST TEST_NODE mChosenNodesOfM4[] = {
  TEST_NODE_OF (0, "carveout-memory-map", mTreeCarveoutMemoryMap),
};

STATIC CONST TEST_PROPERTY mRootOfM4[] = {
  TEST_PADDED_TEXT ("serial-number", "SERIAL0123", 32),
  TEST_TEXT ("target-type", "J604"),
  TEST_TEXT ("manufacturer", "Apple Inc."),
  TEST_PADDED_TEXT ("region-info", "CH/A", 32),
  TEST_TEXT ("model", "Mac16,1"),
  TEST_PADDED_TEXT ("mlb-serial-number", "MLBSERIAL012345678", 32),
  TEST_PADDED_TEXT ("model-number", "MW2U3", 32),
};

STATIC CONST TEST_PROPERTY mProductOfM4[] = {
  TEST_TEXT ("product-soc-name", "Apple M4"),
};

STATIC CONST TEST_NODE mRootNodesOfM4[] = {
  TEST_NODE_OF (0, "product", mProductOfM4),
};

//
// The machine as m1n1 hands it to the firmware, with the table of interrupt numbers
//
CONST TEST_MACHINE gM4 = {
  0x8132,
  mCpusOfM4, ARRAY_SIZE (mCpusOfM4),
  mRangesOfM4, ARRAY_SIZE (mRangesOfM4),
  mAicToGicOfM4MacBookPro, ARRAY_SIZE (mAicToGicOfM4MacBookPro),
  mArmIoOfM4, ARRAY_SIZE (mArmIoOfM4),
  mChosenOfM4, ARRAY_SIZE (mChosenOfM4),
  mChosenNodesOfM4, ARRAY_SIZE (mChosenNodesOfM4),
  mRootOfM4, ARRAY_SIZE (mRootOfM4),
  mRootNodesOfM4, ARRAY_SIZE (mRootNodesOfM4),
};

//
// The same with core 6 alone in the tree, as m1n1's hypervisor tooling makes it when
// it starts a guest on one core (proxyclient/m1n1/hv/__init__.py, "if not self.smp")
//
CONST TEST_MACHINE gM4OneCore = {
  0x8132,
  &mCpusOfM4[6], 1,
  mRangesOfM4, ARRAY_SIZE (mRangesOfM4),
  mAicToGicOfM4MacBookPro, ARRAY_SIZE (mAicToGicOfM4MacBookPro),
  mArmIoOfM4, ARRAY_SIZE (mArmIoOfM4),
  mChosenOfM4, ARRAY_SIZE (mChosenOfM4),
  mChosenNodesOfM4, ARRAY_SIZE (mChosenNodesOfM4),
  mRootOfM4, ARRAY_SIZE (mRootOfM4),
  mRootNodesOfM4, ARRAY_SIZE (mRootNodesOfM4),
};

//
// A made-up machine with another shape: eight cores, two efficiency cores and two
// clusters of three performance cores, started on core 2, none with
// "l2-cache-size"; its "ranges" are not in the order of their addresses, one is
// empty, and the serial port is in the second.
// The power manager has a performance domain for each cluster, ECPU0, PCPU0 and
// PCPU1, the fastest step in the last, and one of SOC that is faster still.
//
STATIC CONST TEST_CPU mCpusOfOther[] = {
  { 0, 0x000, 0x00000, M4_CLIDR, "E", 0, "waiting" }, { 1, 0x001, 0x00001, M4_CLIDR, "E", 0, "waiting" },
  { 2, 0x100, 0x10100, M4_CLIDR, "P", 0, "running" }, { 3, 0x101, 0x10101, M4_CLIDR, "P", 0, "waiting" },
  { 4, 0x102, 0x10102, M4_CLIDR, "P", 0, "waiting" }, { 5, 0x200, 0x10200, M4_CLIDR, "P", 0, "waiting" },
  { 6, 0x201, 0x10201, M4_CLIDR, "P", 0, "waiting" }, { 7, 0x202, 0x10202, M4_CLIDR, "P", 0, "waiting" },
};

STATIC CONST UINT64 mRangesOfOther[][3] = {
  { 0x500000000ULL, 0x580000000ULL, 0x020000000ULL },
  { 0x000000000ULL, 0x280000000ULL, 0x100000000ULL },
  { 0x100000000ULL, 0x0c0000000ULL, 0x010000000ULL },
  { 0x700000000ULL, 0x700000000ULL, 0x000000000ULL },
};

STATIC CONST TEST_PROPERTY mUart0OfOther[] = {
  TEST_WORDS ("reg", 0x39200000, 0, 0x4000, 0),
};

STATIC CONST UINT8 mPerfDomainsOfOther[4 * 28] = {
  [0 * 28] = 0, [0 * 28 + 12] = 'S', 'O', 'C',
  [1 * 28] = 1, [1 * 28 + 12] = 'E', 'C', 'P', 'U', '0',
  [2 * 28] = 2, [2 * 28 + 12] = 'P', 'C', 'P', 'U', '0',
  [3 * 28] = 3, [3 * 28 + 12] = 'P', 'C', 'P', 'U', '1',
};

STATIC CONST TEST_PROPERTY mPmgrOfOther[] = {
  TEST_WORDS ("voltage-states0-sram", 600000, 700, 5000000, 900),
  TEST_WORDS ("voltage-states1-sram", 1000000, 700, 2000000, 800),
  TEST_WORDS ("voltage-states2-sram", 3000000, 900),
  TEST_WORDS ("voltage-states3-sram", 1500000, 800, 3500000, 1000),
  { "perf-domains", mPerfDomainsOfOther, sizeof (mPerfDomainsOfOther) },
};

STATIC CONST TEST_NODE mArmIoOfOther[] = {
  TEST_NODE_OF (0, "uart0", mUart0OfOther),
  TEST_NODE_OF (0, "pmgr", mPmgrOfOther),
};

CONST TEST_MACHINE gOther = {
  0x6000,
  mCpusOfOther, ARRAY_SIZE (mCpusOfOther),
  mRangesOfOther, ARRAY_SIZE (mRangesOfOther),
  NULL, 0,
  mArmIoOfOther, ARRAY_SIZE (mArmIoOfOther),
};

