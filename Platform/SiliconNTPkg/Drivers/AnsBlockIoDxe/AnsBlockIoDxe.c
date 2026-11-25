/** @file
  The internal disk of an Apple silicon Mac, for the firmware: every namespace
  the controller has, read and written, polled.

  The disk controller (ANS) is driven by the core of siliconnt-drivers
  (ans/core), the same code the Windows driver runs; this file and AnsEnv.c are
  the firmware's side of it. What the firmware does with the disk and why:
  SiliconNT docs/findings/0086.

  At load    The controller is read from the device tree the way the ACPI
             node is (AppleGetAns(), AppleGetAnsSartVersion(),
             AppleGetAnsPmgr()) and brought up. Without a controller in the
             tree, or when it does not come up, nothing is published and the
             driver unloads; the core tries a failed start again itself, the
             driver does not. Otherwise every namespace the core can read and
             write gets a handle of its own with EFI_BLOCK_IO_PROTOCOL and a
             device path that is the same on every boot, VenHw(<this driver's
             GUID>)/NVMe(<namespace>,<its EUI-64>); the partition and FAT
             drivers take it from there. A namespace the core cannot use
             (metadata, end-to-end protection, an odd block size) is left out
             and the log says so.
  Reads and writes
             Split into commands as large as the controller takes (its MDTS, at
             most what the core can describe, 2 MiB: ans_info.max_transfer),
             one at a time. Each goes through DmaMap() and DmaUnmap() of
             NonCoherentDmaLib: for a read MapOperationBusMasterWrite, whose
             unmap invalidates the data cache over the memory the disk wrote
             (DC IVAC) before the data is handed on (SiliconNT findings/0063,
             conclusion 33); for a write MapOperationBusMasterRead, whose map
             writes the data cache over the buffer back first. The completion is
             polled with ans_isr() and ans_mbox_service().
             A request is done at TPL_NOTIFY, from its first command to the
             end: what resets the machine from an event (the watchdog, the
             terminal's key sequence) waits for it.
  Flush      FlushBlocks() sends an NVMe flush of its namespace and waits for
             it. The media says WriteCaching when the controller has a volatile
             write cache.
  Reset      Reset() does nothing and succeeds; it fails when the controller is
             not up any more.
  A command that does not complete
             When the time is up or the core stops talking to the coprocessor,
             the controller is brought down the normal way (ans_stop()) before
             the command's memory is unmapped: the controller does not touch it
             afterwards, and it can still be started again, by the Windows
             driver. The disk then fails every request until the next boot.
  ExitBootServices
             Every namespace is flushed, then the controller is brought down
             (ans_stop()) for the next owner, the Windows driver. Windows's boot
             loader writes without flushing (findings/0090, conclusion 16), so
             this flush is what puts its writes on the disk. Nothing is
             allocated or freed there: the environment keeps the device memory
             (AnsEnv.h), and waits spin on the generic timer.
  ResetSystem()
             The same, from a reset notification (EFI_RESET_NOTIFICATION_PROTOCOL),
             as MdeModulePkg's NvmExpressDxe has one. The notifications are only
             called before ExitBootServices; after it the controller is the
             operating system's.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>

#include <Guid/EventGroup.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include <Protocol/ResetNotification.h>

#include <Library/AppleDTLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DmaLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include "AnsEnv.h"

//
// max_transfer 0 in the configuration, ans_info.max_transfer
//
#if ANS_CORE_API_VERSION < 3
  #error "the core of siliconnt-drivers is too old for this driver"
#endif

//
// One command at a time, always with the same tag
//
#define ANS_DISK_IO_DEPTH  1
#define ANS_DISK_TAG       0

//
// How long a read, a write or a flush may take: what MdeModulePkg's
// NvmExpressDxe gives its commands (NVME_GENERIC_TIMEOUT)
//
#define ANS_DISK_TIMEOUT_US  5000000

//
// How often a command in flight is looked at
//
#define ANS_DISK_POLL_US  10

//
// The first piece of a transfer must be 4-byte aligned (the PRP rule,
// ans_core.h). That is all a write needs, which DmaMap() never bounces; a read
// into a buffer that is not aligned to a cache line it bounces through one that is.
//
#define ANS_DISK_IO_ALIGN  4

#define ANS_DISK_NAMESPACE_SIGNATURE  SIGNATURE_32 ('A', 'N', 'S', 'N')

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH            Controller;
  NVME_NAMESPACE_DEVICE_PATH    Namespace;
  EFI_DEVICE_PATH_PROTOCOL      End;
} ANS_DISK_DEVICE_PATH;
#pragma pack()

typedef struct ANS_DISK ANS_DISK;

//
// One namespace, published as a block device
//
typedef struct {
  UINT32                   Signature;
  ANS_DISK                 *Disk;
  UINT32                   NamespaceId;
  EFI_BLOCK_IO_MEDIA       Media;
  EFI_BLOCK_IO_PROTOCOL    BlockIo;
  ANS_DISK_DEVICE_PATH     DevicePath;
  EFI_HANDLE               Handle;
} ANS_DISK_NAMESPACE;

#define ANS_DISK_NAMESPACE_FROM_BLOCK_IO(a)  CR (a, ANS_DISK_NAMESPACE, BlockIo, ANS_DISK_NAMESPACE_SIGNATURE)

//
// The controller
//
struct ANS_DISK {
  struct ans_env        Env;
  struct ans_core       Core;
  EFI_EVENT             ExitBootServicesEvent;
  ANS_DISK_NAMESPACE    *Namespaces;
  UINTN                 NamespaceCount;
  BOOLEAN               InRequest;    // between AnsDiskEnter() and AnsDiskLeave()

  //
  // The command in flight: set by AnsDiskDone()
  //
  BOOLEAN               CommandDone;
  INT32                 CommandStatus;
};

STATIC CONST ANS_DISK_DEVICE_PATH  mAnsDiskDevicePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 }
    },
    // The internal disk controller of an Apple silicon Mac, as this driver drives it
    { 0x28206808, 0xfea0, 0x41d8, { 0xb2, 0x9b, 0x5c, 0x34, 0x77, 0x3e, 0xaa, 0x21 }
    }
  },
  {
    { MESSAGING_DEVICE_PATH, MSG_NVME_NAMESPACE_DP, { sizeof (NVME_NAMESPACE_DEVICE_PATH), 0 }
    },
    0,    // the namespace, filled in
    0     // its EUI-64, filled in
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 }
  }
};

STATIC ANS_DISK  mAnsDisk;

/**
  Around every request: one caller in the core at a time, and no event while there
  is one. The TPL is TPL_NOTIFY, not TPL_CALLBACK, for the events that call
  ResetSystem(): AnsDiskResetNotify() needs the core to itself.
**/
STATIC
EFI_TPL
AnsDiskEnter (
  IN OUT ANS_DISK  *Disk
  )
{
  EFI_TPL  OldTpl;

  OldTpl          = gBS->RaiseTPL (TPL_NOTIFY);
  Disk->InRequest = TRUE;
  return OldTpl;
}

