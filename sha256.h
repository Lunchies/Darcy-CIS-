#ifndef DCYC_SHA256_H
#define DCYC_SHA256_H
#include "types.h"
/* SHA-256 (FIPS 180-4), for the account password. */
void sha256(const void *data, u32 len, u8 out[32]);
#endif
