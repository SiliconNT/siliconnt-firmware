/** @file
  The two barriers of coproc_env.h, as m1n1 writes them: dma_wmb() is "dmb oshst"
  and dma_rmb() is "dmb oshld" (m1n1 src/utils.h). A file of their own because
  they are the one part of the environment that is ARM code.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "AnsEnv.h"

void
coproc_env_wmb (
  struct coproc_env  *env
  )
{
  __asm__ __volatile__ ("dmb oshst" ::: "memory");
}

void
coproc_env_rmb (
  struct coproc_env  *env
  )
{
  __asm__ __volatile__ ("dmb oshld" ::: "memory");
}