STATIC
VOID
AnsDiskLeave (
  IN OUT ANS_DISK  *Disk,
  IN     EFI_TPL   OldTpl
  )
{
  Disk->InRequest = FALSE;
  gBS->RestoreTPL (OldTpl);
}

/**
  Called from ans_isr() for the command that completed.
**/
STATIC
void
AnsDiskDone (
  void      *ctx,
  uint16_t  tag,
  int       status
  )
{
  ANS_DISK  *Disk;

  Disk = ctx;
  if (tag != ANS_DISK_TAG) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: completion for tag %u, which was not sent\n", tag));
    return;
  }

  Disk->CommandDone   = TRUE;
  Disk->CommandStatus = status;
}

/**
  Waits for the command just handed to the controller. When it does not
  complete, because the time is up or the core stopped (the coprocessor crashed,
  or the conversation with it failed), the controller is brought down before
  this returns: it no longer touches the command's memory.

  @param[in]  What  What the command is, for the log.

  @retval EFI_SUCCESS       It completed without an error.
  @retval EFI_DEVICE_ERROR  It failed or did not complete; the log says which.
**/
STATIC
EFI_STATUS
AnsDiskWait (
  IN ANS_DISK     *Disk,
  IN CONST CHAR8  *What
  )
{
  UINT32          Waited;
  enum ans_state  State;

  for (Waited = 0; ; Waited += ANS_DISK_POLL_US) {
    ans_isr (&Disk->Core, AnsDiskDone, Disk);
    ans_mbox_service (&Disk->Core);
    if (Disk->CommandDone) {
      break;
    }

    State = ans_get_state (&Disk->Core);
    if (State != ANS_READY) {
      DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: the controller failed during a %a (state %u), bringing it down\n", What, (UINT32)State));
      ans_stop (&Disk->Core);
      return EFI_DEVICE_ERROR;
    }

    if (Waited >= ANS_DISK_TIMEOUT_US) {
      DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: %a not done in %u us, bringing the controller down\n", What, Waited));
      ans_stop (&Disk->Core);
      return EFI_DEVICE_ERROR;
    }

    MicroSecondDelay (ANS_DISK_POLL_US);
  }

  if (Disk->CommandStatus != 0) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: %a failed, NVMe status 0x%x\n", What, (UINT32)Disk->CommandStatus));
    return EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

/**
  One read or write handed to the controller: at most Bytes bytes at Lba, a
  whole number of blocks and at most what the controller takes. *Done is how many
  bytes were moved: Bytes, or fewer when DmaMap() maps only part of the buffer.

  @retval EFI_SUCCESS       *Done bytes were moved.
  @retval EFI_DEVICE_ERROR  Nothing was moved; the log says why.
**/
STATIC
EFI_STATUS
AnsDiskTransferOnce (
  IN     ANS_DISK_NAMESPACE  *Ns,
  IN     BOOLEAN             Write,
  IN     EFI_LBA             Lba,
  IN     UINTN               Bytes,
  IN OUT VOID                *Buffer,
  OUT    UINTN               *Done
  )
{
  ANS_DISK              *Disk;
  CONST CHAR8           *What;
  EFI_STATUS            Status;
  EFI_STATUS            UnmapStatus;
  UINTN                 Mapped;
  EFI_PHYSICAL_ADDRESS  Device;
  VOID                  *Mapping;
  struct ans_segment    Segment;
  struct ans_rw         Rw;
  int                   Result;

  Disk  = Ns->Disk;
  What  = Write ? "write" : "read";
  *Done = 0;

  Mapped  = Bytes;
  Device  = 0;
  Mapping = NULL;
  Status  = DmaMap (Write ? MapOperationBusMasterRead : MapOperationBusMasterWrite, Buffer, &Mapped, &Device, &Mapping);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: DmaMap of 0x%lx bytes at %p for a %a failed: %r\n", (UINT64)Bytes, Buffer, What, Status));
    return EFI_DEVICE_ERROR;
  }

  ZeroMem (&Rw, sizeof (Rw));
  Rw.write  = Write;
  Rw.nsid   = Ns->NamespaceId;
  Rw.lba    = Lba;
  Rw.blocks = (UINT32)(MIN (Mapped, Bytes) / Ns->Media.BlockSize);
  Rw.segs   = &Segment;
  Rw.nsegs  = 1;
  if (Rw.blocks == 0) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: DmaMap maps 0x%lx bytes at %p, less than a block\n", (UINT64)Mapped, Buffer));
    DmaUnmap (Mapping);
    return EFI_DEVICE_ERROR;
  }

  Segment.addr        = Device;
  Segment.len         = Rw.blocks * Ns->Media.BlockSize;
  Disk->CommandDone   = FALSE;
  Disk->CommandStatus = 0;
  Result              = ans_rw (&Disk->Core, ANS_DISK_TAG, &Rw);
  if (Result != ANS_OK) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: %a of %u blocks at %lu of namespace %u refused (%d)\n", What, Rw.blocks, Lba, Ns->NamespaceId, Result));
    DmaUnmap (Mapping);
    return EFI_DEVICE_ERROR;
  }

  Status = AnsDiskWait (Disk, What);

  //
  // For a read, here the cache lines over what the disk wrote are invalidated
  //
  UnmapStatus = DmaUnmap (Mapping);

  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: the %a was of %u blocks at %lu of namespace %u\n", What, Rw.blocks, Lba, Ns->NamespaceId));
    return Status;
  }

  if (EFI_ERROR (UnmapStatus)) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: DmaUnmap after a %a failed: %r\n", What, UnmapStatus));
    return EFI_DEVICE_ERROR;
  }

  *Done = Segment.len;
  return EFI_SUCCESS;
}

