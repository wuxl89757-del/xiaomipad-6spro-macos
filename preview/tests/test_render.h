/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Actual bounded compositor/scheduler functions, not a second model of them. */
#ifndef SHENG_TEST_RENDER_H
#define SHENG_TEST_RENDER_H
#include <string.h>
#include "../PreviewRender.h"

static void test_render_sizes(void)
{
    struct sheng_render_layout l;
    assert(sheng_render_layout_make(3048U, 2032U, 0U, &l));
    assert(l.stride == 12192U && l.bytes == 24774144U);
    assert(sheng_render_layout_make(3392U, 2400U, 0U, &l));
    assert(l.bytes == 32563200U);
    assert(!sheng_render_layout_make(0U, 2032U, 0U, &l));
    assert(!sheng_render_layout_make(3048U, 0U, 0U, &l));
    assert(!sheng_render_layout_make(SIZE_MAX, 2U, 0U, &l));
    assert(!sheng_render_layout_make(2U, SIZE_MAX, 0U, &l));
    assert(!sheng_render_layout_make(8U, 2U, 28U, &l));
    assert(!sheng_render_layout_make(8U, 2U, 33U, &l));
    assert(!sheng_render_layout_make(4096U, 4096U, 0U, &l));
    assert(sheng_render_layout_make(8U, 2U, 40U, &l));
    assert(l.bytes == 80U && l.stride == 40U);
}

static void test_render_memory_and_stride(void)
{
    unsigned char guarded[16U + 80U + 16U];
    unsigned char source[64U];
    const unsigned char pixel[4] = {1U, 2U, 3U, 4U};
    struct sheng_render_layout l;
    assert(sheng_render_layout_make(8U, 2U, 40U, &l));
    memset(guarded, 0xA5, sizeof(guarded));
    memset(source, 0xCC, sizeof(source));
    source[24] = 10U; source[25] = 11U; source[26] = 12U; source[27] = 13U;
    source[28] = 20U; source[29] = 21U; source[30] = 22U; source[31] = 23U;
    source[44] = 30U; source[45] = 31U; source[46] = 32U; source[47] = 33U;
    source[48] = 40U; source[49] = 41U; source[50] = 42U; source[51] = 43U;
    assert(sheng_render_fill(guarded + 16U, 80U, &l, pixel, 0U, 0U, 8U, 2U));
    /* Destination row padding and surrounding guard bytes must remain untouched. */
    for (size_t n = 0U; n < 16U; ++n) {
        assert(guarded[n] == 0xA5 && guarded[96U + n] == 0xA5);
    }
    for (size_t row = 0U; row < 2U; ++row) {
        for (size_t n = 0U; n < 32U; ++n)
            assert(guarded[16U + row * 40U + n] == pixel[n % 4U]);
        for (size_t n = 32U; n < 40U; ++n)
            assert(guarded[16U + row * 40U + n] == 0xA5);
    }
    /* The nonzero source origin and padded source/destination strides are independent. */
    assert(sheng_render_copy(guarded + 16U, 80U, &l, source, 64U, 20U,
                             1U, 1U, 6U, 0U, 2U, 2U));
    assert(!memcmp(guarded + 16U + 24U, source + 24U, 8U));
    assert(!memcmp(guarded + 16U + 40U + 24U, source + 44U, 8U));
    unsigned char before[sizeof(guarded)];
    memcpy(before, guarded, sizeof(before));
    assert(!sheng_render_fill(guarded + 16U, 79U, &l, pixel, 0U, 0U, 8U, 2U));
    assert(!sheng_render_fill(guarded + 16U, 80U, &l, pixel, 8U, 0U, 1U, 1U));
    assert(!sheng_render_fill(guarded + 16U, 80U, &l, pixel, SIZE_MAX, 0U, 2U, 1U));
    assert(!sheng_render_fill(guarded + 16U, 80U, &l, pixel, 0U, 0U, 0U, 1U));
    assert(!sheng_render_copy(guarded + 16U, 80U, &l, source, 51U, 20U,
                              1U, 1U, 6U, 0U, 2U, 2U));
    assert(!sheng_render_copy(guarded + 16U, 80U, &l, source, 64U, 8U,
                              1U, 0U, 0U, 0U, 2U, 1U));
    assert(!sheng_render_copy(guarded + 16U, 80U, &l, source, 64U, 20U,
                              1U, SIZE_MAX, 0U, 0U, 2U, 1U));
    assert(!memcmp(before, guarded, sizeof(before)));
    /* GOP Delta=0 means a packed source row; never use destination stride for it. */
    assert(sheng_render_copy(guarded + 16U, 80U, &l, pixel, sizeof(pixel), 0U,
                             0U, 0U, 7U, 1U, 1U, 1U));
    assert(!memcmp(guarded + 16U + 40U + 28U, pixel, sizeof(pixel)));
    size_t required;
    assert(sheng_render_source_bytes(1U, 1U, 2U, 2U, 20U, &required) && required == 52U);
    assert(!sheng_render_source_bytes(0U, SIZE_MAX, 2U, 2U, 20U, &required));
    assert(!sheng_render_source_bytes(0U, 0U, SIZE_MAX, 2U, 0U, &required));
}

