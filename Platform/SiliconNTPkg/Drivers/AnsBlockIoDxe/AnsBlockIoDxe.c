/** @file
  The internal disk of an Apple silicon Mac, for the firmware: every namespace
  the controller has, read and written, polled. What it is for, and how the
  controller is brought up, handed over and given up after an error: SiliconNT
  docs/design/internal-disk.md.

  The controller is driven by the core of siliconnt-drivers (ans/core), the same
  code the Windows driver runs; this file and AnsEnv.c are the firmware's side of
  it.

  Every namespace the core can use gets a handle with EFI_BLOCK_IO_PROTOCOL and
  the device path VenHw(<this driver's GUID>)/NVMe(<namespace>,<its EUI-64>). A
  read or write is split into commands of at most ans_info.max_transfer bytes,
  sent one at a time at TPL_NOTIFY. Each goes through DmaMap() and DmaUnmap() of
  NonCoherentDmaLib, which clean the cache over a write's buffer and invalidate
  it over a read's.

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
// ans_core.h)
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
// The controller. Its state is Env.State.
//
struct ANS_DISK {
  struct ans_env        Env;
  struct ans_core       Core;
  EFI_EVENT             ExitBootServicesEvent;
  ANS_DISK_NAMESPACE    *Namespaces;
  UINTN                 NamespaceCount;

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

  Disk                = ctx;
  Disk->CommandDone   = TRUE;
  Disk->CommandStatus = status;
}

/**
  Waits for the command just handed to the controller. When it does not
  complete, because the time is up or the core stopped (the coprocessor crashed,
  or the conversation with it failed), the controller is brought down before
  this returns, and the disk is AnsDiskDown from then on.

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

  for (Waited = 0; !Disk->CommandDone; Waited += ANS_DISK_POLL_US) {
    State = ans_get_state (&Disk->Core);
    if ((State != ANS_READY) || (Waited >= ANS_DISK_TIMEOUT_US)) {
      DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: %a not done after %u us (core state %u), bringing the controller down\n", What, Waited, (UINT32)State));
      ans_stop (&Disk->Core);
      Disk->Env.State = AnsDiskDown;
      return EFI_DEVICE_ERROR;
    }

    MicroSecondDelay (ANS_DISK_POLL_US);
    ans_isr (&Disk->Core, AnsDiskDone, Disk);
    ans_mbox_service (&Disk->Core);
  }

  if (Disk->CommandStatus != 0) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: %a failed, NVMe status 0x%x\n", What, (UINT32)Disk->CommandStatus));
    return EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

/**
  One read or write handed to the controller and waited for: Bytes bytes at Lba,
  a whole number of blocks and at most what the controller takes.
**/
STATIC
EFI_STATUS
AnsDiskTransferOnce (
  IN     ANS_DISK_NAMESPACE  *Ns,
  IN     BOOLEAN             Write,
  IN     EFI_LBA             Lba,
  IN     UINTN               Bytes,
  IN OUT VOID                *Buffer
  )
{
  ANS_DISK              *Disk;
  CONST CHAR8           *What;
  EFI_STATUS            Status;
  EFI_PHYSICAL_ADDRESS  Device;
  VOID                  *Mapping;
  struct ans_segment    Segment;
  struct ans_rw         Rw;
  int                   Result;

  Disk = Ns->Disk;
  What = Write ? "write" : "read";

  Status = DmaMap (Write ? MapOperationBusMasterRead : MapOperationBusMasterWrite, Buffer, &Bytes, &Device, &Mapping);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: DmaMap of 0x%lx bytes at %p for a %a failed: %r\n", (UINT64)Bytes, Buffer, What, Status));
    return EFI_DEVICE_ERROR;
  }

  ZeroMem (&Rw, sizeof (Rw));
  Rw.write     = Write;
  Rw.nsid      = Ns->NamespaceId;
  Rw.lba       = Lba;
  Rw.blocks    = (UINT32)(Bytes / Ns->Media.BlockSize);
  Rw.segs      = &Segment;
  Rw.nsegs     = 1;
  Segment.addr = Device;
  Segment.len  = Bytes;

  Disk->CommandDone = FALSE;
  Result            = ans_rw (&Disk->Core, ANS_DISK_TAG, &Rw);
  if (Result != ANS_OK) {
    DEBUG ((DEBUG_ERROR, "AnsBlockIoDxe: %a of %u blocks at %lu of namespace %u refused (%d)\n", What, Rw.blocks, Lba, Ns->NamespaceId, Result));
    DmaUnmap (Mapping);
    return EFI_DEVICE_ERROR;
  }

  Status = AnsDiskWait (Disk, What);

  //
  // For a read, here the cache lines over what the disk wrote are invalidated
  //
  DmaUnmap (Mapping);
  return Status;
}

