/** @file
  ans_env.h and coproc_env.h of the disk controller's core, for the firmware.
  See AnsEnv.h.

  Registers    The four ranges AnsBlockIoDxe.c reads from the device tree.
               MmioRead64() and MmioWrite64() of the ARM IoLib are single 64-bit
               accesses.
  Memory       Pages from DmaAllocateAlignedBuffer(): physically contiguous,
               aligned to 16 KiB, mapped write-combining (Normal non-cacheable
               on ARM) and so not cached. The device address is what
               DmaMap(MapOperationBusMasterCommonBuffer) gives for them, not the
               CPU address taken as it is. Filled with zeros by aligned 64-bit
               writes: no CopyMem() or SetMem() on memory the device shares
               (SiliconNT docs/findings/0071).
  Waiting      MicroSecondDelay() of TimerLib, which spins on the generic
               timer. Usable inside ExitBootServices and a reset,
               unlike gBS->Stall().
  Log          One line to DEBUG_INFO, with "AnsBlockIoDxe: " in front.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "AnsEnv.h"

#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DmaLib.h>
#include <Library/IoLib.h>
#include <Library/TimerLib.h>

//
// A line of the core's log: the prefix, the core's format and the newline
//
#define ANS_ENV_LOG_PREFIX       "AnsBlockIoDxe: "
#define ANS_ENV_LOG_FORMAT_SIZE  256

struct coproc_regs *
ans_env_regs (
  struct coproc_env  *env,
  enum ans_region    rgn
  )
{
  return &env->Region[rgn];
}

uint32_t
coproc_env_read32 (
  struct coproc_regs  *regs,
  uint32_t            offset
  )
{
  return MmioRead32 ((UINTN)(regs->Base + offset));
}

void
coproc_env_write32 (
  struct coproc_regs  *regs,
  uint32_t            offset,
  uint32_t            value
  )
{
  MmioWrite32 ((UINTN)(regs->Base + offset), value);
}

uint64_t
coproc_env_read64 (
  struct coproc_regs  *regs,
  uint32_t            offset
  )
{
  return MmioRead64 ((UINTN)(regs->Base + offset));
}

void
coproc_env_write64 (
  struct coproc_regs  *regs,
  uint32_t            offset,
  uint64_t            value
  )
{
  MmioWrite64 ((UINTN)(regs->Base + offset), value);
}

bool
coproc_env_dma_alloc (
  struct coproc_env  *env,
  size_t          size,
  struct coproc_dma  *dma
  )
{
  EFI_STATUS            Status;
  UINTN                 Pages;
  UINTN                 Bytes;
  VOID                  *Host;
  EFI_PHYSICAL_ADDRESS  Device;
  VOID                  *Mapping;
  volatile UINT64       *Word;
  UINTN                 Index;

  ZeroMem (dma, sizeof (*dma));

  Pages  = EFI_SIZE_TO_PAGES (size);
  Status = DmaAllocateAlignedBuffer (EfiBootServicesData, Pages, ANS_ENV_DMA_ALIGNMENT, &Host);
  if (EFI_ERROR (Status)) {
    coproc_env_log (env, "env: DmaAllocateAlignedBuffer of %u pages failed", (UINT32)Pages);
    return false;
  }

  Bytes   = EFI_PAGES_TO_SIZE (Pages);
  Device  = 0;
  Mapping = NULL;
  Status  = DmaMap (MapOperationBusMasterCommonBuffer, Host, &Bytes, &Device, &Mapping);
  if (EFI_ERROR (Status)) {
    coproc_env_log (env, "env: DmaMap of %u pages failed (status 0x%llx)", (UINT32)Pages, (unsigned long long)Status);
    DmaFreeBuffer (Pages, Host);
    return false;
  }

  Word = (volatile UINT64 *)Host;
  for (Index = 0; Index < EFI_PAGES_TO_SIZE (Pages) / sizeof (UINT64); Index++) {
    Word[Index] = 0;
  }

  dma->va       = Host;
  dma->dva      = Device;
  dma->size     = size;
  dma->env_priv = Mapping;
  return true;
}

void
coproc_env_dma_free (
  struct coproc_env  *env,
  struct coproc_dma  *dma
  )
{
  EFI_STATUS  Status;

  if (env->State == AnsDiskHandingOver) {
    return;
  }

  Status = DmaUnmap (dma->env_priv);
  ASSERT_EFI_ERROR (Status);
  Status = DmaFreeBuffer (EFI_SIZE_TO_PAGES (dma->size), dma->va);
  ASSERT_EFI_ERROR (Status);
}

void
coproc_env_udelay (
  struct coproc_env  *env,
  uint32_t        usec
  )
{
  MicroSecondDelay (usec);
}

uint32_t
coproc_env_wait (
  struct coproc_env  *env,
  uint32_t        usec
  )
{
  if (usec == 0) {
    usec = 1;
  }

  MicroSecondDelay (usec);
  return usec;
}

/**
  The core's format for one log line, made into one for the firmware's print
  functions: Prefix in front, a newline at the end, and "%s" (a CHAR16 string
  there) as "%a". The other conversions the core uses (%d, %u, %x, %02x, %08x,
  %llu, %llx, %016llx; coproc_env.h) mean the same in both.

  @retval TRUE   Out holds the format.
  @retval FALSE  It does not fit; Out holds an empty string.
**/
STATIC
BOOLEAN
AnsEnvLogFormat (
  IN  CONST CHAR8  *Format,
  OUT CHAR8        *Out,
  IN  UINTN        OutSize
  )
{
  CONST CHAR8  *Prefix;
  UINTN        Used;
  BOOLEAN      InConversion;

  Used = 0;
  for (Prefix = ANS_ENV_LOG_PREFIX; *Prefix != '\0'; Prefix++) {
    if (Used + 1 >= OutSize) {
      goto TooLong;
    }

    Out[Used++] = *Prefix;
  }

  InConversion = FALSE;
  for ( ; *Format != '\0'; Format++) {
    if (Used + 2 >= OutSize) {
      goto TooLong;
    }

    if (!InConversion) {
      InConversion = *Format == '%';
      Out[Used++]  = *Format;
    } else if (((*Format >= '0') && (*Format <= '9')) || (*Format == 'l')) {
      Out[Used++] = *Format;
    } else {
      InConversion = FALSE;
      Out[Used++]  = *Format == 's' ? 'a' : *Format;
    }
  }

  Out[Used++] = '\n';
  Out[Used]   = '\0';
  return TRUE;

TooLong:
  Out[0] = '\0';
  return FALSE;
}

void
coproc_env_log (
  struct coproc_env  *env,
  const char      *fmt,
  ...
  )
{
  CHAR8    Format[ANS_ENV_LOG_FORMAT_SIZE];
  VA_LIST  Marker;

  if (!AnsEnvLogFormat (fmt, Format, sizeof (Format))) {
    DEBUG ((DEBUG_INFO, ANS_ENV_LOG_PREFIX "a line of the core's log is too long to print\n"));
    return;
  }

  VA_START (Marker, fmt);
  DebugVPrint (DEBUG_INFO, Format, Marker);
  VA_END (Marker);
}