/**
  BufferSize bytes from Lba on, split into commands the controller takes. The
  arguments have been checked.
**/
STATIC
EFI_STATUS
AnsDiskTransfer (
  IN     ANS_DISK_NAMESPACE  *Ns,
  IN     BOOLEAN             Write,
  IN     EFI_LBA             Lba,
  IN     UINTN               BufferSize,
  IN OUT UINT8               *Buffer
  )
{
  EFI_STATUS  Status;
  UINTN       MaxBytes;
  UINTN       Done;

  if (ans_get_state (&Ns->Disk->Core) != ANS_READY) {
    return EFI_DEVICE_ERROR;
  }

  MaxBytes = ans_get_info (&Ns->Disk->Core)->max_transfer / Ns->Media.BlockSize * Ns->Media.BlockSize;
  while (BufferSize > 0) {
    Status = AnsDiskTransferOnce (Ns, Write, Lba, MIN (BufferSize, MaxBytes), Buffer, &Done);
    if (EFI_ERROR (Status)) {
      return Status;
    }

    Lba        += Done / Ns->Media.BlockSize;
    Buffer     += Done;
    BufferSize -= Done;
  }

  return EFI_SUCCESS;
}

/**
  ReadBlocks() and WriteBlocks(): the arguments are checked in the order of
  MdeModulePkg's NvmExpressDxe (NvmeBlockIoReadBlocks(),
  NvmeBlockIoWriteBlocks()).
**/
STATIC
EFI_STATUS
AnsDiskBlocks (
  IN     EFI_BLOCK_IO_PROTOCOL  *This,
  IN     BOOLEAN                Write,
  IN     UINT32                 MediaId,
  IN     EFI_LBA                Lba,
  IN     UINTN                  BufferSize,
  IN OUT VOID                   *Buffer
  )
{
  ANS_DISK_NAMESPACE  *Ns;
  UINTN               Blocks;
  EFI_TPL             OldTpl;
  EFI_STATUS          Status;

  Ns = ANS_DISK_NAMESPACE_FROM_BLOCK_IO (This);

  if (MediaId != Ns->Media.MediaId) {
    return EFI_MEDIA_CHANGED;
  }

  if (Buffer == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (BufferSize == 0) {
    return EFI_SUCCESS;
  }

  if ((BufferSize % Ns->Media.BlockSize) != 0) {
    return EFI_BAD_BUFFER_SIZE;
  }

  Blocks = BufferSize / Ns->Media.BlockSize;
  if ((Lba > Ns->Media.LastBlock) || (Blocks - 1 > Ns->Media.LastBlock - Lba)) {
    return EFI_INVALID_PARAMETER;
  }

  if (((UINTN)Buffer & (Ns->Media.IoAlign - 1)) != 0) {
    return EFI_INVALID_PARAMETER;
  }

  OldTpl = AnsDiskEnter (Ns->Disk);
  Status = AnsDiskTransfer (Ns, Write, Lba, BufferSize, Buffer);
  AnsDiskLeave (Ns->Disk, OldTpl);
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
AnsDiskReadBlocks (
  IN  EFI_BLOCK_IO_PROTOCOL  *This,
  IN  UINT32                 MediaId,
  IN  EFI_LBA                Lba,
  IN  UINTN                  BufferSize,
  OUT VOID                   *Buffer
  )
{
  return AnsDiskBlocks (This, FALSE, MediaId, Lba, BufferSize, Buffer);
}

STATIC
EFI_STATUS
EFIAPI
AnsDiskWriteBlocks (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN UINT32                 MediaId,
  IN EFI_LBA                Lba,
  IN UINTN                  BufferSize,
  IN VOID                   *Buffer
  )
{
  return AnsDiskBlocks (This, TRUE, MediaId, Lba, BufferSize, Buffer);
}

/**
  A flush of one namespace, waited for.
**/
STATIC
EFI_STATUS
AnsDiskFlush (
  IN ANS_DISK  *Disk,
  IN UINT32    NamespaceId
  )
{
  int  Result;

  if (ans_get_state (&Disk->Core) != ANS_READY) {
    return EFI_DEVICE_ERROR;
  }

  Disk->CommandDone   = FALSE;
  Disk->CommandStatus = 0;
  Result              = ans_flush (&Disk->Core, ANS_DISK_TAG, NamespaceId);
  if (Result != ANS_OK) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: flush of namespace %u refused (%d)\n", NamespaceId, Result));
    return EFI_DEVICE_ERROR;
  }

  return AnsDiskWait (Disk, "flush");
}

STATIC
EFI_STATUS
EFIAPI
AnsDiskFlushBlocks (
  IN EFI_BLOCK_IO_PROTOCOL  *This
  )
{
  ANS_DISK_NAMESPACE  *Ns;
  EFI_TPL             OldTpl;
  EFI_STATUS          Status;

  Ns = ANS_DISK_NAMESPACE_FROM_BLOCK_IO (This);

  OldTpl = AnsDiskEnter (Ns->Disk);
  Status = AnsDiskFlush (Ns->Disk, Ns->NamespaceId);
  AnsDiskLeave (Ns->Disk, OldTpl);
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
AnsDiskReset (
  IN EFI_BLOCK_IO_PROTOCOL  *This,
  IN BOOLEAN                ExtendedVerification
  )
{
  ANS_DISK_NAMESPACE  *Ns;

  Ns = ANS_DISK_NAMESPACE_FROM_BLOCK_IO (This);
  return ans_get_state (&Ns->Disk->Core) == ANS_READY ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

/**
  Flushes every namespace and brings the controller down for the next owner, at
  once and for good. Allocates and frees nothing; the environment keeps the device
  memory. Does nothing when it was done before.
**/
STATIC
VOID
AnsDiskShutDown (
  IN OUT ANS_DISK     *Disk,
  IN     CONST CHAR8  *Why
  )
{
  UINTN  Index;

  if (Disk->Env.Exiting) {
    return;
  }

  Disk->Env.Exiting = TRUE;
  DEBUG ((DEBUG_INFO, "AnsBlockIoDxe: %a, flushing the disk and bringing the disk controller down\n", Why));
  for (Index = 0; Index < Disk->NamespaceCount; Index++) {
    AnsDiskFlush (Disk, Disk->Namespaces[Index].NamespaceId);
  }

  ans_stop (&Disk->Core);
}

/**
  ExitBootServices: at TPL_NOTIFY, after the last request.
**/
STATIC
VOID
EFIAPI
AnsDiskExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  AnsDiskShutDown (Context, "ExitBootServices");
}

/**
  ResetSystem() before ExitBootServices, called at any TPL. Nothing else runs until
  this is done: a second reset from an event must not find the core half way.

  A request cannot be under way, as it keeps TPL_NOTIFY and nothing above that
  resets the machine. Should it be all the same, the core is not to be entered a
  second time and the disk is left as it is.
**/
STATIC
VOID
EFIAPI
AnsDiskResetNotify (
  IN EFI_RESET_TYPE  ResetType,
  IN EFI_STATUS      ResetStatus,
  IN UINTN           DataSize,
  IN VOID            *ResetData OPTIONAL
  )
{
  EFI_TPL  OldTpl;

  OldTpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  if (mAnsDisk.InRequest) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: ResetSystem in the middle of a request, the disk is not flushed\n"));
  } else {
    AnsDiskShutDown (&mAnsDisk, "ResetSystem");
  }

  gBS->RestoreTPL (OldTpl);
}

/**
  Reads the controller from the device tree and brings it up.

  @retval EFI_SUCCESS       The controller is up.
  @retval EFI_NOT_FOUND     The device tree has no controller this driver can
                            use; the controller has not been touched.
  @retval EFI_DEVICE_ERROR  The controller did not come up. It has been
                            brought down again.
**/
STATIC
EFI_STATUS
AnsDiskStart (
  IN     CONST APPLE_BOOT_INFO  *BootInfo,
  IN OUT ANS_DISK               *Disk
  )
{
  RETURN_STATUS          Status;
  APPLE_ANS              Ans;
  UINT32                 SartVersion;
  APPLE_MMIO_RANGE       Pmgr;
  struct ans_config      Config;
  CONST struct ans_info  *Info;
  int                    Result;

  Status = AppleGetAns (BootInfo, &Ans);
  if (RETURN_ERROR (Status)) {
    DEBUG ((DEBUG_INFO, "AnsBlockIoDxe: no internal disk: /arm-io/ans or /arm-io/sart-ans in the device tree cannot be read: %r\n", Status));
    return EFI_NOT_FOUND;
  }

  Status = AppleGetAnsSartVersion (BootInfo, &SartVersion);
  if (RETURN_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "AnsBlockIoDxe: no internal disk: the version of its SART cannot be read from /arm-io/sart-ans: %r\n", Status));
    return EFI_NOT_FOUND;
  }

  Status = AppleGetAnsPmgr (BootInfo, &Ans, &Pmgr);
  if (RETURN_ERROR (Status)) {
    DEBUG ((DEBUG_WARN, "AnsBlockIoDxe: no internal disk: its register in the power manager cannot be found in the device tree: %r\n", Status));
    return EFI_NOT_FOUND;
  }

  Disk->Env.Region[ANS_RGN_NVME].Base = Ans.Nvme.Base;
  Disk->Env.Region[ANS_RGN_NVME].Size = Ans.Nvme.Size;
  Disk->Env.Region[ANS_RGN_ASC].Base  = Ans.Coprocessor.Base;
  Disk->Env.Region[ANS_RGN_ASC].Size  = Ans.Coprocessor.Size;
  Disk->Env.Region[ANS_RGN_SART].Base = Ans.Sart.Base;
  Disk->Env.Region[ANS_RGN_SART].Size = Ans.Sart.Size;
  Disk->Env.Region[ANS_RGN_PMGR].Base = Pmgr.Base;
  Disk->Env.Region[ANS_RGN_PMGR].Size = Pmgr.Size;

  ZeroMem (&Config, sizeof (Config));
  Config.ioq_registers = Ans.SecureBar;
  Config.sart_version  = SartVersion;
  Config.io_depth      = ANS_DISK_IO_DEPTH;
  Config.max_transfer  = 0;   // as much as the controller takes
  Config.steps         = ANS_START_PLAIN;

  DEBUG ((
    DEBUG_INFO,
    "AnsBlockIoDxe: disk controller: NVMe 0x%lx+0x%lx, coprocessor 0x%lx+0x%lx, SART 0x%lx+0x%lx, power manager 0x%lx+0x%lx, %a, SART version %u\n",
    Ans.Nvme.Base,
    Ans.Nvme.Size,
    Ans.Coprocessor.Base,
    Ans.Coprocessor.Size,
    Ans.Sart.Base,
    Ans.Sart.Size,
    Pmgr.Base,
    Pmgr.Size,
    Ans.SecureBar ? "nvme-secure-bar" : "no nvme-secure-bar",
    SartVersion
    ));

  Result = ans_start (&Disk->Core, &Disk->Env, &Config);
  if (Result != ANS_OK) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: no internal disk: the controller did not come up (%d)\n", Result));
    return EFI_DEVICE_ERROR;
  }

  Info = ans_get_info (&Disk->Core);
  DEBUG ((
    DEBUG_INFO,
    "AnsBlockIoDxe: internal disk: %u namespaces, %a write cache, 0x%x bytes per command\n",
    Info->nn,
    (Info->vwc & 1) != 0 ? "a volatile" : "no volatile",
    Info->max_transfer
    ));
  return EFI_SUCCESS;
}

