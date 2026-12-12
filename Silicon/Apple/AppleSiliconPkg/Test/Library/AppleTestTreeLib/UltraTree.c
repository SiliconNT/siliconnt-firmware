/** @file
 The cores of the M1 Ultra (Apple T6002), two dies of ten cores each. No device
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
  { 0,  0x000, 0x00000, "E", 0x400000, "waiting" }, { 1,  0x001, 0x00001, "E", 0x400000, "waiting" },
  { 2,  0x100, 0x10100, "P", 0xc00000, "running" }, { 3,  0x101, 0x10101, "P", 0xc00000, "waiting" },
  { 4,  0x102, 0x10102, "P", 0xc00000, "waiting" }, { 5,  0x103, 0x10103, "P", 0xc00000, "waiting" },
  { 6,  0x200, 0x10200, "P", 0xc00000, "waiting" }, { 7,  0x201, 0x10201, "P", 0xc00000, "waiting" },
  { 8,  0x202, 0x10202, "P", 0xc00000, "waiting" }, { 9,  0x203, 0x10203, "P", 0xc00000, "waiting" },
  { 10, 0x800, 0x00800, "E", 0x400000, "waiting" }, { 11, 0x801, 0x00801, "E", 0x400000, "waiting" },
  { 12, 0x900, 0x10900, "P", 0xc00000, "waiting" }, { 13, 0x901, 0x10901, "P", 0xc00000, "waiting" },
  { 14, 0x902, 0x10902, "P", 0xc00000, "waiting" }, { 15, 0x903, 0x10903, "P", 0xc00000, "waiting" },
  { 16, 0xa00, 0x10a00, "P", 0xc00000, "waiting" }, { 17, 0xa01, 0x10a01, "P", 0xc00000, "waiting" },
  { 18, 0xa02, 0x10a02, "P", 0xc00000, "waiting" }, { 19, 0xa03, 0x10a03, "P", 0xc00000, "waiting" },
};

CONST TEST_MACHINE gM1Ultra = {
  0x6002,
  mCpusOfM1Ultra, ARRAY_SIZE (mCpusOfM1Ultra),
};
