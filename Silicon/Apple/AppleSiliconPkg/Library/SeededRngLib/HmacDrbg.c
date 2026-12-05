/** @file
  HMAC_DRBG with SHA-256 (NIST SP 800-90A Rev. 1, 10.1.2). SHA-256 (FIPS 180-4)
  and HMAC (FIPS 198-1) are written out here: the DRBG serves EFI_RNG_PROTOCOL,
  which the crypto driver of Mu waits for, so it cannot take them from there
  (SiliconNT docs/design/firmware.md, the section on random numbers).

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>

#include "HmacDrbg.h"

#define SHA256_BLOCK          64  // bytes in a message block
#define SHA256_DIGEST         32
#define SHA256_LENGTH_OFFSET  56  // offset of the 64-bit message length in the last block

//
// K, FIPS 180-4 4.2.2
//
STATIC CONST UINT32  mK[64] = {
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

//
// H(0), FIPS 180-4 5.3.3
//
STATIC CONST UINT32  mH0[8] = {
  0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
};

typedef struct {
  UINT32    H[8];
  UINT8     Block[SHA256_BLOCK];
  UINTN     Used;                   // bytes of Block filled
  UINT64    Length;                 // bytes hashed so far
} SHA256;

//
// HMAC with a key of HMAC_DRBG_OUTLEN bytes, shorter than the block: K0 is the
// key padded with zeros (FIPS 198-1, section 4, step 3)
//
typedef struct {
  SHA256    Inner;                  // hashing (K0 xor ipad) || text
  UINT8     OuterPad[SHA256_BLOCK]; // K0 xor opad
} HMAC_SHA256;

//
// FIPS 180-4 4.1.2
//
#define ROTR(X, N)  (((X) >> (N)) | ((X) << (32 - (N))))
#define CH(X, Y, Z)   (((X) & (Y)) ^ (~(X) & (Z)))
#define MAJ(X, Y, Z)  (((X) & (Y)) ^ ((X) & (Z)) ^ ((Y) & (Z)))
#define BSIG0(X)  (ROTR (X, 2) ^ ROTR (X, 13) ^ ROTR (X, 22))
#define BSIG1(X)  (ROTR (X, 6) ^ ROTR (X, 11) ^ ROTR (X, 25))
#define SSIG0(X)  (ROTR (X, 7) ^ ROTR (X, 18) ^ ((X) >> 3))
#define SSIG1(X)  (ROTR (X, 17) ^ ROTR (X, 19) ^ ((X) >> 10))

//
// One message block, FIPS 180-4 6.2.2. Words are big-endian (FIPS 180-4 3.1).
//
STATIC
VOID
Sha256Block (
  IN OUT UINT32       *H,
  IN     CONST UINT8  *Block
  )
{
  UINT32  W[64];
  UINT32  S[8];   // a, b, c, d, e, f, g, h
  UINT32  T1;
  UINT32  T2;
  UINTN   T;

  for (T = 0; T < 16; T++) {
    W[T] = ((UINT32)Block[4 * T] << 24) | ((UINT32)Block[4 * T + 1] << 16) |
           ((UINT32)Block[4 * T + 2] << 8) | Block[4 * T + 3];
  }

  for (T = 16; T < 64; T++) {
    W[T] = SSIG1 (W[T - 2]) + W[T - 7] + SSIG0 (W[T - 15]) + W[T - 16];
  }

  CopyMem (S, H, sizeof (S));
  for (T = 0; T < 64; T++) {
    T1   = S[7] + BSIG1 (S[4]) + CH (S[4], S[5], S[6]) + mK[T] + W[T];
    T2   = BSIG0 (S[0]) + MAJ (S[0], S[1], S[2]);
    S[7] = S[6];
    S[6] = S[5];
    S[5] = S[4];
    S[4] = S[3] + T1;
    S[3] = S[2];
    S[2] = S[1];
    S[1] = S[0];
    S[0] = T1 + T2;
  }

  for (T = 0; T < 8; T++) {
    H[T] += S[T];
  }
}

STATIC
VOID
Sha256Init (
  OUT SHA256  *Sha
  )
{
  CopyMem (Sha->H, mH0, sizeof (Sha->H));
  Sha->Used   = 0;
  Sha->Length = 0;
}

STATIC
VOID
Sha256Update (
  IN OUT SHA256       *Sha,
  IN     CONST UINT8  *Data,
  IN     UINTN        Length
  )
{
  Sha->Length += Length;
  while (Length > 0) {
    Sha->Block[Sha->Used++] = *Data++;
    Length--;
    if (Sha->Used == SHA256_BLOCK) {
      Sha256Block (Sha->H, Sha->Block);
      Sha->Used = 0;
    }
  }
}

//
// Pads the message (FIPS 180-4 5.1.1) and writes the digest, big-endian
//
STATIC
VOID
Sha256Final (
  IN OUT SHA256  *Sha,
  OUT    UINT8   *Digest
  )
{
  UINT64       Bits;
  UINT8        Length[8];
  CONST UINT8  One  = 0x80;
  CONST UINT8  Zero = 0;
  UINTN        Index;

  Bits = Sha->Length * 8;
  Sha256Update (Sha, &One, 1);
  while (Sha->Used != SHA256_LENGTH_OFFSET) {
    Sha256Update (Sha, &Zero, 1);
  }

  for (Index = 0; Index < 8; Index++) {
    Length[Index] = (UINT8)(Bits >> (56 - 8 * Index));
  }

  Sha256Update (Sha, Length, sizeof (Length));

  for (Index = 0; Index < SHA256_DIGEST; Index++) {
    Digest[Index] = (UINT8)(Sha->H[Index / 4] >> (24 - 8 * (Index % 4)));
  }
}

//
// FIPS 198-1, section 4, steps 1-5: K0 xor ipad goes into the inner hash
//
STATIC
VOID
HmacInit (
  OUT HMAC_SHA256  *Hmac,
  IN  CONST UINT8  *Key
  )
{
  UINT8  InnerPad[SHA256_BLOCK];
  UINT8  K0;
  UINTN  Index;

  for (Index = 0; Index < SHA256_BLOCK; Index++) {
    K0                    = (Index < HMAC_DRBG_OUTLEN) ? Key[Index] : 0;
    InnerPad[Index]       = K0 ^ 0x36;
    Hmac->OuterPad[Index] = K0 ^ 0x5c;
  }

  Sha256Init (&Hmac->Inner);
  Sha256Update (&Hmac->Inner, InnerPad, sizeof (InnerPad));
}

//
// FIPS 198-1, section 4, steps 6-9
//
STATIC
VOID
HmacFinal (
  IN OUT HMAC_SHA256  *Hmac,
  OUT    UINT8        *Mac
  )
{
  SHA256  Outer;
  UINT8   InnerDigest[SHA256_DIGEST];

  Sha256Final (&Hmac->Inner, InnerDigest);
  Sha256Init (&Outer);
  Sha256Update (&Outer, Hmac->OuterPad, sizeof (Hmac->OuterPad));
  Sha256Update (&Outer, InnerDigest, sizeof (InnerDigest));
  Sha256Final (&Outer, Mac);
}

//
// V = HMAC (Key, V)
//
STATIC
VOID
NextV (
  IN OUT HMAC_DRBG  *Drbg
  )
{
  HMAC_SHA256  Hmac;

  HmacInit (&Hmac, Drbg->Key);
  Sha256Update (&Hmac.Inner, Drbg->V, sizeof (Drbg->V));
  HmacFinal (&Hmac, Drbg->V);
}

//
// HMAC_DRBG_Update, SP 800-90A 10.1.2.2. Length 0 stands for provided_data = Null.
//
STATIC
VOID
DrbgUpdate (
  IN OUT HMAC_DRBG    *Drbg,
  IN     CONST UINT8  *Data,
  IN     UINTN        Length
  )
{
  HMAC_SHA256  Hmac;
  UINT8        Round;

  for (Round = 0x00; Round <= 0x01; Round++) {
    if ((Round == 0x01) && (Length == 0)) {
      return;
    }

    HmacInit (&Hmac, Drbg->Key);
    Sha256Update (&Hmac.Inner, Drbg->V, sizeof (Drbg->V));
    Sha256Update (&Hmac.Inner, &Round, 1);
    Sha256Update (&Hmac.Inner, Data, Length);
    HmacFinal (&Hmac, Drbg->Key);
    NextV (Drbg);
  }
}

VOID
HmacDrbgInstantiate (
  OUT HMAC_DRBG    *Drbg,
  IN  CONST UINT8  *SeedMaterial,
  IN  UINTN        Length
  )
{
  SetMem (Drbg->Key, sizeof (Drbg->Key), 0x00);
  SetMem (Drbg->V, sizeof (Drbg->V), 0x01);
  DrbgUpdate (Drbg, SeedMaterial, Length);
  Drbg->ReseedCounter = 1;
}

BOOLEAN
HmacDrbgGenerate (
  IN OUT HMAC_DRBG  *Drbg,
  OUT    UINT8      *Output,
  IN     UINTN      Length
  )
{
  UINTN  Chunk;

  ASSERT (Length <= HMAC_DRBG_MAX_REQUEST);
  if ((Drbg->ReseedCounter == 0) || (Drbg->ReseedCounter > HMAC_DRBG_RESEED_INTERVAL)) {
    return FALSE;
  }

  while (Length > 0) {
    NextV (Drbg);
    Chunk = MIN (Length, sizeof (Drbg->V));
    CopyMem (Output, Drbg->V, Chunk);
    Output += Chunk;
    Length -= Chunk;
  }

  DrbgUpdate (Drbg, NULL, 0);
  Drbg->ReseedCounter++;
  return TRUE;
}
