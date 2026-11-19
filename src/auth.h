#ifndef AIRHOP_AUTH_H
#define AIRHOP_AUTH_H

/*
 * auth.h - PIN and download-token helpers for AIR-HOP.
 *
 * All randomness comes from the kernel's CSPRNG (getrandom(2), with
 * /dev/urandom as a fallback), never from rand() or $RANDOM.
 */

#include <stddef.h>

#define PIN_LENGTH        4
#define TOKEN_HEX_LENGTH  32   /* 16 random bytes = 128 bits */
#define MAX_PIN_ATTEMPTS  5

/* Fill buf with len cryptographically secure random bytes. 0 = ok. */
int secure_random_bytes(void *buf, size_t len);

/* Uniformly random 4-digit PIN "0000".."9999". 0 = ok. */
int generate_pin(char pin[PIN_LENGTH + 1]);

/* Random 32-character lowercase hex token. 0 = ok. */
int generate_token(char token[TOKEN_HEX_LENGTH + 1]);

/* Compare two strings without stopping at the first difference. */
int constant_time_equals(const char *a, const char *b);

#endif
