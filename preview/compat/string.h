/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef SHENG_UEFI_STRING_H
#define SHENG_UEFI_STRING_H
#include <stddef.h>
#include <Library/BaseMemoryLib.h>
static inline void *sheng_memcpy(void *d, const void *s, size_t n) { return CopyMem(d, s, n); }
static inline void *sheng_memset(void *d, int c, size_t n) { return SetMem(d, n, (UINT8)c); }
static inline int sheng_memcmp(const void *a, const void *b, size_t n) { return (int)CompareMem(a, b, n); }
#define memcpy sheng_memcpy
#define memset sheng_memset
#define memcmp sheng_memcmp
#endif
