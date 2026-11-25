/** @file
  Host test of the internal disk driver, Drivers/AnsBlockIoDxe: the driver's
  own code as the firmware builds it, the disk controller's core of
  siliconnt-drivers (ans/core) under it, and under that the fake controller of
  that repository's model test (ans/core/test/fake_ans.c), which checks every
  access the core makes. On top, the device tree of the M4 MacBook Pro from
  HostTest.h.

  What the firmware would provide is stood in for here: the boot services the
  driver calls, NonCoherentDmaLib, MemoryAllocationLib, TimerLib, IoLib and
  DebugLib. The stand-ins
  send register accesses and memory to the fake, move its clock, and record what
  the driver did.

  The block devices:
    - They come up on the M4's tree: one per namespace the core can use (the
      fake has the M4's three), each with the protocol and a device path that
      is the same on every boot; the ExitBootServices event and the reset
      notification are there. A namespace the core cannot use is left out.
    - Nothing is published when the controller does not come up, when the
      event, the reset notification, the memory for the namespaces or the
      protocols of any of them cannot be had (those installed are taken back),
      or when the tree has no controller (then no register is touched and
      nothing allocated). When those installed cannot all be taken back, they
      stay usable with the controller, and are flushed at ExitBootServices.
    - Reads: one block; reads that must be split; the last blocks; past the
      end; a length that is not whole blocks; a buffer that is not aligned;
      DmaMap() mapping less than asked; 512-byte blocks. The data must be what
      the fake's disk holds, and every mapping must be unmapped after the
      controller is done with it.
    - The sizes of the commands: MDTS of 8 KiB to 4 MiB and none; a transfer that
      is larger is split; buffers aligned to a page, to a cache line and to
      neither.
    - Writes, the same cases; what was written is read back, through the
      driver and on the fake's disk, also after the next boot; writes to
      another namespace stay there.
    - Flushes: of the namespace they are asked for, also without a volatile
      write cache.
    - A read, a write or a flush the controller fails: an error, and the next
      one works. One that never finishes, or a coprocessor that crashes: an
      error, the controller brought down before the memory is unmapped (the
      normal way where it still answers, so that it can be started again), and
      nothing after it.
    - ExitBootServices flushes every namespace, then brings the controller
      down, and nothing is allocated, freed, mapped or unmapped inside it.
    - ResetSystem() does the same, whatever TPL it is called at; with a
      controller that does not answer or has crashed; after the controller is
      down; and from an event that comes at any point of a read, a write or a
      flush, which then finishes first.
    - Reset() fails once the controller is down or has crashed.
  The environment (AnsEnv.c):
    - Register accesses outside their region, or not aligned, are refused.
    - Device memory is aligned, zeroed, and refused when the device address is
      not aligned or while ExitBootServices runs; freeing it then does nothing.
    - The core's log formats come out right through the firmware's print
      functions.

  Usage: AnsBlockIoTest [-v]; -v also prints the log. Run it with ./run.sh.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "../../../../Silicon/Apple/AppleSiliconPkg/Test/AppleDTLibHostTest/HostTest.h"

#include "../../Drivers/AnsBlockIoDxe/AnsEnv.c"
#include "../../Drivers/AnsBlockIoDxe/AnsBlockIoDxe.c"

#include "../../Drivers/AnsBlockIoDxe/siliconnt-drivers/ans/core/test/fake_ans.h"

#include <stdarg.h>
#include <stdlib.h>

//
// The SART version of the M4's tree, which the fake must have too
//
#define SART_VERSION  3

//
// The most the M4's controller takes in one command, MDTS 8, and in 4 KiB blocks:
// what the fake has unless a test says otherwise. Writes are tested with MDTS 4,
// 64 KiB: the fake keeps only FAKE_WBLOCKS written blocks.
//
#define M4_MAX_TRANSFER     SIZE_1MB
#define BLOCKS_PER_READ     (M4_MAX_TRANSFER / SIZE_4KB)
#define WRITE_TEST_MDTS     4
#define BLOCKS_PER_WRITE    (SIZE_64KB / SIZE_4KB)

//
// What the cache maintenance of NonCoherentDmaLib works in (DmaBufferAlignment)
//
#define DMA_ALIGNMENT  128

//
// The M4's namespaces (R47) as the fake has them: 2 and 3 are small
//
#define M4_NAMESPACES  3

//
// 100 characters, for a format too long for a line of the log
//
#define X10   "xxxxxxxxxx"
#define X100  X10 X10 X10 X10 X10 X10 X10 X10 X10 X10

STATIC BOOLEAN  mVerbose;
STATIC CHAR8    mWhat[512];

//
// The fake controller of the test that runs. NULL: no register is expected to
// be reached, and the register stand-ins only record what was asked.
//
STATIC struct fake  mFakeStore;
STATIC struct fake  *mFake;

// ---------------------------------------------------------------------------
// GUIDs the driver uses
// ---------------------------------------------------------------------------

EFI_GUID  gEfiBlockIoProtocolGuid       = EFI_BLOCK_IO_PROTOCOL_GUID;
EFI_GUID  gEfiDevicePathProtocolGuid    = EFI_DEVICE_PATH_PROTOCOL_GUID;
EFI_GUID  gEfiEventExitBootServicesGuid = EFI_EVENT_GROUP_EXIT_BOOT_SERVICES;

EFI_GUID  gEfiResetNotificationProtocolGuid = EFI_RESET_NOTIFICATION_PROTOCOL_GUID;

// Where an event that resets the machine may come in: below, with the boot services
STATIC VOID
MaybeResetEvent (
  VOID
  );

// The TPL when the driver last did something of these: a register, a wait
STATIC EFI_TPL  mTpl;
STATIC EFI_TPL  mTplAtAccess;

// ---------------------------------------------------------------------------
// DebugLib: the log, kept for the checks
// ---------------------------------------------------------------------------

#define LOG_LINES  4096
#define LOG_WIDTH  256

STATIC CHAR8  mLog[LOG_LINES][LOG_WIDTH];
STATIC UINTN  mLogLines;
STATIC UINTN  mAssertions;

STATIC CONST CHAR8 *
StatusName (
  IN RETURN_STATUS  Status
  )
{
  switch (Status) {
    case RETURN_SUCCESS:           return "Success";
    case RETURN_NOT_FOUND:         return "Not Found";
    case RETURN_INVALID_PARAMETER: return "Invalid Parameter";
    case RETURN_DEVICE_ERROR:      return "Device Error";
    case RETURN_OUT_OF_RESOURCES:  return "Out of Resources";
    case RETURN_UNSUPPORTED:       return "Unsupported";
    default:                       return "another status";
  }
}

//
// The conversions of the firmware's print functions (MdePkg BasePrintLib) the
// driver uses: %a is an ASCII string, l makes d, u and x 64-bit, %r is a
// status. %s is a CHAR16 string there; any %s that reaches this is printed as
// a marker, so that a format the environment did not translate shows.
//
STATIC VOID
LogLine (
  IN CONST CHAR8  *Format,
  IN va_list      Marker
  )
{
  CHAR8    Line[LOG_WIDTH];
  UINTN    Used;
  CHAR8    Spec[16];
  UINTN    SpecUsed;
  BOOLEAN  Long;
  int      Wrote;

  Used = 0;
  while ((*Format != '\0') && (Used + 1 < sizeof (Line))) {
    if (*Format != '%') {
      Line[Used++] = *Format++;
      continue;
    }

    Format++;
    Spec[0]  = '%';
    SpecUsed = 1;
    Long     = FALSE;
    while (((*Format >= '0') && (*Format <= '9')) || (*Format == 'l') || (*Format == 'L')) {
      if ((*Format == 'l') || (*Format == 'L')) {
        Long = TRUE;
      } else if (SpecUsed < sizeof (Spec) - 4) {
        Spec[SpecUsed++] = *Format;
      }

      Format++;
    }

    Wrote = 0;
    switch (*Format) {
      case 'a':
        Spec[SpecUsed++] = 's';
        Spec[SpecUsed]   = '\0';
        Wrote            = snprintf (Line + Used, sizeof (Line) - Used, Spec, va_arg (Marker, CHAR8 *));
        break;
      case 'd':
        if (Long) {
          Spec[SpecUsed++] = 'l';
          Spec[SpecUsed++] = 'l';
        }

        Spec[SpecUsed++] = 'd';
        Spec[SpecUsed]   = '\0';
        Wrote            = Long ? snprintf (Line + Used, sizeof (Line) - Used, Spec, va_arg (Marker, long long))
                                : snprintf (Line + Used, sizeof (Line) - Used, Spec, va_arg (Marker, int));
        break;
      case 'u':
      case 'x':
      case 'X':
        if (Long) {
          Spec[SpecUsed++] = 'l';
          Spec[SpecUsed++] = 'l';
        }

        Spec[SpecUsed++] = *Format;
        Spec[SpecUsed]   = '\0';
        Wrote            = Long ? snprintf (Line + Used, sizeof (Line) - Used, Spec, va_arg (Marker, unsigned long long))
                                : snprintf (Line + Used, sizeof (Line) - Used, Spec, va_arg (Marker, unsigned int));
        break;
      case 'p':
        Wrote = snprintf (Line + Used, sizeof (Line) - Used, "%p", va_arg (Marker, VOID *));
        break;
      case 'r':
        Wrote = snprintf (Line + Used, sizeof (Line) - Used, "%s", StatusName (va_arg (Marker, RETURN_STATUS)));
        break;
      case 's':
        (VOID)va_arg (Marker, VOID *);
        Wrote = snprintf (Line + Used, sizeof (Line) - Used, "<CHAR16 string>");
        break;
      case '%':
        Wrote = snprintf (Line + Used, sizeof (Line) - Used, "%%");
        break;
      default:
        Wrote = snprintf (Line + Used, sizeof (Line) - Used, "<%%%c?>", *Format);
        break;
    }

    if (*Format != '\0') {
      Format++;
    }

    if (Wrote > 0) {
      Used = MIN (Used + (UINTN)Wrote, sizeof (Line) - 1);
    }
  }

  Line[Used] = '\0';
  while ((Used > 0) && (Line[Used - 1] == '\n')) {
    Line[--Used] = '\0';
  }

  if (mLogLines < LOG_LINES) {
    memcpy (mLog[mLogLines], Line, sizeof (Line));
  }

  mLogLines++;
  if (mVerbose) {
    printf ("      | %s\n", Line);
  }
}

VOID
EFIAPI
DebugVPrint (
  IN  UINTN        ErrorLevel,
  IN  CONST CHAR8  *Format,
  IN  VA_LIST      VaListMarker
  )
{
  LogLine (Format, VaListMarker);
}

VOID
EFIAPI
DebugPrint (
  IN  UINTN        ErrorLevel,
  IN  CONST CHAR8  *Format,
  ...
  )
{
  va_list  Marker;

  va_start (Marker, Format);
  LogLine (Format, Marker);
  va_end (Marker);
}

VOID
EFIAPI
DebugAssert (
  IN CONST CHAR8  *FileName,
  IN UINTN        LineNumber,
  IN CONST CHAR8  *Description
  )
{
  mAssertions++;
  printf ("      ASSERT %s:%u: %s\n", FileName, (unsigned)LineNumber, Description);
}

BOOLEAN EFIAPI DebugAssertEnabled (VOID)
{
  return TRUE;
}

BOOLEAN EFIAPI DebugPrintEnabled (VOID)
{
  return TRUE;
}

BOOLEAN EFIAPI DebugCodeEnabled (VOID)
{
  return TRUE;
}

BOOLEAN EFIAPI DebugClearMemoryEnabled (VOID)
{
  return FALSE;
}

BOOLEAN EFIAPI DebugPrintLevelEnabled (IN CONST UINTN ErrorLevel)
{
  return TRUE;
}

STATIC BOOLEAN
Logged (
  IN CONST CHAR8  *Needle
  )
{
  UINTN  Index;

  for (Index = 0; Index < MIN (mLogLines, LOG_LINES); Index++) {
    if (strstr (mLog[Index], Needle) != NULL) {
      return TRUE;
    }
  }

  return FALSE;
}

// ---------------------------------------------------------------------------
// The two barriers: AnsBarrier.c is ARM code. Counted.
// ---------------------------------------------------------------------------

STATIC UINTN  mWmb;
STATIC UINTN  mRmb;

void
ans_env_wmb (
  struct ans_env  *env
  )
{
  mWmb++;
}

void
ans_env_rmb (
  struct ans_env  *env
  )
{
  mRmb++;
}

// ---------------------------------------------------------------------------
// TimerLib: the fake's clock
// ---------------------------------------------------------------------------

STATIC UINT64  mDelayed;

UINTN
EFIAPI
MicroSecondDelay (
  IN UINTN  MicroSeconds
  )
{
  mDelayed    += MicroSeconds;
  mTplAtAccess = mTpl;
  MaybeResetEvent ();
  if (mFake != NULL) {
    fake_advance (mFake, (uint32_t)MicroSeconds);
    fake_tick (mFake);
  }

  return MicroSeconds;
}

// ---------------------------------------------------------------------------
// IoLib: registers go to the fake, by the region the address falls in
// ---------------------------------------------------------------------------

STATIC UINTN   mMmio;
STATIC UINTN   mStrayMmio;
STATIC UINTN   mLastMmioAddress;
STATIC UINT32  mLastMmioWidth;

STATIC BOOLEAN
FakeRegister (
  IN  UINTN   Address,
  IN  UINT32  Width,
  OUT int     *Region,
  OUT UINT32  *Offset
  )
{
  CONST ANS_ENV_REGION  *Range;
  int                   Index;

  mMmio++;
  mLastMmioAddress = Address;
  mLastMmioWidth   = Width;
  mTplAtAccess     = mTpl;
  MaybeResetEvent ();
  if (mFake == NULL) {
    return FALSE;
  }

  for (Index = 0; Index < ANS_RGN_COUNT; Index++) {
    Range = &mAnsDisk.Env.Region[Index];
    if ((Range->Base != 0) && (Address >= Range->Base) && (Address - Range->Base + Width <= Range->Size)) {
      *Region = Index;
      *Offset = (UINT32)(Address - Range->Base);
      return TRUE;
    }
  }

  mStrayMmio++;
  return FALSE;
}

UINT32
EFIAPI
MmioRead32 (
  IN UINTN  Address
  )
{
  int     Region;
  UINT32  Offset;

  if (!FakeRegister (Address, 4, &Region, &Offset)) {
    return 0x11223344;
  }

  return (UINT32)fake_reg_read (mFake, Region, Offset, 4);
}

UINT32
EFIAPI
MmioWrite32 (
  IN UINTN   Address,
  IN UINT32  Value
  )
{
  int     Region;
  UINT32  Offset;

  if (FakeRegister (Address, 4, &Region, &Offset)) {
    fake_reg_write (mFake, Region, Offset, 4, Value);
  }

  return Value;
}

UINT64
EFIAPI
MmioRead64 (
  IN UINTN  Address
  )
{
  int     Region;
  UINT32  Offset;

  if (!FakeRegister (Address, 8, &Region, &Offset)) {
    return 0x1122334455667788ULL;
  }

  return fake_reg_read (mFake, Region, Offset, 8);
}

UINT64
EFIAPI
MmioWrite64 (
  IN UINTN   Address,
  IN UINT64  Value
  )
{
  int     Region;
  UINT32  Offset;

  if (FakeRegister (Address, 8, &Region, &Offset)) {
    fake_reg_write (mFake, Region, Offset, 8, Value);
  }

  return Value;
}

// ---------------------------------------------------------------------------
// NonCoherentDmaLib: memory the fake controller reaches
//
// An allocation is a block of the fake's memory. A mapping of a caller's buffer
// for the device to write into is a block of its own, copied into the buffer
// at DmaUnmap() and freed: the data reaches the caller only through the unmap,
// as with the real library, which invalidates the cache lines there. A mapping
// for the device to read from is a block of its own too, the buffer copied into
// it at DmaMap(), as the real library writes the cache lines back there: what the
// buffer holds after the map does not reach the disk.
//
// The device address lies in its page where the real library would have it: where
// the caller's buffer lies, which the device reaches itself, except for a read into
// a buffer not aligned to DMA_ALIGNMENT, start or length: that goes through a buffer
// of the library's, aligned to DMA_ALIGNMENT and no more.
// ---------------------------------------------------------------------------

typedef struct {
  BOOLEAN              Live;
  BOOLEAN              Allocation;    // TRUE: DmaAllocateAlignedBuffer(); FALSE: a mapping
  BOOLEAN              Mapped;        // an allocation mapped as a common buffer
  BOOLEAN              DeviceReads;   // a mapping for the device to read from
  VOID                 *Host;         // the caller's address
  VOID                 *Bounce;       // a mapping: what the device writes
  UINT64               Device;
  UINTN                Offset;        // a mapping: of the device address in the block
  UINTN                Bytes;
  UINTN                Pages;
} DMA_RECORD;

#define DMA_RECORDS  256

STATIC DMA_RECORD  mDma[DMA_RECORDS];
STATIC UINTN       mDmaRecords;

STATIC UINTN    mAllocs;
STATIC UINTN    mFrees;
STATIC UINTN    mMaps;              // of callers' buffers, either way
STATIC UINTN    mReadMaps;          // of them for the device to read from (writes)
STATIC UINTN    mBounces;           // of them through a buffer of the library's
STATIC UINTN    mLargestMap;        // bytes
STATIC UINTN    mUnmaps;
STATIC UINTN    mCallsInExit;       // DmaLib calls inside ExitBootServices
STATIC UINTN    mUnmapInFlight;     // a mapping unmapped while the read was in flight
STATIC UINTN    mFreeWhileMapped;
STATIC BOOLEAN  mInExitBootServices;
STATIC EFI_TPL  mTplAtMap;

//
// Knobs
//
STATIC BOOLEAN  mFailAlloc;
STATIC UINT64   mCommonBufferSkew;  // added to the device address of a common buffer
STATIC BOOLEAN  mShortenMaps;       // map about half of what is asked

STATIC DMA_RECORD *
NewDmaRecord (
  VOID
  )
{
  if (mDmaRecords == DMA_RECORDS) {
    printf ("out of DMA records\n");
    exit (2);
  }

  ZeroMem (&mDma[mDmaRecords], sizeof (mDma[0]));
  return &mDma[mDmaRecords++];
}

EFI_STATUS
EFIAPI
DmaAllocateAlignedBuffer (
  IN  EFI_MEMORY_TYPE  MemoryType,
  IN  UINTN            Pages,
  IN  UINTN            Alignment,
  OUT VOID             **HostAddress
  )
{
  DMA_RECORD  *Record;
  void        *Va;
  uint64_t    Dva;

  if (mInExitBootServices) {
    mCallsInExit++;
  }

  if (mFailAlloc || (Alignment != SIZE_16KB) || (MemoryType != EfiBootServicesData)) {
    return EFI_OUT_OF_RESOURCES;
  }

  if (!fake_mem_alloc (mFake, EFI_PAGES_TO_SIZE (Pages), true, &Va, &Dva)) {
    return EFI_OUT_OF_RESOURCES;
  }

  // Not zeroed: the environment must zero it
  memset (Va, 0xa5, EFI_PAGES_TO_SIZE (Pages));

  Record             = NewDmaRecord ();
  Record->Live       = TRUE;
  Record->Allocation = TRUE;
  Record->Host       = Va;
  Record->Device     = Dva;
  Record->Pages      = Pages;
  *HostAddress       = Va;
  mAllocs++;
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
DmaFreeBuffer (
  IN  UINTN  Pages,
  IN  VOID   *HostAddress
  )
{
  UINTN  Index;

  if (mInExitBootServices) {
    mCallsInExit++;
  }

  for (Index = 0; Index < mDmaRecords; Index++) {
    if (mDma[Index].Live && mDma[Index].Allocation && (mDma[Index].Host == HostAddress) && (mDma[Index].Pages == Pages)) {
      if (mDma[Index].Mapped) {
        mFreeWhileMapped++;
      }

      fake_mem_free (mFake, mDma[Index].Device);
      mDma[Index].Live = FALSE;
      mFrees++;
      return EFI_SUCCESS;
    }
  }

  printf ("      DmaFreeBuffer of memory never allocated\n");
  mFreeWhileMapped++;
  return EFI_INVALID_PARAMETER;
}

EFI_STATUS
EFIAPI
DmaMap (
  IN     DMA_MAP_OPERATION     Operation,
  IN     VOID                  *HostAddress,
  IN OUT UINTN                 *NumberOfBytes,
  OUT    PHYSICAL_ADDRESS      *DeviceAddress,
  OUT    VOID                  **Mapping
  )
{
  DMA_RECORD  *Record;
  UINTN       Index;
  void        *Va;
  uint64_t    Dva;

  if (mInExitBootServices) {
    mCallsInExit++;
  }

  if (Operation == MapOperationBusMasterCommonBuffer) {
    for (Index = 0; Index < mDmaRecords; Index++) {
      if (mDma[Index].Live && mDma[Index].Allocation && (mDma[Index].Host == HostAddress)) {
        mDma[Index].Mapped = TRUE;
        *NumberOfBytes     = MIN (*NumberOfBytes, EFI_PAGES_TO_SIZE (mDma[Index].Pages));
        *DeviceAddress     = mDma[Index].Device + mCommonBufferSkew;
        *Mapping           = &mDma[Index];
        return EFI_SUCCESS;
      }
    }

    return EFI_UNSUPPORTED;
  }

  if ((Operation != MapOperationBusMasterWrite) && (Operation != MapOperationBusMasterRead)) {
    printf ("      DmaMap with operation %d\n", (int)Operation);
    return EFI_UNSUPPORTED;
  }

  if (mShortenMaps && (*NumberOfBytes > SIZE_4KB)) {
    *NumberOfBytes = *NumberOfBytes / 2 + 100;
  }

  Record              = NewDmaRecord ();
  Record->DeviceReads = Operation == MapOperationBusMasterRead;
  Record->Offset      = (UINTN)HostAddress & EFI_PAGE_MASK;
  if (!Record->DeviceReads && ((((UINTN)HostAddress | *NumberOfBytes) & (DMA_ALIGNMENT - 1)) != 0)) {
    Record->Offset = DMA_ALIGNMENT;
    mBounces++;
  }

  if (!fake_mem_alloc (mFake, Record->Offset + *NumberOfBytes, false, &Va, &Dva)) {
    return EFI_OUT_OF_RESOURCES;
  }

  Record->Live   = TRUE;
  Record->Host   = HostAddress;
  Record->Bounce = (UINT8 *)Va + Record->Offset;
  Record->Device = Dva;
  Record->Bytes  = *NumberOfBytes;
  mLargestMap    = MAX (mLargestMap, Record->Bytes);
  if (Record->DeviceReads) {
    memcpy (Record->Bounce, HostAddress, *NumberOfBytes);
    mReadMaps++;
  }

  *DeviceAddress = Dva + Record->Offset;
  *Mapping       = Record;
  mTplAtMap      = mTpl;
  mMaps++;
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
DmaUnmap (
  IN  VOID  *Mapping
  )
{
  DMA_RECORD  *Record;

  if (mInExitBootServices) {
    mCallsInExit++;
  }

  Record = Mapping;
  if (Record->Allocation) {
    Record->Mapped = FALSE;
    return EFI_SUCCESS;
  }

  if (mAnsDisk.Core.nvme.inflight != 0) {
    mUnmapInFlight++;
  }

  if (!Record->DeviceReads) {
    memcpy (Record->Host, Record->Bounce, Record->Bytes);
  }

  fake_mem_free (mFake, Record->Device);
  Record->Live = FALSE;
  mUnmaps++;
  return EFI_SUCCESS;
}

// ---------------------------------------------------------------------------
// MemoryAllocationLib: the pool, counted
// ---------------------------------------------------------------------------

STATIC UINTN    mPoolAllocs;
STATIC UINTN    mPoolFrees;
STATIC BOOLEAN  mFailPool;

VOID *
EFIAPI
AllocateZeroPool (
  IN UINTN  AllocationSize
  )
{
  if (mInExitBootServices) {
    mCallsInExit++;
  }

  if (mFailPool) {
    return NULL;
  }

  mPoolAllocs++;
  return calloc (1, AllocationSize);
}

VOID
EFIAPI
FreePool (
  IN VOID  *Buffer
  )
{
  if (mInExitBootServices) {
    mCallsInExit++;
  }

  mPoolFrees++;
  free (Buffer);
}

// ---------------------------------------------------------------------------
// Boot services
// ---------------------------------------------------------------------------

STATIC UINTN             mEventsCreated;
STATIC UINTN             mEventsClosed;
STATIC EFI_EVENT_NOTIFY  mExitNotify;
STATIC VOID              *mExitContext;
STATIC EFI_TPL           mExitTpl;
STATIC UINT32            mExitType;
STATIC BOOLEAN           mExitGroupRight;
STATIC UINT8             mEventToken;

//
// The reset notification: the driver's, and what the firmware gives it to register
//
STATIC UINTN             mResetsRegistered;
STATIC UINTN             mResetsUnregistered;
STATIC EFI_RESET_SYSTEM  mResetNotify;

//
// What is installed, by handle; the first is namespace 1
//
#define MAX_HANDLES  8

STATIC UINTN                     mInstalls;
STATIC UINTN                     mUninstalls;
STATIC UINTN                     mLive;        // handles with protocols now
STATIC EFI_BLOCK_IO_PROTOCOL     *mBlockIos[MAX_HANDLES];
STATIC EFI_DEVICE_PATH_PROTOCOL  *mDevicePaths[MAX_HANDLES];
STATIC UINT8                     mHandleTokens[MAX_HANDLES];
STATIC EFI_BLOCK_IO_PROTOCOL     *mBlockIo;    // mBlockIos[0]
STATIC EFI_DEVICE_PATH_PROTOCOL  *mDevicePath; // mDevicePaths[0]

//
// Knobs
//
STATIC BOOLEAN  mNoResetProtocol;
STATIC BOOLEAN  mFailRegister;
STATIC BOOLEAN  mFailCreateEvent;
STATIC UINTN    mFailInstallAt;     // this install fails, from 1; 0: none
STATIC UINTN    mFailUninstallOf;   // the protocols of this install cannot be taken back, from 1; 0: none

//
// Events that call ResetSystem(), at TPL_NOTIFY as the watchdog's and the terminal's
// do. One comes in at the mResetEventAt-th register access or wait from now (0: none);
// it runs at once, or when the TPL is below its own again.
//
STATIC UINTN    mResetEventAt;
STATIC BOOLEAN  mResetNow;      // not from an event: at TPL_HIGH_LEVEL, at once
STATIC BOOLEAN  mResetPending;
STATIC UINTN    mResetsRun;

//
// ResetSystem() as ResetSystemRuntimeDxe does it before ExitBootServices
//
STATIC VOID
ResetSystem (
  IN EFI_TPL  Tpl
  )
{
  EFI_TPL  Old;

  if (mResetNotify == NULL) {
    return;
  }

  Old                 = mTpl;
  mTpl                = Tpl;
  mInExitBootServices = TRUE;
  mResetsRun++;
  mResetNotify (EfiResetCold, EFI_SUCCESS, 0, NULL);
  mInExitBootServices = FALSE;
  if (mTpl != Tpl) {
    printf ("      the reset notification leaves the TPL at %u, not %u\n", (unsigned)mTpl, (unsigned)Tpl);
    mAssertions++;
  }

  mTpl = Old;
}

STATIC VOID
RunResetEvent (
  VOID
  )
{
  if (mResetPending && (mTpl < TPL_NOTIFY)) {
    mResetPending = FALSE;
    ResetSystem (TPL_NOTIFY);
  }
}

STATIC VOID
MaybeResetEvent (
  VOID
  )
{
  if ((mResetEventAt == 0) || (--mResetEventAt != 0)) {
    return;
  }

  if (mResetNow) {
    ResetSystem (TPL_HIGH_LEVEL);
  } else {
    mResetPending = TRUE;
    RunResetEvent ();
  }
}

//
// As the DXE core: the TPL is only raised to a higher one or the same
//
STATIC
EFI_TPL
EFIAPI
StubRaiseTpl (
  IN EFI_TPL  NewTpl
  )
{
  EFI_TPL  Old;

  Old = mTpl;
  if (NewTpl < Old) {
    printf ("      RaiseTPL from %u to %u\n", (unsigned)Old, (unsigned)NewTpl);
    mAssertions++;
  }

  mTpl = NewTpl;
  return Old;
}

STATIC
VOID
EFIAPI
StubRestoreTpl (
  IN EFI_TPL  OldTpl
  )
{
  mTpl = OldTpl;
  RunResetEvent ();
}

STATIC
EFI_STATUS
EFIAPI
StubRegisterResetNotify (
  IN EFI_RESET_NOTIFICATION_PROTOCOL  *This,
  IN EFI_RESET_SYSTEM                 ResetFunction
  )
{
  if (mFailRegister) {
    return EFI_OUT_OF_RESOURCES;
  }

  mResetsRegistered++;
  mResetNotify = ResetFunction;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
StubUnregisterResetNotify (
  IN EFI_RESET_NOTIFICATION_PROTOCOL  *This,
  IN EFI_RESET_SYSTEM                 ResetFunction
  )
{
  if (mResetNotify != ResetFunction) {
    printf ("      a reset notification that is not registered is taken back\n");
    return EFI_INVALID_PARAMETER;
  }

  mResetsUnregistered++;
  mResetNotify = NULL;
  return EFI_SUCCESS;
}

STATIC EFI_RESET_NOTIFICATION_PROTOCOL  mResetProtocol = { StubRegisterResetNotify, StubUnregisterResetNotify };

STATIC
EFI_STATUS
EFIAPI
StubLocateProtocol (
  IN  EFI_GUID  *Protocol,
  IN  VOID      *Registration OPTIONAL,
  OUT VOID      **Interface
  )
{
  if (mNoResetProtocol || (memcmp (Protocol, &gEfiResetNotificationProtocolGuid, sizeof (EFI_GUID)) != 0)) {
    return EFI_NOT_FOUND;
  }

  *Interface = &mResetProtocol;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
StubCreateEventEx (
  IN       UINT32            Type,
  IN       EFI_TPL           NotifyTpl,
  IN       EFI_EVENT_NOTIFY  NotifyFunction OPTIONAL,
  IN CONST VOID              *NotifyContext OPTIONAL,
  IN CONST EFI_GUID          *EventGroup OPTIONAL,
  OUT      EFI_EVENT         *Event
  )
{
  if (mFailCreateEvent) {
    return EFI_OUT_OF_RESOURCES;
  }

  mEventsCreated++;
  mExitNotify     = NotifyFunction;
  mExitContext    = (VOID *)NotifyContext;
  mExitTpl        = NotifyTpl;
  mExitType       = Type;
  mExitGroupRight = (EventGroup != NULL) && (memcmp (EventGroup, &gEfiEventExitBootServicesGuid, sizeof (EFI_GUID)) == 0);
  *Event          = &mEventToken;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
StubCloseEvent (
  IN EFI_EVENT  Event
  )
{
  mEventsClosed++;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
StubInstallMultipleProtocolInterfaces (
  IN OUT EFI_HANDLE  *Handle,
  ...
  )
{
  va_list   Marker;
  EFI_GUID  *Guid;
  VOID      *Interface;
  UINTN     Index;

  if ((mFailInstallAt != 0) && (mInstalls + 1 == mFailInstallAt)) {
    return EFI_OUT_OF_RESOURCES;
  }

  if ((*Handle != NULL) || (mInstalls == MAX_HANDLES)) {
    printf ("      an install onto a handle that is there already, or too many\n");
    return EFI_INVALID_PARAMETER;
  }

  Index = mInstalls;
  va_start (Marker, Handle);
  for (Guid = va_arg (Marker, EFI_GUID *); Guid != NULL; Guid = va_arg (Marker, EFI_GUID *)) {
    Interface = va_arg (Marker, VOID *);
    if (memcmp (Guid, &gEfiBlockIoProtocolGuid, sizeof (EFI_GUID)) == 0) {
      mBlockIos[Index] = Interface;
    } else if (memcmp (Guid, &gEfiDevicePathProtocolGuid, sizeof (EFI_GUID)) == 0) {
      mDevicePaths[Index] = Interface;
    } else {
      printf ("      a protocol the test does not know is installed\n");
    }
  }

  va_end (Marker);
  *Handle     = &mHandleTokens[Index];
  mBlockIo    = mBlockIos[0];
  mDevicePath = mDevicePaths[0];
  mInstalls++;
  mLive++;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
StubUninstallMultipleProtocolInterfaces (
  IN EFI_HANDLE  Handle,
  ...
  )
{
  va_list   Marker;
  EFI_GUID  *Guid;
  VOID      *Interface;
  UINTN     Index;

  Index = (UINT8 *)Handle - mHandleTokens;
  if ((Index >= mInstalls) || (mBlockIos[Index] == NULL)) {
    printf ("      an uninstall from a handle that has nothing\n");
    return EFI_INVALID_PARAMETER;
  }

  // What a driver that does not let go of the handle gives
  if (Index + 1 == mFailUninstallOf) {
    return EFI_ACCESS_DENIED;
  }

  va_start (Marker, Handle);
  for (Guid = va_arg (Marker, EFI_GUID *); Guid != NULL; Guid = va_arg (Marker, EFI_GUID *)) {
    Interface = va_arg (Marker, VOID *);
    if (((memcmp (Guid, &gEfiBlockIoProtocolGuid, sizeof (EFI_GUID)) == 0) && (Interface != mBlockIos[Index])) ||
        ((memcmp (Guid, &gEfiDevicePathProtocolGuid, sizeof (EFI_GUID)) == 0) && (Interface != mDevicePaths[Index])))
    {
      printf ("      an uninstall of an interface that was not installed there\n");
    }
  }

  va_end (Marker);
  mBlockIos[Index]    = NULL;
  mDevicePaths[Index] = NULL;
  mUninstalls++;
  mLive--;
  return EFI_SUCCESS;
}

//
// Only what the driver may call is there; anything else is a NULL pointer
//
STATIC EFI_BOOT_SERVICES  mBootServices = {
  .RaiseTPL                           = StubRaiseTpl,
  .RestoreTPL                         = StubRestoreTpl,
  .LocateProtocol                     = StubLocateProtocol,
  .CreateEventEx                      = StubCreateEventEx,
  .CloseEvent                         = StubCloseEvent,
  .InstallMultipleProtocolInterfaces  = StubInstallMultipleProtocolInterfaces,
  .UninstallMultipleProtocolInterfaces = StubUninstallMultipleProtocolInterfaces,
};

EFI_BOOT_SERVICES  *gBS = &mBootServices;

// ---------------------------------------------------------------------------
// One boot
// ---------------------------------------------------------------------------

STATIC VOID
NewWorld (
  VOID
  )
{
  UINT32  Index;

  for (Index = 0; Index < mFakeStore.nblocks; Index++) {
    free (mFakeStore.blocks[Index].va);
  }

  fake_init (&mFakeStore, SART_VERSION);
  mFake = &mFakeStore;

  ZeroMem (mDma, sizeof (mDma));
  mDmaRecords         = 0;
  mAllocs             = 0;
  mFrees              = 0;
  mMaps               = 0;
  mReadMaps           = 0;
  mBounces            = 0;
  mLargestMap         = 0;
  mUnmaps             = 0;
  mCallsInExit        = 0;
  mUnmapInFlight      = 0;
  mFreeWhileMapped    = 0;
  mInExitBootServices = FALSE;
  mTpl                = TPL_APPLICATION;
  mTplAtMap           = TPL_APPLICATION;
  mTplAtAccess        = TPL_APPLICATION;
  mFailAlloc          = FALSE;
  mCommonBufferSkew   = 0;
  mShortenMaps        = FALSE;

  mEventsCreated   = 0;
  mEventsClosed    = 0;
  mExitNotify      = NULL;
  mExitContext     = NULL;
  mExitTpl         = 0;
  mExitType        = 0;
  mExitGroupRight  = FALSE;
  mInstalls        = 0;
  mUninstalls      = 0;
  mLive            = 0;
  ZeroMem (mBlockIos, sizeof (mBlockIos));
  ZeroMem (mDevicePaths, sizeof (mDevicePaths));
  mBlockIo         = NULL;
  mDevicePath      = NULL;
  mNoResetProtocol = FALSE;
  mFailRegister    = FALSE;
  mFailCreateEvent = FALSE;
  mFailInstallAt   = 0;
  mFailUninstallOf = 0;

  mResetsRegistered   = 0;
  mResetsUnregistered = 0;
  mResetNotify        = NULL;
  mResetEventAt       = 0;
  mResetNow           = FALSE;
  mResetPending       = FALSE;
  mResetsRun          = 0;
  mPoolAllocs      = 0;
  mPoolFrees       = 0;
  mFailPool        = FALSE;

  mMmio       = 0;
  mStrayMmio  = 0;
  mDelayed    = 0;
  mLogLines   = 0;
  mAssertions = 0;
  if (mAnsDisk.Namespaces != NULL) {
    free (mAnsDisk.Namespaces);
  }

  ZeroMem (&mAnsDisk, sizeof (mAnsDisk));
}

STATIC EFI_STATUS
Boot (
  IN CONST TEST_MACHINE  *Machine
  )
{
  BuildMachine (Machine);
  return AnsDiskPublish (BuiltTree (), &mAnsDisk);
}

STATIC VOID
ExitBootServices (
  VOID
  )
{
  mInExitBootServices = TRUE;
  mExitNotify (&mEventToken, mExitContext);
  mInExitBootServices = FALSE;
}

STATIC UINT32
IoReads (
  VOID
  )
{
  UINT32  Count;
  UINT32  Index;

  Count = 0;
  for (Index = 0; Index < mFake->ncmds; Index++) {
    if ((mFake->cmds[Index].queue == 1) && (mFake->cmds[Index].opcode == 0x02)) {
      Count++;
    }
  }

  return Count;
}

//
// What must hold after every boot: nothing the fake objects to, every register
// access inside a region, memory unmapped and freed only once the controller is
// done with it, no assertion, nothing in ExitBootServices
//
STATIC VOID
CheckClean (
  IN CONST CHAR8  *When
  )
{
  snprintf (
    mWhat,
    sizeof (mWhat),
    "%.60s: the fake controller saw nothing wrong%s%.300s",
    When,
    mFake->violations != 0 ? " -- it saw: " : "",
    mFake->violations != 0 ? mFake->first_violation : ""
    );
  Expect (mFake->violations == 0, mWhat);
  snprintf (mWhat, sizeof (mWhat), "%s: every register access inside its region", When);
  Expect (mStrayMmio == 0 && mAnsDisk.Env.Refused == 0, mWhat);
  snprintf (mWhat, sizeof (mWhat), "%s: memory unmapped only after the controller is done with it, freed only unmapped", When);
  Expect (mUnmapInFlight == 0 && mFreeWhileMapped == 0, mWhat);
  snprintf (mWhat, sizeof (mWhat), "%s: no assertion failed, no DMA call inside ExitBootServices", When);
  Expect (mAssertions == 0 && mCallsInExit == 0, mWhat);
}

STATIC BOOLEAN
DataOk (
  IN CONST UINT8  *Data,
  IN UINT64       Lba,
  IN UINTN        Bytes,
  IN UINT32       BlockSize
  )
{
  UINTN  Index;

  for (Index = 0; Index < Bytes; Index++) {
    if (Data[Index] != fake_disk_byte (Lba + Index / BlockSize, BlockSize, (UINT32)(Index % BlockSize))) {
      return FALSE;
    }
  }

  return TRUE;
}

STATIC EFI_STATUS
Read (
  IN EFI_LBA  Lba,
  IN UINTN    Bytes,
  IN VOID     *Buffer
  )
{
  return mBlockIo->ReadBlocks (mBlockIo, mBlockIo->Media->MediaId, Lba, Bytes, Buffer);
}

//
// A buffer aligned to a page, with room behind it
//
STATIC UINT8 *
NewBuffer (
  IN UINTN  Bytes
  )
{
  UINT8  *Buffer;

  Buffer = aligned_alloc (SIZE_4KB, ALIGN_VALUE (Bytes + SIZE_4KB, SIZE_4KB));
  if (Buffer == NULL) {
    printf ("out of memory\n");
    exit (2);
  }

  memset (Buffer, 0x5a, Bytes + SIZE_4KB);
  return Buffer;
}

// ---------------------------------------------------------------------------
// The environment
// ---------------------------------------------------------------------------

STATIC VOID
TestEnvRegisters (
  VOID
  )
{
  struct ans_env  *Env;
  UINTN           Before;

  NewWorld ();
  mFake = NULL;   // only what is asked is recorded
  Env   = &mAnsDisk.Env;
  Env->Region[ANS_RGN_NVME].Base = 0x4c5cc0000ULL;
  Env->Region[ANS_RGN_NVME].Size = 0x60000;
  Env->Region[ANS_RGN_PMGR].Base = 0x380700538ULL;
  Env->Region[ANS_RGN_PMGR].Size = 4;

  Expect (
    ans_env_read32 (Env, ANS_RGN_PMGR, 0) == 0x11223344 && mMmio == 1 && mLastMmioAddress == 0x380700538ULL && mLastMmioWidth == 4,
    "env: a 32-bit read of the 4-byte power state register reaches it"
    );
  Expect (
    ans_env_read64 (Env, ANS_RGN_NVME, 0x5fff8) == 0x1122334455667788ULL && mMmio == 2 && mLastMmioAddress == 0x4c5cc0000ULL + 0x5fff8 && mLastMmioWidth == 8,
    "env: a 64-bit read of the last 8 bytes of a region is one 64-bit access"
    );

  Before = mMmio;
  Expect (ans_env_read32 (Env, ANS_RGN_PMGR, 4) == MAX_UINT32, "env: a 32-bit read just past the end of a region reads all ones");
  Expect (ans_env_read64 (Env, ANS_RGN_PMGR, 0) == MAX_UINT64, "env: a 64-bit read of a 4-byte region reads all ones");
  Expect (ans_env_read64 (Env, ANS_RGN_NVME, 0x5fffc) == MAX_UINT64, "env: a 64-bit read across the end of a region reads all ones");
  Expect (ans_env_read32 (Env, ANS_RGN_NVME, 0x2) == MAX_UINT32, "env: a 32-bit read not aligned to 4 bytes reads all ones");
  Expect (ans_env_read32 (Env, ANS_RGN_NVME, 0xfffffffc) == MAX_UINT32, "env: an offset near 4 GiB does not wrap into the region");
  Expect (ans_env_read32 (Env, ANS_RGN_ASC, 0) == MAX_UINT32, "env: a region the device tree did not give is refused");
  Expect (ans_env_read32 (Env, ANS_RGN_COUNT, 0) == MAX_UINT32, "env: a region number past the last is refused");
  ans_env_write32 (Env, ANS_RGN_PMGR, 4, 1);
  ans_env_write64 (Env, ANS_RGN_NVME, 0x60000, 1);
  Expect (mMmio == Before, "env: none of the refused accesses reached the hardware");
  Expect (Env->Refused == 9, "env: each refused access is counted");
  Expect (Logged ("AnsBlockIoDxe: env: refused 4-byte access to region 3 offset 0x4"), "env: a refused access is logged");
}

STATIC VOID
TestEnvMemory (
  VOID
  )
{
  struct ans_env  *Env;
  struct ans_dma  Dma;
  struct ans_dma  Other;
  BOOLEAN         Zero;
  UINTN           Index;

  NewWorld ();
  Env = &mAnsDisk.Env;

  Expect (ans_env_dma_alloc (Env, 100, &Dma), "env: 100 bytes of device memory");
  Zero = TRUE;
  for (Index = 0; Index < SIZE_4KB; Index++) {
    Zero = Zero && ((UINT8 *)Dma.va)[Index] == 0;
  }

  Expect (Zero, "env: the whole page is zeroed (the library hands it out unzeroed)");
  Expect ((Dma.dva & (SIZE_16KB - 1)) == 0 && Dma.size == 100 && Dma.env_priv != NULL, "env: at a device address aligned to 16 KiB, mapped");
  Expect (mDma[0].Mapped, "env: the device address comes from DmaMap() as a common buffer");
  ans_env_dma_free (Env, &Dma);
  Expect (mFrees == 1 && !mDma[0].Mapped && Dma.va == NULL, "env: freeing unmaps and frees it");
  Expect (fake_live_env_blocks (mFake) == 0, "env: nothing is left allocated");

  mCommonBufferSkew = SIZE_4KB;
  Expect (!ans_env_dma_alloc (Env, SIZE_4KB, &Dma) && Dma.va == NULL, "env: memory whose device address is not aligned to 16 KiB is refused");
  Expect (fake_live_env_blocks (mFake) == 0 && mFreeWhileMapped == 0, "env: and is unmapped and freed again");
  mCommonBufferSkew = 0;

  mFailAlloc = TRUE;
  Expect (!ans_env_dma_alloc (Env, SIZE_4KB, &Dma), "env: an allocation the library fails fails");
  mFailAlloc = FALSE;

  Index = mAllocs;
  Expect (!ans_env_dma_alloc (Env, 0, &Dma), "env: 0 bytes are refused");
  Expect (!ans_env_dma_alloc (Env, ANS_ENV_DMA_MAX_SIZE + 1, &Dma), "env: more than 16 MiB is refused");
  Expect (mAllocs == Index, "env: neither reaches the library");

  Expect (ans_env_dma_alloc (Env, SIZE_8KB, &Dma), "env: 8 KiB of device memory");
  Env->Exiting = TRUE;
  Index        = mAllocs;
  Expect (!ans_env_dma_alloc (Env, SIZE_4KB, &Other) && mAllocs == Index, "env: inside ExitBootServices nothing is allocated");

  Index = mFrees;
  ans_env_dma_free (Env, &Dma);
  Expect (mFrees == Index && Dma.va == NULL, "env: inside ExitBootServices freeing leaves the memory as it is");
  Expect (fake_live_env_blocks (mFake) == 1, "env: it stays allocated, for the operating system to take over");
}

STATIC VOID
TestEnvLog (
  VOID
  )
{
  struct ans_env  *Env;

  NewWorld ();
  Env = &mAnsDisk.Env;

  ans_env_log (
    Env,
    "nvme: %s %d %u %x %02x %08x %llu %llx %016llx end",
    "abc",
    -5,
    7u,
    0xabu,
    5u,
    0x1234u,
    123456789012ULL,
    0xdeadbeefcafeULL,
    0x12ULL
    );
  Expect (
    Logged ("AnsBlockIoDxe: nvme: abc -5 7 ab 05 00001234 123456789012 deadbeefcafe 0000000000000012 end"),
    "env: every conversion the core uses comes out as in C, %s as an ASCII string"
    );

  ans_env_log (Env, "nvme: " X100 X100 X100 " %u", 1u);
  Expect (Logged ("AnsBlockIoDxe: a line of the core's log is too long to print"), "env: a format too long for the line is not cut off silently");

  Expect (ans_env_wait (Env, 0) == 1 && ans_env_wait (Env, 50) == 50 && mDelayed == 51, "env: a wait spins as long as asked, at least 1 us, and says so");
}

// ---------------------------------------------------------------------------
// The block device
// ---------------------------------------------------------------------------

STATIC VOID
TestNoController (
  VOID
  )
{
  TEST_MACHINE  Machine;
  TEST_ANS      Ans;

  NewWorld ();
  Expect (Boot (&mM4MacBookPro) == EFI_NOT_FOUND, "a tree without /arm-io/ans: not found");
  Expect (mInstalls == 0 && mEventsCreated == 0 && mMmio == 0 && mAllocs == 0, "  nothing published, no register touched, nothing allocated");
  Expect (Logged ("no internal disk: /arm-io/ans or /arm-io/sart-ans in the device tree cannot be read: Not Found"), "  the log says why");

  NewWorld ();
  Machine      = mM4MacBookProWithAns;
  Machine.Pmgr = NULL;
  Expect (Boot (&Machine) == EFI_NOT_FOUND && mInstalls == 0 && mMmio == 0, "a tree without the power manager: not found, nothing touched");

  NewWorld ();
  Ans                    = mAnsOfM4MacBookPro;
  Ans.Omit              |= OMIT_SART_VERSION;
  Ans.SartCompatible     = NULL;
  Ans.SartCompatibleLength = 0;
  Machine                = mM4MacBookProWithAns;
  Machine.Ans            = &Ans;
  Expect (Boot (&Machine) == EFI_NOT_FOUND && mInstalls == 0 && mMmio == 0, "a SART without a version: not found, nothing touched");
}

STATIC EFI_STATUS
Write (
  IN EFI_LBA  Lba,
  IN UINTN    Bytes,
  IN VOID     *Buffer
  )
{
  return mBlockIo->WriteBlocks (mBlockIo, mBlockIo->Media->MediaId, Lba, Bytes, Buffer);
}

STATIC UINT32
IoCommands (
  IN UINT8  Opcode
  )
{
  return fake_count_cmds (mFake, 1, Opcode);
}

//
// Bytes that differ from block to block and from what the fake's disk holds
//
STATIC VOID
Pattern (
  OUT UINT8  *Buffer,
  IN  UINTN  Bytes,
  IN  UINT8  Seed
  )
{
  UINTN  Index;

  for (Index = 0; Index < Bytes; Index++) {
    Buffer[Index] = (UINT8)(Seed * 37 + Index * 7 + (Index >> 12) + 1);
  }
}

//
// What the fake's disk holds now in namespace Nsid
//
STATIC BOOLEAN
OnDisk (
  IN UINT32       Nsid,
  IN UINT64       Lba,
  IN CONST UINT8  *Data,
  IN UINTN        Bytes
  )
{
  UINTN  Index;

  for (Index = 0; Index < Bytes; Index++) {
    if (Data[Index] != fake_ns_byte (mFake, Nsid, Lba + Index / SIZE_4KB, (UINT32)(Index % SIZE_4KB))) {
      return FALSE;
    }
  }

  return TRUE;
}

//
// VenHw(28206808-FEA0-41D8-B29B-5C34773EAA21)/NVMe(Nsid,0-0-0-0-0-0-0-0)
//
STATIC BOOLEAN
PathIs (
  IN CONST EFI_DEVICE_PATH_PROTOCOL  *Path,
  IN UINT8                           Nsid
  )
{
  UINT8  Expected[] = {
    0x01, 0x04, 0x14, 0x00,                             // VenHw
    0x08, 0x68, 0x20, 0x28, 0xa0, 0xfe, 0xd8, 0x41,
    0xb2, 0x9b, 0x5c, 0x34, 0x77, 0x3e, 0xaa, 0x21,
    0x03, 0x17, 0x10, 0x00,                             // NVMe
    Nsid, 0x00, 0x00, 0x00,                             // the namespace
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,     // EUI-64 0
    0x7f, 0xff, 0x04, 0x00                              // end
  };

  return Path != NULL && memcmp (Path, Expected, sizeof (Expected)) == 0;
}

//
// The flags every namespace's media has
//
STATIC BOOLEAN
MediaOk (
  IN CONST EFI_BLOCK_IO_PROTOCOL  *BlockIo,
  IN UINT64                       Blocks,
  IN BOOLEAN                      WriteCaching
  )
{
  CONST EFI_BLOCK_IO_MEDIA  *Media;

  if (BlockIo == NULL) {
    return FALSE;
  }

  Media = BlockIo->Media;
  return Media->BlockSize == 4096 && Media->LastBlock == Blocks - 1 && Media->MediaPresent && Media->MediaId == 0 &&
         !Media->ReadOnly && Media->WriteCaching == WriteCaching && !Media->RemovableMedia && !Media->LogicalPartition &&
         Media->IoAlign == 4 && Media->LowestAlignedLba == 0 && Media->LogicalBlocksPerPhysicalBlock == 1 &&
         BlockIo->Revision == EFI_BLOCK_IO_PROTOCOL_REVISION2;
}

//
// The controller was brought down the normal way and can be started again: its
// coprocessor went to sleep before RUN was cleared (R47)
//
STATIC BOOLEAN
DownNormally (
  VOID
  )
{
  return ans_get_state (&mAnsDisk.Core) == ANS_OFF && (mFake->cpu_control & 0x10) == 0 &&
         ans_can_start (&mAnsDisk.Core) && !mFake->wedged && mFake->cp == CP_OFF && fake_live_env_blocks (mFake) == 0;
}

STATIC VOID
TestStart (
  VOID
  )
{
  UINTN  Index;

  NewWorld ();
  Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "the M4's controller comes up");
  if (!Expect (mInstalls == M4_NAMESPACES && mLive == M4_NAMESPACES, "  a block device and its device path for each of its three namespaces")) {
    CheckClean ("first boot");
    return;
  }

  Expect (
    mEventsCreated == 1 && mExitType == EVT_NOTIFY_SIGNAL && mExitTpl == TPL_NOTIFY && mExitGroupRight && mExitContext == &mAnsDisk,
    "  with a notification for ExitBootServices"
    );
  Expect (mResetsRegistered == 1 && mResetNotify != NULL, "  and one for ResetSystem()");
  Expect (mFake->cp == CP_RUNNING && mFake->iocq_made && mFake->iosq_made, "  the fake's coprocessor runs, the I/O queues are made");
  Expect (mAnsDisk.Core.config.ioq_registers && mAnsDisk.Core.config.sart_version == SART_VERSION, "  with nvme-secure-bar and the SART version of the tree");
  Expect (MediaOk (mBlockIos[0], mFake->nsze, TRUE), "  namespace 1: its blocks, writable, a write cache, fixed, buffers aligned to 4 bytes");
  Expect (MediaOk (mBlockIos[1], 0x300, TRUE) && MediaOk (mBlockIos[2], 0x8000, TRUE), "  namespaces 2 and 3: 768 and 32768 blocks, the same");
  for (Index = 0; Index < M4_NAMESPACES; Index++) {
    snprintf (mWhat, sizeof (mWhat), "  the device path of the %u. is VenHw(28206808-...)/NVMe(0x%u,0-0-0-0-0-0-0-0)", (unsigned)Index + 1, (unsigned)Index + 1);
    Expect (PathIs (mDevicePaths[Index], (UINT8)(Index + 1)), mWhat);
  }

  Expect (mAnsDisk.Core.config.max_transfer == 0 && mAnsDisk.Core.config.steps == ANS_START_PLAIN, "  as much per command as the controller takes, brought up the plain way");
  Expect (Logged ("AnsBlockIoDxe: internal disk: 3 namespaces, a volatile write cache, 0x100000 bytes per command"), "  the log says what it found");
  Expect (Logged ("AnsBlockIoDxe: namespace 2: 768 blocks of 4096 bytes"), "  and each namespace");
  CheckClean ("first boot");

  NewWorld ();
  mFake->nsze = 1000;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS && mBlockIo->Media->LastBlock == 999, "a second boot, with another disk");
  Expect (PathIs (mDevicePaths[0], 1) && PathIs (mDevicePaths[1], 2) && PathIs (mDevicePaths[2], 3), "  the device paths are the same");
  CheckClean ("second boot");
}

STATIC VOID
TestNamespaces (
  VOID
  )
{
  NewWorld ();
  mFake->nn = 1;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS && mInstalls == 1 && PathIs (mDevicePath, 1), "a controller with one namespace: one block device");
  CheckClean ("one namespace");

  NewWorld ();
  mFake->ns_metadata[2] = 8;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS && mInstalls == 2, "namespace 2 with metadata: two block devices");
  Expect (PathIs (mDevicePaths[0], 1) && PathIs (mDevicePaths[1], 3) && MediaOk (mBlockIos[1], 0x8000, TRUE), "  namespaces 1 and 3");
  Expect (
    Logged ("AnsBlockIoDxe: namespace 2 left out: 768 blocks of 4096 bytes, 8 bytes of metadata each, protection type 0"),
    "  the log says why 2 is left out"
    );
  CheckClean ("namespace with metadata");

  NewWorld ();
  mFake->ns_dps[3] = 1;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS && mInstalls == 2 && PathIs (mDevicePaths[1], 2), "namespace 3 with end-to-end protection: left out");
  CheckClean ("namespace with protection");

  NewWorld ();
  mFake->ns_blocks[2] = 0;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS && mInstalls == 2 && PathIs (mDevicePaths[1], 3), "an inactive namespace 2: left out");
  CheckClean ("inactive namespace");

  NewWorld ();
  mFake->ns_status[3] = 0x0b;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS && mInstalls == 2 && PathIs (mDevicePaths[1], 2), "namespace 3 that cannot be identified: left out");
  CheckClean ("namespace not identified");
}

STATIC VOID
TestStartFails (
  VOID
  )
{
  NewWorld ();
  mFake->silent = true;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_DEVICE_ERROR, "a coprocessor that never answers: the controller does not come up");
  Expect (mInstalls == 0 && mEventsCreated == 0 && mPoolAllocs == 0, "  nothing is published");
  Expect (
    mFake->run_sets == 1 + ANS_START_RETRIES && ans_get_state (&mAnsDisk.Core) == ANS_FAILED,
    "  the core tries it again, ANS_START_RETRIES times; the driver does not"
    );
  Expect (fake_live_env_blocks (mFake) == 0, "  its memory is given back");
  Expect (Logged ("AnsBlockIoDxe: no internal disk: the controller did not come up"), "  the log says why");
  CheckClean ("silent coprocessor");

  NewWorld ();
  mFailAlloc = TRUE;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_DEVICE_ERROR && mInstalls == 0, "no device memory: not published");
  CheckClean ("no device memory");
}

STATIC VOID
TestPublishFails (
  VOID
  )
{
  UINT8   *Buffer;
  UINT32  Flushes;

  NewWorld ();
  mFailPool = TRUE;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_OUT_OF_RESOURCES && mInstalls == 0 && mEventsCreated == 0, "no memory for the namespaces: not published");
  Expect (DownNormally (), "  the controller is brought down, its memory given back");
  CheckClean ("no pool");

  NewWorld ();
  mFailCreateEvent = TRUE;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_OUT_OF_RESOURCES && mInstalls == 0, "no ExitBootServices event: not published");
  Expect (DownNormally (), "  the controller is brought down, its memory given back");
  Expect (mPoolAllocs == 1 && mPoolFrees == 1 && mAnsDisk.Namespaces == NULL, "  the namespaces are given back");
  Expect (mResetsRegistered == 0, "  no reset notification is left behind");
  CheckClean ("no event");

  NewWorld ();
  mNoResetProtocol = TRUE;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_NOT_FOUND && mInstalls == 0 && mEventsCreated == 0, "no reset notification protocol: not published");
  Expect (DownNormally () && mPoolFrees == 1, "  the controller is brought down, its memory given back");
  CheckClean ("no reset notification protocol");

  NewWorld ();
  mFailRegister = TRUE;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_OUT_OF_RESOURCES && mInstalls == 0, "the reset notification cannot be registered: not published");
  Expect (mEventsCreated == 1 && mEventsClosed == 1, "  the ExitBootServices event is closed again");
  Expect (DownNormally () && mPoolFrees == 1, "  the controller is brought down, its memory given back");
  CheckClean ("no reset notification");

  NewWorld ();
  mFailInstallAt = 1;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_OUT_OF_RESOURCES && mInstalls == 0 && mUninstalls == 0, "the protocols of namespace 1 cannot be installed: not published");
  Expect (mEventsCreated == 1 && mEventsClosed == 1, "  the ExitBootServices event is closed again");
  Expect (mResetsRegistered == 1 && mResetsUnregistered == 1, "  the reset notification is taken back");
  Expect (DownNormally () && mPoolFrees == 1, "  the controller is brought down, its memory given back");
  CheckClean ("no protocols");

  NewWorld ();
  mFailInstallAt = 3;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_OUT_OF_RESOURCES, "the protocols of namespace 3 cannot be installed: not published");
  Expect (mInstalls == 2 && mUninstalls == 2 && mLive == 0, "  those of 1 and 2 are taken back");
  Expect (mEventsClosed == 1 && mResetsUnregistered == 1 && DownNormally () && mPoolFrees == 1, "  the event is closed, the reset notification taken back, the controller brought down");
  CheckClean ("no protocols for namespace 3");

  NewWorld ();
  mFailInstallAt   = 3;
  mFailUninstallOf = 1;
  Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "nor those of 3, and those of 1 cannot be taken back: the driver stays, as NvmExpressDxe's");
  Expect (
    mInstalls == 2 && mUninstalls == 1 && mLive == 1 && mBlockIos[0] != NULL && mAnsDisk.Namespaces != NULL &&
    mAnsDisk.Namespaces[0].Handle == (EFI_HANDLE)&mHandleTokens[0] && mAnsDisk.Namespaces[1].Handle == NULL,
    "  namespace 1 stays published and keeps its handle, 2 is taken back"
    );
  Expect (
    mEventsClosed == 0 && mResetsUnregistered == 0 && mPoolFrees == 0 && ans_get_state (&mAnsDisk.Core) == ANS_READY,
    "  the event, the reset notification, the controller and its memory stay"
    );
  Buffer = NewBuffer (SIZE_4KB);
  Expect (Read (0, SIZE_4KB, Buffer) == EFI_SUCCESS && OnDisk (1, 0, Buffer, SIZE_4KB), "  namespace 1 can be read");
  Flushes = mFake->flushes;
  ExitBootServices ();
  Expect (
    ans_get_state (&mAnsDisk.Core) == ANS_OFF && mFake->cp == CP_OFF && mFake->shutdown_done && mFake->flushes - Flushes == M4_NAMESPACES,
    "  ExitBootServices flushes the namespaces and brings the controller down"
    );
  CheckClean ("namespace 1 stays");
  free (Buffer);
}

STATIC VOID
TestReads (
  VOID
  )
{
  UINT8    *Buffer;
  UINTN    Bytes;
  EFI_LBA  Last;
  UINT32   Reads;
  UINTN    Maps;

  NewWorld ();
  if (!Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "reads: the controller comes up")) {
    return;
  }

  Last   = mBlockIo->Media->LastBlock;
  Buffer = NewBuffer (SIZE_4MB);

  mWmb = 0;
  mRmb = 0;
  Expect (Read (0, SIZE_4KB, Buffer) == EFI_SUCCESS && DataOk (Buffer, 0, SIZE_4KB, 4096), "one block at 0");
  Expect (mWmb > 0 && mRmb > 0, "  the core goes through the environment's barriers");
  Expect (IoReads () == 1 && mMaps == 1 && mUnmaps == 1 && mReadMaps == 0, "  one command, its buffer mapped once for the device to write and unmapped");
  Expect (mTplAtMap == TPL_NOTIFY && mTplAtAccess == TPL_NOTIFY && mTpl == TPL_APPLICATION, "  at TPL_NOTIFY, and back after");
  Expect (Buffer[SIZE_4KB] == 0x5a, "  nothing written past the buffer");

  Bytes = (3 * BLOCKS_PER_READ + 2) * SIZE_4KB;
  Reads = IoReads ();
  Expect (Read (12345, Bytes, Buffer) == EFI_SUCCESS && DataOk (Buffer, 12345, Bytes, 4096), "3 x 256 + 2 blocks at 12345");
  Expect (IoReads () - Reads == 4 && mMaps == 5 && mUnmaps == 5, "  four commands, each mapped and unmapped");
  Expect (mFake->cmds[mFake->ncmds - 1].cdw10 == 12345 + 3 * BLOCKS_PER_READ, "  the last of them at the right block");
  Expect (Buffer[Bytes] == 0x5a, "  nothing written past the buffer");

  Expect (Read (Last, SIZE_4KB, Buffer) == EFI_SUCCESS && DataOk (Buffer, Last, SIZE_4KB, 4096), "the last block");
  Expect (Read (Last - 1, 2 * SIZE_4KB, Buffer) == EFI_SUCCESS && DataOk (Buffer, Last - 1, 2 * SIZE_4KB, 4096), "the last two blocks");

  Reads = IoReads ();
  Maps  = mMaps;
  Expect (Read (Last + 1, SIZE_4KB, Buffer) == EFI_INVALID_PARAMETER, "a block past the end: invalid parameter");
  Expect (Read (Last, 2 * SIZE_4KB, Buffer) == EFI_INVALID_PARAMETER, "two blocks across the end: invalid parameter");
  Expect (Read (MAX_UINT64, SIZE_4KB, Buffer) == EFI_INVALID_PARAMETER, "block 2^64-1: invalid parameter");
  Expect (Read (1, MAX_UINTN - SIZE_4KB + 1, Buffer) == EFI_INVALID_PARAMETER, "2^52 - 1 blocks: invalid parameter");
  Expect (Read (0, SIZE_4KB + 512, Buffer) == EFI_BAD_BUFFER_SIZE, "a length that is not whole blocks: bad buffer size");
  Expect (Read (0, SIZE_4KB, Buffer + 2) == EFI_INVALID_PARAMETER, "a buffer not aligned to 4 bytes: invalid parameter");
  Expect (Read (0, SIZE_4KB, NULL) == EFI_INVALID_PARAMETER, "no buffer: invalid parameter");
  Expect (mBlockIo->ReadBlocks (mBlockIo, 1, 0, SIZE_4KB, Buffer) == EFI_MEDIA_CHANGED, "another media ID: media changed");
  Expect (Read (0, 0, Buffer) == EFI_SUCCESS, "0 bytes: success");
  Expect (IoReads () == Reads && mMaps == Maps, "  none of these reached the controller or mapped memory");

  mBounces = 0;
  Expect (Read (7, 3 * SIZE_4KB, Buffer + 4) == EFI_SUCCESS && DataOk (Buffer + 4, 7, 3 * SIZE_4KB, 4096), "a buffer aligned to 4 bytes but not to a page");
  Expect (mBounces == 1, "  which the library bounces: it is not aligned to a cache line");
  Expect (Read (7, 3 * SIZE_4KB, Buffer + 256) == EFI_SUCCESS && DataOk (Buffer + 256, 7, 3 * SIZE_4KB, 4096) && mBounces == 1, "a buffer aligned to a cache line but not to a page: not bounced");

  mShortenMaps = TRUE;
  Reads        = IoReads ();
  Bytes        = 2 * BLOCKS_PER_READ * SIZE_4KB;
  Expect (Read (100, Bytes, Buffer) == EFI_SUCCESS && DataOk (Buffer, 100, Bytes, 4096), "DmaMap() mapping about half of each piece");
  Expect (IoReads () - Reads > 2 && mMaps == mUnmaps, "  more commands, each of whole blocks, all unmapped");
  mShortenMaps = FALSE;

  Reads = IoReads ();
  Expect (
    mBlockIos[2]->ReadBlocks (mBlockIos[2], 0, 0x7fff, SIZE_4KB, Buffer) == EFI_SUCCESS && OnDisk (3, 0x7fff, Buffer, SIZE_4KB),
    "the last block of namespace 3"
    );
  Expect (IoReads () - Reads == 1 && fake_last_cmd (mFake, 1, 0x02)->nsid == 3, "  a read of namespace 3");
  Expect (mBlockIos[2]->ReadBlocks (mBlockIos[2], 0, 0x8000, SIZE_4KB, Buffer) == EFI_INVALID_PARAMETER, "  one past it: invalid parameter");

  Reads = IoReads ();
  Expect (mBlockIo->Reset (mBlockIo, TRUE) == EFI_SUCCESS && mBlockIo->Reset (mBlockIo, FALSE) == EFI_SUCCESS && IoReads () == Reads, "Reset() does nothing and succeeds");

  CheckClean ("reads");
  free (Buffer);
}

STATIC VOID
TestReadsSmallBlocks (
  VOID
  )
{
  UINT8   *Buffer;
  UINTN   Bytes;
  UINT32  Reads;

  NewWorld ();
  mFake->lbads = 9;
  mFake->nsze  = 4096;
  if (!Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS && mBlockIo->Media->BlockSize == 512, "512-byte blocks: the controller comes up")) {
    return;
  }

  Buffer = NewBuffer (SIZE_2MB);
  Bytes  = 1000 * 512;
  Reads  = IoReads ();
  Expect (Read (3000, Bytes, Buffer) == EFI_SUCCESS && DataOk (Buffer, 3000, Bytes, 512), "1000 blocks of 512 bytes");
  Expect (IoReads () - Reads == 1, "  one command");
  Reads = IoReads ();
  Expect (Read (1, 3000 * 512, Buffer) == EFI_SUCCESS && DataOk (Buffer, 1, 3000 * 512, 512) && IoReads () - Reads == 2, "3000 blocks: two commands of at most 2048");
  Expect (Read (4095, 512, Buffer) == EFI_SUCCESS && DataOk (Buffer, 4095, 512, 512), "the last block");
  Expect (Read (4095, 1024, Buffer) == EFI_INVALID_PARAMETER, "two blocks across the end: invalid parameter");
  Expect (Read (0, 4096 + 256, Buffer) == EFI_BAD_BUFFER_SIZE, "half a block more: bad buffer size");
  CheckClean ("512-byte blocks");
  free (Buffer);
}

STATIC VOID
TestReadErrors (
  VOID
  )
{
  UINT8   *Buffer;
  UINT64  Before;
  UINTN   Maps;

  Buffer = NewBuffer (SIZE_64KB);

  NewWorld ();
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "read errors: the controller comes up")) {
    mFake->fail_read_status = 0x281;    // unrecovered read error
    Expect (Read (5, SIZE_4KB, Buffer) == EFI_DEVICE_ERROR, "a read the controller fails: device error");
    Expect (mMaps == 1 && mUnmaps == 1, "  its buffer is unmapped");
    Expect (Logged ("AnsBlockIoDxe: read failed, NVMe status 0x281"), "  the log has the NVMe status");
    mFake->fail_read_status = 0;
    Expect (Read (5, SIZE_4KB, Buffer) == EFI_SUCCESS && DataOk (Buffer, 5, SIZE_4KB, 4096), "  the next read works");
    CheckClean ("failed read");
  }

  NewWorld ();
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "a read that never completes: the controller comes up")) {
    mFake->hang_reads = true;
    Before            = mDelayed;
    Expect (Read (5, SIZE_4KB, Buffer) == EFI_DEVICE_ERROR, "a read that never completes: device error");
    Expect (
      mDelayed - Before >= ANS_DISK_TIMEOUT_US && Logged ("AnsBlockIoDxe: read not done in 5000000 us, bringing the controller down"),
      "  after 5 s"
      );
    Expect (DownNormally (), "  the controller is brought down the normal way and can be started again");
    Expect (mUnmaps == 1, "  then the buffer is unmapped");
    Maps = mMaps;
    Expect (Read (5, SIZE_4KB, Buffer) == EFI_DEVICE_ERROR && mMaps == Maps, "  later reads fail at once, nothing mapped");
    Expect (mBlockIo->FlushBlocks (mBlockIo) == EFI_DEVICE_ERROR, "  so do flushes");
    Expect (mBlockIo->Reset (mBlockIo, FALSE) == EFI_DEVICE_ERROR && mBlockIos[2]->Reset (mBlockIos[2], TRUE) == EFI_DEVICE_ERROR, "  so does Reset(), of every namespace");
    CheckClean ("read that never completes");

    ExitBootServices ();
    Expect (ans_get_state (&mAnsDisk.Core) == ANS_OFF && mCallsInExit == 0, "  ExitBootServices after it: nothing allocated or freed");
    CheckClean ("ExitBootServices after a controller brought down");
  }

  NewWorld ();
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "a coprocessor that crashes: the controller comes up")) {
    mFake->crash_now  = true;
    mFake->hang_reads = true;
    Before            = mDelayed;
    Expect (Read (5, SIZE_4KB, Buffer) == EFI_DEVICE_ERROR, "a coprocessor that crashes during a read: device error");
    Expect (mDelayed - Before < ANS_DISK_TIMEOUT_US && ans_get_state (&mAnsDisk.Core) == ANS_CRASHED, "  at once, not after the timeout");
    Expect (mBlockIo->Reset (mBlockIo, FALSE) == EFI_DEVICE_ERROR, "  Reset() fails");
    Expect (mUnmaps == mMaps && fake_live_env_blocks (mFake) == 0, "  the buffer is unmapped, the device memory given back");
    CheckClean ("crash during a read");
  }

  free (Buffer);
}

STATIC VOID
TestWrites (
  VOID
  )
{
  UINT8      *Buffer;
  UINT8      *Check;
  UINTN      Bytes;
  EFI_LBA    Last;
  UINT32     Writes;
  UINTN      Maps;
  struct fake_wblock  *Disk;

  Buffer = NewBuffer (SIZE_1MB);
  Check  = NewBuffer (SIZE_1MB);

  NewWorld ();
  mFake->mdts = WRITE_TEST_MDTS;
  if (!Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "writes: the controller comes up")) {
    return;
  }

  Last = mBlockIo->Media->LastBlock;

  Pattern (Buffer, SIZE_4KB, 1);
  Expect (Write (0, SIZE_4KB, Buffer) == EFI_SUCCESS && OnDisk (1, 0, Buffer, SIZE_4KB), "one block at 0: it is on the disk");
  Expect (IoCommands (0x01) == 1 && mReadMaps == 1 && mMaps == 1 && mUnmaps == 1, "  one command, its buffer mapped for the device to read and unmapped");
  Expect (mTplAtMap == TPL_NOTIFY && mTplAtAccess == TPL_NOTIFY && mTpl == TPL_APPLICATION, "  at TPL_NOTIFY, and back after");
  Expect (fake_last_cmd (mFake, 1, 0x01)->nsid == 1 && (fake_last_cmd (mFake, 1, 0x01)->cdw12 >> 30) == 0, "  to namespace 1, without FUA");
  Expect (Read (0, SIZE_4KB, Check) == EFI_SUCCESS && memcmp (Check, Buffer, SIZE_4KB) == 0, "  read back the same");

  Bytes = (2 * BLOCKS_PER_WRITE + 2) * SIZE_4KB;
  Pattern (Buffer, Bytes, 2);
  Writes = IoCommands (0x01);
  Expect (Write (1000, Bytes, Buffer) == EFI_SUCCESS && OnDisk (1, 1000, Buffer, Bytes), "2 x 16 + 2 blocks at 1000: on the disk");
  Expect (IoCommands (0x01) - Writes == 3 && mMaps == mUnmaps, "  three commands, each mapped and unmapped");
  Expect (fake_last_cmd (mFake, 1, 0x01)->cdw10 == 1000 + 2 * BLOCKS_PER_WRITE && fake_last_cmd (mFake, 1, 0x01)->cdw12 == 1, "  the last of them 2 blocks at the right block");
  Expect (Read (1000, Bytes, Check) == EFI_SUCCESS && memcmp (Check, Buffer, Bytes) == 0, "  read back the same");

  Pattern (Buffer, 2 * SIZE_4KB, 3);
  Expect (Write (Last - 1, 2 * SIZE_4KB, Buffer) == EFI_SUCCESS && OnDisk (1, Last - 1, Buffer, 2 * SIZE_4KB), "the last two blocks");
  Pattern (Buffer, SIZE_4KB, 4);
  Expect (Write (Last, SIZE_4KB, Buffer) == EFI_SUCCESS && OnDisk (1, Last, Buffer, SIZE_4KB), "the last block");

  Writes = IoCommands (0x01);
  Maps   = mMaps;
  Expect (Write (Last + 1, SIZE_4KB, Buffer) == EFI_INVALID_PARAMETER, "a block past the end: invalid parameter");
  Expect (Write (Last, 2 * SIZE_4KB, Buffer) == EFI_INVALID_PARAMETER, "two blocks across the end: invalid parameter");
  Expect (Write (MAX_UINT64, SIZE_4KB, Buffer) == EFI_INVALID_PARAMETER, "block 2^64-1: invalid parameter");
  Expect (Write (1, MAX_UINTN - SIZE_4KB + 1, Buffer) == EFI_INVALID_PARAMETER, "2^52 - 1 blocks: invalid parameter");
  Expect (Write (0, SIZE_4KB + 512, Buffer) == EFI_BAD_BUFFER_SIZE, "a length that is not whole blocks: bad buffer size");
  Expect (Write (0, SIZE_4KB, Buffer + 2) == EFI_INVALID_PARAMETER, "a buffer not aligned to 4 bytes: invalid parameter");
  Expect (Write (0, SIZE_4KB, NULL) == EFI_INVALID_PARAMETER, "no buffer: invalid parameter");
  Expect (mBlockIo->WriteBlocks (mBlockIo, 1, 0, SIZE_4KB, Buffer) == EFI_MEDIA_CHANGED, "another media ID: media changed");
  Expect (Write (0, 0, Buffer) == EFI_SUCCESS, "0 bytes: success");
  Expect (IoCommands (0x01) == Writes && mMaps == Maps, "  none of these reached the controller or mapped memory");

  Pattern (Buffer, 3 * SIZE_4KB + 4, 5);
  Expect (Write (7, 3 * SIZE_4KB, Buffer + 4) == EFI_SUCCESS && OnDisk (1, 7, Buffer + 4, 3 * SIZE_4KB), "a buffer aligned to 4 bytes but not to a page");
  Expect (Write (7, 3 * SIZE_4KB, Buffer + 4 + SIZE_4KB - 8) == EFI_SUCCESS && OnDisk (1, 7, Buffer + SIZE_4KB - 4, 3 * SIZE_4KB), "  and one that starts 4 bytes before the end of a page");
  Expect (mBounces == 0, "  the library does not bounce writes");

  mShortenMaps = TRUE;
  Writes       = IoCommands (0x01);
  Bytes        = 16 * SIZE_4KB;
  Pattern (Buffer, Bytes, 6);
  Expect (Write (1000, Bytes, Buffer) == EFI_SUCCESS && OnDisk (1, 1000, Buffer, Bytes), "DmaMap() mapping about half of each piece");
  Expect (IoCommands (0x01) - Writes > 1 && mMaps == mUnmaps, "  more commands, each of whole blocks, all unmapped");
  mShortenMaps = FALSE;

  Pattern (Buffer, 2 * SIZE_4KB, 7);
  Expect (
    mBlockIos[1]->WriteBlocks (mBlockIos[1], 0, 0, 2 * SIZE_4KB, Buffer) == EFI_SUCCESS && OnDisk (2, 0, Buffer, 2 * SIZE_4KB),
    "blocks 0 and 1 of namespace 2"
    );
  Expect (fake_last_cmd (mFake, 1, 0x01)->nsid == 2, "  a write to namespace 2");
  Pattern (Check, SIZE_4KB, 1);
  Expect (Read (0, SIZE_4KB, Buffer) == EFI_SUCCESS && memcmp (Buffer, Check, SIZE_4KB) == 0, "  block 0 of namespace 1 is as it was written");
  Expect (mBlockIos[1]->WriteBlocks (mBlockIos[1], 0, 0x2ff, 2 * SIZE_4KB, Buffer) == EFI_INVALID_PARAMETER, "  across the end of namespace 2: invalid parameter");
  CheckClean ("writes");

  //
  // The next boot, with what the disk holds kept: a reader that is not this
  // boot's driver finds what was written
  //
  Disk = malloc (sizeof (mFake->wblocks));
  memcpy (Disk, mFake->wblocks, sizeof (mFake->wblocks));
  NewWorld ();
  memcpy (mFake->wblocks, Disk, sizeof (mFake->wblocks));
  free (Disk);
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "the next boot: the controller comes up")) {
    Bytes = (2 * BLOCKS_PER_WRITE + 2) * SIZE_4KB;
    Pattern (Check, Bytes, 2);
    Pattern (Check, 16 * SIZE_4KB, 6);
    Expect (Read (1000, Bytes, Buffer) == EFI_SUCCESS && memcmp (Buffer, Check, Bytes) == 0, "  the blocks written at 1000 read back the same");
    Pattern (Check, 2 * SIZE_4KB, 7);
    Expect (
      mBlockIos[1]->ReadBlocks (mBlockIos[1], 0, 0, 2 * SIZE_4KB, Buffer) == EFI_SUCCESS && memcmp (Buffer, Check, 2 * SIZE_4KB) == 0,
      "  so do those of namespace 2"
      );
    CheckClean ("the next boot");
  }

  free (Buffer);
  free (Check);
}

//
// How large the commands are: what the controller takes, at most what the core can
// describe
//
typedef struct {
  UINT8          Mdts;         // a power of two of 4 KiB; 0: no limit
  UINT32         MaxTransfer;
  CONST CHAR8    *What;
} MDTS_CASE;

STATIC VOID
TestTransferSizes (
  VOID
  )
{
  STATIC CONST MDTS_CASE  Cases[] = {
    { 1,  SIZE_8KB,   "MDTS 8 KiB"                                                  },
    { 4,  SIZE_64KB,  "MDTS 64 KiB"                                                 },
    { 5,  SIZE_128KB, "MDTS 128 KiB, less than the Windows driver's 252 KiB"        },
    { 8,  SIZE_1MB,   "MDTS 1 MiB, the M4's"                                        },
    { 9,  SIZE_2MB,   "MDTS 2 MiB"                                                  },
    { 10, SIZE_2MB,   "MDTS 4 MiB, more than the core can describe: 2 MiB"          },
    { 0,  SIZE_2MB,   "no MDTS: 2 MiB"                                              },
  };
  UINT8   *Buffer;
  UINTN   Case;
  UINTN   Skew;
  UINTN   Bytes;
  UINTN   WriteBytes;
  UINT32  Reads;
  UINT32  Writes;
  UINT32  Blocks;

  Buffer = NewBuffer (SIZE_8MB);
  for (Case = 0; Case < ARRAY_SIZE (Cases); Case++) {
    NewWorld ();
    mFake->mdts = Cases[Case].Mdts;
    snprintf (mWhat, sizeof (mWhat), "%s: the controller comes up, with that much per command", Cases[Case].What);
    if (!Expect (
           Boot (&mM4MacBookProWithAns) == EFI_SUCCESS && mInstalls == M4_NAMESPACES &&
           ans_get_info (&mAnsDisk.Core)->max_transfer == Cases[Case].MaxTransfer,
           mWhat
           ))
    {
      continue;
    }

    Blocks = Cases[Case].MaxTransfer / SIZE_4KB;

    //
    // Exactly one command's worth, one block more, two and a half: into a buffer
    // aligned to a page, one aligned to a cache line, one aligned to 4 bytes
    //
    for (Skew = 0; Skew < 3; Skew++) {
      CONST UINTN  Start = Skew == 0 ? 0 : Skew == 1 ? SIZE_4KB - DMA_ALIGNMENT : 12;

      Bytes = Cases[Case].MaxTransfer;
      Reads = IoReads ();
      snprintf (mWhat, sizeof (mWhat), "  a read of all of it into a buffer 0x%x into a page: one command", (unsigned)Start);
      Expect (
        Read (5, Bytes, Buffer + Start) == EFI_SUCCESS && DataOk (Buffer + Start, 5, Bytes, 4096) && IoReads () - Reads == 1 &&
        fake_last_cmd (mFake, 1, 0x02)->cdw12 == Blocks - 1,
        mWhat
        );
      Reads = IoReads ();
      Expect (
        Read (6, Bytes + SIZE_4KB, Buffer + Start) == EFI_SUCCESS && DataOk (Buffer + Start, 6, Bytes + SIZE_4KB, 4096) && IoReads () - Reads == 2 &&
        fake_last_cmd (mFake, 1, 0x02)->cdw10 == 6 + Blocks && fake_last_cmd (mFake, 1, 0x02)->cdw12 == 0,
        "  one block more: two commands, the second of one block"
        );
      Reads  = IoReads ();
      Bytes += Bytes + Bytes / 2;
      Expect (Read (7, Bytes, Buffer + Start) == EFI_SUCCESS && DataOk (Buffer + Start, 7, Bytes, 4096) && IoReads () - Reads == 3, "  two and a half times as much: three commands");
    }

    Expect (mLargestMap == Cases[Case].MaxTransfer && mBounces == 6, "  no mapping is larger; only the buffer not aligned to a cache line is bounced");

    //
    // Writes, as many blocks as the fake keeps
    //
    WriteBytes = FAKE_WBLOCKS * SIZE_4KB;
    for (Skew = 0; Skew < 2; Skew++) {
      CONST UINTN  Start = Skew == 0 ? 0 : SIZE_4KB - 4;

      Pattern (Buffer, Start + WriteBytes, (UINT8)(20 + Skew));
      Writes = IoCommands (0x01);
      snprintf (mWhat, sizeof (mWhat), "  a write of 160 blocks from a buffer 0x%x into a page, in commands that large", (unsigned)Start);
      Expect (
        Write (3000, WriteBytes, Buffer + Start) == EFI_SUCCESS && OnDisk (1, 3000, Buffer + Start, WriteBytes) &&
        IoCommands (0x01) - Writes == (FAKE_WBLOCKS + Blocks - 1) / Blocks,
        mWhat
        );
    }

    CheckClean (Cases[Case].What);
  }

  free (Buffer);
}

STATIC VOID
TestWriteErrors (
  VOID
  )
{
  UINT8   *Buffer;
  UINT64  Before;
  UINTN   Maps;

  Buffer = NewBuffer (SIZE_64KB);
  Pattern (Buffer, SIZE_64KB, 8);

  NewWorld ();
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "write errors: the controller comes up")) {
    mFake->nsze = 10;     // the controller answers LBA Out of Range
    Expect (Write (100, SIZE_4KB, Buffer) == EFI_DEVICE_ERROR, "a write the controller fails: device error");
    Expect (mMaps == 1 && mUnmaps == 1, "  its buffer is unmapped");
    Expect (Logged ("AnsBlockIoDxe: write failed, NVMe status 0x80"), "  the log has the NVMe status");
    mFake->nsze = mBlockIo->Media->LastBlock + 1;
    Expect (Write (100, SIZE_4KB, Buffer) == EFI_SUCCESS && OnDisk (1, 100, Buffer, SIZE_4KB), "  the next write works");
    CheckClean ("failed write");
  }

  NewWorld ();
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "a write that never completes: the controller comes up")) {
    mFake->hang_io = true;
    Before         = mDelayed;
    Expect (Write (5, 2 * SIZE_4KB, Buffer) == EFI_DEVICE_ERROR, "a write that never completes: device error");
    Expect (
      mDelayed - Before >= ANS_DISK_TIMEOUT_US && Logged ("AnsBlockIoDxe: write not done in 5000000 us, bringing the controller down"),
      "  after 5 s"
      );
    Expect (DownNormally (), "  the controller is brought down the normal way and can be started again");
    Expect (mUnmaps == 1, "  then the buffer is unmapped");
    Maps = mMaps;
    Expect (Write (5, SIZE_4KB, Buffer) == EFI_DEVICE_ERROR && mMaps == Maps, "  later writes fail at once, nothing mapped");
    CheckClean ("write that never completes");
  }

  free (Buffer);
}

STATIC VOID
TestFlushes (
  VOID
  )
{
  UINT32  Flushes;

  NewWorld ();
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "flushes: the controller comes up")) {
    Flushes = mFake->flushes;
    Expect (mBlockIo->FlushBlocks (mBlockIo) == EFI_SUCCESS && mFake->flushes == Flushes + 1, "a flush reaches the controller");
    Expect (fake_last_cmd (mFake, 1, 0x00)->nsid == 1 && mTplAtAccess == TPL_NOTIFY && mTpl == TPL_APPLICATION, "  for namespace 1, at TPL_NOTIFY, and the TPL is back");
    Expect (mBlockIos[2]->FlushBlocks (mBlockIos[2]) == EFI_SUCCESS && fake_last_cmd (mFake, 1, 0x00)->nsid == 3, "a flush of namespace 3 is for namespace 3");

    mFake->ns_blocks[2] = 0;    // the controller answers Invalid Namespace
    Expect (mBlockIos[1]->FlushBlocks (mBlockIos[1]) == EFI_DEVICE_ERROR, "a flush the controller fails: device error");
    Expect (Logged ("AnsBlockIoDxe: flush failed, NVMe status 0xb"), "  the log has the NVMe status");
    mFake->ns_blocks[2] = 0x300;
    Expect (mBlockIos[1]->FlushBlocks (mBlockIos[1]) == EFI_SUCCESS, "  the next one works");
    CheckClean ("flushes");

    mFake->hang_io = true;
    Expect (mBlockIo->FlushBlocks (mBlockIo) == EFI_DEVICE_ERROR, "a flush that never completes: device error");
    Expect (Logged ("AnsBlockIoDxe: flush not done in 5000000 us, bringing the controller down"), "  after 5 s");
    Expect (DownNormally (), "  the controller is brought down the normal way and can be started again");
    CheckClean ("flush that never completes");
  }

  NewWorld ();
  mFake->vwc = 0;
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "no volatile write cache: the controller comes up")) {
    Expect (MediaOk (mBlockIos[0], mFake->nsze, FALSE) && MediaOk (mBlockIos[1], 0x300, FALSE), "  the media say no write caching");
    Flushes = mFake->flushes;
    Expect (mBlockIo->FlushBlocks (mBlockIo) == EFI_SUCCESS && mFake->flushes == Flushes + 1, "  a flush still reaches the controller, which takes it");
    CheckClean ("no volatile write cache");
  }
}

//
// How many namespaces were flushed from 1 on, in order
//
STATIC UINT32
FlushedInOrder (
  VOID
  )
{
  CONST struct fake_cmd_record  *Cmd;
  UINT32                        Index;
  UINT32                        Found;

  Found = 0;
  for (Index = 0; Index < mFake->ncmds; Index++) {
    Cmd = &mFake->cmds[Index];
    if ((Cmd->queue == 1) && (Cmd->opcode == 0x00) && (Cmd->nsid == Found + 1)) {
      Found++;
    }
  }

  return Found;
}

STATIC VOID
TestExitBootServices (
  VOID
  )
{
  UINT8   *Buffer;
  UINTN   Maps;
  UINT32  Flushes;

  NewWorld ();
  if (!Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "ExitBootServices: the controller comes up")) {
    return;
  }

  Buffer = NewBuffer (SIZE_64KB);
  Expect (Read (0, SIZE_64KB, Buffer) == EFI_SUCCESS, "  a read before it");
  Pattern (Buffer, SIZE_4KB, 9);
  Expect (Write (5, SIZE_4KB, Buffer) == EFI_SUCCESS, "  a write before it");

  Flushes = mFake->flushes;
  ExitBootServices ();
  Expect (ans_get_state (&mAnsDisk.Core) == ANS_OFF && mFake->cp == CP_OFF && mFake->shutdown_done, "ExitBootServices: the controller is brought down cleanly");

  Expect (mFake->flushes - Flushes == M4_NAMESPACES && FlushedInOrder () == M4_NAMESPACES, "  each of the three namespaces flushed first, in order");
  Expect (mCallsInExit == 0, "  nothing allocated, freed, mapped or unmapped inside it");
  Expect (fake_live_env_blocks (mFake) > 0, "  the device memory is left to the operating system");
  Expect (
    mDelayed > 0 && Logged ("AnsBlockIoDxe: ExitBootServices, flushing the disk and bringing the disk controller down"),
    "  it waited on the timer, and says what it does"
    );
  Expect (OnDisk (1, 5, Buffer, SIZE_4KB), "  what was written is on the disk");

  Maps = mMaps;
  Expect (Read (0, SIZE_4KB, Buffer) == EFI_DEVICE_ERROR && mMaps == Maps, "a read after it fails, nothing mapped");
  Expect (Write (0, SIZE_4KB, Buffer) == EFI_DEVICE_ERROR && mMaps == Maps, "so does a write");

  // Another driver's notification for ExitBootServices may still reset the machine
  Flushes   = mFake->flushes;
  mLogLines = 0;
  ResetSystem (TPL_NOTIFY);
  Expect (mFake->flushes == Flushes && mLogLines == 0 && mCallsInExit == 0, "ResetSystem() after it does nothing");
  CheckClean ("ExitBootServices");
  free (Buffer);
}

//
// The controller was brought down the normal way, as in DownNormally(), but its
// device memory was not given back: allocations are over
//
STATIC BOOLEAN
DownForReset (
  VOID
  )
{
  return ans_get_state (&mAnsDisk.Core) == ANS_OFF && mFake->cp == CP_OFF && !mFake->wedged && mFake->shutdown_done &&
         fake_live_env_blocks (mFake) > 0 && mCallsInExit == 0;
}

STATIC VOID
TestReset (
  VOID
  )
{
  STATIC CONST EFI_TPL  Tpls[] = { TPL_APPLICATION, TPL_CALLBACK, TPL_NOTIFY, TPL_HIGH_LEVEL };
  UINT8                 *Buffer;
  UINTN                 Maps;
  UINT32                Flushes;
  UINTN                 Index;
  UINT64                Before;

  Buffer = NewBuffer (SIZE_64KB);
  for (Index = 0; Index < ARRAY_SIZE (Tpls); Index++) {
    NewWorld ();
    snprintf (mWhat, sizeof (mWhat), "ResetSystem() at TPL %u: the controller comes up", (unsigned)Tpls[Index]);
    if (!Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, mWhat)) {
      continue;
    }

    Pattern (Buffer, SIZE_4KB, 9);
    Expect (Write (5, SIZE_4KB, Buffer) == EFI_SUCCESS, "  a write before it");
    Flushes = mFake->flushes;
    ResetSystem (Tpls[Index]);
    Expect (DownForReset (), "  the controller is brought down the normal way, nothing allocated, freed, mapped or unmapped");
    Expect (mFake->flushes - Flushes == M4_NAMESPACES && FlushedInOrder () == M4_NAMESPACES, "  each of the three namespaces flushed first, in order");
    Expect (mTplAtAccess == TPL_HIGH_LEVEL && mTpl == TPL_APPLICATION, "  with nothing else running");
    Expect (Logged ("AnsBlockIoDxe: ResetSystem, flushing the disk and bringing the disk controller down"), "  it says what it does");
    Expect (OnDisk (1, 5, Buffer, SIZE_4KB), "  what was written is on the disk");

    // Should the reset not happen: the disk stays off
    Maps = mMaps;
    Expect (Read (0, SIZE_4KB, Buffer + SIZE_4KB) == EFI_DEVICE_ERROR && Write (0, SIZE_4KB, Buffer) == EFI_DEVICE_ERROR && mMaps == Maps, "  reads and writes after it fail, nothing mapped");
    Expect (mBlockIo->FlushBlocks (mBlockIo) == EFI_DEVICE_ERROR && mBlockIo->Reset (mBlockIo, FALSE) == EFI_DEVICE_ERROR, "  so do flushes and Reset()");
    Flushes   = mFake->flushes;
    mLogLines = 0;
    ResetSystem (Tpls[Index]);
    ExitBootServices ();
    Expect (mFake->flushes == Flushes && mLogLines == 0 && DownForReset (), "  another ResetSystem() and ExitBootServices do nothing");
    CheckClean ("ResetSystem()");
  }

  // The watchdog fires while a reset is under way
  NewWorld ();
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "a reset inside a reset: the controller comes up")) {
    mResetEventAt = 10;
    ResetSystem (TPL_APPLICATION);
    Expect (mResetsRun == 2 && !mResetPending, "a reset that comes inside a reset runs after it");
    Expect (DownForReset () && FlushedInOrder () == M4_NAMESPACES && mFake->flushes == M4_NAMESPACES, "  the namespaces are flushed once, the controller brought down");
    CheckClean ("reset inside a reset");
  }

  NewWorld ();
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "a reset with a controller that does not answer: it comes up")) {
    mFake->hang_io = true;
    Before         = mDelayed;
    ResetSystem (TPL_NOTIFY);
    Expect (
      mDelayed - Before >= ANS_DISK_TIMEOUT_US && mDelayed - Before < 2 * ANS_DISK_TIMEOUT_US && Logged ("AnsBlockIoDxe: flush not done in 5000000 us, bringing the controller down"),
      "a reset with a controller that does not answer: 5 s for the first flush, none for the others"
      );
    Expect (DownForReset (), "  the controller is brought down the normal way");
    CheckClean ("reset, controller that does not answer");
  }

  NewWorld ();
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "a reset with a coprocessor that crashes: the controller comes up")) {
    mFake->crash_now = true;
    mFake->hang_io   = true;
    Before           = mDelayed;
    ResetSystem (TPL_APPLICATION);
    Expect (mDelayed - Before < ANS_DISK_TIMEOUT_US && ans_get_state (&mAnsDisk.Core) == ANS_CRASHED && mCallsInExit == 0, "a reset with a coprocessor that crashes: not held up");
    Expect (mBlockIo->Reset (mBlockIo, FALSE) == EFI_DEVICE_ERROR, "  Reset() fails");
    CheckClean ("reset, coprocessor that crashes");
  }

  NewWorld ();
  if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "a reset after the controller was brought down: it comes up")) {
    mFake->hang_reads = true;
    Expect (Read (5, SIZE_4KB, Buffer) == EFI_DEVICE_ERROR, "a read that never completes");
    Before = mDelayed;
    Maps   = mFrees;
    ResetSystem (TPL_APPLICATION);
    Expect (mDelayed == Before && mFrees == Maps && DownNormally (), "  ResetSystem() after it changes nothing");
    CheckClean ("reset, controller down");
  }

  free (Buffer);
}

//
// A request of these, and whether it did what it was asked
//
typedef enum {
  ResetInRead,
  ResetInWrite,
  ResetInFlush,
  ResetInRequests
} RESET_IN;

STATIC CONST CHAR8 *CONST  mResetInNames[ResetInRequests] = { "read", "write", "flush" };

STATIC BOOLEAN
RequestForReset (
  IN RESET_IN  Request,
  IN UINT8     *Buffer
  )
{
  switch (Request) {
    case ResetInRead:
      return Read (12, 2 * SIZE_64KB, Buffer) == EFI_SUCCESS && DataOk (Buffer, 12, 2 * SIZE_64KB, 4096);
    case ResetInWrite:
      Pattern (Buffer, 2 * SIZE_64KB, 3);
      return Write (12, 2 * SIZE_64KB, Buffer) == EFI_SUCCESS && OnDisk (1, 12, Buffer, 2 * SIZE_64KB);
    case ResetInFlush:
      return mBlockIo->FlushBlocks (mBlockIo) == EFI_SUCCESS;
    case ResetInRequests:
      break;
  }

  return FALSE;
}

//
// A reset from an event, at every register access and wait of a request in turn. The
// request finishes as if nothing were, then the disk is flushed and shut down.
//
STATIC VOID
TestResetInRequests (
  VOID
  )
{
  UINT8     *Buffer;
  RESET_IN  Request;
  UINTN     At;
  UINTN     Bad;
  BOOLEAN   Came;

  Buffer = NewBuffer (2 * SIZE_64KB);
  for (Request = 0; Request < ResetInRequests; Request++) {
    Bad  = 0;
    Came = TRUE;
    for (At = 1; Came && (At < 1000); At++) {
      NewWorld ();
      mFake->mdts = WRITE_TEST_MDTS;    // two commands
      if (Boot (&mM4MacBookProWithAns) != EFI_SUCCESS) {
        Bad++;
        continue;
      }

      mResetEventAt = At;
      if (!RequestForReset (Request, Buffer)) {
        Bad++;
      }

      Came          = mResetEventAt == 0;
      mResetEventAt = 0;
      if (!Came) {
        break;
      }

      if ((mResetsRun != 1) || mResetPending || !DownForReset () || (mMaps != mUnmaps) || (mAssertions != 0) || (mFake->violations != 0) || (mUnmapInFlight != 0) ||
          Logged ("in the middle of a request"))
      {
        Bad++;
      }
    }

    snprintf (mWhat, sizeof (mWhat), "a reset from an event at each of %u points of a %s: the %s finishes, then the disk is shut down", (unsigned)(At - 1), mResetInNames[Request], mResetInNames[Request]);
    Expect (Bad == 0 && !Came && (At > 3), mWhat);

    //
    // From above TPL_NOTIFY, where nothing in this firmware resets the machine: the
    // core is left alone
    //
    NewWorld ();
    mFake->mdts = WRITE_TEST_MDTS;
    if (Expect (Boot (&mM4MacBookProWithAns) == EFI_SUCCESS, "a reset from above TPL_NOTIFY: the controller comes up")) {
      mResetEventAt = 2;
      mResetNow     = TRUE;
      snprintf (mWhat, sizeof (mWhat), "a reset from above TPL_NOTIFY in a %s: the %s finishes, the controller stays up", mResetInNames[Request], mResetInNames[Request]);
      Expect (RequestForReset (Request, Buffer) && (mResetsRun == 1) && (ans_get_state (&mAnsDisk.Core) == ANS_READY), mWhat);
      Expect (Logged ("AnsBlockIoDxe: ResetSystem in the middle of a request, the disk is not flushed"), "  and says so");
      CheckClean ("reset from above TPL_NOTIFY");
    }
  }

  free (Buffer);
}

int
main (
  int   argc,
  char  **argv
  )
{
  mVerbose = (argc > 1) && (strcmp (argv[1], "-v") == 0);

  TestEnvRegisters ();
  TestEnvMemory ();
  TestEnvLog ();
  TestNoController ();
  TestStart ();
  TestNamespaces ();
  TestStartFails ();
  TestPublishFails ();
  TestReads ();
  TestReadsSmallBlocks ();
  TestReadErrors ();
  TestWrites ();
  TestTransferSizes ();
  TestWriteErrors ();
  TestFlushes ();
  TestExitBootServices ();
  TestReset ();
  TestResetInRequests ();
  return Verdict ();
}
