/** @file
  Whether the DSDT describes the internal disk controller, and with what: from the
  device tree (AppleGetAns(), AppleGetAnsSartVersion(), AppleGetAnsPmgr(),
  AppleGetAnsDevice()) and the table of interrupt numbers m1n1 hands over
  (AppleGetAicToGic(), AppleFindGicInterrupt()).

  The node describes the whole device, as those of CoprocessorNode.h do: the
  register ranges of /arm-io/ans and /arm-io/sart-ans in the order of the tree, then
  the controller's register in the power manager, "ans-pmgr"; the interrupt lines
  of /arm-io/ans in the order of the tree. An entry of "reg" of size 0 and a range
  the power manager has registers in are left out. "memory-names" and
  "interrupt-names" in _DSD name everything, in the order of _CRS, "node-entry";
  a driver looks for a name.

  The NVMe registers are a window the tree has no entry for: it starts where
  AppleGetAns() says and is as long. It takes the place of the entry it starts at,
  under the name "ans-nvme". Every byte is listed once: of a range that overlaps
  ranges before it only what they do not hold is listed, under the same name.

  _DSD also holds "nvme-secure-bar" (1, only when the tree has it), "sart-version"
  and the properties of the two nodes and of the nodes below them
  (DeviceProperties.h), but for the tree's own "nvme-secure-bar" and
  "sart-version".

  The node is made only when all of it can be described. Without the device, without
  the version of its SART, without its register in the power manager, with a "reg" or
  "interrupts" that cannot be used, without a usable table, or with a line the table
  does not hold, there is no node and the DSDT is the one without it; the outcome
  says which.

  What the node holds and why: SiliconNT docs/findings/0062, 0086, 0095 and 0138.

  Nothing here calls a firmware service: AcpiPlatformDxe.c prints the outcome, and
  Test/AcpiTablesHostTest compiles this code for the host.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef ANS_NODE_H_
#define ANS_NODE_H_

#include "AcpiTableBuilder.h"
#include "DeviceProperties.h"

//
// The ranges of the tree, the window and the register in the power manager, and the
// pieces overlapping ranges may be cut into
//
#define ANS_MAX_RANGES  (2 * APPLE_DEVICE_MAX_RANGES + 2)

/**
  The internal disk controller as the DSDT describes it: its register ranges and GIC
  interrupt numbers (GSIVs), in the order of _CRS. Gsiv[N] is of Lines[N].
**/
typedef struct {
  APPLE_DEVICE_RANGE    Ranges[ANS_MAX_RANGES];
  UINTN                 RangeCount;
  APPLE_DEVICE_LINE     Lines[APPLE_DEVICE_MAX_LINES];
  UINT32                Gsiv[APPLE_DEVICE_MAX_LINES];
  UINTN                 LineCount;
  BOOLEAN               SecureBar;
  UINT32                SartVersion;
} DSDT_ANS;

//
// The hardware ID of the disk controller. SLNT is SiliconNT's own prefix and is
// not registered with the UEFI Forum; SiliconNT docs/findings/0062.
//
#define DSDT_ANS_HID  "SLNT0001"

typedef enum {
  AnsNodeMade,              // Node is the node
  AnsNodeNoDevice,          // AppleGetAns() failed with Status
  AnsNodeNoSartVersion,     // AppleGetAnsSartVersion() failed with Status
  AnsNodeNoPmgr,            // AppleGetAnsPmgr() failed with Status
  AnsNodeNotWhole,          // AppleGetAnsDevice() failed with Status; Whole says at what
  AnsNodeNoTable,           // AppleGetAicToGic() failed with Status
  AnsNodeLineMissing        // the table does not hold MissingLine
} ANS_NODE_OUTCOME;

typedef struct {
  ANS_NODE_OUTCOME     Outcome;
  RETURN_STATUS        Status;      // of the step that failed
  APPLE_ANS            Device;      // what the driver must be told: all 0 with AnsNodeNoDevice
  APPLE_DEVICE         Whole;       // all the tree says, with what the node leaves out
  APPLE_DEVICE_LINE    MissingLine;
  DSDT_ANS             Node;        // all 0 unless AnsNodeMade
} ANS_NODE;

VOID
FindAnsNode (
  IN  CONST APPLE_BOOT_INFO  *Info,
  OUT ANS_NODE               *Ans
  );

//
// The node as the DSDT takes it. Dsdt points into the rest, into the DSDT_ANS and into
// the tree, so the structure must not be copied.
//
typedef struct {
  APPLE_MMIO_RANGE     Memory[ANS_MAX_RANGES];
  DEVICE_PROPERTIES    Properties;
  DSDT_DEVICE          Dsdt;        // ANS0
} ANS_DEVICE;

//
// Tree: where the properties come from
//
VOID
DescribeAns (
  IN  dt_node_t       *Tree,
  IN  CONST DSDT_ANS  *Ans,
  OUT ANS_DEVICE      *Device
  );

#endif // ANS_NODE_H_
