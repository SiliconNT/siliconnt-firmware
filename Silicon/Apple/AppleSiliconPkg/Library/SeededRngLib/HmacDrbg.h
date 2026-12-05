/** @file
  HMAC_DRBG with SHA-256 (NIST SP 800-90A Rev. 1, 10.1.2), without reseeding,
  prediction resistance or additional input.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#ifndef HMAC_DRBG_H_
#define HMAC_DRBG_H_

#include <Base.h>

//
// outlen of SHA-256 (SP 800-90A Table 2): the length of Key and V
//
#define HMAC_DRBG_OUTLEN  32

//
// min_length: the security strength, 256 bits for SHA-256 (SP 800-90A Table 2)
//
#define HMAC_DRBG_MIN_ENTROPY  32

//
// max_number_of_bits_per_request, 2^19 bits (SP 800-90A Table 2), in bytes
//
#define HMAC_DRBG_MAX_REQUEST  BIT16

//
// reseed_interval, 2^48 requests (SP 800-90A Table 2)
//
#define HMAC_DRBG_RESEED_INTERVAL  BIT48

typedef struct {
  UINT8     Key[HMAC_DRBG_OUTLEN];
  UINT8     V[HMAC_DRBG_OUTLEN];
  UINT64    ReseedCounter;          // reseed_counter; 0 until HmacDrbgInstantiate()
} HMAC_DRBG;

/**
  Instantiates the DRBG (SP 800-90A 10.1.2.3).

  @param[out] Drbg          The DRBG.
  @param[in]  SeedMaterial  seed_material: entropy_input || nonce ||
                            personalization_string.
  @param[in]  Length        The length of SeedMaterial in bytes.
**/
VOID
HmacDrbgInstantiate (
  OUT HMAC_DRBG    *Drbg,
  IN  CONST UINT8  *SeedMaterial,
  IN  UINTN        Length
  );

/**
  Generates bytes (SP 800-90A 10.1.2.5). Every call is one request, whatever
  its length.

  @param[in, out] Drbg    The DRBG.
  @param[out]     Output  The bytes.
  @param[in]      Length  How many, at most HMAC_DRBG_MAX_REQUEST.

  @retval TRUE   Output holds Length bytes.
  @retval FALSE  The DRBG is not instantiated, or has served reseed_interval
                 requests; Output is untouched.
**/
BOOLEAN
HmacDrbgGenerate (
  IN OUT HMAC_DRBG  *Drbg,
  OUT    UINT8      *Output,
  IN     UINTN      Length
  );

#endif
