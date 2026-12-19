/** @file
  BootLogoLib for the boot manager. The logo is the one iBoot drew: m1n1 copies it
  from the screen and the loader hands the copy over (AppleDTLib.h,
  AppleGetBootLogo). It goes back on the screen where it was, and
  BootGraphicsResourceTableDxe gets it for the BGRT, from which Windows draws it in
  the same place (SiliconNT docs/design/display.md).

  While the logo is on the screen nothing else is drawn: the boot manager still
  waits for a key, without a progress bar. Without a logo every function says so,
  and PlatformBootManagerLib prints text instead.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Protocol/BootLogo2.h>
#include <Protocol/GraphicsOutput.h>

#include <Library/AppleDTLib.h>
#include <Library/BootLogoLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>

STATIC BOOLEAN  mLogoShown = FALSE;

/**
  Draw the logo the loader handed over where it was on the screen.

  @retval EFI_SUCCESS      The logo is on the screen.
  @retval EFI_UNSUPPORTED  There is no logo, or no graphics console.
  @retval other            The logo cannot be drawn: it does not fit on the screen.
**/
EFI_STATUS
EFIAPI
BootLogoEnableLogo (
  VOID
  )
{
  EFI_STATUS                    Status;
  APPLE_BOOT_LOGO               Logo;
  EFI_GRAPHICS_OUTPUT_PROTOCOL  *GraphicsOutput;
  EDKII_BOOT_LOGO2_PROTOCOL     *BootLogo2;

  Status = AppleGetBootLogo (AppleGetBootInfo (), &Logo);
  if (Status == RETURN_NOT_FOUND) {
    return EFI_UNSUPPORTED;
  }

  if (RETURN_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "BootLogoLib: the logo at 0x%llx, size 0x%llx, version %u, %u x %u pixels, is not used: %r\n",
      Logo.Base,
      Logo.Size,
      Logo.Header.Version,
      Logo.Header.Width,
      Logo.Header.Height,
      Status
      ));
    return EFI_UNSUPPORTED;
  }

  Status = gBS->HandleProtocol (gST->ConsoleOutHandle, &gEfiGraphicsOutputProtocolGuid, (VOID **)&GraphicsOutput);
  if (EFI_ERROR (Status)) {
    return EFI_UNSUPPORTED;
  }

  gST->ConOut->EnableCursor (gST->ConOut, FALSE);

  Status = GraphicsOutput->Blt (
                             GraphicsOutput,
                             (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)Logo.Pixels,
                             EfiBltBufferToVideo,
                             0,
                             0,
                             Logo.Header.X,
                             Logo.Header.Y,
                             Logo.Header.Width,
                             Logo.Header.Height,
                             0
                             );
  if (EFI_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "BootLogoLib: the logo, %u x %u at %u, %u, is not drawn: %r\n",
      Logo.Header.Width,
      Logo.Header.Height,
      Logo.Header.X,
      Logo.Header.Y,
      Status
      ));
    return Status;
  }

  mLogoShown = TRUE;

  //
  // For the BGRT. Without it the logo is on the screen all the same, until
  // Windows draws its own.
  //
  Status = gBS->LocateProtocol (&gEdkiiBootLogo2ProtocolGuid, NULL, (VOID **)&BootLogo2);
  if (!EFI_ERROR (Status)) {
    Status = BootLogo2->SetBootLogo (
                          BootLogo2,
                          (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)Logo.Pixels,
                          Logo.Header.X,
                          Logo.Header.Y,
                          Logo.Header.Width,
                          Logo.Header.Height
                          );
  }

  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "BootLogoLib: the logo is not registered for the BGRT: %r\n", Status));
  }

  return EFI_SUCCESS;
}

/**
  Turn the text cursor back on, for whatever takes the screen next.

  @retval EFI_SUCCESS  Always.
**/
EFI_STATUS
EFIAPI
BootLogoDisableLogo (
  VOID
  )
{
  gST->ConOut->EnableCursor (gST->ConOut, TRUE);
  return EFI_SUCCESS;
}

/**
  No progress bar: the screen keeps the logo and nothing else.

  @param[in] TitleForeground     Not used.
  @param[in] TitleBackground     Not used.
  @param[in] Title               Not used.
  @param[in] ProgressColor       Not used.
  @param[in] Progress            Not used.
  @param[in] PreviousValue       Not used.

  @retval EFI_SUCCESS      The logo is on the screen: nothing is to be drawn.
  @retval EFI_UNSUPPORTED  There is no logo: the caller shows progress as text.
**/
EFI_STATUS
EFIAPI
BootLogoUpdateProgress (
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  TitleForeground,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  TitleBackground,
  IN CHAR16                         *Title,
  IN EFI_GRAPHICS_OUTPUT_BLT_PIXEL  ProgressColor,
  IN UINTN                          Progress,
  IN UINTN                          PreviousValue
  )
{
  return mLogoShown ? EFI_SUCCESS : EFI_UNSUPPORTED;
}
