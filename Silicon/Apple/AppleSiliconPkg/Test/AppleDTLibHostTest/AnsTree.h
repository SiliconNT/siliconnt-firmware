/** @file
  The disk controller of the M4 MacBook Pro as its Apple device tree has it: ans with
  its child iop-ans-nub, and sart-ans. All their properties, in the order of the tree,
  are those of the tree iBoot handed over in SiliconNT's run R46 (SiliconNT
  docs/findings/0086); addresses in "reg" are addresses on the bus.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef ANS_TREE_H_
#define ANS_TREE_H_

#include "HostTest.h"

// /arm-io/ans
STATIC CONST TEST_PROPERTY mTreeAns[] = {
    TEST_WORDS ("nvme-interrupt-idx", 4),
    TEST_WORDS ("iop-version", 1),
    TEST_EMPTY ("clock-gates"),
    TEST_WORDS ("nvme-queue-entries", 0x40),
    TEST_WORDS ("AAPL,phandle", 0x108),
    TEST_EMPTY ("nvme-linear-sq"),
    TEST_WORDS ("iommu-parent", 0x10A),
    TEST_WORDS ("nand-debug", 1, 0),
    TEST_WORDS ("namespaces",
        1, 1, 0, 2, 8, 0x300, 3, 0xD,
        0x8000),
    TEST_WORDS ("interrupt-parent", 0xD5),
    TEST_TEXT ("compatible", "iop,ascwrap-v6"),
    TEST_WORDS ("msp-bfh-params",
        0x10001, 0xDEADBEEF, 2, 0x68, 0xFFFFFFFF, 0x2A0001, 0x8C00, 0x8E087802,
        0x368819, 0x6B398E7C, 0x9048000D, 0, 0x9054, 0x90500000, 0xF000, 0xF000905C,
        0x20000, 0x8900018, 0x402000, 0x106108A8, 0x8900400, 0x1402000, 0x106108A8, 0x30400,
        0x614D0010, 0x6F6F4263, 0x6736316B, 0x4D5F345F, 0x4424C, 0x10004, 0),
    TEST_WORDS ("nvme-num-sl", 3),
    TEST_WORDS ("interrupts", 0x3EC, 0x3EB, 0x3EE, 0x3ED, 0x3FA),
    TEST_WORDS ("clock-ids", 0x15F, 0x15E, 0x160),
    TEST_EMPTY ("ignore-gating"),
    TEST_EMPTY ("nvme-secure-bar"),
    TEST_TEXT ("role", "ANS2"),
    TEST_TEXT ("tunable-table-bundle", "pgibdglt"),
    TEST_TEXT ("device_type", "ans"),
    TEST_EMPTY ("power-gates"),
    TEST_WORDS ("reg",
        0x81600000, 2, 0x88000, 0,
        0x81050000, 2, 0x4000, 0,
        0, 0, 0, 0,
        0x85CC0000, 2, 0x60000, 0,
        0x83000000, 2, 0x1000000, 0,
        0x85B90000, 2, 0xC000, 0,
        0x85D47C00, 2, 0x4000, 0,
        0x85D60000, 2, 0x8000, 0,
        0x85D70000, 2, 0x8000, 0,
        0xC5CC0000, 2, 0x10000, 0,
        0x85C00000, 2, 0x4000, 0,
        0x85C20000, 2, 0x4000, 0,
        0x85B00000, 2, 0x30000, 0),
    TEST_EMPTY ("afc-aiu-ans-dual-tunables"),
    TEST_EMPTY ("command-accelerator-tunables"),
    TEST_EMPTY ("storage-lane-common-tunables"),
    TEST_EMPTY ("ccu-security-interrupt-tunables"),
};

// /arm-io/ans/iop-ans-nub
STATIC CONST TEST_PROPERTY mTreeIopAnsNub[] = {
    TEST_EMPTY ("shutdown-sleep"),
    TEST_EMPTY ("quiesced"),
    TEST_TEXT ("compatible", "iop-nub,rtbuddy-v2"),
    TEST_WORDS ("AAPL,phandle", 0x109),
    TEST_WORDS ("region-base", 0xE6DA4000, 0x103),
    TEST_WORDS ("power-managed", 1),
    TEST_WORDS ("region-size", 0x19000000, 0),
    TEST_EMPTY ("continuous-time"),
    TEST_EMPTY ("cold-boot-after-hibernate"),
    TEST_EMPTY ("no-hibernate-sleep"),
    TEST_EMPTY ("crashlog-non-fatal"),
    TEST_TEXT ("uuid", "00000000-0000-0000-0000-000000000000"),
    TEST_TEXT ("segment-names", "__TEXT;__DATA"),
    TEST_WORDS ("segment-ranges",
        0x4000, 0x100, 0, 0, 0x4000, 0x100, 0x244000, 1,
        0xFF940000, 0x103, 0x244000, 0, 0xFF940000, 0x103, 0x464000, 0),
    TEST_WORDS ("pre-loaded", 1),
    TEST_WORDS ("running", 1),
};

// /arm-io/sart-ans
STATIC CONST TEST_PROPERTY mTreeSartAns[] = {
    TEST_WORDS ("sart-version", 3),
    TEST_WORDS ("power-canary-offset", 0),
    TEST_EMPTY ("sart-power-managed"),
    TEST_TEXT ("compatible", "sart,coastguard"),
    TEST_WORDS ("AAPL,phandle", 0x10A),
    TEST_WORDS ("sart-power-reg-offset", 0x13E8),
    TEST_WORDS ("reg",
        0x85C50000, 2, 0xC000, 0,
        0x85D44000, 2, 0x4000, 0,
        0x85CC0000, 2, 0x4000, 0),
    TEST_TEXT ("device_type", "sart"),
};

STATIC CONST TEST_NODE mAnsNodesOfM4MacBookPro[] = {
    TEST_NODE_OF (0, "ans", mTreeAns),
    TEST_NODE_OF (1, "iop-ans-nub", mTreeIopAnsNub),
    TEST_NODE_OF (0, "sart-ans", mTreeSartAns),
};

//
// The M4 MacBook Pro as m1n1 hands it to the firmware: its power manager, its disk
// controller with all its properties, and the table of interrupt numbers
//
STATIC CONST TEST_MACHINE mM4MacBookProWholeAns = {
    0x8132,
    mCpusOfM4MacBookPro, ARRAY_SIZE(mCpusOfM4MacBookPro),
    mRangesOfM4MacBookPro, ARRAY_SIZE(mRangesOfM4MacBookPro),
    { 0x1ad200000ULL, 0x4000 },
    NULL,
    mAicToGicOfM4MacBookPro, ARRAY_SIZE(mAicToGicOfM4MacBookPro),
    TestUartNamed,
    &mPmgrOfM4MacBookPro, NULL,
    mAnsNodesOfM4MacBookPro, ARRAY_SIZE(mAnsNodesOfM4MacBookPro),
};

#endif // ANS_TREE_H_
