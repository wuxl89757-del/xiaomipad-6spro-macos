/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef SHENG_LINUX_TYPES_H
#define SHENG_LINUX_TYPES_H
#ifdef SHENG_LINUX_HOST_TEST
#include <stdint.h>
#include <stddef.h>
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef size_t UINTN;
#define SHENG_ASSERT(c, m) _Static_assert(c, m)
#define SHENG_OFFSET(t, f) offsetof(t, f)
#else
#include <Base.h>
#define SHENG_ASSERT(c, m) STATIC_ASSERT(c, m)
#define SHENG_OFFSET(t, f) OFFSET_OF(t, f)
#endif
#define SHENG_U64_MAX (~(UINT64)0)
#endif
