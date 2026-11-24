/** @file
  Whether the DSDT describes the internal disk controller, and with what: from the
  device tree (AppleGetAns(), AppleGetAnsSartVersion(), AppleGetAnsPmgr(),
  AppleGetAnsDevice()) and the table of interrupt numbers m1n1 hands over
  (AppleGetAicToGic(), AppleFindGicInterrupt()).

  The node describes the whole device, as those of CoprocessorNode.h do: all register
  ranges and all interrupt lines of /arm-io/ans and /arm-io/sart-ans. The driver of
  the controller takes the first four ranges and the first two lines by position, so
  these come first and keep their meaning; the rest follows in the order of the tree.
  "memory-names" and "interrupt-names" in _DSD name everything, in the order of _CRS.

  _DSD also holds every property of the two nodes and of iop-ans-nub that describes
  hardware (DeviceProperties.h), after the four the driver goes by. Two of these four,
  "nvme-secure-bar" and "sart-version", are properties of the tree under keys of their
  own; they are not there a second time as "ans/nvme-secure-bar" and
  "sart-ans/sart-version".

  Every byte is listed once: of a range that overlaps ranges that come before it only
  what they do not hold is listed, under the same name. An entry of "reg" of size 0
  and a range the power manager has registers in are left out. So is a property whose
  value does not fit; it does not prevent the node.

  The node is made only when all of it can be described. Without the device, without
  the version of its SART, without its register in the power manager, with a "reg" or
  "interrupts" that cannot be used, without a usable table, or with a line the table
  does not hold, there is no node and the DSDT is the one without it; the outcome
  says which.

  What the node holds and why: SiliconNT docs/findings/0062, 0086 and 0095.

  Nothing here calls a firmware service: AcpiPlatformDxe.c prints the outcome, and
  Test/AcpiTablesHostTest compiles this code for the host.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef ANS_NODE_H_
#define ANS_NODE_H_

#include "AcpiTableBuilder.h"
#include "DeviceProperties.h"

//
// The positions the driver goes by
//
#define ANS_RANGE_NVME         0
#define ANS_RANGE_COPROCESSOR  1
#define ANS_RANGE_SART         2
#define ANS_RANGE_PMGR         3    // the controller's register in the power manager
#define ANS_RANGE_FIRST_OTHER  4

#define ANS_LINE_NVME         0
#define ANS_LINE_MAILBOX      1     // "a message has come in"
#define ANS_LINE_FIRST_OTHER  2

// Twice as many as the tree may have: a range that overlaps others may give several
#define ANS_MAX_RANGES  (ANS_RANGE_FIRST_OTHER + 2 * APPLE_DEVICE_MAX_RANGES)

/**
  The internal disk controller as the DSDT describes it: its register ranges and GIC
  interrupt numbers (GSIVs), in the order of _CRS. Gsiv[N] is of Lines[N]. Its _DSD
  holds the names of both, "nvme-secure-bar" when SecureBar is set, then
  "sart-version" with SartVersion, then the properties of the tree.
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
  AnsNodeNoRoom,            // more ranges than ANS_MAX_RANGES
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
