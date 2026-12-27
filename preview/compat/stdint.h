/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* UEFI-only standard integer names for the unmodified pure upstream modules. */
#ifndef SHENG_UEFI_STDINT_H
#define SHENG_UEFI_STDINT_H
#include <Base.h>
typedef INT8 int8_t;
typedef UINT8 uint8_t;
typedef INT16 int16_t;
typedef UINT16 uint16_t;
typedef INT32 int32_t;
typedef UINT32 uint32_t;
typedef INT64 int64_t;
typedef UINT64 uint64_t;
#define INT64_MAX 0x7fffffffffffffffLL
#define UINT64_MAX 0xffffffffffffffffULL
#endif
