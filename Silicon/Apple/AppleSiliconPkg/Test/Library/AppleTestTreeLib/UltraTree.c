/** @file
 The cores of the M1 Ultra and of the M5 Ultra, two dies each.

 The M1 Ultra (Apple T6002), two dies of ten cores each. No device
 tree of this chip was at hand; the cores are taken from Asahi Linux's tree
 (AsahiLinux/linux, commit 6ba0637d1ed9, arch/arm64/boot/dts/apple/,
 t600x-common.dtsi lines 66-225 for die 0, t6002.dtsi lines 73-232 for die 1),
 whose "reg" of a core is its MPIDR, bits 0-23; m1n1 checks each against the
 core's own MPIDR_EL1 before it starts Linux (AsahiLinux/m1n1 cf37927d,
 src/kboot.c, dt_set_cpus()). Apple's "reg" is the same without bit 16 (SiliconNT
 docs/findings/0239; inferred for die 1, and the firmware does not read it).
 "l2-cache-size" is the "cache-size" of the L2 cache the core names in
 "next-level-cache". The cores of die 1 come after those of die 0, as in Linux's
 tree.

 Which core is running is not known for this chip; as on the M4, it is taken to
 be the first performance core.

 SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/AppleTestTreeLib.h>

//
// Die 0: two efficiency cores, two clusters of four performance cores. Die 1: the
// same, with bit 11 set in "reg" and in the MPIDR.
//
STATIC CONST TEST_CPU mCpusOfM1Ultra[] = {
  { 0,  0x000, 0x00000, M4_CLIDR, "E", 0x400000, "waiting" }, { 1,  0x001, 0x00001, M4_CLIDR, "E", 0x400000, "waiting" },
  { 2,  0x100, 0x10100, M4_CLIDR, "P", 0xc00000, "running" }, { 3,  0x101, 0x10101, M4_CLIDR, "P", 0xc00000, "waiting" },
  { 4,  0x102, 0x10102, M4_CLIDR, "P", 0xc00000, "waiting" }, { 5,  0x103, 0x10103, M4_CLIDR, "P", 0xc00000, "waiting" },
  { 6,  0x200, 0x10200, M4_CLIDR, "P", 0xc00000, "waiting" }, { 7,  0x201, 0x10201, M4_CLIDR, "P", 0xc00000, "waiting" },
  { 8,  0x202, 0x10202, M4_CLIDR, "P", 0xc00000, "waiting" }, { 9,  0x203, 0x10203, M4_CLIDR, "P", 0xc00000, "waiting" },
  { 10, 0x800, 0x00800, M4_CLIDR, "E", 0x400000, "waiting" }, { 11, 0x801, 0x00801, M4_CLIDR, "E", 0x400000, "waiting" },
  { 12, 0x900, 0x10900, M4_CLIDR, "P", 0xc00000, "waiting" }, { 13, 0x901, 0x10901, M4_CLIDR, "P", 0xc00000, "waiting" },
  { 14, 0x902, 0x10902, M4_CLIDR, "P", 0xc00000, "waiting" }, { 15, 0x903, 0x10903, M4_CLIDR, "P", 0xc00000, "waiting" },
  { 16, 0xa00, 0x10a00, M4_CLIDR, "P", 0xc00000, "waiting" }, { 17, 0xa01, 0x10a01, M4_CLIDR, "P", 0xc00000, "waiting" },
  { 18, 0xa02, 0x10a02, M4_CLIDR, "P", 0xc00000, "waiting" }, { 19, 0xa03, 0x10a03, M4_CLIDR, "P", 0xc00000, "waiting" },
};

CONST TEST_MACHINE gM1Ultra = {
  0x6002,
  mCpusOfM1Ultra, ARRAY_SIZE (mCpusOfM1Ultra),
};

/**
 The M5 Ultra (Apple T6050, two dies), 36 cores. "reg", "cpu-id", "cluster-id"
 and the order of the cores are those of the tree t6050-j775d in the restore
 image of macOS 27.2 (SiliconNT re-materials/p0032-g7/adt-cpus.txt):
 on each die two clusters of six M cores, then one of six P cores; the cores of
 die 1 have bit 12 set in "reg". The MPIDRs are the "reg" of Aurora's Linux tree
 of the chip, t6050-ultra.dtsi lines 30-65 (aurora-silicon/linux 15e9687f1120),
 which have bit 18 set for the M cores and bit 16 for the P cores (SiliconNT
 docs/findings/0239, conclusion 3 and evidence 2). "cluster-type" and
 "l2-cache-size", 8 MiB for an M cluster and 16 MiB for a P cluster, are those of
 docs/findings/0239, conclusion 10.

 No CLIDR_EL1 of this chip was at hand. Its M cores have two levels of cache, its
 P cores three: private levels 1 and 2, a level 3 the cluster shares
 (docs/findings/0239, conclusion 16). The M cores get the M4's value; the P cores
 a value made up from it with a unified level 3, M5_P_CLIDR. Which core is
 running is not known either; as on the M4, it is taken to be the first P core.
**/
#define M5_P_CLIDR  0x80000123

#define M5_M(Number, Reg)  { Number, Reg, 0x40000 | (Reg), M4_CLIDR, "M", 0x800000, "waiting" }
#define M5_P(Number, Reg)  { Number, Reg, 0x10000 | (Reg), M5_P_CLIDR, "P", 0x1000000, "waiting" }

STATIC CONST TEST_CPU mCpusOfM5Ultra[] = {
  M5_M (0, 0x000),  M5_M (1, 0x001),  M5_M (2, 0x002),  M5_M (3, 0x003),  M5_M (4, 0x004),  M5_M (5, 0x005),
  M5_M (6, 0x100),  M5_M (7, 0x101),  M5_M (8, 0x102),  M5_M (9, 0x103),  M5_M (10, 0x104), M5_M (11, 0x105),
  { 12, 0x200, 0x10200, M5_P_CLIDR, "P", 0x1000000, "running" },
  M5_P (13, 0x201), M5_P (14, 0x202), M5_P (15, 0x203), M5_P (16, 0x204), M5_P (17, 0x205),
  M5_M (18, 0x1000), M5_M (19, 0x1001), M5_M (20, 0x1002), M5_M (21, 0x1003), M5_M (22, 0x1004), M5_M (23, 0x1005),
  M5_M (24, 0x1100), M5_M (25, 0x1101), M5_M (26, 0x1102), M5_M (27, 0x1103), M5_M (28, 0x1104), M5_M (29, 0x1105),
  M5_P (30, 0x1200), M5_P (31, 0x1201), M5_P (32, 0x1202), M5_P (33, 0x1203), M5_P (34, 0x1204), M5_P (35, 0x1205),
};

CONST TEST_MACHINE gM5Ultra = {
  0x6050,
  mCpusOfM5Ultra, ARRAY_SIZE (mCpusOfM5Ultra),
};