static void test_render_scheduling(void)
{
    struct sheng_render_schedule s = {0};
    assert(!sheng_render_due(&s, 5000U));
    sheng_render_request(&s, SHENG_RENDER_URGENT);
    assert(sheng_render_due(&s, 5000U));
    sheng_render_completed(&s, 5000U, 1);
    /* A one-second deadline alone is no reason to clear/redraw a stable display. */
    assert(!sheng_render_due(&s, 6000U) && !sheng_render_due(&s, UINT64_MAX));
    sheng_render_status_changed(&s, 1);
    assert(!sheng_render_due(&s, 5999U));
    assert(sheng_render_due(&s, 6000U));
    sheng_render_completed(&s, 6000U, 1);
    sheng_render_status_changed(&s, 1);
    sheng_render_request(&s, SHENG_RENDER_URGENT);
    assert(sheng_render_due(&s, 6001U));
    sheng_render_completed(&s, 6001U, 1);
    sheng_render_status_changed(&s, 1);
    sheng_render_status_changed(&s, 0);
    assert(!sheng_render_due(&s, 9000U));
    /* A failed presentation retries at most once per second; a key can override it. */
    sheng_render_request(&s, SHENG_RENDER_URGENT);
    sheng_render_completed(&s, 9000U, 0);
    sheng_render_status_changed(&s, 0);
    assert(!sheng_render_due(&s, 9999U) && sheng_render_due(&s, 10000U));
    sheng_render_request(&s, SHENG_RENDER_URGENT);
    assert(sheng_render_due(&s, 9001U));
    sheng_render_completed(&s, 9001U, 1);
    sheng_render_status_changed(&s, 1);
    assert(sheng_render_due(&s, 8000U)); /* Defensive handling of clock rollback. */
    struct sheng_preview_state before, after;
    sheng_preview_init(&before); after = before;
    assert(!sheng_render_state_changed(&before, &after));
    sheng_preview_step(&after, SHENG_PREVIEW_ACTIVATE);
    assert(sheng_render_state_changed(&before, &after));
    before = after;
    sheng_preview_step(&after, SHENG_PREVIEW_ACTIVATE);
    assert(!sheng_render_state_changed(&before, &after));
    sheng_render_completed(&s, 10000U, 1);
    for (unsigned n = 0U; n < 3U; ++n) {
        sheng_preview_step(&after, SHENG_PREVIEW_NEXT);
        sheng_render_request(&s, SHENG_RENDER_STATE);
    }
    sheng_render_discard_unchanged_state(&s, &before, &after);
    assert(!sheng_render_due(&s, 10001U)); /* A drained key batch with no net visual change. */
    sheng_preview_step(&after, SHENG_PREVIEW_NEXT);
    sheng_render_request(&s, SHENG_RENDER_STATE);
    sheng_render_discard_unchanged_state(&s, &before, &after);
    assert(sheng_render_due(&s, 10001U));
}

static void test_render(void)
{
    test_render_sizes();
    test_render_memory_and_stride();
    test_render_scheduling();
    puts("bounded renderer memory, stride and scheduling: passed");
}
#endif
