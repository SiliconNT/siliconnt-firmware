/** @file
  Host-based unit tests of the variable store the firmware starts with: which
  variables of the variable file get into it, and what it looks like.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include "../../Library/VariableStoreLib/FillVariableStore.h"

#include <Guid/VariableFormat.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/UnitTestLib.h>

#include "../../Drivers/AnsBlockIoDxe/siliconnt-drivers/uefivar/core/uefivar.h"

#define STORE_SIZE     0x400
#define IN_TRANSITION  (VAR_IN_DELETED_TRANSITION & VAR_ADDED)

typedef struct {
  BOOLEAN         Kept;
  UINT8           State;
  EFI_GUID        Guid;
  CONST CHAR16    *Name;
  CONST CHAR8     *Data;
} TEST_VARIABLE;

STATIC CONST TEST_VARIABLE  mVariables[] = {
  { FALSE, VAR_ADDED & VAR_DELETED, { 1 },                L"Deleted",           "1"                },
  { FALSE, IN_TRANSITION,           { 1 },                L"Replaced",          "old"              },
  { TRUE,  IN_TRANSITION,           { 1 },                L"Interrupted",       "old"              },
  { FALSE, VAR_ADDED,               { 1 },                L"CopiedTwice",       "old"              },
  { FALSE, VAR_ADDED,               UEFIVAR_HANDOFF_GUID, UEFIVAR_HANDOFF_NAME, "0123456789abcdef" },
  { TRUE,  VAR_ADDED,               { 1 },                UEFIVAR_HANDOFF_NAME, "12345"            },
  { TRUE,  VAR_ADDED,               { 1 },                L"Replaced",          "new"              },
  { TRUE,  VAR_ADDED,               { 1 },                L"CopiedTwice",       "new"              },
  { TRUE,  VAR_ADDED,               { 2 },                L"Replaced",          "other"            },
  { FALSE, VAR_HEADER_VALID_ONLY,   { 1 },                L"Interrupted",       "new"              },
};

STATIC UINT8  mBody[2 * STORE_SIZE];
STATIC UINT8  mStore[STORE_SIZE];
STATIC UINT8  mExpected[STORE_SIZE];

// A store of Size bytes with Count variables, or those to be kept of them. Returns where they end
STATIC
UINT32
Build (
  UINT8    *Store,
  UINT32   Size,
  UINTN    Count,
  BOOLEAN  KeptOnly
  )
{
  VARIABLE_STORE_HEADER          Header = { EFI_AUTHENTICATED_VARIABLE_GUID, Size, VARIABLE_STORE_FORMATTED, VARIABLE_STORE_HEALTHY, 0, 0 };
  AUTHENTICATED_VARIABLE_HEADER  *Variable;
  UINT32                         End = sizeof (Header);
  CONST TEST_VARIABLE            *Test;

  SetMem (Store, Size, 0xff);
  CopyMem (Store, &Header, sizeof (Header));
  for (Test = mVariables; Test < mVariables + Count; Test++) {
    if (KeptOnly && !Test->Kept) {
      continue;
    }

    Variable             = (AUTHENTICATED_VARIABLE_HEADER *)(Store + End);
    Variable->StartId    = VARIABLE_DATA;
    Variable->State      = KeptOnly ? VAR_ADDED : Test->State;
    Variable->NameSize   = (UINT32)StrSize (Test->Name);
    Variable->DataSize   = (UINT32)AsciiStrLen (Test->Data);
    Variable->VendorGuid = Test->Guid;
    CopyMem (Variable + 1, Test->Name, Variable->NameSize);
    CopyMem ((UINT8 *)(Variable + 1) + Variable->NameSize, Test->Data, Variable->DataSize);
    End = (UINT32)HEADER_ALIGN (End + sizeof (*Variable) + Variable->NameSize + Variable->DataSize);
  }

  return End;
}

STATIC
UNIT_TEST_STATUS
EFIAPI
FillStore (
  IN UNIT_TEST_CONTEXT  Context
  )
{
  UINT32  End;

  // Without a file
  Build (mExpected, STORE_SIZE, 0, TRUE);
  UT_ASSERT_EQUAL (FillVariableStore (mStore, STORE_SIZE, NULL, 0), 0);
  UT_ASSERT_MEM_EQUAL (mStore, mExpected, STORE_SIZE);

  // From a store of another size
  End = Build (mBody, sizeof (mBody), ARRAY_SIZE (mVariables), FALSE);
  Build (mExpected, STORE_SIZE, ARRAY_SIZE (mVariables), TRUE);
  UT_ASSERT_EQUAL (FillVariableStore (mStore, STORE_SIZE, mBody, End), 5);
  UT_ASSERT_MEM_EQUAL (mStore, mExpected, STORE_SIZE);
  return UNIT_TEST_PASSED;
}

int
main (
  int   argc,
  char  *argv[]
  )
{
  UNIT_TEST_FRAMEWORK_HANDLE  Framework;
  UNIT_TEST_SUITE_HANDLE      Suite;
  EFI_STATUS                  Status;

  InitUnitTestFramework (&Framework, "Variable Store Host Unit Tests", gEfiCallerBaseName, "1.0");
  CreateUnitTestSuite (&Suite, Framework, "Variable store", "VariableStore", NULL, NULL);
  AddTestCase (Suite, "Empty without a file; otherwise the current variables of the file", "FillStore", FillStore, NULL, NULL, NULL);
  Status = RunAllTestSuites (Framework);
  FreeUnitTestFramework (Framework);
  return EFI_ERROR (Status) ? 1 : 0;
}
