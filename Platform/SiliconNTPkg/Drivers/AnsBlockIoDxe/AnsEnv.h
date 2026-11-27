/** @file
  The environment the disk controller's core runs in inside the firmware:
  ans_env.h of siliconnt-drivers (ans/core) implemented with the firmware's
  libraries. AnsEnv.c says how each part is done; AnsBarrier.c holds the two
  barriers.

  The firmware has one thread and polls instead of taking interrupts: the core
  is only entered from AnsBlockIoDxe.c, one call at a time, so the environment
  needs no lock.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef ANS_FIRMWARE_ENV_H_
#define ANS_FIRMWARE_ENV_H_

#include <Uefi.h>

#include "siliconnt-drivers/ans/core/ans_core.h"

//
// What ans_env_dma_alloc() hands out starts at a device address aligned to this
// (ans_env.h)
//
#define ANS_ENV_DMA_ALIGNMENT  SIZE_16KB

//
// The disk, as AnsBlockIoDxe.c drives it
//
typedef enum {
  AnsDiskStarting,      // being brought up, its namespaces not found yet
  AnsDiskReady,         // up: requests are taken
  AnsDiskHandingOver,   // inside ExitBootServices or a reset: flushing, then bringing it down
  AnsDiskDown           // brought down, handed over or after a command that did not complete;
                        // every request fails
} ANS_DISK_STATE;

typedef struct {
  UINT64    Base;     // CPU address
  UINT64    Size;     // bytes
} ANS_ENV_REGION;

struct ans_env {
  ANS_ENV_REGION    Region[ANS_RGN_COUNT];

  //
  // In AnsDiskHandingOver the memory map is final (ExitBootServices) or the caller
  // may be at any TPL (a reset): device memory the core gives back is left as it
  // is. It is boot services data, which the operating system takes over.
  //
  ANS_DISK_STATE    State;
};

#endif // ANS_FIRMWARE_ENV_H_
