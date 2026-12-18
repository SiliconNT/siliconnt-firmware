/** @file
  Whether the DSDT describes MTP, the coprocessor of the keyboard and the trackpad,
  and SMC, the system management controller, and with what: from the device tree
  (AppleGetMtp(), AppleGetSmc(), DeviceProperties.h) and the table of interrupt
  numbers m1n1 hands over (AppleGetAicToGic(), AppleFindGicInterrupt()).

  A node describes the whole device, not what some driver uses of it: all register
  ranges, the SRAM and all interrupt lines that belong to it alone, and the
  properties of its nodes and of the nodes below them (DeviceProperties.h).
  "memory-names" and "interrupt-names"
  in its _DSD name what is in _CRS, in the same order: a driver looks for a name,
  not for a position. The _DSD of MTP also holds "reg" of the node its
  "iommu-parent" names, the stream of the DART MTP uses (SiliconNT
  docs/design/firmware.md); without that node it does not. What is in and what is not, and why: SiliconNT
  docs/findings/0095.

  The node of MTP also lists, as its last memory resource, "mtp-buffers": memory
  the firmware reserved for MTP's driver, for the DART page tables and MTP's
  buffers (SiliconNT docs/design/firmware.md). Since the firmware reserves it only
  for a node that is made, FindMtpNode() only says whether there is one, and
  DescribeMtpNode() fills it in with that memory.

  The node is made only when every register range and every line can be described.
  Otherwise there is no node, the outcome says why, and the rest of the DSDT is as
  without it; one of the two nodes is made without the other.

  MTP's driver writes the trackpad's reset pin through SMC's driver, which must have
  started first. When both nodes are made, the node of MTP says so with _DEP
  (MtpStartsAfterSmc()): Windows then starts SMC0 before it does anything with MTP0,
  whatever the start types of the drivers, and never starts MTP0 when SMC0 does not
  start (SiliconNT docs/findings/0249). Without the node of SMC there is no _DEP:
  a name in _DEP that is not a device stops Windows. A range the power
  manager shares, an entry of "reg" of size 0 and an SRAM that cannot be found are
  left out of the node and do not prevent it.

  Nothing here calls a firmware service: AcpiPlatformDxe.c prints the outcome, and
  Test/AcpiTablesHostTest compiles this code for the host.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef COPROCESSOR_NODE_H_
#define COPROCESSOR_NODE_H_

#include "AcpiTableBuilder.h"
#include "DeviceProperties.h"

//
// The hardware IDs. SLNT is SiliconNT's own prefix and is not registered with the
// UEFI Forum; SiliconNT docs/findings/0062.
//
#define DSDT_MTP_HID  "SLNT0002"
#define DSDT_SMC_HID  "SLNT0003"

typedef enum {
  CoprocessorNodeMade,          // Dsdt is the node
  CoprocessorNodeNoDevice,      // AppleGetMtp() or AppleGetSmc() failed with Status; Device says at what
  CoprocessorNodeNoTable,       // AppleGetAicToGic() failed with Status
  CoprocessorNodeLineMissing    // the table does not hold Device.Lines[MissingLine]
} COPROCESSOR_NODE_OUTCOME;

//
// Dsdt points into the rest and into the tree, so the structure must not be copied
//
typedef struct {
  COPROCESSOR_NODE_OUTCOME    Outcome;
  RETURN_STATUS               Status;       // of the step that failed
  APPLE_DEVICE                Device;       // what the tree says
  UINTN                       MissingLine;
  APPLE_MMIO_RANGE            Memory[APPLE_DEVICE_MAX_RANGES + 1];  // and "mtp-buffers"
  UINT32                      Gsiv[APPLE_DEVICE_MAX_LINES];   // of Device.Lines
  DEVICE_PROPERTIES           Properties;
  DSDT_DEVICE                 Dsdt;         // all 0 until the node is filled in
} COPROCESSOR_NODE;

// MTP0, SLNT0002: whether there is a node. When there is, DescribeMtpNode() fills it in.
VOID
FindMtpNode (
  IN  CONST APPLE_BOOT_INFO  *Info,
  OUT COPROCESSOR_NODE       *Node
  );

//
// The node FindMtpNode() made, with Buffers, the memory reserved for MTP's driver,
// as "mtp-buffers"
//
VOID
DescribeMtpNode (
  IN     CONST APPLE_BOOT_INFO   *Info,
  IN     CONST APPLE_MMIO_RANGE  *Buffers,
  IN OUT COPROCESSOR_NODE        *Node
  );

// SMC0, SLNT0003
VOID
FindSmcNode (
  IN  CONST APPLE_BOOT_INFO  *Info,
  OUT COPROCESSOR_NODE       *Node
  );

// When both nodes are made: MTP0 gets _DEP naming SMC0
VOID
MtpStartsAfterSmc (
  IN OUT COPROCESSOR_NODE        *Mtp,
  IN     CONST COPROCESSOR_NODE  *Smc
  );

#endif // COPROCESSOR_NODE_H_
