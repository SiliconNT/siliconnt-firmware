/** @file
  The logo for Mu's BootLogoLib, through EDKII_PLATFORM_LOGO_PROTOCOL. It is the
  one iBoot drew: m1n1 copies it from the screen and the loader hands the copy
  over (AppleDTLib.h, AppleGetBootLogo). BootLogoLib draws it where it was and
  gives it to BootGraphicsResourceTableDxe for the BGRT, from which Windows draws
  it in the same place (SiliconNT docs/design/display.md).

  Without a logo the protocol is not installed, and PlatformBootManagerLib prints
  text instead.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Protocol/PlatformLogo.h>

#include <Library/AppleDTLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>

STATIC APPLE_BOOT_LOGO  mLogo;

/**
  Give the one logo there is, with the place it had on the screen. The caller
  frees the pixels (BootLogoLib does, with FreePool), so each call gives a copy.

  @param[in]      This       This protocol instance.
  @param[in, out] Instance   Which image: only 0 is there. Set to 1 on return.
  @param[out]     Image      The logo.
  @param[out]     Attribute  From the top left corner of the screen.
  @param[out]     OffsetX    Where the logo was, in pixels from the left.
  @param[out]     OffsetY    Where the logo was, in pixels from the top.

  @retval EFI_SUCCESS            The logo is returned.
  @retval EFI_INVALID_PARAMETER  A pointer is NULL.
  @retval EFI_NOT_FOUND          *Instance is not 0.
  @retval EFI_OUT_OF_RESOURCES   There is no memory for the copy.
**/
STATIC
EFI_STATUS
EFIAPI
GetImage (
  IN     EDKII_PLATFORM_LOGO_PROTOCOL           *This,
  IN OUT UINT32                                 *Instance,
  OUT    EFI_IMAGE_INPUT                        *Image,
  OUT    EDKII_PLATFORM_LOGO_DISPLAY_ATTRIBUTE  *Attribute,
  OUT    INTN                                   *OffsetX,
  OUT    INTN                                   *OffsetY
  )
{
  if ((Instance == NULL) || (Image == NULL) || (Attribute == NULL) || (OffsetX == NULL) || (OffsetY == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  if (*Instance != 0) {
    return EFI_NOT_FOUND;
  }

  Image->Bitmap = AllocateCopyPool (
                    (UINTN)mLogo.Header.Width * mLogo.Header.Height * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL),
                    mLogo.Pixels
                    );
  if (Image->Bitmap == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  *Instance     = 1;
  Image->Flags  = 0;
  Image->Width  = (UINT16)mLogo.Header.Width;
  Image->Height = (UINT16)mLogo.Header.Height;
  *Attribute    = EdkiiPlatformLogoDisplayAttributeLeftTop;
  *OffsetX      = mLogo.Header.X;
  *OffsetY      = mLogo.Header.Y;
  return EFI_SUCCESS;
}

STATIC EDKII_PLATFORM_LOGO_PROTOCOL  mPlatformLogo = {
  GetImage
};

/**
  Install the protocol if the loader handed a logo over.

  @param[in] ImageHandle  This driver's image.
  @param[in] SystemTable  The system table.

  @retval EFI_SUCCESS      The protocol is installed.
  @retval EFI_UNSUPPORTED  There is no logo, or it cannot be used.
  @retval other            The protocol cannot be installed.
**/
EFI_STATUS
EFIAPI
BootLogoDxeInitialize (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;

  Status = AppleGetBootLogo (AppleGetBootInfo (), &mLogo);
  if (Status == RETURN_NOT_FOUND) {
    return EFI_UNSUPPORTED;
  }

  //
  // EFI_IMAGE_INPUT holds width and height in 16 bits
  //
  if (!RETURN_ERROR (Status) && ((mLogo.Header.Width > MAX_UINT16) || (mLogo.Header.Height > MAX_UINT16))) {
    Status = RETURN_UNSUPPORTED;
  }

  if (RETURN_ERROR (Status)) {
    DEBUG ((
      DEBUG_ERROR,
      "BootLogoDxe: the logo at 0x%llx, size 0x%llx, version %u, %u x %u pixels, is not used: %r\n",
      mLogo.Base,
      mLogo.Size,
      mLogo.Header.Version,
      mLogo.Header.Width,
      mLogo.Header.Height,
      Status
      ));
    return EFI_UNSUPPORTED;
  }

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &ImageHandle,
                  &gEdkiiPlatformLogoProtocolGuid,
                  &mPlatformLogo,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "BootLogoDxe: EDKII_PLATFORM_LOGO_PROTOCOL is not installed: %r\n", Status));
  }

  return Status;
}
