/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Layout assertions adapted from the donor test_picker_layout_touch_and_assets. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../PickerLogic.h"
#include "../PreviewState.h"
#include "test_render.h"

static void test_preview_navigation(void)
{
    struct sheng_preview_state s;
    sheng_preview_init(&s);
    assert(s.selected == 0U && s.lang == 1U && s.acknowledged == SHENG_PREVIEW_NO_ACK);
    assert(!sheng_preview_step(&s, SHENG_PREVIEW_NONE));
    assert(sheng_preview_step(&s, SHENG_PREVIEW_PREV));
    assert(s.selected == 2U);
    assert(sheng_preview_step(&s, SHENG_PREVIEW_ACTIVATE));
    assert(s.lang == 0U && s.selected == 2U && s.acknowledged == SHENG_PREVIEW_NO_ACK);
    assert(sheng_preview_step(&s, SHENG_PREVIEW_ACTIVATE));
    assert(s.lang == 1U);
    assert(sheng_preview_step(&s, SHENG_PREVIEW_NEXT));
    assert(s.selected == 0U);
    assert(sheng_preview_step(&s, SHENG_PREVIEW_ACTIVATE));
    assert(s.acknowledged == 0U && s.selected == 0U);
    assert(sheng_preview_step(&s, SHENG_PREVIEW_NEXT));
    assert(s.selected == 1U && s.acknowledged == 0U);
    assert(sheng_preview_step(&s, SHENG_PREVIEW_ACTIVATE));
    assert(s.acknowledged == 1U && s.selected == 1U);
    for (unsigned i = 0U; i < 300U; ++i)
        assert(sheng_preview_step(&s, SHENG_PREVIEW_NEXT));
    assert(s.selected == 1U && s.lang == 1U && s.acknowledged == 1U);
    /* Only a recognised key changes state. No event can produce an OS handoff action. */
    assert(sheng_preview_decode_key(1U, 0U) == SHENG_PREVIEW_PREV);
    assert(sheng_preview_decode_key(4U, 0U) == SHENG_PREVIEW_PREV);
    assert(sheng_preview_decode_key(2U, 0U) == SHENG_PREVIEW_NEXT);
    assert(sheng_preview_decode_key(3U, 0U) == SHENG_PREVIEW_NEXT);
    assert(sheng_preview_decode_key(0U, 13U) == SHENG_PREVIEW_ACTIVATE);
    assert(sheng_preview_decode_key(23U, 0U) == SHENG_PREVIEW_NONE);
    assert(sheng_preview_decode_key(0U, 'r') == SHENG_PREVIEW_NONE);
}

static void test_layout(void)
{
    /* Includes the sheng native 3048x2032 GOP, donor native and the minimum. */
    const pkr_u32 sizes[][2] = {{3048U, 2032U}, {3392U, 2400U}, {1600U, 900U}};
    for (unsigned n = 0U; n < sizeof(sizes) / sizeof(sizes[0]); ++n) {
        struct picker_layout l;
        assert(picker_compute_layout(sizes[n][0], sizes[n][1], 2U, 0U, &l));
        assert(l.count == 3U && l.os_count == 2U && l.lang_slot == 2U);
        assert(l.slots[0].kind == PICKER_SLOT_OS);
        assert(l.slots[1].kind == PICKER_SLOT_OS);
        assert(l.slots[2].kind == PICKER_SLOT_LANG);
        assert(l.notice_y + PICKER_BAND_H <= l.slots[0].y);
        assert(l.slots[0].y + l.slots[0].h < l.status_y);
        assert(l.status_y + PICKER_BAND_H <= l.slots[2].y);
        assert(l.slots[2].y + l.slots[2].h < l.hint_y);
        assert(l.hint_y + PICKER_BAND_H <= l.h);
        for (pkr_u32 i = 0U; i < l.count; ++i) {
            const struct picker_slot *a = &l.slots[i];
            assert(a->x + a->w <= l.w && a->y + a->h <= l.h);
            assert(picker_hit_test(&l, a->x, a->y) == (int)i);
            assert(picker_hit_test(&l, a->x + a->w - 1U, a->y + a->h - 1U) == (int)i);
            assert(picker_hit_test(&l, a->x + a->w, a->y + a->h) != (int)i);
            for (pkr_u32 j = i + 1U; j < l.count; ++j) {
                const struct picker_slot *b = &l.slots[j];
                assert(a->x + a->w <= b->x || b->x + b->w <= a->x ||
                       a->y + a->h <= b->y || b->y + b->h <= a->y);
            }
        }
        assert(picker_hit_test(&l, 0U, 0U) == -1);
    }
    struct picker_layout l;
    assert(!picker_compute_layout(2032U, 3048U, 2U, 0U, &l));
    assert(!picker_compute_layout(1280U, 720U, 2U, 0U, &l));
    assert(!picker_compute_layout(3048U, 2032U, 0U, 0U, &l));
    assert(!picker_compute_layout(3048U, 2032U, 5U, 0U, &l));
    assert(!picker_compute_layout(3048U, 2032U, UINT32_MAX, 0U, &l));
}

int main(void)
{
    test_preview_navigation();
    test_layout();
    test_render();
    puts("preview navigation and imported layout: passed");
    return 0;
}
