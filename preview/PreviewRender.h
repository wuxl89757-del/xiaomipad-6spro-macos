/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Checked memory geometry and redraw policy shared by firmware and host tests. */
#ifndef SHENG_PREVIEW_RENDER_H
#define SHENG_PREVIEW_RENDER_H
#include <stddef.h>
#include <stdint.h>
#include "PreviewState.h"
#ifndef SHENG_RENDER_COPY
#include <string.h>
#define SHENG_RENDER_COPY(Destination, Source, Bytes) memcpy((Destination), (Source), (Bytes))
#endif

#define SHENG_RENDER_PIXEL_BYTES 4U
#define SHENG_RENDER_MAX_BYTES ((size_t)32U * 1024U * 1024U)
#define SHENG_RENDER_STATUS_MS 1000U
#define SHENG_RENDER_URGENT 1U
#define SHENG_RENDER_STATUS 2U
#define SHENG_RENDER_RETRY 4U
#define SHENG_RENDER_STATE 8U

struct sheng_render_layout {
    size_t width, height, stride, bytes;
};

static inline int sheng_render_layout_make(size_t width, size_t height, size_t stride,
                                           struct sheng_render_layout *out)
{
    if (!out || !width || !height || width > SHENG_RENDER_MAX_BYTES / SHENG_RENDER_PIXEL_BYTES)
        return 0;
    size_t row = width * SHENG_RENDER_PIXEL_BYTES;
    if (!stride) stride = row;
    if (stride < row || stride % SHENG_RENDER_PIXEL_BYTES || stride > SHENG_RENDER_MAX_BYTES ||
        height > SHENG_RENDER_MAX_BYTES / stride)
        return 0;
    *out = (struct sheng_render_layout){width, height, stride, height * stride};
    return 1;
}

static inline int sheng_render_rect(const struct sheng_render_layout *l, size_t capacity,
                                     size_t x, size_t y, size_t width, size_t height, size_t *offset)
{
    struct sheng_render_layout checked;
    if (!l || !offset || !sheng_render_layout_make(l->width, l->height, l->stride, &checked) ||
        l->bytes != checked.bytes || capacity < l->bytes || !width || !height ||
        x >= l->width || y >= l->height || width > l->width - x || height > l->height - y)
        return 0;
    *offset = y * l->stride + x * SHENG_RENDER_PIXEL_BYTES;
    return 1;
}

/* Blt has no source-capacity argument: the protocol caller must own a buffer of
 * at least this checked extent. The imported renderer supplies its fixed mBuf. */
static inline int sheng_render_source_bytes(size_t x, size_t y, size_t width, size_t height,
                                             size_t stride, size_t *bytes)
{
    if (!bytes || !width || !height || width > SHENG_RENDER_MAX_BYTES / SHENG_RENDER_PIXEL_BYTES ||
        x > SHENG_RENDER_MAX_BYTES / SHENG_RENDER_PIXEL_BYTES - width)
        return 0;
    size_t row = (x + width) * SHENG_RENDER_PIXEL_BYTES;
    if (!stride) stride = width * SHENG_RENDER_PIXEL_BYTES;
    if (stride < row || stride % SHENG_RENDER_PIXEL_BYTES || stride > SHENG_RENDER_MAX_BYTES ||
        y > (size_t)-1 - (height - 1U))
        return 0;
    size_t last = y + height - 1U;
    if (last > (SHENG_RENDER_MAX_BYTES - row) / stride)
        return 0;
    *bytes = last * stride + row;
    return 1;
}

static inline int sheng_render_fill(void *destination, size_t capacity,
                                     const struct sheng_render_layout *l, const void *pixel,
                                     size_t x, size_t y, size_t width, size_t height)
{
    size_t offset;
    if (!destination || !pixel || !sheng_render_rect(l, capacity, x, y, width, height, &offset))
        return 0;
    unsigned char *p = (unsigned char *)destination + offset;
    size_t row_bytes = width * SHENG_RENDER_PIXEL_BYTES;
    SHENG_RENDER_COPY(p, pixel, SHENG_RENDER_PIXEL_BYTES);
    /* Expand a completed prefix, then copy completed rows. This avoids millions
     * of four-byte BaseMemoryLib calls for the renderer's full background fill. */
    for (size_t written = SHENG_RENDER_PIXEL_BYTES; written < row_bytes; ) {
        size_t count = written < row_bytes - written ? written : row_bytes - written;
        SHENG_RENDER_COPY(p + written, p, count);
        written += count;
    }
    for (size_t row = 1U; row < height; ++row)
        SHENG_RENDER_COPY(p + row * l->stride, p, row_bytes);
    return 1;
}

static inline int sheng_render_copy(void *destination, size_t capacity,
                                     const struct sheng_render_layout *l,
                                     const void *source, size_t source_capacity, size_t source_stride,
                                     size_t source_x, size_t source_y, size_t x, size_t y,
                                     size_t width, size_t height)
{
    size_t offset, required;
    if (!destination || !source || !sheng_render_rect(l, capacity, x, y, width, height, &offset) ||
        !sheng_render_source_bytes(source_x, source_y, width, height, source_stride, &required) ||
        source_capacity < required)
        return 0;
    if (!source_stride) source_stride = width * SHENG_RENDER_PIXEL_BYTES;
    size_t source_offset = source_y * source_stride + source_x * SHENG_RENDER_PIXEL_BYTES;
    for (size_t row = 0U; row < height; ++row)
        SHENG_RENDER_COPY((unsigned char *)destination + offset + row * l->stride,
                          (const unsigned char *)source + source_offset + row * source_stride,
                          width * SHENG_RENDER_PIXEL_BYTES);
    return 1;
}

struct sheng_render_schedule {
    uint64_t last_attempt_ms;
    unsigned pending, has_attempted;
};

static inline void sheng_render_request(struct sheng_render_schedule *s, unsigned reason)
{ s->pending |= reason; }

static inline void sheng_render_status_changed(struct sheng_render_schedule *s, int changed)
{
    if (changed) s->pending |= SHENG_RENDER_STATUS;
    else s->pending &= ~SHENG_RENDER_STATUS;
}

static inline int sheng_render_due(const struct sheng_render_schedule *s, uint64_t now_ms)
{
    if (s->pending & (SHENG_RENDER_URGENT | SHENG_RENDER_STATE)) return 1;
    return (s->pending & (SHENG_RENDER_STATUS | SHENG_RENDER_RETRY)) &&
           (!s->has_attempted || now_ms < s->last_attempt_ms ||
            now_ms - s->last_attempt_ms >= SHENG_RENDER_STATUS_MS);
}

static inline void sheng_render_completed(struct sheng_render_schedule *s, uint64_t now_ms, int success)
{
    s->last_attempt_ms = now_ms;
    s->has_attempted = 1U;
    s->pending = success ? 0U : SHENG_RENDER_RETRY;
}

static inline int sheng_render_state_changed(const struct sheng_preview_state *before,
                                              const struct sheng_preview_state *after)
{
    return before->selected != after->selected || before->lang != after->lang ||
           before->acknowledged != after->acknowledged;
}

static inline void sheng_render_discard_unchanged_state(struct sheng_render_schedule *s,
                                                        const struct sheng_preview_state *presented,
                                                        const struct sheng_preview_state *current)
{
    if (!sheng_render_state_changed(presented, current))
        s->pending &= ~SHENG_RENDER_STATE;
}

#endif