/**
  The namespaces of the controller that is up, as block devices: Disk->Namespaces
  and Disk->NamespaceCount. The core has made sure namespace 1 is there and can
  be used.

  @retval EFI_SUCCESS           At least one.
  @retval EFI_DEVICE_ERROR      None the core can use.
  @retval EFI_OUT_OF_RESOURCES  No memory for them.
**/
STATIC
EFI_STATUS
AnsDiskFindNamespaces (
  IN OUT ANS_DISK  *Disk
  )
{
  CONST struct ans_info  *Info;
  CONST struct ans_ns    *Found;
  ANS_DISK_NAMESPACE     *Ns;
  UINT32                 Last;
  UINT32                 NamespaceId;
  UINTN                  Count;

  Info = ans_get_info (&Disk->Core);
  Last = MIN (Info->nn, ANS_MAX_NAMESPACES);

  Count = 0;
  for (NamespaceId = 1; NamespaceId <= Last; NamespaceId++) {
    Found = ans_get_ns (&Disk->Core, NamespaceId);
    if ((Found != NULL) && Found->usable) {
      Count++;
    } else if (Found != NULL) {
      DEBUG ((
        DEBUG_WARN,
        "AnsBlockIoDxe: namespace %u left out: %lu blocks of %u bytes, %u bytes of metadata each, protection type %u\n",
        NamespaceId,
        Found->blocks,
        Found->block_size,
        (UINT32)Found->metadata,
        (UINT32)Found->dps
        ));
    }
  }

  if (Count == 0) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: no internal disk: no namespace can be used\n"));
    return EFI_DEVICE_ERROR;
  }

  Disk->Namespaces = AllocateZeroPool (Count * sizeof (*Disk->Namespaces));
  if (Disk->Namespaces == NULL) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: no internal disk: no memory for %u namespaces\n", (UINT32)Count));
    return EFI_OUT_OF_RESOURCES;
  }

  for (NamespaceId = 1; NamespaceId <= Last; NamespaceId++) {
    Found = ans_get_ns (&Disk->Core, NamespaceId);
    if ((Found == NULL) || !Found->usable) {
      continue;
    }

    Ns              = &Disk->Namespaces[Disk->NamespaceCount++];
    Ns->Signature   = ANS_DISK_NAMESPACE_SIGNATURE;
    Ns->Disk        = Disk;
    Ns->NamespaceId = NamespaceId;

    Ns->Media.MediaId                       = 0;
    Ns->Media.RemovableMedia                = FALSE;
    Ns->Media.MediaPresent                  = TRUE;
    Ns->Media.LogicalPartition              = FALSE;
    Ns->Media.ReadOnly                      = FALSE;
    Ns->Media.WriteCaching                  = (Info->vwc & 1) != 0;
    Ns->Media.BlockSize                     = Found->block_size;
    Ns->Media.IoAlign                       = ANS_DISK_IO_ALIGN;
    Ns->Media.LastBlock                     = Found->blocks - 1;
    Ns->Media.LowestAlignedLba              = 0;
    Ns->Media.LogicalBlocksPerPhysicalBlock = 1;

    Ns->BlockIo.Revision    = EFI_BLOCK_IO_PROTOCOL_REVISION2;
    Ns->BlockIo.Media       = &Ns->Media;
    Ns->BlockIo.Reset       = AnsDiskReset;
    Ns->BlockIo.ReadBlocks  = AnsDiskReadBlocks;
    Ns->BlockIo.WriteBlocks = AnsDiskWriteBlocks;
    Ns->BlockIo.FlushBlocks = AnsDiskFlushBlocks;

    //
    // The EUI-64 as MdeModulePkg's NvmExpressDxe puts it there: bytes 120-127
    // of the namespace's identify data, a little-endian 64-bit value
    //
    CopyMem (&Ns->DevicePath, &mAnsDiskDevicePath, sizeof (Ns->DevicePath));
    Ns->DevicePath.Namespace.NamespaceId = NamespaceId;
    CopyMem (&Ns->DevicePath.Namespace.NamespaceUuid, Found->eui64, sizeof (Ns->DevicePath.Namespace.NamespaceUuid));

    DEBUG ((DEBUG_INFO, "AnsBlockIoDxe: namespace %u: %lu blocks of %u bytes\n", NamespaceId, Found->blocks, Found->block_size));
  }

  return EFI_SUCCESS;
}

