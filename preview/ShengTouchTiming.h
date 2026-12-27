/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Pure UTF-16 formatter shared by the visible status page and native host tests. */
#ifndef SHENG_TOUCH_TIMING_H
#define SHENG_TOUCH_TIMING_H
#include <stdint.h>
#include <stddef.h>
#define SHENG_TOUCH_TIMING_LABEL_GUARD "DMA guard "
#define SHENG_TOUCH_TIMING_LABEL_BUS " us bus "
#define SHENG_TOUCH_TIMING_LABEL_UNIT " us"

static inline void sheng_touch_timing_append(uint16_t *text,size_t capacity,size_t *used,const char *label)
{
    while(*label && *used+1<capacity) text[(*used)++]=(uint16_t)(unsigned char)*label++;
}
static inline void sheng_touch_timing_number(uint16_t *text,size_t capacity,size_t *used,uint64_t value)
{
    char digits[20]; unsigned count=0;
    do { digits[count++]=(char)('0'+value%10U); value/=10U; } while(value && count<sizeof(digits));
    while(count && *used+1<capacity) text[(*used)++]=(uint16_t)(unsigned char)digits[--count];
}
static inline size_t sheng_touch_timing_text(uint16_t *text,size_t capacity,uint64_t guard_us,uint64_t bus_us)
{
    size_t used=0;
    if(!text || !capacity) return 0;
    sheng_touch_timing_append(text,capacity,&used,SHENG_TOUCH_TIMING_LABEL_GUARD);
    sheng_touch_timing_number(text,capacity,&used,guard_us);
    sheng_touch_timing_append(text,capacity,&used,SHENG_TOUCH_TIMING_LABEL_BUS);
    sheng_touch_timing_number(text,capacity,&used,bus_us);
    sheng_touch_timing_append(text,capacity,&used,SHENG_TOUCH_TIMING_LABEL_UNIT);
    text[used]=0;
    return used;
}
#endif