/**
  ReadBlocks() and WriteBlocks(): the arguments are checked in the order of
  MdeModulePkg's NvmExpressDxe (NvmeBlockIoReadBlocks(),
  NvmeBlockIoWriteBlocks()), then the transfer is split into commands the
  controller takes.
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
  UINT8               *Next;
  UINTN               MaxBytes;
  UINTN               Bytes;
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

  if ((Lba > Ns->Media.LastBlock) || (BufferSize / Ns->Media.BlockSize - 1 > Ns->Media.LastBlock - Lba)) {
    return EFI_INVALID_PARAMETER;
  }

  if (((UINTN)Buffer & (Ns->Media.IoAlign - 1)) != 0) {
    return EFI_INVALID_PARAMETER;
  }

  OldTpl   = gBS->RaiseTPL (TPL_NOTIFY);
  Status   = EFI_SUCCESS;
  Next     = Buffer;
  MaxBytes = ans_get_info (&Ns->Disk->Core)->max_transfer / Ns->Media.BlockSize * Ns->Media.BlockSize;
  while (BufferSize > 0 && !EFI_ERROR (Status)) {
    if (Ns->Disk->Env.State != AnsDiskReady) {
      Status = EFI_DEVICE_ERROR;
      break;
    }

    Bytes       = MIN (BufferSize, MaxBytes);
    Status      = AnsDiskTransferOnce (Ns, Write, Lba, Bytes, Next);
    Lba        += Bytes / Ns->Media.BlockSize;
    Next       += Bytes;
    BufferSize -= Bytes;
  }

  gBS->RestoreTPL (OldTpl);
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
  A flush of one namespace, waited for. The controller is up.
**/
STATIC
EFI_STATUS
AnsDiskFlush (
  IN ANS_DISK  *Disk,
  IN UINT32    NamespaceId
  )
{
  int  Result;

  Disk->CommandDone = FALSE;
  Result            = ans_flush (&Disk->Core, ANS_DISK_TAG, NamespaceId);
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

  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);
  Status = Ns->Disk->Env.State == AnsDiskReady ? AnsDiskFlush (Ns->Disk, Ns->NamespaceId) : EFI_DEVICE_ERROR;
  gBS->RestoreTPL (OldTpl);
  return Status;
}

/**
  Does nothing; fails when the controller is not up any more.
**/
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
  return Ns->Disk->Env.State == AnsDiskReady ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

/**
  Flushes every namespace, one after the other, and brings the controller down
  for the next owner, the Windows driver. Allocates and frees nothing; the
  environment keeps the device memory. Does nothing when the controller is down
  already.
**/
STATIC
VOID
AnsDiskShutDown (
  IN OUT ANS_DISK     *Disk,
  IN     CONST CHAR8  *Why
  )
{
  UINTN  Index;

  if (Disk->Env.State != AnsDiskReady) {
    return;
  }

  DEBUG ((DEBUG_INFO, "AnsBlockIoDxe: %a, flushing the disk and bringing the disk controller down\n", Why));
  Disk->Env.State = AnsDiskHandingOver;
  for (Index = 0; Index < Disk->NamespaceCount && Disk->Env.State == AnsDiskHandingOver; Index++) {
    AnsDiskFlush (Disk, Disk->Namespaces[Index].NamespaceId);
  }

  if (Disk->Env.State == AnsDiskHandingOver) {
    ans_stop (&Disk->Core);
    Disk->Env.State = AnsDiskDown;
  }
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
  ResetSystem() before ExitBootServices, called at any TPL; no request is under
  way, as a request keeps TPL_NOTIFY and nothing above that resets the machine.
  Nothing else runs until this is done.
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
  AnsDiskShutDown (&mAnsDisk, "ResetSystem");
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
  Disk->Env.State = AnsDiskDown;
  FreePool (Disk->Namespaces);
  Disk->Namespaces     = NULL;
  Disk->NamespaceCount = 0;
}

/**
  Has AnsDiskExitBootServices() and AnsDiskResetNotify() called, both or neither.
  The depex makes sure EFI_RESET_NOTIFICATION_PROTOCOL is there.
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
  ASSERT_EFI_ERROR (Status);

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
  Takes back the protocols of the first Count namespaces.
**/
STATIC
VOID
AnsDiskUnpublish (
  IN OUT ANS_DISK  *Disk,
  IN     UINTN     Count
  )
{
  ANS_DISK_NAMESPACE  *Ns;
  UINTN               Index;
  EFI_STATUS          Status;

  for (Index = 0; Index < Count; Index++) {
    Ns     = &Disk->Namespaces[Index];
    Status = gBS->UninstallMultipleProtocolInterfaces (
                    Ns->Handle,
                    &gEfiDevicePathProtocolGuid,
                    &Ns->DevicePath,
                    &gEfiBlockIoProtocolGuid,
                    &Ns->BlockIo,
                    NULL
                    );
    ASSERT_EFI_ERROR (Status);
  }
}

/**
  Brings the controller up and publishes its namespaces: the flush and stop at
  ExitBootServices and at a reset first, then the protocols. Publishes nothing when
  any step fails, and the controller is down again then.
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
  Disk->Env.State = AnsDiskStarting;

  Status = AnsDiskStart (BootInfo, Disk);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = AnsDiskFindNamespaces (Disk);
  if (EFI_ERROR (Status)) {
    ans_stop (&Disk->Core);
    return Status;
  }

  Disk->Env.State = AnsDiskReady;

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
      AnsDiskUnpublish (Disk, Index);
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
