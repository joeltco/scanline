#ifndef SCANLINE_ED25519_H
#define SCANLINE_ED25519_H

#include <stddef.h>
#include <stdint.h>

/* RFC 8032 Ed25519 using BearSSL SHA-512 (constant-time, big/little-endian safe). */
void ed25519_public_key(uint8_t pub[32], const uint8_t seed[32]);
void ed25519_sign(uint8_t sig[64], const uint8_t *msg, size_t msg_len,
                  const uint8_t seed[32], const uint8_t pub[32]);
int ed25519_verify(const uint8_t sig[64], const uint8_t *msg, size_t msg_len,
                   const uint8_t pub[32]);

#endif