/**
  Takes back the protocols of the namespaces published so far. A namespace whose
  protocols cannot be taken back keeps its handle.

  @retval TRUE   All of them are taken back.
  @retval FALSE  Some are still published.
**/
STATIC
BOOLEAN
AnsDiskUnpublish (
  IN OUT ANS_DISK  *Disk
  )
{
  ANS_DISK_NAMESPACE  *Ns;
  UINTN               Index;
  EFI_STATUS          Status;
  BOOLEAN             All;

  All = TRUE;
  for (Index = 0; Index < Disk->NamespaceCount; Index++) {
    Ns = &Disk->Namespaces[Index];
    if (Ns->Handle == NULL) {
      continue;
    }

    Status = gBS->UninstallMultipleProtocolInterfaces (
                    Ns->Handle,
                    &gEfiDevicePathProtocolGuid,
                    &Ns->DevicePath,
                    &gEfiBlockIoProtocolGuid,
                    &Ns->BlockIo,
                    NULL
                    );
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: cannot take back the protocols of namespace %u: %r\n", Ns->NamespaceId, Status));
      All = FALSE;
      continue;
    }

    Ns->Handle = NULL;
  }

  return All;
}

/**
  Brings the controller down and forgets the namespaces, after a failure to
  publish them.
**/
STATIC
VOID
AnsDiskForget (
  IN OUT ANS_DISK  *Disk
  )
{
  ans_stop (&Disk->Core);
  FreePool (Disk->Namespaces);
  Disk->Namespaces     = NULL;
  Disk->NamespaceCount = 0;
}

