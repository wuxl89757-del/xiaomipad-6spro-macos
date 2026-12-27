/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host-testable admission policy. No invalid/startup frame can become a press. */
#ifndef SHENG_TOUCH_LOGIC_H
#define SHENG_TOUCH_LOGIC_H
#include "touch/upstream/NvtProtocol.h"
#include "touch/upstream/NvtTouchCore.h"
#include "PickerLogic.h"
#include "PreviewState.h"

struct sheng_touch_report { unsigned down; uint32_t x, y; };
struct sheng_touch_snapshot_result { unsigned accepted, changed, unstable; };
struct sheng_touch_filter {
    unsigned counter_seen, counter, idle_seen;
    struct sheng_touch_report last;
};

static inline int sheng_touch_coordinates(int x, int y, uint32_t width, uint32_t height, uint32_t *sx, uint32_t *sy)
{
    if (x<0 || x>=NVT_LONG_AXIS_MAX || y<0 || y>=NVT_SHORT_AXIS_MAX || !width || !height)
        return 0;
    /* TouchProbe.cpp publish(): landscape x, then mirror the short axis. */
    *sx=picker_scale_coord((unsigned)x,0,30479,width);
    *sy=picker_scale_coord((unsigned)(20319-y),0,20319,height);
    return 1;
}

static inline int sheng_touch_result(struct sheng_touch_filter *s, int count,
                                     const struct nvt_contact *contacts, struct sheng_touch_report *out)
{
    struct sheng_touch_report next=s->last;
    if (count<0 || count>1) {
        s->idle_seen=0;
        next.down=0;
    } else if (count==0) {
        s->idle_seen=1;
        next.down=0;
    } else {
        if (!s->idle_seen || contacts[0].x<0 || contacts[0].x>=NVT_LONG_AXIS_MAX ||
            contacts[0].y<0 || contacts[0].y>=NVT_SHORT_AXIS_MAX)
            return 0;
        next.down=1; next.x=(uint32_t)contacts[0].x; next.y=(uint32_t)(20319-contacts[0].y);
    }
    if (next.down==s->last.down && next.x==s->last.x && next.y==s->last.y)
        return 0;
    s->last=next; *out=next;
    return 1;
}

static inline int sheng_touch_new_header(const struct sheng_touch_filter *s, const uint8_t *h)
{
    unsigned type=nvt_peek_type(h);
    return nvt_peek_valid(h) && (type==2 || type==4) && nvt_peek_data_type(h)!=NVT_DATA_TYPE_AUX &&
           (!s->counter_seen || s->counter!=nvt_peek_counter(h));
}

static inline int sheng_touch_same_header(const uint8_t *a, const uint8_t *b)
{
    /* Only fields defined by the pinned protocol are compared. CRC/marker and
     * inverse words are header consistency fields, not a claimed matrix CRC. */
    static const unsigned fields[]={4,5,8,9,10,11,12,13,16,17,18,19};
    if (nvt_peek_counter(a)!=nvt_peek_counter(b) || nvt_peek_type(a)!=nvt_peek_type(b) ||
        nvt_peek_data_type(a)!=nvt_peek_data_type(b))
        return 0;
    for (unsigned i=0;i<sizeof(fields)/sizeof(fields[0]);++i)
        if (a[fields[i]]!=b[fields[i]]) return 0;
    return 1;
}

/* This is the sole full-frame processing entry point. Callers must supply both
 * live peeks around the full read; there is no unguarded frame-only variant. */
static inline struct sheng_touch_snapshot_result sheng_touch_snapshot(
                                   struct sheng_touch_filter *s, struct nvt_touch_core *core,
                                   const uint8_t *before, const uint8_t *frame, const uint8_t *after,
                                   int16_t *matrix, struct nvt_contact *contacts, struct sheng_touch_report *out)
{
    struct sheng_touch_snapshot_result result={0,0,0};
    const uint8_t *header=frame+NVT_THP_HEADER_LEN;
    if (!nvt_peek_valid(before) || !nvt_frame_header_valid(frame) || !nvt_peek_valid(after))
        return result;
    if (!sheng_touch_same_header(before,header) || !sheng_touch_same_header(header,after)) {
        result.unstable=1;
        return result;
    }
    unsigned type=nvt_frame_type(frame);
    if (!sheng_touch_new_header(s,header))
        return result;
    nvt_frame_matrix(frame,matrix);
    /* Same range sanity bound as the pinned target TouchProbe.cpp. */
    for (unsigned i=0;i<NVT_NODES;++i)
        if (matrix[i]<0 || matrix[i]>25000)
            return result;
    s->counter_seen=1; s->counter=nvt_frame_counter(frame);
    result.accepted=1;
    int count=nvt_touch_process(core,matrix,type,contacts,NVT_SLOTS);
    if (type==2) /* Baseline data is never a contact report, including after startup. */
        count=-1;
    result.changed=(unsigned)sheng_touch_result(s,count,contacts,out);
    return result;
}

static inline int sheng_preview_tap(struct sheng_preview_state *state, uint32_t width, uint32_t height,
                                  uint32_t x, uint32_t y)
{
    struct picker_layout layout;
    if (!picker_compute_layout(width,height,SHENG_PREVIEW_OS_COUNT,0,&layout))
        return 0;
    int hit=picker_hit_test(&layout,x,y);
    enum picker_tap_act action=picker_resolve_tap(state->selected,hit,layout.lang_slot);
    if (action==PICKER_TAP_NONE)
        return 0;
    state->selected=(unsigned)hit;
    if (action==PICKER_TAP_LANG || action==PICKER_TAP_ACTIVATE)
        return sheng_preview_step(state,SHENG_PREVIEW_ACTIVATE);
    return 1;
}
#endif
