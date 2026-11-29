/** @file
  The GIC the EL2 layer emulates, as far as the firmware has to know its shape
  (SiliconNT docs/design/el2-gic.md; m1n1, src/hv/hv.h and src/hv/hv_vgic.c).

  The Distributor is at PcdGicDistributorBase. The Redistributor of the core
  m1n1 numbers n is two 64 KB frames at
  PcdGicRedistributorsBase + n * EMULATED_GIC_REDISTRIBUTOR_SIZE: the place
  depends on the number of the core, not on how many cores there are, so the
  range that holds them is the highest core number plus one Redistributors
  long. The memory map and the MADT both describe the range with this length.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef EMULATED_GIC_H_
#define EMULATED_GIC_H_

#include <Base.h>

#define EMULATED_GIC_DISTRIBUTOR_SIZE    0x10000ULL
#define EMULATED_GIC_REDISTRIBUTOR_SIZE  0x20000ULL

#endif // EMULATED_GIC_H_