/**
  Has AnsDiskExitBootServices() and AnsDiskResetNotify() called, both or neither.
**/
STATIC
EFI_STATUS
AnsDiskWatch (
  IN OUT ANS_DISK                         *Disk,
  OUT    EFI_RESET_NOTIFICATION_PROTOCOL  **Reset
  )
{
  EFI_STATUS  Status;

  Status = gBS->LocateProtocol (&gEfiResetNotificationProtocolGuid, NULL, (VOID **)Reset);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: no EFI_RESET_NOTIFICATION_PROTOCOL: %r\n", Status));
    return Status;
  }

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_NOTIFY,
                  AnsDiskExitBootServices,
                  Disk,
                  &gEfiEventExitBootServicesGuid,
                  &Disk->ExitBootServicesEvent
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: cannot create the ExitBootServices event: %r\n", Status));
    return Status;
  }

  Status = (*Reset)->RegisterResetNotify (*Reset, AnsDiskResetNotify);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: cannot register the reset notification: %r\n", Status));
    gBS->CloseEvent (Disk->ExitBootServicesEvent);
  }

  return Status;
}

/**
  Brings the controller up and publishes its namespaces: the flush and stop at
  ExitBootServices and at a reset first, then the protocols. Publishes nothing when
  any step fails, and the controller is down again then; except when the protocols
  of a namespace cannot be taken back after those of another could not be
  installed. Then, as NvmExpressDxe does with a namespace it cannot take back, that
  namespace stays usable: the controller, the memory, the flush and stop at
  ExitBootServices and at a reset stay, and so does the driver, which an error
  would have unloaded from under them.
**/
STATIC
EFI_STATUS
AnsDiskPublish (
  IN     CONST APPLE_BOOT_INFO  *BootInfo,
  IN OUT ANS_DISK               *Disk
  )
{
  EFI_STATUS                       Status;
  ANS_DISK_NAMESPACE               *Ns;
  UINTN                            Index;
  EFI_RESET_NOTIFICATION_PROTOCOL  *Reset;

  ZeroMem (Disk, sizeof (*Disk));

  Status = AnsDiskStart (BootInfo, Disk);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = AnsDiskFindNamespaces (Disk);
  if (EFI_ERROR (Status)) {
    ans_stop (&Disk->Core);
    return Status;
  }

  Status = AnsDiskWatch (Disk, &Reset);
  if (EFI_ERROR (Status)) {
    AnsDiskForget (Disk);
    return Status;
  }

  for (Index = 0; Index < Disk->NamespaceCount; Index++) {
    Ns     = &Disk->Namespaces[Index];
    Status = gBS->InstallMultipleProtocolInterfaces (
                    &Ns->Handle,
                    &gEfiDevicePathProtocolGuid,
                    &Ns->DevicePath,
                    &gEfiBlockIoProtocolGuid,
                    &Ns->BlockIo,
                    NULL
                    );
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: cannot install the protocols of namespace %u: %r\n", Ns->NamespaceId, Status));
      Ns->Handle = NULL;
      if (!AnsDiskUnpublish (Disk)) {
        DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: namespaces stay published, so does the controller\n"));
        return EFI_SUCCESS;
      }

      Reset->UnregisterResetNotify (Reset, AnsDiskResetNotify);
      gBS->CloseEvent (Disk->ExitBootServicesEvent);
      AnsDiskForget (Disk);
      return Status;
    }
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
AnsBlockIoDxeEntryPoint (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  return AnsDiskPublish (AppleGetBootInfo (), &mAnsDisk);
}
